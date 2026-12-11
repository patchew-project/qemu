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
 *
 * Power ISA 2.02 Book III 5.5, Figure 35, has a Program interrupt set
 * MSR[HV] when LPES1=0 and leave it alone otherwise.  The handler for
 * 'sc 1' writes LPES into HID4 on the 970 or into the LPCR on the
 * POWER5+, and returns with rfid to 0x200 with HV clear.  There the MSR
 * is stored at 0x110 and an illegal instruction is executed.
 */

#include "qemu/osdep.h"
#include "libqtest.h"
#include "qemu/bswap.h"

#define MSR_HV          (1ull << 60)
#define SRR1_ILLEGAL    (1ull << 19)    /* Power ISA 2.02 Book III 5.5.9 */
#define SRR1_PRIV       (1ull << 18)

#define PROG_SIZE       0x1000
#define DONE            0x100
#define DONE_MAGIC      0x1234
#define RESULT          0x108
#define LPES_VALUE      0x180
#define RESULT_BEFORE   0x110

#define HID4_LPES0      (1ull << 63)    /* 970MP User's Manual 2.1.2.2 */
#define HID4_LPES1      (1ull << 6)
#define LPCR_LPES0      (1ull << 3)
#define LPCR_LPES1      (1ull << 2)

#define MTSPR_HID4_R3   0x7c74fba6      /* mtspr 1012,r3 */
#define MTSPR_LPCR_R3   0x7c7e4ba6      /* mtspr 318,r3 */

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

typedef struct LpesCase {
    const char *name;
    const char *cpu;
    uint32_t mtspr;
    uint64_t lpes;
    bool hv;        /* the Program interrupt sets MSR[HV] */
} LpesCase;

static const LpesCase lpes_cases[] = {
    { "970/00", "970", MTSPR_HID4_R3, 0, true },
    { "970/10", "970", MTSPR_HID4_R3, HID4_LPES0, true },
    { "970/01", "970", MTSPR_HID4_R3, HID4_LPES1, false },
    { "power5+/11", "power5+", MTSPR_LPCR_R3, LPCR_LPES0 | LPCR_LPES1, false },
    { "power5+/10", "power5+", MTSPR_LPCR_R3, LPCR_LPES0, true },
};

static const uint32_t prog_lpes_0[] = {
    0x44000022,     /* sc 1 */
    0x48000000,     /* b . */
};

static const uint32_t prog_lpes_200[] = {
    0x7ca000a6,     /* mfmsr r5 */
    0xf8a00110,     /* std r5,0x110(0) */
    0x00000000,     /* illegal */
};

static const uint32_t prog_lpes_700[] = {
    0x7ca000a6,     /* mfmsr r5 */
    0xf8a00108,     /* std r5,0x108(0) */
    0x38801234,     /* li r4,0x1234 */
    0x90800100,     /* stw r4,0x100(0) */
    0x48000000,     /* b . */
};

static const uint32_t prog_lpes_c00[] = {
    0xe8600180,     /* ld r3,0x180(0) */
    0,              /* mtspr HID4 or LPCR,r3 */
    0x4c00012c,     /* isync */
};

static const uint32_t prog_lpes_rfid[] = {
    0x38600200,     /* li r3,0x200 */
    0x7c7a03a6,     /* mtsrr0 r3 */
    0x38800000,     /* li r4,0 */
    0x7c9b03a6,     /* mtsrr1 r4 */
    0x4c000024,     /* rfid */
};

/*
 * HID4 holds LPES, a hypervisor resource.  Power ISA 2.02 Book III 1.7.5
 * lets mtspr to one in supervisor state be a no-op or a Privileged
 * Instruction type Program interrupt; QEMU takes the interrupt.
 */
static const uint32_t prog_hid4_200[] = {
    MTSPR_HID4_R3,  /* mtspr 1012,r3 */
};

static const uint32_t prog_srr1_700[] = {
    0x7cbb02a6,     /* mfsrr1 r5 */
    0xf8a00108,     /* std r5,0x108(0) */
    0x38801234,     /* li r4,0x1234 */
    0x90800100,     /* stw r4,0x100(0) */
    0x48000000,     /* b . */
};

/*
 * The first pass, with 0 at PASS, writes LPES1 into HID4 and stores 1
 * at PASS and at STOPPED.  The second, after a system reset, leaves HID4
 * alone, so it must run with LPES1=0 again.
 */
#define PASS            0x2000          /* outside the loaded program */
#define STOPPED         0x2004

static const uint32_t prog_reset_c00[] = {
    0x80c02000,     /* lwz r6,0x2000(0) */
    0x2c060000,     /* cmpwi r6,0 */
    0x40820020,     /* bne 0xc28 */
    0x38c00001,     /* li r6,1 */
    0x90c02000,     /* stw r6,0x2000(0) */
    0xe8600180,     /* ld r3,0x180(0) */
    MTSPR_HID4_R3,  /* mtspr 1012,r3 */
    0x4c00012c,     /* isync */
    0x90c02004,     /* stw r6,0x2004(0) */
    0x48000000,     /* b . */
};

