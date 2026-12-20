/*
 * K230 Reset Management Unit (RMU / SYSCTL_RST)
 *
 * K230 Technical Reference Manual V0.3.1 (2024-11-18):
 * https://github.com/revyos/external-docs/blob/master/K230/en-us/K230_Technical_Reference_Manual_V0.3.1_20241118.pdf
 *
 * Copyright (c) 2026 Jack Wang <163wangjack@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_K230_RMU_H
#define HW_MISC_K230_RMU_H

#include "qemu/bitops.h"
#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_K230_RMU "riscv.k230.rmu"
OBJECT_DECLARE_SIMPLE_TYPE(K230RmuState, K230_RMU)

#define K230_RMU_MMIO_SIZE   0x1000   /* 4 KiB MMIO window */
#define K230_RMU_NUM_REGS    (K230_RMU_MMIO_SIZE / 4)

/* Control registers (offsets match TRM *_RST_CTL). */
#define K230_RMU_CPU0_CTRL     0x04
#define K230_RMU_CPU1_CTRL     0x0C
#define K230_RMU_AI_CTRL       0x14
#define K230_RMU_VPU_CTRL      0x1C
#define K230_RMU_PERI0_CTRL    0x20   /* SOC_CTL_RST_CTL */
/* Active-low WDT core reset bits in PERI0 (0 = assert, 1 = deassert). */
#define K230_RMU_PERI0_WDT0_RST  BIT(12)
#define K230_RMU_PERI0_WDT1_RST  BIT(13)
#define K230_RMU_PERI1_CTRL    0x24   /* LOSYS_RST_CTL */
#define K230_RMU_HISYS_CTRL    0x2C
#define K230_RMU_SDIO_CTRL     0x34
#define K230_RMU_USB_CTRL      0x3C
#define K230_RMU_SPI_CTRL      0x44
#define K230_RMU_SEC_CTRL      0x4C
#define K230_RMU_DMA_CTRL      0x54
#define K230_RMU_DECOMP_CTRL   0x5C
#define K230_RMU_SRAM_CTRL     0x64
#define K230_RMU_NONAI2D_CTRL  0x6C
#define K230_RMU_MCTL_CTRL     0x74
#define K230_RMU_ISP_CTRL      0x80
#define K230_RMU_DPU_CTRL      0x88
#define K230_RMU_DISP_CTRL     0x90
#define K230_RMU_GPU_CTRL      0x98   /* V2P5D_RST_CTL */
#define K230_RMU_AUDIO_CTRL    0xA4
#define K230_RMU_SPI2AXI_CTRL  0xA8   /* SW_DONE (not in TRM) */

/* Reset-time-control registers (*_RST_TIM, plain storage). */
#define K230_RMU_CPU0_TIM      0x00
#define K230_RMU_CPU1_TIM      0x08
#define K230_RMU_AI_TIM        0x10
#define K230_RMU_VPU_TIM       0x18
#define K230_RMU_HISYS_TIM     0x28
#define K230_RMU_SDCTL_TIM     0x30
#define K230_RMU_USB_TIM       0x38
#define K230_RMU_SPI_TIM       0x40
#define K230_RMU_SEC_TIM       0x48
#define K230_RMU_DMAC_TIM      0x50
#define K230_RMU_DECOMP_TIM    0x58
#define K230_RMU_SRAM_TIM      0x60
#define K230_RMU_NONAI2D_TIM   0x68
#define K230_RMU_MCTL_TIM      0x70
#define K230_RMU_ISP_TIM       0x78
#define K230_RMU_ISP_DW_TIM    0x7C
#define K230_RMU_DPU_TIM       0x84
#define K230_RMU_DISP_TIM      0x8C
#define K230_RMU_V2P5D_TIM     0x94
#define K230_RMU_AUDIO_TIM     0xA0

#define K230_RMU_CPU_RESET     BIT(0)
#define K230_RMU_CPU_FLUSH     BIT(4)
#define K230_RMU_CPU_DONE      BIT(12)

#define K230_RMU_WE_SHIFT      16
#define K230_RMU_NUM_TARGETS   2

struct K230RmuState {
    /* private */
    SysBusDevice parent_obj;

    /* public */
    MemoryRegion mmio;
    uint32_t regs[K230_RMU_NUM_REGS];
    DeviceState *reset_targets[K230_RMU_NUM_TARGETS];
};

#endif /* HW_MISC_K230_RMU_H */
