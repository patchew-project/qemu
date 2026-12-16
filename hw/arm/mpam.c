/*
 * MPAM emulation
 *
 * Copyright (c) 2023-2026 Huawei
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/log.h"
#include "qemu/timer.h"
#include "qemu/host-utils.h"
#include "qemu/bitops.h"
#include "qemu/units.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/registerfields.h"
#include "hw/core/sysbus.h"
#include "qom/object.h"
#include "hw/arm/mpam.h"

REG64(MPAMF_IDR, 0)
    FIELD(MPAMF_IDR, PARTID_MAX, 0, 16)
    FIELD(MPAMF_IDR, PMG_MAX, 16, 8)
    FIELD(MPAMF_IDR, HAS_CCAP_PART, 24, 1)
    FIELD(MPAMF_IDR, HAS_CPOR_PART, 25, 1)
    FIELD(MPAMF_IDR, HAS_MBW_PART, 26, 1)
    FIELD(MPAMF_IDR, HAS_PRI_PART, 27, 1)
    FIELD(MPAMF_IDR, EXT, 28, 1)
    FIELD(MPAMF_IDR, HAS_IMPL_IDR, 29, 1)
    FIELD(MPAMF_IDR, HAS_MSMON, 30, 1)
    FIELD(MPAMF_IDR, HAS_PARTID_NRW, 31, 1)
    FIELD(MPAMF_IDR, HAS_RIS, 32, 1)
    FIELD(MPAMF_IDR, NO_IMPL_PART, 36, 1)
    FIELD(MPAMF_IDR, NO_IMPL_MSMON, 37, 1)
    FIELD(MPAMF_IDR, HAS_EXTD_ESR, 38, 1)
    FIELD(MPAMF_IDR, HAS_ESR, 39, 1)
    FIELD(MPAMF_IDR, HAS_ERR_MSI, 40, 1)
    FIELD(MPAMF_IDR, SP4, 41, 1)
    FIELD(MPAMF_IDR, HAS_ENDIS, 42, 1)
    FIELD(MPAMF_IDR, HAS_NFU, 43, 1)
    FIELD(MPAMF_IDR, RIS_MAX, 56, 4)

REG32(MPAMF_IIDR, 0x0018)
    FIELD(MPAMF_IIDR, IMPLEMENTER, 0, 12)
    FIELD(MPAMF_IIDR, REVISION, 12, 4)
    FIELD(MPAMF_IIDR, VARIANT, 16, 4)
    FIELD(MPAMF_IIDR, PRODUCT_ID, 20, 12)

REG32(MPAMF_AIDR, 0x0020)
    FIELD(MPAMF_AIDR, ARCH_MINOR_REV, 0, 4)
    FIELD(MPAMF_AIDR, ARCH_MAJOR_REV, 4, 4)

REG32(MPAMF_CPOR_IDR, 0x0030)
    FIELD(MPAMF_CPOR_IDR, CPBM_WD, 0, 16)

REG32(MPAMF_CCAP_IDR, 0x0038)
    FIELD(MPAMF_CCAP_IDR, CMAX_WD, 0, 6)
    FIELD(MPAMF_CCAP_IDR, CASSOC_WD, 8, 5)
    FIELD(MPAMF_CCAP_IDR, HAS_CASSOC, 28, 1)
    FIELD(MPAMF_CCAP_IDR, HAS_CMIN, 29, 1)
    FIELD(MPAMF_CCAP_IDR, NO_CMAX, 30, 1)
    FIELD(MPAMF_CCAP_IDR, HAS_CMAX_SOFTLIM, 31, 1)

REG32(MPAMF_MBW_IDR, 0x0040)
    FIELD(MPAMF_MBW_IDR, BWA_WD, 0, 6)
    FIELD(MPAMF_MBW_IDR, HAS_MIN, 10, 1)
    FIELD(MPAMF_MBW_IDR, HAS_MAX, 11, 1)
    FIELD(MPAMF_MBW_IDR, HAS_PBM, 12, 1)
    FIELD(MPAMF_MBW_IDR, HAS_PROP, 13, 1)
    FIELD(MPAMF_MBW_IDR, WINDWR, 14, 1)
    FIELD(MPAMF_MBW_IDR, BWPBM_WD, 16, 13)

REG32(MPAMF_PRI_IDR, 0x0048)
    FIELD(MPAMF_PRI_IDR, HAS_INTPRI, 0, 1)
    FIELD(MPAMF_PRI_IDR, INTPRI_0_IS_LOW, 1, 1)
    FIELD(MPAMF_PRI_IDR, INTPRI_WD, 4, 6)
    FIELD(MPAMF_PRI_IDR, HAS_DSPRI, 16, 1)
    FIELD(MPAMF_PRI_IDR, DSPRI_0_IS_LOW, 17, 1)
    FIELD(MPAMF_PRI_IDR, DSPRI_WD, 20, 6)

REG32(MPAMF_PARTID_NRW_IDR, 0x0050)
    FIELD(MPAMF_PARTID_NRW_IDR, INTPARTID_MAX, 0, 16)

REG32(MPAMF_MSMON_IDR, 0x0080)
    FIELD(MPAMF_MSMON_IDR, MSMON_CSU, 16, 1)
    FIELD(MPAMF_MSMON_IDR, MSMON_MBWU, 17, 1)
    FIELD(MPAMF_MSMON_IDR, HAS_OFLOW_SR, 28, 1)
    FIELD(MPAMF_MSMON_IDR, HAS_OFLW_MSI, 29, 1)
    FIELD(MPAMF_MSMON_IDR, NO_HW_OFLW_INTR, 30, 1)
    FIELD(MPAMF_MSMON_IDR, HAS_LOCAL_CAPT_EVNT, 31, 1)

REG32(MPAMF_CSUMON_IDR, 0x0088)
    FIELD(MPAMF_CSUMON_IDR, NUM_MON, 0, 16)
    FIELD(MPAMF_CSUMON_IDR, HAS_OFLOW_CAPT, 24, 1)
    FIELD(MPAMF_CSUMON_IDR, HAS_CEVNT_OFLW, 25, 1)
    FIELD(MPAMF_CSUMON_IDR, HAS_OFSR, 26, 1)
    FIELD(MPAMF_CSUMON_IDR, HAS_OFLOW_LNKG, 27, 1)
    FIELD(MPAMF_CSUMON_IDR, HAS_XCL, 29, 1)
    FIELD(MPAMF_CSUMON_IDR, CSU_RO, 30, 1)
    FIELD(MPAMF_CSUMON_IDR, HAS_CAPTURE, 31, 1)

REG32(MPAMF_MBWUMON_IDR, 0x0090)
    FIELD(MPAMF_MBWUMON_IDR, NUM_MON, 0, 16)
    FIELD(MPAMF_MBWUMON_IDR, SCALE, 16, 5)
    FIELD(MPAMF_MBWUMON_IDR, HAS_OFLOW_CAPT, 24, 1)
    FIELD(MPAMF_MBWUMON_IDR, HAS_CEVNT_OFLW, 25, 1)
    FIELD(MPAMF_MBWUMON_IDR, HAS_OFSR, 26, 1)
    FIELD(MPAMF_MBWUMON_IDR, HAS_OFLOW_LNKG, 27, 1)
    FIELD(MPAMF_MBWUMON_IDR, HAS_RWBW, 28, 1)
    FIELD(MPAMF_MBWUMON_IDR, LWD, 29, 1)
    FIELD(MPAMF_MBWUMON_IDR, HAS_LONG, 30, 1)
    FIELD(MPAMF_MBWUMON_IDR, HAS_CAPTURE, 31, 1)

REG32(MSMON_CFG_MON_SEL, 0x0800)
    FIELD(MSMON_CFG_MON_SEL, MON_SEL, 0, 16)
    FIELD(MSMON_CFG_MON_SEL, RIS, 24, 4)

REG32(MSMON_CFG_MBWU_FLT, 0x0820)
    FIELD(MSMON_CFG_MBWU_FLT, PARTID, 0, 16)
    FIELD(MSMON_CFG_MBWU_FLT, PMG, 16, 8)
    FIELD(MSMON_CFG_MBWU_FLT, RWBW, 30, 2)

REG32(MSMON_CFG_MBWU_CTL, 0x0828)
    FIELD(MSMON_CFG_MBWU_CTL, TYPE, 0, 8)
    FIELD(MSMON_CFG_MBWU_CTL, OFLOW_INTR_L, 14, 1)
    FIELD(MSMON_CFG_MBWU_CTL, OFLOW_STATUS_L, 15, 1)
    FIELD(MSMON_CFG_MBWU_CTL, MATCH_PARTID, 16, 1)
    FIELD(MSMON_CFG_MBWU_CTL, MATCH_PMG, 17, 1)
    FIELD(MSMON_CFG_MBWU_CTL, SCLEN, 19, 1)
    FIELD(MSMON_CFG_MBWU_CTL, SUBTYPE, 20, 3)
    FIELD(MSMON_CFG_MBWU_CTL, OFLOW_FRZ, 24, 1)
    FIELD(MSMON_CFG_MBWU_CTL, OFLOW_INTR, 25, 1)
    FIELD(MSMON_CFG_MBWU_CTL, OFLOW_STATUS, 26, 1)
    FIELD(MSMON_CFG_MBWU_CTL, CAPT_RESET, 27, 1)
    FIELD(MSMON_CFG_MBWU_CTL, CAPT_EVNT, 28, 3)
    FIELD(MSMON_CFG_MBWU_CTL, EN, 31, 1)

/* MSMON_CFG_MBWU_CTL.TYPE: read-only monitor type code. */
#define MSMON_MBWU_TYPE 0x42

#define MSMON_CFG_MBWU_CTL_WRITE_MASK ( \
    R_MSMON_CFG_MBWU_CTL_MATCH_PARTID_MASK | \
    R_MSMON_CFG_MBWU_CTL_MATCH_PMG_MASK | \
    R_MSMON_CFG_MBWU_CTL_SCLEN_MASK | \
    R_MSMON_CFG_MBWU_CTL_OFLOW_FRZ_MASK | \
    R_MSMON_CFG_MBWU_CTL_OFLOW_INTR_MASK | \
    R_MSMON_CFG_MBWU_CTL_OFLOW_INTR_L_MASK | \
    R_MSMON_CFG_MBWU_CTL_EN_MASK)

REG32(MSMON_MBWU, 0x0860)           /* 31-bit counter, bit31 NRDY */
REG32(MSMON_MBWU_L, 0x0880)         /* 44-bit (LWD 0) or 63-bit VALUE */

/*
 * MSMON_MBWU.VALUE is bits [30:0]; bit 31 is NRDY.  MSMON_MBWU_L.VALUE
 * is 44 bits when MPAMF_MBWUMON_IDR.LWD == 0 and 63 bits when LWD == 1.
 */
#define MPAM_MBWU_VALUE_BITS 31
#define MPAM_MBWU_L_BITS_LWD0 44
#define MPAM_MBWU_L_BITS_LWD1 63
#define MPAM_MBWU_REG_BITS 32
REG32(MSMON_MBWU_CAPTURE, 0x0868)
REG32(MSMON_MBWU_L_CAPTURE, 0x0890)
REG32(MSMON_CAPT_EVNT, 0x0808)
REG32(MSMON_OFLOW_SR, 0x08f0)
    FIELD(MSMON_OFLOW_SR, RIS_PND, 0, 16)
    FIELD(MSMON_OFLOW_SR, MBWU_OFLOW_PND, 30, 1)
    FIELD(MSMON_OFLOW_SR, CSU_OFLOW_PND, 31, 1)

REG32(MSMON_CFG_CSU_FLT, 0x0810)
    FIELD(MSMON_CFG_CSU_FLT, PARTID, 0, 16)
    FIELD(MSMON_CFG_CSU_FLT, PMG, 16, 8)
    FIELD(MSMON_CFG_CSU_FLT, XCL, 31, 1)

