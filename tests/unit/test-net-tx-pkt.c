/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "qemu/osdep.h"
#include "qemu/units.h"
#include "net/tap.h"
#include "net/checksum.h"
#include "net/net.h"
#include "hw/pci/pci_device.h"
#include "hw/net/net_tx_pkt.h"

/* Raw fragments and a custom sender bypass guest DMA and the backend. */
void *address_space_map(AddressSpace *as, hwaddr addr, hwaddr *plen,
                        bool is_write, MemTxAttrs attrs)
{
    g_assert_not_reached();
}

void address_space_unmap(AddressSpace *as, void *buffer, hwaddr len,
                         bool is_write, hwaddr access_len)
{
    g_assert_not_reached();
}

int qemu_get_vnet_hdr_len(NetClientState *nc)
{
    g_assert_not_reached();
}

ssize_t qemu_sendv_packet(NetClientState *nc, const struct iovec *iov,
                          int iovcnt)
{
    g_assert_not_reached();
}

#define START_ID (UINT16_MAX - 1)
#define START_SEQ (UINT32_MAX - 15U)

typedef enum TxMode {
    TX_SOFTWARE,
    TX_OFFLOAD,
    TX_NO_CSUM_REQUEST,
} TxMode;

typedef struct TxTest {
    bool v6;
    TxMode mode;
    unsigned mss;
    unsigned chunk;
    unsigned size;
    unsigned sent;
    uint8_t *data;
} TxTest;

static void check_packet(void *opaque, const struct iovec *iov, int n,
                         const struct iovec *virt, int nv)
{
    TxTest *t = opaque;
    unsigned count = MIN(t->size - t->sent, t->chunk);
    size_t ip_len = t->v6 ? sizeof(struct ip6_header) :
                            sizeof(struct ip_header);
    size_t tcp_len = sizeof(struct tcp_hdr) + count;
    size_t tcp = ETH_HLEN + ip_len;
    size_t len = tcp + tcp_len;
    g_autofree uint8_t *buf = g_malloc(len);
    uint8_t *ip = buf + ETH_HLEN;
    const struct virtio_net_hdr *vh;
    struct tcp_hdr th;
    unsigned flags = TH_ACK;
    uint32_t sum = IP_PROTO_TCP + tcp_len;

    g_assert_cmpuint(count, >, 0);
    g_assert_cmpint(n, >, 0);
    g_assert_cmpint(nv, ==, n + 1);
    g_assert_cmpuint(iov_size(virt + 1, nv - 1), ==, len);
    g_assert_cmpuint(iov_size(iov, n), ==, len);
    for (int i = 0; i < n; i++) {
        g_assert_true(virt[i + 1].iov_base == iov[i].iov_base);
        g_assert_cmpuint(virt[i + 1].iov_len, ==, iov[i].iov_len);
    }
    g_assert_cmpuint(iov_to_buf(iov, n, 0, buf, len), ==, len);
    g_assert_cmpuint(virt[0].iov_len, ==, sizeof(*vh));
    vh = virt[0].iov_base;
    if (t->v6) {
        g_assert_cmpuint(lduw_be_p(ip + offsetof(struct ip6_header, ip6_plen)),
                         ==, tcp_len);
        sum += net_checksum_add(2 * sizeof(struct in6_address),
                                ip + offsetof(struct ip6_header, ip6_src));
    } else {
        struct ip_header h;

        memcpy(&h, ip, sizeof(h));
        g_assert_cmpuint(be16_to_cpu(h.ip_len), ==, ip_len + tcp_len);
        g_assert_cmpuint(be16_to_cpu(h.ip_id), ==,
                         (uint16_t)(START_ID + t->sent / t->mss));
        g_assert_cmpuint(net_raw_checksum(ip, ip_len), ==, 0);
        sum += net_checksum_add(2 * sizeof(h.ip_src),
                                ip + offsetof(struct ip_header, ip_src));
    }
    memcpy(&th, buf + tcp, sizeof(th));
    g_assert_cmpuint(be32_to_cpu(th.th_seq), ==,
                     (uint32_t)(START_SEQ + t->sent));
    if (!t->sent) {
        flags |= TH_CWR;
    }
    if (t->sent + count == t->size) {
        flags |= TH_FIN | TH_PUSH;
    }
    g_assert_cmpuint(th.th_flags, ==, flags);
    g_assert_cmpmem(buf + tcp + sizeof(th), count, t->data + t->sent, count);
    if (count > t->mss) {
        g_assert_cmpuint(len + sizeof(*vh), <=, 64 * KiB);
        g_assert_cmpuint(vh->gso_type, ==, t->v6 ? VIRTIO_NET_HDR_GSO_TCPV6 :
                                                  VIRTIO_NET_HDR_GSO_TCPV4);
        g_assert_cmpuint(vh->flags, ==, VIRTIO_NET_HDR_F_NEEDS_CSUM);
        g_assert_cmpuint(vh->gso_size, ==, t->mss);
        g_assert_cmpuint(vh->hdr_len, ==, tcp + sizeof(th));
        g_assert_cmpuint(vh->csum_start, ==, tcp);
        g_assert_cmpuint(vh->csum_offset, ==, offsetof(struct tcp_hdr, th_sum));
        g_assert_cmpuint(be16_to_cpu(th.th_sum), ==,
                         (uint16_t)~net_checksum_finish(sum));
    } else {
        unsigned expected = t->mode == TX_NO_CSUM_REQUEST ?
                            0 : VIRTIO_NET_HDR_F_DATA_VALID;

        g_assert_cmpuint(vh->gso_type, ==, VIRTIO_NET_HDR_GSO_NONE);
        g_assert_cmpuint(vh->flags, ==, expected);
        sum += net_checksum_add(tcp_len, buf + tcp);
        g_assert_cmpuint(net_checksum_finish(sum), ==, 0);
    }
    t->sent += count;
}

