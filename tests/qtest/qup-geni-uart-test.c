/*
 * QTest testcase for the QUP GENI UART
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "libqtest.h"
#include "qemu/bswap.h"
#include "qemu/module.h"
#include "qemu/sockets.h"
#include "qobject/qdict.h"
#include "qup-geni-se-regs.h"

/* VIRT_QUP_UART0 on the hexagon virt machine; wired to serial_hd(1) */
#define QUP_BASE                    0x10004000

#define TEST_RAM                    0x00010000

#define SE_UART_LOOPBACK_CFG        0x22c
#define SE_UART_TX_TRANS_LEN        0x270

#define UART_START_TX               0x1
#define UART_START_READ             0x1

#define DEF_TX_WM                   2
#define UART_RX_WM                  2

static uint32_t qup_read(QTestState *qts, uint32_t off)
{
    return qtest_readl(qts, QUP_BASE + off);
}

static void qup_write(QTestState *qts, uint32_t off, uint32_t val)
{
    qtest_writel(qts, QUP_BASE + off, val);
}

static QTestState *qup_init_with(int *sock_fd, const char *extra)
{
    g_autofree char *sock_dir = NULL;
    g_autofree char *sock_path = NULL;
    int listen_fd;
    QTestState *qts;

    sock_dir = g_dir_make_tmp("qtest-qup-XXXXXX", NULL);
    g_assert_nonnull(sock_dir);
    sock_path = g_strdup_printf("%s/sock", sock_dir);

    listen_fd = qtest_socket_server(sock_path);

    qts = qtest_initf("-machine virt "
                      "-chardev socket,id=qup0,path=%s "
                      "-serial null -serial chardev:qup0 %s", sock_path, extra);

    *sock_fd = accept(listen_fd, NULL, NULL);
    g_assert_cmpint(*sock_fd, >=, 0);
    close(listen_fd);

    unlink(sock_path);
    rmdir(sock_dir);

    return qts;
}

static QTestState *qup_init(int *sock_fd)
{
    return qup_init_with(sock_fd, "");
}

static bool qup_recv(QTestState *qts, int fd, uint8_t *buf, size_t len)
{
    size_t got = 0;

    for (int i = 0; i < 100 && got < len; i++) {
        GPollFD pfd = { .fd = fd, .events = G_IO_IN };
        ssize_t n;

        if (g_poll(&pfd, 1, 50) > 0) {
            n = read(fd, buf + got, len - got);
            if (n > 0) {
                got += n;
                continue;
            }
        }
        qup_read(qts, SE_GENI_STATUS);
    }

    return got == len;
}

static uint32_t qup_wait_bits(QTestState *qts, uint32_t off, uint32_t mask)
{
    uint32_t val = 0;

    for (int i = 0; i < 100; i++) {
        val = qup_read(qts, off);
        if ((val & mask) == mask) {
            break;
        }
        g_usleep(1000);
    }

    return val;
}

static void qup_start_tx(QTestState *qts, uint32_t len)
{
    qup_write(qts, SE_UART_TX_TRANS_LEN, len);
    qup_write(qts, SE_GENI_M_CMD0, UART_START_TX << M_OPCODE_SHFT);
}

static void qup_start_rx(QTestState *qts)
{
    qup_write(qts, SE_GENI_RX_WATERMARK_REG, UART_RX_WM);
    qup_write(qts, SE_GENI_S_IRQ_EN,
              S_RX_FIFO_WATERMARK | S_RX_FIFO_LAST);
    qup_write(qts, SE_GENI_S_CMD0, UART_START_READ << M_OPCODE_SHFT);
    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS) & S_GENI_CMD_ACTIVE, ==,
                    S_GENI_CMD_ACTIVE);
}

static void test_tx_watermark_is_level(void)
{
    QTestState *qts;
    int fd;

    qts = qup_init(&fd);

    qup_write(qts, SE_GENI_TX_WATERMARK_REG, DEF_TX_WM);

    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS) & M_GENI_CMD_ACTIVE, ==, 0);
    g_assert_cmphex(qup_read(qts, SE_GENI_M_IRQ_STATUS) &
                    M_TX_FIFO_WATERMARK, ==, M_TX_FIFO_WATERMARK);

    qup_write(qts, SE_GENI_M_IRQ_EN, M_TX_FIFO_WATERMARK);
    g_assert_cmphex(qup_read(qts, SE_GENI_M_IRQ_STATUS) &
                    M_TX_FIFO_WATERMARK, ==, M_TX_FIFO_WATERMARK);

    qup_write(qts, SE_GENI_TX_WATERMARK_REG, 0);
    g_assert_cmphex(qup_read(qts, SE_GENI_M_IRQ_STATUS) &
                    M_TX_FIFO_WATERMARK, ==, 0);

    close(fd);
    qtest_quit(qts);
}

static void test_tx_watermark_reasserts(void)
{
    QTestState *qts;
    uint8_t buf[4];
    int fd;

    qts = qup_init(&fd);

    /* As the Linux console does: send, clear the watermark, wait for it */
    qup_write(qts, SE_GENI_TX_WATERMARK_REG, DEF_TX_WM);
    qup_start_tx(qts, sizeof(buf));
    qup_write(qts, SE_GENI_TX_FIFOn, 0x44434241);
    qup_write(qts, SE_GENI_M_IRQ_CLEAR, M_TX_FIFO_WATERMARK);
    g_assert_cmphex(qup_read(qts, SE_GENI_M_IRQ_STATUS) &
                    M_TX_FIFO_WATERMARK, ==, M_TX_FIFO_WATERMARK);
    g_assert_true(qup_recv(qts, fd, buf, sizeof(buf)));
    g_assert_cmpmem(buf, sizeof(buf), "ABCD", 4);

    close(fd);
    qtest_quit(qts);
}

