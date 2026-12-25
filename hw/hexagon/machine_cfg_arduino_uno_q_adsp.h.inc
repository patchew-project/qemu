/* SPDX-License-Identifier: GPL-2.0-or-later */

/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

/* Config table of the audio DSP of the QRB2210. */
static const struct hexagon_machine_config arduino_uno_q_adsp = {
    .ddr_base = 0x40000000,
    .cfgbase = 0x0a180000,
    .l2tcm_size = 0x00080000,
    .l2vic_base = 0x0a490000,
    .l2vic_size = 0x1000,
    .csr_base = 0x0a4a0000,
    .qtmr_region = 0x0a4a1000,
    .cfgtable = {
        .l2tcm_base = 0xa00,
        .subsystem_base = 0xa48,
        .etm_base = 0xa19,
        .l2cfg_base = 0xa1a,
        .reserved1 = 0xa1b,
        .l1s0_base = 0xa20,
        .streamer_base = 0xa1c,
        .reserved2 = 0xa1d,
        .fastl2vic_base = 0xa1e,
        .jtlb_size_entries = 0xc0,
        .l2tag_size = 0x200,
        .l2ecomem_size = 0x200,
        .thread_enable_mask = 0x3,
        .eccreg_base = 0xa1f,
        .l2line_size = 0x40,
    },
};
