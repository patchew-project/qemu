/*
 * QEMU System Emulator
 *
 * Copyright (c) 2003-2008 Fabrice Bellard
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "net/slirp.h"


#if defined(CONFIG_SMBD_COMMAND)
#include <pwd.h>
#include <sys/wait.h>
#endif
#include "net/eth.h"
#include "net/net.h"
#include "clients.h"
#include "hub.h"
#include "monitor/monitor.h"
#include "monitor/hmp.h"
#include "qemu/error-report.h"
#include "qemu/sockets.h"
#include <libslirp.h>
#include "chardev/char-fe.h"
#include "system/system.h"
#include "qemu/cutils.h"
#include "qapi/error.h"
#include "qapi/clone-visitor.h"
#include "qapi/qapi-commands-net.h"
#include "qapi/qapi-visit-net.h"
#include "qobject/qdict.h"
#include "util.h"
#include "migration/register.h"
#include "migration/vmstate.h"
#include "migration/qemu-file-types.h"

static int get_str_sep(char *buf, int buf_size, const char **pp, int sep)
{
    const char *p, *p1;
    int len;
    p = *pp;
    /* negative sep means to search -sep from the end of buf */
    p1 = sep >= 0 ? strchr(p, sep) : strrchr(p, -sep);
    if (!p1)
        return -1;
    len = p1 - p;
    p1++;
    if (buf_size > 0) {
        if (len > buf_size - 1)
            len = buf_size - 1;
        memcpy(buf, p, len);
        buf[len] = '\0';
    }
    *pp = p1;
    return 0;
}

/* slirp network adapter */

#define SLIRP_CFG_HOSTFWD 1

struct slirp_config_str {
    struct slirp_config_str *next;
    int flags;
    char str[1024];
};

struct GuestFwd {
    CharFrontend hd;
    struct in_addr server;
    int port;
    Slirp *slirp;
};

typedef struct SlirpState {
    NetClientState nc;
    QTAILQ_ENTRY(SlirpState) entry;
    Slirp *slirp;
    Notifier poll_notifier;
    Notifier exit_notifier;
#if defined(CONFIG_SMBD_COMMAND)
    gchar *smb_dir;
#endif
    GSList *fwd;
    /* active host forwarding rules, as NetdevUserHostFwd */
    GSList *hostfwds;
    /* guest address of host forwarding rules without one */
    struct in_addr vdhcp_start;
} SlirpState;

static struct slirp_config_str *slirp_configs;
static QTAILQ_HEAD(, SlirpState) slirp_stacks =
    QTAILQ_HEAD_INITIALIZER(slirp_stacks);

static int slirp_hostfwd(SlirpState *s, const char *redir_str, Error **errp);
static int slirp_guestfwd(SlirpState *s, const char *config_str, Error **errp);

#if defined(CONFIG_SMBD_COMMAND)
static int slirp_smb(SlirpState *s, const char *exported_dir,
                     struct in_addr vserver_addr, Error **errp);
static void slirp_smb_cleanup(SlirpState *s);
#else
static inline void slirp_smb_cleanup(SlirpState *s) { }
#endif

static ssize_t net_slirp_send_packet(const void *pkt, size_t pkt_len,
                                     void *opaque)
{
    SlirpState *s = opaque;

    return qemu_send_packet(&s->nc, pkt, pkt_len);
}

static ssize_t net_slirp_receive(NetClientState *nc, const uint8_t *buf, size_t size)
{
    SlirpState *s = DO_UPCAST(SlirpState, nc, nc);

    slirp_input(s->slirp, buf, size);

    return size;
}

static void slirp_smb_exit(Notifier *n, void *data)
{
    SlirpState *s = container_of(n, SlirpState, exit_notifier);
    slirp_smb_cleanup(s);
}

static void slirp_free_fwd(gpointer data)
{
    struct GuestFwd *fwd = data;

    qemu_chr_fe_deinit(&fwd->hd, true);
    g_free(data);
}

static void net_slirp_cleanup(NetClientState *nc)
{
    SlirpState *s = DO_UPCAST(SlirpState, nc, nc);

    g_slist_free_full(s->fwd, slirp_free_fwd);
    g_slist_free_full(s->hostfwds,
                      (GDestroyNotify)qapi_free_NetdevUserHostFwd);
    main_loop_poll_remove_notifier(&s->poll_notifier);
    unregister_savevm(NULL, "slirp", s->slirp);
    slirp_cleanup(s->slirp);
    if (s->exit_notifier.notify) {
        qemu_remove_exit_notifier(&s->exit_notifier);
    }
    slirp_smb_cleanup(s);
    QTAILQ_REMOVE(&slirp_stacks, s, entry);
}

static NetClientInfo net_slirp_info = {
    .type = NET_CLIENT_DRIVER_USER,
    .size = sizeof(SlirpState),
    .receive = net_slirp_receive,
    .cleanup = net_slirp_cleanup,
};

static void net_slirp_guest_error(const char *msg, void *opaque)
{
    qemu_log_mask(LOG_GUEST_ERROR, "%s", msg);
}

static int64_t net_slirp_clock_get_ns(void *opaque)
{
    return qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
}

typedef struct SlirpTimer SlirpTimer;
struct SlirpTimer {
    QEMUTimer timer;
#if SLIRP_CHECK_VERSION(4,7,0)
    Slirp *slirp;
    SlirpTimerId id;
    void *cb_opaque;
#endif
};

#if SLIRP_CHECK_VERSION(4,7,0)
static void net_slirp_init_completed(Slirp *slirp, void *opaque)
{
    SlirpState *s = opaque;
    s->slirp = slirp;
}

static void net_slirp_timer_cb(void *opaque)
{
    SlirpTimer *t = opaque;
    slirp_handle_timer(t->slirp, t->id, t->cb_opaque);
}

static void *net_slirp_timer_new_opaque(SlirpTimerId id,
                                        void *cb_opaque, void *opaque)
{
    SlirpState *s = opaque;
    SlirpTimer *t = g_new(SlirpTimer, 1);
    t->slirp = s->slirp;
    t->id = id;
    t->cb_opaque = cb_opaque;
    timer_init_full(&t->timer, NULL, QEMU_CLOCK_VIRTUAL,
                    SCALE_MS, QEMU_TIMER_ATTR_EXTERNAL,
                    net_slirp_timer_cb, t, NULL);
    return t;
}
#else
static void *net_slirp_timer_new(SlirpTimerCb cb,
                                 void *cb_opaque, void *opaque)
{
    SlirpTimer *t = g_new(SlirpTimer, 1);
    timer_init_full(&t->timer, NULL, QEMU_CLOCK_VIRTUAL,
                    SCALE_MS, QEMU_TIMER_ATTR_EXTERNAL,
                    cb, cb_opaque, NULL);
    return t;
}
#endif

static void net_slirp_timer_free(void *timer, void *opaque)
{
    SlirpTimer *t = timer;
    timer_del(&t->timer);
    g_free(t);
}

static void net_slirp_timer_mod(void *timer, int64_t expire_timer,
                                void *opaque)
{
    SlirpTimer *t = timer;
    timer_mod(&t->timer, expire_timer);
}

#if !SLIRP_CHECK_VERSION(4, 9, 0)
# define slirp_os_socket int
# define slirp_pollfds_fill_socket slirp_pollfds_fill
# define register_poll_socket register_poll_fd
# define unregister_poll_socket unregister_poll_fd
#endif

