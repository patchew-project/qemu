/*
 * QTest test cases for the virtio-pmem discard request
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "libqtest.h"
#include "qemu/bswap.h"
#include "qemu/units.h"
#include "qemu/mmap-alloc.h"
#include "qobject/qdict.h"
#include "libqos/pci.h"
#include "libqos/pci-pc.h"
#include "libqos/malloc-pc.h"
#include "libqos/virtio-pci.h"
#include "standard-headers/linux/virtio_config.h"
#include "standard-headers/linux/virtio_ring.h"
#include "standard-headers/linux/virtio_pmem.h"

#define PMEM_SIZE       (16 * MiB)
#define PMEM_SLOT       4
#define TIMEOUT_US      (30 * 1000 * 1000)
#define MAX_EXTENTS     64

#define CFG_START       offsetof(struct virtio_pmem_config, start)
#define CFG_GRANULARITY offsetof(struct virtio_pmem_config, discard_granularity)
#define CFG_MAX_EXTENTS offsetof(struct virtio_pmem_config, max_discard_extents)

typedef struct {
    QTestState *qts;
    QGuestAllocator alloc;
    QPCIBus *bus;
    QVirtioPCIDevice *dev;
    QVirtQueue *vq;
    uint64_t features;
    uint64_t start;     /* guest physical address of the region */
    char *path;         /* backing file */
    int fd;
    uint64_t page;      /* page size of the backing file */
} PmemTest;

static void pmem_start(PmemTest *t, const char *dev_opts, const char *opts,
                       bool accept_discard)
{
    QPCIAddress addr = { .devfn = QPCI_DEVFN(PMEM_SLOT, 0) };
    uint64_t features;

    t->fd = g_file_open_tmp("qtest-virtio-pmem-XXXXXX", &t->path, NULL);
    g_assert_cmpint(t->fd, >=, 0);
    g_assert_cmpint(ftruncate(t->fd, PMEM_SIZE), ==, 0);
    t->page = qemu_fd_getpagesize(t->fd);

    t->qts = qtest_initf("-M q35 -m 256M,slots=2,maxmem=1G -nodefaults "
                         "-object memory-backend-file,id=mem0,share=on,"
                         "mem-path=%s,size=%" PRIu64 " "
                         "-device virtio-pmem-pci,memdev=mem0,addr=%d%s %s",
                         t->path, (uint64_t)PMEM_SIZE, PMEM_SLOT, dev_opts,
                         opts);
    pc_alloc_init(&t->alloc, t->qts, 0);
    t->bus = qpci_new_pc(t->qts, &t->alloc);
    t->dev = virtio_pci_new(t->bus, &addr);
    g_assert_nonnull(t->dev);
    qvirtio_pci_device_enable(t->dev);
    qvirtio_start_device(&t->dev->vdev);

    t->features = qvirtio_get_features(&t->dev->vdev);
    features = t->features & ~(QVIRTIO_F_BAD_FEATURE |
                               (1ull << VIRTIO_RING_F_INDIRECT_DESC) |
                               (1ull << VIRTIO_RING_F_EVENT_IDX));
    if (!accept_discard) {
        features &= ~(1ull << VIRTIO_PMEM_F_DISCARD);
    }
    qvirtio_set_features(&t->dev->vdev, features);
    t->vq = qvirtqueue_setup(&t->dev->vdev, &t->alloc, 0);
    qvirtio_set_driver_ok(&t->dev->vdev);
    t->start = qvirtio_config_readq(&t->dev->vdev, CFG_START);
}

static void pmem_stop(PmemTest *t)
{
    qvirtqueue_cleanup(t->dev->vdev.bus, t->vq, &t->alloc);
    qos_object_destroy((QOSGraphObject *)t->dev);
    qpci_free_pc(t->bus);
    alloc_destroy(&t->alloc);
    qtest_quit(t->qts);
    close(t->fd);
    unlink(t->path);
    g_free(t->path);
}

/* Send one request and return the status the device wrote. */
static uint32_t pmem_request(PmemTest *t, const void *req, size_t len)
{
    uint64_t addr = guest_alloc(&t->alloc, len + sizeof(uint32_t));
    uint32_t head, status;

    qtest_memwrite(t->qts, addr, req, len);
    qtest_writel(t->qts, addr + len, 0xdeadbeef);
    head = qvirtqueue_add(t->qts, t->vq, addr, len, false, true);
    qvirtqueue_add(t->qts, t->vq, addr + len, sizeof(uint32_t), true, false);
    qvirtqueue_kick(t->qts, &t->dev->vdev, t->vq, head);
    qvirtio_wait_used_elem(t->qts, &t->dev->vdev, t->vq, head, NULL,
                           TIMEOUT_US);
    status = qtest_readl(t->qts, addr + len);
    guest_free(&t->alloc, addr);
    return status;
}