REG32(MSMON_CFG_CSU_CTL, 0x0818)
    FIELD(MSMON_CFG_CSU_CTL, TYPE, 0, 8)
    FIELD(MSMON_CFG_CSU_CTL, MATCH_PARTID, 16, 1)
    FIELD(MSMON_CFG_CSU_CTL, MATCH_PMG, 17, 1)
    FIELD(MSMON_CFG_CSU_CTL, EN, 31, 1)

/* MSMON_CFG_CSU_CTL.TYPE: read-only monitor type code. */
#define MSMON_CSU_TYPE 0x43

/*
 * MSMON_CFG_CSU_FLT.XCL (bit[31]) is RES0 because HAS_XCL is not
 * advertised (IHI 0099 9.7.3); only PARTID and PMG are writable.
 */
#define MSMON_CFG_CSU_FLT_WRITE_MASK ( \
    R_MSMON_CFG_CSU_FLT_PARTID_MASK | \
    R_MSMON_CFG_CSU_FLT_PMG_MASK)

#define MSMON_CFG_CSU_CTL_WRITE_MASK ( \
    R_MSMON_CFG_CSU_CTL_MATCH_PARTID_MASK | \
    R_MSMON_CFG_CSU_CTL_MATCH_PMG_MASK | \
    R_MSMON_CFG_CSU_CTL_EN_MASK)

REG32(MSMON_CSU, 0x0840)             /* 31-bit value, bit31 NRDY */
REG32(MSMON_CSU_CAPTURE, 0x0848)

REG32(MPAMF_ERR_MSI_MPAM, 0x00dc)
REG32(MPAMF_ERR_MSI_ADDR_L, 0x00e0)
REG32(MPAMF_ERR_MSI_ADDR_H, 0x00e4)
REG32(MPAMF_ERR_MSI_DATA, 0x00e8)
REG32(MPAMF_ERR_MSI_ATTR, 0x00ec)

REG32(MPAMF_ECR, 0x00f0)
    FIELD(MPAMF_ECR, INTEN, 0, 1)
#define MPAMF_ECR_WRITE_MASK ( \
    R_MPAMF_ECR_INTEN_MASK)

REG64(MPAMF_ESR, 0x00f8)
    FIELD(MPAMF_ESR, PARTID_MON, 0, 16)
    FIELD(MPAMF_ESR, PMG, 16, 8)
    FIELD(MPAMF_ESR, ERRCODE, 24, 4)
    FIELD(MPAMF_ESR, OVRWR, 31, 1)
    FIELD(MPAMF_ESR, RIS, 32, 4)
#define MPAMF_ESR_WRITE_MASK ( \
    R_MPAMF_ESR_PARTID_MON_MASK | R_MPAMF_ESR_PMG_MASK | \
    R_MPAMF_ESR_ERRCODE_MASK | R_MPAMF_ESR_OVRWR_MASK | \
    R_MPAMF_ESR_RIS_MASK)

/* IHI 0099 Table 7-1: MPAMF_ESR.ERRCODE encodings this model can raise */
#define MPAM_ERRCODE_PARTID_SEL_RANGE    1
#define MPAM_ERRCODE_MSMONCFG_ID_RANGE   3
#define MPAM_ERRCODE_MONITOR_RANGE       5
#define MPAM_ERRCODE_INTPARTID_RANGE     6
#define MPAM_ERRCODE_UNDEF_RIS_PART_SEL  8
#define MPAM_ERRCODE_UNDEF_RIS_MON_SEL  10

REG32(MPAMCFG_PART_SEL, 0x0100)
    FIELD(MPAMCFG_PART_SEL, PARTID_SEL, 0, 16)
    FIELD(MPAMCFG_PART_SEL, INTERNAL, 16, 1)
    FIELD(MPAMCFG_PART_SEL, RIS, 24, 4)
#define MPAMCFG_PART_SEL_WRITE_MASK ( \
    R_MPAMCFG_PART_SEL_PARTID_SEL_MASK | \
    R_MPAMCFG_PART_SEL_INTERNAL_MASK | \
    R_MPAMCFG_PART_SEL_RIS_MASK)

REG32(MPAMCFG_CMAX, 0x0108)
    FIELD(MPAMCFG_CMAX, CMAX, 0, 16)
    FIELD(MPAMCFG_CMAX, SOFTLIM, 31, 1)
#define MPAMCFG_CMAX_WRITE_MASK ( \
    R_MPAMCFG_CMAX_CMAX_MASK | \
    R_MPAMCFG_CMAX_SOFTLIM_MASK)

REG32(MPAMCFG_CMIN, 0x0110)
    FIELD(MPAMCFG_CMIN, CMIN, 0, 16)
#define MPAMCFG_CMIN_WRITE_MASK ( \
    R_MPAMCFG_CMIN_CMIN_MASK)

REG32(MPAMCFG_CASSOC, 0x0118)
    FIELD(MPAMCFG_CASSOC, CASSOC, 0, 16)
#define MPAMCFG_CASSOC_WRITE_MASK ( \
    R_MPAMCFG_CASSOC_CASSOC_MASK)

REG32(MPAMCFG_MBW_MIN, 0x0200)
    FIELD(MPAMCFG_MBW_MIN, MIN, 0, 16)
#define MPAMCFG_MBW_MIN_WRITE_MASK ( \
    R_MPAMCFG_MBW_MIN_MIN_MASK)

REG32(MPAMCFG_MBW_MAX, 0x0208)
    FIELD(MPAMCFG_MBW_MAX, MAX, 0, 16)
    FIELD(MPAMCFG_MBW_MAX, HARDLIM, 31, 1)
#define MPAMCFG_MBW_MAX_WRITE_MASK ( \
    R_MPAMCFG_MBW_MAX_MAX_MASK | \
    R_MPAMCFG_MBW_MAX_HARDLIM_MASK)

REG32(MPAMCFG_MBW_WINWD, 0x0220)
    FIELD(MPAMCFG_MBW_WINWD, US_FRAC, 0, 8)
    FIELD(MPAMCFG_MBW_WINWD, US_INT, 8, 16)
#define MPAMCFG_MBW_WINWD_WRITE_MASK ( \
    R_MPAMCFG_MBW_WINWD_US_FRAC_MASK | \
    R_MPAMCFG_MBW_WINWD_US_INT_MASK)

/*
 * MPAMCFG_EN / MPAMCFG_DIS / MPAMCFG_EN_FLAGS (0x300-0x320) are not
 * implemented: MPAMF_IDR.HAS_ENDIS is never advertised (IHI 0099 9.5),
 * so accesses fall through to the default RAZ/WI handler.
 */

REG32(MPAMCFG_PRI, 0x0400)
    FIELD(MPAMCFG_PRI, INTPRI, 0, 16)
    FIELD(MPAMCFG_PRI, DSPRI, 16, 16)
#define MPAMCFG_PRI_WRITE_MASK ( \
    R_MPAMCFG_PRI_INTPRI_MASK | \
    R_MPAMCFG_PRI_DSPRI_MASK)

REG32(MPAMCFG_MBW_PROP, 0x0500)
    FIELD(MPAMCFG_MBW_PROP, STRIDEM1, 0, 16)
    FIELD(MPAMCFG_MBW_PROP, EN, 31, 1)
#define MPAMCFG_MBW_PROP_WRITE_MASK ( \
    R_MPAMCFG_MBW_PROP_STRIDEM1_MASK | \
    R_MPAMCFG_MBW_PROP_EN_MASK)

REG32(MPAMCFG_INTPARTID, 0x0600)
    FIELD(MPAMCFG_INTPARTID, INTPARTID, 0, 16)
    FIELD(MPAMCFG_INTPARTID, INTERNAL, 16, 1)
#define MPAMCFG_INTPARTID_WRITE_MASK ( \
    R_MPAMCFG_INTPARTID_INTPARTID_MASK | \
    R_MPAMCFG_INTPARTID_INTERNAL_MASK)

REG32(MPAMCFG_CPBM0, 0x1000)

REG32(MPAMCFG_MBW_PBM0, 0x2000)

#define TYPE_MPAM_MSC "mpam-msc"
/*
 * Max number of portions this model exposes for the cache-portion (CPOR)
 * bitmap and the memory-bandwidth-portion (MBW_PBM) bitmap.  IHI 0099
 * dimensions CPBM_WD/BWPBM_WD by these widths (see MPAMF_CPOR/MBW_IDR).
 */
#define MPAM_MBW_PART 4
#define MPAM_CACHE_PART 32
/* Implementer 0 is reserved for software; product ID 'Q'. */
#define MPAM_IIDR_IMPLEMENTER 0

/* 32-bit words in a partition bitmap of 'bits' bits. */
#define MPAM_PBM_WORD_BITS 32
#define MPAM_PBM_WORDS(bits) DIV_ROUND_UP(bits, MPAM_PBM_WORD_BITS)
#define MPAM_CPBM_WORDS MPAM_PBM_WORDS(MPAM_CACHE_PART)
#define MPAM_MBW_PBM_WORDS MPAM_PBM_WORDS(MPAM_MBW_PART)

/*
 * The MBWU counters advance lazily on register access.  Tick them from a
 * virtual timer as well so the overflow interrupt is raised at the
 * bandwidth-implied time even if the guest never reads the counters.
 */
#define MPAM_OFLOW_TICK_NS (NANOSECONDS_PER_SECOND / 1000)

typedef struct MpamfPerNrwId {
    uint32_t cfg_cpbm[MPAM_CPBM_WORDS];
    uint32_t cfg_mbw_pbm[MPAM_MBW_PBM_WORDS];
    uint32_t cfg_pri;
    uint32_t cfg_cmax;
    uint32_t cfg_cmin;
    uint32_t cfg_cassoc;
    uint32_t cfg_mbw_min;
    uint32_t cfg_mbw_max;
    uint32_t cfg_mbw_prop;
} MpamfPerNrwId;

/* State of one MBWU monitor instance (see mpam_mbwu_value()). */
typedef struct MpamMbwuMon {
    uint32_t flt;
    uint32_t ctl;
    uint64_t base;
    int64_t t0;
    uint64_t next_oflow;     /* next 31-bit wrap boundary, in bytes */
    uint64_t next_oflow_l;   /* next long-view wrap boundary, or 0 */
    bool oflow;      /* 32-bit MSMON_MBWU overflow -> CTL.OFLOW_STATUS */
    bool oflow_l;    /* MSMON_MBWU_L overflow -> CTL.OFLOW_STATUS_L */
    /*
     * OFLOW_FRZ latched the count.  IHI 0099 9.7: a write to the count
     * register unfreezes it.  One count backs both MSMON_MBWU and
     * MSMON_MBWU_L here, so a write to either resumes it.
     */
    bool frozen;
} MpamMbwuMon;

/*
 * One CSU monitor instance.  Occupancy is modelled as a snapshot of
 * the cache capacity scaled by the CPBM fraction of the filtered
 * PARTID, so readings track the configured CBM.
 */
typedef struct MpamCsuMon {
    uint32_t flt;
    uint32_t ctl;
} MpamCsuMon;

typedef struct Mpamf {
    uint64_t idr;
    uint32_t iidr;
    uint32_t aidr;
    uint32_t cpor_idr;
    uint32_t ccap_idr;
    uint32_t mbw_idr;
    uint32_t pri_idr;
    uint32_t partid_nrw_idr;
    uint32_t msmon_idr;
    uint32_t csumon_idr;
    uint32_t mbwumon_idr;
    uint32_t err_msi_mpam;
    uint32_t err_msi_addr_l;
    uint32_t err_msi_addr_h;
    uint32_t err_msi_data;
    uint32_t err_msi_attr;
    uint32_t cfg_part_sel;
    uint32_t *cfg_intpartid;

    MpamfPerNrwId *per_nrw_id;

    MpamMbwuMon *mbwu_mons;
    MpamCsuMon *csu_mons;
} Mpamf;

