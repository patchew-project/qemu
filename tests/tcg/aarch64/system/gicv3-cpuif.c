/*
 * GICv3 CPU interface tests
 *
 * Acknowledge an interrupt with the binary point set to its maximum, on
 * the physical CPU interface at EL2 and on the virtual one at EL1, and
 * check that ICC_RPR_EL1 reads the interrupt's priority. On the virtual
 * CPU interface, also check that the EOI deactivates the interrupt in
 * the list register.
 *
 * Copyright (c) 2026 Google LLC
 * Author: Fuad Tabba <fuad.tabba@linux.dev>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <minilib.h>

/* from Linux's include/linux/stringify.h */
#define __stringify_1(x...) #x
#define __stringify(x...)   __stringify_1(x)

#define read_sysreg(r) ({                                           \
            uint64_t __val;                                         \
            asm volatile("mrs %0, " __stringify(r) : "=r" (__val)); \
            __val;                                                  \
})

#define write_sysreg(r, v) do {                     \
        uint64_t __val = (uint64_t)(v);             \
        asm volatile("msr " __stringify(r) ", %x0"  \
                 : : "rZ" (__val));                 \
} while (0)

/* virt machine, GICv3 */
#define GICD_BASE           0x08000000UL
#define GICR_SGI_BASE       0x080b0000UL
#define GICD_CTLR           0x000
#define GICD_CTLR_ENGRP1NS  (1U << 1)
#define GICD_CTLR_ARE_NS    (1U << 4)
#define GICR_IGROUPR0       0x080
#define GICR_ISENABLER0     0x100
#define GICR_IPRIORITYR     0x400

#define HCR_FMO             (1UL << 3)
#define HCR_IMO             (1UL << 4)
#define HCR_RW              (1UL << 31)
#define ICC_SRE_SRE         (1UL << 0)
#define ICC_SRE_ENABLE      (1UL << 3)
#define ICH_HCR_EN          (1UL << 0)
#define ICH_VMCR_VENG1      (1UL << 1)
#define ICH_VMCR_VBPR1(x)   ((uint64_t)(x) << 18)
#define ICH_VMCR_VPMR(x)    ((uint64_t)(x) << 24)
#define ICH_LR_PRIORITY(x)  ((uint64_t)(x) << 48)
#define ICH_LR_GROUP        (1UL << 60)
#define ICH_LR_PENDING      (1UL << 62)
#define ICH_LR_STATE        (3UL << 62)
#define ESR_EC_HVC64        0x16

#define TEST_SGI            0
#define TEST_VINTID         32
/* A multiple of 16: a GIC must implement the top 4 priority bits */
#define TEST_PRIO           0x70
#define MAX_BPR             7
#define IDLE_PRIO           0xff

struct ack_eoi {
    uint64_t intid;         /* ICC_IAR1_EL1 */
    uint64_t rpr_active;    /* ICC_RPR_EL1 after the acknowledge */
    uint64_t rpr_idle;      /* ICC_RPR_EL1 after the EOI */
};

#define ACK_EOI                         \
    "mrs     x1, icc_iar1_el1\n"        \
    "isb\n"                             \
    "mrs     x2, icc_rpr_el1\n"         \
    "msr     icc_eoir1_el1, x1\n"       \
    "isb\n"                             \
    "mrs     x3, icc_rpr_el1\n"

static void ack_eoi_el2(struct ack_eoi *res)
{
    register uint64_t intid asm("x1");
    register uint64_t rpr_active asm("x2");
    register uint64_t rpr_idle asm("x3");

    asm volatile(ACK_EOI
                 : "=r" (intid), "=r" (rpr_active), "=r" (rpr_idle));

    res->intid = intid;
    res->rpr_active = rpr_active;
    res->rpr_idle = rpr_idle;
}

/* Runs ACK_EOI at EL1 and returns the ESR_EL2 of the exception back to EL2 */
static uint64_t __attribute__((noinline)) ack_eoi_el1(struct ack_eoi *res)
{
    register uint64_t intid asm("x1");
    register uint64_t rpr_active asm("x2");
    register uint64_t rpr_idle asm("x3");
    uint64_t esr;

    asm volatile("adr     x9, 1f\n"
                 "msr     elr_el2, x9\n"
                 "mov     x9, #0x3c5\n"         /* EL1h, DAIF masked */
                 "msr     spsr_el2, x9\n"
                 "isb\n"
                 "eret\n"
                 "1:\n"
                 ACK_EOI
                 "hvc     #0\n"
                 "el1_return:\n"
                 "mrs     %3, esr_el2\n"
                 : "=r" (intid), "=r" (rpr_active), "=r" (rpr_idle),
                   "=r" (esr)
                 : : "x9", "cc", "memory");

    res->intid = intid;
    res->rpr_active = rpr_active;
    res->rpr_idle = rpr_idle;
    return esr;
}

