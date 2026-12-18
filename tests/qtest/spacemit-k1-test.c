/*
 * QTest for the SpacemiT MusePi Pro machine
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <glib/gstdio.h>
#include <libfdt.h>
#include "libqtest.h"
#include "qobject/qdict.h"
#include "qobject/qlist.h"

#define K1_NUM_HARTS              8
#define K1_HARTS_PER_CLUSTER      4
#define K1_TIMEBASE_FREQ          24000000
#define K1_FDT_MAX_SIZE           (64 * 1024)

#define K1_LOW_RAM_SIZE           UINT64_C(0x80000000)
#define K1_HIGH_RAM_BASE          UINT64_C(0x100000000)
#define K1_HIGH_RAM_SIZE          UINT64_C(0x180000000)
#define K1_FDT_ADDR               UINT64_C(0x7fe00000)
#define K1_SRAM_BASE              UINT64_C(0xc0800000)
#define K1_SRAM_SIZE              UINT64_C(0x40000)
#define K1_UART0_BASE             UINT64_C(0xd4017000)
#define K1_PLIC_BASE              UINT64_C(0xe0000000)
#define K1_CLINT_BASE             UINT64_C(0xe4000000)
#define K1_UART0_IRQ              42

#define UART_RBR                  0x00
#define UART_IER                  0x04
#define UART_LSR                  0x14
#define UART_LSR_DR               0x01
#define UART_LSR_EMPTY            0x60

#define PLIC_PRIORITY(irq)        (4 * (irq))
#define PLIC_ENABLE_M0            0x2000
#define PLIC_CONTEXT_M0           0x200000
#define PLIC_CLAIM                0x04
#define ACLINT_MTIME              0xbff8

typedef enum K1FdtFault {
    K1_FDT_OK,
    K1_FDT_BAD_COMPATIBLE,
    K1_FDT_BAD_CPU_REG,
    K1_FDT_EXTRA_CPU,
} K1FdtFault;

static int k1_add_node(void *fdt, const char *parent, const char *name)
{
    int parent_offset = fdt_path_offset(fdt, parent);
    int node;

    g_assert_cmpint(parent_offset, >=, 0);
    node = fdt_add_subnode(fdt, parent_offset, name);
    g_assert_cmpint(node, >=, 0);
    return node;
}

static void k1_set_reg(void *fdt, int node, uint64_t base, uint64_t size)
{
    const fdt32_t reg[] = {
        cpu_to_fdt32(base >> 32), cpu_to_fdt32((uint32_t)base),
        cpu_to_fdt32(size >> 32), cpu_to_fdt32((uint32_t)size),
    };

    g_assert_cmpint(fdt_setprop(fdt, node, "reg", reg, sizeof(reg)), ==, 0);
}

static char *k1_create_fdt(K1FdtFault fault)
{
    static const char board_compatible[] =
        "spacemit,musepi-pro\0spacemit,k1";
    static const char cpu_compatible[] = "riscv";
    static const char plic_compatible[] =
        "spacemit,k1-plic\0sifive,plic-1.0.0";
    static const char clint_compatible[] =
        "spacemit,k1-clint\0sifive,clint0";
    static const char uart_compatible[] =
        "ns16550a";
    g_autofree uint8_t *fdt = g_malloc0(K1_FDT_MAX_SIZE);
    g_autoptr(GError) error = NULL;
    char *path = NULL;
    int node;
    int fd;

    g_assert_cmpint(fdt_create_empty_tree(fdt, K1_FDT_MAX_SIZE), ==, 0);
    g_assert_cmpint(fdt_setprop(fdt, 0, "compatible",
                                fault != K1_FDT_BAD_COMPATIBLE ?
                                board_compatible :
                                "spacemit,k1",
                                fault != K1_FDT_BAD_COMPATIBLE ?
                                sizeof(board_compatible) :
                                sizeof("spacemit,k1")), ==, 0);
    g_assert_cmpint(fdt_setprop_u32(fdt, 0, "#address-cells", 2), ==, 0);
    g_assert_cmpint(fdt_setprop_u32(fdt, 0, "#size-cells", 2), ==, 0);

    node = k1_add_node(fdt, "/", "cpus");
    g_assert_cmpint(fdt_setprop_u32(fdt, node, "timebase-frequency",
                                    K1_TIMEBASE_FREQ), ==, 0);
    for (unsigned int hartid = 0; hartid < K1_NUM_HARTS; hartid++) {
        g_autofree char *name = g_strdup_printf("cpu@%x", hartid);

        node = k1_add_node(fdt, "/cpus", name);
        g_assert_cmpint(fdt_setprop(fdt, node, "compatible", cpu_compatible,
                                    sizeof(cpu_compatible)), ==, 0);
        g_assert_cmpint(fdt_setprop_string(fdt, node, "device_type",
                                            "cpu"), ==, 0);
        g_assert_cmpint(fdt_setprop_u32(fdt, node, "reg",
                                        fault == K1_FDT_BAD_CPU_REG &&
                                        hartid == 0 ? 8 : hartid), ==, 0);
    }
    if (fault == K1_FDT_EXTRA_CPU) {
        node = k1_add_node(fdt, "/cpus", "cpu@8");
        g_assert_cmpint(fdt_setprop_string(fdt, node, "device_type",
                                            "cpu"), ==, 0);
        g_assert_cmpint(fdt_setprop_u32(fdt, node, "reg", 8), ==, 0);
    }

    node = k1_add_node(fdt, "/", "memory@0");
    g_assert_cmpint(fdt_setprop_string(fdt, node, "device_type", "memory"),
                    ==, 0);
    k1_set_reg(fdt, node, 0, 1ULL << 30);

    node = k1_add_node(fdt, "/", "soc");
    g_assert_cmpint(fdt_setprop_string(fdt, node, "compatible",
                                        "simple-bus"), ==, 0);

    node = k1_add_node(fdt, "/soc", "interrupt-controller@e0000000");
    g_assert_cmpint(fdt_setprop(fdt, node, "compatible", plic_compatible,
                                sizeof(plic_compatible)), ==, 0);
    k1_set_reg(fdt, node, K1_PLIC_BASE, 0x4000000);
    g_assert_cmpint(fdt_setprop_u32(fdt, node, "riscv,ndev", 159), ==, 0);

    node = k1_add_node(fdt, "/soc", "timer@e4000000");
    g_assert_cmpint(fdt_setprop(fdt, node, "compatible", clint_compatible,
                                sizeof(clint_compatible)), ==, 0);
    k1_set_reg(fdt, node, K1_CLINT_BASE, 0x10000);

    /* A compatible UART appears before UART0; lookup must use the path. */
    node = k1_add_node(fdt, "/soc", "serial@d4017100");
    g_assert_cmpint(fdt_setprop(fdt, node, "compatible", uart_compatible,
                                sizeof(uart_compatible)), ==, 0);
    k1_set_reg(fdt, node, K1_UART0_BASE + 0x100, 0x100);

    node = k1_add_node(fdt, "/soc", "dma-bus");
    g_assert_cmpint(fdt_setprop_string(fdt, node, "compatible",
                                        "simple-bus"), ==, 0);
    g_assert_cmpint(fdt_setprop(fdt, node, "ranges", NULL, 0), ==, 0);

    node = k1_add_node(fdt, "/soc/dma-bus", "serial@d4017000");
    g_assert_cmpint(fdt_setprop(fdt, node, "compatible", uart_compatible,
                                sizeof(uart_compatible)), ==, 0);
    k1_set_reg(fdt, node, K1_UART0_BASE, 0x100);
    g_assert_cmpint(fdt_setprop_u32(fdt, node, "interrupts",
                                    K1_UART0_IRQ), ==, 0);
    g_assert_cmpint(fdt_setprop_u32(fdt, node, "reg-shift", 2), ==, 0);
    g_assert_cmpint(fdt_setprop_u32(fdt, node, "reg-io-width", 4), ==, 0);
    g_assert_cmpint(fdt_setprop_u32(fdt, node, "clock-frequency", 1843200),
                    ==, 0);
    g_assert_cmpint(fdt_setprop_string(fdt, node, "status", "okay"), ==, 0);

    g_assert_cmpint(fdt_pack(fdt), ==, 0);
    fd = g_file_open_tmp("spacemit-k1-dtb-XXXXXX", &path, &error);
    g_assert_no_error(error);
    g_assert_cmpint(fd, >=, 0);
    close(fd);
    g_assert_true(g_file_set_contents(path, (const char *)fdt,
                                      fdt_totalsize(fdt), &error));
    g_assert_no_error(error);
    return path;
}

