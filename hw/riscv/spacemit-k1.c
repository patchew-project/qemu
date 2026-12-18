/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * SpacemiT MusePi Pro machine
 *
 * This machine models the Linux boot path used by the eight-hart K1 SoC.
 * It intentionally uses QEMU's generic RV64 CPU rather than an X60 CPU model.
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/units.h"
#include "hw/core/loader.h"
#include "hw/intc/riscv_aclint.h"
#include "hw/intc/sifive_plic.h"
#include "hw/riscv/boot.h"
#include "hw/riscv/spacemit-k1.h"
#include "system/address-spaces.h"
#include "system/device_tree.h"
#include "system/memory.h"
#include "system/system.h"
#include "target/riscv/cpu.h"
#include "target/riscv/cpu-qom.h"

#include <libfdt.h>

#define TYPE_MUSEPI_PRO_MACHINE MACHINE_TYPE_NAME("musepi-pro")
OBJECT_DECLARE_SIMPLE_TYPE(MusePiProMachineState, MUSEPI_PRO_MACHINE)
#define MUSEPI_PRO_UART0_PATH "/soc/dma-bus/serial@d4017000"

#define MUSEPI_PRO_DEFAULT_RAM_SIZE         (8 * GiB)
#define MUSEPI_PRO_LARGE_RAM_SIZE           (16 * GiB)

enum {
    MUSEPI_PRO_DEV_LOW_DRAM,
    MUSEPI_PRO_DEV_HIGH_DRAM,
    MUSEPI_PRO_DEV_NUM,
};

static const MemMapEntry musepi_pro_memmap[MUSEPI_PRO_DEV_NUM] = {
    [MUSEPI_PRO_DEV_LOW_DRAM] = { .base = 0, .size = 2 * GiB },
    [MUSEPI_PRO_DEV_HIGH_DRAM] = { .base = 4 * GiB, .size = 0 },
};

const MemMapEntry spacemit_k1_memmap[K1_DEV_NUM] = {
    [K1_DEV_SRAM] = { .base = 0xc0800000, .size = 0x40000 },
    [K1_DEV_UART0] = { .base = 0xd4017000, .size = 0x100 },
    [K1_DEV_PLIC] = { .base = 0xe0000000, .size = 0x4000000 },
    [K1_DEV_CLINT] = { .base = 0xe4000000, .size = 0x10000 },
};

struct MusePiProMachineState {
    MachineState parent_obj;

    SpacemitK1SoCState soc;
    MemoryRegion low_ram;
    MemoryRegion high_ram;
    int fdt_size;
};

static RISCVCPU *musepi_pro_hart(MusePiProMachineState *s,
                                 unsigned int hartid)
{
    unsigned int cluster = hartid / SPACEMIT_K1_HARTS_PER_CLUSTER;
    unsigned int index = hartid % SPACEMIT_K1_HARTS_PER_CLUSTER;

    return &s->soc.cpus[cluster].harts[index];
}

static bool musepi_pro_fdt_check_reg(void *fdt, int node,
                                     const char *device,
                                     uint64_t base, uint64_t size,
                                     Error **errp)
{
    const fdt32_t *reg;
    uint64_t fdt_base, fdt_size;
    int len;

    reg = fdt_getprop(fdt, node, "reg", &len);
    if (!reg || len != 4 * sizeof(*reg)) {
        error_setg(errp, "MusePi Pro DTB has an invalid %s reg property",
                   device);
        return false;
    }

    fdt_base = ((uint64_t)fdt32_to_cpu(reg[0]) << 32) |
               fdt32_to_cpu(reg[1]);
    fdt_size = ((uint64_t)fdt32_to_cpu(reg[2]) << 32) |
               fdt32_to_cpu(reg[3]);
    if (fdt_base != base || fdt_size != size) {
        error_setg(errp, "MusePi Pro DTB %s must be at 0x%" PRIx64
                   " with size 0x%" PRIx64, device, base, size);
        return false;
    }

    return true;
}

