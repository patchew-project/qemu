/*
 * Qualcomm QDSP6SS public control registers: the block through which the
 * host that loads a Hexagon DSP hands it the parameters it boots with.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_QCOM_QDSP6SS_PUB_H
#define HW_MISC_QCOM_QDSP6SS_PUB_H

#define TYPE_QCOM_QDSP6SS_PUB "qcom-qdsp6ss-pub"

/* Size of the window of the registers */
#define QCOM_QDSP6SS_PUB_SIZE 0x3000

/*
 * The "version" property is the reset value of VERSION, which differs by SoC.
 * The "boot-params0" and up properties are the BOOT_PARAMS registers.
 */
#define QCOM_QDSP6SS_PUB_NUM_BOOT_PARAMS 6

#endif /* HW_MISC_QCOM_QDSP6SS_PUB_H */