static QTestState *k1_qtest_init(void)
{
    return qtest_init("-machine musepi-pro -bios none -display none "
                      "-nodefaults");
}

static char *k1_unattached_device_path(QTestState *qts, const char *type)
{
    g_autoptr(QDict) response = qtest_qmp(qts,
        "{ 'execute': 'qom-list',"
        "  'arguments': { 'path': '/machine/unattached' } }");
    g_autofree char *child_type = g_strdup_printf("child<%s>", type);
    QList *properties = qdict_get_qlist(response, "return");
    QListEntry *entry;
    char *path = NULL;

    QLIST_FOREACH_ENTRY(properties, entry) {
        QDict *property = qobject_to(QDict, entry->value);

        if (g_str_equal(qdict_get_str(property, "type"), child_type)) {
            g_assert_null(path);
            path = g_strdup_printf("/machine/unattached/%s",
                                   qdict_get_str(property, "name"));
        }
    }
    g_assert_nonnull(path);
    return path;
}

static void test_topology(void)
{
    QTestState *qts = k1_qtest_init();
    QDict *response = qtest_qmp(qts, "{ 'execute': 'query-cpus-fast' }");
    QList *cpus = qdict_get_qlist(response, "return");
    QListEntry *entry;
    bool seen[K1_NUM_HARTS] = { false };

    g_assert_nonnull(cpus);
    g_assert_cmpuint(qlist_size(cpus), ==, K1_NUM_HARTS);
    QLIST_FOREACH_ENTRY(cpus, entry) {
        QDict *cpu = qobject_to(QDict, entry->value);
        unsigned int index = qdict_get_int(cpu, "cpu-index");
        g_autofree char *path = NULL;

        g_assert_cmpuint(index, <, K1_NUM_HARTS);
        g_assert_false(seen[index]);
        seen[index] = true;
        path = g_strdup_printf("/machine/soc/cluster%u/cpus/harts[%u]",
                               index / K1_HARTS_PER_CLUSTER,
                               index % K1_HARTS_PER_CLUSTER);
        g_assert_cmpstr(qdict_get_str(cpu, "qom-path"), ==, path);
    }
    for (unsigned int i = 0; i < K1_NUM_HARTS; i++) {
        g_assert_true(seen[i]);
    }
    qobject_unref(response);
    qtest_quit(qts);
}

