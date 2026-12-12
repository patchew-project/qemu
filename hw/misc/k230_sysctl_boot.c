/*
 * Kendryte K230 System Control Boot (SYSCTL_BOOT) model
 *
 * Copyright (c) 2026 Junze Cao <caojunze424@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qapi/error.h"
#include "migration/vmstate.h"
#include "system/runstate.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/registerfields.h"
#include "hw/core/resettable.h"
#include "hw/misc/k230_sysctl_boot.h"
#include "trace.h"

/* System Control Boot registers (TRM offsets from 0x91102000) */
REG32(SOC_BOOT_CTL, 0x040)
    FIELD(SOC_BOOT_CTL, BOOT_MODE, 0, 2)
    FIELD(SOC_BOOT_CTL, SPI2AXI, 2, 1)
    FIELD(SOC_BOOT_CTL, PLL_LOCK, 3, 1)
    FIELD(SOC_BOOT_CTL, OTP_BYPASS, 4, 1)

#define SOC_BOOT_CTL_RW_MASK \
    (R_SOC_BOOT_CTL_SPI2AXI_MASK | R_SOC_BOOT_CTL_PLL_LOCK_MASK)

REG32(SOC_GLB_RST, 0x060)
    FIELD(SOC_GLB_RST, SOC_GLOBAL_RESET, 0, 1)
    FIELD(SOC_GLB_RST, WDT0_RESET_CFG, 1, 2)
    FIELD(SOC_GLB_RST, WDT1_RESET_CFG, 3, 2)

#define SOC_GLB_RST_RW_MASK \
    (R_SOC_GLB_RST_WDT0_RESET_CFG_MASK | R_SOC_GLB_RST_WDT1_RESET_CFG_MASK)

REG32(SOC_RST_TIM, 0x064)
REG32(SOC_SLP_TIM, 0x068)

REG32(SOC_SLEEP_CTL, 0x06c)
    FIELD(SOC_SLEEP_CTL, CORE_SLEEP_REQ, 0, 1)
    FIELD(SOC_SLEEP_CTL, CORE_SLEEP_MODE, 1, 1)
    FIELD(SOC_SLEEP_CTL, AUTO_SLP_EN, 4, 1)

#define SOC_SLEEP_CTL_RW_MASK \
    (R_SOC_SLEEP_CTL_CORE_SLEEP_MODE_MASK | R_SOC_SLEEP_CTL_AUTO_SLP_EN_MASK)

REG32(CLK_STABLE_TIM, 0x070)
REG32(CPU_WAKEUP_TIM, 0x074)
REG32(SOC_WAKUP_SRC, 0x078)
REG32(CPU_WAKEUP_CFG, 0x07c)
REG32(TIMER_PAUSE_CTL, 0x080)

REG32(SYS_CTL_INT0_RAW, 0x090)
REG32(SYS_CTL_INT0_EN, 0x094)
REG32(SYS_CTL_INT0_STAT, 0x098)

REG32(SYS_CTL_INT1_RAW, 0x0a0)
REG32(SYS_CTL_INT1_EN, 0x0a4)
REG32(SYS_CTL_INT1_STAT, 0x0a8)

REG32(SYS_CTL_INT2_RAW, 0x0b0)
REG32(SYS_CTL_INT2_EN, 0x0b4)
REG32(SYS_CTL_INT2_STAT, 0x0b8)

#define SYS_CTL_INT01_MASK     UINT32_C(0x00001fff)
#define SYS_CTL_INT2_MASK      UINT32_C(0x0000001b)
#define SYS_CTL_INT2_CLR_SHIFT 8

REG32(CPU0_HART_RSTVEC, 0x100)
REG32(CPU1_HART_RSTVEC, 0x104)

REG32(SOC_SLEEP_MASK, 0x118)
#define SOC_SLEEP_MASK_RW_MASK UINT32_C(0x00001fff)

#define K230_CPU0_DEFAULT_RSTVEC UINT32_C(0x91200000)

/*
 * K230 registers marked Write_enable=yes use bits [31:16] as per-bit write
 * enable masks for the corresponding data bits [15:0].
 */