typedef struct MPAMMSCState {
    SysBusDevice parent_obj;

    Mpamf *mpamf;

    uint8_t ris;
    uint16_t part_sel; /* Technically per ris, but in same reg */
    bool internal_part_sel;
    uint32_t mon_sel;
    struct MemoryRegion mr;
    uint32_t num_partid;
    uint32_t num_int_partid;
    uint8_t num_ris;
    uint32_t num_mbwu_mon;
    uint64_t bw_nominal_bps;
    uint32_t num_csu_mon;
    uint64_t csu_capacity;

    /*
     * MPAMF_ECR / MPAMF_ESR are single per-MSC registers (IHI 0099 4.3),
     * independent of the RIS selection.  The 64-bit ESR records the RIS
     * the error was detected against in its top half.
     */
    uint32_t ecr;
    uint64_t esr;

    /*
     * Wired-interrupt GSIVs the board assigned (INTID = SPI + 32).  Zero
     * means "no wired interrupt"; the ACPI MPAM table reports them as-is.
     */
    uint32_t err_gsiv;
    uint32_t oflow_gsiv;

    /*
     * Memory-MSC locator: the NUMA node this instance serves.  UINT16_MAX
     * means unset (single-MSC mode covers every memory node instead).
     */
    uint16_t node;

    /* Wired interrupt outputs: [0] error, [1] overflow (level) */
    qemu_irq err_irq;
    qemu_irq oflow_irq;

    /*
     * Periodically advances the lazy MBWU counters so overflow
     * interrupts are raised even when the guest does not read them.
     */
    QEMUTimer *oflow_timer;
    uint32_t num_mbwu_enabled;
} MPAMMSCState;

DECLARE_INSTANCE_CHECKER(MPAMMSCState, MPAM_MSC_DEVICE, TYPE_MPAM_MSC);

/*
 * Resolve a request PARTID onto the internal PARTID that holds its
 * configuration.  Without narrowing, both are the same.
 */
static uint32_t mpam_partid_to_intpartid(MPAMMSCState *s, Mpamf *mf,
                                         uint32_t partid)
{
    if (!FIELD_EX32(mf->idr, MPAMF_IDR, HAS_PARTID_NRW)) {
        return partid;
    }
    return mf->cfg_intpartid[partid % s->num_partid] % s->num_int_partid;
}

/*
 * The selector can address request or internal PARTIDs directly; the
 * internal form bypasses the narrowing table.
 */
static uint32_t mpam_get_nrw_id(MPAMMSCState *s)
{
    Mpamf *mpamf = &s->mpamf[s->ris];

    if (s->internal_part_sel) {
        return s->part_sel % s->num_int_partid;
    }
    return mpam_partid_to_intpartid(s, mpamf, s->part_sel);
}

/*
 * IHI 0099 8.2: the MPAM error interrupt is level-sensitive; it is active
 * while MPAMF_ESR.ERRCODE is non-zero and MPAMF_ECR.INTEN is set, and is
 * deactivated by software writing ERRCODE to zero.
 */
static void mpam_msc_update_err_irq(MPAMMSCState *s)
{
    bool int_en = FIELD_EX32(s->ecr, MPAMF_ECR, INTEN);
    bool active = FIELD_EX64(s->esr, MPAMF_ESR, ERRCODE) != 0;

    qemu_set_irq(s->err_irq, int_en && active);
}

/*
 * Record an error in MPAMF_ESR and raise the error interrupt if enabled.
 * PARTID_MON also carries a selector value (e.g. MON_SEL) for the errors
 * where Table 7-1 lists "MON_SEL and RIS" as the fields in effect.
 */
static void mpam_msc_inject_error(MPAMMSCState *s, uint32_t errcode,
                                  uint16_t partid_mon, uint8_t pmg,
                                  uint8_t ris)
{
    uint64_t esr = 0;

    if (FIELD_EX64(s->esr, MPAMF_ESR, ERRCODE)) {
        esr = FIELD_DP64(esr, MPAMF_ESR, OVRWR, 1);
    }
    esr = FIELD_DP64(esr, MPAMF_ESR, PARTID_MON, partid_mon);
    esr = FIELD_DP64(esr, MPAMF_ESR, PMG, pmg);
    esr = FIELD_DP64(esr, MPAMF_ESR, ERRCODE, errcode);
    esr = FIELD_DP64(esr, MPAMF_ESR, RIS, ris);
    s->esr = esr;

    qemu_log_mask(LOG_GUEST_ERROR,
                  "MPAM: error 0x%x partid/mon %u pmg %u ris %u\n",
                  errcode, partid_mon, pmg, ris);
    mpam_msc_update_err_irq(s);
}

/*
 * IHI 0099 8.3: the overflow interrupt is signalled while any monitor has
 * latched OFLOW_STATUS with OFLOW_INTR set; clearing OFLOW_STATUS of all
 * overflowed monitors (W1C) deasserts it.
 */
static void mpam_msc_update_oflow_irq(MPAMMSCState *s)
{
    bool active = false;

    for (int i = 0; i < s->num_ris && !active; i++) {
        for (int m = 0; m < s->num_mbwu_mon; m++) {
            MpamMbwuMon *mon = &s->mpamf[i].mbwu_mons[m];

            if ((mon->oflow &&
                 FIELD_EX32(mon->ctl, MSMON_CFG_MBWU_CTL, OFLOW_INTR)) ||
                (mon->oflow_l &&
                 FIELD_EX32(mon->ctl, MSMON_CFG_MBWU_CTL, OFLOW_INTR_L))) {
                active = true;
                break;
            }
        }
    }
    qemu_set_irq(s->oflow_irq, active);
}

static Mpamf *mpam_mon_ris(MPAMMSCState *s)
{
    unsigned ris = FIELD_EX32(s->mon_sel, MSMON_CFG_MON_SEL, RIS);

    if (ris >= s->num_ris) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "MPAM: MON_SEL RIS %d out of range (num-ris %d)\n",
                      ris, s->num_ris);
        ris = 0;
    }
    return &s->mpamf[ris];
}

static MpamMbwuMon *mpam_mbwu_mon(MPAMMSCState *s, Mpamf *mf)
{
    unsigned mon = FIELD_EX32(s->mon_sel, MSMON_CFG_MON_SEL, MON_SEL);

    if (mon >= s->num_mbwu_mon) {
        unsigned ris = FIELD_EX32(s->mon_sel, MSMON_CFG_MON_SEL, RIS);

        qemu_log_mask(LOG_GUEST_ERROR,
                      "MPAM: MON_SEL %d out of range (num-mbwu-mon %d)\n",
                      mon, s->num_mbwu_mon);
        mpam_msc_inject_error(s, MPAM_ERRCODE_MONITOR_RANGE, mon, 0, ris);
        mon = 0;
    }
    return &mf->mbwu_mons[mon];
}

/* Return the MBWU monitor selected by MSMON_CFG_MON_SEL. */
static MpamMbwuMon *mpam_sel_mbwu_mon(MPAMMSCState *s)
{
    return mpam_mbwu_mon(s, mpam_mon_ris(s));
}

static unsigned mpam_mbwu_l_bits(Mpamf *mf)
{
    return FIELD_EX32(mf->mbwumon_idr, MPAMF_MBWUMON_IDR, LWD) ?
           MPAM_MBWU_L_BITS_LWD1 : MPAM_MBWU_L_BITS_LWD0;
}

/* Return the next wrap boundary above v, or UINT64_MAX if none fits. */
static uint64_t mpam_mbwu_next_wrap(uint64_t v, unsigned bits)
{
    uint64_t next;

    if (bits >= MPAM_MBWU_L_BITS_LWD1) {
        /*
         * After 2^63 the next boundary is 2^64, which uint64_t cannot
         * represent; saturate so the status is not re-latched.
         */
        return UINT64_MAX;
    }
    next = (v >> bits) + 1;
    if (next > (UINT64_MAX >> bits)) {
        return UINT64_MAX;
    }
    return next << bits;
}

/*
 * Fraction of full bandwidth for one PARTID.  Only features the MSC
 * advertises are used: PBM grants bandwidth, MBW_MAX caps it when
 * HARDLIM is set, and the more restrictive wins.  With neither
 * implemented the PARTID gets full bandwidth.
 */
static void mpam_mbw_fraction(Mpamf *mf, MpamfPerNrwId *cfg,
                              uint64_t *num, uint64_t *den)
{
    uint32_t max = cfg->cfg_mbw_max & R_MPAMCFG_MBW_MAX_MAX_MASK;

    *num = *den = UINT16_MAX;

    if (FIELD_EX32(mf->mbw_idr, MPAMF_MBW_IDR, HAS_PBM)) {
        *num = ctpop32(cfg->cfg_mbw_pbm[0] & MAKE_64BIT_MASK(0, MPAM_MBW_PART));
        *den = MPAM_MBW_PART;
    }

    if (FIELD_EX32(mf->mbw_idr, MPAMF_MBW_IDR, HAS_MAX) &&
        FIELD_EX32(cfg->cfg_mbw_max, MPAMCFG_MBW_MAX, HARDLIM) &&
        max * *den < *num * UINT16_MAX) {
        *num = max;
        *den = UINT16_MAX;
    }
}

/* Latch OFLOW at the next wrap boundary; clearing it waits for the next. */
static void mpam_mbwu_latch_oflow(MpamMbwuMon *m, uint64_t v,
                                  uint64_t *next, bool *oflow, unsigned bits)
{
    if (!*next) {
        *next = BIT_ULL(bits);
    }
    if (*next != UINT64_MAX && v >= *next) {
        *oflow = true;
        *next = mpam_mbwu_next_wrap(v, bits);
        if (FIELD_EX32(m->ctl, MSMON_CFG_MBWU_CTL, OFLOW_FRZ)) {
            m->frozen = true;
        }
    }
}

/*
 * Lazily advance the monitor's counter on register access, which keeps
 * it deterministic under TCG.  While enabled it accumulates the nominal
 * bandwidth scaled by the MBW_MAX fraction of the PARTID the filter
 * selects, so monitor readings track the configured bandwidth control.
 */
static uint64_t mpam_mbwu_value(MPAMMSCState *s, Mpamf *mf, MpamMbwuMon *m)
{
    uint64_t v = m->base;
    unsigned lwd_bits;
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    int64_t delta = now - m->t0;

    if (FIELD_EX32(m->ctl, MSMON_CFG_MBWU_CTL, EN) && delta > 0) {
        uint64_t rate_mbs;

        if (m->frozen) {
            /* OFLOW_FRZ froze the count; a write unfreezes it. */
            m->t0 = now;
            return m->base;
        }
        /*
         * Scale the configured bandwidth by the partition fraction.
         * Use decimal MB/s: muldiv64() takes a 32-bit multiplier and
         * the nominal bandwidth in bytes/s (10 GB/s by default) does
         * not fit.  Factoring 10^9 as 10^6 * 10^3, the /1000 below
         * turns ns * MB/s into bytes.
         */
        rate_mbs = s->bw_nominal_bps / 1000000;

        if (FIELD_EX32(m->ctl, MSMON_CFG_MBWU_CTL, MATCH_PARTID)) {
            uint32_t partid = FIELD_EX32(m->flt, MSMON_CFG_MBWU_FLT, PARTID);
            MPAMMSCState *cs = s;
            Mpamf *cmf = mf;
            MpamfPerNrwId *cfg;
            uint64_t frac_num, frac_den;
            uint32_t nrw;

            nrw = mpam_partid_to_intpartid(cs, cmf, partid);
            cfg = &cmf->per_nrw_id[nrw];

            mpam_mbw_fraction(mf, cfg, &frac_num, &frac_den);
            rate_mbs = muldiv64(rate_mbs, frac_num, frac_den);
        }

        /* rate_mbs is MB/s and delta is ns: ns * MB/s / 1000 = bytes. */
        v += muldiv64(delta, rate_mbs, 1000);
        /*
         * VALUE is bits [30:0]; the long view is 44 or 63 bits per LWD.
         * Each latches its own OFLOW_STATUS at the next wrap boundary.
         */
        mpam_mbwu_latch_oflow(m, v, &m->next_oflow, &m->oflow,
                              MPAM_MBWU_VALUE_BITS);
        lwd_bits = mpam_mbwu_l_bits(mf);
        mpam_mbwu_latch_oflow(m, v, &m->next_oflow_l, &m->oflow_l, lwd_bits);
        mpam_msc_update_oflow_irq(s);
    }
    m->base = v;
    m->t0 = now;

    return v;
}

