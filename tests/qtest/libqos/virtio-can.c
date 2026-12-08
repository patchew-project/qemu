/*
 * virtio-can nodes for testing
 *
 * Copyright (c) Linaro Ltd
 * Copyright (c) 2026 Francesco Valla <francesco@valla.it>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Based on virtio-gpio.c, doing basically the same thing.
 */

#include "qemu/osdep.h"
#include "standard-headers/linux/virtio_config.h"
#include "../libqtest.h"
#include "qemu/module.h"
#include "qgraph.h"
#include "virtio-can.h"

static QGuestAllocator *alloc;

static void virtio_can_cleanup(QVhostUserCAN *can)
{
    QVirtioDevice *vdev = can->vdev;
    int i;

    for (i = 0; i < 3; i++) {
        qvirtqueue_cleanup(vdev->bus, can->queues[i], alloc);
    }
    g_free(can->queues);
}

/*
 * This handles the VirtIO setup from the point of view of the driver
 * frontend and therefore doesn't present any vhost specific features
 * and in fact masks off the re-used bit.
 */
static void virtio_can_setup(QVhostUserCAN *can)
{
    QVirtioDevice *vdev = can->vdev;
    uint64_t features;
    int i;

    features = qvirtio_get_features(vdev);
    features &= ~QVIRTIO_F_BAD_FEATURE;
    qvirtio_set_features(vdev, features);

    can->queues = g_new(QVirtQueue *, 3);
    for (i = 0; i < 3; i++) {
        can->queues[i] = qvirtqueue_setup(vdev, alloc, i);
    }
    qvirtio_set_driver_ok(vdev);
}

static void *qvirtio_can_get_driver(QVhostUserCAN *v_can,
                                     const char *interface)
{
    if (!g_strcmp0(interface, "vhost-user-can")) {
        return v_can;
    }
    if (!g_strcmp0(interface, "virtio")) {
        return v_can->vdev;
    }

    g_assert_not_reached();
}

static void *qvirtio_can_device_get_driver(void *object,
                                            const char *interface)
{
    QVhostUserCANDevice *v_can = object;
    return qvirtio_can_get_driver(&v_can->can, interface);
}

static void qvirtio_can_device_destructor(QOSGraphObject *obj)
{
    QVhostUserCANDevice *can_dev = (QVhostUserCANDevice *) obj;
    virtio_can_cleanup(&can_dev->can);
}

static void qvirtio_can_device_start_hw(QOSGraphObject *obj)
{
    QVhostUserCANDevice *can_dev = (QVhostUserCANDevice *) obj;
    virtio_can_setup(&can_dev->can);
}

static void *virtio_can_device_create(void *virtio_dev,
                                       QGuestAllocator *t_alloc,
                                       void *addr)
{
    QVhostUserCANDevice *virtio_device = g_new0(QVhostUserCANDevice, 1);
    QVhostUserCAN *interface = &virtio_device->can;

    interface->vdev = virtio_dev;
    alloc = t_alloc;

    virtio_device->obj.get_driver = qvirtio_can_device_get_driver;
    virtio_device->obj.start_hw = qvirtio_can_device_start_hw;
    virtio_device->obj.destructor = qvirtio_can_device_destructor;

    return &virtio_device->obj;
}

static void qvirtio_can_pci_destructor(QOSGraphObject *obj)
{
    QVhostUserCANPCI *can_pci = (QVhostUserCANPCI *) obj;
    QOSGraphObject *pci_vobj =  &can_pci->pci_vdev.obj;

    virtio_can_cleanup(&can_pci->can);
    qvirtio_pci_destructor(pci_vobj);
}

static void qvirtio_can_pci_start_hw(QOSGraphObject *obj)
{
    QVhostUserCANPCI *can_pci = (QVhostUserCANPCI *) obj;
    QOSGraphObject *pci_vobj =  &can_pci->pci_vdev.obj;

    qvirtio_pci_start_hw(pci_vobj);
    virtio_can_setup(&can_pci->can);
}

static void *qvirtio_can_pci_get_driver(void *object, const char *interface)
{
    QVhostUserCANPCI *v_can = object;

    if (!g_strcmp0(interface, "pci-device")) {
        return v_can->pci_vdev.pdev;
    }
    return qvirtio_can_get_driver(&v_can->can, interface);
}

static void *virtio_can_pci_create(void *pci_bus, QGuestAllocator *t_alloc,
                                    void *addr)
{
    QVhostUserCANPCI *virtio_pci = g_new0(QVhostUserCANPCI, 1);
    QVhostUserCAN *interface = &virtio_pci->can;
    QOSGraphObject *obj = &virtio_pci->pci_vdev.obj;

    virtio_pci_init(&virtio_pci->pci_vdev, pci_bus, addr);
    interface->vdev = &virtio_pci->pci_vdev.vdev;
    alloc = t_alloc;

    obj->get_driver = qvirtio_can_pci_get_driver;
    obj->start_hw = qvirtio_can_pci_start_hw;
    obj->destructor = qvirtio_can_pci_destructor;

    return obj;
}

static void virtio_can_register_nodes(void)
{
    QPCIAddress addr = {
        .devfn = QPCI_DEVFN(4, 0),
    };

    QOSGraphEdgeOptions edge_opts = { };

    /* vhost-user-can-device */
    edge_opts.extra_device_opts = "id=can0,chardev=chr-vhost-user-test "
        "-global virtio-mmio.force-legacy=false";
    qos_node_create_driver_named("vhost-user-can-device", "vhost-user-can",
                                 virtio_can_device_create);
    qos_node_consumes("vhost-user-can-device", "virtio-bus", &edge_opts);
    qos_node_produces("vhost-user-can-device", "vhost-user-can");

    /* vhost-user-can-pci */
    edge_opts.extra_device_opts =
        "id=can0,addr=04.0,chardev=chr-vhost-user-test";
    add_qpci_address(&edge_opts, &addr);
    qos_node_create_driver("vhost-user-can-pci", virtio_can_pci_create);
    qos_node_consumes("vhost-user-can-pci", "pci-bus", &edge_opts);
    qos_node_produces("vhost-user-can-pci", "vhost-user-can");
}

libqos_init(virtio_can_register_nodes);