typedef struct {
    uint64_t offset;
    uint64_t len;
} Extent;

/*
 * Send a discard request with @count in the header and @nr extents in the
 * buffer; the two differ only in tests of malformed requests.
 */
static uint32_t pmem_discard_raw(PmemTest *t, uint16_t flags, uint16_t count,
                                 const Extent *extents, unsigned int nr)
{
    size_t len = sizeof(struct virtio_pmem_discard_req) +
                 nr * sizeof(struct virtio_pmem_discard_extent);
    g_autofree struct virtio_pmem_discard_req *req = g_malloc0(len);
    unsigned int i;

    req->type = cpu_to_le32(VIRTIO_PMEM_REQ_TYPE_DISCARD);
    req->flags = cpu_to_le16(flags);
    req->count = cpu_to_le16(count);
    for (i = 0; i < nr; i++) {
        req->extents[i].offset = cpu_to_le64(extents[i].offset);
        req->extents[i].len = cpu_to_le64(extents[i].len);
    }
    return pmem_request(t, req, len);
}

static uint32_t pmem_discard(PmemTest *t, uint64_t offset, uint64_t len)
{
    Extent e = { offset, len };

    return pmem_discard_raw(t, 0, 1, &e, 1);
}

static void pmem_fill(PmemTest *t, uint64_t offset, uint64_t len, uint8_t v)
{
    qtest_memset(t->qts, t->start + offset, v, len);
}

static bool pmem_is(QTestState *qts, uint64_t addr, uint64_t len, uint8_t v)
{
    g_autofree uint8_t *buf = g_malloc(len);
    uint64_t i;

    qtest_memread(qts, addr, buf, len);
    for (i = 0; i < len; i++) {
        if (buf[i] != v) {
            return false;
        }
    }
    return true;
}

/* hugetlbfs cannot seek for data; its block count is exact instead. */
static bool file_is_hugetlb(PmemTest *t)
{
    return t->page > qemu_real_host_page_size();
}

static uint64_t file_allocated(PmemTest *t)
{
    struct stat st;

    g_assert_cmpint(fstat(t->fd, &st), ==, 0);
    return st.st_blocks * 512ull;
}

static bool file_has_data(PmemTest *t, uint64_t offset)
{
    return file_is_hugetlb(t) || lseek(t->fd, offset, SEEK_DATA) == offset;
}

static bool file_is_hole(PmemTest *t, uint64_t offset, uint64_t len)
{
    off_t data;

    if (file_is_hugetlb(t)) {
        return true;
    }
    data = lseek(t->fd, offset, SEEK_DATA);
    return data < 0 ? errno == ENXIO : data >= offset + len;
}

static void test_feature_off(void)
{
    PmemTest t;
    struct virtio_pmem_req flush = {
        .type = cpu_to_le32(VIRTIO_PMEM_REQ_TYPE_FLUSH),
    };

    pmem_start(&t, "", "", true);
    g_assert_false(t.features & (1ull << VIRTIO_PMEM_F_DISCARD));
    g_assert_cmpuint(pmem_request(&t, &flush, sizeof(flush)), ==,
                     VIRTIO_PMEM_RESP_TYPE_OK);

    /* A discard is refused and releases nothing. */
    pmem_fill(&t, 0, t.page, 0xa5);
    g_assert_cmpuint(pmem_discard(&t, 0, t.page), ==,
                     VIRTIO_PMEM_RESP_TYPE_ENOTSUP);
    g_assert_true(pmem_is(t.qts, t.start, t.page, 0xa5));
    pmem_stop(&t);
}

static void test_not_negotiated(void)
{
    PmemTest t;
    uint64_t g;

    pmem_start(&t, ",discard=on", "", false);
    g = t.page;
    g_assert_true(t.features & (1ull << VIRTIO_PMEM_F_DISCARD));
    pmem_fill(&t, 0, g, 0xa5);
    g_assert_cmpuint(pmem_discard(&t, 0, g), ==,
                     VIRTIO_PMEM_RESP_TYPE_ENOTSUP);
    g_assert_true(pmem_is(t.qts, t.start, g, 0xa5));
    g_assert_true(file_has_data(&t, 0));
    pmem_stop(&t);
}