static void test_tx_honours_trans_len(void)
{
    /* "@AB\0" packed little-endian into one FIFO word */
    const uint8_t expect[4] = { '@', 'A', 'B', 0x00 };
    uint8_t buf[4] = { 0xff, 0xff, 0xff, 0xff };
    QTestState *qts;
    int fd;

    qts = qup_init(&fd);

    qup_write(qts, SE_GENI_TX_WATERMARK_REG, DEF_TX_WM);
    qup_start_tx(qts, sizeof(expect));
    qup_write(qts, SE_GENI_TX_FIFOn, 0x00424140);

    g_assert_true(qup_recv(qts, fd, buf, sizeof(buf)));
    g_assert_cmpmem(buf, sizeof(buf), expect, sizeof(expect));

    close(fd);
    qtest_quit(qts);
}

static void test_tx_fifo_backpressure(void)
{
    const size_t max_blocking = 40000;
    const size_t extra = 512;
    g_autofree uint8_t *out = g_malloc((max_blocking + extra) * 4);
    size_t sent = 0;
    size_t got = 0;
    bool blocked = false;
    QTestState *qts;
    int fd;

    qts = qup_init(&fd);

    qup_write(qts, SE_GENI_TX_WATERMARK_REG, DEF_TX_WM);
    qup_start_tx(qts, 1U << 20);

    while (!blocked && sent < max_blocking) {
        qup_write(qts, SE_GENI_TX_FIFOn, sent++);
        blocked = qup_read(qts, SE_GENI_TX_FIFO_STATUS) != 0;
    }
    g_assert_true(blocked);

    for (size_t i = 0; i < extra;) {
        if (qup_read(qts, SE_GENI_TX_FIFO_STATUS) < 32) {
            qup_write(qts, SE_GENI_TX_FIFOn, sent++);
            i++;
        } else {
            GPollFD pfd = { .fd = fd, .events = G_IO_IN };

            if (g_poll(&pfd, 1, 10) > 0) {
                ssize_t n = read(fd, out + got, sizeof(uint32_t) * sent - got);

                g_assert_cmpint(n, >, 0);
                got += n;
            }
        }
    }

    for (int i = 0; i < 1000 && got < sizeof(uint32_t) * sent; i++) {
        GPollFD pfd = { .fd = fd, .events = G_IO_IN };

        if (g_poll(&pfd, 1, 10) > 0) {
            ssize_t n = read(fd, out + got, sizeof(uint32_t) * sent - got);

            g_assert_cmpint(n, >, 0);
            got += n;
        }
        qup_read(qts, SE_GENI_STATUS);
    }
    g_assert_cmpuint(got, ==, sizeof(uint32_t) * sent);
    for (size_t i = 0; i < sent; i++) {
        g_assert_cmphex(ldl_le_p(out + 4 * i), ==, i);
    }
    g_assert_cmphex(qup_read(qts, SE_GENI_TX_FIFO_STATUS), ==, 0);

    close(fd);
    qtest_quit(qts);
}

static void test_tx_command_retires(void)
{
    uint8_t buf[2];
    QTestState *qts;
    int fd;

    qts = qup_init(&fd);

    qup_write(qts, SE_GENI_TX_WATERMARK_REG, DEF_TX_WM);
    qup_start_tx(qts, 2);

    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS) & M_GENI_CMD_ACTIVE, ==,
                    M_GENI_CMD_ACTIVE);

    qup_write(qts, SE_GENI_TX_FIFOn, 0x00004241); /* "AB" */
    g_assert_true(qup_recv(qts, fd, buf, sizeof(buf)));

    g_assert_cmphex(qup_read(qts, SE_GENI_M_IRQ_STATUS) & M_CMD_DONE, ==,
                    M_CMD_DONE);
    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS) & M_GENI_CMD_ACTIVE, ==, 0);

    qup_start_tx(qts, 2);
    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS) & M_GENI_CMD_ACTIVE, ==,
                    M_GENI_CMD_ACTIVE);
    qup_write(qts, SE_GENI_TX_FIFOn, 0x00004443); /* "CD" */
    g_assert_true(qup_recv(qts, fd, buf, sizeof(buf)));
    g_assert_cmpmem(buf, sizeof(buf), "CD", 2);

    close(fd);
    qtest_quit(qts);
}

static void test_rx_raises_secondary_irq(void)
{
    const uint8_t in[8] = { 'w', 'x', 'y', 'z', 'W', 'X', 'Y', 'Z' };
    QTestState *qts;
    uint32_t s_irq;
    int fd;

    qts = qup_init(&fd);
    qup_start_rx(qts);

    g_assert_cmpint(write(fd, in, sizeof(in)), ==, sizeof(in));

    s_irq = qup_wait_bits(qts, SE_GENI_S_IRQ_STATUS, S_RX_FIFO_WATERMARK);
    g_assert_cmphex(s_irq & S_RX_FIFO_WATERMARK, ==, S_RX_FIFO_WATERMARK);

    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFO_STATUS) & RX_FIFO_WC_MSK,
                    ==, 2);
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFOn), ==, 0x7a797877);
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFOn), ==, 0x5a595857);

    qup_write(qts, SE_GENI_S_IRQ_CLEAR, s_irq);
    g_assert_cmphex(qup_read(qts, SE_GENI_S_IRQ_STATUS) &
                    S_RX_FIFO_WATERMARK, ==, 0);

    close(fd);
    qtest_quit(qts);
}

