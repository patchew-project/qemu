/*
 * Virtio PMEM device
 *
 * Copyright (C) 2018-2019 Red Hat, Inc.
 *
 * Authors:
 *  Pankaj Gupta <pagupta@redhat.com>
 *  David Hildenbrand <david@redhat.com>
 *
 * This work is licensed under the terms of the GNU GPL, version 2.
 * See the COPYING file in the top-level directory.
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/iov.h"
#include "qemu/host-utils.h"
#include "qemu/main-loop.h"
#include "hw/virtio/virtio-pmem.h"
#include "hw/core/qdev-properties.h"
#include "hw/virtio/virtio-access.h"
#include "standard-headers/linux/virtio_ids.h"
#include "standard-headers/linux/virtio_pmem.h"
#include "system/hostmem.h"
#include "system/ramblock.h"
#include "block/thread-pool.h"
#include "qemu/aio-wait.h"
#include "trace.h"

#define VIRTIO_PMEM_MAX_DISCARD_EXTENTS 64

typedef struct VirtIODeviceRequest {
    VirtQueueElement elem;
    int fd;
    VirtIOPMEM *pmem;
    VirtIODevice *vdev;
    struct virtio_pmem_req req;
    struct virtio_pmem_resp resp;
} VirtIODeviceRequest;

static int worker_cb(void *opaque)
{
    VirtIODeviceRequest *req_data = opaque;
    int err = 0;

    /* flush raw backing image */
    err = fsync(req_data->fd);
    trace_virtio_pmem_flush_done(err);
    if (err != 0) {
        err = VIRTIO_PMEM_RESP_TYPE_EIO;
    }

    virtio_stl_p(req_data->vdev, &req_data->resp.ret, err);

    return 0;
}

static void done_cb(void *opaque, int ret)
{
    VirtIODeviceRequest *req_data = opaque;
    VirtIOPMEM *pmem = req_data->pmem;
    int len = iov_from_buf(req_data->elem.in_sg, req_data->elem.in_num, 0,
                              &req_data->resp, sizeof(struct virtio_pmem_resp));

    /* Callbacks are serialized, so no need to use atomic ops. */
    virtqueue_push(pmem->rq_vq, &req_data->elem, len);
    virtio_notify((VirtIODevice *)pmem, pmem->rq_vq);
    trace_virtio_pmem_response();
    g_free(req_data);

    pmem->inflight--;
    if (!pmem->inflight) {
        aio_wait_kick();
    }
}

/*
 * A discard is done in the virtqueue handler and not in a worker like a
 * flush, as other users of ram_block_discard_range() do.  The region is
 * not migrated (the backing file is the state), so there is nothing to
 * tell migration about.
 */
static uint32_t virtio_pmem_discard(VirtIOPMEM *pmem, VirtQueueElement *elem)
{
    struct virtio_pmem_discard_extent extents[VIRTIO_PMEM_MAX_DISCARD_EXTENTS];
    VirtIODevice *vdev = VIRTIO_DEVICE(pmem);
    MemoryRegion *mr = &pmem->memdev->mr;
    uint64_t size = memory_region_size(mr);
    uint64_t gran = pmem->discard_granularity;
    struct virtio_pmem_discard_req hdr;
    uint16_t count;
    size_t len;
    int i;

    if (!virtio_vdev_has_feature(vdev, VIRTIO_PMEM_F_DISCARD)) {
        return VIRTIO_PMEM_RESP_TYPE_ENOTSUP;
    }

    len = iov_to_buf(elem->out_sg, elem->out_num, 0, &hdr, sizeof(hdr));
    if (len != sizeof(hdr) || virtio_lduw_p(vdev, &hdr.flags)) {
        return VIRTIO_PMEM_RESP_TYPE_EINVAL;
    }
    count = virtio_lduw_p(vdev, &hdr.count);
    if (!count || count > VIRTIO_PMEM_MAX_DISCARD_EXTENTS) {
        return VIRTIO_PMEM_RESP_TYPE_EINVAL;
    }
    len = iov_to_buf(elem->out_sg, elem->out_num, sizeof(hdr), extents,
                     count * sizeof(extents[0]));
    if (len != count * sizeof(extents[0])) {
        return VIRTIO_PMEM_RESP_TYPE_EINVAL;
    }

    /* Check every extent before releasing any of them. */
    for (i = 0; i < count; i++) {
        uint64_t offset = virtio_ldq_p(vdev, &extents[i].offset);
        uint64_t length = virtio_ldq_p(vdev, &extents[i].len);

        if (!length || !QEMU_IS_ALIGNED(offset | length, gran) ||
            offset > size || length > size - offset) {
            return VIRTIO_PMEM_RESP_TYPE_EINVAL;
        }
    }

    for (i = 0; i < count; i++) {
        uint64_t offset = virtio_ldq_p(vdev, &extents[i].offset);
        uint64_t length = virtio_ldq_p(vdev, &extents[i].len);

        if (ram_block_discard_range(mr->ram_block, offset, length)) {
            return VIRTIO_PMEM_RESP_TYPE_EIO;
        }
    }
    return VIRTIO_PMEM_RESP_TYPE_OK;
}