static void mpam_msc_oflow_tick(void *opaque)
{
    MPAMMSCState *s = opaque;

    for (int r = 0; r < s->num_ris; r++) {
        Mpamf *mf = &s->mpamf[r];

        for (int m = 0; m < s->num_mbwu_mon; m++) {
            MpamMbwuMon *mon = &mf->mbwu_mons[m];

            if (FIELD_EX32(mon->ctl, MSMON_CFG_MBWU_CTL, EN)) {
                mpam_mbwu_value(s, mf, mon);
            }
        }
    }
    timer_mod(s->oflow_timer,
              qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + MPAM_OFLOW_TICK_NS);
}

static MpamCsuMon *mpam_csu_mon(MPAMMSCState *s, Mpamf *mf)
{
    unsigned mon = FIELD_EX32(s->mon_sel, MSMON_CFG_MON_SEL, MON_SEL);

    if (mon >= s->num_csu_mon) {
        unsigned ris = FIELD_EX32(s->mon_sel, MSMON_CFG_MON_SEL, RIS);

        qemu_log_mask(LOG_GUEST_ERROR,
                      "MPAM: MON_SEL %d out of range (num-csu-mon %d)\n",
                      mon, s->num_csu_mon);
        mpam_msc_inject_error(s, MPAM_ERRCODE_MONITOR_RANGE, mon, 0, ris);
        mon = 0;
    }
    return &mf->csu_mons[mon];
}

/*
 * Snapshot occupancy: the cache capacity scaled by the fraction of CPBM
 * portions the filtered PARTID is allowed to occupy.
 */
static uint32_t mpam_csu_value(MPAMMSCState *s, Mpamf *mf, MpamCsuMon *m)
{
    if (FIELD_EX32(m->ctl, MSMON_CFG_CSU_CTL, EN) &&
        FIELD_EX32(m->ctl, MSMON_CFG_CSU_CTL, MATCH_PARTID)) {
        uint32_t partid = FIELD_EX32(m->flt, MSMON_CFG_CSU_FLT, PARTID);
        uint32_t nrw = mpam_partid_to_intpartid(s, mf, partid);
        uint32_t cpbm = mf->per_nrw_id[nrw].cfg_cpbm[0];

        return muldiv64(s->csu_capacity, ctpop32(cpbm), MPAM_CACHE_PART);
    }
    return 0;
}

typedef struct MPAMMSCMemState {
    MPAMMSCState parent;
} MPAMMSCMemState;

typedef struct MPAMMSCCacheState {
    MPAMMSCState parent;
    uint8_t cache_level;
    uint8_t cache_type;
    uint16_t cpu;
} MPAMMSCCacheState;

/*
 * IHI 0099 9.4: a width-reported fraction field occupies the most
 * significant 'wd' bits of its 16-bit field; the remaining low bits are
 * RAZ/WI.  Returns the mask of bits software is allowed to set.
 */
static uint32_t mpam_fracwd_mask(uint32_t wd)
{
    if (wd >= 16) {
        return 0xffff;
    }
    return (uint32_t)MAKE_64BIT_MASK(16 - wd, wd);
}

/*
 * IHI 0099 9.6: INTPRI and DSPRI use their least-significant 'wd'
 * bits, unlike the fraction fields.  Returns the mask of bits software
 * is allowed to set.
 */
static uint32_t mpam_priwd_mask(uint32_t wd)
{
    if (wd >= 16) {
        return 0xffff;
    }
    return (uint32_t)MAKE_64BIT_MASK(0, wd);
}

static bool mpam_has_csu_mon(Mpamf *mf)
{
    return FIELD_EX32(mf->idr, MPAMF_IDR, HAS_MSMON) &&
           FIELD_EX32(mf->msmon_idr, MPAMF_MSMON_IDR, MSMON_CSU);
}

static bool mpam_has_mbwu_mon(Mpamf *mf)
{
    return FIELD_EX32(mf->idr, MPAMF_IDR, HAS_MSMON) &&
           FIELD_EX32(mf->msmon_idr, MPAMF_MSMON_IDR, MSMON_MBWU);
}

DECLARE_INSTANCE_CHECKER(MPAMMSCMemState, MPAM_MSC_MEM_DEVICE,
                         TYPE_MPAM_MSC_MEM);

DECLARE_INSTANCE_CHECKER(MPAMMSCCacheState, MPAM_MSC_CACHE_DEVICE,
                         TYPE_MPAM_MSC_CACHE);

void mpam_cache_fill_info(Object *obj, MpamCacheInfo *info)
{
    MPAMMSCCacheState *cs = MPAM_MSC_CACHE_DEVICE(obj);
    MPAMMSCState *s = MPAM_MSC_DEVICE(obj);
    MpamRegsList *reg_list = NULL, **r_next = &reg_list;
    int b;

    info->cpu = cs->cpu;
    info->level = cs->cache_level;
    info->type = cs->cache_type;
    for (int i = 0; i < s->num_ris; i++) {
        MpamRegsList *regs;
        MpamRegs *r;
        MpamBmList *bm_list = NULL, **bm_next = &bm_list;

        Mpamf *mpamf = &s->mpamf[i];

        r = g_malloc0(sizeof(*r));
        regs = g_malloc0(sizeof(*regs));
        regs->value = r;

        *r = (MpamRegs) {
            .idr = mpamf->idr,
            .iidr = mpamf->iidr,
            .aidr = mpamf->aidr,
            .cpor_idr = mpamf->cpor_idr,
            .ccap_idr = mpamf->ccap_idr,
            .mbw_idr = mpamf->mbw_idr,
            .pri_idr = mpamf->pri_idr,
            .partid_nrw_idr = mpamf->partid_nrw_idr,
            .msmon_idr = mpamf->msmon_idr,
            .csumon_idr = mpamf->csumon_idr,
            .mbwumon_idr = mpamf->mbwumon_idr,
            .ecr = s->ecr,
            .esr = s->esr,
            .cfg_part_sel = mpamf->cfg_part_sel,
        };

        for (int p = 0; p < s->num_int_partid; p++) {
            uint32List *w_list = NULL, **w_next = &w_list;
            MpamBm *bm = g_malloc0(sizeof(*bm));
            MpamBmList *bml = g_malloc0(sizeof(*bml));

            bml->value = bm;

            for (b = 0; b < MPAM_CPBM_WORDS; b++) {
                uint32List *il = g_malloc0(sizeof(*il));

                il->value = mpamf->per_nrw_id[p].cfg_cpbm[b];
                *w_next = il;
                w_next = &il->next;

            }
            *bm_next = bml;
            bm_next = &bml->next;
            bm->words = w_list;
        }
        r->cfg_cpbm = bm_list;
        *r_next = regs;
        r_next = &regs->next;
    }
    info->regs = reg_list;

}