static uint32_t k230_apply_we16(uint32_t cur, uint32_t val, uint32_t rw_mask)
{
    uint32_t we = (val >> 16) & rw_mask;

    return (cur & ~we) | (val & we);
}

static bool k230_we16_triggered(uint32_t val, uint32_t bit_mask)
{
    return ((val >> 16) & val & bit_mask) != 0;
}

static uint32_t k230_sysctl_boot_compose_boot_ctl(const K230SysctlBootState *s)
{
    uint32_t v = s->soc_boot_ctl & SOC_BOOT_CTL_RW_MASK;

    v = FIELD_DP32(v, SOC_BOOT_CTL, BOOT_MODE, s->boot_mode);
    v = FIELD_DP32(v, SOC_BOOT_CTL, OTP_BYPASS, s->otp_bypass ? 1 : 0);
    return v;
}

static uint64_t k230_sysctl_boot_read(void *opaque, hwaddr addr,
                                      unsigned int size)
{
    K230SysctlBootState *s = opaque;
    hwaddr reg = addr + K230_SYSCTL_BOOT_REG_OFFSET;
    uint64_t val = 0;

    switch (reg) {
    case A_SOC_BOOT_CTL:
        val = k230_sysctl_boot_compose_boot_ctl(s);
        break;
    case A_SOC_GLB_RST:
        val = s->soc_glb_rst;
        break;
    case A_SOC_RST_TIM:
        val = s->soc_rst_tim;
        break;
    case A_SOC_SLP_TIM:
        val = s->soc_slp_tim;
        break;
    case A_SOC_SLEEP_CTL:
        val = s->soc_slp_ctl;
        break;
    case A_CLK_STABLE_TIM:
        val = s->clk_stable_tim;
        break;
    case A_CPU_WAKEUP_TIM:
        val = s->cpu_wakeup_tim;
        break;
    case A_SOC_WAKUP_SRC:
        val = s->soc_wakup_src;
        break;
    case A_CPU_WAKEUP_CFG:
        val = s->cpu_wakeup_cfg;
        break;
    case A_TIMER_PAUSE_CTL:
        val = s->timer_pause_ctl;
        break;
    case A_SYS_CTL_INT0_RAW:
        val = s->int0_raw;
        break;
    case A_SYS_CTL_INT0_EN:
        val = s->int0_en;
        break;
    case A_SYS_CTL_INT0_STAT:
        val = s->int0_raw & s->int0_en;
        break;
    case A_SYS_CTL_INT1_RAW:
        val = s->int1_raw;
        break;
    case A_SYS_CTL_INT1_EN:
        val = s->int1_en;
        break;
    case A_SYS_CTL_INT1_STAT:
        val = s->int1_raw & s->int1_en;
        break;
    case A_SYS_CTL_INT2_RAW:
        val = s->int2_raw;
        break;
    case A_SYS_CTL_INT2_EN:
        val = s->int2_en;
        break;
    case A_SYS_CTL_INT2_STAT:
        val = s->int2_raw & s->int2_en;
        break;
    case A_CPU0_HART_RSTVEC:
        val = s->cpu0_hart_rstvec;
        break;
    case A_CPU1_HART_RSTVEC:
        val = s->cpu1_hart_rstvec;
        break;
    case A_SOC_SLEEP_MASK:
        val = s->soc_sleep_mask;
        break;
    default:
        qemu_log_mask(LOG_UNIMP,
                      "%s: unimplemented read at offset 0x%" PRIx64 "\n",
                      __func__, reg);
        break;
    }

    trace_k230_sysctl_boot_read(reg, size, val);
    return val;
}

