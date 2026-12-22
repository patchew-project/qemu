/*
 * GiantVM I/O and interrupt routing.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qemu/thread.h"
#include "qemu/sockets.h"
#include "io/channel-socket.h"
#include "system/kvm.h"
#include "system/runstate.h"
#include <linux/kvm.h>

#include "system/system.h"

#include "qapi/error.h"
#include "qemu/error-report.h"
#include "migration/migration.h"
#include "migration/qemu-file.h"

#include "hw/intc/ioapic.h"
#include "hw/core/cpu.h"

#include "system/memory.h"
#include "system/address-spaces.h"
#include "system/cpus.h"

#include "gvm-router.h"
#include "system/gvm.h"
#include "hw/core/boards.h"

#define GVM_ROUTER_DEFAULT_PORT 40000
#define GVM_ROUTER_CPU_INDEX_ANY -1
#define GVM_ROUTER_IRQ_ROUTES_ACK 99
#define GVM_ROUTER_CONNECT_RETRY_US 100000

int gvm_kvm_enable_irq_forwarding(void)
{
    int ret;

    /* Check the requested mode before the irqchip is created. */
    if (!kvm_kernel_irqchip_allowed() || !kvm_kernel_irqchip_split() ||
        kvm_check_extension(kvm_state, KVM_CAP_X86_DSM_IRQ_FORWARD) <= 0) {
        error_report("GVM requires split irqchip and unified IRQ "
                     "forwarding support from the matching kernel");
        return -ENOTSUP;
    }
    ret = kvm_vm_enable_cap(kvm_state, KVM_CAP_X86_DSM_IRQ_FORWARD, 0);
    if (ret < 0) {
        error_report("Cannot enable GVM IRQ forwarding: %s", strerror(-ret));
    }
    return ret;
}

static int gvm_kvm_inject_x2apic(int cpu_index, uint64_t data)
{
    struct kvm_x2apic_params x2apic = {
        .vcpu_id = cpu_index,
        .data = data,
    };

    return kvm_vm_ioctl(kvm_state, KVM_DSM_X2APIC, &x2apic);
}

static int gvm_kvm_inject_ipi(int cpu_index, uint32_t val, uint32_t val2,
                              uint32_t dest_id)
{
    struct kvm_dipi_params dipi = {
        .vcpu_id = cpu_index,
        .val = val,
        .val2 = val2,
        .dest_id = dest_id,
    };

    return kvm_vm_ioctl(kvm_state, KVM_DSM_IPI, &dipi);
}

static int gvm_kvm_set_apic_base(int cpu_index, int host, uint32_t index,
                                 uint64_t data)
{
    struct kvm_apic_base_params x2_base = {
        .vcpu_id = cpu_index,
        .host = (bool)host,
        .index = index,
        .data = data,
    };

    return kvm_vm_ioctl(kvm_state, KVM_DSM_APIC_BASE, &x2_base);
}

static uint64_t gvm_kvm_get_clock(void)
{
    struct kvm_clock_data data = {};
    int ret = kvm_vm_ioctl(kvm_state, KVM_GET_CLOCK, &data);

    if (ret < 0) {
        error_report("KVM_GET_CLOCK failed: %s", strerror(-ret));
        abort();
    }
    return data.clock;
}

static char **router_hosts;
static uint32_t router_hosts_num;

static QEMUFile **req_files;
static QEMUFile **rsp_files;
static QIOChannelSocket *router_listener;
static guint router_watch_id;
static GSList *router_connections;
static bool router_stopping;

struct GvmRouterLoopArgs {
    QEMUFile *req_file;
    QEMUFile *rsp_file;
    QIOChannel *channel;
};

typedef struct GvmRouterConnection {
    struct GvmRouterLoopArgs io;
    QemuThread thread;
} GvmRouterConnection;

static QemuMutex gvm_router_io_mutex;
static bool router_ready;

bool gvm_router_is_ready(void)
{
    return qatomic_read(&router_ready) && !qatomic_read(&router_stopping);
}