static uint64_t mpam_msc_read_reg(void *opaque, hwaddr offset, unsigned size)
{
    MPAMMSCState *s = MPAM_MSC_DEVICE(opaque);
    Mpamf *mpamf = &s->mpamf[s->ris];
    uint32_t nrw_part_sel = mpam_get_nrw_id(s);

    switch (offset) {
    case A_MPAMF_IDR:
        return mpamf->idr;
    case A_MPAMF_IDR + 0x04:
        /* 64-bit MPAMF_IDR (EXT == 1 in this model): the high half. */
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, EXT)) {
            return 0;
        }
        return extract64(mpamf->idr, 32, 32);
    case A_MPAMF_IIDR:
        return mpamf->iidr;
    case A_MPAMF_AIDR:
        return mpamf->aidr;
    case A_MPAMF_CPOR_IDR:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_CPOR_PART)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of CPOR_IDR with no CPOR support\n");
            return 0;
        }
        return mpamf->cpor_idr;
    case A_MPAMF_CCAP_IDR:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_CCAP_PART)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of CCAP_IDR with no CCAP support\n");
            return 0;
        }
        return mpamf->ccap_idr;
    case A_MPAMF_MBW_IDR:
        return mpamf->mbw_idr;
    case A_MPAMF_PRI_IDR:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_PRI_PART)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of PRI_IDR with no PRI PART support\n");
            return 0;
        }
        return mpamf->pri_idr;
    case A_MPAMF_PARTID_NRW_IDR: {
        return mpamf->partid_nrw_idr;
    }
    case A_MPAMF_MSMON_IDR:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MSMON)) {
            return 0;
        }
        return mpamf->msmon_idr;
    case A_MPAMF_CSUMON_IDR:
        if (!mpam_has_csu_mon(mpamf)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of CSUMON_IDR with no CSU monitor\n");
            return 0;
        }
        return mpamf->csumon_idr;
    case A_MPAMF_MBWUMON_IDR:
        if (!mpam_has_mbwu_mon(mpamf)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of MBWUMON_IDR with no MBWU monitor\n");
            return 0;
        }
        return mpamf->mbwumon_idr;
    case A_MSMON_CFG_MON_SEL:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MSMON)) {
            return 0;
        }
        return s->mon_sel;
    case A_MSMON_CFG_CSU_FLT:
        if (!mpam_has_csu_mon(mpamf)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of CSU_FLT with no CSU monitor\n");
            return 0;
        }
        return mpam_csu_mon(s, mpam_mon_ris(s))->flt;
    case A_MSMON_CFG_CSU_CTL:
        if (!mpam_has_csu_mon(mpamf)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of CSU_CTL with no CSU monitor\n");
            return 0;
        }
        return mpam_csu_mon(s, mpam_mon_ris(s))->ctl;
    case A_MSMON_CSU ... (A_MSMON_CSU + 3):
    {
        uint32_t v;

        if (!mpam_has_csu_mon(mpamf)) {
            return 0;
        }
        v = mpam_csu_value(s, mpam_mon_ris(s),
                           mpam_csu_mon(s, mpam_mon_ris(s)));

        /* VALUE is bits [30:0]; NRDY (bit 31) is never set. */
        return extract32(v, (offset - A_MSMON_CSU) * 8,
                         31 - (offset - A_MSMON_CSU) * 8);
    }
    case A_MSMON_CFG_MBWU_FLT:
        if (!mpam_has_mbwu_mon(mpamf)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of MBWU_FLT with no MBWU monitor\n");
            return 0;
        }
        return mpam_sel_mbwu_mon(s)->flt;
    case A_MSMON_CFG_MBWU_CTL:
    {
        MpamMbwuMon *m;
        uint32_t ctl;

        if (!mpam_has_mbwu_mon(mpamf)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of MBWU_CTL with no MBWU monitor\n");
            return 0;
        }
        m = mpam_sel_mbwu_mon(s);
        ctl = m->ctl;

        if (m->oflow) {
            ctl |= R_MSMON_CFG_MBWU_CTL_OFLOW_STATUS_MASK;
        }
        if (m->oflow_l) {
            ctl |= R_MSMON_CFG_MBWU_CTL_OFLOW_STATUS_L_MASK;
        }
        return ctl;
    }
    case A_MSMON_MBWU ... (A_MSMON_MBWU + 3):
    {
        unsigned shift = (offset - A_MSMON_MBWU) * 8;
        uint64_t v;

        if (!mpam_has_mbwu_mon(mpamf)) {
            return 0;
        }
        v = mpam_mbwu_value(s, mpam_mon_ris(s), mpam_sel_mbwu_mon(s));

        return extract64(v, shift, MPAM_MBWU_VALUE_BITS - shift);
    }
    case A_MSMON_MBWU_L ... (A_MSMON_MBWU_L + 7):
    {
        uint64_t v;

        if (!mpam_has_mbwu_mon(mpamf)) {
            return 0;
        }
        v = mpam_mbwu_value(s, mpam_mon_ris(s), mpam_sel_mbwu_mon(s));

        /*
         * VALUE is 44 bits when LWD == 0 (bits [43:0], bit 63 NRDY)
         * and 63 bits when LWD == 1 (bits [62:0]).
         */
        if (offset == A_MSMON_MBWU_L + 4) {
            unsigned bits = mpam_mbwu_l_bits(mpamf);

            return extract64(v, MPAM_MBWU_REG_BITS, bits - MPAM_MBWU_REG_BITS);
        }
        return extract64(v, 0, MPAM_MBWU_REG_BITS);
    }
    case A_MSMON_OFLOW_SR:
    {
        uint32_t sr = 0;

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MSMON) ||
            !FIELD_EX32(mpamf->msmon_idr, MPAMF_MSMON_IDR, HAS_OFLOW_SR)) {
            return 0;
        }
        for (int r = 0; r < s->num_ris; r++) {
            for (int m = 0; m < s->num_mbwu_mon; m++) {
                MpamMbwuMon *mon = &s->mpamf[r].mbwu_mons[m];

                /* PND covers both OFLOW_STATUS and OFLOW_STATUS_L. */
                if (mon->oflow || mon->oflow_l) {
                    sr |= BIT(r);  /* RIS_PND<r> */
                    sr |= R_MSMON_OFLOW_SR_MBWU_OFLOW_PND_MASK;
                }
            }
        }
        /*
         * CSU occupancy is a snapshot bounded by the cache capacity,
         * so CSU_OFLOW_PND can never be set in this model.
         */
        return sr;
    }
    case A_MPAMF_ERR_MSI_MPAM:
    case A_MPAMF_ERR_MSI_ADDR_L:
    case A_MPAMF_ERR_MSI_ADDR_H:
    case A_MPAMF_ERR_MSI_DATA:
    case A_MPAMF_ERR_MSI_ATTR:
        /*
         * HAS_ERR_MSI is never advertised in this model (the error
         * interrupt is a wired SPI): the MSI registers are reserved
         * locations and RAZ/WI.
         */
        if (!FIELD_EX64(mpamf->idr, MPAMF_IDR, HAS_ERR_MSI)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected read of error MSI registers\n");
            return 0;
        }
        switch (offset) {
        case A_MPAMF_ERR_MSI_MPAM:
            return mpamf->err_msi_mpam;
        case A_MPAMF_ERR_MSI_ADDR_L:
            return mpamf->err_msi_addr_l;
        case A_MPAMF_ERR_MSI_ADDR_H:
            return mpamf->err_msi_addr_h;
        case A_MPAMF_ERR_MSI_DATA:
            return mpamf->err_msi_data;
        case A_MPAMF_ERR_MSI_ATTR:
            return mpamf->err_msi_attr;
        }
        g_assert_not_reached();
    case A_MPAMF_ECR:
        if (!FIELD_EX64(mpamf->idr, MPAMF_IDR, HAS_ESR)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected read of ECR with no ESR support\n");
            return 0;
        }
        return s->ecr;
    case A_MPAMF_ESR:
        if (!FIELD_EX64(mpamf->idr, MPAMF_IDR, HAS_ESR)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected read of ESR with no ESR support\n");
            return 0;
        }
        return (uint32_t)s->esr;
    case A_MPAMF_ESR + 0x4:
        if (!FIELD_EX64(mpamf->idr, MPAMF_IDR, HAS_ESR) ||
            !FIELD_EX64(mpamf->idr, MPAMF_IDR, HAS_EXTD_ESR)) {
            qemu_log_mask(LOG_UNIMP, "MPAM: Unexpected read of extended ESR\n");
            return 0;
        }
        return extract64(s->esr, 32, 32);
    case A_MPAMCFG_PART_SEL:
        return mpamf->cfg_part_sel;
    case A_MPAMCFG_INTPARTID: {
        /*
         * The map is only meaningful for resources that implement
         * narrowing; others read as zero.
         */
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_PARTID_NRW)) {
            return 0;
        }

        return mpamf->cfg_intpartid[s->part_sel];
    }
    case A_MPAMCFG_CMAX:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_CCAP_PART) ||
            FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, NO_CMAX)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of CMAX with no CMAX support\n");
            return 0;
        }
        return mpamf->per_nrw_id[nrw_part_sel].cfg_cmax;
    case A_MPAMCFG_CMIN:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_CCAP_PART) ||
            !FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, HAS_CMIN)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of CMIN with no CMIN support\n");
            return 0;
        }
        return mpamf->per_nrw_id[nrw_part_sel].cfg_cmin;
    case A_MPAMCFG_CASSOC:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_CCAP_PART) ||
            !FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, HAS_CASSOC)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of CASSOC with no CASSOC support\n");
            return 0;
        }
        return mpamf->per_nrw_id[nrw_part_sel].cfg_cassoc;
    case A_MPAMCFG_MBW_WINWD:
        /* No accounting window is modelled: reads as zero. */
        return 0;
    case A_MPAMCFG_MBW_MIN:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MBW_PART) ||
            !FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_MIN)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of MBW_MIN with no MBW_MIN support\n");
            return 0;
        }
        return mpamf->per_nrw_id[nrw_part_sel].cfg_mbw_min;
    case A_MPAMCFG_MBW_MAX:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MBW_PART) ||
            !FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_MAX)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of MBW_MAX with no MBW_MAX support\n");
            return 0;
        }
        return mpamf->per_nrw_id[nrw_part_sel].cfg_mbw_max;
    case A_MPAMCFG_PRI:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_PRI_PART)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of CFG_PRI with no PRI PART support\n");
            return 0;
        }
        return mpamf->per_nrw_id[nrw_part_sel].cfg_pri;
    case A_MPAMCFG_MBW_PROP:
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MBW_PART) ||
            !FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_PROP)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of MBW_PROP with no MBW_PROP support\n");
            return 0;
        }
        return mpamf->per_nrw_id[nrw_part_sel].cfg_mbw_prop;
    case A_MPAMCFG_CPBM0...
        (A_MPAMCFG_CPBM0 + (MPAM_CPBM_WORDS - 1) * 4):
    {
        uint32_t cpbm_wd = FIELD_EX32(mpamf->cpor_idr, MPAMF_CPOR_IDR, CPBM_WD);
        uint32_t array_offset = (offset - A_MPAMCFG_CPBM0) / sizeof(uint32_t);

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_CPOR_PART)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of CPBM with no CPOR support\n");
            return 0;
        }

        if (array_offset * MPAM_PBM_WORD_BITS >= cpbm_wd) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: CPBM%d out of range (CPBM_WD %u)\n",
                          array_offset, cpbm_wd);
            return 0;
        }
        return mpamf->per_nrw_id[nrw_part_sel].cfg_cpbm[array_offset];
    }
    case A_MPAMCFG_MBW_PBM0...
        (A_MPAMCFG_MBW_PBM0 + (MPAM_MBW_PBM_WORDS - 1) * 4):
    {
        uint32_t wd = FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, BWPBM_WD);
        uint32_t array_offset;

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MBW_PART) ||
            !FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_PBM)) {
            qemu_log_mask(LOG_UNIMP,
                "MPAM: Unexpected read of MBW_PBM with no MBW_PBM support\n");
            return 0;
        }

        array_offset = (offset - A_MPAMCFG_MBW_PBM0) / sizeof(uint32_t);
        if (array_offset * MPAM_PBM_WORD_BITS >= wd) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: MBW_PBM%d out of range (BWPBM_WD %u)\n",
                          array_offset, wd);
            return 0;
        }
        return mpamf->per_nrw_id[nrw_part_sel].cfg_mbw_pbm[array_offset];
    }
    default:
        qemu_log_mask(LOG_UNIMP, "MPAM: Unexpected read of %lx\n", offset);
        return 0x0;
    }
}