static void net_slirp_register_poll_sock(slirp_os_socket fd, void *opaque)
{
#ifdef WIN32
    AioContext *ctxt = qemu_get_aio_context();
    g_autofree char *msg = NULL;

    if (WSAEventSelect(fd, event_notifier_get_handle(&ctxt->notifier),
                       FD_READ | FD_ACCEPT | FD_CLOSE |
                       FD_CONNECT | FD_WRITE | FD_OOB) != 0) {
        msg = g_win32_error_message(WSAGetLastError());
        warn_report("failed to WSAEventSelect(): %s", msg);
    }
#endif
}

static void net_slirp_unregister_poll_sock(slirp_os_socket fd, void *opaque)
{
#ifdef WIN32
    g_autofree char *msg = NULL;

    if (WSAEventSelect(fd, NULL, 0) != 0) {
        msg = g_win32_error_message(WSAGetLastError());
        warn_report("failed to WSAEventSelect(): %s", msg);
    }
#endif
}

static void net_slirp_notify(void *opaque)
{
    qemu_notify_event();
}

static const SlirpCb slirp_cb = {
    .send_packet = net_slirp_send_packet,
    .guest_error = net_slirp_guest_error,
    .clock_get_ns = net_slirp_clock_get_ns,
#if SLIRP_CHECK_VERSION(4,7,0)
    .init_completed = net_slirp_init_completed,
    .timer_new_opaque = net_slirp_timer_new_opaque,
#else
    .timer_new = net_slirp_timer_new,
#endif
    .timer_free = net_slirp_timer_free,
    .timer_mod = net_slirp_timer_mod,
    .register_poll_socket = net_slirp_register_poll_sock,
    .unregister_poll_socket = net_slirp_unregister_poll_sock,
    .notify = net_slirp_notify,
};

static int slirp_poll_to_gio(int events)
{
    int ret = 0;

    if (events & SLIRP_POLL_IN) {
        ret |= G_IO_IN;
    }
    if (events & SLIRP_POLL_OUT) {
        ret |= G_IO_OUT;
    }
    if (events & SLIRP_POLL_PRI) {
        ret |= G_IO_PRI;
    }
    if (events & SLIRP_POLL_ERR) {
        ret |= G_IO_ERR;
    }
    if (events & SLIRP_POLL_HUP) {
        ret |= G_IO_HUP;
    }

    return ret;
}

static int net_slirp_add_poll(slirp_os_socket fd, int events, void *opaque)
{
    GArray *pollfds = opaque;
    GPollFD pfd = {
        .fd = fd,
        .events = slirp_poll_to_gio(events),
    };
    int idx = pollfds->len;
    g_array_append_val(pollfds, pfd);
    return idx;
}

static int slirp_gio_to_poll(int events)
{
    int ret = 0;

    if (events & G_IO_IN) {
        ret |= SLIRP_POLL_IN;
    }
    if (events & G_IO_OUT) {
        ret |= SLIRP_POLL_OUT;
    }
    if (events & G_IO_PRI) {
        ret |= SLIRP_POLL_PRI;
    }
    if (events & G_IO_ERR) {
        ret |= SLIRP_POLL_ERR;
    }
    if (events & G_IO_HUP) {
        ret |= SLIRP_POLL_HUP;
    }

    return ret;
}

static int net_slirp_get_revents(int idx, void *opaque)
{
    GArray *pollfds = opaque;

    return slirp_gio_to_poll(g_array_index(pollfds, GPollFD, idx).revents);
}

static void net_slirp_poll_notify(Notifier *notifier, void *data)
{
    MainLoopPoll *poll = data;
    SlirpState *s = container_of(notifier, SlirpState, poll_notifier);

    switch (poll->state) {
    case MAIN_LOOP_POLL_FILL:
        slirp_pollfds_fill_socket(s->slirp, &poll->timeout,
                                  net_slirp_add_poll, poll->pollfds);
        break;
    case MAIN_LOOP_POLL_OK:
    case MAIN_LOOP_POLL_ERR:
        slirp_pollfds_poll(s->slirp, poll->state == MAIN_LOOP_POLL_ERR,
                           net_slirp_get_revents, poll->pollfds);
        break;
    default:
        g_assert_not_reached();
    }
}

static ssize_t
net_slirp_stream_read(void *buf, size_t size, void *opaque)
{
    QEMUFile *f = opaque;

    return qemu_get_buffer(f, buf, size);
}

static ssize_t
net_slirp_stream_write(const void *buf, size_t size, void *opaque)
{
    QEMUFile *f = opaque;

    qemu_put_buffer(f, buf, size);
    if (qemu_file_get_error(f)) {
        return -1;
    }

    return size;
}

static int net_slirp_state_load(QEMUFile *f, void *opaque, int version_id)
{
    Slirp *slirp = opaque;

    return slirp_state_load(slirp, version_id, net_slirp_stream_read, f);
}

static void net_slirp_state_save(QEMUFile *f, void *opaque)
{
    Slirp *slirp = opaque;

    slirp_state_save(slirp, net_slirp_stream_write, f);
}

static SaveVMHandlers savevm_slirp_state = {
    .save_state = net_slirp_state_save,
    .load_state = net_slirp_state_load,
};