static void send_tcp(bool v6, TxMode mode, unsigned size, unsigned mss,
                     unsigned stride, bool dest_opts, bool accept)
{
    struct tcp_hdr th = {
        .th_seq = cpu_to_be32(START_SEQ),
        .th_off = sizeof(th) / sizeof(uint32_t),
        .th_flags = TH_ACK | TH_CWR | TH_FIN | TH_PUSH,
    };
    size_t ip_len = v6 ? sizeof(struct ip6_header) : sizeof(struct ip_header);
    size_t tcp = ETH_HLEN + ip_len + (dest_opts ? 8 : 0);
    size_t hdr = tcp + sizeof(th);
    size_t len = hdr + size;
    g_autofree uint8_t *buf = g_malloc0(len);
    uint8_t *ip = buf + ETH_HLEN;
    TxTest t = {
        .mode = mode, .v6 = v6,
        .mss = mss, .chunk = mss, .size = size, .data = buf + hdr,
    };
    struct NetTxPkt *pkt;
    bool ok;

    stw_be_p(buf + offsetof(struct eth_header, h_proto),
             v6 ? ETH_P_IPV6 : ETH_P_IP);
    if (v6) {
        ip[0] = 0x60;
        ip[offsetof(struct ip6_header, ip6_nxt)] =
            dest_opts ? IP6_DESTINATON : IP_PROTO_TCP;
        if (dest_opts) {
            ip[ip_len] = IP_PROTO_TCP;
        }
        ip[ip_len - sizeof(struct in6_address) - 1] = 1;
        ip[ip_len - 1] = 2;
    } else {
        ip[0] = 0x45;
        ip[offsetof(struct ip_header, ip_p)] = IP_PROTO_TCP;
        stw_be_p(ip + offsetof(struct ip_header, ip_id), START_ID);
        stl_be_p(ip + offsetof(struct ip_header, ip_src), 0xc0000201);
        stl_be_p(ip + offsetof(struct ip_header, ip_dst), 0xc0000202);
    }
    memcpy(buf + tcp, &th, sizeof(th));
    for (unsigned i = 0; i < size; i++) {
        t.data[i] = i % 251;
    }
    net_tx_pkt_init(&pkt, DIV_ROUND_UP(len, stride));
    for (size_t pos = 0; pos < len; pos += stride) {
        g_assert_true(net_tx_pkt_add_raw_fragment(pkt, buf + pos,
                                                  MIN(stride, len - pos)));
    }
    g_assert_true(net_tx_pkt_parse(pkt));
    ok = net_tx_pkt_build_vheader(pkt, true, true, mss);
    g_assert_cmpint(ok, ==, mss > 0 && mss <= UINT16_MAX);
    if (ok) {
        if (mode == TX_NO_CSUM_REQUEST) {
            struct virtio_net_hdr *vh = net_tx_pkt_get_vhdr(pkt);

            vh->flags &= ~VIRTIO_NET_HDR_F_NEEDS_CSUM;
        } else if (mode == TX_OFFLOAD) {
            unsigned room = 64 * KiB - sizeof(struct virtio_net_hdr) - hdr;

            t.chunk = MAX(1U, room / mss) * mss;
        }
        net_tx_pkt_update_ip_checksums(pkt);
        ok = net_tx_pkt_send_custom(pkt, mode != TX_SOFTWARE,
                                    check_packet, &t);
    }
    g_assert_cmpint(ok, ==, accept);
    g_assert_cmpuint(t.sent, ==, accept ? size : 0);
    net_tx_pkt_uninit(pkt);
}