static void mpam_msc_write_reg(void *opaque, hwaddr offset, uint64_t value,
                               unsigned size)
{
    MPAMMSCState *s = MPAM_MSC_DEVICE(opaque);
    Mpamf *mpamf = &s->mpamf[s->ris];
    uint32_t nrw_part_sel = mpam_get_nrw_id(s);

    switch (offset) {
    case A_MPAMCFG_PART_SEL: {
        uint32_t partid_sel = FIELD_EX32(value, MPAMCFG_PART_SEL, PARTID_SEL);
        uint32_t ris;
        uint32_t limit;

        if (value & ~MPAMCFG_PART_SEL_WRITE_MASK) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CFG_PART_SEL Mask=%x Value=%lx\n",
                          MPAMCFG_PART_SEL_WRITE_MASK, value);
        }
        /*
         * RIS is RES0 unless both the extended IDR and resource
         * instance selection are implemented.
         */
        if (!FIELD_EX64(mpamf->idr, MPAMF_IDR, EXT) ||
            !FIELD_EX64(mpamf->idr, MPAMF_IDR, HAS_RIS)) {
            value &= ~R_MPAMCFG_PART_SEL_RIS_MASK;
        }
        ris = FIELD_EX32(value, MPAMCFG_PART_SEL, RIS);
        if (ris >= s->num_ris) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: RIS %d out of range (num-ris %d)\n",
                          ris, s->num_ris);
            mpam_msc_inject_error(s, MPAM_ERRCODE_UNDEF_RIS_PART_SEL,
                                  partid_sel, 0, ris);
            return;
        }
        /*
         * IHI 0099 7.2.1: the MSC does not check PARTID_SEL on write
         * (the first IMPLEMENTATION DEFINED behaviour); the selector
         * wraps into the supported PARTID space instead.
         */
        limit = FIELD_EX32(value, MPAMCFG_PART_SEL, INTERNAL) ?
                s->num_int_partid : s->num_partid;

        s->part_sel = partid_sel % limit;
        s->ris = ris;
        s->internal_part_sel = FIELD_EX32(value, MPAMCFG_PART_SEL, INTERNAL);
        mpamf = &s->mpamf[s->ris];
        mpamf->cfg_part_sel = value & MPAMCFG_PART_SEL_WRITE_MASK;
        return;
    }
    case A_MPAMCFG_INTPARTID:
    {
        uint32_t int_partid = FIELD_EX32(value, MPAMCFG_INTPARTID, INTPARTID);

        if (value & ~MPAMCFG_INTPARTID_WRITE_MASK) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to INTPARTID Mask=%x Value=%lx\n",
                          MPAMCFG_INTPARTID_WRITE_MASK, value);
        }
        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_PARTID_NRW)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to INTPARTID when !HAS_PARTID_NRW\n");
            return;
        }
        /*
         * Table 7-1: writing INTERNAL as zero, or an out-of-range
         * intPARTID, raises intPARTID_Range and is not written.
         */
        if (!FIELD_EX32(value, MPAMCFG_INTPARTID, INTERNAL) ||
            int_partid >= s->num_int_partid) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: INTPARTID write invalid (value %x, max %d)\n",
                          int_partid, s->num_int_partid - 1);
            mpam_msc_inject_error(s, MPAM_ERRCODE_INTPARTID_RANGE, int_partid,
                                  0, s->ris);
            return;
        }

        mpamf->cfg_intpartid[s->part_sel] = int_partid;
        return;
    }
    case A_MPAMCFG_CMAX:
    {
        uint32_t wd = FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, CMAX_WD);
        uint32_t valid = mpam_fracwd_mask(wd);

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_CCAP_PART) ||
            FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, NO_CMAX)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CMAX when not supported\n");
            return;
        }
        if (FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, HAS_CMAX_SOFTLIM)) {
            valid |= R_MPAMCFG_CMAX_SOFTLIM_MASK;
        }
        if (value & ~valid) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CMAX Mask=%x Value=%lx\n",
                          valid, value);
        }
        mpamf->per_nrw_id[nrw_part_sel].cfg_cmax = value & valid;
        return;
    }
    case A_MPAMCFG_CMIN:
    {
        uint32_t wd, valid;

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_CCAP_PART) ||
            !FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, HAS_CMIN)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CMIN when not supported\n");
            return;
        }
        /* CMIN uses the same implemented width as CMAX (IHI 0099 5.2.4). */
        wd = FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, CMAX_WD);
        valid = mpam_fracwd_mask(wd);
        if (value & ~valid) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CMIN Mask=%x Value=%lx\n",
                          valid, value);
        }
        mpamf->per_nrw_id[nrw_part_sel].cfg_cmin = value & valid;
        return;
    }
    case A_MPAMCFG_CASSOC:
    {
        uint32_t wd, valid;

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_CCAP_PART) ||
            !FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, HAS_CASSOC)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CASSOC when not supported\n");
            return;
        }
        wd = FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, CASSOC_WD);
        valid = mpam_fracwd_mask(wd);
        if (value & ~valid) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CASSOC Mask=%x Value=%lx\n",
                          valid, value);
        }
        mpamf->per_nrw_id[nrw_part_sel].cfg_cassoc = value & valid;
        return;
    }
    case A_MPAMCFG_MBW_MIN:
    {
        uint32_t wd = FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, BWA_WD);
        uint32_t valid;

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MBW_PART) ||
            !FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_MIN)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to MBW_MIN when not supported\n");
            return;
        }
        valid = mpam_fracwd_mask(wd);
        if (value & ~valid) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to MBW_MIN Mask=%x Value=%lx\n",
                          valid, value);
        }
        mpamf->per_nrw_id[nrw_part_sel].cfg_mbw_min = value & valid;
        return;
    }
    case A_MPAMCFG_MBW_MAX:
    {
        uint32_t wd = FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, BWA_WD);
        uint32_t valid;

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MBW_PART) ||
            !FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_MAX)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to MBW_MAX when not supported\n");
            return;
        }
        valid = mpam_fracwd_mask(wd) | R_MPAMCFG_MBW_MAX_HARDLIM_MASK;
        if (value & ~valid) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to MBW_MAX Mask=%x Value=%lx\n",
                          valid, value);
        }
        mpamf->per_nrw_id[nrw_part_sel].cfg_mbw_max = value & valid;
        return;
    }
    case A_MPAMCFG_PRI:
    {
        uint32_t valid = 0, wd;

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_PRI_PART)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CFG_PRI when !HAS_PRI_PART\n");
            return;
        }
        if (FIELD_EX32(mpamf->pri_idr, MPAMF_PRI_IDR, HAS_INTPRI)) {
            wd = FIELD_EX32(mpamf->pri_idr, MPAMF_PRI_IDR, INTPRI_WD);
            valid |= mpam_priwd_mask(wd);
        }
        if (FIELD_EX32(mpamf->pri_idr, MPAMF_PRI_IDR, HAS_DSPRI)) {
            wd = FIELD_EX32(mpamf->pri_idr, MPAMF_PRI_IDR, DSPRI_WD);
            valid |= mpam_priwd_mask(wd) << 16;
        }
        if (value & ~valid) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CFG_PRI Mask=%x Value=%lx\n",
                          valid, value);
        }
        mpamf->per_nrw_id[nrw_part_sel].cfg_pri = value & valid;
        return;
    }
    case A_MPAMCFG_MBW_PROP:
    {
        uint32_t wd = FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, BWA_WD);
        uint32_t valid;

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MBW_PART) ||
            !FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_PROP)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to MBW_PROP when not supported\n");
            return;
        }
        valid = mpam_fracwd_mask(wd) | R_MPAMCFG_MBW_PROP_EN_MASK;
        if (value & ~valid) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to MBW_PROP Mask=%x Value=%lx\n",
                          valid, value);
        }
        mpamf->per_nrw_id[nrw_part_sel].cfg_mbw_prop = value & valid;
        return;
    }
    case A_MPAMCFG_CPBM0...
        (A_MPAMCFG_CPBM0 + (MPAM_CPBM_WORDS - 1) * 4):
    {
        uint32_t cpbm_wd = FIELD_EX32(mpamf->cpor_idr, MPAMF_CPOR_IDR, CPBM_WD);
        uint32_t array_offset = (offset - A_MPAMCFG_CPBM0) / sizeof(uint32_t);
        uint32_t bit = array_offset * MPAM_PBM_WORD_BITS;
        uint32_t mask;

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_CPOR_PART)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CPBM when !HAS_CPOR_PART\n");
            return;
        }

        if (bit >= cpbm_wd) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: CPBM%d out of range (CPBM_WD %u)\n",
                          array_offset, cpbm_wd);
            return;
        }
        mask = (uint32_t)MAKE_64BIT_MASK(0, cpbm_wd - bit);
        mpamf->per_nrw_id[nrw_part_sel].cfg_cpbm[array_offset] = value & mask;
        return;
    }
    case A_MPAMCFG_MBW_PBM0...
        (A_MPAMCFG_MBW_PBM0 + (MPAM_MBW_PBM_WORDS - 1) * 4):
    {
        uint32_t wd = FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, BWPBM_WD);
        uint32_t array_offset, bit, mask;

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MBW_PART) ||
            !FIELD_EX32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_PBM)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to MBW_PBM when not supported\n");
            return;
        }
        array_offset = (offset - A_MPAMCFG_MBW_PBM0) / sizeof(uint32_t);
        bit = array_offset * MPAM_PBM_WORD_BITS;

        if (bit >= wd) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: MBW_PBM%d out of range (BWPBM_WD %u)\n",
                          array_offset, wd);
            return;
        }
        mask = (uint32_t)MAKE_64BIT_MASK(0, wd - bit);
        mpamf->per_nrw_id[nrw_part_sel].cfg_mbw_pbm[array_offset] =
            value & mask;
        return;
    }
    case A_MSMON_CFG_MON_SEL:
    {
        uint32_t num_mon = MAX(s->num_csu_mon, s->num_mbwu_mon);
        uint32_t mon, ris;

        if (!FIELD_EX32(mpamf->idr, MPAMF_IDR, HAS_MSMON)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to MON_SEL with no MSMON\n");
            return;
        }

        /*
         * RIS is RES0 unless both the extended IDR and resource
         * instance selection are implemented.
         */
        if (!FIELD_EX64(mpamf->idr, MPAMF_IDR, EXT) ||
            !FIELD_EX64(mpamf->idr, MPAMF_IDR, HAS_RIS)) {
            value &= ~R_MSMON_CFG_MON_SEL_RIS_MASK;
        }
        mon = FIELD_EX32(value, MSMON_CFG_MON_SEL, MON_SEL);
        ris = FIELD_EX32(value, MSMON_CFG_MON_SEL, RIS);

        /*
         * Check-and-reject (IHI 0099 7.2.9): RIS selects a nonexistent
         * resource instance or MON_SEL exceeds every monitor type this
         * MSC implements.
         */
        if (ris >= s->num_ris) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: MON_SEL RIS %d out of range (num-ris %d)\n",
                          ris, s->num_ris);
            mpam_msc_inject_error(s, MPAM_ERRCODE_UNDEF_RIS_MON_SEL,
                                  mon, 0, ris);
            return;
        }
        if (mon >= num_mon) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: MON_SEL %d out of range (max %d)\n",
                          mon, num_mon - 1);
            mpam_msc_inject_error(s, MPAM_ERRCODE_MONITOR_RANGE, mon, 0, ris);
            return;
        }
        s->mon_sel = value & (R_MSMON_CFG_MON_SEL_MON_SEL_MASK |
                              R_MSMON_CFG_MON_SEL_RIS_MASK);
        return;
    }
    case A_MSMON_CFG_MBWU_FLT:
    {
        uint32_t partid = FIELD_EX32(value, MSMON_CFG_MBWU_FLT, PARTID);
        uint32_t pmg = FIELD_EX32(value, MSMON_CFG_MBWU_FLT, PMG);
        uint32_t pmg_max = FIELD_EX32(mpamf->idr, MPAMF_IDR, PMG_MAX);
        uint32_t ris = FIELD_EX32(s->mon_sel, MSMON_CFG_MON_SEL, RIS);

        if (!mpam_has_mbwu_mon(mpamf)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to MBWU_FLT with no MBWU monitor\n");
            return;
        }
        if (partid >= s->num_partid) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: MBWU_FLT PARTID %d out of range\n", partid);
            mpam_msc_inject_error(s, MPAM_ERRCODE_MSMONCFG_ID_RANGE,
                                  partid, pmg, ris);
            return;
        }
        if (pmg > pmg_max) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: MBWU_FLT PMG %d out of range (max %d)\n",
                          pmg, pmg_max);
            mpam_msc_inject_error(s, MPAM_ERRCODE_MSMONCFG_ID_RANGE,
                                  partid, pmg, ris);
            return;
        }
        /*
         * Only PARTID and a PMG up to PMG_MAX are writable;
         * HAS_RWBW is not advertised.
         */
        mpam_sel_mbwu_mon(s)->flt = value & (R_MSMON_CFG_MBWU_FLT_PARTID_MASK |
                                             R_MSMON_CFG_MBWU_FLT_PMG_MASK);
        return;
    }
    case A_MSMON_CFG_MBWU_CTL:
    {
        MpamMbwuMon *m;
        bool was_en, now_en;

        if (!mpam_has_mbwu_mon(mpamf)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to MBWU_CTL with no MBWU monitor\n");
            return;
        }
        m = mpam_sel_mbwu_mon(s);
        was_en = FIELD_EX32(m->ctl, MSMON_CFG_MBWU_CTL, EN);

        m->ctl = FIELD_DP32(value & MSMON_CFG_MBWU_CTL_WRITE_MASK,
                            MSMON_CFG_MBWU_CTL, TYPE, MSMON_MBWU_TYPE);
        now_en = FIELD_EX32(m->ctl, MSMON_CFG_MBWU_CTL, EN);
        if (!was_en && now_en) {
            /* Do not charge the interval while the monitor was disabled. */
            m->t0 = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
            s->num_mbwu_enabled++;
            timer_mod(s->oflow_timer, m->t0 + MPAM_OFLOW_TICK_NS);
        } else if (was_en && !now_en) {
            s->num_mbwu_enabled--;
            if (!s->num_mbwu_enabled) {
                timer_del(s->oflow_timer);
            }
        }
        if (!(value & R_MSMON_CFG_MBWU_CTL_OFLOW_STATUS_MASK)) {
            m->oflow = false;               /* write-zero-to-clear */
        }
        if (!(value & R_MSMON_CFG_MBWU_CTL_OFLOW_STATUS_L_MASK)) {
            m->oflow_l = false;             /* write-zero-to-clear */
        }
        mpam_msc_update_oflow_irq(s);
        return;
    }
    case A_MSMON_MBWU:
    case A_MSMON_MBWU_L:
    {
        MpamMbwuMon *m;

        if (!mpam_has_mbwu_mon(mpamf)) {
            return;
        }
        m = mpam_sel_mbwu_mon(s);

        /* IHI 0099 9.7: a write to the count register unfreezes it. */
        m->frozen = false;
        m->base = 0;
        m->next_oflow = BIT_ULL(MPAM_MBWU_VALUE_BITS);
        m->next_oflow_l = 0;
        m->t0 = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        return;
    }
    case A_MSMON_CAPT_EVNT:
        qemu_log_mask(LOG_UNIMP,
                      "MPAM: Capture events not implemented (write %lx)\n",
                      offset);
        return;
    case A_MSMON_CFG_CSU_FLT:
    {
        uint32_t partid = FIELD_EX32(value, MSMON_CFG_CSU_FLT, PARTID);
        uint32_t pmg = FIELD_EX32(value, MSMON_CFG_CSU_FLT, PMG);
        uint32_t pmg_max = FIELD_EX32(mpamf->idr, MPAMF_IDR, PMG_MAX);
        uint32_t ris = FIELD_EX32(s->mon_sel, MSMON_CFG_MON_SEL, RIS);

        if (!mpam_has_csu_mon(mpamf)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CSU_FLT with no CSU monitor\n");
            return;
        }
        if (partid >= s->num_partid) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: CSU_FLT PARTID %d out of range\n",
                          partid);
            mpam_msc_inject_error(s, MPAM_ERRCODE_MSMONCFG_ID_RANGE,
                                  partid, pmg, ris);
            return;
        }
        if (pmg > pmg_max) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "MPAM: CSU_FLT PMG %d out of range (max %d)\n",
                          pmg, pmg_max);
            mpam_msc_inject_error(s, MPAM_ERRCODE_MSMONCFG_ID_RANGE,
                                  partid, pmg, ris);
            return;
        }
        /*
         * Only PARTID and a PMG up to PMG_MAX are writable;
         * HAS_XCL is not advertised.
         */
        mpam_csu_mon(s, mpam_mon_ris(s))->flt = value & MSMON_CFG_CSU_FLT_WRITE_MASK;
        return;
    }
    case A_MSMON_CFG_CSU_CTL:
        if (!mpam_has_csu_mon(mpamf)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to CSU_CTL with no CSU monitor\n");
            return;
        }
        mpam_csu_mon(s, mpam_mon_ris(s))->ctl =
            FIELD_DP32(value & MSMON_CFG_CSU_CTL_WRITE_MASK,
                       MSMON_CFG_CSU_CTL, TYPE, MSMON_CSU_TYPE);
        return;
    case A_MSMON_CSU:
        /*
         * MSMON_CSU is read-only (MPAMF_CSUMON_IDR.CSU_RO): writes are
         * ignored and the snapshot stays permanently ready (NRDY == 0).
         */
        return;
    case A_MPAMF_ECR:
        if (!FIELD_EX64(mpamf->idr, MPAMF_IDR, HAS_ESR)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to ECR with no ESR support\n");
            return;
        }
        if (value & ~MPAMF_ECR_WRITE_MASK) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to ECR Mask=%x Value=%lx\n",
                          MPAMF_ECR_WRITE_MASK, value);
        }
        s->ecr = value & MPAMF_ECR_WRITE_MASK;
        mpam_msc_update_err_irq(s);
        return;
    case A_MPAMF_ESR:
        /*
         * Software clears an error by writing ERRCODE as zero; writing a
         * non-zero ERRCODE activates the level error interrupt (8.2).
         * Bits [30:28] are reserved.
         */
        if (!FIELD_EX64(mpamf->idr, MPAMF_IDR, HAS_ESR)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to ESR with no ESR support\n");
            return;
        }
        s->esr = deposit64(s->esr, 0, 32, value & MPAMF_ESR_WRITE_MASK);
        mpam_msc_update_err_irq(s);
        return;
    case A_MPAMF_ESR + 0x4:
        if (!FIELD_EX64(mpamf->idr, MPAMF_IDR, HAS_ESR) ||
            !FIELD_EX64(mpamf->idr, MPAMF_IDR, HAS_EXTD_ESR)) {
            qemu_log_mask(LOG_UNIMP,
                          "MPAM: Unexpected write to extended ESR\n");
            return;
        }
        /* Bits [63:36] are reserved; [35:32] hold RIS. */
        s->esr = deposit64(s->esr, 32, 32,
                           value & (MPAMF_ESR_WRITE_MASK >> 32));
        mpam_msc_update_err_irq(s);
        return;
    default:
        qemu_log_mask(LOG_UNIMP,
                      "MPAM: Write to unexpected register Addr %lx Value=%lx\n",
                      offset, value);
    }
}