static int net_slirp_init(NetClientState *peer, const char *model,
                          const char *name, int restricted,
                          bool ipv4, const char *vnetwork, const char *vhost,
                          bool ipv6, const char *vprefix6, int vprefix6_len,
                          const char *vhost6,
                          const char *vhostname, const char *tftp_export,
                          const char *bootfile, const char *vdhcp_start,
                          const char *vnameserver, const char *vnameserver6,
                          const char *smb_export, const char *vsmbserver,
                          const char **dnssearch, const char *vdomainname,
                          const char *tftp_server_name,
                          Error **errp)
{
    /* default settings according to historic slirp */
    struct in_addr net  = { .s_addr = htonl(0x0a000200) }; /* 10.0.2.0 */
    struct in_addr mask = { .s_addr = htonl(0xffffff00) }; /* 255.255.255.0 */
    struct in_addr host = { .s_addr = htonl(0x0a000202) }; /* 10.0.2.2 */
    struct in_addr dhcp = { .s_addr = htonl(0x0a00020f) }; /* 10.0.2.15 */
    struct in_addr dns  = { .s_addr = htonl(0x0a000203) }; /* 10.0.2.3 */
    struct in6_addr ip6_prefix;
    struct in6_addr ip6_host;
    struct in6_addr ip6_dns;
#if defined(CONFIG_SMBD_COMMAND)
    struct in_addr smbsrv = { .s_addr = 0 };
#endif
    SlirpConfig cfg = { 0 };
    NetClientState *nc;
    SlirpState *s;
    char buf[20];
    uint32_t addr;
    int shift;
    char *end;
    struct slirp_config_str *config;

    if (!ipv4 && (vnetwork || vhost || vnameserver)) {
        error_setg(errp, "IPv4 disabled but netmask/host/dns provided");
        return -1;
    }

    if (!ipv6 && (vprefix6 || vhost6 || vnameserver6)) {
        error_setg(errp, "IPv6 disabled but prefix/host6/dns6 provided");
        return -1;
    }

    if (!ipv4 && !ipv6) {
        /* It doesn't make sense to disable both */
        error_setg(errp, "IPv4 and IPv6 disabled");
        return -1;
    }

    if (vnetwork) {
        if (get_str_sep(buf, sizeof(buf), &vnetwork, '/') < 0) {
            if (!inet_aton(vnetwork, &net)) {
                error_setg(errp, "Failed to parse netmask");
                return -1;
            }
            addr = ntohl(net.s_addr);
            if (!(addr & 0x80000000)) {
                mask.s_addr = htonl(0xff000000); /* class A */
            } else if ((addr & 0xfff00000) == 0xac100000) {
                mask.s_addr = htonl(0xfff00000); /* priv. 172.16.0.0/12 */
            } else if ((addr & 0xc0000000) == 0x80000000) {
                mask.s_addr = htonl(0xffff0000); /* class B */
            } else if ((addr & 0xffff0000) == 0xc0a80000) {
                mask.s_addr = htonl(0xffff0000); /* priv. 192.168.0.0/16 */
            } else if ((addr & 0xffff0000) == 0xc6120000) {
                mask.s_addr = htonl(0xfffe0000); /* tests 198.18.0.0/15 */
            } else if ((addr & 0xe0000000) == 0xe0000000) {
                mask.s_addr = htonl(0xffffff00); /* class C */
            } else {
                mask.s_addr = htonl(0xfffffff0); /* multicast/reserved */
            }
        } else {
            if (!inet_aton(buf, &net)) {
                error_setg(errp, "Failed to parse netmask");
                return -1;
            }
            shift = strtol(vnetwork, &end, 10);
            if (*end != '\0') {
                if (!inet_aton(vnetwork, &mask)) {
                    error_setg(errp,
                               "Failed to parse netmask (trailing chars)");
                    return -1;
                }
            } else if (shift < 4 || shift > 32) {
                error_setg(errp,
                           "Invalid netmask provided (must be in range 4-32)");
                return -1;
            } else {
                mask.s_addr = htonl(0xffffffff << (32 - shift));
            }
        }
        net.s_addr &= mask.s_addr;
        host.s_addr = net.s_addr | (htonl(0x0202) & ~mask.s_addr);
        dhcp.s_addr = net.s_addr | (htonl(0x020f) & ~mask.s_addr);
        dns.s_addr  = net.s_addr | (htonl(0x0203) & ~mask.s_addr);
    }

    if (vhost && !inet_aton(vhost, &host)) {
        error_setg(errp, "Failed to parse host");
        return -1;
    }
    if ((host.s_addr & mask.s_addr) != net.s_addr) {
        error_setg(errp, "Host doesn't belong to network");
        return -1;
    }

    if (vnameserver && !inet_aton(vnameserver, &dns)) {
        error_setg(errp, "Failed to parse DNS");
        return -1;
    }
    if (restricted && (dns.s_addr & mask.s_addr) != net.s_addr) {
        error_setg(errp, "DNS doesn't belong to network");
        return -1;
    }
    if (dns.s_addr == host.s_addr) {
        error_setg(errp, "DNS must be different from host");
        return -1;
    }

    if (vdhcp_start && !inet_aton(vdhcp_start, &dhcp)) {
        error_setg(errp, "Failed to parse DHCP start address");
        return -1;
    }
    if ((dhcp.s_addr & mask.s_addr) != net.s_addr) {
        error_setg(errp, "DHCP doesn't belong to network");
        return -1;
    }
    if (dhcp.s_addr == host.s_addr || dhcp.s_addr == dns.s_addr) {
        error_setg(errp, "DHCP must be different from host and DNS");
        return -1;
    }

#if defined(CONFIG_SMBD_COMMAND)
    if (vsmbserver && !inet_aton(vsmbserver, &smbsrv)) {
        error_setg(errp, "Failed to parse SMB address");
        return -1;
    }
#endif

    if (!vprefix6) {
        vprefix6 = "fec0::";
    }
    if (!inet_pton(AF_INET6, vprefix6, &ip6_prefix)) {
        error_setg(errp, "Failed to parse IPv6 prefix");
        return -1;
    }

    if (!vprefix6_len) {
        vprefix6_len = 64;
    }
    if (vprefix6_len < 0 || vprefix6_len > 126) {
        error_setg(errp,
                   "Invalid IPv6 prefix provided "
                   "(IPv6 prefix length must be between 0 and 126)");
        return -1;
    }

    if (vhost6) {
        if (!inet_pton(AF_INET6, vhost6, &ip6_host)) {
            error_setg(errp, "Failed to parse IPv6 host");
            return -1;
        }
        if (!in6_equal_net(&ip6_prefix, &ip6_host, vprefix6_len)) {
            error_setg(errp, "IPv6 Host doesn't belong to network");
            return -1;
        }
    } else {
        ip6_host = ip6_prefix;
        ip6_host.s6_addr[15] |= 2;
    }

    if (vnameserver6) {
        if (!inet_pton(AF_INET6, vnameserver6, &ip6_dns)) {
            error_setg(errp, "Failed to parse IPv6 DNS");
            return -1;
        }
        if (restricted && !in6_equal_net(&ip6_prefix, &ip6_dns, vprefix6_len)) {
            error_setg(errp, "IPv6 DNS doesn't belong to network");
            return -1;
        }
    } else {
        ip6_dns = ip6_prefix;
        ip6_dns.s6_addr[15] |= 3;
    }

    if (vdomainname && !*vdomainname) {
        error_setg(errp, "'domainname' parameter cannot be empty");
        return -1;
    }

    if (vdomainname && strlen(vdomainname) > 255) {
        error_setg(errp, "'domainname' parameter cannot exceed 255 bytes");
        return -1;
    }

    if (vhostname && strlen(vhostname) > 255) {
        error_setg(errp, "'vhostname' parameter cannot exceed 255 bytes");
        return -1;
    }

    if (tftp_server_name && strlen(tftp_server_name) > 255) {
        error_setg(errp, "'tftp-server-name' parameter cannot exceed 255 bytes");
        return -1;
    }

    nc = qemu_new_net_client(&net_slirp_info, peer, model, name);

    qemu_set_info_str(nc, "net=%s,restrict=%s", inet_ntoa(net),
                      restricted ? "on" : "off");

    s = DO_UPCAST(SlirpState, nc, nc);

    cfg.version =
         SLIRP_CHECK_VERSION(4, 9, 0) ? 6 :
         SLIRP_CHECK_VERSION(4, 7, 0) ? 4 : 1;
    cfg.restricted = restricted;
    cfg.in_enabled = ipv4;
    cfg.vnetwork = net;
    cfg.vnetmask = mask;
    cfg.vhost = host;
    cfg.in6_enabled = ipv6;
    cfg.vprefix_addr6 = ip6_prefix;
    cfg.vprefix_len = vprefix6_len;
    cfg.vhost6 = ip6_host;
    cfg.vhostname = vhostname;
    cfg.tftp_server_name = tftp_server_name;
    cfg.tftp_path = tftp_export;
    cfg.bootfile = bootfile;
    cfg.vdhcp_start = dhcp;
    cfg.vnameserver = dns;
    cfg.vnameserver6 = ip6_dns;
    cfg.vdnssearch = dnssearch;
    cfg.vdomainname = vdomainname;
    s->slirp = slirp_new(&cfg, &slirp_cb, s);
    s->vdhcp_start = dhcp;
    QTAILQ_INSERT_TAIL(&slirp_stacks, s, entry);

    /*
     * Make sure the current bitstream version of slirp is 4, to avoid
     * QEMU migration incompatibilities, if upstream slirp bumped the
     * version.
     *
     * FIXME: use bitfields of features? teach libslirp to save with
     * specific version?
     */
    g_assert(slirp_state_version() == 4);
    register_savevm_live("slirp", VMSTATE_INSTANCE_ID_ANY,
                         slirp_state_version(), &savevm_slirp_state, s->slirp);

    s->poll_notifier.notify = net_slirp_poll_notify;
    main_loop_poll_add_notifier(&s->poll_notifier);

    for (config = slirp_configs; config; config = config->next) {
        if (config->flags & SLIRP_CFG_HOSTFWD) {
            if (slirp_hostfwd(s, config->str, errp) < 0) {
                goto error;
            }
        } else {
            if (slirp_guestfwd(s, config->str, errp) < 0) {
                goto error;
            }
        }
    }
#if defined(CONFIG_SMBD_COMMAND)
    if (smb_export) {
        if (slirp_smb(s, smb_export, smbsrv, errp) < 0) {
            goto error;
        }
    }
#endif

    s->exit_notifier.notify = slirp_smb_exit;
    qemu_add_exit_notifier(&s->exit_notifier);
    return 0;

error:
    qemu_del_net_client(nc);
    return -1;
}