static int router_parse_iplist(const char *cluster_iplist)
{
    GPtrArray *hosts;
    gchar **tokens;
    int i;

    if (cluster_iplist == NULL) {
        return -EINVAL;
    }

    if (router_hosts != NULL) {
        return -EALREADY;
    }

    hosts = g_ptr_array_new_with_free_func(g_free);
    tokens = g_strsplit_set(cluster_iplist, " \t\n\r\v\f", -1);

    for (i = 0; tokens[i] != NULL; i++) {
        struct in_addr address;

        if (tokens[i][0] == '\0') {
            continue;
        }

        if (inet_pton(AF_INET, tokens[i], &address) != 1) {
            g_strfreev(tokens);
            g_ptr_array_free(hosts, TRUE);
            return -EINVAL;
        }

        g_ptr_array_add(hosts, g_strdup(tokens[i]));
    }

    g_strfreev(tokens);

    if (hosts->len == 0) {
        g_ptr_array_free(hosts, TRUE);
        return -EINVAL;
    }

    router_hosts_num = hosts->len;
    router_hosts = (char **)g_ptr_array_free(hosts, FALSE);
    return 0;
}

/*
 * The AP sends device accesses and EOIs to the BSP. The BSP mirrors
 * selected PIO writes and forwards IRQ levels and routing updates to the AP.
 * Either node can forward IPIs and request a reset or shutdown.
 */
enum GvmRouterMessageType {
    GVM_ROUTER_PIO = 1,
    GVM_ROUTER_MMIO,
    GVM_ROUTER_SIPI,
    GVM_ROUTER_X2APIC,
    GVM_ROUTER_APIC_BASE,
    GVM_ROUTER_IOAPIC_INI,
    GVM_ROUTER_IOAPIC,
    GVM_ROUTER_KVMCLOCK,
    GVM_ROUTER_INI_ROUTER,
    GVM_ROUTER_SHUTDOWN,
    GVM_ROUTER_RESET,
};

static void router_handle_pio(uint16_t port, MemTxAttrs attrs, void *data,
                              int direction, int size, uint32_t count)
{
    int i;
    uint8_t *ptr = data;

    for (i = 0; i < count; i++) {
        address_space_rw(&address_space_io, port, attrs, ptr, size,
                         direction == KVM_EXIT_IO_OUT);
        ptr += size;
    }
}

