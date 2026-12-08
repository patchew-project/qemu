/*
 * libqos virtio-can structures
 *
 * Copyright (c) 2026 Francesco Valla <francesco@valla.it>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TESTS_LIBQOS_VIRTIO_CAN_H
#define TESTS_LIBQOS_VIRTIO_CAN_H

#include "qgraph.h"
#include "virtio.h"
#include "virtio-pci.h"

typedef struct QVhostUserCAN QVhostUserCAN;
typedef struct QVhostUserCANPCI QVhostUserCANPCI;
typedef struct QVhostUserCANDevice QVhostUserCANDevice;

struct QVhostUserCAN {
    QVirtioDevice *vdev;
    QVirtQueue **queues;
};

struct QVhostUserCANPCI {
    QVirtioPCIDevice pci_vdev;
    QVhostUserCAN can;
};

struct QVhostUserCANDevice {
    QOSGraphObject obj;
    QVhostUserCAN can;
};

#endif