typedef union SlirpHostFwdAddr {
    struct sockaddr sa;
    struct sockaddr_in in;
#if !defined(WIN32) && SLIRP_CHECK_VERSION(4, 7, 0)
    struct sockaddr_un un;
#endif
} SlirpHostFwdAddr;

/* Check for InetSocketAddress members that host forwarding can't honour */
static bool slirp_hostfwd_inet_supported(InetSocketAddress *inet)
{
    if (inet->has_to || inet->has_ipv4 || inet->has_ipv6 ||
        inet->has_keep_alive) {
        return false;
    }
#ifdef HAVE_TCP_KEEPCNT
    if (inet->has_keep_alive_count) {
        return false;
    }
#endif
#ifdef HAVE_TCP_KEEPIDLE
    if (inet->has_keep_alive_idle) {
        return false;
    }
#endif
#ifdef HAVE_TCP_KEEPINTVL
    if (inet->has_keep_alive_interval) {
        return false;
    }
#endif
#ifdef HAVE_IPPROTO_MPTCP
    if (inet->has_mptcp) {
        return false;
    }
#endif
    return true;
}

/* Format a host forwarding rule in the syntax of the "hostfwd" option. */
static char *slirp_hostfwd_str(NetdevUserHostFwd *fwd)
{
    SocketAddress *host = fwd->host;

    switch (host->type) {
    case SOCKET_ADDRESS_TYPE_INET:
        return g_strdup_printf("%s:%s:%s-%s:%s",
                               NetdevUserHostFwdProtocol_str(fwd->protocol),
                               host->u.inet.host, host->u.inet.port,
                               fwd->guest->host, fwd->guest->port);
    case SOCKET_ADDRESS_TYPE_UNIX:
        return g_strdup_printf("unix:%s-%s:%s", host->u.q_unix.path,
                               fwd->guest->host, fwd->guest->port);
    default:
        return g_strdup_printf("%s-%s:%s",
                               SocketAddressType_str(host->type),
                               fwd->guest->host, fwd->guest->port);
    }
}

static int slirp_hostfwd_host_to_sockaddr(NetdevUserHostFwdProtocol protocol,
                                          SocketAddress *host,
                                          SlirpHostFwdAddr *addr,
                                          socklen_t *addr_len, Error **errp)
{
    memset(addr, 0, sizeof(*addr));
    switch (host->type) {
    case SOCKET_ADDRESS_TYPE_INET: {
        InetSocketAddress *inet = &host->u.inet;
        unsigned int port;

        if (!slirp_hostfwd_inet_supported(inet)) {
            error_setg(errp, "Unsupported Internet socket address option");
            return -1;
        }
        addr->in.sin_family = AF_INET;
        addr->in.sin_addr.s_addr = INADDR_ANY;
        /* TODO: IPv6, which slirp_add_hostxfwd() supports since 4.5 */
        if (inet->host[0] && !inet_aton(inet->host, &addr->in.sin_addr)) {
            error_setg(errp, "Bad host address '%s'", inet->host);
            return -1;
        }
        if (qemu_strtoui(inet->port, NULL, 10, &port) || port > 65535) {
            error_setg(errp, "Bad host port '%s'", inet->port);
            return -1;
        }
        addr->in.sin_port = htons(port);
        *addr_len = sizeof(addr->in);
        return 0;
    }
    case SOCKET_ADDRESS_TYPE_UNIX:
        if (protocol != NETDEV_USER_HOST_FWD_PROTOCOL_TCP) {
            error_setg(errp, "Unix domain socket host forwarding requires "
                       "protocol tcp");
            return -1;
        }
#if !defined(WIN32) && SLIRP_CHECK_VERSION(4, 7, 0)
        {
            UnixSocketAddress *un = &host->u.q_unix;
            g_autofree char *abs_path = NULL;
            const char *path = un->path;
            size_t path_len;

#ifdef CONFIG_LINUX
            if (un->has_abstract || un->has_tight) {
                error_setg(errp, "Unsupported Unix socket address option");
                return -1;
            }
#endif

            if (!path[0]) {
                error_setg(errp, "Missing unix socket path");
                return -1;
            }
            if (!g_path_is_absolute(path)) {
                g_autofree char *cwd = g_get_current_dir();

                abs_path = g_build_filename(cwd, path, NULL);
                path = abs_path;
            }
            path_len = strlen(path);
            if (path_len > sizeof(addr->un.sun_path) - 1) {
                error_setg(errp, "Unix socket path is too long");
                return -1;
            }
            addr->un.sun_family = AF_UNIX;
            memcpy(addr->un.sun_path, path, path_len);
            *addr_len = sizeof(addr->un);
            return 0;
        }
#else
        error_setg(errp, "Unix domain socket host forwarding is not supported");
        return -1;
#endif
    default:
        error_setg(errp, "Unsupported host address type '%s'",
                   SocketAddressType_str(host->type));
        return -1;
    }
}

/*
 * Parse a host forwarding rule in the syntax of the "hostfwd" option of
 * "-netdev user".
 */