static void test_memory_and_uart(void)
{
    QTestState *qts = k1_qtest_init();

    qtest_writeq(qts, K1_LOW_RAM_SIZE - 8, UINT64_C(0x123456789abcdef0));
    qtest_writeq(qts, K1_HIGH_RAM_BASE + K1_HIGH_RAM_SIZE - 8,
                 UINT64_C(0xfedcba9876543210));
    g_assert_cmphex(qtest_readq(qts, K1_LOW_RAM_SIZE - 8), ==,
                    UINT64_C(0x123456789abcdef0));
    g_assert_cmphex(qtest_readq(qts, K1_HIGH_RAM_BASE + K1_HIGH_RAM_SIZE - 8),
                    ==, UINT64_C(0xfedcba9876543210));
    g_assert_cmphex(qtest_readl(qts, K1_SRAM_BASE), ==, 0x00000297);
    qtest_writel(qts, K1_SRAM_BASE + K1_SRAM_SIZE - 4, 0x5a5a5a5a);
    g_assert_cmphex(qtest_readl(qts, K1_SRAM_BASE + K1_SRAM_SIZE - 4), ==,
                    0x5a5a5a5a);
    g_assert_cmphex(qtest_readl(qts, K1_UART0_BASE + UART_LSR), ==,
                    UART_LSR_EMPTY);
    qtest_writel(qts, K1_UART0_BASE + UART_IER, 1);
    g_assert_cmphex(qtest_readl(qts, K1_UART0_BASE + UART_IER), ==, 1);
    qtest_quit(qts);
}

