/* SPDX-License-Identifier: GPL-2.0-or-later */

/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

/* Config table of the SAR2230P LPASS ADSP. */
static const struct hexagon_machine_config sar2230p_adsp = {
    .ddr_base = 0x80000000,
    .cfgbase = 0x06980000,
    .l2tcm_size = 0x00180000,
    .l2vic_base = 0x06c90000,
    .l2vic_size = 0x1000,
    .csr_base = 0x06ca0000,
    .qtmr_region = 0x06ca1000,
    .cfgtable = {
        .l2tcm_base = 0x680,
        .subsystem_base = 0x6c8,
        .etm_base = 0x699,
        .l2cfg_base = 0x69a,
        .l1s0_base = 0x680,
        .axi2_lowaddr = 0x3000,
        .fastl2vic_base = 0x69e,
        .jtlb_size_entries = 0x100,
        .l2tag_size = 0x600,
        .l2ecomem_size = 0xa00,
        .thread_enable_mask = 0xfff,
        .l2line_size = 0x40,
        .l2itcm_base = 0x680,
        .dma_version = 8,
        .acd_preset = 1,
        .mnd_preset = 1,
        .l1d_size_kb = 0x40,
        .l1i_size_kb = 0x40,
        .l1d_write_policy = 2,
        .reserved4 = 1,
        .consistency_domain = 0xe0,
        .capacity_domain = 0x80,
        .axi3_lowaddr = 0x4000,
        .corecfg_present = 0xd,
        .AXIM2_secondary_base = 0x4000,
        .AXIM_data_width = 0x100,
        .l1d_ways = 8,
        .l1i_ways = 4,
        .l2way_num = 0xc,
    },
};
