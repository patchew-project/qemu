/*
 * i.MX 95 SoC Implementation
 *
 * Copyright 2025 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * Based on hw/arm/fsl-imx8mp.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "system/address-spaces.h"
#include "system/physmem.h"
#include "hw/arm/bsa.h"
#include "hw/arm/fsl-imx95.h"
#include "hw/intc/arm_gicv3.h"
#include "hw/intc/arm_gicv3_its_common.h"
#include "hw/misc/unimp.h"
#include "hw/core/boards.h"
#include "system/system.h"
#include "target/arm/cpu-qom.h"
#include "kvm_arm.h"
#include "qapi/error.h"
#include "qobject/qlist.h"

#define MHz     (1000000ULL)
#define FSL_IMX95_NS_TO_S(addr) (((hwaddr)addr) | (1 << 28))

/* The M7 is not yet modelled */
#define FSL_IMX95_MU_NO_IRQ (-1)

/**
 * These addresses are from the A55 core's perspective.
 * Some of them are aliased for the M33 (see below)
 */
static const MemMapEntry fsl_imx95_memmap[] = {
        [FSL_IMX95_DRAM] = {FSL_IMX95_RAM_START, FSL_IMX95_RAM_SIZE_MAX},
        [FSL_IMX95_M33_BOOT_ROM] = {0x100000, 256 * KiB },
        [FSL_IMX95_M33_CODE_TCM] = {0x20180000, 512 * KiB},
        [FSL_IMX95_M33_SYSTEM_TCM] = {0x20200000, 512 * KiB},
        [FSL_IMX95_M7_ITCM] = {0x203C0000, 512 * KiB},
        [FSL_IMX95_OCRAM] = {0x20480000, 352 * KiB},

        /* AIPS-2 start */
        [FSL_IMX95_EDMA_5_2] = {0x42000000, 0x420000},
        [FSL_IMX95_BLKCTRL_WAKEUPMIX1] = {0x42420000, 64 * KiB},
        [FSL_IMX95_MU_7_A] = {0x42430000, 64 * KiB},     /* A55 core */
        [FSL_IMX95_MU_7_B] = {0x42440000, 64 * KiB},     /* M7 core */
        [FSL_IMX95_MU_8_A] = {0x42730000, 64 * KiB},     /* A55 core */
        [FSL_IMX95_MU_8_B] = {0x42740000, 64 * KiB},     /* M7 core */
        [FSL_IMX95_SEMA42_2] = {0x42450000, 64 * KiB},
        [FSL_IMX95_WAKEUP_TRDC_MGR_2] = {0x42460000, 64 * KiB},
        [FSL_IMX95_WAKEUP_TRDC_MEM_CHECK_2] = {0x42470000, 64 * KiB},
        [FSL_IMX95_LPWDOG_3] = {0x42490000, 64 * KiB},
        [FSL_IMX95_LPWDOG_4] = {0x424A0000, 64 * KiB},
        [FSL_IMX95_LPWDOG_5] = {0x424B0000, 64 * KiB},
        [FSL_IMX95_LPTPM_3] = {0x424E0000, 64 * KiB},
        [FSL_IMX95_LPTPM_4] = {0x424F0000, 64 * KiB},
        [FSL_IMX95_LPTPM_5] = {0x42500000, 64 * KiB},
        [FSL_IMX95_LPTPM_6] = {0x42510000, 64 * KiB},
        [FSL_IMX95_LPI2C_3] = {0x42530000, 64 * KiB},
        [FSL_IMX95_LPI2C_4] = {0x42540000, 64 * KiB},
        [FSL_IMX95_LPSPI_3] = {0x42550000, 64 * KiB},
        [FSL_IMX95_LPSPI_4] = {0x42560000, 64 * KiB},
        [FSL_IMX95_LPUART_3] = {0x42570000, 64 * KiB},
        [FSL_IMX95_LPUART_4] = {0x42580000, 64 * KiB},
        [FSL_IMX95_LPUART_5] = {0x42590000, 64 * KiB},
        [FSL_IMX95_LPUART_6] = {0x425A0000, 64 * KiB},
        [FSL_IMX95_LPUART_7] = {0x42690000, 64 * KiB},
        [FSL_IMX95_LPUART_8] = {0x426A0000, 64 * KiB},
        [FSL_IMX95_LPI2C_5] = {0x426B0000, 64 * KiB},
        [FSL_IMX95_LPI2C_6] = {0x426C0000, 64 * KiB},
        [FSL_IMX95_LPI2C_7] = {0x426D0000, 64 * KiB},
        [FSL_IMX95_LPI2C_8] = {0x426E0000, 64 * KiB},
        [FSL_IMX95_LPSPI_5] = {0x426F0000, 64 * KiB},
        [FSL_IMX95_LPSPI_6] = {0x42700000, 64 * KiB},
        [FSL_IMX95_LPSPI_7] = {0x42710000, 64 * KiB},
        [FSL_IMX95_LPSPI_8] = {0x42720000, 64 * KiB},
        /* AIPS-2 end */

        /* AIPS-3 start */
        [FSL_IMX95_WAKEUP_TRDC_MGR_3] = {0x42810000, 64 * KiB},
        [FSL_IMX95_USDHC_1] = {0x42850000, 64 * KiB},
        [FSL_IMX95_USDHC_2] = {0x42860000, 64 * KiB},
        [FSL_IMX95_USDHC_3] = {0x428B0000, 64 * KiB},
        /* AIPS-3 end */

        [FSL_IMX95_ELE_ISP_AP] = {0x43800000, 64 * KiB},
        [FSL_IMX95_GPIO2] = {0x43810000, 64 * KiB},
        [FSL_IMX95_GPIO3] = {0x43820000, 64 * KiB},
        [FSL_IMX95_GPIO4] = {0x43840000, 64 * KiB},
        [FSL_IMX95_GPIO5] = {0x43850000, 64 * KiB},
        [FSL_IMX95_NOC_MAIN] = {0x43900000, 64 * KiB},

        /* AIPS-1 start */
        [FSL_IMX95_EDMA_3_1] = {0x44000000, 2048 * KiB},
        [FSL_IMX95_BLKCTRL_NS_AON_1] = {0x44210000, 64 * KiB},
        [FSL_IMX95_SYS_CTR_CTRLBASE] = {0x44290000, 64 * KiB},
        [FSL_IMX95_SYS_CTR_CMPBASE] = {0x442A0000, 64 * KiB},
        [FSL_IMX95_SYS_CTR_RDBASE] = {0x442B0000, 64 * KiB},
        [FSL_IMX95_LPWDOG_1] = {0x442D0000, 64 * KiB},
        [FSL_IMX95_LPWDOG_2] = {0x442E0000, 64 * KiB},
        [FSL_IMX95_MU_1_A] = {0x44220000, 64 * KiB},     /* A55 core */
        [FSL_IMX95_MU_1_B] = {0x44230000, 64 * KiB},     /* M33 core */
        [FSL_IMX95_AON_TRDC_MGR1] = {0x44270000, 64 * KiB},
        [FSL_IMX95_AON_TRDC_MC1] = {0x44280000, 64 * KiB},
        [FSL_IMX95_LPTPM_1] = {0x44310000, 64 * KiB},
        [FSL_IMX95_LPTPM_2] = {0x44320000, 64 * KiB},
        [FSL_IMX95_LPI2C_1] = {0x44340000, 64 * KiB},
        [FSL_IMX95_LPI2C_2] = {0x44350000, 64 * KiB},
        [FSL_IMX95_LPSPI_1] = {0x44360000, 64 * KiB},
        [FSL_IMX95_LPSPI_2] = {0x44370000, 64 * KiB},
        [FSL_IMX95_LPUART_1] = {0x44380000, 64 * KiB},   /* used by Linux */
        [FSL_IMX95_LPUART_2] = {0x44390000, 64 * KiB},   /* used by SM */
        [FSL_IMX95_IOMUXC_1] = {0x443C0000, 64 * KiB},
        [FSL_IMX95_M33_CACHE_CTRL] = {0x44400000, 64 * KiB},
        [FSL_IMX95_ADC_1] = {0x44530000, 64 * KiB},
        [FSL_IMX95_EIM_A] = {0x44550000, 64 * KiB},
        [FSL_IMX95_ERM_A] = {0x44560000, 64 * KiB},
        [FSL_IMX95_VFCCU] = {0x44570000, 64 * KiB},
        [FSL_IMX95_VFCCU_FH0] = {0x44570000 + 0x140000, 64 * KiB},
        [FSL_IMX95_MU_2_A] = {0x445B0000, 64 * KiB},     /* A55 core */
        [FSL_IMX95_MU_2_B] = {0x445C0000, 64 * KiB},     /* M33 core */
        [FSL_IMX95_MU_3_A] = {0x445D0000, 64 * KiB},     /* A55 core */
        [FSL_IMX95_MU_3_B] = {0x445E0000, 64 * KiB},     /* M33 core */
        [FSL_IMX95_MU_4_A] = {0x445F0000, 64 * KiB},     /* A55 core */
        [FSL_IMX95_MU_4_B] = {0x44600000, 64 * KiB},     /* M33 core */
        [FSL_IMX95_MU_5_A] = {0x44610000, 64 * KiB},     /* M7 core */
        [FSL_IMX95_MU_5_B] = {0x44620000, 64 * KiB},     /* M33 core */
        [FSL_IMX95_MU_6_A] = {0x44630000, 64 * KiB},     /* unused */
        [FSL_IMX95_MU_6_B] = {0x44640000, 64 * KiB},     /* M33 but unused */
        [FSL_IMX95_BBNSM] = {0x44440000, 64 * KiB},
        [FSL_IMX95_CCM] = {0x44450000, 64 * KiB},
        [FSL_IMX95_SRC] = {0x44460000, 64 * KiB},
        [FSL_IMX95_GPC] = {0x44470000, 64 * KiB},
        [FSL_IMX95_ANA_PLLS] = {0x44480000, 64 * KiB},
        [FSL_IMX95_BLKCTRL_S_AON_2] = {0x444F0000, 64 * KiB},
        /* AIPS-1 end */

        [FSL_IMX95_FUSES] = {0x47510000, 64 * KiB},
        [FSL_IMX95_V2X] = {0x47300000, 512 * KiB},
        [FSL_IMX95_GPIO1] = {0x47400000, 64 * KiB},
        [FSL_IMX95_FLEXSPI_1_RX_FIFO] = {0x47420000, 0.5 * KiB},
        [FSL_IMX95_FLEXSPI_1_TX_FIFO] = {0x47430000, 1 * KiB},
        [FSL_IMX95_ELE_AHB_TARGET] = {0x47500000, 512 * KiB},
        [FSL_IMX95_GIC_DIST] = {0x48000000, 0x10000},
        [FSL_IMX95_GIC_MSI] = {0x48040000, 0x20000},
        [FSL_IMX95_GIC_REDIST] = {0x48060000, 0xc0000},

        /* AIPS-4 start */
        [FSL_IMX95_AIPS4] = {0x49000000, 8192 * KiB},
        /* AIPS-4 end */

        [FSL_IMX95_M7_CPUWAIT] = {0x4A030000, 64 * KiB},
        [FSL_IMX95_M7_LSTCU] = {0x4A050000, 64 * KiB},
        [FSL_IMX95_M7_EIM] = {0x4A060000, 64 * KiB},
        [FSL_IMX95_M7_ERM] = {0x4A070000, 64 * KiB},
        [FSL_IMX95_M7_CMU1] = {0x4A080000, 64 * KiB},
        [FSL_IMX95_M7_CMU2] = {0x4A090000, 64 * KiB},
        [FSL_IMX95_M7_MCM] = {0x4A0A0000, 64 * KiB},
        [FSL_IMX95_A55_CPUWAIT] = {0x4A430000, 64 * KiB},
        [FSL_IMX95_A55_TEMPSENSE] = {0x4A440000, 64 * KiB},
        [FSL_IMX95_NPU_LSTCU] = {0x4A850000, 64 * KiB},
        [FSL_IMX95_NPU_EIM] = {0x4A860000, 64 * KiB},
        [FSL_IMX95_NPU_ERM] = {0x4A870000, 64 * KiB},
        [FSL_IMX95_NEUTRON_SRAM] = {0x4AA00000, 1024 * KiB},
        [FSL_IMX95_NEUTRON_CTRL] = {0x4AB00000, 128 * KiB},
        [FSL_IMX95_BLK_CTRL_CAMERA] = {0x4AC10000, 64 * KiB},
        [FSL_IMX95_CAMERA_TROUT] = {0x4AC30000, 64 * KiB},
        [FSL_IMX95_CAMERA_TRDC_MANAGER] = {0x4AC40000, 64 * KiB},
        [FSL_IMX95_CAMERA_TRDC_MEM_CHECK] = {0x4AC50000, 64 * KiB},
        [FSL_IMX95_CAMERA_MU_1_A] = {0x4AC60000, 64 * KiB},
        [FSL_IMX95_CAMERA_MU_2_A] = {0x4AC70000, 64 * KiB},
        [FSL_IMX95_CAMERA_MU_3_A] = {0x4AC80000, 64 * KiB},
        [FSL_IMX95_CAMERA_MU_4_A] = {0x4AC90000, 64 * KiB},
        [FSL_IMX95_CAMERA_MU_5_A] = {0x4ACA0000, 64 * KiB},
        [FSL_IMX95_CAMERA_MU_6_A] = {0x4ACB0000, 64 * KiB},
        [FSL_IMX95_CAMERA_MU_7_A] = {0x4ACC0000, 64 * KiB},
        [FSL_IMX95_CAMERA_MU_8_A] = {0x4ACD0000, 64 * KiB},
        [FSL_IMX95_CAMERA_MU_9_A] = {0x4ACE0000, 64 * KiB},
        [FSL_IMX95_DSI] = {0x4ACF0000, 64 * KiB},
        [FSL_IMX95_ISI] = {0x4AD50000, 512 * KiB},
        [FSL_IMX95_NOC_CAMERA] = {0x4AFF0000, 64 * KiB},
        [FSL_IMX95_BLK_CTRL_DISPLAY] = {0x4B010000, 64 * KiB},
        [FSL_IMX95_DISPLAY_TROUT] = {0x4B030000, 64 * KiB},
        [FSL_IMX95_DISPLAY_TRDC_MANAGER] = {0x4B040000, 64 * KiB},
        [FSL_IMX95_DISPLAY_TRDC_MEM_CHECK] = {0x4B050000, 64 * KiB},
        [FSL_IMX95_DISPLAY_IRQ_STEER] = {0x4B0B0000, 64 * KiB},
        [FSL_IMX95_BLK_CTRL_HSIO] = {0x4C010000, 64 * KiB},
        [FSL_IMX95_HSIO_TROUT] = {0x4C030000, 64 * KiB},
        [FSL_IMX95_HSIO_TRDC_MANAGER] = {0x4C040000, 64 * KiB},
        [FSL_IMX95_HSIO_TRDC_MEM_CHECK] = {0x4C050000, 64 * KiB},
        [FSL_IMX95_USB_1_CTRL] = {0x4C100000, 1024 * KiB},
        [FSL_IMX95_USB_2_CTRL] = {0x4C200000, 1024 * KiB},
        [FSL_IMX95_PCIE_1_CTRL] = {0x4C300000, 256 * KiB},
        [FSL_IMX95_PCIE_2_CTRL] = {0x4C380000, 256 * KiB},
        [FSL_IMX95_PCIE_1_PHY] = {0x4C340000, 256 * KiB},
        [FSL_IMX95_PCIE_2_PHY] = {0x4C3C0000, 256 * KiB},
        [FSL_IMX95_BLK_CTRL_VPU] = {0x4C410000, 64 * KiB},
        [FSL_IMX95_VPU_TROUT] = {0x4C430000, 64 * KiB},
        [FSL_IMX95_VPU_TRDC_MANAGER] = {0x4C440000, 64 * KiB},
        [FSL_IMX95_VPU_TRDC_MEM_CHECK] = {0x4C450000, 64 * KiB},
        [FSL_IMX95_NOC_VPU] = {0x4C600000, 64 * KiB},
        [FSL_IMX95_BLK_CTRL_NETC] = {0x4C810000, 64 * KiB},
        [FSL_IMX95_NETC_TROUT] = {0x4C830000, 64 * KiB},
        [FSL_IMX95_NETC_TRDC_MANAGER] = {0x4C840000, 64 * KiB},
        [FSL_IMX95_NETC_TRDC_MEM_CHECK] = {0x4C850000, 64 * KiB},
        [FSL_IMX95_DDRC] = {0x4E080000, 64 * KiB},
        [FSL_IMX95_DDRC_PERFMON] = {0x4E090000, 64 * KiB},
        [FSL_IMX95_DDR_PHY] = {0x4E800000, 8192 * KiB},
};