static void virtio_pmem_flush(VirtIODevice *vdev, VirtQueue *vq)
{
    VirtIODeviceRequest *req_data;
    VirtIOPMEM *pmem = VIRTIO_PMEM(vdev);
    HostMemoryBackend *backend = MEMORY_BACKEND(pmem->memdev);
    uint32_t type = VIRTIO_PMEM_REQ_TYPE_FLUSH;
    uint32_t raw_type;

    trace_virtio_pmem_flush_request();
    req_data = virtqueue_pop(vq, sizeof(VirtIODeviceRequest));
    if (!req_data) {
        return;
    }

    if (req_data->elem.out_num < 1 || req_data->elem.in_num < 1) {
        virtio_error(vdev, "virtio-pmem request not proper");
        virtqueue_detach_element(vq, (VirtQueueElement *)req_data, 0);
        g_free(req_data);
        return;
    }

    /*
     * Only a complete discard header selects the discard path.  Any other
     * request is a flush, as it was before VIRTIO_PMEM_F_DISCARD.
     */
    if (iov_to_buf(req_data->elem.out_sg, req_data->elem.out_num, 0,
                   &raw_type, sizeof(raw_type)) == sizeof(raw_type)) {
        type = virtio_ldl_p(vdev, &raw_type);
    }
    if (type == VIRTIO_PMEM_REQ_TYPE_DISCARD) {
        uint32_t status = virtio_pmem_discard(pmem, &req_data->elem);
        size_t len;

        trace_virtio_pmem_discard(status);
        virtio_stl_p(vdev, &req_data->resp.ret, status);
        len = iov_from_buf(req_data->elem.in_sg, req_data->elem.in_num, 0,
                           &req_data->resp, sizeof(req_data->resp));
        virtqueue_push(vq, &req_data->elem, len);
        virtio_notify(vdev, vq);
        g_free(req_data);
        return;
    }

    req_data->fd   = memory_region_get_fd(&backend->mr);
    req_data->pmem = pmem;
    req_data->vdev = vdev;
    pmem->inflight++;
    thread_pool_submit_aio(worker_cb, req_data, done_cb, req_data);
}

static void virtio_pmem_get_config(VirtIODevice *vdev, uint8_t *config)
{
    VirtIOPMEM *pmem = VIRTIO_PMEM(vdev);
    struct virtio_pmem_config *pmemcfg = (struct virtio_pmem_config *) config;

    virtio_stq_p(vdev, &pmemcfg->start, pmem->start);
    virtio_stq_p(vdev, &pmemcfg->size, memory_region_size(&pmem->memdev->mr));
    if (pmem->discard) {
        virtio_stq_p(vdev, &pmemcfg->discard_granularity,
                     pmem->discard_granularity);
        virtio_stl_p(vdev, &pmemcfg->max_discard_extents,
                     VIRTIO_PMEM_MAX_DISCARD_EXTENTS);
        virtio_stl_p(vdev, &pmemcfg->reserved, 0);
    }
}

static uint64_t virtio_pmem_get_features(VirtIODevice *vdev, uint64_t features,
                                        Error **errp)
{
    VirtIOPMEM *pmem = VIRTIO_PMEM(vdev);

    if (pmem->discard) {
        virtio_add_feature(&features, VIRTIO_PMEM_F_DISCARD);
    }
    return features;
}

/* Check the discard properties and reserve the right to discard RAM. */
static bool virtio_pmem_discard_realize(VirtIOPMEM *pmem, Error **errp)
{
    MemoryRegion *mr = &pmem->memdev->mr;
    RAMBlock *rb = mr->ram_block;
    uint64_t page_size = qemu_ram_pagesize(rb);

    if (!pmem->discard) {
        if (pmem->discard_granularity) {
            error_setg(errp, "'%s' requires '%s'",
                       VIRTIO_PMEM_DISCARD_GRANULARITY_PROP,
                       VIRTIO_PMEM_DISCARD_PROP);
            return false;
        }
        return true;
    }

#ifndef CONFIG_FALLOCATE_PUNCH_HOLE
    error_setg(errp, "'%s' is not supported on this host",
               VIRTIO_PMEM_DISCARD_PROP);
    return false;
#endif
    /*
     * Releasing a range has to change what the guest and every other user
     * of the file sees, which takes a writable, shared file mapping.
     */
    if (memory_region_get_fd(mr) < 0 || !qemu_ram_is_shared(rb)) {
        error_setg(errp, "'%s' requires a shared, file-backed memdev",
                   VIRTIO_PMEM_DISCARD_PROP);
        return false;
    }
    if (memory_region_is_rom(mr) || (rb->flags & RAM_READONLY_FD)) {
        error_setg(errp, "'%s' requires a writable memdev",
                   VIRTIO_PMEM_DISCARD_PROP);
        return false;
    }

    if (!pmem->discard_granularity) {
        pmem->discard_granularity = page_size;
    } else if (!is_power_of_2(pmem->discard_granularity) ||
               pmem->discard_granularity < page_size) {
        error_setg(errp, "'%s' has to be a power of two and at least the page"
                   " size of the memdev (0x%" PRIx64 ")",
                   VIRTIO_PMEM_DISCARD_GRANULARITY_PROP, page_size);
        return false;
    }

    /* The guest decides what is discarded, so nothing may rely on pins. */
    if (ram_block_discard_require(true)) {
        error_setg(errp, "'%s' cannot be used: discarding of RAM is disabled",
                   VIRTIO_PMEM_DISCARD_PROP);
        return false;
    }
    return true;
}

