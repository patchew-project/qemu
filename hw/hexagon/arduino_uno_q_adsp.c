/*
 * ADSP of the QRB2210 on the Arduino UNO Q.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/boards.h"
#include "hw/hexagon/hexagon.h"
#include "hw/hexagon/qcom_dsp.h"
#include "target/hexagon/cpu.h"

#include "machine_cfg_arduino_uno_q_adsp.h.inc"

#define TYPE_ARDUINO_UNO_Q_ADSP_MACHINE \
    MACHINE_TYPE_NAME("arduino-uno-q-adsp")

/* TCSR, whose mutexes are the hardware locks */
static const QcomDspTcsr arduino_uno_q_adsp_tcsr = {
    .base = 0x00300000,
    .soc_hw_version = 0x90030100,
    .mutex_owner_bits = 8,
};

/* QDSP6SS CSR, which has the register that rings the host */
#define UNOQ_QDSP6SS_CSR_BASE 0x0a480000UL
#define UNOQ_QDSP6SS_CSR_SIZE 0x00010000UL

static void arduino_uno_q_adsp_init_devices(MachineState *ms)
{
    const QcomDspRegion regions[] = {
        { "qdsp6ss-csr", UNOQ_QDSP6SS_CSR_BASE, UNOQ_QDSP6SS_CSR_SIZE },
    };

    qcom_dsp_add_core_regions(ms);
    qcom_dsp_add_regions(ms, regions, ARRAY_SIZE(regions));
    qcom_dsp_add_tcsr(&arduino_uno_q_adsp_tcsr);
}

static const QcomDspMachineInfo arduino_uno_q_adsp_info = {
    .desc = "Arduino UNO Q ADSP",
    .cpu_type = HEXAGON_CPU_TYPE_NAME("v66"),
    .cpus = 2,
    .rev = v66k_512_rev,
    .cfg = &arduino_uno_q_adsp,
    .kernel_addr = 0x51c00000,
    .init_devices = arduino_uno_q_adsp_init_devices,
};

static const TypeInfo arduino_uno_q_adsp_types[] = {
    {
        .name = TYPE_ARDUINO_UNO_Q_ADSP_MACHINE,
        .parent = TYPE_QCOM_DSP_MACHINE,
        .class_init = qcom_dsp_class_init,
        .class_data = &arduino_uno_q_adsp_info,
    },
};

DEFINE_TYPES(arduino_uno_q_adsp_types)