static void test_rx_last_partial_word(void)
{
    QTestState *qts;
    uint32_t status;
    int fd;

    qts = qup_init(&fd);
    qup_start_rx(qts);

    g_assert_cmpint(write(fd, "q", 1), ==, 1);

    status = qup_wait_bits(qts, SE_GENI_RX_FIFO_STATUS, RX_LAST);

    g_assert_cmphex(status & RX_FIFO_WC_MSK, ==, 1);
    g_assert_cmphex(status & RX_LAST, ==, RX_LAST);
    g_assert_cmpuint((status & RX_LAST_BYTE_VALID_MSK) >>
                     RX_LAST_BYTE_VALID_SHFT, ==, 1);

    g_assert_cmphex(qup_read(qts, SE_GENI_S_IRQ_STATUS) & S_RX_FIFO_LAST,
                    ==, S_RX_FIFO_LAST);

    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFOn) & 0xff, ==, 'q');

    status = qup_read(qts, SE_GENI_RX_FIFO_STATUS);
    g_assert_cmphex(status & RX_FIFO_WC_MSK, ==, 0);
    g_assert_cmphex(status & RX_LAST, ==, 0);

    close(fd);
    qtest_quit(qts);
}

static void test_rx_packs_across_bursts(void)
{
    QTestState *qts;
    uint32_t status;
    int fd;

    qts = qup_init(&fd);
    qup_start_rx(qts);

    g_assert_cmpint(write(fd, "ab", 2), ==, 2);
    qup_wait_bits(qts, SE_GENI_S_IRQ_STATUS, S_RX_FIFO_LAST);
    g_assert_cmpint(write(fd, "cdefg", 5), ==, 5);
    qup_wait_bits(qts, SE_GENI_S_IRQ_STATUS, S_RX_FIFO_WATERMARK);

    status = qup_read(qts, SE_GENI_RX_FIFO_STATUS);
    g_assert_cmphex(status & RX_FIFO_WC_MSK, ==, 2);
    g_assert_cmpuint((status & RX_LAST_BYTE_VALID_MSK) >>
                     RX_LAST_BYTE_VALID_SHFT, ==, 3);
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFOn), ==, 0x64636261);
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFOn), ==, 0x00676665);

    close(fd);
    qtest_quit(qts);
}

static void test_rx_short_word_not_extended_after_status(void)
{
    QTestState *qts;
    uint32_t status;
    int fd;

    qts = qup_init(&fd);
    qup_start_rx(qts);

    g_assert_cmpint(write(fd, "abc", 3), ==, 3);
    qup_wait_bits(qts, SE_GENI_S_IRQ_STATUS, S_RX_FIFO_LAST);
    status = qup_read(qts, SE_GENI_RX_FIFO_STATUS);
    g_assert_cmphex(status & RX_FIFO_WC_MSK, ==, 1);
    g_assert_cmpuint((status & RX_LAST_BYTE_VALID_MSK) >>
                     RX_LAST_BYTE_VALID_SHFT, ==, 3);

    g_assert_cmpint(write(fd, "d", 1), ==, 1);
    for (int i = 0; i < 20; i++) {
        status = qup_read(qts, SE_GENI_RX_FIFO_STATUS);
        g_assert_cmphex(status & RX_FIFO_WC_MSK, ==, 1);
        g_assert_cmpuint((status & RX_LAST_BYTE_VALID_MSK) >>
                         RX_LAST_BYTE_VALID_SHFT, ==, 3);
        g_usleep(1000);
    }
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFOn), ==, 0x00636261);

    status = qup_wait_bits(qts, SE_GENI_S_IRQ_STATUS, S_RX_FIFO_LAST);
    g_assert_cmphex(status & S_RX_FIFO_LAST, ==, S_RX_FIFO_LAST);
    status = qup_read(qts, SE_GENI_RX_FIFO_STATUS);
    g_assert_cmphex(status & RX_FIFO_WC_MSK, ==, 1);
    g_assert_cmpuint((status & RX_LAST_BYTE_VALID_MSK) >>
                     RX_LAST_BYTE_VALID_SHFT, ==, 1);
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFOn), ==, 'd');

    close(fd);
    qtest_quit(qts);
}

static void test_loopback_raises_rx_events(void)
{
    QTestState *qts;
    uint32_t status;
    int fd;

    qts = qup_init(&fd);
    qup_write(qts, SE_UART_LOOPBACK_CFG, 1);
    qup_start_rx(qts);
    qup_start_tx(qts, 3);
    qup_write(qts, SE_GENI_TX_FIFOn, 0x00636261);

    g_assert_cmphex(qup_read(qts, SE_GENI_S_IRQ_STATUS) & S_RX_FIFO_LAST,
                    ==, S_RX_FIFO_LAST);
    status = qup_read(qts, SE_GENI_RX_FIFO_STATUS);
    g_assert_cmphex(status & RX_FIFO_WC_MSK, ==, 1);
    g_assert_cmpuint((status & RX_LAST_BYTE_VALID_MSK) >>
                     RX_LAST_BYTE_VALID_SHFT, ==, 3);
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFOn), ==, 0x00636261);

    close(fd);
    qtest_quit(qts);
}

