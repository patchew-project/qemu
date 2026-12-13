/*
 * QTest Testcase for SiFive PLIC (Platform-Level Interrupt Controller)
 *
 * Copyright (c) 2026 Davi de Oliveira Mendonça <daviolimen2007@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "libqtest.h"

#define PLIC_BASE_ADDR      0x0c000000

#define UART0_BASE_ADDR     0x10000000

static void test_plic_enabled_source_completion(void)
{
    QTestState *qts = qtest_init("-machine virt,aia=none -smp 1 -m 128M");

    uint32_t val;

    /*
     * We configure the interrupt source 10 on context 0
     * then generate a second UART THRE request without
     * completing the first claimed interrupt, then we
     * write its completion ID and check it
     * Expected result is:
     * The final claim should return 0xa
     */

    qtest_writel(qts, PLIC_BASE_ADDR + 0x28, 0x1); /* set INT10 priority */
    qtest_writel(qts, PLIC_BASE_ADDR + 0x2000, 0x400); /* enable INT10 */
    qtest_writel(qts, PLIC_BASE_ADDR + 0x200000, 0x0); /* set ctx 0 threshold */
    qtest_writeb(qts, UART0_BASE_ADDR + 0x1, 0x2); /* enable THRE interrupt */

    val = qtest_readl(qts, PLIC_BASE_ADDR + 0x200004); /* get claim result */
    g_assert_cmphex(val, ==, 0xa);
    val = qtest_readb(qts, UART0_BASE_ADDR + 0x2); /* get IIR result */
    g_assert_cmphex(val, ==, 0x2);

    qtest_writeb(qts, UART0_BASE_ADDR + 0x1, 0x0); /* disable THRE interrupt */
    qtest_writeb(qts, UART0_BASE_ADDR + 0x1, 0x2); /* re-enable THRE INT */
    val = qtest_readb(qts, UART0_BASE_ADDR + 0x2); /* get UART IIR */
    g_assert_cmphex(val, ==, 0x2);
    val = qtest_readl(qts, PLIC_BASE_ADDR + 0x1000); /* get pending register */
    g_assert_cmphex(val, ==, 0x400);

    qtest_writel(qts, PLIC_BASE_ADDR + 0x200004, 0xa); /* write INT10 compl */
    val = qtest_readl(qts, PLIC_BASE_ADDR + 0x200004); /* get final claim */
    g_assert_cmphex(val, ==, 0xa);

    qtest_quit(qts);
}

static void test_plic_disabled_source_completion(void)
{
    QTestState *qts = qtest_init("-machine virt,aia=none -smp 1 -m 128M");

    uint32_t val;

    /*
     * We configure the interrupt source 10 on context 0
     * then generate a second UART THRE request without
     * completing the first claimed interrupt, then we
     * disable interrupt source 10, write its completion
     * ID and re-enable it
     * Expected result is:
     * The final claim should return 0x0
     */

    qtest_writel(qts, PLIC_BASE_ADDR + 0x28, 0x1); /* set INT10 priority */
    qtest_writel(qts, PLIC_BASE_ADDR + 0x2000, 0x400); /* enable INT10 */
    qtest_writel(qts, PLIC_BASE_ADDR + 0x200000, 0x0); /* set ctx 0 threshold */
    qtest_writeb(qts, UART0_BASE_ADDR + 0x1, 0x2); /* enable THRE interrupt */

    val = qtest_readl(qts, PLIC_BASE_ADDR + 0x200004); /* get claim result */
    g_assert_cmphex(val, ==, 0xa);
    val = qtest_readb(qts, UART0_BASE_ADDR + 0x2); /* get IIR result */
    g_assert_cmphex(val, ==, 0x2);

    qtest_writeb(qts, UART0_BASE_ADDR + 0x1, 0x0); /* disable THRE interrupt */
    qtest_writeb(qts, UART0_BASE_ADDR + 0x1, 0x2); /* re-enable THRE INT */
    val = qtest_readb(qts, UART0_BASE_ADDR + 0x2); /* get UART IIR */
    g_assert_cmphex(val, ==, 0x2);
    val = qtest_readl(qts, PLIC_BASE_ADDR + 0x1000); /* get pending register */
    g_assert_cmphex(val, ==, 0x400);

    qtest_writel(qts, PLIC_BASE_ADDR + 0x2000, 0x0); /* disable INT10 */
    val = qtest_readl(qts, PLIC_BASE_ADDR + 0x2000); /* get enable bits */
    g_assert_cmphex(val, ==, 0x0);

    qtest_writel(qts, PLIC_BASE_ADDR + 0x200004, 0xa); /* write INT10 compl */
    qtest_writel(qts, PLIC_BASE_ADDR + 0x2000, 0x400); /* re-enable INT10 */
    val = qtest_readl(qts, PLIC_BASE_ADDR + 0x2000); /* get enable bits */
    g_assert_cmphex(val, ==, 0x400);

    val = qtest_readl(qts, PLIC_BASE_ADDR + 0x200004); /* get final claim */
    g_assert_cmphex(val, ==, 0x0);

    qtest_quit(qts);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    qtest_add_func("/sifive/sifive-plic/plic-enabled-source-completion",
                   test_plic_enabled_source_completion);
    qtest_add_func("/sifive/sifive-plic/plic-disabled-source-completion",
                   test_plic_disabled_source_completion);

    return g_test_run();
}