static NetdevUserHostFwd *slirp_parse_hostfwd(const char *redir_str,
                                              Error **errp)
{
    g_autoptr(NetdevUserHostFwd) fwd = g_new0(NetdevUserHostFwd, 1);
    SocketAddress *host = g_new0(SocketAddress, 1);
    struct in_addr addr;
    int host_port, guest_port;
    const char *p;
    char buf[256];
    const char *fail_reason = "Unknown reason";
    int err;

    fwd->host = host;
    fwd->guest = g_new0(InetSocketAddressBase, 1);

    p = redir_str;
    if (!p || get_str_sep(buf, sizeof(buf), &p, ':') < 0) {
        fail_reason = "No : separators";
        goto fail_syntax;
    }
    fwd->has_protocol = true;
    if (!strcmp(buf, "tcp") || buf[0] == '\0') {
        fwd->protocol = NETDEV_USER_HOST_FWD_PROTOCOL_TCP;
        host->type = SOCKET_ADDRESS_TYPE_INET;
    } else if (!strcmp(buf, "udp")) {
        fwd->protocol = NETDEV_USER_HOST_FWD_PROTOCOL_UDP;
        host->type = SOCKET_ADDRESS_TYPE_INET;
    }
#if !defined(WIN32) && SLIRP_CHECK_VERSION(4, 7, 0)
    else if (!strcmp(buf, "unix")) {
        fwd->protocol = NETDEV_USER_HOST_FWD_PROTOCOL_TCP;
        host->type = SOCKET_ADDRESS_TYPE_UNIX;
    }
#endif
    else {
        fail_reason = "Bad protocol name";
        goto fail_syntax;
    }

    if (host->type == SOCKET_ADDRESS_TYPE_UNIX) {
        if (get_str_sep(buf, sizeof(buf), &p, 0 - '-') < 0) {
            fail_reason = "Missing - separator";
            goto fail_syntax;
        }
        if (buf[0] == '\0') {
            fail_reason = "Missing unix socket path";
            goto fail_syntax;
        }
        host->u.q_unix.path = g_strdup(buf);
    } else {
        if (get_str_sep(buf, sizeof(buf), &p, ':') < 0) {
            fail_reason = "Missing : separator";
            goto fail_syntax;
        }
        if (buf[0] != '\0' && !inet_aton(buf, &addr)) {
            fail_reason = "Bad host address";
            goto fail_syntax;
        }
        host->u.inet.host = g_strdup(buf);

        if (get_str_sep(buf, sizeof(buf), &p, '-') < 0) {
            fail_reason = "Bad host port separator";
            goto fail_syntax;
        }
        err = qemu_strtoi(buf, NULL, 0, &host_port);
        if (err || host_port < 0 || host_port > 65535) {
            fail_reason = "Bad host port";
            goto fail_syntax;
        }
        host->u.inet.port = g_strdup_printf("%d", host_port);
    }

    if (get_str_sep(buf, sizeof(buf), &p, ':') < 0) {
        fail_reason = "Missing guest address";
        goto fail_syntax;
    }
    if (buf[0] != '\0' && !inet_aton(buf, &addr)) {
        fail_reason = "Bad guest address";
        goto fail_syntax;
    }
    fwd->guest->host = g_strdup(buf);

    err = qemu_strtoi(p, NULL, 0, &guest_port);
    if (err || guest_port < 1 || guest_port > 65535) {
        fail_reason = "Bad guest port";
        goto fail_syntax;
    }
    fwd->guest->port = g_strdup_printf("%d", guest_port);

    return g_steal_pointer(&fwd);

 fail_syntax:
    error_setg(errp, "Invalid host forwarding rule '%s' (%s)", redir_str,
               fail_reason);
    return NULL;
}

#if !defined(WIN32) && SLIRP_CHECK_VERSION(4, 7, 0)
static bool slirp_unix_hostfwd_in_use(const char *path, const struct stat *st)
{
    SlirpState *stack;

    QTAILQ_FOREACH(stack, &slirp_stacks, entry) {
        for (GSList *e = stack->hostfwds; e; e = e->next) {
            NetdevUserHostFwd *rule = e->data;
            const char *other;
            struct stat sb;

            if (rule->host->type != SOCKET_ADDRESS_TYPE_UNIX) {
                continue;
            }
            other = rule->host->u.q_unix.path;
            if (!strcmp(other, path) ||
                (st && stat(other, &sb) == 0 &&
                 sb.st_dev == st->st_dev && sb.st_ino == st->st_ino)) {
                return true;
            }
        }
    }
    return false;
}
#endif

static int slirp_add_hostfwd_rule(SlirpState *s, NetdevUserHostFwd *fwd,
                                  Error **errp)
{
    g_autofree char *rule = slirp_hostfwd_str(fwd);
    SlirpHostFwdAddr host_addr;
    socklen_t host_addr_size;
#if SLIRP_CHECK_VERSION(4, 10, 0)
    SlirpHostFwdAddr bound = {};
    socklen_t bound_size = sizeof(bound);
#endif
    struct sockaddr_in guest_addr = {
        .sin_family = AF_INET,
        .sin_addr = {
            .s_addr = 0,
        },
    };
    unsigned int guest_port;
    int err;

    if (slirp_hostfwd_host_to_sockaddr(fwd->protocol, fwd->host,
                                       &host_addr, &host_addr_size, errp) < 0) {
        error_prepend(errp, "Invalid host forwarding rule '%s': ", rule);
        return -1;
    }
    if (fwd->guest->host[0] &&
        !inet_aton(fwd->guest->host, &guest_addr.sin_addr)) {
        error_setg(errp, "Invalid host forwarding rule '%s': Bad guest address",
                   rule);
        return -1;
    }
    if (!guest_addr.sin_addr.s_addr) {
        /*
         * An empty guest address means the first DHCP address, as in
         * libslirp; resolve it here as well to record the effective address.
         */
        guest_addr.sin_addr = s->vdhcp_start;
    }
    if (qemu_strtoui(fwd->guest->port, NULL, 10, &guest_port) ||
        guest_port < 1 || guest_port > 65535) {
        error_setg(errp, "Invalid host forwarding rule '%s': Bad guest port",
                   rule);
        return -1;
    }
    guest_addr.sin_port = htons(guest_port);

#if !defined(WIN32) && SLIRP_CHECK_VERSION(4, 7, 0)
    if (host_addr.sa.sa_family == AF_UNIX) {
        struct stat st;
        bool exists = stat(host_addr.un.sun_path, &st) == 0;

        if (slirp_unix_hostfwd_in_use(host_addr.un.sun_path,
                                      exists ? &st : NULL)) {
            error_setg(errp, "Unix forwarding socket '%s' already in use",
                       host_addr.un.sun_path);
            return -1;
        }
        if (exists) {
            if (!S_ISSOCK(st.st_mode)) {
                error_setg(errp, "Could not set up host forwarding rule '%s': "
                           "file exists and it's not unix socket", rule);
                return -1;
            }
            if (unlink(host_addr.un.sun_path) < 0) {
                error_setg_errno(errp, errno,
                                 "Could not set up host forwarding rule '%s': "
                                 "Failed to unlink '%s'", rule,
                                 host_addr.un.sun_path);
                return -1;
            }
        }
    }
#endif

    errno = 0;
#if SLIRP_CHECK_VERSION(4, 10, 0)
    err = slirp_add_hostxfwd_bound(s->slirp, &host_addr.sa, host_addr_size,
            (struct sockaddr *) &guest_addr, sizeof(guest_addr),
            fwd->protocol == NETDEV_USER_HOST_FWD_PROTOCOL_UDP ?
            SLIRP_HOSTFWD_UDP : 0, &bound.sa, &bound_size);
#elif SLIRP_CHECK_VERSION(4, 5, 0)
    err = slirp_add_hostxfwd(s->slirp, &host_addr.sa, host_addr_size,
            (struct sockaddr *) &guest_addr, sizeof(guest_addr),
            fwd->protocol == NETDEV_USER_HOST_FWD_PROTOCOL_UDP ?
            SLIRP_HOSTFWD_UDP : 0);
#else
    (void) host_addr_size;
    err = slirp_add_hostfwd(s->slirp,
            fwd->protocol == NETDEV_USER_HOST_FWD_PROTOCOL_UDP,
            host_addr.in.sin_addr, ntohs(host_addr.in.sin_port),
            guest_addr.sin_addr, guest_port);
#endif
    if (err < 0) {
        error_setg_errno(errp, errno,
                         "Could not set up host forwarding rule '%s'", rule);
        return -1;
    }

    fwd = QAPI_CLONE(NetdevUserHostFwd, fwd);
    fwd->has_protocol = true;
    g_free(fwd->guest->host);
    fwd->guest->host = g_strdup(inet_ntoa(guest_addr.sin_addr));
    g_free(fwd->guest->port);
    fwd->guest->port = g_strdup_printf("%u", guest_port);
    if (host_addr.sa.sa_family == AF_INET) {
        InetSocketAddress *inet = &fwd->host->u.inet;

#if SLIRP_CHECK_VERSION(4, 10, 0)
        /* e.g. the port picked by the host for a host port of 0 */
        if (bound.sa.sa_family == AF_INET) {
            host_addr.in = bound.in;
        }
#endif
        g_free(inet->host);
        inet->host = g_strdup(inet_ntoa(host_addr.in.sin_addr));
        g_free(inet->port);
        inet->port = g_strdup_printf("%u", ntohs(host_addr.in.sin_port));
    }
#if !defined(WIN32) && SLIRP_CHECK_VERSION(4, 7, 0)
    if (host_addr.sa.sa_family == AF_UNIX) {
        g_free(fwd->host->u.q_unix.path);
        fwd->host->u.q_unix.path = g_strdup(host_addr.un.sun_path);
    }
#endif
    s->hostfwds = g_slist_append(s->hostfwds, fwd);
    return 0;
}