static void test_loopback_needs_receiver(void)
{
    QTestState *qts;
    int fd;

    qts = qup_init(&fd);
    qup_write(qts, SE_UART_LOOPBACK_CFG, 1);
    qup_write(qts, SE_GENI_S_IRQ_EN,
              S_RX_FIFO_WATERMARK | S_RX_FIFO_LAST);
    qup_start_tx(qts, 3);
    qup_write(qts, SE_GENI_TX_FIFOn, 0x00636261);

    g_assert_cmphex(qup_read(qts, SE_GENI_M_IRQ_STATUS) & M_CMD_DONE, ==,
                    M_CMD_DONE);
    g_assert_cmphex(qup_read(qts, SE_GENI_S_IRQ_STATUS) &
                    (S_RX_FIFO_WATERMARK | S_RX_FIFO_LAST), ==, 0);
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFO_STATUS) & RX_FIFO_WC_MSK,
                    ==, 0);

    close(fd);
    qtest_quit(qts);
}

static void test_rx_watermark_zero_disables(void)
{
    QTestState *qts;
    int fd;

    qts = qup_init(&fd);
    qup_write(qts, SE_UART_LOOPBACK_CFG, 1);
    qup_start_rx(qts);
    qup_write(qts, SE_GENI_RX_WATERMARK_REG, 0);
    qup_start_tx(qts, 4);
    qup_write(qts, SE_GENI_TX_FIFOn, 0x64636261);

    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFO_STATUS) & RX_FIFO_WC_MSK,
                    ==, 1);
    g_assert_cmphex(qup_read(qts, SE_GENI_S_IRQ_STATUS) &
                    S_RX_FIFO_WATERMARK, ==, 0);

    close(fd);
    qtest_quit(qts);
}

static void test_tx_fifo_write_without_command(void)
{
    QTestState *qts;
    int fd;

    qts = qup_init(&fd);
    qup_write(qts, SE_GENI_TX_WATERMARK_REG, DEF_TX_WM);
    for (int i = 0; i < 4; i++) {
        qup_write(qts, SE_GENI_TX_FIFOn, 0x64636261);
    }

    g_assert_cmphex(qup_read(qts, SE_GENI_M_IRQ_STATUS) &
                    M_TX_FIFO_WATERMARK, ==, M_TX_FIFO_WATERMARK);

    close(fd);
    qtest_quit(qts);
}

static void test_tx_abort(void)
{
    QTestState *qts;
    uint8_t buf[2];
    int fd;

    qts = qup_init(&fd);
    qup_start_tx(qts, 8);
    qup_write(qts, SE_GENI_M_CMD_CTRL, GENI_CMD_ABORT);

    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS) & M_GENI_CMD_ACTIVE, ==, 0);
    g_assert_cmphex(qup_read(qts, SE_GENI_M_IRQ_STATUS) & M_CMD_ABORT, ==,
                    M_CMD_ABORT);

    qup_start_tx(qts, 2);
    qup_write(qts, SE_GENI_TX_FIFOn, 0x00004241);
    g_assert_true(qup_recv(qts, fd, buf, sizeof(buf)));
    g_assert_cmpmem(buf, sizeof(buf), "AB", 2);

    close(fd);
    qtest_quit(qts);
}

static void test_rx_cancel_flushes(void)
{
    QTestState *qts;
    int fd;

    qts = qup_init(&fd);
    qup_start_rx(qts);
    g_assert_cmpint(write(fd, "abc", 3), ==, 3);
    qup_wait_bits(qts, SE_GENI_S_IRQ_STATUS, S_RX_FIFO_LAST);
    qup_read(qts, SE_GENI_RX_FIFO_STATUS);

    qup_write(qts, SE_GENI_S_CMD_CTRL, GENI_CMD_CANCEL);
    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS) & S_GENI_CMD_ACTIVE, ==, 0);
    g_assert_cmphex(qup_read(qts, SE_GENI_S_IRQ_STATUS) & S_CMD_CANCEL, ==,
                    S_CMD_CANCEL);
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFO_STATUS), ==, 0);

    qup_start_rx(qts);
    g_assert_cmpint(write(fd, "xy", 2), ==, 2);
    qup_wait_bits(qts, SE_GENI_S_IRQ_STATUS, S_RX_FIFO_LAST);
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFOn), ==, 0x00007978);

    close(fd);
    qtest_quit(qts);
}

static void test_reset(void)
{
    QTestState *qts;
    int fd;

    qts = qup_init(&fd);
    qup_write(qts, SE_GENI_TX_WATERMARK_REG, 0);
    qup_write(qts, SE_UART_LOOPBACK_CFG, 1);
    qup_write(qts, SE_GENI_M_IRQ_EN, M_CMD_DONE);
    qup_start_tx(qts, 4);
    qup_start_rx(qts);

    qtest_qmp_assert_success(qts, "{'execute': 'system_reset'}");

    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS), ==, 0);
    g_assert_cmphex(qup_read(qts, SE_UART_LOOPBACK_CFG), ==, 0);
    g_assert_cmphex(qup_read(qts, SE_GENI_M_IRQ_EN), ==, 0);
    g_assert_cmphex(qup_read(qts, SE_GENI_TX_WATERMARK_REG), ==, DEF_TX_WM);
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_WATERMARK_REG), ==, UART_RX_WM);
    g_assert_cmphex(qup_read(qts, SE_GENI_RX_FIFO_STATUS), ==, 0);

    close(fd);
    qtest_quit(qts);
}