static void test_aclint(void)
{
    QTestState *qts = k1_qtest_init();
    g_autofree char *swi_path = k1_unattached_device_path(qts,
                                                          "riscv.aclint.swi");
    uint64_t before = qtest_readq(qts, K1_CLINT_BASE + ACLINT_MTIME);

    qtest_irq_intercept_out(qts, swi_path);
    qtest_clock_step(qts, 1000000);
    g_assert_cmpuint(qtest_readq(qts, K1_CLINT_BASE + ACLINT_MTIME) - before,
                     ==, K1_TIMEBASE_FREQ / 1000);
    qtest_writel(qts, K1_CLINT_BASE + 4 * 7, 1);
    g_assert_true(qtest_get_irq(qts, 7));
    g_assert_false(qtest_get_irq(qts, 0));
    qtest_writel(qts, K1_CLINT_BASE + 4 * 7, 0);
    g_assert_false(qtest_get_irq(qts, 7));
    qtest_quit(qts);
}

static void test_uart_plic(void)
{
    const uint32_t irq_mask = 1U << (K1_UART0_IRQ % 32);
    int serial_fd;
    QTestState *qts = qtest_init_with_serial(
        "-machine musepi-pro -bios none -display none -nodefaults",
        &serial_fd);
    g_autofree char *plic_path = k1_unattached_device_path(qts,
                                                          "riscv.sifive.plic");
    bool received = false;

    qtest_irq_intercept_out(qts, plic_path);
    qtest_writel(qts, K1_PLIC_BASE + PLIC_PRIORITY(K1_UART0_IRQ), 3);
    g_assert_cmphex(qtest_readl(qts, K1_PLIC_BASE +
                                PLIC_PRIORITY(K1_UART0_IRQ)), ==, 3);
    /* qtest does not realize the ISA, so the PLIC has M contexts only. */
    qtest_writel(qts, K1_PLIC_BASE + PLIC_ENABLE_M0 +
                       4 * (K1_UART0_IRQ / 32), irq_mask);
    g_assert_cmphex(qtest_readl(qts, K1_PLIC_BASE + PLIC_ENABLE_M0 +
                                4 * (K1_UART0_IRQ / 32)), ==, irq_mask);
    qtest_writel(qts, K1_PLIC_BASE + PLIC_CONTEXT_M0, 0);
    qtest_writel(qts, K1_UART0_BASE + UART_IER, 1);
    g_assert_cmpint(send(serial_fd, "K", 1, 0), ==, 1);
    for (unsigned int i = 0; i < 10000; i++) {
        if (qtest_readl(qts, K1_UART0_BASE + UART_LSR) & UART_LSR_DR) {
            received = true;
            break;
        }
        g_usleep(100);
    }
    g_assert_true(received);
    /* PLIC exports supervisor lines first, then machine lines. */
    g_assert_true(qtest_get_irq(qts, K1_NUM_HARTS));
    g_assert_cmphex(qtest_readl(qts, K1_UART0_BASE + UART_RBR), ==, 'K');
    g_assert_cmphex(qtest_readl(qts, K1_PLIC_BASE + PLIC_CONTEXT_M0 +
                                PLIC_CLAIM), ==, K1_UART0_IRQ);
    qtest_writel(qts, K1_PLIC_BASE + PLIC_CONTEXT_M0 + PLIC_CLAIM,
                 K1_UART0_IRQ);
    g_assert_false(qtest_get_irq(qts, K1_NUM_HARTS));

    close(serial_fd);
    qtest_quit(qts);
}

