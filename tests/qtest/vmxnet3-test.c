/*
 * QTest testcase for vmxnet3 NIC
 *
 * Copyright (c) 2013-2014 SUSE LINUX Products GmbH
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 */

#include "qemu/osdep.h"
#include "libqtest.h"
#include "qemu/module.h"
#include "libqos/qgraph.h"
#include "libqos/pci.h"
#ifndef CONFIG_WIN32
#include "net/eth.h"
#include "qemu/sockets.h"
#include "hw/net/vmxnet3.h"
#endif

typedef struct QVmxnet3 QVmxnet3;

struct QVmxnet3 {
    QOSGraphObject obj;
    QPCIDevice dev;
};

static void *vmxnet3_get_driver(void *obj, const char *interface)
{
    QVmxnet3 *vmxnet3 = obj;

    if (!g_strcmp0(interface, "pci-device")) {
        return &vmxnet3->dev;
    }

    fprintf(stderr, "%s not present in vmxnet3\n", interface);
    g_assert_not_reached();
}

static void *vmxnet3_create(void *pci_bus, QGuestAllocator *alloc, void *addr)
{
    QVmxnet3 *vmxnet3 = g_new0(QVmxnet3, 1);
    QPCIBus *bus = pci_bus;

    qpci_device_init(&vmxnet3->dev, bus, addr);
    vmxnet3->obj.get_driver = vmxnet3_get_driver;

    return &vmxnet3->obj;
}

#ifndef CONFIG_WIN32
/*
 * The socket backend uses a POSIX socketpair.
 * Socket setup and teardown adapted from e1000e-test.c (LGPL-2.1-or-later).
 * Copyright (c) 2015 Ravello Systems LTD
 * Developed by Daynix Computing LTD
 */
static void data_test_clear(void *sockets)
{
    int *test_sockets = sockets;

    close(test_sockets[0]);
    qos_invalidate_command_line();
    close(test_sockets[1]);
    g_free(test_sockets);
}

static void *data_test_init(GString *cmd_line, void *arg)
{
    int *test_sockets = g_new(int, 2);
    int ret = socketpair(PF_UNIX, SOCK_STREAM, 0, test_sockets);

    g_assert_cmpint(ret, !=, -1);

    g_string_append_printf(cmd_line, " -netdev socket,fd=%d,id=hs0 ",
                           test_sockets[1]);

    g_test_queue_destroy(data_test_clear, test_sockets);
    return test_sockets;
}

static void recv_exact(int fd, void *buf, size_t len)
{
    GPollFD pfd = { .fd = fd, .events = G_IO_IN };
    uint8_t *p = buf;

    while (len) {
        int n;

        g_assert_cmpint(RETRY_ON_EINTR(g_poll(&pfd, 1, 5000)), ==, 1);
        n = RETRY_ON_EINTR(recv(fd, p, len, 0));
        g_assert_cmpint(n, >, 0);
        p += n;
        len -= n;
    }
}