static void test_reset_with_queued_tx(void)
{
    bool blocked = false;
    uint32_t sent = 0;
    QTestState *qts;
    int fd;

    qts = qup_init(&fd);

    /* Nobody reads the socket, so the backend eventually refuses data */
    qup_start_tx(qts, 1U << 20);
    while (!blocked && sent < 40000) {
        qup_write(qts, SE_GENI_TX_FIFOn, sent++);
        blocked = qup_read(qts, SE_GENI_TX_FIFO_STATUS) != 0;
    }
    g_assert_true(blocked);

    qtest_qmp_assert_success(qts, "{'execute': 'system_reset'}");

    g_assert_cmphex(qup_read(qts, SE_GENI_TX_FIFO_STATUS), ==, 0);
    g_assert_cmphex(qup_read(qts, SE_GENI_M_IRQ_STATUS) &
                    M_TX_FIFO_WATERMARK, ==, M_TX_FIFO_WATERMARK);

    close(fd);
    qtest_quit(qts);
}

static void test_dma_tx(void)
{
    const uint8_t data[] = { 0x00, 0x41, 0xff, 0x42, 0x00 };
    uint8_t out[sizeof(data)];
    int fd;
    QTestState *qts = qup_init(&fd);

    qtest_memwrite(qts, TEST_RAM, data, sizeof(data));
    qup_write(qts, SE_GENI_DMA_MODE_EN, 1);
    qup_write(qts, SE_DMA_TX_IRQ_EN_SET, DMA_DONE | DMA_ERROR);
    qup_start_tx(qts, sizeof(data));
    qup_write(qts, SE_DMA_TX_PTR_L, TEST_RAM);
    qup_write(qts, SE_DMA_TX_PTR_H, 0);
    qup_write(qts, SE_DMA_TX_LEN, sizeof(data));
    g_assert_true(qup_recv(qts, fd, out, sizeof(out)));
    g_assert_cmpmem(out, sizeof(out), data, sizeof(data));
    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT), ==, DMA_DONE);
    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS) & M_GENI_CMD_ACTIVE, ==, 0);
    qup_write(qts, SE_DMA_TX_IRQ_CLR, DMA_DONE);
    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT), ==, 0);
    qup_write(qts, SE_DMA_TX_FSM_RST, 1);
    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT), ==, DMA_RESET_DONE);
    close(fd);
    qtest_quit(qts);
}

static void test_dma_tx_before_command(void)
{
    const uint8_t data[] = { 0x10, 0x20, 0x30, 0x40, 0x50 };
    uint8_t out[sizeof(data)];
    int fd;
    QTestState *qts = qup_init(&fd);

    qtest_memwrite(qts, TEST_RAM, data, sizeof(data));
    qup_write(qts, SE_GENI_DMA_MODE_EN, 1);
    qup_write(qts, SE_DMA_TX_IRQ_EN_SET, DMA_DONE);
    qup_write(qts, SE_DMA_TX_PTR_L, TEST_RAM);
    qup_write(qts, SE_DMA_TX_PTR_H, 0);
    qup_write(qts, SE_DMA_TX_LEN, sizeof(data));
    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT), ==, 0);

    qup_start_tx(qts, sizeof(data));
    g_assert_true(qup_recv(qts, fd, out, sizeof(out)));
    g_assert_cmpmem(out, sizeof(out), data, sizeof(data));
    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT), ==, DMA_DONE);
    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS) & M_GENI_CMD_ACTIVE, ==, 0);

    qup_write(qts, SE_DMA_TX_IRQ_CLR, DMA_DONE);
    qup_start_tx(qts, sizeof(data));
    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT), ==, 0);
    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS) & M_GENI_CMD_ACTIVE, ==,
                    M_GENI_CMD_ACTIVE);

    close(fd);
    qtest_quit(qts);
}

static void test_dma_mode_off_drops_armed_tx(void)
{
    const uint8_t data[] = { 0x10, 0x20, 0x30 };
    uint8_t out[2];
    int fd;
    QTestState *qts = qup_init(&fd);

    qtest_memwrite(qts, TEST_RAM, data, sizeof(data));
    qup_write(qts, SE_GENI_DMA_MODE_EN, 1);
    qup_write(qts, SE_DMA_TX_IRQ_EN_SET, DMA_DONE);
    qup_write(qts, SE_DMA_TX_PTR_L, TEST_RAM);
    qup_write(qts, SE_DMA_TX_PTR_H, 0);
    qup_write(qts, SE_DMA_TX_LEN, sizeof(data));
    qup_write(qts, SE_GENI_DMA_MODE_EN, 0);

    qup_start_tx(qts, sizeof(out));
    qup_write(qts, SE_GENI_TX_FIFOn, 0x00004241); /* "AB" */
    g_assert_true(qup_recv(qts, fd, out, sizeof(out)));
    g_assert_cmpmem(out, sizeof(out), "AB", 2);
    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT), ==, 0);

    close(fd);
    qtest_quit(qts);
}