static void k230_sysctl_boot_write(void *opaque, hwaddr addr,
                                   uint64_t value, unsigned int size)
{
    K230SysctlBootState *s = opaque;
    hwaddr reg = addr + K230_SYSCTL_BOOT_REG_OFFSET;
    uint32_t val = value;

    trace_k230_sysctl_boot_write(reg, size, value);

    switch (reg) {
    case A_SOC_BOOT_CTL:
        /* BOOT_MODE[1:0] and OTP_BYPASS[4] are read-only strap bits. */
        s->soc_boot_ctl = val & SOC_BOOT_CTL_RW_MASK;
        break;
    case A_SOC_GLB_RST:
        s->soc_glb_rst = k230_apply_we16(s->soc_glb_rst, val,
                                         SOC_GLB_RST_RW_MASK);
        if (k230_we16_triggered(val, R_SOC_GLB_RST_SOC_GLOBAL_RESET_MASK)) {
            trace_k230_sysctl_boot_global_reset();
            qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
        }
        break;
    case A_SOC_RST_TIM:
        s->soc_rst_tim = val;
        break;
    case A_SOC_SLP_TIM:
        s->soc_slp_tim = val;
        break;
    case A_SOC_SLEEP_CTL:
        s->soc_slp_ctl = k230_apply_we16(s->soc_slp_ctl, val,
                                         SOC_SLEEP_CTL_RW_MASK);
        break;
    case A_CLK_STABLE_TIM:
        s->clk_stable_tim = val;
        break;
    case A_CPU_WAKEUP_TIM:
        s->cpu_wakeup_tim = val;
        break;
    case A_SOC_WAKUP_SRC:
    case A_SYS_CTL_INT0_STAT:
    case A_SYS_CTL_INT1_STAT:
    case A_SYS_CTL_INT2_STAT:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: write to read-only offset 0x%" PRIx64 " ignored\n",
                      __func__, reg);
        break;
    case A_CPU_WAKEUP_CFG:
        s->cpu_wakeup_cfg = val;
        break;
    case A_TIMER_PAUSE_CTL:
        s->timer_pause_ctl = val;
        break;
    case A_SYS_CTL_INT0_RAW:
        s->int0_raw &= ~(val & SYS_CTL_INT01_MASK);
        break;
    case A_SYS_CTL_INT0_EN:
        s->int0_en = val & SYS_CTL_INT01_MASK;
        break;
    case A_SYS_CTL_INT1_RAW:
        s->int1_raw &= ~(val & SYS_CTL_INT01_MASK);
        break;
    case A_SYS_CTL_INT1_EN:
        s->int1_en = val & SYS_CTL_INT01_MASK;
        break;
    case A_SYS_CTL_INT2_RAW:
        s->int2_raw &= ~(val & SYS_CTL_INT2_MASK);
        break;
    case A_SYS_CTL_INT2_EN:
        s->int2_en = k230_apply_we16(s->int2_en, val, SYS_CTL_INT2_MASK);
        s->int2_raw &= ~(((val >> 16) & val &
                          (SYS_CTL_INT2_MASK << SYS_CTL_INT2_CLR_SHIFT)) >>
                         SYS_CTL_INT2_CLR_SHIFT);
        break;
    case A_CPU0_HART_RSTVEC:
        s->cpu0_hart_rstvec = val;
        break;
    case A_CPU1_HART_RSTVEC:
        s->cpu1_hart_rstvec = val;
        break;
    case A_SOC_SLEEP_MASK:
        s->soc_sleep_mask = val & SOC_SLEEP_MASK_RW_MASK;
        break;
    default:
        qemu_log_mask(LOG_UNIMP,
                      "%s: unimplemented write at offset 0x%" PRIx64
                      " value 0x%" PRIx64 "\n",
                      __func__, reg, value);
        break;
    }
}

static const MemoryRegionOps k230_sysctl_boot_ops = {
    .read = k230_sysctl_boot_read,
    .write = k230_sysctl_boot_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
};