static void test_fdt_adaptation(void)
{
    g_autofree char *path = k1_create_fdt(K1_FDT_OK);
    QTestState *qts = qtest_initf(
        "-machine musepi-pro -bios none -display none -nodefaults -dtb %s",
        path);
    struct fdt_header header;
    g_autofree void *fdt = NULL;
    const fdt32_t *reg;
    const char *value;
    int node, len;
    uint32_t size;

    qtest_memread(qts, K1_FDT_ADDR, &header, sizeof(header));
    size = fdt_totalsize(&header);
    g_assert_cmpuint(size, <=, K1_FDT_MAX_SIZE);
    fdt = g_malloc(size);
    qtest_memread(qts, K1_FDT_ADDR, fdt, size);
    g_assert_cmpint(fdt_check_header(fdt), ==, 0);
    g_assert_cmpint(fdt_node_check_compatible(fdt, 0,
                                              "spacemit,musepi-pro"), ==, 0);

    for (unsigned int hartid = 0; hartid < K1_NUM_HARTS; hartid++) {
        g_autofree char *name = g_strdup_printf("/cpus/cpu@%x", hartid);

        node = fdt_path_offset(fdt, name);
        g_assert_cmpint(node, >=, 0);
        g_assert_cmpint(fdt_node_check_compatible(fdt, node, "riscv"), ==,
                        0);
        g_assert_cmpint(fdt_node_check_compatible(fdt, node,
                                                  "spacemit,x60"), !=, 0);
        value = fdt_getprop(fdt, node, "riscv,isa", &len);
        g_assert_nonnull(value);
        g_assert_true(g_str_has_prefix(value, "rv64"));
        g_assert_null(fdt_getprop(fdt, node, "clocks", NULL));
        g_assert_null(fdt_getprop(fdt, node, "cpu-supply", NULL));
        g_assert_null(fdt_getprop(fdt, node, "operating-points-v2", NULL));
    }

    node = fdt_path_offset(fdt, "/memory@0");
    g_assert_cmpint(node, >=, 0);
    reg = fdt_getprop(fdt, node, "reg", &len);
    g_assert_nonnull(reg);
    g_assert_cmpint(len, ==, 8 * sizeof(*reg));
    g_assert_cmphex(fdt32_to_cpu(reg[0]), ==, 0);
    g_assert_cmphex(fdt32_to_cpu(reg[1]), ==, 0);
    g_assert_cmphex(fdt32_to_cpu(reg[2]), ==, 0);
    g_assert_cmphex(fdt32_to_cpu(reg[3]), ==, K1_LOW_RAM_SIZE);
    g_assert_cmphex(fdt32_to_cpu(reg[4]), ==, 1);
    g_assert_cmphex(fdt32_to_cpu(reg[5]), ==, 0);
    g_assert_cmphex(fdt32_to_cpu(reg[6]), ==, 1);
    g_assert_cmphex(fdt32_to_cpu(reg[7]), ==, 0x80000000);

    node = fdt_path_offset(fdt, "/soc/dma-bus/serial@d4017000");
    g_assert_cmpint(node, >=, 0);
    g_assert_cmpint(fdt_node_check_compatible(fdt, node, "ns16550a"), ==,
                    0);
    g_assert_cmpint(fdt_node_check_compatible(fdt, node,
                                              "intel,xscale-uart"), !=, 0);
    value = fdt_getprop(fdt, node, "status", NULL);
    g_assert_cmpstr(value, ==, "okay");
    reg = fdt_getprop(fdt, node, "clock-frequency", &len);
    g_assert_nonnull(reg);
    g_assert_cmpint(len, ==, sizeof(*reg));
    g_assert_cmpuint(fdt32_to_cpu(*reg), ==, 1843200);
    g_assert_null(fdt_getprop(fdt, node, "clocks", NULL));
    g_assert_null(fdt_getprop(fdt, node, "resets", NULL));
    g_assert_null(fdt_getprop(fdt, node, "pinctrl-0", NULL));
    g_assert_null(fdt_getprop(fdt, node, "pinctrl-names", NULL));

    qtest_quit(qts);
    g_assert_cmpint(g_unlink(path), ==, 0);
}