static bool musepi_pro_fdt_set_memory(MachineState *machine, Error **errp)
{
    void *fdt = machine->fdt;
    const MemMapEntry *low_dram = &musepi_pro_memmap[MUSEPI_PRO_DEV_LOW_DRAM];
    const MemMapEntry *high_dram =
        &musepi_pro_memmap[MUSEPI_PRO_DEV_HIGH_DRAM];
    const fdt32_t reg[] = {
        cpu_to_fdt32(low_dram->base >> 32),
        cpu_to_fdt32((uint32_t)low_dram->base),
        cpu_to_fdt32(low_dram->size >> 32),
        cpu_to_fdt32((uint32_t)low_dram->size),
        cpu_to_fdt32(high_dram->base >> 32),
        cpu_to_fdt32((uint32_t)high_dram->base),
        cpu_to_fdt32((machine->ram_size - low_dram->size) >> 32),
        cpu_to_fdt32((uint32_t)(machine->ram_size -
                                low_dram->size)),
    };
    const fdt32_t *prop;
    int root = 0;
    int node = -1;
    int child;
    int len;
    int ret;

    fdt_for_each_subnode(child, fdt, root) {
        const char *device_type = fdt_getprop(fdt, child, "device_type", &len);

        if (device_type && len == sizeof("memory") &&
            !strcmp(device_type, "memory")) {
            if (node >= 0) {
                error_setg(errp, "MusePi Pro DTB has multiple memory nodes");
                return false;
            }
            node = child;
        }
    }

    if (node < 0) {
        node = fdt_add_subnode(fdt, root, "memory@0");
        if (node < 0) {
            error_setg(errp, "cannot add MusePi Pro memory node: %s",
                       fdt_strerror(node));
            return false;
        }
    }

    ret = fdt_setprop_string(fdt, node, "device_type", "memory");
    if (ret < 0) {
        error_setg(errp, "cannot set MusePi Pro memory device_type: %s",
                   fdt_strerror(ret));
        return false;
    }

    prop = fdt_getprop(fdt, node, "reg", &len);
    if (!prop || len != sizeof(reg) || memcmp(prop, reg, sizeof(reg))) {
        ret = fdt_setprop(fdt, node, "reg", reg, sizeof(reg));
        if (ret < 0) {
            error_setg(errp, "cannot set MusePi Pro memory map: %s",
                       fdt_strerror(ret));
            return false;
        }
    }

    return true;
}