static bool slirp_hostfwd_host_equal(NetdevUserHostFwdProtocol protocol_a,
                                     SocketAddress *a,
                                     NetdevUserHostFwdProtocol protocol_b,
                                     SocketAddress *b)
{
    SlirpHostFwdAddr addr_a, addr_b;
    socklen_t len_a, len_b;

    if (protocol_a != protocol_b ||
        slirp_hostfwd_host_to_sockaddr(protocol_a, a, &addr_a, &len_a,
                                       NULL) < 0 ||
        slirp_hostfwd_host_to_sockaddr(protocol_b, b, &addr_b, &len_b,
                                       NULL) < 0) {
        return false;
    }
    return len_a == len_b && !memcmp(&addr_a, &addr_b, len_a);
}

static int slirp_remove_hostfwd_rule(SlirpState *s,
                                     NetdevUserHostFwdProtocol protocol,
                                     SocketAddress *host, Error **errp)
{
    SlirpHostFwdAddr host_addr;
    socklen_t host_addr_size;
    GSList *entry;
    int err;

    if (slirp_hostfwd_host_to_sockaddr(protocol, host, &host_addr,
                                       &host_addr_size, errp) < 0) {
        return -1;
    }

#if SLIRP_CHECK_VERSION(4, 5, 0)
    err = slirp_remove_hostxfwd(s->slirp, &host_addr.sa, host_addr_size,
            protocol == NETDEV_USER_HOST_FWD_PROTOCOL_UDP ?
            SLIRP_HOSTFWD_UDP : 0);
#else
    err = slirp_remove_hostfwd(s->slirp,
            protocol == NETDEV_USER_HOST_FWD_PROTOCOL_UDP,
            host_addr.in.sin_addr, ntohs(host_addr.in.sin_port));
#endif
    if (err) {
        error_setg(errp, "host forwarding rule not found");
        return -1;
    }

    for (entry = s->hostfwds; entry; entry = entry->next) {
        NetdevUserHostFwd *fwd = entry->data;

        if (slirp_hostfwd_host_equal(fwd->protocol, fwd->host,
                                     protocol, host)) {
            s->hostfwds = g_slist_delete_link(s->hostfwds, entry);
            qapi_free_NetdevUserHostFwd(fwd);
            return 0;
        }
    }
    warn_report("removed host forwarding rule was not tracked");
    return 0;
}

static int slirp_hostfwd(SlirpState *s, const char *redir_str, Error **errp)
{
    g_autoptr(NetdevUserHostFwd) fwd = slirp_parse_hostfwd(redir_str, errp);

    if (!fwd) {
        return -1;
    }
    return slirp_add_hostfwd_rule(s, fwd, errp);
}

static SlirpState *slirp_find(const char *id, Error **errp)
{
    NetClientState *nc = qemu_find_netdev(id);

    if (!nc) {
        error_setg(errp, "unrecognized netdev id '%s'", id);
        return NULL;
    }
    if (strcmp(nc->model, "user")) {
        error_setg(errp, "invalid device specified");
        return NULL;
    }
    return DO_UPCAST(SlirpState, nc, nc);
}

NetdevUserHostFwdInfoList *qmp_query_netdev_user_hostfwd(const char *id,
                                                         Error **errp)
{
    g_autoptr(NetdevUserHostFwdInfoList) head = NULL;
    NetdevUserHostFwdInfoList **tail = &head;
    SlirpState *s;

    if (id && !slirp_find(id, errp)) {
        return NULL;
    }

    QTAILQ_FOREACH(s, &slirp_stacks, entry) {
        NetdevUserHostFwdInfo *info;
        NetdevUserHostFwdList **fwd_tail;
        GSList *entry;

        if (id && strcmp(id, s->nc.name)) {
            continue;
        }

        info = g_new0(NetdevUserHostFwdInfo, 1);
        QAPI_LIST_APPEND(tail, info);
        info->id = g_strdup(s->nc.name);
        fwd_tail = &info->hostfwd;
        for (entry = s->hostfwds; entry; entry = entry->next) {
            NetdevUserHostFwd *rule = entry->data;

            QAPI_LIST_APPEND(fwd_tail, QAPI_CLONE(NetdevUserHostFwd, rule));
        }
    }
    return g_steal_pointer(&head);
}

NetdevUserHostFwd *qmp_netdev_user_hostfwd_add(const char *id,
                                               NetdevUserHostFwd *hostfwd,
                                               Error **errp)
{
    SlirpState *s = slirp_find(id, errp);

    if (!s || slirp_add_hostfwd_rule(s, hostfwd, errp) < 0) {
        return NULL;
    }
    /* slirp_add_hostfwd_rule() appends the rule as added */
    return QAPI_CLONE(NetdevUserHostFwd, g_slist_last(s->hostfwds)->data);
}

void qmp_netdev_user_hostfwd_remove(const char *id, bool has_protocol,
                                    NetdevUserHostFwdProtocol protocol,
                                    SocketAddress *host, Error **errp)
{
    SlirpState *s = slirp_find(id, errp);

    if (s) {
        slirp_remove_hostfwd_rule(s, protocol, host, errp);
    }
}

#ifdef CONFIG_HMP
static SlirpState *slirp_lookup(MonitorHMP *hmp, const char *id)
{
    Error *err = NULL;
    SlirpState *s;

    if (id) {
        s = slirp_find(id, &err);
        if (!s) {
            monitor_hmp_printf(hmp, "%s\n", error_get_pretty(err));
            error_free(err);
        }
        return s;
    } else {
        if (QTAILQ_EMPTY(&slirp_stacks)) {
            monitor_hmp_printf(hmp, "user mode network stack not in use\n");
            return NULL;
        }
        return QTAILQ_FIRST(&slirp_stacks);
    }
}