/**
 * Some memory regions have different addresses from the M33 core's
 * perspective. These are the NS addresses. An offset is added for
 * the secure addresses.
 */
static const MemMapEntry fsl_imx95_memmap_m33_alias[] = {
    [FSL_IMX95_M33_BOOT_ROM] = {0x0, 256 * KiB },

    /* first 32MiB of DRAM are aliased here */
    [FSL_IMX95_DRAM] = {0x0C000000, 32 * MiB},
    [FSL_IMX95_M33_CODE_TCM] = {0x0FF80000, 512 * KiB},
    [FSL_IMX95_M33_SYSTEM_TCM] = {0x20000000, 512 * KiB},
};

/**
 * There are some memory regions that are mapped in multiple places (the A55
 * and M33 see the memory map differently). Map the regions in both places and
 * with both the S and NS addresses.
 *
 * For now the memory contents are not mirrored in every address space, an
 * IOMMU is needed for address translation/redirection. This just makes the
 * memory available to the cores so exceptions are not issued for
 * invalid access.
 */
static void fsl_imx95_map_memory(const char *basename,
                                 enum FslImx9MemoryRegions region,
                                 MemoryRegion mr[N_CORES][N_SEC_STATES],
                                 bool is_rom, Error **errp, FslImx95State *s)
{
    int i, j;
    hwaddr base = fsl_imx95_memmap[region].base;

    for (i = 0; i < N_CORES; i++) {
        base = i ? fsl_imx95_memmap_m33_alias[region].base : base;

        for (j = 0; j < N_SEC_STATES; j++) {
            g_autofree char *name = g_strdup_printf("%s[%d][%s]", basename,
                                                    i, j ? "S" : "NS");

            base = j ? FSL_IMX95_NS_TO_S(base) : base;

            if (is_rom) {
                if (!memory_region_init_rom(&mr[i][j], OBJECT(s), name,
                                    fsl_imx95_memmap[region].size,
                                    errp)) {
                    return;
                }
            } else {
                if (!memory_region_init_ram(&mr[i][j], OBJECT(s), name,
                                    fsl_imx95_memmap[region].size,
                                    errp)) {
                    return;
                }
            }

            memory_region_add_subregion(get_system_memory(), base, &mr[i][j]);
        }
    }
}