static void test_dma_rx(void)
{
    const uint8_t data[] = { 0x41, 0x00, 0xff, 0x42, 0x43, 0x44, 0x45 };
    uint8_t out[sizeof(data)];
    int fd;
    QTestState *qts = qup_init(&fd);

    qup_write(qts, SE_GENI_DMA_MODE_EN, 1);
    qup_write(qts, SE_DMA_RX_IRQ_EN_SET, DMA_DONE | DMA_EOT | DMA_ERROR);
    qup_write(qts, SE_GENI_S_CMD0, UART_START_READ << M_OPCODE_SHFT);
    qup_write(qts, SE_DMA_RX_PTR_L, TEST_RAM);
    qup_write(qts, SE_DMA_RX_PTR_H, 0);
    qup_write(qts, SE_DMA_RX_LEN, 4);
    g_assert_cmpint(write(fd, data, sizeof(data)), ==, sizeof(data));
    g_assert_cmphex(qup_wait_bits(qts, SE_DMA_RX_IRQ_STAT, DMA_DONE) & DMA_DONE,
                    ==, DMA_DONE);
    g_assert_cmpuint(qup_read(qts, SE_DMA_RX_LEN_IN), ==, 4);
    qtest_memread(qts, TEST_RAM, out, 4);
    g_assert_cmpmem(out, 4, data, 4);
    qup_write(qts, SE_DMA_RX_IRQ_CLR, DMA_DONE);
    qup_write(qts, SE_DMA_RX_PTR_L, TEST_RAM + 4);
    qup_write(qts, SE_DMA_RX_LEN, 4);
    g_assert_cmphex(qup_wait_bits(qts, SE_DMA_RX_IRQ_STAT, DMA_DONE) & DMA_DONE,
                    ==, DMA_DONE);
    g_assert_cmpuint(qup_read(qts, SE_DMA_RX_LEN_IN), ==, 3);
    qtest_memread(qts, TEST_RAM + 4, out + 4, 3);
    g_assert_cmpmem(out, sizeof(out), data, sizeof(data));
    qup_write(qts, SE_DMA_RX_IRQ_CLR, DMA_DONE);
    qup_write(qts, SE_GENI_S_CMD_CTRL, 4);
    g_assert_cmphex(qup_read(qts, SE_DMA_RX_IRQ_STAT) & DMA_EOT, ==, DMA_EOT);
    qup_write(qts, SE_DMA_RX_IRQ_CLR, DMA_EOT);
    qup_write(qts, SE_DMA_RX_FSM_RST, 1);
    g_assert_cmphex(qup_read(qts, SE_DMA_RX_IRQ_STAT), ==, DMA_RESET_DONE);
    close(fd);
    qtest_quit(qts);
}

static void test_dma_tx_backpressure(void)
{
    const size_t len = 1024 * 1024;
    g_autofree uint8_t *data = g_malloc(len);
    g_autofree uint8_t *out = g_malloc(len);
    size_t got = 0;
    int fd;
    QTestState *qts = qup_init(&fd);

    for (size_t i = 0; i < len; i++) {
        data[i] = i;
    }
    qtest_memwrite(qts, TEST_RAM, data, len);
    qup_write(qts, SE_GENI_DMA_MODE_EN, 1);
    qup_write(qts, SE_DMA_TX_IRQ_EN_SET, DMA_DONE);
    qup_start_tx(qts, len);
    qup_write(qts, SE_DMA_TX_PTR_L, TEST_RAM);
    qup_write(qts, SE_DMA_TX_PTR_H, 0);
    qup_write(qts, SE_DMA_TX_LEN, len);

    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT) & DMA_DONE, ==, 0);
    g_assert_cmphex(qup_read(qts, SE_GENI_STATUS) & M_GENI_CMD_ACTIVE, !=, 0);
    for (int i = 0; i < 10000 && got < len; i++) {
        GPollFD pfd = { .fd = fd, .events = G_IO_IN };
        if (g_poll(&pfd, 1, 10) > 0) {
            ssize_t n = read(fd, out + got, len - got);
            if (n > 0) {
                got += n;
            }
        }
        qup_read(qts, SE_GENI_STATUS);
    }
    g_assert_cmpuint(got, ==, len);
    g_assert_cmpmem(out, len, data, len);
    g_assert_cmphex(qup_wait_bits(qts, SE_DMA_TX_IRQ_STAT, DMA_DONE) & DMA_DONE,
                    ==, DMA_DONE);
    close(fd);
    qtest_quit(qts);
}

static void test_dma_fault(void)
{
    int fd;
    QTestState *qts = qup_init(&fd);

    qup_write(qts, SE_GENI_DMA_MODE_EN, 1);
    qup_start_tx(qts, 4);
    qup_write(qts, SE_DMA_TX_PTR_L, 0);
    qup_write(qts, SE_DMA_TX_PTR_H, 1);
    qup_write(qts, SE_DMA_TX_LEN, 4);
    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT), ==, DMA_ERROR);
    close(fd);
    qtest_quit(qts);
}