static bool musepi_pro_validate_fdt(MusePiProMachineState *s, Error **errp)
{
    MachineState *machine = MACHINE(s);
    void *fdt = machine->fdt;
    const fdt32_t *prop;
    int len;
    int cpus;
    int plic;
    int clint;
    int uart0;
    int cpu_child;
    unsigned int cpu_count = 0;
    unsigned int hartid;
    const MemMapEntry *plic_map = &spacemit_k1_memmap[K1_DEV_PLIC];
    const MemMapEntry *clint_map = &spacemit_k1_memmap[K1_DEV_CLINT];
    const MemMapEntry *uart0_map = &spacemit_k1_memmap[K1_DEV_UART0];

    if (fdt_node_check_compatible(fdt, 0, "spacemit,musepi-pro") ||
        fdt_node_check_compatible(fdt, 0, "spacemit,k1")) {
        error_setg(errp, "MusePi Pro requires a DTB compatible with "
                   "spacemit,musepi-pro and spacemit,k1");
        return false;
    }

    prop = fdt_getprop(fdt, 0, "#address-cells", &len);
    if (!prop || len != sizeof(*prop) || fdt32_to_cpu(*prop) != 2) {
        error_setg(errp, "MusePi Pro DTB root must use two address cells");
        return false;
    }
    prop = fdt_getprop(fdt, 0, "#size-cells", &len);
    if (!prop || len != sizeof(*prop) || fdt32_to_cpu(*prop) != 2) {
        error_setg(errp, "MusePi Pro DTB root must use two size cells");
        return false;
    }

    cpus = fdt_path_offset(fdt, "/cpus");
    prop = cpus >= 0 ? fdt_getprop(fdt, cpus, "timebase-frequency",
                                   &len) : NULL;
    if (!prop || len != sizeof(*prop) ||
        fdt32_to_cpu(*prop) != SPACEMIT_K1_TIMEBASE_FREQ) {
        error_setg(errp, "MusePi Pro DTB must specify a 24 MHz timebase");
        return false;
    }

    for (hartid = 0; hartid < SPACEMIT_K1_NUM_HARTS; hartid++) {
        g_autofree char *node = g_strdup_printf("/cpus/cpu@%x", hartid);
        int offset = fdt_path_offset(fdt, node);
        const fdt32_t *reg;
        const char *device_type;
        const char *status;

        if (offset < 0) {
            error_setg(errp, "MusePi Pro DTB is missing hart %u", hartid);
            return false;
        }
        reg = fdt_getprop(fdt, offset, "reg", &len);
        if (!reg || len != sizeof(*reg) || fdt32_to_cpu(*reg) != hartid) {
            error_setg(errp, "MusePi Pro DTB hart %u has an invalid reg",
                       hartid);
            return false;
        }
        device_type = fdt_getprop(fdt, offset, "device_type", &len);
        if (!device_type || len != sizeof("cpu") ||
            strcmp(device_type, "cpu")) {
            error_setg(errp, "MusePi Pro DTB hart %u must have "
                       "device_type cpu", hartid);
            return false;
        }
        status = fdt_getprop(fdt, offset, "status", &len);
        if (status &&
            !((len == sizeof("okay") && !strcmp(status, "okay")) ||
              (len == sizeof("ok") && !strcmp(status, "ok")))) {
            error_setg(errp, "MusePi Pro DTB hart %u must be enabled",
                       hartid);
            return false;
        }
        riscv_isa_write_fdt(musepi_pro_hart(s, hartid), fdt, node);

    }

    fdt_for_each_subnode(cpu_child, fdt, cpus) {
        const char *name = fdt_get_name(fdt, cpu_child, NULL);
        int type_len;
        const char *device_type = fdt_getprop(fdt, cpu_child, "device_type",
                                              &type_len);

        if ((name && g_str_has_prefix(name, "cpu@")) ||
            (device_type && type_len == sizeof("cpu") &&
             !strcmp(device_type, "cpu"))) {
            cpu_count++;
        }
    }
    if (cpu_count != SPACEMIT_K1_NUM_HARTS) {
        error_setg(errp, "MusePi Pro DTB must describe exactly eight harts");
        return false;
    }

    plic = fdt_node_offset_by_compatible(fdt, -1, "spacemit,k1-plic");
    if (plic < 0 ||
        !musepi_pro_fdt_check_reg(fdt, plic, "PLIC", plic_map->base,
                                  plic_map->size, errp)) {
        if (plic < 0) {
            error_setg(errp, "MusePi Pro DTB is missing the K1 PLIC");
        }
        return false;
    }
    prop = fdt_getprop(fdt, plic, "riscv,ndev", &len);
    if (!prop || len != sizeof(*prop) || fdt32_to_cpu(*prop) != 159) {
        error_setg(errp, "MusePi Pro DTB PLIC must expose 159 sources");
        return false;
    }

    clint = fdt_node_offset_by_compatible(fdt, -1, "spacemit,k1-clint");
    if (clint < 0 ||
        !musepi_pro_fdt_check_reg(fdt, clint, "CLINT", clint_map->base,
                                  clint_map->size, errp)) {
        if (clint < 0) {
            error_setg(errp, "MusePi Pro DTB is missing the K1 CLINT");
        }
        return false;
    }

    uart0 = fdt_path_offset(fdt, MUSEPI_PRO_UART0_PATH);
    if (uart0 < 0) {
        error_setg(errp, "MusePi Pro DTB is missing UART0");
        return false;
    }
    if (fdt_node_check_compatible(fdt, uart0, "ns16550a") &&
        fdt_node_check_compatible(fdt, uart0, "spacemit,k1-uart")) {
        error_setg(errp, "MusePi Pro DTB UART0 must use a supported UART");
        return false;
    }
    if (!musepi_pro_fdt_check_reg(fdt, uart0, "UART0", uart0_map->base,
                                  uart0_map->size, errp)) {
        return false;
    }
    prop = fdt_getprop(fdt, uart0, "interrupts", &len);
    if (!prop || len != sizeof(*prop) ||
        fdt32_to_cpu(*prop) != SPACEMIT_K1_UART0_IRQ) {
        error_setg(errp, "MusePi Pro DTB UART0 must use interrupt 42");
        return false;
    }
    prop = fdt_getprop(fdt, uart0, "reg-shift", &len);
    if (!prop || len != sizeof(*prop) || fdt32_to_cpu(*prop) != 2) {
        error_setg(errp, "MusePi Pro DTB UART0 must use reg-shift 2");
        return false;
    }
    prop = fdt_getprop(fdt, uart0, "reg-io-width", &len);
    if (!prop || len != sizeof(*prop) || fdt32_to_cpu(*prop) != 4) {
        error_setg(errp, "MusePi Pro DTB UART0 must use 32-bit accesses");
        return false;
    }

    if (!musepi_pro_fdt_set_memory(machine, errp)) {
        return false;
    }

    if (fdt_path_offset(fdt, "/chosen") < 0 &&
        fdt_add_subnode(fdt, 0, "chosen") < 0) {
        error_setg(errp, "cannot add MusePi Pro /chosen node");
        return false;
    }

    uart0 = fdt_path_offset(fdt, MUSEPI_PRO_UART0_PATH);
    prop = fdt_getprop(fdt, uart0, "clock-frequency", &len);
    if (!prop || len != sizeof(*prop) ||
        fdt32_to_cpu(*prop) != SPACEMIT_K1_UART0_CLOCK_FREQ) {
        error_setg(errp, "MusePi Pro DTB UART0 must use a 1.8432 MHz clock");
        return false;
    }

    return true;
}