static void vmxnet3_send_tso(QPCIDevice *dev, QGuestAllocator *alloc,
                             uint64_t addr, size_t len, size_t hdr, int mss)
{
    enum { count = VMXNET3_RING_SIZE_ALIGN, chunk = 8192 };
    struct {
        struct Vmxnet3_TxQueueDesc tx;
        struct Vmxnet3_RxQueueDesc rx;
    } queues = { 0 };
    struct Vmxnet3_DriverShared shared = { 0 };
    struct Vmxnet3_TxDesc ring[count] = { 0 };
    struct Vmxnet3_TxCompDesc comp;
    QTestState *qts = dev->bus->qts;
    QPCIBar bar0, bar1;
    uint64_t ds = guest_alloc(alloc, sizeof(shared));
    uint64_t table = guest_alloc(alloc, sizeof(queues));
    uint64_t tx = guest_alloc(alloc, sizeof(ring));
    uint64_t tc = guest_alloc(alloc, count * sizeof(comp));
    size_t rx_size = count * sizeof(struct Vmxnet3_RxDesc);
    uint64_t rx = guest_alloc(alloc, 2 * rx_size);
    size_t rc_size = 2 * count * sizeof(struct Vmxnet3_RxCompDesc);
    uint64_t rc = guest_alloc(alloc, rc_size);
    unsigned tail = 0;

    qpci_device_enable(dev);
    bar0 = qpci_iomap(dev, 0, NULL);
    bar1 = qpci_iomap(dev, 1, NULL);

    /* Activation requires both TX and RX queues. Leave RX buffers empty. */
    shared.magic = cpu_to_le32(VMXNET3_REV1_MAGIC);
    shared.devRead.misc.numTxQueues = 1;
    shared.devRead.misc.numRxQueues = 1;
    shared.devRead.misc.mtu = cpu_to_le32(ETH_MTU);
    shared.devRead.misc.queueDescPA = cpu_to_le64(table);
    shared.devRead.misc.queueDescLen = cpu_to_le32(sizeof(queues));
    shared.devRead.intrConf.numIntrs = 1;
    queues.tx.conf.txRingBasePA = cpu_to_le64(tx);
    queues.tx.conf.txRingSize = cpu_to_le32(count);
    queues.tx.conf.compRingBasePA = cpu_to_le64(tc);
    queues.tx.conf.compRingSize = cpu_to_le32(count);
    queues.rx.conf.rxRingBasePA[0] = cpu_to_le64(rx);
    queues.rx.conf.rxRingSize[0] = cpu_to_le32(count);
    queues.rx.conf.rxRingBasePA[1] = cpu_to_le64(rx + rx_size);
    queues.rx.conf.rxRingSize[1] = cpu_to_le32(count);
    qtest_memset(qts, tc, 0, count * sizeof(comp));
    qtest_memset(qts, rc, 0, rc_size);
    qtest_memset(qts, rx, 0, 2 * rx_size);
    queues.rx.conf.compRingBasePA = cpu_to_le64(rc);
    queues.rx.conf.compRingSize = cpu_to_le32(2 * count);
    qtest_memwrite(qts, ds, &shared, sizeof(shared));
    qtest_memwrite(qts, table, &queues, sizeof(queues));
    qpci_io_writel(dev, bar1, VMXNET3_REG_DSAL, ds);
    qpci_io_writel(dev, bar1, VMXNET3_REG_DSAH, ds >> 32);
    qpci_io_writel(dev, bar1, VMXNET3_REG_CMD, VMXNET3_CMD_ACTIVATE_DEV);
    g_assert_cmpuint(qpci_io_readl(dev, bar1, VMXNET3_REG_CMD), ==, 0);

    /* The first descriptor carries the TSO metadata for the entire chain. */
    g_assert_cmpuint(len, <=, (count - 1) * chunk);
    ring[0].om = VMXNET3_OM_TSO;
    ring[0].msscof = mss;
    ring[0].hlen = hdr;
    for (size_t off = 0; off < len; off += chunk) {
        struct Vmxnet3_TxDesc *desc = &ring[tail++];

        desc->addr = cpu_to_le64(addr + off);
        desc->len = MIN(chunk, len - off);
        desc->gen = VMXNET3_INIT_GEN;
        desc->eop = off + chunk >= len;
        desc->cq = desc->eop;
        desc->val1 = cpu_to_le32(desc->val1);
        desc->val2 = cpu_to_le32(desc->val2);
    }
    qtest_memwrite(qts, tx, ring, sizeof(ring));
    qpci_io_writel(dev, bar0, VMXNET3_REG_TXPROD, tail);
    qtest_memread(qts, tc, &comp, sizeof(comp));
    comp.val1 = le32_to_cpu(comp.val1);
    comp.val2 = le32_to_cpu(comp.val2);
    g_assert_cmpuint(comp.gen, ==, VMXNET3_INIT_GEN);
    g_assert_cmpuint(comp.txdIdx, ==, tail - 1);

    qpci_io_writel(dev, bar1, VMXNET3_REG_CMD, VMXNET3_CMD_QUIESCE_DEV);
    qpci_iounmap(dev, bar1);
    qpci_iounmap(dev, bar0);
    guest_free(alloc, rc);
    guest_free(alloc, rx);
    guest_free(alloc, tc);
    guest_free(alloc, tx);
    guest_free(alloc, table);
    guest_free(alloc, ds);
}

/* Fold network-order words independently of the device checksum code. */
static unsigned sum_words(const uint8_t *p, size_t len, unsigned sum)
{
    while (len >= 2) {
        sum += lduw_be_p(p);
        p += 2;
        len -= 2;
    }
    if (len) {
        sum += *p << 8;
    }
    while (sum >> 16) {
        sum = (sum & UINT16_MAX) + (sum >> 16);
    }
    return sum;
}