static void *io_router_loop(void *arg)
{
    uint16_t type;
    int cpu_index;
    int ret;

    /* Port I/O */
    uint16_t port;
    MemTxAttrs attrs;
    int direction;
    int size;
    uint32_t count;

    /* Memory-mapped I/O */
    hwaddr addr;
    bool is_write;
    int len;

    /* Interrupts */
    uint32_t val;
    uint32_t val2;
    uint32_t dest_id;
    int isrv;

    uint64_t kvmclock;
    uint64_t x2data;

    int host;
    uint32_t base_index;
    uint64_t base_data;

    void *data;
    struct GvmRouterLoopArgs *argp = (struct GvmRouterLoopArgs *)arg;
    QEMUFile *req_file = argp->req_file;
    QEMUFile *rsp_file = argp->rsp_file;

    while (1) {
        type = qemu_get_be16(req_file);
        if (!type || qatomic_read(&router_stopping)) {
            break;
        }

        cpu_index = qemu_get_sbe32(req_file);
        if (cpu_index != GVM_ROUTER_CPU_INDEX_ANY) {
            /* Device emulation may need the issuing vCPU's context. */
            current_cpu = qemu_get_cpu(cpu_index);
        }
        switch (type) {
        case GVM_ROUTER_PIO:
            port = qemu_get_be16(req_file);
            qemu_get_buffer(req_file, (uint8_t *)&attrs, sizeof(attrs));
            direction = qemu_get_sbe32(req_file);
            size = qemu_get_sbe32(req_file);
            count = qemu_get_be32(req_file);
            data = malloc(count * size);
            qemu_get_buffer(req_file, data, count * size);

            router_handle_pio(port, attrs, data, direction, size, count);

            if (direction == KVM_EXIT_IO_IN) {
                qemu_put_buffer(rsp_file, data, count * size);
                qemu_fflush(rsp_file);
            }
            free(data);
            break;

        case GVM_ROUTER_MMIO:
            addr = qemu_get_be64(req_file);
            qemu_get_buffer(req_file, (uint8_t *)&attrs, sizeof(attrs));
            len = qemu_get_sbe32(req_file);
            is_write = qemu_get_sbe32(req_file) ? true : false;
            data = malloc(len);
            qemu_get_buffer(req_file, data, len);

            address_space_rw(&address_space_memory, addr, attrs, data, len,
                             is_write);

            if (!is_write) {
                qemu_put_buffer(rsp_file, data, len);
                qemu_fflush(rsp_file);
            }

            free(data);
            break;
        case GVM_ROUTER_X2APIC:
            x2data = qemu_get_be64(req_file);
            ret = gvm_kvm_inject_x2apic(cpu_index, x2data);
            if (ret < 0) {
                error_report("KVM DSM x2APIC injection for vCPU %d "
                             "failed: %s",
                             cpu_index, strerror(-ret));
            }
            break;
        case GVM_ROUTER_SIPI:
            val = qemu_get_sbe32(req_file);
            val2 = qemu_get_sbe32(req_file);
            dest_id = qemu_get_be32(req_file);
            ret = gvm_kvm_inject_ipi(cpu_index, val, val2, dest_id);
            if (ret < 0) {
                error_report("KVM DSM IPI injection for vCPU %d failed: %s",
                             cpu_index, strerror(-ret));
            }
            break;
        case GVM_ROUTER_APIC_BASE:
            host = qemu_get_sbe32(req_file);
            base_index = qemu_get_be32(req_file);
            base_data = qemu_get_be64(req_file);
            ret = gvm_kvm_set_apic_base(cpu_index, host, base_index, base_data);
            if (ret < 0) {
                error_report("KVM DSM APIC base update for vCPU %d "
                             "failed: %s",
                             cpu_index, strerror(-ret));
            }
            break;
        case GVM_ROUTER_IOAPIC_INI:
            val = qemu_get_sbe32(req_file);
            val2 = qemu_get_sbe32(req_file);
            kvm_set_irq(kvm_state, val, val2);
            break;
        case GVM_ROUTER_IOAPIC:
            isrv = qemu_get_sbe32(req_file);
            ioapic_eoi_broadcast(isrv);
            break;

        case GVM_ROUTER_INI_ROUTER:
            uint32_t nr = qemu_get_be32(req_file);
            uint32_t flags = qemu_get_be32(req_file);

            struct kvm_irq_routing *routing = malloc(
                sizeof(*routing) + nr * sizeof(struct kvm_irq_routing_entry));
            routing->nr = nr;
            routing->flags = flags;

            for (int i = 0; i < nr; i++) {
                struct kvm_irq_routing_entry *entry = &(routing->entries[i]);
                entry->gsi = qemu_get_be32(req_file);
                entry->type = qemu_get_be32(req_file);
                entry->flags = qemu_get_be32(req_file);
                entry->pad = qemu_get_be32(req_file);

                switch (entry->type) {
                case KVM_IRQ_ROUTING_IRQCHIP: {
                    entry->u.irqchip.irqchip = qemu_get_be32(req_file);
                    entry->u.irqchip.pin = qemu_get_be32(req_file);
                    break;
                }
                case KVM_IRQ_ROUTING_MSI: {
                    entry->u.msi.address_lo = qemu_get_be32(req_file);
                    entry->u.msi.address_hi = qemu_get_be32(req_file);
                    entry->u.msi.data = qemu_get_be32(req_file);
                    entry->u.msi.pad = qemu_get_be32(req_file);
                    break;
                }
                default:
                    error_report("GVM: unsupported IRQ routing type %u",
                                 entry->type);
                    exit(1);
                }
            }
            kvm_vm_ioctl(kvm_state, KVM_SET_GSI_ROUTING, routing);
            qemu_put_be32(rsp_file, GVM_ROUTER_IRQ_ROUTES_ACK);
            qemu_fflush(rsp_file);
            free(routing);
            break;

        case GVM_ROUTER_KVMCLOCK:
            kvmclock = gvm_kvm_get_clock();
            qemu_put_be64(rsp_file, kvmclock);
            qemu_fflush(rsp_file);
            break;

        case GVM_ROUTER_SHUTDOWN:
            qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
            break;
        case GVM_ROUTER_RESET:
            qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
            break;

        default:
            error_report("GVM: unknown I/O router message type %u", type);
            exit(1);
        }

        if (type >= GVM_ROUTER_SHUTDOWN) {
            break;
        }
    }
    return NULL;
}

static SocketAddress *gvm_router_get_address(int node_index)
{
    SocketAddress *addr;

    if (node_index < 0 || node_index >= router_hosts_num) {
        error_report("GVM: invalid router node index %d", node_index);
        return NULL;
    }

    addr = g_new0(SocketAddress, 1);
    addr->type = SOCKET_ADDRESS_TYPE_INET;
    addr->u.inet = (InetSocketAddress){
        .host = g_strdup(router_hosts[node_index]),
        .port = g_strdup_printf("%d", GVM_ROUTER_DEFAULT_PORT + node_index),
        .has_ipv4 = true,
        .ipv4 = true,
    };
    return addr;
}