static void k230_sysctl_boot_reset_enter(Object *obj, ResetType type)
{
    K230SysctlBootState *s = K230_SYSCTL_BOOT(obj);

    s->soc_boot_ctl = 0;
    s->soc_glb_rst = 0;
    s->soc_rst_tim = 0;
    s->soc_slp_tim = 0;
    s->soc_slp_ctl = 0;
    s->clk_stable_tim = 0;
    s->cpu_wakeup_tim = 0;
    s->soc_wakup_src = 0;
    s->cpu_wakeup_cfg = 0;
    s->timer_pause_ctl = 0;
    s->int0_raw = 0;
    s->int0_en = 0;
    s->int1_raw = 0;
    s->int1_en = 0;
    s->int2_raw = 0;
    s->int2_en = 0;
    s->cpu0_hart_rstvec = K230_CPU0_DEFAULT_RSTVEC;
    s->cpu1_hart_rstvec = 0;
    s->soc_sleep_mask = 0;
}

static void k230_sysctl_boot_realize(DeviceState *dev, Error **errp)
{
    K230SysctlBootState *s = K230_SYSCTL_BOOT(dev);

    if (s->boot_mode > K230_BOOT_MODE_SD) {
        error_setg(errp, "Invalid K230 boot-mode %u (expected 0..3: "
                   "0=NOR, 1=NAND, 2=eMMC, 3=SD)", s->boot_mode);
        return;
    }
}

static void k230_sysctl_boot_init(Object *obj)
{
    K230SysctlBootState *s = K230_SYSCTL_BOOT(obj);

    memory_region_init_io(&s->mmio, obj, &k230_sysctl_boot_ops, s,
                          TYPE_K230_SYSCTL_BOOT, K230_SYSCTL_BOOT_MMIO_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mmio);
}

static const VMStateDescription vmstate_k230_sysctl_boot = {
    .name = "k230-sysctl-boot",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(soc_boot_ctl, K230SysctlBootState),
        VMSTATE_UINT32(soc_glb_rst, K230SysctlBootState),
        VMSTATE_UINT32(soc_rst_tim, K230SysctlBootState),
        VMSTATE_UINT32(soc_slp_tim, K230SysctlBootState),
        VMSTATE_UINT32(soc_slp_ctl, K230SysctlBootState),
        VMSTATE_UINT32(clk_stable_tim, K230SysctlBootState),
        VMSTATE_UINT32(cpu_wakeup_tim, K230SysctlBootState),
        VMSTATE_UINT32(soc_wakup_src, K230SysctlBootState),
        VMSTATE_UINT32(cpu_wakeup_cfg, K230SysctlBootState),
        VMSTATE_UINT32(timer_pause_ctl, K230SysctlBootState),
        VMSTATE_UINT32(int0_raw, K230SysctlBootState),
        VMSTATE_UINT32(int0_en, K230SysctlBootState),
        VMSTATE_UINT32(int1_raw, K230SysctlBootState),
        VMSTATE_UINT32(int1_en, K230SysctlBootState),
        VMSTATE_UINT32(int2_raw, K230SysctlBootState),
        VMSTATE_UINT32(int2_en, K230SysctlBootState),
        VMSTATE_UINT32(cpu0_hart_rstvec, K230SysctlBootState),
        VMSTATE_UINT32(cpu1_hart_rstvec, K230SysctlBootState),
        VMSTATE_UINT32(soc_sleep_mask, K230SysctlBootState),
        VMSTATE_END_OF_LIST()
    },
};

static const Property k230_sysctl_boot_properties[] = {
    DEFINE_PROP_UINT32("boot-mode", K230SysctlBootState, boot_mode,
                       K230_BOOT_MODE_SD),
    DEFINE_PROP_BOOL("otp-bypass", K230SysctlBootState, otp_bypass, false),
};

static void k230_sysctl_boot_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->realize = k230_sysctl_boot_realize;
    dc->vmsd = &vmstate_k230_sysctl_boot;
    rc->phases.enter = k230_sysctl_boot_reset_enter;
    device_class_set_props(dc, k230_sysctl_boot_properties);
}

static const TypeInfo k230_sysctl_boot_types[] = {
    {
        .name = TYPE_K230_SYSCTL_BOOT,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(K230SysctlBootState),
        .instance_init = k230_sysctl_boot_init,
        .class_init = k230_sysctl_boot_class_init,
    },
};

DEFINE_TYPES(k230_sysctl_boot_types)