void hmp_hostfwd_remove(MonitorHMP *hmp, const QDict *qdict)
{
    g_autoptr(SocketAddress) host = g_new0(SocketAddress, 1);
    NetdevUserHostFwdProtocol protocol;
    struct in_addr addr;
    int host_port;
    int err;
    char buf[256];
    const char *src_str, *p;
    const char *fail_reason;
    SlirpState *s;
    const char *arg1 = qdict_get_str(qdict, "arg1");
    const char *arg2 = qdict_get_try_str(qdict, "arg2");

    if (arg2) {
        s = slirp_lookup(hmp, arg1);
        src_str = arg2;
    } else {
        s = slirp_lookup(hmp, NULL);
        src_str = arg1;
    }
    if (!s) {
        return;
    }

    p = src_str;
    if (!p || get_str_sep(buf, sizeof(buf), &p, ':') < 0) {
        fail_reason = "No : separators";
        goto fail_syntax;
    }

    if (!strcmp(buf, "tcp") || buf[0] == '\0') {
        protocol = NETDEV_USER_HOST_FWD_PROTOCOL_TCP;
        host->type = SOCKET_ADDRESS_TYPE_INET;
    } else if (!strcmp(buf, "udp")) {
        protocol = NETDEV_USER_HOST_FWD_PROTOCOL_UDP;
        host->type = SOCKET_ADDRESS_TYPE_INET;
    }
#if !defined(WIN32) && SLIRP_CHECK_VERSION(4, 7, 0)
    else if (!strcmp(buf, "unix")) {
        protocol = NETDEV_USER_HOST_FWD_PROTOCOL_TCP;
        host->type = SOCKET_ADDRESS_TYPE_UNIX;
    }
#endif
    else {
        fail_reason = "Bad protocol name";
        goto fail_syntax;
    }

    if (host->type == SOCKET_ADDRESS_TYPE_UNIX) {
        if (p[0] == '\0') {
            fail_reason = "Missing unix socket path";
            goto fail_syntax;
        }
        host->u.q_unix.path = g_strdup(p);
    } else {
        if (get_str_sep(buf, sizeof(buf), &p, ':') < 0) {
            fail_reason = "Missing : separator";
            goto fail_syntax;
        }
        if (buf[0] != '\0' && !inet_aton(buf, &addr)) {
            fail_reason = "Bad host address";
            goto fail_syntax;
        }
        host->u.inet.host = g_strdup(buf);

        if (qemu_strtoi(p, NULL, 10, &host_port) ||
            host_port < 0 || host_port > 65535) {
            fail_reason = "Bad host port";
            goto fail_syntax;
        }
        host->u.inet.port = g_strdup_printf("%d", host_port);
    }

    err = slirp_remove_hostfwd_rule(s, protocol, host, NULL);

    monitor_hmp_printf(hmp, "host forwarding rule for %s %s\n", src_str,
                       err < 0 ? "not found" : "removed");
    return;

 fail_syntax:
    monitor_hmp_printf(hmp, "invalid format (%s)\n", fail_reason);
}

void hmp_hostfwd_add(MonitorHMP *hmp, const QDict *qdict)
{
    const char *redir_str;
    SlirpState *s;
    const char *arg1 = qdict_get_str(qdict, "arg1");
    const char *arg2 = qdict_get_try_str(qdict, "arg2");

    if (arg2) {
        s = slirp_lookup(hmp, arg1);
        redir_str = arg2;
    } else {
        s = slirp_lookup(hmp, NULL);
        redir_str = arg1;
    }
    if (s) {
        Error *err = NULL;
        if (slirp_hostfwd(s, redir_str, &err) < 0) {
            error_report_err(err);
        }
    }
}
#endif

#if defined(CONFIG_SMBD_COMMAND)

/* automatic user mode samba server configuration */
static void slirp_smb_cleanup(SlirpState *s)
{
    int ret;

    if (s->smb_dir) {
        gchar *cmd = g_strdup_printf("rm -rf %s", s->smb_dir);
        ret = system(cmd);
        if (ret == -1 || !WIFEXITED(ret)) {
            error_report("'%s' failed.", cmd);
        } else if (WEXITSTATUS(ret)) {
            error_report("'%s' failed. Error code: %d",
                         cmd, WEXITSTATUS(ret));
        }
        g_free(cmd);
        g_free(s->smb_dir);
        s->smb_dir = NULL;
    }
}

static int slirp_smb(SlirpState* s, const char *exported_dir,
                     struct in_addr vserver_addr, Error **errp)
{
    char *smb_conf;
    char *smb_cmdline;
    struct passwd *passwd;
    FILE *f;

    passwd = getpwuid(geteuid());
    if (!passwd) {
        error_setg(errp, "Failed to retrieve user name");
        return -1;
    }

    if (access(CONFIG_SMBD_COMMAND, F_OK)) {
        error_setg(errp, "Could not find '%s', please install it",
                   CONFIG_SMBD_COMMAND);
        return -1;
    }

    if (access(exported_dir, R_OK | X_OK)) {
        error_setg_errno(errp, errno,
                         "Error accessing shared directory '%s'",
                         exported_dir);
        return -1;
    }

    s->smb_dir = g_dir_make_tmp("qemu-smb.XXXXXX", NULL);
    if (!s->smb_dir) {
        error_setg(errp, "Could not create samba server dir");
        return -1;
    }
    smb_conf = g_strdup_printf("%s/%s", s->smb_dir, "smb.conf");

    f = fopen(smb_conf, "w");
    if (!f) {
        int eno = errno;

        slirp_smb_cleanup(s);
        error_setg_errno(errp, eno,
                   "Could not create samba server configuration file '%s'",
                    smb_conf);
        g_free(smb_conf);
        return -1;
    }
    fprintf(f,
            "[global]\n"
            "private dir=%s\n"
            "interfaces=127.0.0.1\n"
            "bind interfaces only=yes\n"
            "pid directory=%s\n"
            "lock directory=%s\n"
            "state directory=%s\n"
            "cache directory=%s\n"
            "ncalrpc dir=%s/ncalrpc\n"
            "log file=%s/log.smbd\n"
            "smb passwd file=%s/smbpasswd\n"
            "security = user\n"
            "map to guest = Bad User\n"
            "load printers = no\n"
            "printing = bsd\n"
            "disable spoolss = yes\n"
            "usershare max shares = 0\n"
            "[qemu]\n"
            "path=%s\n"
            "read only=no\n"
            "guest ok=yes\n"
            "force user=%s\n",
            s->smb_dir,
            s->smb_dir,
            s->smb_dir,
            s->smb_dir,
            s->smb_dir,
            s->smb_dir,
            s->smb_dir,
            s->smb_dir,
            exported_dir,
            passwd->pw_name
            );
    fclose(f);

    smb_cmdline = g_strdup_printf("%s -l %s -s %s",
             CONFIG_SMBD_COMMAND, s->smb_dir, smb_conf);
    g_free(smb_conf);

    if (slirp_add_exec(s->slirp, smb_cmdline, &vserver_addr, 139) < 0 ||
        slirp_add_exec(s->slirp, smb_cmdline, &vserver_addr, 445) < 0) {
        slirp_smb_cleanup(s);
        g_free(smb_cmdline);
        error_setg(errp, "Conflicting/invalid smbserver address");
        return -1;
    }
    g_free(smb_cmdline);
    return 0;
}

#endif /* defined(CONFIG_SMBD_COMMAND) */

static int guestfwd_can_read(void *opaque)
{
    struct GuestFwd *fwd = opaque;
    return slirp_socket_can_recv(fwd->slirp, fwd->server, fwd->port);
}

static void guestfwd_read(void *opaque, const uint8_t *buf, int size)
{
    struct GuestFwd *fwd = opaque;
    slirp_socket_recv(fwd->slirp, fwd->server, fwd->port, buf, size);
}