static gboolean io_router_accept_connection(QIOChannel *ioc,
                                            GIOCondition condition,
                                            gpointer user_data)
{
    QIOChannelSocket *sioc;
    QIOChannel *channel;
    Error *err = NULL;
    GvmRouterConnection *connection;

    if (qatomic_read(&router_stopping)) {
        return G_SOURCE_REMOVE;
    }

    sioc = qio_channel_socket_accept(QIO_CHANNEL_SOCKET(ioc), &err);
    if (!sioc) {
        error_report("could not accept io router connection (%s)",
                     error_get_pretty(err));
        exit(1);
    }

    channel = QIO_CHANNEL(sioc);
    qio_channel_set_name(channel, "io-router-connection-channel");

    connection = g_new0(GvmRouterConnection, 1);
    struct GvmRouterLoopArgs *arg = &connection->io;
    arg->req_file = qemu_file_new_input(channel);
    arg->rsp_file = qemu_file_get_return_path(arg->req_file);
    arg->channel = channel;

    router_connections = g_slist_prepend(router_connections, connection);
    qemu_thread_create(&connection->thread, "io-router-connection",
                       io_router_loop, arg, QEMU_THREAD_JOINABLE);

    return true;
}

static void gvm_router_connect_peer(int node_index)
{
    g_autoptr(SocketAddress) addr = gvm_router_get_address(node_index);
    QIOChannel *channel;
    Error *err = NULL;

    if (!addr) {
        return;
    }
    info_report("GVM: connecting to node %d at %s:%s", node_index,
                addr->u.inet.host, addr->u.inet.port);
    channel = QIO_CHANNEL(qio_channel_socket_new());
    qio_channel_set_name(QIO_CHANNEL(channel), "io-send");

    while (true) {
        if (qio_channel_socket_connect_sync(QIO_CHANNEL_SOCKET(channel),
                                            addr, &err) == 0) {
            break;
        }
        error_free(err);
        err = NULL;
        usleep(GVM_ROUTER_CONNECT_RETRY_US);
    }

    qio_channel_set_delay(channel, false);
    req_files[node_index] = qemu_file_new_output(channel);
    rsp_files[node_index] = qemu_file_get_return_path(req_files[node_index]);
    object_unref(channel);
}

static void *gvm_router_listen(void *arg)
{
    MachineState *ms = MACHINE(qdev_get_machine());
    int node_index = ms->local_cpu_start_index / ms->local_cpus;
    g_autoptr(SocketAddress) addr = gvm_router_get_address(node_index);
    QIOChannelSocket *lioc;
    Error *local_err = NULL;

    if (!addr) {
        return NULL;
    }
    info_report("GVM: node %d listening on TCP socket %s:%s", node_index,
                addr->u.inet.host, addr->u.inet.port);
    lioc = qio_channel_socket_new();
    qio_channel_set_name(QIO_CHANNEL(lioc), "io-router-listener-channel");

    if (qio_channel_socket_listen_sync(lioc, addr, 1, &local_err) < 0) {
        error_report_err(local_err);
        object_unref(OBJECT(lioc));
        g_clear_pointer(&addr, qapi_free_SocketAddress);
        exit(1);
    }

    router_listener = lioc;
    router_watch_id = qio_channel_add_watch(
        QIO_CHANNEL(lioc), G_IO_IN, io_router_accept_connection,
        object_ref(lioc), (GDestroyNotify)object_unref);

    return NULL;
}

static void gvm_router_connect_peers(void)
{
    MachineState *ms = MACHINE(qdev_get_machine());
    int node_index = ms->local_cpu_start_index / ms->local_cpus;

    for (int i = 0; i < ms->qemu_nums; i++) {
        if (i != node_index) {
            gvm_router_connect_peer(i);
        }
    }
}

static void router_shutdown_channel(QIOChannel *channel)
{
    QIOChannelSocket *socket = QIO_CHANNEL_SOCKET(channel);

    /* ENOTCONN is expected if the peer has already disconnected. */
    if (socket->fd >= 0 && shutdown(socket->fd, SHUT_RDWR) < 0 &&
        errno != ENOTCONN) {
        error_report("I/O router shutdown failed: %s", strerror(errno));
    }
}