static void virtio_pmem_realize(DeviceState *dev, Error **errp)
{
    VirtIODevice *vdev = VIRTIO_DEVICE(dev);
    VirtIOPMEM *pmem = VIRTIO_PMEM(dev);

    if (!pmem->memdev) {
        error_setg(errp, "virtio-pmem memdev not set");
        return;
    }

    if (host_memory_backend_is_mapped(pmem->memdev)) {
        error_setg(errp, "can't use already busy memdev: %s",
                   object_get_canonical_path_component(OBJECT(pmem->memdev)));
        return;
    }

    if (!virtio_pmem_discard_realize(pmem, errp)) {
        return;
    }

    host_memory_backend_set_mapped(pmem->memdev, true);
    /* The config space only grows when the feature is offered. */
    virtio_init(vdev, VIRTIO_ID_PMEM,
                pmem->discard ? sizeof(struct virtio_pmem_config) :
                offsetof(struct virtio_pmem_config, discard_granularity));
    pmem->rq_vq = virtio_add_queue(vdev, 128, virtio_pmem_flush);
    pmem->inflight = 1;
}

static void virtio_pmem_unrealize(DeviceState *dev)
{
    VirtIODevice *vdev = VIRTIO_DEVICE(dev);
    VirtIOPMEM *pmem = VIRTIO_PMEM(dev);

    /* Release the device's own reference and wait for in-flight flushes */
    pmem->inflight--;
    AIO_WAIT_WHILE(NULL, pmem->inflight > 0);

    host_memory_backend_set_mapped(pmem->memdev, false);
    if (pmem->discard) {
        ram_block_discard_require(false);
    }
    virtio_delete_queue(pmem->rq_vq);
    virtio_cleanup(vdev);
}

static void virtio_pmem_fill_device_info(const VirtIOPMEM *pmem,
                                         VirtioPMEMDeviceInfo *vi)
{
    vi->memaddr = pmem->start;
    vi->size    = memory_region_size(&pmem->memdev->mr);
    vi->memdev  = object_get_canonical_path(OBJECT(pmem->memdev));
}

static MemoryRegion *virtio_pmem_get_memory_region(VirtIOPMEM *pmem,
                                                   Error **errp)
{
    if (!pmem->memdev) {
        error_setg(errp, "'%s' property must be set", VIRTIO_PMEM_MEMDEV_PROP);
        return NULL;
    }

    return &pmem->memdev->mr;
}

static const Property virtio_pmem_properties[] = {
    DEFINE_PROP_UINT64(VIRTIO_PMEM_ADDR_PROP, VirtIOPMEM, start, 0),
    DEFINE_PROP_LINK(VIRTIO_PMEM_MEMDEV_PROP, VirtIOPMEM, memdev,
                     TYPE_MEMORY_BACKEND, HostMemoryBackend *),
    DEFINE_PROP_BOOL(VIRTIO_PMEM_DISCARD_PROP, VirtIOPMEM, discard, false),
    DEFINE_PROP_SIZE(VIRTIO_PMEM_DISCARD_GRANULARITY_PROP, VirtIOPMEM,
                     discard_granularity, 0),
};

static void virtio_pmem_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    VirtioDeviceClass *vdc = VIRTIO_DEVICE_CLASS(klass);
    VirtIOPMEMClass *vpc = VIRTIO_PMEM_CLASS(klass);

    device_class_set_props(dc, virtio_pmem_properties);

    vdc->realize = virtio_pmem_realize;
    vdc->unrealize = virtio_pmem_unrealize;
    vdc->get_config = virtio_pmem_get_config;
    vdc->get_features = virtio_pmem_get_features;

    vpc->fill_device_info = virtio_pmem_fill_device_info;
    vpc->get_memory_region = virtio_pmem_get_memory_region;
    set_bit(DEVICE_CATEGORY_STORAGE, dc->categories);
}

static const TypeInfo virtio_pmem_info = {
    .name          = TYPE_VIRTIO_PMEM,
    .parent        = TYPE_VIRTIO_DEVICE,
    .class_size    = sizeof(VirtIOPMEMClass),
    .class_init    = virtio_pmem_class_init,
    .instance_size = sizeof(VirtIOPMEM),
    .secure        = true,
};

static void virtio_register_types(void)
{
    type_register_static(&virtio_pmem_info);
}

type_init(virtio_register_types)