static void test_discard(void)
{
    PmemTest t;
    Extent two[2];
    struct virtio_pmem_req flush = {
        .type = cpu_to_le32(VIRTIO_PMEM_REQ_TYPE_FLUSH),
    };
    uint64_t g, allocated;

    pmem_start(&t, ",discard=on", "", true);
    g_assert_true(t.features & (1ull << VIRTIO_PMEM_F_DISCARD));
    g = qvirtio_config_readq(&t.dev->vdev, CFG_GRANULARITY);
    g_assert_cmpuint(g, ==, t.page);
    g_assert_cmpuint(qvirtio_config_readl(&t.dev->vdev, CFG_MAX_EXTENTS), ==,
                     MAX_EXTENTS);

    /* One extent: exactly that range is released and reads as zeroes. */
    pmem_fill(&t, 0, 6 * g, 0xa5);
    g_assert_true(file_has_data(&t, g));
    allocated = file_allocated(&t);
    g_assert_cmpuint(pmem_discard(&t, g, g), ==, VIRTIO_PMEM_RESP_TYPE_OK);
    /* Look at the file first: reading a hole can allocate it again. */
    g_assert_true(file_is_hole(&t, g, g));
    if (file_is_hugetlb(&t)) {
        g_assert_cmpuint(file_allocated(&t), ==, allocated - g);
    }
    g_assert_true(file_has_data(&t, 0));
    g_assert_true(file_has_data(&t, 2 * g));
    g_assert_true(pmem_is(t.qts, t.start, g, 0xa5));
    g_assert_true(pmem_is(t.qts, t.start + g, g, 0));
    g_assert_true(pmem_is(t.qts, t.start + 2 * g, 4 * g, 0xa5));

    /* The range can be written again. */
    pmem_fill(&t, g, g, 0x3c);
    g_assert_true(pmem_is(t.qts, t.start + g, g, 0x3c));
    g_assert_true(file_has_data(&t, g));

    /* Several extents in one request. */
    two[0] = (Extent){ 3 * g, g };
    two[1] = (Extent){ 5 * g, g };
    g_assert_cmpuint(pmem_discard_raw(&t, 0, 2, two, 2), ==,
                     VIRTIO_PMEM_RESP_TYPE_OK);
    g_assert_true(pmem_is(t.qts, t.start + 3 * g, g, 0));
    g_assert_true(pmem_is(t.qts, t.start + 4 * g, g, 0xa5));
    g_assert_true(pmem_is(t.qts, t.start + 5 * g, g, 0));

    /* The last unit of the region, and a flush afterwards. */
    pmem_fill(&t, PMEM_SIZE - g, g, 0xa5);
    g_assert_cmpuint(pmem_discard(&t, PMEM_SIZE - g, g), ==,
                     VIRTIO_PMEM_RESP_TYPE_OK);
    g_assert_true(pmem_is(t.qts, t.start + PMEM_SIZE - g, g, 0));
    g_assert_cmpuint(pmem_request(&t, &flush, sizeof(flush)), ==,
                     VIRTIO_PMEM_RESP_TYPE_OK);
    pmem_stop(&t);
}

static void test_invalid(void)
{
    PmemTest t;
    Extent many[MAX_EXTENTS + 1];
    Extent two[2];
    Extent e;
    uint32_t type = cpu_to_le32(VIRTIO_PMEM_REQ_TYPE_DISCARD);
    uint64_t g;
    int i;

    pmem_start(&t, ",discard=on", "", true);
    g = qvirtio_config_readq(&t.dev->vdev, CFG_GRANULARITY);
    pmem_fill(&t, 0, 4 * g, 0xa5);
    e = (Extent){ 0, g };

    /* reserved flags */
    g_assert_cmpuint(pmem_discard_raw(&t, 1, 1, &e, 1), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);
    /* no extents, and more than the device accepts */
    g_assert_cmpuint(pmem_discard_raw(&t, 0, 0, &e, 1), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);
    for (i = 0; i <= MAX_EXTENTS; i++) {
        many[i] = (Extent){ 0, g };
    }
    g_assert_cmpuint(pmem_discard_raw(&t, 0, MAX_EXTENTS + 1, many,
                                      MAX_EXTENTS + 1), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);
    /* fewer extents than the header says, and only the request type */
    g_assert_cmpuint(pmem_discard_raw(&t, 0, 2, &e, 1), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);
    g_assert_cmpuint(pmem_request(&t, &type, sizeof(type)), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);
    /* empty, misaligned and out of range extents */
    g_assert_cmpuint(pmem_discard(&t, 0, 0), ==, VIRTIO_PMEM_RESP_TYPE_EINVAL);
    g_assert_cmpuint(pmem_discard(&t, g / 2, g), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);
    g_assert_cmpuint(pmem_discard(&t, 0, g / 2), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);
    g_assert_cmpuint(pmem_discard(&t, PMEM_SIZE, g), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);
    g_assert_cmpuint(pmem_discard(&t, PMEM_SIZE - g, 2 * g), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);
    g_assert_cmpuint(pmem_discard(&t, g, -g), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);
    /* A bad extent after a good one: the good one is not released. */
    two[0] = (Extent){ 0, g };
    two[1] = (Extent){ g, g / 2 };
    g_assert_cmpuint(pmem_discard_raw(&t, 0, 2, two, 2), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);

    g_assert_true(pmem_is(t.qts, t.start, 4 * g, 0xa5));
    g_assert_true(file_has_data(&t, 0));
    pmem_stop(&t);
}