/**
 *  Helper to map ram memory in both S and NS addresses
 */
static void fsl_imx95_map_ram(const char *basename,
                              enum FslImx9MemoryRegions region,
                              MemoryRegion mr[N_SEC_STATES], Error **errp,
                              FslImx95State *s)
{
    int j;
    hwaddr base = fsl_imx95_memmap[region].base;

    for (j = 0; j < N_SEC_STATES; j++) {
        g_autofree char *name = g_strdup_printf("%s[%s]", basename,
                                                    j ? "S" : "NS");

        base = j ? FSL_IMX95_NS_TO_S(base) : base;

        if (!memory_region_init_ram(&mr[j], OBJECT(s), name,
                                    fsl_imx95_memmap[region].size,
                                    errp)) {
            return;
        }

        memory_region_add_subregion(get_system_memory(), base, &mr[j]);
    }
}

/**
 *  Write the DDRC configuration to memory (in case any SW component wants
 *  to find out, for example, the memory size - here set to 2GB).
 */
static void fsl_imx95_write_ddrc_cfg(FslImx95State *s)
{
    int i;

    static const struct ddrc_cfg_param {
            uint64_t addr;
            uint64_t value;
    } ddrc_cfg[] = {
            /** Initialize DDRC registers to signal RAM of 2GB **/
            /* CS0_BNDS */
            { 0x4e080000, 0x008000bf },
            /* CS1_BNDS */
            { 0x4e080008, 0x00c000ff },
   };

    for (i = 0; i < ARRAY_SIZE(ddrc_cfg); i++) {
        physical_memory_write(ddrc_cfg[i].addr, &ddrc_cfg[i].value, 8);
        physical_memory_write(FSL_IMX95_NS_TO_S(ddrc_cfg[i].addr),
                                  &ddrc_cfg[i].value, 8);
    }
}