static void put_insns(uint8_t *mem, uint32_t addr, const uint32_t *insns,
                      size_t n)
{
    for (size_t i = 0; i < n; i++) {
        stl_be_p(mem + addr + i * 4, insns[i]);
    }
}

static void wait_for(QTestState *qts, uint32_t addr, uint32_t val)
{
    /* Wait at most 600 seconds, as prom-env-test does */
    for (int i = 0; i < 60000 && qtest_readl(qts, addr) != val; i++) {
        g_usleep(10000);
    }
    g_assert_cmphex(qtest_readl(qts, addr), ==, val);
}

static QTestState *start_prog(const char *cpu, const uint8_t *code)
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
    return qts;
}

static QTestState *run_prog(const char *cpu, const uint8_t *code)
{
    QTestState *qts = start_prog(cpu, code);

    wait_for(qts, DONE, DONE_MAGIC);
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

static void test_lpes1(const void *data)
{
    const LpesCase *c = data;
    g_autofree uint8_t *mem = g_malloc0(PROG_SIZE);
    QTestState *qts;

    put_insns(mem, 0, prog_lpes_0, ARRAY_SIZE(prog_lpes_0));
    put_insns(mem, 0x200, prog_lpes_200, ARRAY_SIZE(prog_lpes_200));
    put_insns(mem, 0x700, prog_lpes_700, ARRAY_SIZE(prog_lpes_700));
    put_insns(mem, 0xc00, prog_lpes_c00, ARRAY_SIZE(prog_lpes_c00));
    put_insns(mem, 0xc0c, prog_lpes_rfid, ARRAY_SIZE(prog_lpes_rfid));
    stl_be_p(mem + 0xc04, c->mtspr);
    stq_be_p(mem + LPES_VALUE, c->lpes);

    qts = run_prog(c->cpu, mem);
    g_assert_cmphex(qtest_readq(qts, RESULT_BEFORE) & MSR_HV, ==, 0);
    g_assert_cmphex(qtest_readq(qts, RESULT) & MSR_HV, ==,
                    c->hv ? MSR_HV : 0);
    qtest_quit(qts);
}

static void test_hid4_priv(void)
{
    g_autofree uint8_t *mem = g_malloc0(PROG_SIZE);
    QTestState *qts;

    put_insns(mem, 0, prog_lpes_0, ARRAY_SIZE(prog_lpes_0));
    put_insns(mem, 0x200, prog_hid4_200, ARRAY_SIZE(prog_hid4_200));
    put_insns(mem, 0x700, prog_srr1_700, ARRAY_SIZE(prog_srr1_700));
    put_insns(mem, 0xc0c, prog_lpes_rfid, ARRAY_SIZE(prog_lpes_rfid));
    put_insns(mem, 0xc00, prog_lpes_c00, ARRAY_SIZE(prog_lpes_c00));
    stl_be_p(mem + 0xc04, MTSPR_HID4_R3);

    qts = run_prog("970", mem);
    g_assert_cmphex(qtest_readq(qts, RESULT) & SRR1_PRIV, ==, SRR1_PRIV);
    qtest_quit(qts);
}

static void test_lpes1_reset(void)
{
    g_autofree uint8_t *mem = g_malloc0(PROG_SIZE);
    QTestState *qts;

    put_insns(mem, 0, prog_lpes_0, ARRAY_SIZE(prog_lpes_0));
    put_insns(mem, 0x200, prog_lpes_200, ARRAY_SIZE(prog_lpes_200));
    put_insns(mem, 0x700, prog_lpes_700, ARRAY_SIZE(prog_lpes_700));
    put_insns(mem, 0xc00, prog_reset_c00, ARRAY_SIZE(prog_reset_c00));
    put_insns(mem, 0xc28, prog_lpes_rfid, ARRAY_SIZE(prog_lpes_rfid));
    stq_be_p(mem + LPES_VALUE, HID4_LPES1);

    qts = start_prog("970", mem);
    wait_for(qts, STOPPED, 1);
    qtest_system_reset(qts);
    wait_for(qts, DONE, DONE_MAGIC);
    g_assert_cmphex(qtest_readl(qts, PASS), ==, 1);
    g_assert_cmphex(qtest_readq(qts, RESULT) & MSR_HV, ==, MSR_HV);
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

    for (int i = 0; i < ARRAY_SIZE(lpes_cases); i++) {
        g_autofree char *path = g_strdup_printf("/ppc/hv/lpes1/%s",
                                                lpes_cases[i].name);

        if (qtest_has_cpu_model(lpes_cases[i].cpu)) {
            qtest_add_data_func(path, &lpes_cases[i], test_lpes1);
        }
    }
    if (qtest_has_cpu_model("970")) {
        qtest_add_func("/ppc/hv/lpes1/970/reset", test_lpes1_reset);
        qtest_add_func("/ppc/hv/hid4-priv/970", test_hid4_priv);
    }

    return g_test_run();
}