void gvm_router_stop(void)
{
    GSList *entry;
    bool had_bql;
    uint32_t i;

    if (!gvm_enabled() || qatomic_xchg(&router_stopping, true)) {
        return;
    }

    if (router_watch_id) {
        g_source_remove(router_watch_id);
        router_watch_id = 0;
    }
    if (router_listener) {
        qio_channel_close(QIO_CHANNEL(router_listener), NULL);
        g_clear_pointer(&router_listener, object_unref);
    }

    for (i = 0; req_files && i < router_hosts_num; i++) {
        if (req_files[i]) {
            qemu_file_set_error(req_files[i], -EIO);
            qemu_file_set_error(rsp_files[i], -EIO);
            router_shutdown_channel(qemu_file_get_ioc(req_files[i]));
        }
    }
    for (entry = router_connections; entry; entry = entry->next) {
        GvmRouterConnection *connection = entry->data;

        router_shutdown_channel(connection->io.channel);
    }

    /* Release the BQL before joining workers that may need it. */
    had_bql = bql_locked();
    if (had_bql) {
        bql_unlock();
    }
    for (entry = router_connections; entry; entry = entry->next) {
        GvmRouterConnection *connection = entry->data;

        qemu_thread_join(&connection->thread);
    }
    if (had_bql) {
        bql_lock();
    }

    for (entry = router_connections; entry; entry = entry->next) {
        GvmRouterConnection *connection = entry->data;

        qemu_file_set_error(connection->io.req_file, -EIO);
        qemu_file_set_error(connection->io.rsp_file, -EIO);
        qemu_fclose(connection->io.req_file);
        qemu_fclose(connection->io.rsp_file);
        object_unref(connection->io.channel);
        g_free(connection);
    }
    g_clear_pointer(&router_connections, g_slist_free);
    for (i = 0; req_files && i < router_hosts_num; i++) {
        if (req_files[i]) {
            qemu_fclose(req_files[i]);
            qemu_fclose(rsp_files[i]);
        }
    }
    for (i = 0; i < router_hosts_num; i++) {
        g_free(router_hosts[i]);
    }
    g_clear_pointer(&req_files, g_free);
    g_clear_pointer(&rsp_files, g_free);
    g_clear_pointer(&router_hosts, g_free);
    router_hosts_num = 0;
}

void gvm_router_start(void)
{
    QemuThread listener_thread;

    MachineState *ms = MACHINE(qdev_get_machine());
    if (!gvm_enabled()) {
        return;
    }
    qemu_mutex_init(&gvm_router_io_mutex);
    if (router_parse_iplist(ms->cluster_iplist) < 0) {
        error_report("Invalid GVM peer list");
        exit(EXIT_FAILURE);
    }

    if (router_hosts_num != ms->qemu_nums) {
        error_report("invalid number of cluster iplist");
        exit(1);
    }

    req_files = g_new0(QEMUFile *, ms->qemu_nums);
    rsp_files = g_new0(QEMUFile *, ms->qemu_nums);

    qemu_thread_create(&listener_thread, "io-router-listener",
                       gvm_router_listen, NULL, QEMU_THREAD_JOINABLE);
    qemu_thread_join(&listener_thread);

    gvm_router_connect_peers();
    qatomic_set(&router_ready, true);
}