static void create_its(FslImx95State *s)
{
    DeviceState *dev;

    dev = qdev_new(its_class_name());

    object_property_set_link(OBJECT(dev), "parent-gicv3", OBJECT(&s->gic),
                             &error_abort);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0,
                    fsl_imx95_memmap[FSL_IMX95_GIC_MSI].base);
}

static void fsl_imx95_init_a55_cpus(FslImx95State *s)
{
    MachineState *ms = MACHINE(qdev_get_machine());
    int core_count = MAX(1, MIN(ms->smp.cpus - 1, FSL_IMX95_NUM_CPUS));
    int i;

    object_initialize_child(OBJECT(s), "a-cluster", &s->a_cluster,
                            TYPE_CPU_CLUSTER);

    for (i = 0; i < core_count; i++) {
        object_initialize_child(OBJECT(&s->a_cluster),
                                "a55_[*]", &s->cpu[i],
                                ARM_CPU_TYPE_NAME("cortex-a55"));
    }
}

static void fsl_imx95_realize_a55_cpus(FslImx95State *s)
{
    MachineState *ms = MACHINE(qdev_get_machine());
    int core_count = MAX(1, MIN(ms->smp.cpus - 1, FSL_IMX95_NUM_CPUS));
    Object *obj;
    int i;

    qdev_prop_set_uint32(DEVICE(&s->a_cluster), "cluster-id", 0);

    for (i = 0; i < core_count; i++) {
        obj = OBJECT(&s->cpu[i]);

        if (core_count > 1) {
            object_property_set_int(obj, "reset-cbar",
                                    fsl_imx95_memmap[FSL_IMX95_GIC_DIST].base,
                                    &error_abort);
        }

        /*
         * CNTFID0 base frequency in Hz of system counter
         */
        object_property_set_int(obj, "cntfrq", 24 * MHz,
                                &error_abort);

        /* All CPUs start in powered-down state, need to be kicked by SM */
        object_property_set_bool(obj, "start-powered-off", true,
                                 &error_abort);

        object_property_set_int(obj, "core-count", 1,
                                &error_abort);
        object_property_set_uint(obj, "mp-affinity", i << ARM_AFF1_SHIFT,
                                 &error_abort);
        object_property_set_link(obj, "memory", OBJECT(get_system_memory()),
                                 &error_abort);
        qdev_realize(DEVICE(obj), NULL, &error_fatal);
    }

    qdev_realize(DEVICE(&s->a_cluster), NULL, &error_fatal);
}

