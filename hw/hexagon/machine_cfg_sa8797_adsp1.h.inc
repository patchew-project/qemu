/* SPDX-License-Identifier: GPL-2.0-or-later */

/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

/* Config table of the SA8797 HPASS ADSP1. */
static const struct hexagon_machine_config sa8797_adsp1 = {
    .ddr_base = 0x80000000,
    .cfgbase = 0x06980000,
    .l2tcm_size = 0x00180000,
    .l2vic_base = 0x06090000,
    .l2vic_size = 0x1000,
    .csr_base = 0x060a0000,
    .qtmr_region = 0x060a1000,
    .cfgtable = {
        .l2tcm_base = 0x680,
        .subsystem_base = 0x608,
        .etm_base = 0x699,
        .l2cfg_base = 0x69a,
        .reserved1 = 0x69b,
        .l1s0_base = 0x680,
        .fastl2vic_base = 0x69e,
        .jtlb_size_entries = 0xc0,
        .coproc_present = 5,
        .ext_contexts = 4,
        .l2tag_size = 0x800,
        .l2ecomem_size = 0x800,
        .thread_enable_mask = 0xfff,
        .eccreg_base = 0x69f,
        .l2line_size = 0x80,
        .l2itcm_base = 0x680,
        .dma_version = 8,
        .hvx_vec_log_length = 7,
        .coproc2_reg0 = 1,
        .acd_preset = 1,
        .mnd_preset = 1,
        .l1d_size_kb = 0x40,
        .l1i_size_kb = 0x40,
        .l1d_write_policy = 2,
        .vtcm_bank_width = 0x80,
        .reserved4 = 1,
        .consistency_domain = 0xe0,
        .capacity_domain = 0x80,
        .axi3_lowaddr = 0x4000,
        .corecfg_present = 0xd,
        .AXIM_data_width = 0x100,
        .l1d_ways = 8,
        .l1i_ways = 4,
        .l2way_num = 8,
        .dma_jtlb_entries = 0x40,
    },
};