void gvm_router_forward_pio(uint16_t port, MemTxAttrs attrs, void *data,
                            int direction, int size, uint32_t count,
                            bool broadcast)
{
    QEMUFile *io_connect_file;
    QEMUFile *io_connect_return_file;
    MachineState *ms = current_machine;

    /* Only mirror BSP PCI configuration and VAPIC writes to the AP. */
    if (broadcast && port != 0xcf8 && port != 0xcfc &&
        port != 0xcfe && port != 0x7e) {
        return;
    }

    qemu_mutex_lock(&gvm_router_io_mutex);
    if (broadcast) {
        int i;
        for (i = 0; i < ms->qemu_nums; i++) {
            io_connect_file = req_files[i];
            io_connect_return_file = rsp_files[i];

            if (io_connect_file && io_connect_return_file) {
                qemu_put_be16(io_connect_file, GVM_ROUTER_PIO);
                qemu_put_sbe32(io_connect_file, GVM_ROUTER_CPU_INDEX_ANY);
                qemu_put_be16(io_connect_file, port);
                qemu_put_buffer(io_connect_file, (uint8_t *)&attrs,
                                sizeof(attrs));
                qemu_put_sbe32(io_connect_file, direction);
                qemu_put_sbe32(io_connect_file, size);
                qemu_put_be32(io_connect_file, count);
                qemu_put_buffer(io_connect_file, data, count * size);

                qemu_fflush(io_connect_file);

                if (direction == KVM_EXIT_IO_IN) {
                    qemu_get_buffer(io_connect_return_file, data, count * size);
                }
            }
        }
    } else {
        io_connect_file = req_files[0];
        io_connect_return_file = rsp_files[0];

        qemu_put_be16(io_connect_file, GVM_ROUTER_PIO);
        qemu_put_sbe32(io_connect_file, current_cpu->cpu_index);
        qemu_put_be16(io_connect_file, port);
        qemu_put_buffer(io_connect_file, (uint8_t *)&attrs, sizeof(attrs));
        qemu_put_sbe32(io_connect_file, direction);
        qemu_put_sbe32(io_connect_file, size);
        qemu_put_be32(io_connect_file, count);
        qemu_put_buffer(io_connect_file, data, count * size);

        qemu_fflush(io_connect_file);

        if (direction == KVM_EXIT_IO_IN) {
            qemu_get_buffer(io_connect_return_file, data, count * size);
        }
    }

    qemu_mutex_unlock(&gvm_router_io_mutex);
}

/* The BSP owns the devices and services MMIO requests from the AP. */
void gvm_router_forward_mmio(hwaddr addr, MemTxAttrs attrs, uint8_t *data,
                             int len, bool is_write)
{
    qemu_mutex_lock(&gvm_router_io_mutex);

    QEMUFile *io_connect_file = req_files[0];
    QEMUFile *io_connect_return_file = rsp_files[0];

    qemu_put_be16(io_connect_file, GVM_ROUTER_MMIO);
    qemu_put_sbe32(io_connect_file, current_cpu->cpu_index);
    qemu_put_be64(io_connect_file, addr);
    qemu_put_buffer(io_connect_file, (uint8_t *)&attrs, sizeof(attrs));
    qemu_put_sbe32(io_connect_file, len);
    if (is_write) {
        qemu_put_sbe32(io_connect_file, 1);
    } else {
        qemu_put_sbe32(io_connect_file, 0);
    }
    qemu_put_buffer(io_connect_file, data, len);

    qemu_fflush(io_connect_file);

    if (!is_write) {
        qemu_get_buffer(io_connect_return_file, data, len);
    }

    qemu_mutex_unlock(&gvm_router_io_mutex);
}

void gvm_router_forward_coalesced_io(struct kvm_coalesced_mmio *ent)
{
    if (ent->pio == 1) {
        gvm_router_forward_pio(ent->phys_addr, MEMTXATTRS_UNSPECIFIED,
                               ent->data, KVM_EXIT_IO_OUT, ent->len, 1, false);
    } else {
        gvm_router_forward_mmio(ent->phys_addr, MEMTXATTRS_UNSPECIFIED,
                                ent->data, ent->len, true);
    }
}

static void gvm_router_forward_startup(int cpu_index, uint32_t val,
                                       uint32_t val2, uint32_t dest_id)
{
    qemu_mutex_lock(&gvm_router_io_mutex);
    MachineState *ms = MACHINE(qdev_get_machine());
    QEMUFile *io_connect_file;

    for (int i = 0; i < ms->qemu_nums; i++) {
        if (i == (cpu_index / ms->local_cpus)) {
            continue;
        }
        io_connect_file = req_files[i];
        if (io_connect_file) {
            qemu_put_be16(io_connect_file, GVM_ROUTER_SIPI);
            qemu_put_sbe32(io_connect_file, cpu_index);
            qemu_put_be32(io_connect_file, val);
            qemu_put_be32(io_connect_file, val2);
            qemu_put_be32(io_connect_file, dest_id);
            qemu_fflush(io_connect_file);
        }
    }

    qemu_mutex_unlock(&gvm_router_io_mutex);
}