static void fsl_imx95_init_clks(FslImx95State *s)
{
    s->m_sysclk = qdev_init_clock_in(DEVICE(s), "m_sysclk", NULL, NULL, 0);
    s->sysclk = qdev_init_clock_in(DEVICE(s), "sysclk", NULL, NULL, 0);

    clock_set_hz(s->sysclk, 333 * MHz);

    qdev_connect_clock_in(DEVICE(s), "m_sysclk", s->sysclk);
}

static void fsl_imx95_init_m33(FslImx95State *s)
{
    fsl_imx95_init_clks(s);

    object_initialize_child(OBJECT(s), "m-cluster", &s->m_cluster,
                            TYPE_CPU_CLUSTER);

    object_initialize_child(OBJECT(&s->m_cluster),
                            "m33", &s->m33_core,
                            TYPE_ARMV7M);
}

static void fsl_imx95_realize_m33(FslImx95State *s)
{
    qdev_prop_set_uint32(DEVICE(&s->m_cluster), "cluster-id", 1);

    object_property_set_bool(OBJECT(&s->m33_core), "start-powered-off",
                             false, &error_abort);
    qdev_prop_set_string(DEVICE(&s->m33_core), "cpu-type",
                         ARM_CPU_TYPE_NAME("cortex-m33"));
    qdev_prop_set_uint32(DEVICE(&s->m33_core), "num-irq", FSL_IMX95_NUM_IRQS);
    qdev_connect_clock_in(DEVICE(&s->m33_core), "refclk", s->m_sysclk);
    qdev_connect_clock_in(DEVICE(&s->m33_core), "cpuclk", s->m_sysclk);
    object_property_set_link(OBJECT(&s->m33_core), "memory",
                             OBJECT(get_system_memory()), &error_abort);
    sysbus_realize(SYS_BUS_DEVICE(&s->m33_core), &error_fatal);
    qdev_realize(DEVICE(&s->m_cluster), NULL, &error_fatal);
}

static void fsl_imx95_init(Object *obj)
{
    FslImx95State *s = FSL_IMX95(obj);
    int i;

    /*
     *  A55 cluster - has to be first, so that the CPU affinity
     *  matches the one declared in the dts
     */
    fsl_imx95_init_a55_cpus(s);

    /* M33 */
    fsl_imx95_init_m33(s);

    object_initialize_child(obj, "gic", &s->gic, TYPE_ARM_GICV3);

    object_initialize_child(obj, "ccm", &s->ccm, TYPE_IMX95_CCM);
    object_initialize_child(obj, "analog", &s->analog, TYPE_IMX95_ANALOG);
    object_initialize_child(obj, "src", &s->src, TYPE_IMX95_SRC);

    for (i = 0; i < FSL_IMX95_NUM_MUS; i++) {
        g_autofree char *name = g_strdup_printf("mu%d", i + 1);
        object_initialize_child(obj, name, &s->mu[i], TYPE_IMX_MU);
    }

    for (i = 0; i < FSL_IMX95_NUM_LPUARTS; i++) {
        g_autofree char *name = g_strdup_printf("lpuart%d", i + 1);
        object_initialize_child(obj, name, &s->uart[i], TYPE_IMX_LPUART);
    }

    for (i = 0; i < FSL_IMX95_NUM_LPWDTS; i++) {
        g_autofree char *name = g_strdup_printf("lpwdt%d", i + 1);
        object_initialize_child(obj, name, &s->wdt[i], TYPE_IMX_LPWDT);
    }

    for (i = 0; i < FSL_IMX95_NUM_USDHCS; i++) {
        g_autofree char *name = g_strdup_printf("usdhc%d", i + 1);
        object_initialize_child(obj, name, &s->usdhc[i], TYPE_IMX_USDHC);
    }
}

