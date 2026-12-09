/*
 * Test HMP commands.
 *
 * Copyright (c) 2017 Red Hat Inc.
 *
 * Author:
 *    Thomas Huth <thuth@redhat.com>
 *
 * This work is licensed under the terms of the GNU GPL, version 2
 * or later. See the COPYING file in the top-level directory.
 *
 * This test calls some HMP commands for all machines that the current
 * QEMU binary provides, to check whether they terminate successfully
 * (i.e. do not crash QEMU).
 */

#include "qemu/osdep.h"
#include "libqtest.h"
#include "qobject/qdict.h"
#include "qobject/qlist.h"

static int verbose;

static const char *hmp_cmds[] = {
    "announce_self",
    "boot_set ndc",
    "chardev-add null,id=testchardev1",
    "chardev-send-break testchardev1",
    "chardev-change testchardev1 ringbuf",
    "chardev-remove testchardev1",
    "commit all",
    "cpu 0",
    "device_add ?",
    "device_add usb-mouse,id=mouse1",
    "drive_add ignored format=help",
    "mouse_button 7",
    "mouse_move 10 10",
    "mouse_button 0",
    "device_del mouse1",
    "dump-guest-memory /dev/null 0 4096",
    "dump-guest-memory /dev/null",
    "gdbserver",
    "gva2gpa 0",
    "hostfwd_add tcp::43210-:43210",
    "hostfwd_remove tcp::43210-:43210",
    "i /w 0",
    "log all",
    "log none",
    "memsave 0 4096 \"/dev/null\"",
    "migrate_set_parameter xbzrle-cache-size 64k",
    "migrate_set_parameter downtime-limit 1",
    "migrate_set_parameter max-bandwidth 1",
    "netdev_add user,id=net1",
    "set_link net1 off",
    "set_link net1 on",
    "netdev_del net1",
    "nmi",
    "o /w 0 0x1234",
    "object_add memory-backend-ram,id=mem1,size=256M",
    "object_del mem1",
    "one-insn-per-tb on",
    "pmemsave 0 4096 \"/dev/null\"",
    "qom-list /",
    "qom-set /machine initrd test",
    "qom-get /machine initrd",
    "screendump /dev/null",
    "sendkey x",
    "wavcapture /dev/null",
    "stopcapture 0",
    "sum 0 512",
    "x /8i 0x100",
    "xp /16x 0",
    NULL
};

typedef struct HmpArchRegs {
    const char *arch;
    const char *regs[6];
} HmpArchRegs;

/*
 * Registers that "p $reg" must resolve on every machine of the target.
 * An empty list means the target has no named gdbstub registers.
 */
static const HmpArchRegs hmp_arch_regs[] = {
    { "aarch64",     { "pc", "sp" } },
    { "alpha",       { "pc", "sp" } },
    { "arm",         { "pc", "sp", "r1" } },
    { "avr",         { "pc", "sp", "r1" } },
    { "hexagon",     { "pc", "r01" } },
    { "hppa",        { } },
    { "i386",        { "eip", "cs.limit", "gdt.base", "ftw" } },
    { "loongarch64", { "pc", "r1" } },
    { "m68k",        { "pc", "d1", "ssp", "srp" } },
    { "microblaze",  { "rpc", "r1" } },
    { "mips",        { } },
    { "mipsel",      { } },
    { "mips64",      { } },
    { "mips64el",    { } },
    { "or1k",        { "npc", "r1" } },
    { "ppc",         { "pc", "r1" } },
    { "ppc64",       { "pc", "r1" } },
    { "riscv32",     { "pc", "x1", "s0", "x0h" } },
    { "riscv64",     { "pc", "x1", "s0", "x0h" } },
    { "rx",          { "pc", "r1" } },
    { "s390x",       { "pswa", "r1" } },
    { "sh4",         { } },
    { "sh4eb",       { } },
    { "sparc",       { "pc", "npc", "sp" } },
    { "sparc64",     { "pc", "sp", "pstate", "asi" } },
    { "tricore",     { } },
    { "x86_64",      { "rip", "cs.limit", "gdt.base", "ftw" } },
    { "xtensa",      { } },
    { "xtensaeb",    { } },
};

static const HmpArchRegs *hmp_test_registers(const char *arch)
{
    for (int i = 0; i < ARRAY_SIZE(hmp_arch_regs); i++) {
        if (!strcmp(arch, hmp_arch_regs[i].arch)) {
            return &hmp_arch_regs[i];
        }
    }
    return NULL;
}

/* Run through the list of pre-defined commands */
static void test_commands(QTestState *qts)
{
    char *response;
    int i;

    for (i = 0; hmp_cmds[i] != NULL; i++) {
        response = qtest_hmp(qts, "%s", hmp_cmds[i]);
        if (verbose) {
            fprintf(stderr,
                    "\texecute HMP command: %s\n"
                    "\tresult             : %s\n",
                    hmp_cmds[i], response);
        }
        g_free(response);
    }

}