static void gvm_router_forward_x2apic(int cpu_index, uint64_t data)
{
    qemu_mutex_lock(&gvm_router_io_mutex);
    MachineState *ms = MACHINE(qdev_get_machine());
    QEMUFile *io_connect_file;

    for (int i = 0; i < ms->qemu_nums; i++) {
        if (i == (cpu_index / ms->local_cpus)) {
            continue;
        }
        io_connect_file = req_files[i];
        if (io_connect_file) {
            qemu_put_be16(io_connect_file, GVM_ROUTER_X2APIC);
            qemu_put_sbe32(io_connect_file, cpu_index);
            qemu_put_be64(io_connect_file, data);
            qemu_fflush(io_connect_file);
        }
    }

    qemu_mutex_unlock(&gvm_router_io_mutex);
}

static void gvm_router_forward_apic_base(int cpu_index, bool host,
                                         uint32_t index, uint64_t data)
{
    qemu_mutex_lock(&gvm_router_io_mutex);
    MachineState *ms = MACHINE(qdev_get_machine());
    QEMUFile *io_connect_file;

    for (int i = 0; i < ms->qemu_nums; i++) {
        if (i == (cpu_index / ms->local_cpus)) {
            continue;
        }
        io_connect_file = req_files[i];
        if (io_connect_file) {
            qemu_put_be16(io_connect_file, GVM_ROUTER_APIC_BASE);
            qemu_put_sbe32(io_connect_file, cpu_index);
            qemu_put_sbe32(io_connect_file, (int)host);
            qemu_put_be32(io_connect_file, index);
            qemu_put_be64(io_connect_file, data);
            qemu_fflush(io_connect_file);
        }
    }

    qemu_mutex_unlock(&gvm_router_io_mutex);
}

void gvm_router_forward_ioapic_irq(int irq, int level)
{
    qemu_mutex_lock(&gvm_router_io_mutex);
    /* Backend cleanup may raise IRQs after the router stops. */
    if (qatomic_read(&router_stopping)) {
        qemu_mutex_unlock(&gvm_router_io_mutex);
        return;
    }
    QEMUFile *io_connect_file;
    MachineState *ms = MACHINE(qdev_get_machine());
    for (int i = 1; i < ms->qemu_nums; i++) {
        io_connect_file = req_files[i];
        if (io_connect_file) {
            qemu_put_be16(io_connect_file, GVM_ROUTER_IOAPIC_INI);
            qemu_put_sbe32(io_connect_file, GVM_ROUTER_CPU_INDEX_ANY);
            qemu_put_sbe32(io_connect_file, irq);
            qemu_put_sbe32(io_connect_file, level);
            qemu_fflush(io_connect_file);
        }
    }
    qemu_mutex_unlock(&gvm_router_io_mutex);
}

void gvm_router_forward_irq_routes(struct kvm_irq_routing *routing)
{
    qemu_mutex_lock(&gvm_router_io_mutex);
    QEMUFile *io_connect_file = req_files[1];

    qemu_put_be16(io_connect_file, GVM_ROUTER_INI_ROUTER);
    qemu_put_sbe32(io_connect_file, GVM_ROUTER_CPU_INDEX_ANY);
    qemu_put_be32(io_connect_file, routing->nr);
    qemu_put_be32(io_connect_file, routing->flags);

    for (int i = 0; i < routing->nr; i++) {
        struct kvm_irq_routing_entry *entry = &(routing->entries[i]);

        qemu_put_be32(io_connect_file, entry->gsi);
        qemu_put_be32(io_connect_file, entry->type);
        qemu_put_be32(io_connect_file, entry->flags);
        qemu_put_be32(io_connect_file, entry->pad);

        switch (entry->type) {
        case KVM_IRQ_ROUTING_IRQCHIP: {
            struct kvm_irq_routing_irqchip *irq = &(entry->u.irqchip);
            qemu_put_be32(io_connect_file, irq->irqchip);
            qemu_put_be32(io_connect_file, irq->pin);
            break;
        }
        case KVM_IRQ_ROUTING_MSI: {
            struct kvm_irq_routing_msi *msi = &(entry->u.msi);
            qemu_put_be32(io_connect_file, msi->address_lo);
            qemu_put_be32(io_connect_file, msi->address_hi);
            qemu_put_be32(io_connect_file, msi->data);
            qemu_put_be32(io_connect_file, msi->pad);
            break;
        }
        default:
            error_report("GVM: unsupported IRQ routing type %d", entry->type);
            break;
        }
    }

    qemu_fflush(io_connect_file);
    io_connect_file = rsp_files[1];
    if (qemu_get_be32(io_connect_file) != GVM_ROUTER_IRQ_ROUTES_ACK) {
        error_report("GVM IRQ route acknowledgement failed");
    }
    qemu_mutex_unlock(&gvm_router_io_mutex);
}