static void vmxnet3_tso(QVmxnet3 *d, int *sockets, QGuestAllocator *alloc,
                        bool ipv6)
{
    enum { payload = 65536, mss = 1440 };
    size_t ip_len = ipv6 ? sizeof(struct ip6_header) : sizeof(struct ip_header);
    size_t tcp = ETH_HLEN + ip_len;
    size_t hdr = tcp + sizeof(struct tcp_hdr);
    size_t len = hdr + payload;
    g_autofree uint8_t *buf = g_malloc0(len);
    uint64_t addr = guest_alloc(alloc, len);
    uint8_t segment[ETH_HLEN + ETH_MTU];
    GPollFD pfd = { .fd = sockets[0], .events = G_IO_IN };
    struct tcp_hdr th = {
        .th_off = sizeof(th) / sizeof(uint32_t),
        .th_flags = TH_ACK | TH_CWR | TH_FIN | TH_PUSH,
    };

    g_assert_cmpuint(hdr + mss, <=, sizeof(segment));

    /* A valid MSS, but the entire request exceeds the IP length limit. */
    memset(buf, 0xff, ETH_ALEN);
    buf[ETH_ALEN] = 0x02;
    stw_be_p(buf + offsetof(struct eth_header, h_proto),
             ipv6 ? ETH_P_IPV6 : ETH_P_IP);
    buf[ETH_HLEN] = ipv6 ? 0x60 : 0x45;
    buf[ETH_HLEN + (ipv6 ? offsetof(struct ip6_header, ip6_nxt) :
                           offsetof(struct ip_header, ip_p))] = IP_PROTO_TCP;
    memcpy(buf + tcp, &th, sizeof(th));
    for (size_t i = 0; i < payload; i++) {
        buf[hdr + i] = i ^ (i >> 8);
    }
    qtest_memwrite(d->dev.bus->qts, addr, buf, len);

    vmxnet3_send_tso(&d->dev, alloc, addr, len, hdr, mss);

    for (size_t off = 0; off < payload; off += mss) {
        size_t size = MIN(mss, payload - off);
        uint32_t frame_len;
        uint8_t *ip = segment + ETH_HLEN;
        unsigned flags = TH_ACK;
        size_t tcp_len = sizeof(th) + size;

        recv_exact(sockets[0], &frame_len, sizeof(frame_len));
        g_assert_cmpuint(be32_to_cpu(frame_len), ==, hdr + size);
        recv_exact(sockets[0], segment, hdr + size);
        if (ipv6) {
            size_t plen = offsetof(struct ip6_header, ip6_plen);

            g_assert_cmpuint(lduw_be_p(ip + plen), ==, tcp_len);
        } else {
            struct ip_header h;

            memcpy(&h, ip, sizeof(h));
            g_assert_cmpuint(be16_to_cpu(h.ip_len), ==, ip_len + tcp_len);
            g_assert_cmpuint(be16_to_cpu(h.ip_id), ==, off / mss);
            g_assert_cmpuint(sum_words(ip, ip_len, 0), ==, UINT16_MAX);
        }
        memcpy(&th, segment + tcp, sizeof(th));
        g_assert_cmpuint(be32_to_cpu(th.th_seq), ==, off);
        if (!off) {
            flags |= TH_CWR;
        }
        if (off + size == payload) {
            flags |= TH_FIN | TH_PUSH;
        }
        g_assert_cmpuint(th.th_flags, ==, flags);
        /* Both addresses in the TCP pseudo-header are zero. */
        g_assert_cmpuint(sum_words(segment + tcp, tcp_len,
                                   IP_PROTO_TCP + tcp_len), ==, UINT16_MAX);
        g_assert_cmpmem(segment + hdr, size, buf + hdr + off, size);
    }
    g_assert_cmpint(RETRY_ON_EINTR(g_poll(&pfd, 1, 0)), ==, 0);
    guest_free(alloc, addr);
}

static void test_vmxnet3_tso4(void *obj, void *data, QGuestAllocator *alloc)
{
    vmxnet3_tso(obj, data, alloc, false);
}

static void test_vmxnet3_tso6(void *obj, void *data, QGuestAllocator *alloc)
{
    vmxnet3_tso(obj, data, alloc, true);
}

static void vmxnet3_register_tso(void)
{
    QOSGraphTestOptions opts = {
        .before = data_test_init,
        .edge.extra_device_opts = "netdev=hs0",
    };

    qos_add_test("tso4", "vmxnet3", test_vmxnet3_tso4, &opts);
    qos_add_test("tso6", "vmxnet3", test_vmxnet3_tso6, &opts);
}

libqos_init(vmxnet3_register_tso);
#endif

static void vmxnet3_register_nodes(void)
{
    QOSGraphEdgeOptions opts = {
        .extra_device_opts = "addr=04.0",
    };
    add_qpci_address(&opts, &(QPCIAddress) { .devfn = QPCI_DEVFN(4, 0) });

    qos_node_create_driver("vmxnet3", vmxnet3_create);
    qos_node_consumes("vmxnet3", "pci-bus", &opts);
    qos_node_produces("vmxnet3", "pci-device");
}

libqos_init(vmxnet3_register_nodes);