static void k1_assert_invalid(const char *const *argv, const char *message)
{
    g_autofree char *stderr_buf = NULL;
    g_autoptr(GError) error = NULL;
    int status;

    g_assert_true(g_spawn_sync(NULL, (char **)argv, NULL,
                               G_SPAWN_STDOUT_TO_DEV_NULL, NULL, NULL,
                               NULL, &stderr_buf, &status, &error));
    g_assert_no_error(error);
    g_assert_false(g_spawn_check_exit_status(status, NULL));
    g_assert_nonnull(strstr(stderr_buf, message));
}

static void test_invalid_config(void)
{
    g_autofree char *path = k1_create_fdt(K1_FDT_BAD_COMPATIBLE);
    g_autofree char *bad_reg = k1_create_fdt(K1_FDT_BAD_CPU_REG);
    g_autofree char *extra_cpu = k1_create_fdt(K1_FDT_EXTRA_CPU);
    const char *const invalid_ram[] = {
        qtest_qemu_binary(NULL), "-machine", "musepi-pro", "-m", "4G",
        "-bios", "none", "-display", "none", "-nodefaults",
        "-device", "spacemit-k1-test-invalid", NULL,
    };
    const char *const invalid_topology[] = {
        qtest_qemu_binary(NULL), "-machine", "musepi-pro",
        "-smp", "8,clusters=1,cores=8", "-bios", "none",
        "-display", "none", "-nodefaults",
        "-device", "spacemit-k1-test-invalid", NULL,
    };
    const char *const invalid_fdt[] = {
        qtest_qemu_binary(NULL), "-machine", "musepi-pro",
        "-bios", "none", "-dtb", path, "-display", "none",
        "-nodefaults", "-device", "spacemit-k1-test-invalid", NULL,
    };
    const char *const invalid_reg[] = {
        qtest_qemu_binary(NULL), "-machine", "musepi-pro",
        "-bios", "none", "-dtb", bad_reg, "-display", "none",
        "-nodefaults", "-device", "spacemit-k1-test-invalid", NULL,
    };
    const char *const invalid_extra_cpu[] = {
        qtest_qemu_binary(NULL), "-machine", "musepi-pro",
        "-bios", "none", "-dtb", extra_cpu, "-display", "none",
        "-nodefaults", "-device", "spacemit-k1-test-invalid", NULL,
    };

    k1_assert_invalid(invalid_ram, "supports 8 GiB or 16 GiB");
    k1_assert_invalid(invalid_topology, "requires cpus=8");
    k1_assert_invalid(invalid_fdt, "requires a DTB compatible with");
    k1_assert_invalid(invalid_reg, "hart 0");
    k1_assert_invalid(invalid_extra_cpu, "exactly eight harts");
    g_assert_cmpint(g_unlink(path), ==, 0);
    g_assert_cmpint(g_unlink(bad_reg), ==, 0);
    g_assert_cmpint(g_unlink(extra_cpu), ==, 0);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    if (qtest_has_machine("musepi-pro")) {
        qtest_add_func("/spacemit-k1/topology", test_topology);
        qtest_add_func("/spacemit-k1/memory-uart", test_memory_and_uart);
        qtest_add_func("/spacemit-k1/aclint", test_aclint);
        qtest_add_func("/spacemit-k1/uart-plic", test_uart_plic);
        qtest_add_func("/spacemit-k1/fdt-adaptation", test_fdt_adaptation);
        qtest_add_func("/spacemit-k1/invalid-config", test_invalid_config);
    }

    return g_test_run();
}