void gvm_router_forward_eoi(int isrv)
{
    qemu_mutex_lock(&gvm_router_io_mutex);
    QEMUFile *io_connect_file = req_files[0];

    qemu_put_be16(io_connect_file, GVM_ROUTER_IOAPIC);
    qemu_put_sbe32(io_connect_file, GVM_ROUTER_CPU_INDEX_ANY);
    qemu_put_sbe32(io_connect_file, isrv);
    qemu_fflush(io_connect_file);

    qemu_mutex_unlock(&gvm_router_io_mutex);
}

void gvm_router_forward_shutdown(void)
{
    qemu_mutex_lock(&gvm_router_io_mutex);
    QEMUFile *io_connect_file;

    MachineState *ms = MACHINE(qdev_get_machine());

    int i;
    for (i = 0; i < ms->qemu_nums; i++) {
        io_connect_file = req_files[i];
        if (io_connect_file) {
            qemu_put_be16(io_connect_file, GVM_ROUTER_SHUTDOWN);
            qemu_put_sbe32(io_connect_file, GVM_ROUTER_CPU_INDEX_ANY);
            qemu_fflush(io_connect_file);
        }
    }

    qemu_mutex_unlock(&gvm_router_io_mutex);
}

void gvm_router_forward_reset(void)
{
    qemu_mutex_lock(&gvm_router_io_mutex);
    QEMUFile *io_connect_file;

    MachineState *ms = MACHINE(qdev_get_machine());

    int i;
    for (i = 0; i < ms->qemu_nums; i++) {
        io_connect_file = req_files[i];
        if (io_connect_file) {
            qemu_put_be16(io_connect_file, GVM_ROUTER_RESET);
            qemu_put_sbe32(io_connect_file, GVM_ROUTER_CPU_INDEX_ANY);
            qemu_fflush(io_connect_file);
        }
    }

    qemu_mutex_unlock(&gvm_router_io_mutex);
}

void gvm_router_fetch_kvmclock(uint64_t *kvmclock)
{
    qemu_mutex_lock(&gvm_router_io_mutex);

    QEMUFile *io_connect_file = req_files[0];
    QEMUFile *io_connect_return_file = rsp_files[0];

    qemu_put_be16(io_connect_file, GVM_ROUTER_KVMCLOCK);
    qemu_put_sbe32(io_connect_file, GVM_ROUTER_CPU_INDEX_ANY);
    qemu_fflush(io_connect_file);

    *kvmclock = qemu_get_be64(io_connect_return_file);
    qemu_mutex_unlock(&gvm_router_io_mutex);
}

int gvm_router_handle_irq(struct kvm_run *run)
{
    int cpu, ret;

    if (run->exit_reason == KVM_EXIT_DSM_APIC_BASE) {
        gvm_router_forward_apic_base(run->x2msr_base.id,
                                     run->x2msr_base.host,
                                     run->x2msr_base.index,
                                     run->x2msr_base.data);
        return 0;
    }

    /* KVM defers local IPI delivery, so inject locally before forwarding. */
    cpu = run->dsm_irq_forward.vcpu_id;
    switch (run->dsm_irq_forward.type) {
    case KVM_DSM_IRQ_FORWARD_XAPIC_ICR:
        ret = gvm_kvm_inject_ipi(cpu, run->dsm_irq_forward.val,
                                 run->dsm_irq_forward.val2,
                                 run->dsm_irq_forward.dest_id);
        if (ret >= 0) {
            gvm_router_forward_startup(cpu, run->dsm_irq_forward.val,
                                       run->dsm_irq_forward.val2,
                                       run->dsm_irq_forward.dest_id);
        }
        break;
    case KVM_DSM_IRQ_FORWARD_X2APIC_ICR:
        ret = gvm_kvm_inject_x2apic(cpu, run->dsm_irq_forward.data);
        if (ret >= 0) {
            gvm_router_forward_x2apic(cpu, run->dsm_irq_forward.data);
        }
        break;
    default:
        error_report("Unknown DSM IRQ type %u", run->dsm_irq_forward.type);
        return -EINVAL;
    }
    if (ret < 0) {
        error_report("DSM IRQ injection failed: %s", strerror(-ret));
    }
    return ret;
}