static void test_dma_loopback(void)
{
    const uint8_t data[] = { 0, 1, 2, 3, 4, 5, 6 };
    uint8_t received[sizeof(data)];
    GPollFD pfd;
    int fd;
    QTestState *qts = qup_init(&fd);

    qtest_memwrite(qts, TEST_RAM, data, sizeof(data));
    qup_write(qts, SE_GENI_DMA_MODE_EN, 1);
    qup_write(qts, SE_UART_LOOPBACK_CFG, 1);
    qup_write(qts, SE_GENI_S_CMD0, UART_START_READ << M_OPCODE_SHFT);
    qup_write(qts, SE_DMA_RX_PTR_L, TEST_RAM + 0x1000);
    qup_write(qts, SE_DMA_RX_LEN, 4);
    qup_start_tx(qts, sizeof(data));
    qup_write(qts, SE_DMA_TX_PTR_L, TEST_RAM);
    qup_write(qts, SE_DMA_TX_LEN, sizeof(data));
    g_assert_cmphex(qup_read(qts, SE_DMA_RX_IRQ_STAT) & DMA_DONE, ==, DMA_DONE);
    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT) & DMA_DONE, ==, 0);
    g_assert_cmpuint(qup_read(qts, SE_DMA_RX_LEN_IN), ==, 4);
    qup_write(qts, SE_DMA_RX_IRQ_CLR, DMA_DONE);
    qup_write(qts, SE_DMA_RX_PTR_L, TEST_RAM + 0x1004);
    qup_write(qts, SE_DMA_RX_LEN, 4);
    g_assert_cmphex(qup_read(qts, SE_DMA_RX_IRQ_STAT) & DMA_DONE, ==, DMA_DONE);
    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT) & DMA_DONE, ==, DMA_DONE);
    g_assert_cmpuint(qup_read(qts, SE_DMA_RX_LEN_IN), ==, 3);
    qtest_memread(qts, TEST_RAM + 0x1000, received, sizeof(received));
    g_assert_cmpmem(received, sizeof(received), data, sizeof(data));
    pfd = (GPollFD) { .fd = fd, .events = G_IO_IN };
    g_assert_cmpint(g_poll(&pfd, 1, 20), ==, 0);
    close(fd);
    qtest_quit(qts);
}

static void test_dma_self_access(void)
{
    int fd;
    QTestState *qts = qup_init(&fd);

    qup_write(qts, SE_GENI_DMA_MODE_EN, 1);
    qup_start_tx(qts, 4);
    qup_write(qts, SE_DMA_TX_PTR_L, QUP_BASE + SE_GENI_STATUS);
    qup_write(qts, SE_DMA_TX_PTR_H, 0);
    qup_write(qts, SE_DMA_TX_LEN, 4);
    g_assert_cmphex(qup_read(qts, SE_DMA_TX_IRQ_STAT) & DMA_ERROR, ==,
                    DMA_ERROR);
    close(fd);
    qtest_quit(qts);
}

static void test_dma_rx_self_access(void)
{
    int fd;
    QTestState *qts = qup_init(&fd);

    qup_write(qts, SE_GENI_DMA_MODE_EN, 1);
    qup_write(qts, SE_GENI_S_CMD0, UART_START_READ << M_OPCODE_SHFT);
    qup_write(qts, SE_DMA_RX_PTR_L, QUP_BASE + SE_UART_TX_TRANS_LEN);
    qup_write(qts, SE_DMA_RX_PTR_H, 0);
    qup_write(qts, SE_DMA_RX_LEN, 4);
    g_assert_cmpint(write(fd, "abcd", 4), ==, 4);
    g_assert_cmphex(qup_wait_bits(qts, SE_DMA_RX_IRQ_STAT, DMA_DONE) &
                    (DMA_DONE | DMA_ERROR), ==, DMA_DONE);
    g_assert_cmpuint(qup_read(qts, SE_DMA_RX_LEN_IN), ==, 4);
    g_assert_cmphex(qup_read(qts, SE_UART_TX_TRANS_LEN), ==, 0x64636261);
    close(fd);
    qtest_quit(qts);
}

static QTestState *qup_migrate(QTestState *src, int *dst_fd)
{
    g_autofree char *dir = g_dir_make_tmp("qtest-qup-mig-XXXXXX", NULL);
    g_autofree char *file = g_strdup_printf("%s/state", dir);
    g_autofree char *uri = g_strdup_printf("exec:cat > %s", file);
    g_autofree char *args = g_strdup_printf("-incoming 'exec:cat %s'", file);
    QTestState *dst;
    QDict *rsp;

    g_assert_nonnull(dir);
    qtest_qmp_assert_success(src, "{'execute': 'migrate', 'arguments': "
                             "{'uri': %s}}", uri);
    for (int i = 0; i < 1000; i++) {
        const char *status;

        rsp = qtest_qmp(src, "{'execute': 'query-migrate'}");
        status = qdict_get_str(qdict_get_qdict(rsp, "return"), "status");
        g_assert_cmpstr(status, !=, "failed");
        if (!strcmp(status, "completed")) {
            qobject_unref(rsp);
            break;
        }
        qobject_unref(rsp);
        g_usleep(10000);
    }

    dst = qup_init_with(dst_fd, args);
    for (int i = 0; i < 1000; i++) {
        const char *status;

        rsp = qtest_qmp(dst, "{'execute': 'query-status'}");
        status = qdict_get_str(qdict_get_qdict(rsp, "return"), "status");
        if (strcmp(status, "inmigrate")) {
            qobject_unref(rsp);
            break;
        }
        qobject_unref(rsp);
        g_usleep(10000);
    }

    unlink(file);
    rmdir(dir);
    return dst;
}

