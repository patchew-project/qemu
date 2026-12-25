/* SPDX-License-Identifier: GPL-2.0-or-later */

/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

/* Config table of the SM8975 LPASS ADSP. */
static const struct hexagon_machine_config sm8975_adsp = {
    .ddr_base = 0x80000000,
    .cfgbase = 0x06180000,
    .l2tcm_size = 0x00180000,
    .l2vic_base = 0x07090000,
    .l2vic_size = 0x1000,
    .csr_base = 0x070a0000,
    .qtmr_region = 0x070a1000,
    .cfgtable = {
        .l2tcm_base = 0x600,
        .subsystem_base = 0x708,
        .etm_base = 0x619,
        .l2cfg_base = 0x61a,
        .reserved1 = 0x61b,
        .l1s0_base = 0x600,
        .fastl2vic_base = 0x61e,
        .jtlb_size_entries = 0x100,
        .l2tag_size = 0x400,
        .l2ecomem_size = 0x800,
        .thread_enable_mask = 0x3f,
        .l2line_size = 0x40,
        .l2itcm_base = 0x600,
        .l1d_size_kb = 0x20,
        .l1i_size_kb = 0x20,
        .l1d_write_policy = 2,
        .consistency_domain = 0xc0,
        .capacity_domain = 0x80,
        .axi3_lowaddr = 0x4000,
        .corecfg_present = 0xd,
        .AXIM_data_width = 0x100,
        .l1d_ways = 4,
        .l1i_ways = 4,
        .l2way_num = 8,
    },
};