static void musepi_pro_map_memory(MusePiProMachineState *s)
{
    MachineState *machine = MACHINE(s);
    MemoryRegion *system_memory = get_system_memory();
    const MemMapEntry *low_dram =
        &musepi_pro_memmap[MUSEPI_PRO_DEV_LOW_DRAM];
    const MemMapEntry *high_dram =
        &musepi_pro_memmap[MUSEPI_PRO_DEV_HIGH_DRAM];
    uint64_t low_size = MIN(machine->ram_size, low_dram->size);
    uint64_t high_size = machine->ram_size - low_size;

    memory_region_init_alias(&s->low_ram, OBJECT(machine),
                             "musepi-pro.low-ram", machine->ram,
                             0, low_size);
    memory_region_add_subregion(system_memory, low_dram->base, &s->low_ram);

    if (high_size) {
        memory_region_init_alias(&s->high_ram, OBJECT(machine),
                                 "musepi-pro.high-ram", machine->ram,
                                 low_size, high_size);
        memory_region_add_subregion(system_memory, high_dram->base,
                                    &s->high_ram);
    }
}

static bool musepi_pro_validate_machine(MachineState *machine)
{
    const CpuTopology *smp = &machine->smp;

    if (machine->cpu_type &&
        strcmp(machine->cpu_type, TYPE_RISCV_CPU_BASE64)) {
        error_report("musepi-pro requires the generic rv64 CPU model");
        return false;
    }

    if (smp->cpus != SPACEMIT_K1_NUM_HARTS ||
        smp->max_cpus != SPACEMIT_K1_NUM_HARTS ||
        smp->sockets != 1 ||
        smp->clusters != SPACEMIT_K1_NUM_CLUSTERS ||
        smp->cores != SPACEMIT_K1_HARTS_PER_CLUSTER ||
        smp->threads != 1) {
        error_report("musepi-pro requires "
                     "cpus=8,sockets=1,clusters=2,cores=4,threads=1,maxcpus=8");
        return false;
    }

    if (machine->ram_size != MUSEPI_PRO_DEFAULT_RAM_SIZE &&
        machine->ram_size != MUSEPI_PRO_LARGE_RAM_SIZE) {
        error_report("musepi-pro supports 8 GiB or 16 GiB of RAM");
        return false;
    }

    return true;
}