static void test_migrate_rx_closed_tail(void)
{
    QTestState *src, *dst;
    uint32_t status;
    int src_fd, dst_fd;

    src = qup_init(&src_fd);
    qup_start_rx(src);
    g_assert_cmpint(write(src_fd, "abc", 3), ==, 3);
    qup_wait_bits(src, SE_GENI_S_IRQ_STATUS, S_RX_FIFO_LAST);
    qup_read(src, SE_GENI_RX_FIFO_STATUS);

    dst = qup_migrate(src, &dst_fd);
    qtest_quit(src);
    close(src_fd);

    status = qup_read(dst, SE_GENI_RX_FIFO_STATUS);
    g_assert_cmphex(status & RX_FIFO_WC_MSK, ==, 1);
    g_assert_cmpuint((status & RX_LAST_BYTE_VALID_MSK) >>
                     RX_LAST_BYTE_VALID_SHFT, ==, 3);
    g_assert_cmpint(write(dst_fd, "d", 1), ==, 1);
    for (int i = 0; i < 20; i++) {
        g_assert_cmphex(qup_read(dst, SE_GENI_RX_FIFO_STATUS) & RX_FIFO_WC_MSK,
                        ==, 1);
        g_usleep(1000);
    }
    g_assert_cmphex(qup_read(dst, SE_GENI_RX_FIFOn), ==, 0x00636261);
    qup_wait_bits(dst, SE_GENI_S_IRQ_STATUS, S_RX_FIFO_LAST);
    g_assert_cmphex(qup_read(dst, SE_GENI_RX_FIFOn), ==, 'd');

    close(dst_fd);
    qtest_quit(dst);
}

static void test_migrate_dma_tx_armed(void)
{
    const uint8_t data[] = { 0x61, 0x62, 0x63 };
    uint8_t out[sizeof(data)];
    QTestState *src, *dst;
    int src_fd, dst_fd;

    src = qup_init(&src_fd);
    qtest_memwrite(src, TEST_RAM, data, sizeof(data));
    qup_write(src, SE_GENI_DMA_MODE_EN, 1);
    qup_write(src, SE_DMA_TX_PTR_L, TEST_RAM);
    qup_write(src, SE_DMA_TX_PTR_H, 0);
    qup_write(src, SE_DMA_TX_LEN, sizeof(data));

    dst = qup_migrate(src, &dst_fd);
    qtest_quit(src);
    close(src_fd);

    qup_start_tx(dst, sizeof(data));
    g_assert_true(qup_recv(dst, dst_fd, out, sizeof(out)));
    g_assert_cmpmem(out, sizeof(out), data, sizeof(data));

    close(dst_fd);
    qtest_quit(dst);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    qtest_add_func("/qup-geni-uart/tx-watermark-is-level",
                   test_tx_watermark_is_level);
    qtest_add_func("/qup-geni-uart/tx-watermark-reasserts",
                   test_tx_watermark_reasserts);
    qtest_add_func("/qup-geni-uart/tx-honours-trans-len",
                   test_tx_honours_trans_len);
    qtest_add_func("/qup-geni-uart/tx-fifo-backpressure",
                   test_tx_fifo_backpressure);
    qtest_add_func("/qup-geni-uart/tx-command-retires",
                   test_tx_command_retires);
    qtest_add_func("/qup-geni-uart/rx-raises-secondary-irq",
                   test_rx_raises_secondary_irq);
    qtest_add_func("/qup-geni-uart/rx-last-partial-word",
                   test_rx_last_partial_word);
    qtest_add_func("/qup-geni-uart/rx-packs-across-bursts",
                   test_rx_packs_across_bursts);
    qtest_add_func("/qup-geni-uart/rx-short-word-not-extended-after-status",
                   test_rx_short_word_not_extended_after_status);
    qtest_add_func("/qup-geni-uart/loopback-raises-rx-events",
                   test_loopback_raises_rx_events);
    qtest_add_func("/qup-geni-uart/loopback-needs-receiver",
                   test_loopback_needs_receiver);
    qtest_add_func("/qup-geni-uart/rx-watermark-zero-disables",
                   test_rx_watermark_zero_disables);
    qtest_add_func("/qup-geni-uart/tx-fifo-write-without-command",
                   test_tx_fifo_write_without_command);

    qtest_add_func("/qup-geni-uart/tx-abort", test_tx_abort);
    qtest_add_func("/qup-geni-uart/rx-cancel-flushes", test_rx_cancel_flushes);
    qtest_add_func("/qup-geni-uart/reset", test_reset);
    qtest_add_func("/qup-geni-uart/reset-with-queued-tx",
                   test_reset_with_queued_tx);

    qtest_add_func("/qup-geni-uart/dma-tx", test_dma_tx);
    qtest_add_func("/qup-geni-uart/dma-tx-before-command",
                   test_dma_tx_before_command);
    qtest_add_func("/qup-geni-uart/dma-mode-off-drops-armed-tx",
                   test_dma_mode_off_drops_armed_tx);
    qtest_add_func("/qup-geni-uart/dma-rx", test_dma_rx);
    qtest_add_func("/qup-geni-uart/dma-fault", test_dma_fault);
    qtest_add_func("/qup-geni-uart/dma-loopback", test_dma_loopback);
    qtest_add_func("/qup-geni-uart/dma-self-access", test_dma_self_access);
    qtest_add_func("/qup-geni-uart/dma-rx-self-access",
                   test_dma_rx_self_access);
    qtest_add_func("/qup-geni-uart/dma-tx-backpressure",
                   test_dma_tx_backpressure);

    qtest_add_func("/qup-geni-uart/migrate-rx-closed-tail",
                   test_migrate_rx_closed_tail);
    qtest_add_func("/qup-geni-uart/migrate-dma-tx-armed",
                   test_migrate_dma_tx_armed);

    return g_test_run();
}
