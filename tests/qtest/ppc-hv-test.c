/*
 * QTest testcase for hypervisor state on Book3S CPUs before ISA 2.06
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Each program is loaded at 0 of a machine with no firmware and started
 * there.  The handler that ends it stores the MSR, or SRR1, at 0x108 and
 * then 0x1234 at 0x100.
 *
 * 'sc 1' enters hypervisor state, so its handler at 0xc00 must see
 * MSR[HV] set.  On the CPUs before Power ISA 2.06, which have MSR[HV]
 * but no Hypervisor Emulation Assistance interrupt, an illegal
 * instruction must take the Program interrupt at 0x700 instead.
 */

#include "qemu/osdep.h"
#include "libqtest.h"

#define MSR_HV          (1ull << 60)
#define SRR1_ILLEGAL    (1ull << 19)    /* Power ISA 2.02 Book III 5.5.9 */

#define PROG_SIZE       0x1000
#define DONE            0x100
#define DONE_MAGIC      0x1234
#define RESULT          0x108

static const struct {
    const char *cpu;
    bool hv_emu;    /* has the Hypervisor Emulation Assistance interrupt */
} cpus[] = {
    { "970", false },
    { "power5+", false },
    { "power7", true },
};

static const uint8_t prog_sc1[PROG_SIZE] = {
    [0x0] = 0x44, 0x00, 0x00, 0x22,     /* sc 1 */
            0x48, 0x00, 0x00, 0x00,     /* b . */
    [0xc00] = 0x7c, 0xa0, 0x00, 0xa6,   /* mfmsr r5 */
              0xf8, 0xa0, 0x01, 0x08,   /* std r5,0x108(0) */
              0x38, 0x80, 0x12, 0x34,   /* li r4,0x1234 */
              0x90, 0x80, 0x01, 0x00,   /* stw r4,0x100(0) */
              0x48, 0x00, 0x00, 0x00,   /* b . */
};

static const uint8_t prog_illegal[PROG_SIZE] = {
    [0x0] = 0x00, 0x00, 0x00, 0x00,     /* illegal */
    [0x700] = 0x7c, 0xbb, 0x02, 0xa6,   /* mfsrr1 r5 */
              0xf8, 0xa0, 0x01, 0x08,   /* std r5,0x108(0) */
              0x38, 0x80, 0x12, 0x34,   /* li r4,0x1234 */
              0x90, 0x80, 0x01, 0x00,   /* stw r4,0x100(0) */
              0x48, 0x00, 0x00, 0x00,   /* b . */
};

static QTestState *run_prog(const char *cpu, const uint8_t *code)
{
    g_autofree char *path = NULL;
    QTestState *qts;
    ssize_t written;
    int fd;

    fd = g_file_open_tmp("qtest-ppc-hv-XXXXXX", &path, NULL);
    g_assert(fd != -1);
    written = write(fd, code, PROG_SIZE);
    close(fd);
    g_assert_cmpint(written, ==, PROG_SIZE);

    qts = qtest_initf("-M none -m 16M -cpu %s -accel tcg "
                      "-device loader,file=%s,addr=0,cpu-num=0", cpu, path);
    unlink(path);

    /* Wait at most 600 seconds, as prom-env-test does */
    for (int i = 0; i < 60000 && qtest_readl(qts, DONE) != DONE_MAGIC; i++) {
        g_usleep(10000);
    }
    g_assert_cmphex(qtest_readl(qts, DONE), ==, DONE_MAGIC);
    return qts;
}

static void test_sc1_hv(const void *data)
{
    QTestState *qts = run_prog(data, prog_sc1);

    g_assert_cmphex(qtest_readq(qts, RESULT) & MSR_HV, ==, MSR_HV);
    qtest_quit(qts);
}

static void test_illegal(const void *data)
{
    QTestState *qts = run_prog(data, prog_illegal);

    g_assert_cmphex(qtest_readq(qts, RESULT) & SRR1_ILLEGAL, ==,
                    SRR1_ILLEGAL);
    qtest_quit(qts);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    if (!qtest_has_accel("tcg")) {
        return g_test_run();
    }
    for (int i = 0; i < ARRAY_SIZE(cpus); i++) {
        const char *cpu = cpus[i].cpu;
        g_autofree char *sc1 = g_strdup_printf("/ppc/hv/sc1/%s", cpu);
        g_autofree char *illegal = g_strdup_printf("/ppc/hv/illegal/%s", cpu);

        if (!qtest_has_cpu_model(cpu)) {
            continue;
        }
        qtest_add_data_func(sc1, cpu, test_sc1_hv);
        if (!cpus[i].hv_emu) {
            qtest_add_data_func(illegal, cpu, test_illegal);
        }
    }

    return g_test_run();
}