static void spacemit_k1_soc_realize(DeviceState *dev, Error **errp)
{
    SpacemitK1SoCState *s = SPACEMIT_K1_SOC(dev);
    MachineState *machine = MACHINE(qdev_get_machine());
    const MemMapEntry *sram = &spacemit_k1_memmap[K1_DEV_SRAM];
    const MemMapEntry *uart0 = &spacemit_k1_memmap[K1_DEV_UART0];
    const MemMapEntry *plic = &spacemit_k1_memmap[K1_DEV_PLIC];
    const MemMapEntry *clint = &spacemit_k1_memmap[K1_DEV_CLINT];
    unsigned int cluster;
    g_autofree char *plic_hart_config = NULL;

    if (!memory_region_init_ram(&s->sram, OBJECT(dev), "spacemit-k1.sram",
                                sram->size, errp)) {
        return;
    }
    memory_region_add_subregion(get_system_memory(), sram->base, &s->sram);

    for (cluster = 0; cluster < SPACEMIT_K1_NUM_CLUSTERS; cluster++) {
        qdev_prop_set_string(DEVICE(&s->cpus[cluster]), "cpu-type",
                             machine->cpu_type);
        if (!sysbus_realize(SYS_BUS_DEVICE(&s->cpus[cluster]), errp)) {
            return;
        }
    }

    for (cluster = 0; cluster < SPACEMIT_K1_NUM_CLUSTERS; cluster++) {
        if (!qdev_realize(DEVICE(&s->clusters[cluster]), NULL, errp)) {
            return;
        }
    }

    plic_hart_config = riscv_plic_hart_config_string(SPACEMIT_K1_NUM_HARTS);
    s->plic = sifive_plic_create(get_system_memory(),
        plic->base, plic_hart_config, SPACEMIT_K1_NUM_HARTS, 0,
        SPACEMIT_K1_PLIC_NUM_SOURCES,
        SPACEMIT_K1_PLIC_NUM_PRIORITIES,
        0x0, 0x1000, 0x2000, 0x80, 0x200000, 0x1000,
        plic->size);

    s->swi = riscv_aclint_swi_create(get_system_memory(), clint->base, 0,
                                     SPACEMIT_K1_NUM_HARTS, false);
    s->mtimer = riscv_aclint_mtimer_create(get_system_memory(),
        clint->base + RISCV_ACLINT_SWI_SIZE,
        RISCV_ACLINT_DEFAULT_MTIMER_SIZE, 0, SPACEMIT_K1_NUM_HARTS,
        RISCV_ACLINT_DEFAULT_MTIMECMP, RISCV_ACLINT_DEFAULT_MTIME,
        SPACEMIT_K1_TIMEBASE_FREQ, true);

    memory_region_init(&s->uart0_mem, OBJECT(dev), "spacemit-k1.uart0",
                       uart0->size);
    memory_region_add_subregion(get_system_memory(), uart0->base,
                                &s->uart0_mem);
    s->uart0 = serial_mm_init(
        &s->uart0_mem, 0, 2,
        qdev_get_gpio_in(s->plic, SPACEMIT_K1_UART0_IRQ),
        115200, serial_hd(0), DEVICE_LITTLE_ENDIAN);
}

