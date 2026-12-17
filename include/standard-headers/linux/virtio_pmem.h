/* SPDX-License-Identifier: (GPL-2.0 WITH Linux-syscall-note) OR BSD-3-Clause */
/*
 * Definitions for virtio-pmem devices.
 *
 * Copyright (C) 2019 Red Hat, Inc.
 *
 * Author(s): Pankaj Gupta <pagupta@redhat.com>
 */

#ifndef _LINUX_VIRTIO_PMEM_H
#define _LINUX_VIRTIO_PMEM_H

#include "standard-headers/linux/types.h"
#include "standard-headers/linux/virtio_ids.h"
#include "standard-headers/linux/virtio_config.h"

/* Feature bits */
/* guest physical address range will be indicated as shared memory region 0 */
#define VIRTIO_PMEM_F_SHMEM_REGION 0
/*
 * Device supports VIRTIO_PMEM_REQ_TYPE_DISCARD: the guest can ask the host
 * to release the backing store of ranges of the pmem region.
 */
#define VIRTIO_PMEM_F_DISCARD 1

/* shmid of the shared memory region corresponding to the pmem */
#define VIRTIO_PMEM_SHMEM_REGION_ID 0

struct virtio_pmem_config {
	uint64_t start;
	uint64_t size;
	/*
	 * Only present when VIRTIO_PMEM_F_DISCARD is offered:
	 * @discard_granularity: power-of-2 byte alignment (>= PAGE_SIZE) for
	 *   discard extent offsets and lengths.
	 * @max_discard_extents: maximum number of extents per discard request,
	 *   1..65535 (virtio_pmem_discard_req.count is 16 bits wide).
	 */
	uint64_t discard_granularity;
	uint32_t max_discard_extents;
	uint32_t reserved;
};

#define VIRTIO_PMEM_REQ_TYPE_FLUSH      0
#define VIRTIO_PMEM_REQ_TYPE_DISCARD    1

/* Host return status (struct virtio_pmem_resp.ret) */
#define VIRTIO_PMEM_RESP_TYPE_OK	0
#define VIRTIO_PMEM_RESP_TYPE_EIO	1
#define VIRTIO_PMEM_RESP_TYPE_EINVAL	2
#define VIRTIO_PMEM_RESP_TYPE_ENOTSUP	3

struct virtio_pmem_resp {
	/* Host return status corresponding to the request */
	uint32_t ret;
};

struct virtio_pmem_req {
	/* command type */
	uint32_t type;
};

struct virtio_pmem_discard_extent {
	/* byte offset relative to the start of the pmem region */
	uint64_t offset;
	/* number of bytes, non-zero */
	uint64_t len;
};

/*
 * VIRTIO_PMEM_REQ_TYPE_DISCARD request.  Offsets and lengths must be
 * multiples of virtio_pmem_config.discard_granularity, and @count must be
 * in 1..virtio_pmem_config.max_discard_extents.  The device validates every
 * extent before releasing any backing store (e.g. fallocate(FALLOC_FL_PUNCH_HOLE)
 * on the host file) and only completes the request once all extents have
 * been released; subsequent guest reads of the ranges return zeroes.
 */
struct virtio_pmem_discard_req {
	/* VIRTIO_PMEM_REQ_TYPE_DISCARD */
	uint32_t type;
	/* reserved, must be zero */
	uint16_t flags;
	/* number of valid entries in @extents */
	uint16_t count;
	struct virtio_pmem_discard_extent extents[];
};

#endif