/* Run through all info commands and call them blindly (without arguments) */
static void test_info_commands(QTestState *qts)
{
    char *resp, *info, *info_buf, *endp;

    info_buf = info = qtest_hmp(qts, "help info");

    while (*info) {
        /* Extract the info command, ignore parameters and description */
        g_assert(strncmp(info, "info ", 5) == 0);
        endp = strchr(&info[5], ' ');
        g_assert(endp != NULL);
        *endp = '\0';
        /* Now run the info command */
        if (verbose) {
            fprintf(stderr, "\t%s\n", info);
        }
        resp = qtest_hmp(qts, "%s", info);
        g_free(resp);
        /* And move forward to the next line */
        info = strchr(endp + 1, '\n');
        if (!info) {
            break;
        }
        info += 1;
    }

    g_free(info_buf);
}

static uint64_t hmp_print(QTestState *qts, const char *expr)
{
    g_autofree char *response = qtest_hmp(qts, "p /x %s", expr);
    char *end;
    uint64_t val;

    if (verbose) {
        fprintf(stderr,
                "\tprint HMP expression: %s\n"
                "\tresult              : %s\n",
                expr, response);
    }

    g_strstrip(response);
    g_assert_null(strstr(response, "unknown register"));
    g_assert_true(g_str_has_prefix(response, "0x"));
    val = g_ascii_strtoull(response, &end, 16);
    g_assert_cmpstr(end, ==, "");

    return val;
}

static void check_hmp_register(QTestState *qts, const char *name)
{
    g_autofree char *reg = g_strdup_printf("$%s", name);
    g_autofree char *add = g_strdup_printf("$%s + 8", name);
    g_autofree char *sub = g_strdup_printf("$%s - $%s", name, name);
    uint64_t val = hmp_print(qts, reg);

    g_assert_cmphex(hmp_print(qts, add), ==, val + 8);
    g_assert_cmphex(hmp_print(qts, sub), ==, 0);
}

static void test_hmp_expressions(QTestState *qts)
{
    g_autofree char *response = NULL;

    g_assert_cmphex(hmp_print(qts, "1 + 2 * 3"), ==, 7);
    g_assert_cmphex(hmp_print(qts, "(1 + 2) * 3"), ==, 9);
    g_assert_cmphex(hmp_print(qts, "0x100 - 1"), ==, 0xff);
    g_assert_cmphex(hmp_print(qts, "7 % 4"), ==, 3);
    g_assert_cmphex(hmp_print(qts, "0xff & ~0xf"), ==, 0xf0);
    g_assert_cmphex(hmp_print(qts, "-1"), ==, UINT64_MAX);
    /* Unlike C, & | ^ bind tighter than + - */
    g_assert_cmphex(hmp_print(qts, "2 + 3 | 4"), ==, 9);

    response = qtest_hmp(qts, "p 1 / 0");
    g_assert_nonnull(strstr(response, "division by zero"));
}

static bool machine_has_cpu(QTestState *qts)
{
    QDict *resp = qtest_qmp(qts, "{ 'execute': 'query-cpus-fast' }");
    bool ret = !qlist_empty(qdict_get_qlist(resp, "return"));

    qobject_unref(resp);
    return ret;
}

static void test_hmp_registers(QTestState *qts)
{
    const HmpArchRegs *ar = hmp_test_registers(qtest_get_arch());
    g_autofree char *response = NULL;
    g_autofree char *pc_response = NULL;

    g_assert_nonnull(ar);
    if (!machine_has_cpu(qts)) {
        return;
    }

    for (int i = 0; i < ARRAY_SIZE(ar->regs) && ar->regs[i]; i++) {
        check_hmp_register(qts, ar->regs[i]);
    }

    /* An unknown name must be rejected without crashing QEMU. */
    response = qtest_hmp(qts, "p $unknown_register");
    g_assert_nonnull(strstr(response, "unknown register"));

    /* Catch targets that gain named registers, so the table gets updated. */
    if (!ar->regs[0]) {
        pc_response = qtest_hmp(qts, "p $pc");
        g_assert_nonnull(strstr(pc_response, "unknown register"));
    }
}

static void test_machine(gconstpointer data)
{
    const char *machine = data;
    char *args;
    QTestState *qts;

    args = g_strdup_printf("-S -M %s", machine);
    qts = qtest_init(args);

    test_info_commands(qts);
    test_commands(qts);
    test_hmp_expressions(qts);
    test_hmp_registers(qts);

    qtest_quit(qts);
    g_free(args);
}

static void add_machine_test_case(const char *mname)
{
    char *path;

    path = g_strdup_printf("hmp/%s", mname);
    qtest_add_data_func(path, mname, test_machine);
    g_free(path);
}

int main(int argc, char **argv)
{
    char *v_env = getenv("V");
    g_autofree char *machine_opts = g_strdup("none -m 2");

    if (v_env && atoi(v_env) >= 2) {
        verbose = true;
    }

    g_test_init(&argc, &argv, NULL);

    qtest_cb_for_every_machine(add_machine_test_case, g_test_quick());

    /* as none machine has no memory by default, add a test case with memory */
    qtest_add_data_func("hmp/none+2MB", machine_opts, test_machine);

    return g_test_run();
}