static void musepi_pro_machine_init(MachineState *machine)
{
    MusePiProMachineState *s = MUSEPI_PRO_MACHINE(machine);
    const MemMapEntry *low_dram =
        &musepi_pro_memmap[MUSEPI_PRO_DEV_LOW_DRAM];
    const MemMapEntry *sram = &spacemit_k1_memmap[K1_DEV_SRAM];
    RISCVBootInfo boot_info;
    hwaddr firmware_load_addr = 0;
    hwaddr firmware_end_addr;
    hwaddr fdt_load_addr = 0;
    uint64_t kernel_entry = 0;
    Error *local_err = NULL;

    if (!musepi_pro_validate_machine(machine)) {
        exit(EXIT_FAILURE);
    }

    musepi_pro_map_memory(s);
    if (!qdev_realize(DEVICE(&s->soc), NULL, &local_err)) {
        error_report_err(local_err);
        exit(EXIT_FAILURE);
    }

    riscv_boot_info_init_discontig_mem(
        &boot_info, &s->soc.cpus[0], low_dram->base, low_dram->size);

    if (machine->dtb) {
        machine->fdt = load_device_tree(machine->dtb, &s->fdt_size);
        if (!machine->fdt) {
            error_report("failed to load MusePi Pro device tree");
            exit(EXIT_FAILURE);
        }
        if (!musepi_pro_validate_fdt(s, &local_err)) {
            error_report_err(local_err);
            exit(EXIT_FAILURE);
        }
    } else if (machine->kernel_filename || !machine->firmware ||
               strcmp(machine->firmware, "none")) {
        error_report("musepi-pro firmware and Linux boot require -dtb");
        exit(EXIT_FAILURE);
    }

    firmware_end_addr = riscv_find_and_load_firmware(
        machine, &boot_info, riscv_default_firmware_name(&s->soc.cpus[0]),
        &firmware_load_addr, NULL);
    if (firmware_end_addr > low_dram->base + low_dram->size ||
        firmware_end_addr < firmware_load_addr) {
        error_report("MusePi Pro firmware must fit in the low 2 GiB RAM bank");
        exit(EXIT_FAILURE);
    }

    if (machine->kernel_filename) {
        if (machine->firmware && !strcmp(machine->firmware, "none")) {
            error_report("musepi-pro Linux boot requires OpenSBI firmware");
            exit(EXIT_FAILURE);
        }
        riscv_load_kernel(machine, &boot_info,
                          MAX(riscv_calc_kernel_start_addr(&boot_info,
                                                           firmware_end_addr),
                              low_dram->base),
                          true, NULL);
        if (boot_info.image_low_addr < firmware_end_addr ||
            boot_info.image_high_addr > low_dram->base + low_dram->size ||
            boot_info.image_high_addr < boot_info.image_low_addr) {
            error_report("MusePi Pro Linux image overlaps firmware or "
                         "does not fit in the low RAM bank");
            exit(EXIT_FAILURE);
        }
        if (boot_info.initrd_size &&
            (boot_info.initrd_start < boot_info.image_high_addr ||
             boot_info.initrd_start + boot_info.initrd_size >
                 low_dram->base + low_dram->size ||
             boot_info.initrd_start + boot_info.initrd_size <
                 boot_info.initrd_start)) {
            error_report("MusePi Pro initrd overlaps the Linux image or "
                         "does not fit in the low RAM bank");
            exit(EXIT_FAILURE);
        }
        kernel_entry = boot_info.image_low_addr;
    }

    if (machine->fdt) {
        fdt_load_addr = riscv_compute_fdt_addr(
            low_dram->base, low_dram->size, machine, &boot_info);
        if (fdt_load_addr + fdt_totalsize(machine->fdt) >
                low_dram->base + low_dram->size) {
            error_report("MusePi Pro DTB does not fit in the low RAM bank");
            exit(EXIT_FAILURE);
        }
        if ((boot_info.kernel_size &&
             boot_info.image_high_addr > fdt_load_addr) ||
            (boot_info.initrd_size &&
             boot_info.initrd_start + boot_info.initrd_size >
                 fdt_load_addr)) {
            error_report("MusePi Pro DTB overlaps the Linux image or initrd");
            exit(EXIT_FAILURE);
        }
        riscv_load_fdt(fdt_load_addr, machine->fdt);
    }

    riscv_setup_rom_reset_vec(machine, &s->soc.cpus[0], firmware_load_addr,
                              sram->base, sram->size,
                              kernel_entry, fdt_load_addr);
}