/* Every exception taken to EL2 resumes ack_eoi_el1() */
asm(
"    .text\n"
"    .balign 2048\n"
"el2_vectors:\n"
"    .rept   16\n"
"    b       el1_return\n"
"    .balign 128\n"
"    .endr\n"
);

static inline void mmio_write32(uintptr_t addr, uint32_t val)
{
    /* GIC registers: MMIO, MMU off at EL2 */
    *(volatile uint32_t *)addr = val;
}

static inline void mmio_write8(uintptr_t addr, uint8_t val)
{
    /* GICR_IPRIORITYR<n> is byte-accessible */
    *(volatile uint8_t *)addr = val;
}

/*
 * The running priority is the group priority of the active interrupt
 * for the minimum binary point, whatever the binary point was when the
 * interrupt was acknowledged.
 */
static int check_rpr(const char *name, const struct ack_eoi *res,
                     uint64_t intid)
{
    ml_printf("%s: INTID=%ld RPR=%lx, after EOI RPR=%lx\n", name,
              res->intid, res->rpr_active, res->rpr_idle);

    if (res->intid != intid) {
        ml_printf("FAIL: %s: acknowledged INTID %ld, expected %ld\n", name,
                  res->intid, intid);
        return 1;
    }
    if (res->rpr_active != TEST_PRIO) {
        ml_printf("FAIL: %s: running priority %lx, expected %x\n", name,
                  res->rpr_active, TEST_PRIO);
        return 1;
    }
    if (res->rpr_idle != IDLE_PRIO) {
        ml_printf("FAIL: %s: EOI didn't drop the priority\n", name);
        return 1;
    }
    return 0;
}

static int test_physical(void)
{
    struct ack_eoi res;

    mmio_write32(GICD_BASE + GICD_CTLR, GICD_CTLR_ARE_NS | GICD_CTLR_ENGRP1NS);
    mmio_write32(GICR_SGI_BASE + GICR_IGROUPR0, 1U << TEST_SGI);
    mmio_write8(GICR_SGI_BASE + GICR_IPRIORITYR + TEST_SGI, TEST_PRIO);
    mmio_write32(GICR_SGI_BASE + GICR_ISENABLER0, 1U << TEST_SGI);

    write_sysreg(icc_pmr_el1, IDLE_PRIO);
    write_sysreg(icc_bpr1_el1, MAX_BPR);
    write_sysreg(icc_igrpen1_el1, 1);
    /* TEST_SGI to this CPU: Aff3.Aff2.Aff1 are 0, target list bit 0 */
    write_sysreg(icc_sgi1r_el1, ((uint64_t)TEST_SGI << 24) | 1);
    asm volatile("isb");

    ack_eoi_el2(&res);

    return check_rpr("physical", &res, TEST_SGI);
}

static int test_virtual(void)
{
    struct ack_eoi res;
    uint64_t vectors, esr, lr;

    asm("adrp %0, el2_vectors\n"
        "add %0, %0, :lo12:el2_vectors" : "=r" (vectors));
    write_sysreg(vbar_el2, vectors);
    write_sysreg(hcr_el2, read_sysreg(hcr_el2) | HCR_RW | HCR_IMO | HCR_FMO);
    write_sysreg(ich_vmcr_el2, ICH_VMCR_VPMR(IDLE_PRIO) |
                               ICH_VMCR_VBPR1(MAX_BPR) | ICH_VMCR_VENG1);
    write_sysreg(ich_lr0_el2, ICH_LR_PENDING | ICH_LR_GROUP |
                              ICH_LR_PRIORITY(TEST_PRIO) | TEST_VINTID);
    write_sysreg(ich_hcr_el2, ICH_HCR_EN);
    asm volatile("isb");

    esr = ack_eoi_el1(&res);
    if ((esr >> 26) != ESR_EC_HVC64) {
        ml_printf("FAIL: virtual: unexpected exception, ESR_EL2=%lx\n", esr);
        return 1;
    }
    if (check_rpr("virtual", &res, TEST_VINTID)) {
        return 1;
    }

    lr = read_sysreg(ich_lr0_el2);
    if (lr & ICH_LR_STATE) {
        ml_printf("FAIL: virtual: EOI didn't deactivate, ICH_LR0_EL2=%lx\n",
                  lr);
        return 1;
    }
    return 0;
}

int main(void)
{
    int ret;

    ml_printf("GICv3 CPU interface test\n");

    write_sysreg(icc_sre_el2, read_sysreg(icc_sre_el2) |
                              ICC_SRE_SRE | ICC_SRE_ENABLE);
    asm volatile("isb");

    ret = test_physical();
    ret |= test_virtual();

    return ret;
}