/*
 * IHI 0099 B.d 9.1 only requires 32-bit MMR accesses to be single-copy
 * atomic.  The interface is therefore 32-bit only: the 64-bit MPAMF_IDR
 * is read as two halves, with the high half at offset 0x4 present when
 * MPAMF_IDR.EXT is set.
 */
static const MemoryRegionOps mpam_msc_ops = {
    .read = mpam_msc_read_reg,
    .write = mpam_msc_write_reg,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
        .unaligned = false,
    },
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
};

/*
 * Power-on state of the MSC, shared between realize and reset.
 */
static void mpam_msc_state_init(MPAMMSCState *s)
{
    s->ris = 0;
    s->part_sel = 0;
    s->internal_part_sel = false;
    s->mon_sel = 0;
    s->ecr = 0;
    s->esr = 0;
    s->num_mbwu_enabled = 0;

    for (int i = 0; i < s->num_ris; i++) {
        uint32_t cmax_wd, cassoc_wd, cmax_mask, cassoc_mask;
        Mpamf *mpamf = &s->mpamf[i];

        memset(mpamf->per_nrw_id, 0, sizeof(MpamfPerNrwId) * s->num_int_partid);
        memset(mpamf->cfg_intpartid, 0, sizeof(uint32_t) * s->num_partid);
        memset(mpamf->mbwu_mons, 0, sizeof(MpamMbwuMon) * s->num_mbwu_mon);
        memset(mpamf->csu_mons, 0, sizeof(MpamCsuMon) * s->num_csu_mon);
        for (int m = 0; m < s->num_csu_mon; m++) {
            /* TYPE is read-only and reports 0x43 for CSU monitors. */
            mpamf->csu_mons[m].ctl =
                FIELD_DP32(0, MSMON_CFG_CSU_CTL, TYPE, MSMON_CSU_TYPE);
        }
        /*
         * t0 is a virtual-clock timestamp; zero is a valid value (the
         * clock starts at zero), so initialise it explicitly rather than
         * treating zero as "unset" on the first read.
         */
        for (int m = 0; m < s->num_mbwu_mon; m++) {
            /* TYPE is read-only and reports 0x42 for MBWU monitors. */
            mpamf->mbwu_mons[m].ctl =
                FIELD_DP32(0, MSMON_CFG_MBWU_CTL, TYPE, MSMON_MBWU_TYPE);
            mpamf->mbwu_mons[m].next_oflow = BIT_ULL(MPAM_MBWU_VALUE_BITS);
            /* 0: derive the long-view boundary from LWD on first use. */
            mpamf->mbwu_mons[m].next_oflow_l = 0;
            mpamf->mbwu_mons[m].t0 = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        }
        /*
         * Until software programs the map, wrap each request PARTID onto an
         * internal PARTID so the narrowing indirection is always in range.
         */
        for (int p = 0; p < s->num_partid; p++) {
            mpamf->cfg_intpartid[p] = p % s->num_int_partid;
        }
        /*
         * per_nrw_id is indexed by INTERNAL PARTID: it has num_int_partid
         * entries, not num_partid.
         */
        cmax_wd = FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, CMAX_WD);
        cassoc_wd = FIELD_EX32(mpamf->ccap_idr, MPAMF_CCAP_IDR, CASSOC_WD);
        cmax_mask = cmax_wd ? mpam_fracwd_mask(cmax_wd) : 0;
        cassoc_mask = cassoc_wd ? mpam_fracwd_mask(cassoc_wd) : 0;

        for (int p = 0; p < s->num_int_partid; p++) {
            MpamfPerNrwId *cfg = &mpamf->per_nrw_id[p];

            /*
             * IHI 0099 Table 3-8: the default PARTID must be able to
             * access all resources after reset.  Apply the same values
             * to every internal PARTID so the model is deterministic.
             */
            cfg->cfg_cpbm[0] = (uint32_t)MAKE_64BIT_MASK(0, MPAM_CACHE_PART);
            cfg->cfg_cmax = cmax_mask;
            cfg->cfg_cassoc = cassoc_mask;
            cfg->cfg_mbw_pbm[0] = (uint32_t)MAKE_64BIT_MASK(0, MPAM_MBW_PART);
            /* MAX/MIN are full bandwidth; HARDLIM stays 0. */
            cfg->cfg_mbw_max = R_MPAMCFG_MBW_MAX_MAX_MASK;
            cfg->cfg_mbw_min = R_MPAMCFG_MBW_MIN_MIN_MASK;
        }
    }
}

static void mpam_msc_reset(DeviceState *dev)
{
    MPAMMSCState *s = MPAM_MSC_DEVICE(dev);

    mpam_msc_state_init(s);
    if (s->oflow_timer) {
        timer_del(s->oflow_timer);
    }
    /*
     * Drive the level-held lines low: clearing the state alone does
     * not lower an already asserted GPIO.
     */
    mpam_msc_update_err_irq(s);
    mpam_msc_update_oflow_irq(s);
}

static void mpam_msc_realize(DeviceState *dev, Error **errp)
{
    MPAMMSCState *s = MPAM_MSC_DEVICE(dev);

    /* IHI 0099: MPAMCFG_PART_SEL.RIS is 4 bits, so at most 16 RIS. */
    if (s->num_ris < 1 || s->num_ris > MPAM_MSC_MAX_NUM_RIS) {
        error_setg(errp, "num-ris must be in the range 1..%d",
                   MPAM_MSC_MAX_NUM_RIS);
        return;
    }
    /* PARTID_MAX is a 16-bit field. */
    if (s->num_partid < 1 || s->num_partid > 65536) {
        error_setg(errp, "num-partid must be in the range 1..65536");
        return;
    }
    if (s->num_int_partid == 0) {
        s->num_int_partid = s->num_partid;
    }
    if (s->num_int_partid > 65536) {
        error_setg(errp, "num-int-partid must be <= 65536");
        return;
    }

    /*
     * A memory-side MSC always advertises an MBWU monitor, and both
     * subtypes allocate the array, so it must not be empty.
     */
    /*
     * NUM_MON (MPAMF_MBWUMON_IDR) is a 16-bit count of monitor
     * instances, so UINT16_MAX is the largest value it can encode.
     */
    if (s->num_mbwu_mon < 1 || s->num_mbwu_mon > UINT16_MAX) {
        error_setg(errp, "num-mbwu-mon must be in the range 1..%d", UINT16_MAX);
        return;
    }
    /*
     * NUM_MON (MPAMF_CSUMON_IDR) is a 16-bit count of monitor
     * instances, so UINT16_MAX is the largest value it can encode.
     */
    if (s->num_csu_mon > UINT16_MAX) {
        error_setg(errp, "num-csu-mon must be <= %d", UINT16_MAX);
        return;
    }
    s->mpamf = g_new0(Mpamf, s->num_ris);
    for (int i = 0; i < s->num_ris; i++) {
        s->mpamf[i].per_nrw_id = g_new0(MpamfPerNrwId, s->num_int_partid);
        s->mpamf[i].cfg_intpartid = g_new0(uint32_t, s->num_partid);
        s->mpamf[i].mbwu_mons = g_new0(MpamMbwuMon, s->num_mbwu_mon);
        s->mpamf[i].csu_mons = g_new0(MpamCsuMon, s->num_csu_mon);
    }

    s->oflow_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, mpam_msc_oflow_tick, s);
    memory_region_init_io(&s->mr, OBJECT(s), &mpam_msc_ops, s, "mpam_msc",
                          MPAM_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mr);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->err_irq);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->oflow_irq);
}