static void musepi_pro_machine_instance_init(Object *obj)
{
    MusePiProMachineState *s = MUSEPI_PRO_MACHINE(obj);
    MachineState *machine = MACHINE(obj);

    object_initialize_child(obj, "soc", &s->soc, TYPE_SPACEMIT_K1_SOC);
    machine->smp.cpus = SPACEMIT_K1_NUM_HARTS;
    machine->smp.max_cpus = SPACEMIT_K1_NUM_HARTS;
    machine->smp.sockets = 1;
    machine->smp.clusters = SPACEMIT_K1_NUM_CLUSTERS;
    machine->smp.cores = SPACEMIT_K1_HARTS_PER_CLUSTER;
    machine->smp.threads = 1;
}

static void spacemit_k1_soc_instance_init(Object *obj)
{
    SpacemitK1SoCState *s = SPACEMIT_K1_SOC(obj);
    unsigned int cluster;

    for (cluster = 0; cluster < SPACEMIT_K1_NUM_CLUSTERS; cluster++) {
        g_autofree char *cluster_name = g_strdup_printf("cluster%u", cluster);

        object_initialize_child(obj, cluster_name, &s->clusters[cluster],
                                TYPE_CPU_CLUSTER);
        object_initialize_child(OBJECT(&s->clusters[cluster]), "cpus",
                                &s->cpus[cluster], TYPE_RISCV_HART_ARRAY);
        qdev_prop_set_uint32(DEVICE(&s->clusters[cluster]), "cluster-id",
                             cluster);
        qdev_prop_set_uint32(DEVICE(&s->cpus[cluster]), "num-harts",
                             SPACEMIT_K1_HARTS_PER_CLUSTER);
        qdev_prop_set_uint32(DEVICE(&s->cpus[cluster]), "hartid-base",
                             cluster * SPACEMIT_K1_HARTS_PER_CLUSTER);
        qdev_prop_set_uint64(DEVICE(&s->cpus[cluster]), "resetvec",
                             spacemit_k1_memmap[K1_DEV_SRAM].base);
    }
}

static void musepi_pro_machine_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);
    static const char *const valid_cpu_types[] = {
        TYPE_RISCV_CPU_BASE64,
        NULL,
    };

    mc->desc = "SpacemiT MusePi Pro (K1 Linux boot subset)";
    mc->init = musepi_pro_machine_init;
    mc->min_cpus = SPACEMIT_K1_NUM_HARTS;
    mc->max_cpus = SPACEMIT_K1_NUM_HARTS;
    mc->default_cpus = SPACEMIT_K1_NUM_HARTS;
    mc->default_cpu_type = TYPE_RISCV_CPU_BASE64;
    mc->valid_cpu_types = valid_cpu_types;
    mc->default_ram_size = MUSEPI_PRO_DEFAULT_RAM_SIZE;
    mc->default_ram_id = "musepi-pro.ram";
    mc->smp_props.clusters_supported = true;
}

static const TypeInfo musepi_pro_machine_type = {
    .name = TYPE_MUSEPI_PRO_MACHINE,
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(MusePiProMachineState),
    .instance_init = musepi_pro_machine_instance_init,
    .class_init = musepi_pro_machine_class_init,
};

static void spacemit_k1_soc_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = spacemit_k1_soc_realize;
    dc->user_creatable = false;
}

static const TypeInfo spacemit_k1_soc_type = {
    .name = TYPE_SPACEMIT_K1_SOC,
    .parent = TYPE_DEVICE,
    .instance_size = sizeof(SpacemitK1SoCState),
    .instance_init = spacemit_k1_soc_instance_init,
    .class_init = spacemit_k1_soc_class_init,
};

static void musepi_pro_machine_register_types(void)
{
    type_register_static(&spacemit_k1_soc_type);
    type_register_static(&musepi_pro_machine_type);
}

type_init(musepi_pro_machine_register_types)