static void test_invalid(void)
{
    struct NetTxPkt *pkt;
    struct virtio_net_hdr *vh;
    const size_t len = 65536 + ETH_HLEN;
    g_autofree uint8_t *buf = g_malloc0(len);
    size_t tcp = ETH_HLEN + sizeof(struct ip_header);
    struct tcp_hdr th = { .th_off = sizeof(th) / sizeof(uint32_t) };
    TxTest t = { 0 };

    stw_be_p(buf + offsetof(struct eth_header, h_proto), ETH_P_IP);
    buf[ETH_HLEN] = 0x45;
    buf[ETH_HLEN + offsetof(struct ip_header, ip_p)] = IP_PROTO_TCP;
    memcpy(buf + tcp, &th, sizeof(th));
    net_tx_pkt_init(&pkt, 1);
    g_assert_true(net_tx_pkt_add_raw_fragment(pkt, buf, len));
    g_assert_true(net_tx_pkt_parse(pkt));
    g_assert_true(net_tx_pkt_build_vheader(pkt, true, true, 1460));
    vh = net_tx_pkt_get_vhdr(pkt);
    vh->gso_size = 0;
    g_assert_false(net_tx_pkt_send_custom(pkt, true, check_packet, &t));
    vh->gso_size = 1460;
    vh->hdr_len = tcp;
    g_assert_false(net_tx_pkt_send_custom(pkt, true, check_packet, &t));
    vh->hdr_len = tcp - 1;
    g_assert_false(net_tx_pkt_send_custom(pkt, false, check_packet, &t));
    vh->hdr_len = tcp + sizeof(th) - 1;
    g_assert_false(net_tx_pkt_send_custom(pkt, true, check_packet, &t));
    vh->hdr_len = tcp + sizeof(th);
    vh->gso_type = VIRTIO_NET_HDR_GSO_UDP;
    g_assert_false(net_tx_pkt_send_custom(pkt, false, check_packet, &t));
    net_tx_pkt_uninit(pkt);
}

static void test_flags(void)
{
    for (int v6 = 0; v6 < 2; v6++) {
        send_tcp(v6, TX_SOFTWARE, 4097, 1440, 4096, false, true);
        send_tcp(v6, TX_SOFTWARE, 4097, 1440, 16, false, true);
    }
}

static void test_large(gconstpointer opaque)
{
    bool v6 = GPOINTER_TO_INT(opaque);
    unsigned max = ETH_MAX_IP_DGRAM_LEN - sizeof(struct tcp_hdr) -
                   (v6 ? sizeof(struct ip6_header) : sizeof(struct ip_header));
    unsigned mss = v6 ? 1440 : 1460;
    unsigned batch = (v6 ? 45 : 44) * mss;

    for (TxMode mode = TX_SOFTWARE; mode <= TX_OFFLOAD; mode++) {
        send_tcp(v6, mode, max + 1, mss, 4096, false, true);
        send_tcp(v6, mode, 261340, mss, 4096, false, true);
        send_tcp(v6, mode, 256 * KiB, mss, 512, false, true);
        send_tcp(v6, mode, 256 * KiB + 1, mss, 4096, false, false);
        send_tcp(v6, mode, 256 * 256, 256, 4096, false, true);
        send_tcp(v6, mode, 256 * 256 + 1, 256, 4096, false, false);
        send_tcp(v6, mode, max + 1, max, 4096, false, true);
        send_tcp(v6, mode, max + 1, max + 1, 4096, false, false);
        send_tcp(v6, mode, max + 1, 0, 4096, false, false);
        send_tcp(v6, mode, max + 1, 65536, 4096, false, false);
        if (v6) {
            send_tcp(v6, mode, max + 1, mss, 4096, true, false);
        }
    }
    /* Offload without NEEDS_CSUM must fall back to software checksums. */
    send_tcp(v6, TX_NO_CSUM_REQUEST, max + 1, mss, 4096, false, true);
    /* Exact batch, one-byte tail and single-MSS tail. */
    send_tcp(v6, TX_OFFLOAD, 2 * batch, mss, 4096, false, true);
    send_tcp(v6, TX_OFFLOAD, 2 * batch + 1, mss, 4096, false, true);
    send_tcp(v6, TX_OFFLOAD, 2 * batch + mss, mss, 4096, false, true);
    /* Even one MSS needs more payload vectors than the sender has. */
    send_tcp(v6, TX_SOFTWARE, 65537, mss, 16, false, true);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/net-tx-pkt/flags", test_flags);
    g_test_add_func("/net-tx-pkt/invalid", test_invalid);
    g_test_add_data_func("/net-tx-pkt/tcp4", GINT_TO_POINTER(0), test_large);
    g_test_add_data_func("/net-tx-pkt/tcp6", GINT_TO_POINTER(1), test_large);
    return g_test_run();
}