static void mpam_msc_unrealize(DeviceState *dev)
{
    MPAMMSCState *s = MPAM_MSC_DEVICE(dev);

    timer_del(s->oflow_timer);
    timer_free(s->oflow_timer);
}

/*
 * Fill in the identity registers every MSC implements: the PARTID and
 * RIS geometry, the ESR surface and the PARTID narrowing map.  The
 * partitioning and monitor IDRs are subtype specific.
 */
static void mpamf_init_common(MPAMMSCState *s, bool has_extd_esr)
{
    for (int i = 0; i < s->num_ris; i++) {
        Mpamf *mpamf = &s->mpamf[i];

        /*
         * No implementation-defined IDRs: HAS_IMPL_IDR == 0, so
         * NO_IMPL_PART/NO_IMPL_MSMON are RES0 (IHI 0099 9.5).
         */
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, PARTID_MAX,
                                s->num_partid - 1);
        /* PMG partitioning is not modelled: a single PMG (PMG_MAX == 0). */
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, PMG_MAX, 0);
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, EXT, 1);
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, HAS_RIS, s->num_ris > 1);
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, RIS_MAX,
                                s->num_ris > 1 ? s->num_ris - 1 : 0);
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, HAS_ESR, 1);
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, HAS_EXTD_ESR,
                                has_extd_esr);
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, HAS_PARTID_NRW,
                                s->num_int_partid < s->num_partid);
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, HAS_MSMON, 1);

        mpamf->msmon_idr = FIELD_DP32(mpamf->msmon_idr,
                                      MPAMF_MSMON_IDR, MSMON_MBWU, 1);
        mpamf->msmon_idr = FIELD_DP32(mpamf->msmon_idr,
                                      MPAMF_MSMON_IDR, HAS_OFLOW_SR, 1);
        mpamf->mbwumon_idr = FIELD_DP32(mpamf->mbwumon_idr,
                                        MPAMF_MBWUMON_IDR, NUM_MON,
                                        s->num_mbwu_mon);
        mpamf->mbwumon_idr = FIELD_DP32(mpamf->mbwumon_idr,
                                        MPAMF_MBWUMON_IDR, HAS_LONG, 1);

        mpamf->iidr = FIELD_DP32(mpamf->iidr, MPAMF_IIDR, IMPLEMENTER,
                                 MPAM_IIDR_IMPLEMENTER);
        mpamf->iidr = FIELD_DP32(mpamf->iidr, MPAMF_IIDR, REVISION, 0);
        mpamf->iidr = FIELD_DP32(mpamf->iidr, MPAMF_IIDR, VARIANT, 0);
        mpamf->iidr = FIELD_DP32(mpamf->iidr, MPAMF_IIDR, PRODUCT_ID, 'Q');

        mpamf->aidr = FIELD_DP32(mpamf->aidr, MPAMF_AIDR, ARCH_MINOR_REV, 1);
        mpamf->aidr = FIELD_DP32(mpamf->aidr, MPAMF_AIDR, ARCH_MAJOR_REV, 1);

        if (s->num_int_partid < s->num_partid) {
            mpamf->partid_nrw_idr =
                FIELD_DP32(mpamf->partid_nrw_idr, MPAMF_PARTID_NRW_IDR,
                           INTPARTID_MAX, s->num_int_partid - 1);
        }
    }
}

static void mpam_msc_mem_realize(DeviceState *dev, Error **errp)
{
    MPAMMSCState *s = MPAM_MSC_DEVICE(dev);

    mpam_msc_realize(dev, errp);
    if (*errp) {
        return;
    }

    mpamf_init_common(s, true);

    for (int i = 0; i < s->num_ris; i++) {
        Mpamf *mpamf = &s->mpamf[i];

        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, HAS_MBW_PART, 1);
        /*
         * Priority partitioning on the memory side too: advertise
         * HAS_PRI_PART and the same PRI_IDR view as the cache subtype.
         */
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, HAS_PRI_PART, 1);
        mpamf->pri_idr = FIELD_DP32(mpamf->pri_idr, MPAMF_PRI_IDR,
                                    HAS_INTPRI, 1);
        mpamf->pri_idr = FIELD_DP32(mpamf->pri_idr, MPAMF_PRI_IDR,
                                    INTPRI_0_IS_LOW, 1);
        mpamf->pri_idr = FIELD_DP32(mpamf->pri_idr, MPAMF_PRI_IDR,
                                    INTPRI_WD, 2);

        mpamf->mbw_idr = FIELD_DP32(mpamf->mbw_idr, MPAMF_MBW_IDR, BWA_WD, 16);
        mpamf->mbw_idr = FIELD_DP32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_MIN, 1);
        mpamf->mbw_idr = FIELD_DP32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_MAX, 1);
        mpamf->mbw_idr = FIELD_DP32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_PBM, 1);
        mpamf->mbw_idr = FIELD_DP32(mpamf->mbw_idr, MPAMF_MBW_IDR, HAS_PROP, 1);

        mpamf->mbw_idr = FIELD_DP32(mpamf->mbw_idr, MPAMF_MBW_IDR, WINDWR, 0);
        mpamf->mbw_idr = FIELD_DP32(mpamf->mbw_idr, MPAMF_MBW_IDR,
                                    BWPBM_WD, MPAM_MBW_PART);
    }
    mpam_msc_state_init(s);
}

static void mpam_msc_cache_realize(DeviceState *dev, Error **errp)
{
    MPAMMSCState *s = MPAM_MSC_DEVICE(dev);

    mpam_msc_realize(dev, errp);
    if (*errp) {
        return;
    }

    mpamf_init_common(s, s->num_ris > 1);

    for (int i = 0; i < s->num_ris; i++) {
        Mpamf *mpamf = &s->mpamf[i];

        if (s->num_csu_mon) {
            mpamf->msmon_idr = FIELD_DP32(mpamf->msmon_idr,
                                          MPAMF_MSMON_IDR, MSMON_CSU, 1);
            mpamf->csumon_idr = FIELD_DP32(mpamf->csumon_idr,
                                           MPAMF_CSUMON_IDR, NUM_MON,
                                           s->num_csu_mon);
            /* The snapshot is never writable: report it read-only. */
            mpamf->csumon_idr = FIELD_DP32(mpamf->csumon_idr,
                                           MPAMF_CSUMON_IDR, CSU_RO, 1);
        }

        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, HAS_CPOR_PART, 1);
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, HAS_CCAP_PART, 1);
        mpamf->idr = FIELD_DP64(mpamf->idr, MPAMF_IDR, HAS_PRI_PART, 1);

        mpamf->cpor_idr = FIELD_DP32(mpamf->cpor_idr, MPAMF_CPOR_IDR, CPBM_WD,
                                     MPAM_CACHE_PART);

        mpamf->pri_idr = FIELD_DP32(mpamf->pri_idr, MPAMF_PRI_IDR,
                                    HAS_INTPRI, 1);
        mpamf->pri_idr = FIELD_DP32(mpamf->pri_idr, MPAMF_PRI_IDR,
                                    INTPRI_0_IS_LOW, 1);
        mpamf->pri_idr = FIELD_DP32(mpamf->pri_idr, MPAMF_PRI_IDR,
                                    INTPRI_WD, 2);

        mpamf->ccap_idr = FIELD_DP32(mpamf->ccap_idr, MPAMF_CCAP_IDR,
                                     HAS_CMAX_SOFTLIM, 1);
        mpamf->ccap_idr = FIELD_DP32(mpamf->ccap_idr, MPAMF_CCAP_IDR,
                                     NO_CMAX, 0);
        mpamf->ccap_idr = FIELD_DP32(mpamf->ccap_idr, MPAMF_CCAP_IDR,
                                     HAS_CMIN, 1);
        mpamf->ccap_idr = FIELD_DP32(mpamf->ccap_idr, MPAMF_CCAP_IDR,
                                     HAS_CASSOC, 1);
        mpamf->ccap_idr = FIELD_DP32(mpamf->ccap_idr, MPAMF_CCAP_IDR,
                                     CASSOC_WD, 4);
        mpamf->ccap_idr = FIELD_DP32(mpamf->ccap_idr, MPAMF_CCAP_IDR,
                                     CMAX_WD, 4);
    }
    mpam_msc_state_init(s);
}

static const Property mpam_msc_props[] = {
    DEFINE_PROP_UINT8("num-ris", MPAMMSCState, num_ris, 1),
    DEFINE_PROP_UINT32("num-partid", MPAMMSCState, num_partid, 1),
    DEFINE_PROP_UINT32("num-int-partid", MPAMMSCState, num_int_partid, 0),
    DEFINE_PROP_UINT32("num-mbwu-mon", MPAMMSCState, num_mbwu_mon, 8),
    DEFINE_PROP_UINT64("bw-nominal-bps", MPAMMSCState, bw_nominal_bps,
                       10000000000ULL),  /* 10 GB/s default bandwidth */
    DEFINE_PROP_UINT32("num-csu-mon", MPAMMSCState, num_csu_mon, 4),
    DEFINE_PROP_UINT64("csu-capacity-bytes", MPAMMSCState, csu_capacity,
                       32 * MiB),
    DEFINE_PROP_UINT32("err-gsiv", MPAMMSCState, err_gsiv, 0),
    DEFINE_PROP_UINT32("oflow-gsiv", MPAMMSCState, oflow_gsiv, 0),
    DEFINE_PROP_UINT16("node", MPAMMSCState, node, UINT16_MAX),
};

static const Property mpam_msc_cache_props[] = {
    DEFINE_PROP_UINT8("cache-level", MPAMMSCCacheState, cache_level, 1),
    DEFINE_PROP_UINT8("cache-type", MPAMMSCCacheState, cache_type, 1),
    DEFINE_PROP_UINT16("cpu", MPAMMSCCacheState, cpu, 2),
};

static void mpam_msc_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    device_class_set_props(dc, mpam_msc_props);
    dc->realize = mpam_msc_realize;
    dc->unrealize = mpam_msc_unrealize;
    /* Board-internal sysbus devices; not creatable from the command line. */
    dc->user_creatable = false;
    device_class_set_legacy_reset(dc, mpam_msc_reset);
}

static void mpam_msc_mem_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = mpam_msc_mem_realize;
}

static void mpam_msc_cache_init(ObjectClass *klass, const void *data)
{
   DeviceClass *dc = DEVICE_CLASS(klass);

   dc->realize = mpam_msc_cache_realize;
   device_class_set_props(dc, mpam_msc_cache_props);
}

static const TypeInfo mpam_msc_info = {
    .name = TYPE_MPAM_MSC,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(MPAMMSCState),
    .class_init = mpam_msc_init
};

static const TypeInfo mpam_msc_mem_info = {
    .name = TYPE_MPAM_MSC_MEM,
    .parent = TYPE_MPAM_MSC,
    .instance_size = sizeof(MPAMMSCMemState),
    .class_init = mpam_msc_mem_init
};

static const TypeInfo mpam_msc_cache_info = {
    .name = TYPE_MPAM_MSC_CACHE,
    .parent = TYPE_MPAM_MSC,
    .instance_size = sizeof(MPAMMSCCacheState),
    .class_init = mpam_msc_cache_init
};

static void mpam_register_types(void)
{
    type_register_static(&mpam_msc_info);
    type_register_static(&mpam_msc_mem_info);
    type_register_static(&mpam_msc_cache_info);
}
type_init(mpam_register_types);
