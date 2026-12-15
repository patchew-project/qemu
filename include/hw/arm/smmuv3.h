/*
 * Copyright (C) 2014-2016 Broadcom Corporation
 * Copyright (c) 2017 Red Hat, Inc.
 * Written by Prem Mallappa, Eric Auger
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, see <http://www.gnu.org/licenses/>.
 */

#ifndef HW_ARM_SMMUV3_H
#define HW_ARM_SMMUV3_H

#include "hw/arm/smmu-common.h"
#include "qom/object.h"
#include "qapi/qapi-types-misc-arm.h"
#include "qemu/notify.h"

#define TYPE_SMMUV3_IOMMU_MEMORY_REGION "smmuv3-iommu-memory-region"

typedef struct SMMUQueue {
     uint64_t base; /* base register */
     uint32_t prod;
     uint32_t cons;
     uint8_t entry_size;
     uint8_t log2size;
} SMMUQueue;

typedef struct SMMUv3RegBank {
    uint32_t features;
    uint8_t sid_split;

    uint32_t idr[6];
    uint32_t cr[3];
    uint32_t cr0ack;
    uint32_t gbpa;
    uint32_t irq_ctrl;
    uint32_t gerror;
    uint32_t gerrorn;
    uint64_t gerror_irq_cfg0;
    uint32_t gerror_irq_cfg1;
    uint32_t gerror_irq_cfg2;
    uint64_t strtab_base;
    uint32_t strtab_base_cfg;
    uint64_t eventq_irq_cfg0;
    uint32_t eventq_irq_cfg1;
    uint32_t eventq_irq_cfg2;

    SMMUQueue eventq, cmdq;
} SMMUv3RegBank;

typedef enum {
    SMMU_IRQ_EVTQ,
    SMMU_IRQ_PRIQ,
    SMMU_IRQ_CMD_SYNC,
    SMMU_IRQ_GERROR,
    SMMU_IRQ_NUM_NS,
    SMMU_IRQ_S_EVTQ = SMMU_IRQ_NUM_NS,
    SMMU_IRQ_S_CMD_SYNC,
    SMMU_IRQ_S_GERROR,
    SMMU_IRQ_NUM,
} SMMUIrq;

struct SMMUv3State {
    SMMUState     smmu_state;

    uint8_t sid_size;
    uint32_t iidr;
    uint32_t aidr;
    uint32_t statusr;

    SMMUv3RegBank bank[SMMU_SEC_SID_NUM];

    qemu_irq     irq[SMMU_IRQ_NUM];
    QemuMutex mutex;
    char *stage;
    uint8_t identifier;

    /* SMMU has HW accelerator support for nested S1 + s2 */
    bool accel;
    struct SMMUv3AccelState *s_accel;
    uint64_t msi_gpa;
    Error *migration_blocker;
    OnOffAuto ril;
    OnOffAuto ats;
    OasMode oas;
    SsidSizeMode ssidsize;
    OnOffAuto secure_impl;

    /* SMMU CMDQV extension */
    OnOffAuto cmdqv;

    Notifier machine_done;
};

struct SMMUv3Class {
    /*< private >*/
    SMMUBaseClass smmu_base_class;
    /*< public >*/

    DeviceRealize parent_realize;
    ResettablePhases parent_phases;
};

bool smmuv3_ats_enabled(struct SMMUv3State *s);
int smmuv3_get_num_irqs(struct SMMUv3State *s);

#define TYPE_ARM_SMMUV3   "arm-smmuv3"
OBJECT_DECLARE_TYPE(SMMUv3State, SMMUv3Class, ARM_SMMUV3)

#define STAGE1_SUPPORTED(s) \
    FIELD_EX32((s)->bank[SMMU_SEC_SID_NS].idr[0], IDR0, S1P)
#define STAGE2_SUPPORTED(s, sec_sid) \
    (smmu_sec_sid_is_secure(sec_sid) ? \
     FIELD_EX32((s)->bank[SMMU_SEC_SID_S].idr[1], S_IDR1, SEL2) : \
     FIELD_EX32((s)->bank[SMMU_SEC_SID_NS].idr[0], IDR0, S2P))

static inline SMMUv3RegBank *smmuv3_bank(SMMUv3State *s, SMMUSecSID sec_sid)
{
    g_assert(sec_sid < SMMU_SEC_SID_NUM);
    return &s->bank[sec_sid];
}

#endif