static void test_granularity(void)
{
    PmemTest t;
    uint64_t g;

    pmem_start(&t, ",discard=on,discard-granularity=4M", "", true);
    g = qvirtio_config_readq(&t.dev->vdev, CFG_GRANULARITY);
    g_assert_cmpuint(g, ==, 4 * MiB);
    pmem_fill(&t, 0, 2 * g, 0xa5);
    /* A multiple of the page size of the file is not enough. */
    g_assert_cmpuint(pmem_discard(&t, 0, t.page), ==,
                     VIRTIO_PMEM_RESP_TYPE_EINVAL);
    g_assert_cmpuint(pmem_discard(&t, g, g), ==, VIRTIO_PMEM_RESP_TYPE_OK);
    g_assert_true(pmem_is(t.qts, t.start, g, 0xa5));
    g_assert_true(pmem_is(t.qts, t.start + g, g, 0));
    pmem_stop(&t);
}

static void realize_fails(const char *args, const char *msg)
{
    /* The device is hotplugged so that a failure is a QMP error. */
    g_autofree char *cmd = g_strdup_printf("-M pc -m 256M,slots=2,maxmem=1G "
                                           "-nodefaults -S %s", args);
    QTestState *qts = qtest_init(cmd);
    QDict *rsp;

    rsp = qtest_qmp(qts, "{ 'execute': 'device_add', 'arguments': {"
                    " 'driver': 'virtio-pmem-pci', 'memdev': 'mem0',"
                    " 'discard': true } }");
    g_assert_true(qdict_haskey(rsp, "error"));
    g_assert_nonnull(strstr(qdict_get_str(qdict_get_qdict(rsp, "error"),
                                          "desc"), msg));
    qobject_unref(rsp);
    qtest_quit(qts);
}

static void hotplug_works(const char *args)
{
    g_autofree char *cmd = g_strdup_printf("-M pc -m 256M,slots=2,maxmem=1G "
                                           "-nodefaults -S %s", args);
    QTestState *qts = qtest_init(cmd);

    qtest_qmp_assert_success(qts, "{ 'execute': 'device_add', 'arguments': {"
                             " 'driver': 'virtio-pmem-pci', 'memdev': 'mem0',"
                             " 'id': 'pmem0', 'discard': true } }");
    qtest_quit(qts);
}

static void test_realize(void)
{
    g_autofree char *path = NULL;
    g_autofree char *priv = NULL;
    g_autofree char *ro = NULL;
    g_autofree char *shared = NULL;
    int fd = g_file_open_tmp("qtest-virtio-pmem-XXXXXX", &path, NULL);

    g_assert_cmpint(fd, >=, 0);
    g_assert_cmpint(ftruncate(fd, PMEM_SIZE), ==, 0);
    priv = g_strdup_printf("-object memory-backend-file,id=mem0,share=off,"
                           "mem-path=%s,size=%" PRIu64, path,
                           (uint64_t)PMEM_SIZE);
    ro = g_strdup_printf("-object memory-backend-file,id=mem0,share=on,"
                         "readonly=on,mem-path=%s,size=%" PRIu64, path,
                         (uint64_t)PMEM_SIZE);

    shared = g_strdup_printf("-object memory-backend-file,id=mem0,share=on,"
                             "mem-path=%s,size=%" PRIu64, path,
                             (uint64_t)PMEM_SIZE);

    hotplug_works(shared);
    realize_fails("-object memory-backend-ram,id=mem0,size=16M",
                  "requires a shared, file-backed memdev");
    realize_fails(priv, "requires a shared, file-backed memdev");
    realize_fails(ro, "requires a writable memdev");
    close(fd);
    unlink(path);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    qtest_add_func("virtio-pmem/discard/feature-off", test_feature_off);
    qtest_add_func("virtio-pmem/discard/not-negotiated", test_not_negotiated);
    qtest_add_func("virtio-pmem/discard/basic", test_discard);
    qtest_add_func("virtio-pmem/discard/invalid", test_invalid);
    qtest_add_func("virtio-pmem/discard/granularity", test_granularity);
    qtest_add_func("virtio-pmem/discard/realize", test_realize);

    return g_test_run();
}