static ssize_t guestfwd_write(const void *buf, size_t len, void *chr)
{
    return qemu_chr_fe_write_all(chr, buf, len);
}

static int slirp_guestfwd(SlirpState *s, const char *config_str, Error **errp)
{
    /* TODO: IPv6 */
    struct in_addr server = { .s_addr = 0 };
    struct GuestFwd *fwd;
    const char *p;
    char buf[128];
    char *end;
    int port;

    p = config_str;
    if (get_str_sep(buf, sizeof(buf), &p, ':') < 0) {
        goto fail_syntax;
    }
    if (strcmp(buf, "tcp") && buf[0] != '\0') {
        goto fail_syntax;
    }
    if (get_str_sep(buf, sizeof(buf), &p, ':') < 0) {
        goto fail_syntax;
    }
    if (buf[0] != '\0' && !inet_aton(buf, &server)) {
        goto fail_syntax;
    }
    if (get_str_sep(buf, sizeof(buf), &p, '-') < 0) {
        goto fail_syntax;
    }
    port = strtol(buf, &end, 10);
    if (*end != '\0' || port < 1 || port > 65535) {
        goto fail_syntax;
    }

    snprintf(buf, sizeof(buf), "guestfwd.tcp.%d", port);

    if (g_str_has_prefix(p, "cmd:")) {
        if (slirp_add_exec(s->slirp, &p[4], &server, port) < 0) {
            error_setg(errp, "Conflicting/invalid host:port in guest "
                       "forwarding rule '%s'", config_str);
            return -1;
        }
    } else {
        Error *err = NULL;
        /*
         * FIXME: sure we want to support implicit
         * muxed monitors here?
         */
        Chardev *chr = qemu_chr_new_mux_mon(buf, p, NULL);

        if (!chr) {
            error_setg(errp, "Could not open guest forwarding device '%s'",
                       buf);
            return -1;
        }

        fwd = g_new(struct GuestFwd, 1);
        qemu_chr_fe_init(&fwd->hd, chr, &err);
        if (err) {
            error_propagate(errp, err);
            object_unparent(OBJECT(chr));
            g_free(fwd);
            return -1;
        }

        if (slirp_add_guestfwd(s->slirp, guestfwd_write, &fwd->hd,
                               &server, port) < 0) {
            error_setg(errp, "Conflicting/invalid host:port in guest "
                       "forwarding rule '%s'", config_str);
            qemu_chr_fe_deinit(&fwd->hd, true);
            g_free(fwd);
            return -1;
        }
        fwd->server = server;
        fwd->port = port;
        fwd->slirp = s->slirp;

        qemu_chr_fe_set_handlers(&fwd->hd, guestfwd_can_read, guestfwd_read,
                                 NULL, NULL, fwd, NULL, true);
        s->fwd = g_slist_append(s->fwd, fwd);
    }
    return 0;

 fail_syntax:
    error_setg(errp, "Invalid guest forwarding rule '%s'", config_str);
    return -1;
}

UsernetInfoList *qmp_x_query_usernet(Error **errp)
{
    UsernetInfoList *head = NULL, **tail = &head;
    SlirpState *s;

    QTAILQ_FOREACH(s, &slirp_stacks, entry) {
        UsernetInfo *ui = g_new0(UsernetInfo, 1);
        int id;

        if (net_hub_id_for_client(&s->nc, &id) == 0) {
            ui->has_hub_id = true;
            ui->hub_id = id;
        }
        ui->hub_name = g_strdup(s->nc.name);
        ui->info = slirp_connection_info(s->slirp);

        QAPI_LIST_APPEND(tail, ui);
    }

    return head;
}

#ifdef CONFIG_HMP
void hmp_info_usernet(MonitorHMP *hmp, const QDict *qdict)
{
    g_autoptr(UsernetInfoList) list = NULL;
    UsernetInfoList *entry;

    list = qmp_x_query_usernet(&error_abort);
    for (entry = list; entry; entry = entry->next) {
        UsernetInfo *ui = entry->value;
        monitor_hmp_printf(hmp, "Hub %d (%s):\n%s",
                           ui->has_hub_id ? (int)ui->hub_id : -1,
                           ui->hub_name, ui->info);
    }
}
#endif

static void
net_init_slirp_configs_host(const NetdevUserHostForwardList *fwd)
{
    while (fwd) {
        struct slirp_config_str *config;

        config = g_malloc0(sizeof(*config));
        pstrcpy(config->str, sizeof(config->str), fwd->value->str);
        config->flags = SLIRP_CFG_HOSTFWD;
        config->next = slirp_configs;
        slirp_configs = config;

        fwd = fwd->next;
    }
}

static void
net_init_slirp_configs_guest(const NetdevUserGuestForwardList *fwd)
{
    while (fwd) {
        struct slirp_config_str *config;

        config = g_malloc0(sizeof(*config));
        pstrcpy(config->str, sizeof(config->str), fwd->value->str);
        config->next = slirp_configs;
        slirp_configs = config;

        fwd = fwd->next;
    }
}

static const char **slirp_dnssearch(const NetdevUserDomainSuffixList *dnsname)
{
    const NetdevUserDomainSuffixList *c = dnsname;
    size_t i = 0, num_opts = 0;
    const char **ret;

    while (c) {
        num_opts++;
        c = c->next;
    }

    if (num_opts == 0) {
        return NULL;
    }

    ret = g_malloc((num_opts + 1) * sizeof(*ret));
    c = dnsname;
    while (c) {
        ret[i++] = c->value->str;
        c = c->next;
    }
    ret[i] = NULL;
    return ret;
}

int net_init_slirp(const Netdev *netdev, const char *name,
                   NetClientState *peer, Error **errp)
{
    struct slirp_config_str *config;
    char *vnet;
    int ret;
    const NetdevUserOptions *user;
    const char **dnssearch;
    bool ipv4 = true, ipv6 = true;

    assert(netdev->type == NET_CLIENT_DRIVER_USER);
    user = &netdev->u.user;

    if ((user->has_ipv6 && user->ipv6 && !user->has_ipv4) ||
        (user->has_ipv4 && !user->ipv4)) {
        ipv4 = 0;
    }
    if ((user->has_ipv4 && user->ipv4 && !user->has_ipv6) ||
        (user->has_ipv6 && !user->ipv6)) {
        ipv6 = 0;
    }

    vnet = user->net ? g_strdup(user->net) :
           user->ip  ? g_strdup_printf("%s/24", user->ip) :
           NULL;

    dnssearch = slirp_dnssearch(user->dnssearch);

    /* all optional fields are initialized to "all bits zero" */

    net_init_slirp_configs_host(user->hostfwd);
    net_init_slirp_configs_guest(user->guestfwd);

    ret = net_slirp_init(peer, "user", name, user->q_restrict,
                         ipv4, vnet, user->host,
                         ipv6, user->ipv6_prefix, user->ipv6_prefixlen,
                         user->ipv6_host, user->hostname, user->tftp,
                         user->bootfile, user->dhcpstart,
                         user->dns, user->ipv6_dns, user->smb,
                         user->smbserver, dnssearch, user->domainname,
                         user->tftp_server_name, errp);

    while (slirp_configs) {
        config = slirp_configs;
        slirp_configs = config->next;
        g_free(config);
    }

    g_free(vnet);
    g_free(dnssearch);

    return ret;
}