static void fsl_imx95_realize(DeviceState *dev, Error **errp)
{
    MachineState *ms = MACHINE(qdev_get_machine());
    FslImx95State *s = FSL_IMX95(dev);
    DeviceState *gicdev = DEVICE(&s->gic);

    int i, j;
    int a_cores = MAX(1, MIN(ms->smp.cpus - 1, FSL_IMX95_NUM_CPUS));

    /* A55 cluster */
    fsl_imx95_realize_a55_cpus(s);

    /* M33 core */
    fsl_imx95_realize_m33(s);

    /* GIC */
    {
        SysBusDevice *gicsbd = SYS_BUS_DEVICE(&s->gic);
        QList *redist_region_count;

        qdev_prop_set_uint32(gicdev, "num-cpu", a_cores);
        qdev_prop_set_uint32(gicdev, "num-irq",
                             FSL_IMX95_NUM_IRQS + GIC_INTERNAL);
        redist_region_count = qlist_new();
        qlist_append_int(redist_region_count, a_cores);
        qdev_prop_set_array(gicdev, "redist-region-count", redist_region_count);
        object_property_set_link(OBJECT(&s->gic), "sysmem",
                                 OBJECT(get_system_memory()), &error_fatal);
        qdev_prop_set_bit(gicdev, "has-lpi", true);
        qdev_prop_set_bit(gicdev, "has-nmi", true);
        if (!sysbus_realize(gicsbd, errp)) {
            return;
        }
        sysbus_mmio_map(gicsbd, 0, fsl_imx95_memmap[FSL_IMX95_GIC_DIST].base);
        sysbus_mmio_map(gicsbd, 1, fsl_imx95_memmap[FSL_IMX95_GIC_REDIST].base);

        /*
         * Wire the outputs from each CPU's generic timer and the GICv3
         * maintenance interrupt signal to the appropriate GIC PPI inputs, and
         * the GIC's IRQ/FIQ interrupt outputs to the CPU's inputs.
         */
        for (i = 0; i < MIN(a_cores, FSL_IMX95_NUM_CPUS); i++) {
            DeviceState *cpudev = DEVICE(&s->cpu[i]);
            int intidbase = FSL_IMX95_NUM_IRQS + i * GIC_INTERNAL;
            qemu_irq irq;

            /*
             * Mapping from the output timer irq lines from the CPU to the
             * GIC PPI inputs.
             */
            static const int timer_irqs[] = {
                [GTIMER_PHYS] = ARCH_TIMER_NS_EL1_IRQ,
                [GTIMER_VIRT] = ARCH_TIMER_VIRT_IRQ,
                [GTIMER_HYP]  = ARCH_TIMER_NS_EL2_IRQ,
                [GTIMER_SEC]  = ARCH_TIMER_S_EL1_IRQ,
                [GTIMER_HYPVIRT] = ARCH_TIMER_NS_EL2_VIRT_IRQ,
                [GTIMER_S_EL2_PHYS] = ARCH_TIMER_S_EL2_IRQ,
                [GTIMER_S_EL2_VIRT] = ARCH_TIMER_S_EL2_VIRT_IRQ,
             };

            for (j = 0; j < ARRAY_SIZE(timer_irqs); j++) {
                irq = qdev_get_gpio_in(gicdev, intidbase + timer_irqs[j]);
                qdev_connect_gpio_out(cpudev, j, irq);
            }

            irq = qdev_get_gpio_in(gicdev, intidbase + ARCH_GIC_MAINT_IRQ);
            qdev_connect_gpio_out_named(cpudev, "gicv3-maintenance-interrupt",
                                        0, irq);

            irq = qdev_get_gpio_in(gicdev, intidbase + VIRTUAL_PMU_IRQ);
            qdev_connect_gpio_out_named(cpudev, "pmu-interrupt", 0, irq);

            sysbus_connect_irq(gicsbd, i,
                               qdev_get_gpio_in(cpudev, ARM_CPU_IRQ));
            sysbus_connect_irq(gicsbd, i + a_cores,
                               qdev_get_gpio_in(cpudev, ARM_CPU_FIQ));
            sysbus_connect_irq(gicsbd, i + 2 * a_cores,
                               qdev_get_gpio_in(cpudev, ARM_CPU_VIRQ));
            sysbus_connect_irq(gicsbd, i + 3 * a_cores,
                               qdev_get_gpio_in(cpudev, ARM_CPU_VFIQ));
        }
     }

    create_its(s);

    /* Messaging Units */
    for (i = 0; i < FSL_IMX95_NUM_MUS; i++) {
        struct {
            hwaddr addr;
            int irq;
        } mu_a_table[] = {
            { fsl_imx95_memmap[FSL_IMX95_MU_1_A].base, FSL_IMX95_MU_1_A_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_MU_2_A].base, FSL_IMX95_MU_2_A_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_MU_3_A].base, FSL_IMX95_MU_3_A_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_MU_4_A].base, FSL_IMX95_MU_4_A_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_MU_5_A].base, FSL_IMX95_MU_NO_IRQ },
            { 0, 0 },
            { fsl_imx95_memmap[FSL_IMX95_MU_7_A].base, FSL_IMX95_MU_7_A_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_MU_8_A].base, FSL_IMX95_MU_8_A_IRQ },
        };

        struct {
            hwaddr addr;
            int irq;
        } mu_b_table[] = {
            { fsl_imx95_memmap[FSL_IMX95_MU_1_B].base, FSL_IMX95_MU_1_B_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_MU_2_B].base, FSL_IMX95_MU_2_B_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_MU_3_B].base, FSL_IMX95_MU_3_B_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_MU_4_B].base, FSL_IMX95_MU_4_B_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_MU_5_B].base, FSL_IMX95_MU_5_B_IRQ },
            { 0, 0 },
            { fsl_imx95_memmap[FSL_IMX95_MU_7_B].base, FSL_IMX95_MU_NO_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_MU_8_B].base, FSL_IMX95_MU_NO_IRQ },
        };

        if (!sysbus_realize(SYS_BUS_DEVICE(&s->mu[i]), errp)) {
            return;
        }

        if (mu_a_table[i].addr == 0 || mu_b_table[i].addr == 0) {
            continue;
        }

        sysbus_mmio_map(SYS_BUS_DEVICE(&s->mu[i]), 0, mu_a_table[i].addr);
        sysbus_mmio_map(SYS_BUS_DEVICE(&s->mu[i]), 1, mu_b_table[i].addr);

        if (mu_a_table[i].irq != FSL_IMX95_MU_NO_IRQ) {
            sysbus_connect_irq(SYS_BUS_DEVICE(&s->mu[i]), 0,
                               qdev_get_gpio_in(gicdev, mu_a_table[i].irq));
        }

        if (mu_b_table[i].irq != FSL_IMX95_MU_NO_IRQ) {
            sysbus_connect_irq(SYS_BUS_DEVICE(&s->mu[i]), 1,
                               qdev_get_gpio_in(DEVICE(&s->m33_core),
                                                mu_b_table[i].irq));
        }
    }

    /* CCM */
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->ccm), errp)) {
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->ccm), 0,
                    fsl_imx95_memmap[FSL_IMX95_CCM].base);

    /* Analog */
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->analog), errp)) {
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->analog), 0,
                    fsl_imx95_memmap[FSL_IMX95_ANA_PLLS].base);

    /* SRC */
    {
        QList *a55_reset_vecs;
        QList *a55_platform;

        static const hwaddr res_vec_offset[] = {
            0x164, 0x16C, 0x174, 0x17C, 0x184, 0x18C
        };

        a55_reset_vecs = qlist_new();

        for (i = 0; i < ARRAY_SIZE(res_vec_offset); i++) {
            qlist_append_int(a55_reset_vecs,
                          fsl_imx95_memmap[FSL_IMX95_BLKCTRL_S_AON_2].base +
                          res_vec_offset[i]);
        }

        /* Add HW modules in Wakeup Domain */
        a55_platform = qlist_new();
        qlist_append_link(a55_platform, OBJECT(&s->wdt[2]));
        qlist_append_link(a55_platform, OBJECT(&s->wdt[3]));
        qlist_append_link(a55_platform, OBJECT(&s->uart[2]));
        qlist_append_link(a55_platform, OBJECT(&s->uart[3]));
        qlist_append_link(a55_platform, OBJECT(&s->mu[6]));
        qlist_append_link(a55_platform, OBJECT(&s->mu[7]));

        qdev_prop_set_array(DEVICE(&s->src), "a55-reset-vecs", a55_reset_vecs);
        qdev_prop_set_array(DEVICE(&s->src), "a55-platform",   a55_platform);

        if (!sysbus_realize(SYS_BUS_DEVICE(&s->src), errp)) {
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(&s->src), 0,
                        fsl_imx95_memmap[FSL_IMX95_SRC].base);
    }

    /* LPUARTs */
    for (i = 0; i < FSL_IMX95_NUM_LPUARTS; i++) {
        struct {
            hwaddr addr;
            unsigned int irq;
            bool used_by_m33;
        } serial_table[] = {
            { fsl_imx95_memmap[FSL_IMX95_LPUART_1].base,
              FSL_IMX95_LPUART_1_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_LPUART_2].base,
              FSL_IMX95_LPUART_2_IRQ, true },
            { fsl_imx95_memmap[FSL_IMX95_LPUART_3].base,
              FSL_IMX95_LPUART_3_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_LPUART_4].base,
              FSL_IMX95_LPUART_4_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_LPUART_5].base,
              FSL_IMX95_LPUART_5_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_LPUART_6].base,
              FSL_IMX95_LPUART_6_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_LPUART_7].base,
              FSL_IMX95_LPUART_7_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_LPUART_8].base,
              FSL_IMX95_LPUART_8_IRQ },
         };

        qdev_prop_set_chr(DEVICE(&s->uart[i]), "chardev", serial_hd(i));
        if (!sysbus_realize(SYS_BUS_DEVICE(&s->uart[i]), errp)) {
            return;
        }

        sysbus_mmio_map(SYS_BUS_DEVICE(&s->uart[i]), 0, serial_table[i].addr);

        if (serial_table[i].used_by_m33) {
            sysbus_connect_irq(SYS_BUS_DEVICE(&s->uart[i]), 0,
                               qdev_get_gpio_in(DEVICE(&s->m33_core),
                               serial_table[i].irq));
        } else {
            sysbus_connect_irq(SYS_BUS_DEVICE(&s->uart[i]), 0,
                               qdev_get_gpio_in(gicdev, serial_table[i].irq));
        }
     }

    /* Watchdogs */
    for (i = 0; i < FSL_IMX95_NUM_LPWDTS; i++) {
        struct {
            hwaddr addr;
            unsigned int irq;
            bool used_by_m33;
        } wdog_table[FSL_IMX95_NUM_LPWDTS] = {
            { fsl_imx95_memmap[FSL_IMX95_LPWDOG_1].base,
              FSL_IMX95_LPWDOG_1_IRQ, true },
            { fsl_imx95_memmap[FSL_IMX95_LPWDOG_2].base,
              FSL_IMX95_LPWDOG_2_IRQ, true },
            { fsl_imx95_memmap[FSL_IMX95_LPWDOG_3].base,
              FSL_IMX95_LPWDOG_3_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_LPWDOG_4].base,
              FSL_IMX95_LPWDOG_4_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_LPWDOG_5].base,
              FSL_IMX95_LPWDOG_5_IRQ },
         };

        if (!sysbus_realize(SYS_BUS_DEVICE(&s->wdt[i]), errp)) {
            return;
        }

        sysbus_mmio_map(SYS_BUS_DEVICE(&s->wdt[i]), 0, wdog_table[i].addr);

        if (wdog_table[i].used_by_m33) {
            sysbus_connect_irq(SYS_BUS_DEVICE(&s->wdt[i]), 0,
                              qdev_get_gpio_in(DEVICE(&s->m33_core),
                              wdog_table[i].irq));
        } else {
            sysbus_connect_irq(SYS_BUS_DEVICE(&s->wdt[i]), 0,
                              qdev_get_gpio_in(gicdev, wdog_table[i].irq));
        }
     }

    /* USDHCs */
    for (i = 0; i < FSL_IMX95_NUM_USDHCS; i++) {
        struct {
            hwaddr addr;
            unsigned int irq;
        } usdhc_table[FSL_IMX95_NUM_USDHCS] = {
            { fsl_imx95_memmap[FSL_IMX95_USDHC_1].base, FSL_IMX95_USDHC1_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_USDHC_2].base, FSL_IMX95_USDHC2_IRQ },
            { fsl_imx95_memmap[FSL_IMX95_USDHC_3].base, FSL_IMX95_USDHC3_IRQ },
        };

        if (!sysbus_realize(SYS_BUS_DEVICE(&s->usdhc[i]), errp)) {
            return;
        }

        sysbus_mmio_map(SYS_BUS_DEVICE(&s->usdhc[i]), 0, usdhc_table[i].addr);
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->usdhc[i]), 0,
                           qdev_get_gpio_in(gicdev, usdhc_table[i].irq));
    }

    /* Map devices as RAM so the values written can be read back by default */
    fsl_imx95_map_ram("imx95.ddrc", FSL_IMX95_DDRC, s->ddrc, errp, s);
    fsl_imx95_write_ddrc_cfg(s);

    fsl_imx95_map_ram("imx95.fuses", FSL_IMX95_FUSES, s->fuses, errp, s);
    fsl_imx95_map_ram("imx95.gpc", FSL_IMX95_GPC, s->gpc, errp, s);
    fsl_imx95_map_ram("imx95.bbnsm", FSL_IMX95_BBNSM, s->bbnsm, errp, s);
    fsl_imx95_map_ram("imx95.dsi", FSL_IMX95_DSI, s->dsi, errp, s);
    fsl_imx95_map_ram("imx95.isi", FSL_IMX95_ISI, s->isi, errp, s);
    fsl_imx95_map_ram("imx95.noc_camera", FSL_IMX95_NOC_CAMERA,
                      s->noc_camera, errp, s);
    fsl_imx95_map_ram("imx95.blk_ctrl_wakeup", FSL_IMX95_BLKCTRL_WAKEUPMIX1,
                      s->blk_ctrl_wakeup, errp, s);
    fsl_imx95_map_ram("imx95.blk_ctrl_aon_s", FSL_IMX95_BLKCTRL_S_AON_2,
                      s->blk_ctrl_aon_s, errp, s);
    fsl_imx95_map_ram("imx95.blk_ctrl_display", FSL_IMX95_BLK_CTRL_DISPLAY,
                      s->blk_ctrl_display, errp, s);
    fsl_imx95_map_ram("imx95.vfccu", FSL_IMX95_VFCCU, s->vfccu, errp, s);
    fsl_imx95_map_ram("imx95.vfccu_fh0", FSL_IMX95_VFCCU_FH0,
                      s->vfccu_fault_handler_0, errp, s);
    fsl_imx95_map_ram("imx95.trdc_mgr1", FSL_IMX95_AON_TRDC_MGR1,
                      s->trdc_mgr1, errp, s);
    fsl_imx95_map_ram("imx95.trdc_mc1", FSL_IMX95_AON_TRDC_MC1,
                      s->trdc_mc1, errp, s);
    fsl_imx95_map_ram("imx95.sema42", FSL_IMX95_SEMA42_2, s->sema42_2, errp, s);
    fsl_imx95_map_ram("imx95.edma3_1", FSL_IMX95_EDMA_3_1, s->edma3_1, errp, s);
    fsl_imx95_map_ram("imx95.edma5_2", FSL_IMX95_EDMA_5_2, s->edma5_2, errp, s);

    fsl_imx95_map_memory("imx95.rom", FSL_IMX95_M33_BOOT_ROM,
                         s->m33_rom, true, errp, s);
    fsl_imx95_map_memory("imx95.code_tcm", FSL_IMX95_M33_CODE_TCM,
                         s->m33_code_tcm, false, errp, s);
    fsl_imx95_map_memory("imx95.sys_tcm", FSL_IMX95_M33_SYSTEM_TCM,
                         s->m33_sys_tcm, false, errp, s);

    fsl_imx95_map_ram("imx95.ocram", FSL_IMX95_OCRAM, s->ocram, errp, s);

    /* Unimplemented devices */
    for (i = 0; i < ARRAY_SIZE(fsl_imx95_memmap); i++) {
        switch (i) {
        case FSL_IMX95_M33_BOOT_ROM:
        case FSL_IMX95_M33_CODE_TCM:
        case FSL_IMX95_M33_SYSTEM_TCM:
        case FSL_IMX95_ANA_PLLS:
        case FSL_IMX95_OCRAM:
        case FSL_IMX95_CCM:
        case FSL_IMX95_SRC:
        case FSL_IMX95_GIC_DIST ... FSL_IMX95_GIC_REDIST:
        case FSL_IMX95_DRAM:
        case FSL_IMX95_LPUART_1:
        case FSL_IMX95_LPUART_2:
        case FSL_IMX95_LPUART_3 ... FSL_IMX95_LPUART_8:
        case FSL_IMX95_USDHC_1 ... FSL_IMX95_USDHC_3:
        case FSL_IMX95_LPWDOG_1 ... FSL_IMX95_LPWDOG_2:
        case FSL_IMX95_LPWDOG_3 ... FSL_IMX95_LPWDOG_5:
        case FSL_IMX95_MU_1_A ... FSL_IMX95_MU_8_B:
        case FSL_IMX95_DDRC:
        case FSL_IMX95_FUSES:
        case FSL_IMX95_GPC:
        case FSL_IMX95_BBNSM:
        case FSL_IMX95_DSI:
        case FSL_IMX95_ISI:
        case FSL_IMX95_NOC_CAMERA:
        case FSL_IMX95_BLKCTRL_WAKEUPMIX1:
        case FSL_IMX95_BLKCTRL_S_AON_2:
        case FSL_IMX95_BLK_CTRL_DISPLAY:
        case FSL_IMX95_VFCCU ... FSL_IMX95_VFCCU_FH0:
        case FSL_IMX95_AON_TRDC_MGR1 ... FSL_IMX95_AON_TRDC_MC1:
        case FSL_IMX95_SEMA42_2:
        case FSL_IMX95_EDMA_3_1:
        case FSL_IMX95_EDMA_5_2:
            /* device implemented and treated above */
            break;

        default:
            {
                g_autofree char *name = g_strdup_printf("dev%d", i);
                g_autofree char *name_secure =
                    g_strdup_printf("dev%d_secure", i);

                create_unimplemented_device(name,
                                            fsl_imx95_memmap[i].base,
                                            fsl_imx95_memmap[i].size);
                create_unimplemented_device(name_secure,
                    FSL_IMX95_NS_TO_S(fsl_imx95_memmap[i].base),
                    fsl_imx95_memmap[i].size);
            }
            break;
        }
    }
}

static void fsl_imx95_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = fsl_imx95_realize;

    dc->desc = "i.MX 95 SoC";
}

static const TypeInfo fsl_imx95_types[] = {
    {
        .name = TYPE_FSL_IMX95,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(FslImx95State),
        .instance_init = fsl_imx95_init,
        .class_init = fsl_imx95_class_init,
    },
};

DEFINE_TYPES(fsl_imx95_types)
