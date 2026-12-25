/*
 * Qualcomm DSP subsystem machines: the board layer shared by the SoC models.
 *
 * Each SoC provides a QcomDspMachineInfo describing its subsystem, and the
 * layer supplies what every one of them has in common: the CPUs, a QEMU-only
 * PL011 console, virtio-mmio slots, a generated device tree, and the
 * -bios/-kernel/-initrd boot flow.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_HEXAGON_QCOM_DSP_H
#define HW_HEXAGON_QCOM_DSP_H

#include "hw/hexagon/hexagon.h"
#include "qom/object.h"

#define TYPE_QCOM_DSP_MACHINE MACHINE_TYPE_NAME("qcom-dsp")
OBJECT_DECLARE_TYPE(QcomDspMachineState, QcomDspMachineClass, QCOM_DSP_MACHINE)

/* Number of virtio-mmio transports every machine provides. */
#define QCOM_DSP_VIRTIO_COUNT 8

typedef struct QcomDspMachineInfo {
    const char *desc;
    const char *cpu_type;
    unsigned int cpus;
    Rev_t rev;
    const struct hexagon_machine_config *cfg;
    /* Where the H2 loadlinux of this SoC expects to find the Linux kernel. */
    hwaddr kernel_addr;
    /*
     * What differs between the SoCs that share a machine file, for its
     * init_devices to find in the class of the machine; may be NULL.
     */
    const void *variant;
    /* Add the devices that are specific to this SoC; may be NULL. */
    void (*init_devices)(MachineState *ms);
} QcomDspMachineInfo;

struct QcomDspMachineState {
    HexagonCommonMachineState parent_obj;

    MemoryRegion tcm;
    MemoryRegion l2_ecc;
    int fdt_size;
    hwaddr fdt_addr;
    char *firmware_path;
};

struct QcomDspMachineClass {
    MachineClass parent_class;

    const QcomDspMachineInfo *info;
};

/* Size of the ETM and L2 configuration windows of the core */
#define QCOM_DSP_CORE_REGS_SIZE 0x1000

/* Describes a register window the machine stubs out as unimplemented. */
typedef struct QcomDspRegion {
    const char *name;
    hwaddr base;
    /* Zero means one 4 KiB page. */
    hwaddr size;
} QcomDspRegion;

/*
 * Stub out register windows the guest may probe, named
 * "<machine>.<name>@<base>".
 */
void qcom_dsp_add_regions(MachineState *ms, const QcomDspRegion *regions,
                          unsigned int count);

/* Create the sysbus device @type and map it at @base. */
void qcom_dsp_add_device(const char *type, hwaddr base);

/*
 * A TCSR window at @base, with its SoC version.  The registers are in the
 * default layout unless the offsets, which are never zero, say otherwise, and
 * the owner of a mutex has 16 bits unless @mutex_owner_bits says 8.
 * @smem_targ_info is where the boot code leaves the target info of the shared
 * memory (SMEM), in the first TZ_WONCE registers, or zero if it leaves none.
 */
typedef struct QcomDspTcsr {
    hwaddr base;
    uint32_t soc_hw_version;
    uint32_t mutex_owner_bits;
    uint32_t mutex_base;
    uint32_t soc_hw_version_offset;
    uint32_t tz_wonce_base;
    uint64_t smem_targ_info;
} QcomDspTcsr;

void qcom_dsp_add_tcsr(const QcomDspTcsr *tcsr);

/*
 * The QDSP6SS public registers at @base.  The boot code of the DSP reads
 * from them where its device tree is (BOOT_PARAMS0 and 5), and which chip
 * family and version selects the tree in it (BOOT_PARAMS2 and 3).
 */
typedef struct QcomDspQdsp6ssPub {
    hwaddr base;
    uint32_t version;
    uint32_t devtree_base;
    uint32_t devtree_size;
    uint32_t chip_family_id;
    uint32_t chip_version;
} QcomDspQdsp6ssPub;

void qcom_dsp_add_qdsp6ss_pub(const QcomDspQdsp6ssPub *pub);

/*
 * Stub out the ETM and L2 configuration register windows, which the config
 * table of the machine places.
 */
void qcom_dsp_add_core_regions(MachineState *ms);

/*
 * The window of the random number generator of the SoC that the firmware
 * polls until it reads as non-zero.  It is not modelled: it is RAM in which
 * every word is 1.
 */
#define QCOM_DSP_RNG_EE_BASE 0x010c4000
#define QCOM_DSP_RNG_EE_SIZE 0x1000

void qcom_dsp_add_rng_ee(void);

/*
 * Create a QTimer with its access control block at @base and @frames frames
 * after it.  The interrupt of frame i is the L2VIC line irqs[i], for the
 * first @num_irqs frames.
 */
void qcom_dsp_add_qtimer(MachineState *ms, hwaddr base, unsigned int frames,
                         const int *irqs, unsigned int num_irqs);

/*
 * Stub out @ports consecutive QUP GENI serial engines of @size bytes.  They
 * belong to the SoC @soc rather than to the DSP.
 */
void qcom_soc_add_qup_geni_ports(const char *soc, hwaddr base,
                                 unsigned int ports, hwaddr size);

/* Class init for a machine type whose class_data is a QcomDspMachineInfo. */
void qcom_dsp_class_init(ObjectClass *oc, const void *data);

#endif /* HW_HEXAGON_QCOM_DSP_H */
