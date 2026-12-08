/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Copyright Red Hat, Inc. 2026
 */

#ifndef HW_VIRTIO_GPU_SCANOUT_H
#define HW_VIRTIO_GPU_SCANOUT_H

/* bound the surface allocated for a scanout */
#define VIRTIO_GPU_SCANOUT_MIN_DIM 16
#define VIRTIO_GPU_SCANOUT_MAX_DIM 16384

static inline bool
virtio_gpu_scanout_size_valid(uint32_t width, uint32_t height)
{
    return width >= VIRTIO_GPU_SCANOUT_MIN_DIM &&
           height >= VIRTIO_GPU_SCANOUT_MIN_DIM &&
           width <= VIRTIO_GPU_SCANOUT_MAX_DIM &&
           height <= VIRTIO_GPU_SCANOUT_MAX_DIM;
}

static inline bool
virtio_gpu_scanout_bounds_valid(uint32_t x, uint32_t y,
                                uint32_t width, uint32_t height,
                                uint32_t buffer_width,
                                uint32_t buffer_height)
{
    return virtio_gpu_scanout_size_valid(width, height) &&
           virtio_gpu_scanout_size_valid(buffer_width, buffer_height) &&
           (uint64_t)x + width <= buffer_width &&
           (uint64_t)y + height <= buffer_height;
}

#endif
