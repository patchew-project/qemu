/*
 * Ternary Boolean function expansion
 *
 * Copyright (c) 2027 Red Hat
 *
 * Author: Paolo Bonzini <pbonzini@redhat.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "qemu/osdep.h"
#include "tcg/tcg.h"
#include "tcg/tcg-temp-internal.h"
#include "tcg/tcg-op-common.h"
#include "tcg/tcg-op-gvec-common.h"
#include "tcg-internal.h"
#include "tcg-has.h"

/*
 * Every function of three inputs is represented as an operation on two
 * other functions, down to the leaves which are the operands A/B/C.
 * Each node is identified by the immediate that encodes its result, so
 * an array of 256 elements packs all the DAGs for all functions.
 */
typedef struct TernlogNode {
    uint8_t left, right;  /* operands, unused for OP_A, OP_B and OP_C */
    uint8_t op;
    uint8_t flags;
} TernlogNode;

enum {
    F_CHEAP = 1,           /* leaf, or all children are leaves */
};

enum {
    /* intermediate nodes */
    OP_AND, OP_OR, OP_XOR, OP_ANDC, OP_ORC,
    OP_NAND, OP_NOR, OP_EQV,

    /* leaves, possibly negated */
    OP_A, OP_B, OP_C,
};

static const TernlogNode ternlog_nodes[256] = {
    { 0xF0, 0xF0, OP_XOR, F_CHEAP }, /* 0x00 */
    { 0xF0, 0xEE, OP_NOR, 0 }, /* 0x01 */
    { 0xAA, 0xFC, OP_ANDC, 0 }, /* 0x02 */
    { 0xF0, 0xCC, OP_NOR, F_CHEAP }, /* 0x03 */
    { 0xCC, 0xFA, OP_ANDC, 0 }, /* 0x04 */
    { 0xF0, 0xAA, OP_NOR, F_CHEAP }, /* 0x05 */
    { 0x66, 0xF0, OP_ANDC, 0 }, /* 0x06 */
    { 0xF0, 0x88, OP_NOR, 0 }, /* 0x07 */
    { 0x0C, 0xAA, OP_AND, 0 }, /* 0x08 */
    { 0x66, 0xF0, OP_NOR, 0 }, /* 0x09 */
    { 0xAA, 0xF0, OP_ANDC, F_CHEAP }, /* 0x0A */
    { 0xBB, 0xF0, OP_ANDC, 0 }, /* 0x0B */
    { 0xCC, 0xF0, OP_ANDC, F_CHEAP }, /* 0x0C */
    { 0xDD, 0xF0, OP_ANDC, 0 }, /* 0x0D */
    { 0xEE, 0xF0, OP_ANDC, 0 }, /* 0x0E */
    { 0xF0, 0xF0, OP_NAND, F_CHEAP }, /* 0x0F */
    { 0xF0, 0xEE, OP_ANDC, 0 }, /* 0x10 */
    { 0xCC, 0xAA, OP_NOR, F_CHEAP }, /* 0x11 */
    { 0x5A, 0xCC, OP_ANDC, 0 }, /* 0x12 */
    { 0xA0, 0xCC, OP_NOR, 0 }, /* 0x13 */
    { 0x3C, 0xAA, OP_ANDC, 0 }, /* 0x14 */
    { 0xC0, 0xAA, OP_NOR, 0 }, /* 0x15 */
    { 0xF0, 0xE6, OP_XOR, 0 }, /* 0x16 */
    { 0xF0, 0xE7, OP_XOR, 0 }, /* 0x17 */
    { 0x3C, 0x5A, OP_AND, 0 }, /* 0x18 */
    { 0xD5, 0xCC, OP_XOR, 0 }, /* 0x19 */
    { 0xF0, 0xEA, OP_XOR, 0 }, /* 0x1A */
    { 0xF0, 0xEB, OP_XOR, 0 }, /* 0x1B */
    { 0xF0, 0xEC, OP_XOR, 0 }, /* 0x1C */
    { 0xF0, 0xED, OP_XOR, 0 }, /* 0x1D */
    { 0xF0, 0xEE, OP_XOR, 0 }, /* 0x1E */
    { 0xF0, 0xEE, OP_NAND, 0 }, /* 0x1F */
    { 0x30, 0xAA, OP_AND, 0 }, /* 0x20 */
    { 0x5A, 0xCC, OP_NOR, 0 }, /* 0x21 */
    { 0xAA, 0xCC, OP_ANDC, F_CHEAP }, /* 0x22 */
    { 0xAF, 0xCC, OP_ANDC, 0 }, /* 0x23 */
    { 0x3C, 0x66, OP_AND, 0 }, /* 0x24 */
    { 0xF0, 0xD5, OP_XOR, 0 }, /* 0x25 */
    { 0xEA, 0xCC, OP_XOR, 0 }, /* 0x26 */
    { 0xF0, 0x28, OP_EQV, 0 }, /* 0x27 */
    { 0x3C, 0xAA, OP_AND, 0 }, /* 0x28 */
    { 0xF0, 0xD9, OP_XOR, 0 }, /* 0x29 */
    { 0xAA, 0xC0, OP_ANDC, 0 }, /* 0x2A */
    { 0xF0, 0xDB, OP_XOR, 0 }, /* 0x2B */
    { 0xE0, 0xCC, OP_XOR, 0 }, /* 0x2C */
    { 0xF0, 0xDD, OP_XOR, 0 }, /* 0x2D */
    { 0xF0, 0xDE, OP_XOR, 0 }, /* 0x2E */
    { 0x22, 0xF0, OP_ORC, 0 }, /* 0x2F */
    { 0xF0, 0xCC, OP_ANDC, F_CHEAP }, /* 0x30 */
    { 0xF5, 0xCC, OP_ANDC, 0 }, /* 0x31 */
    { 0xFA, 0xCC, OP_ANDC, 0 }, /* 0x32 */
    { 0xCC, 0xCC, OP_NAND, F_CHEAP }, /* 0x33 */
    { 0xF8, 0xCC, OP_XOR, 0 }, /* 0x34 */
    { 0xF9, 0xCC, OP_XOR, 0 }, /* 0x35 */
    { 0xFA, 0xCC, OP_XOR, 0 }, /* 0x36 */
    { 0xFA, 0xCC, OP_NAND, 0 }, /* 0x37 */
    { 0xF0, 0xC8, OP_XOR, 0 }, /* 0x38 */
    { 0xF5, 0xCC, OP_XOR, 0 }, /* 0x39 */
    { 0xF6, 0xCC, OP_XOR, 0 }, /* 0x3A */
    { 0x0A, 0xCC, OP_ORC, 0 }, /* 0x3B */
    { 0xF0, 0xCC, OP_XOR, F_CHEAP }, /* 0x3C */
    { 0xF0, 0xCD, OP_XOR, 0 }, /* 0x3D */
    { 0xF0, 0xCE, OP_XOR, 0 }, /* 0x3E */
    { 0xF0, 0xCC, OP_NAND, F_CHEAP }, /* 0x3F */
    { 0xF0, 0x44, OP_AND, 0 }, /* 0x40 */
    { 0x3C, 0xAA, OP_NOR, 0 }, /* 0x41 */
    { 0x5A, 0x66, OP_AND, 0 }, /* 0x42 */
    { 0xF0, 0xB3, OP_XOR, 0 }, /* 0x43 */
    { 0xCC, 0xAA, OP_ANDC, F_CHEAP }, /* 0x44 */
    { 0xCF, 0xAA, OP_ANDC, 0 }, /* 0x45 */
    { 0xEC, 0xAA, OP_XOR, 0 }, /* 0x46 */
    { 0xF0, 0x48, OP_EQV, 0 }, /* 0x47 */
    { 0x5A, 0xCC, OP_AND, 0 }, /* 0x48 */
    { 0xF0, 0xB9, OP_XOR, 0 }, /* 0x49 */
    { 0xE0, 0xAA, OP_XOR, 0 }, /* 0x4A */
    { 0xF0, 0xBB, OP_XOR, 0 }, /* 0x4B */
    { 0xCC, 0xA0, OP_ANDC, 0 }, /* 0x4C */
    { 0xF0, 0xBD, OP_XOR, 0 }, /* 0x4D */
    { 0xF0, 0xBE, OP_XOR, 0 }, /* 0x4E */
    { 0x44, 0xF0, OP_ORC, 0 }, /* 0x4F */
    { 0xF0, 0xAA, OP_ANDC, F_CHEAP }, /* 0x50 */
    { 0xF3, 0xAA, OP_ANDC, 0 }, /* 0x51 */
    { 0xF8, 0xAA, OP_XOR, 0 }, /* 0x52 */
    { 0xF9, 0xAA, OP_XOR, 0 }, /* 0x53 */
    { 0xFC, 0xAA, OP_ANDC, 0 }, /* 0x54 */
    { 0xAA, 0xAA, OP_NAND, F_CHEAP }, /* 0x55 */
    { 0xFC, 0xAA, OP_XOR, 0 }, /* 0x56 */
    { 0xFC, 0xAA, OP_NAND, 0 }, /* 0x57 */
    { 0xF0, 0xA8, OP_XOR, 0 }, /* 0x58 */
    { 0xF3, 0xAA, OP_XOR, 0 }, /* 0x59 */
    { 0xF0, 0xAA, OP_XOR, F_CHEAP }, /* 0x5A */
    { 0xF1, 0xAA, OP_XOR, 0 }, /* 0x5B */
    { 0xF6, 0xAA, OP_XOR, 0 }, /* 0x5C */
    { 0x0C, 0xAA, OP_ORC, 0 }, /* 0x5D */
    { 0xF0, 0xAE, OP_XOR, 0 }, /* 0x5E */
    { 0xF0, 0xAA, OP_NAND, F_CHEAP }, /* 0x5F */
    { 0xF0, 0x66, OP_AND, 0 }, /* 0x60 */
    { 0x8F, 0xEE, OP_XOR, 0 }, /* 0x61 */
    { 0xFA, 0x66, OP_AND, 0 }, /* 0x62 */
    { 0xCC, 0xAF, OP_XOR, 0 }, /* 0x63 */
    { 0xFC, 0x66, OP_AND, 0 }, /* 0x64 */
    { 0xCF, 0xAA, OP_XOR, 0 }, /* 0x65 */
    { 0xCC, 0xAA, OP_XOR, F_CHEAP }, /* 0x66 */
    { 0xCD, 0xAA, OP_XOR, 0 }, /* 0x67 */
    { 0x78, 0xEE, OP_AND, 0 }, /* 0x68 */
    { 0x3C, 0xAA, OP_EQV, 0 }, /* 0x69 */
    { 0xC0, 0xAA, OP_XOR, 0 }, /* 0x6A */
    { 0xF0, 0x64, OP_EQV, 0 }, /* 0x6B */
    { 0xA0, 0xCC, OP_XOR, 0 }, /* 0x6C */
    { 0xF0, 0x62, OP_EQV, 0 }, /* 0x6D */
    { 0xA2, 0xCC, OP_XOR, 0 }, /* 0x6E */
    { 0x66, 0xF0, OP_ORC, 0 }, /* 0x6F */
    { 0xF0, 0x88, OP_ANDC, 0 }, /* 0x70 */
    { 0xF0, 0x7E, OP_EQV, 0 }, /* 0x71 */
    { 0xBE, 0xCC, OP_XOR, 0 }, /* 0x72 */
    { 0x50, 0xCC, OP_ORC, 0 }, /* 0x73 */
    { 0xFC, 0x88, OP_XOR, 0 }, /* 0x74 */
    { 0x30, 0xAA, OP_ORC, 0 }, /* 0x75 */
    { 0x30, 0x66, OP_OR, 0 }, /* 0x76 */
    { 0xCC, 0xAA, OP_NAND, F_CHEAP }, /* 0x77 */
    { 0xF0, 0x88, OP_XOR, 0 }, /* 0x78 */
    { 0x78, 0xEE, OP_ORC, 0 }, /* 0x79 */
    { 0xF0, 0x8A, OP_XOR, 0 }, /* 0x7A */
    { 0x5A, 0xCC, OP_ORC, 0 }, /* 0x7B */
    { 0xF0, 0x8C, OP_XOR, 0 }, /* 0x7C */
    { 0x3C, 0xAA, OP_ORC, 0 }, /* 0x7D */
    { 0x3C, 0x5A, OP_OR, 0 }, /* 0x7E */
    { 0xF0, 0x88, OP_NAND, 0 }, /* 0x7F */
    { 0xF0, 0x88, OP_AND, 0 }, /* 0x80 */
    { 0x3C, 0x5A, OP_NOR, 0 }, /* 0x81 */
    { 0xAA, 0x3C, OP_ANDC, 0 }, /* 0x82 */
    { 0xF0, 0x73, OP_XOR, 0 }, /* 0x83 */
    { 0xCC, 0x5A, OP_ANDC, 0 }, /* 0x84 */
    { 0xF0, 0x75, OP_XOR, 0 }, /* 0x85 */
    { 0xE0, 0x66, OP_XOR, 0 }, /* 0x86 */
    { 0xF0, 0x88, OP_EQV, 0 }, /* 0x87 */
    { 0xCC, 0xAA, OP_AND, F_CHEAP }, /* 0x88 */
    { 0xBA, 0xCC, OP_EQV, 0 }, /* 0x89 */
    { 0xCF, 0xAA, OP_AND, 0 }, /* 0x8A */
    { 0xF0, 0x7B, OP_XOR, 0 }, /* 0x8B */
    { 0xCC, 0xAF, OP_AND, 0 }, /* 0x8C */
    { 0xF0, 0x7D, OP_XOR, 0 }, /* 0x8D */
    { 0xF0, 0x7E, OP_XOR, 0 }, /* 0x8E */
    { 0x88, 0xF0, OP_ORC, 0 }, /* 0x8F */
    { 0xF0, 0x66, OP_ANDC, 0 }, /* 0x90 */
    { 0xF3, 0x66, OP_ANDC, 0 }, /* 0x91 */
    { 0xF0, 0x62, OP_XOR, 0 }, /* 0x92 */
    { 0xA0, 0xCC, OP_EQV, 0 }, /* 0x93 */
    { 0xF0, 0x64, OP_XOR, 0 }, /* 0x94 */
    { 0xC0, 0xAA, OP_EQV, 0 }, /* 0x95 */
    { 0xF0, 0x66, OP_XOR, 0 }, /* 0x96 */
    { 0xF0, 0x67, OP_XOR, 0 }, /* 0x97 */
    { 0xFA, 0x66, OP_ANDC, 0 }, /* 0x98 */
    { 0xCC, 0xAA, OP_EQV, F_CHEAP }, /* 0x99 */
    { 0x30, 0xAA, OP_XOR, 0 }, /* 0x9A */
    { 0xA8, 0xCC, OP_EQV, 0 }, /* 0x9B */
    { 0x50, 0xCC, OP_XOR, 0 }, /* 0x9C */
    { 0xC8, 0xAA, OP_EQV, 0 }, /* 0x9D */
    { 0xF8, 0x66, OP_XOR, 0 }, /* 0x9E */
    { 0x66, 0xF0, OP_NAND, 0 }, /* 0x9F */
    { 0xF0, 0xAA, OP_AND, F_CHEAP }, /* 0xA0 */
    { 0xF0, 0x51, OP_XOR, 0 }, /* 0xA1 */
    { 0xF3, 0xAA, OP_AND, 0 }, /* 0xA2 */
    { 0xF6, 0xAA, OP_EQV, 0 }, /* 0xA3 */
    { 0xF0, 0x54, OP_XOR, 0 }, /* 0xA4 */
    { 0xF0, 0xAA, OP_EQV, F_CHEAP }, /* 0xA5 */
    { 0x0C, 0xAA, OP_XOR, 0 }, /* 0xA6 */
    { 0xF0, 0xA8, OP_EQV, 0 }, /* 0xA7 */
    { 0xFC, 0xAA, OP_AND, 0 }, /* 0xA8 */
    { 0xFC, 0xAA, OP_EQV, 0 }, /* 0xA9 */
    { 0, 0, OP_C, F_CHEAP }, /* 0xAA */
    { 0xAA, 0xFC, OP_ORC, 0 }, /* 0xAB */
    { 0x60, 0xCC, OP_XOR, 0 }, /* 0xAC */
    { 0xF8, 0xAA, OP_EQV, 0 }, /* 0xAD */
    { 0x0C, 0xAA, OP_OR, 0 }, /* 0xAE */
    { 0xAA, 0xF0, OP_ORC, F_CHEAP }, /* 0xAF */
    { 0xF0, 0xBB, OP_AND, 0 }, /* 0xB0 */
    { 0xF0, 0xBE, OP_EQV, 0 }, /* 0xB1 */
    { 0xF0, 0x42, OP_XOR, 0 }, /* 0xB2 */
    { 0xA0, 0xCC, OP_ORC, 0 }, /* 0xB3 */
    { 0xF0, 0x44, OP_XOR, 0 }, /* 0xB4 */
    { 0xE0, 0xAA, OP_EQV, 0 }, /* 0xB5 */
    { 0xF0, 0x46, OP_XOR, 0 }, /* 0xB6 */
    { 0x5A, 0xCC, OP_NAND, 0 }, /* 0xB7 */
    { 0xF0, 0x48, OP_XOR, 0 }, /* 0xB8 */
    { 0xA0, 0x66, OP_ORC, 0 }, /* 0xB9 */
    { 0x30, 0xAA, OP_OR, 0 }, /* 0xBA */
    { 0xAA, 0xCC, OP_ORC, F_CHEAP }, /* 0xBB */
    { 0x3C, 0xA0, OP_OR, 0 }, /* 0xBC */
    { 0x3C, 0x5A, OP_ORC, 0 }, /* 0xBD */
    { 0x3C, 0xAA, OP_OR, 0 }, /* 0xBE */
    { 0xAA, 0xC0, OP_ORC, 0 }, /* 0xBF */
    { 0xF0, 0xCC, OP_AND, F_CHEAP }, /* 0xC0 */
    { 0xF0, 0x31, OP_XOR, 0 }, /* 0xC1 */
    { 0xF0, 0x32, OP_XOR, 0 }, /* 0xC2 */
    { 0xF0, 0xCC, OP_EQV, F_CHEAP }, /* 0xC3 */
    { 0xF5, 0xCC, OP_AND, 0 }, /* 0xC4 */
    { 0xF6, 0xCC, OP_EQV, 0 }, /* 0xC5 */
    { 0xCC, 0x0A, OP_XOR, 0 }, /* 0xC6 */
    { 0xF0, 0xC8, OP_EQV, 0 }, /* 0xC7 */
    { 0xFA, 0xCC, OP_AND, 0 }, /* 0xC8 */
    { 0xFA, 0xCC, OP_EQV, 0 }, /* 0xC9 */
    { 0x60, 0xAA, OP_XOR, 0 }, /* 0xCA */
    { 0xF8, 0xCC, OP_EQV, 0 }, /* 0xCB */
    { 0, 0, OP_B, F_CHEAP }, /* 0xCC */
    { 0xCC, 0xFA, OP_ORC, 0 }, /* 0xCD */
    { 0xCC, 0x0A, OP_OR, 0 }, /* 0xCE */
    { 0xCC, 0xF0, OP_ORC, F_CHEAP }, /* 0xCF */
    { 0xF0, 0xDD, OP_AND, 0 }, /* 0xD0 */
    { 0xF0, 0xDE, OP_EQV, 0 }, /* 0xD1 */
    { 0xF0, 0x22, OP_XOR, 0 }, /* 0xD2 */
    { 0xE0, 0xCC, OP_EQV, 0 }, /* 0xD3 */
    { 0xF0, 0x24, OP_XOR, 0 }, /* 0xD4 */
    { 0xC0, 0xAA, OP_ORC, 0 }, /* 0xD5 */
    { 0xF0, 0x26, OP_XOR, 0 }, /* 0xD6 */
    { 0x3C, 0xAA, OP_NAND, 0 }, /* 0xD7 */
    { 0xF0, 0x28, OP_XOR, 0 }, /* 0xD8 */
    { 0xC0, 0x66, OP_ORC, 0 }, /* 0xD9 */
    { 0xC0, 0x5A, OP_OR, 0 }, /* 0xDA */
    { 0x5A, 0x3C, OP_ORC, 0 }, /* 0xDB */
    { 0x50, 0xCC, OP_OR, 0 }, /* 0xDC */
    { 0xCC, 0xAA, OP_ORC, F_CHEAP }, /* 0xDD */
    { 0x5A, 0xCC, OP_OR, 0 }, /* 0xDE */
    { 0xCC, 0xA0, OP_ORC, 0 }, /* 0xDF */
    { 0xF0, 0xEE, OP_AND, 0 }, /* 0xE0 */
    { 0xF0, 0xEE, OP_EQV, 0 }, /* 0xE1 */
    { 0x48, 0xAA, OP_XOR, 0 }, /* 0xE2 */
    { 0xF0, 0xEC, OP_EQV, 0 }, /* 0xE3 */
    { 0x28, 0xCC, OP_XOR, 0 }, /* 0xE4 */
    { 0xF0, 0xEA, OP_EQV, 0 }, /* 0xE5 */
    { 0xC0, 0x66, OP_OR, 0 }, /* 0xE6 */
    { 0x66, 0x3C, OP_ORC, 0 }, /* 0xE7 */
    { 0xF0, 0x18, OP_XOR, 0 }, /* 0xE8 */
    { 0xF0, 0xE6, OP_EQV, 0 }, /* 0xE9 */
    { 0xC0, 0xAA, OP_OR, 0 }, /* 0xEA */
    { 0xAA, 0x3C, OP_ORC, 0 }, /* 0xEB */
    { 0xA0, 0xCC, OP_OR, 0 }, /* 0xEC */
    { 0xCC, 0x5A, OP_ORC, 0 }, /* 0xED */
    { 0xCC, 0xAA, OP_OR, F_CHEAP }, /* 0xEE */
    { 0xCF, 0xAA, OP_OR, 0 }, /* 0xEF */
    { 0, 0, OP_A, F_CHEAP }, /* 0xF0 */
    { 0xF0, 0xEE, OP_ORC, 0 }, /* 0xF1 */
    { 0xF0, 0x22, OP_OR, 0 }, /* 0xF2 */
    { 0xF0, 0xCC, OP_ORC, F_CHEAP }, /* 0xF3 */
    { 0xF0, 0x44, OP_OR, 0 }, /* 0xF4 */
    { 0xF0, 0xAA, OP_ORC, F_CHEAP }, /* 0xF5 */
    { 0xF0, 0x66, OP_OR, 0 }, /* 0xF6 */
    { 0xF0, 0x88, OP_ORC, 0 }, /* 0xF7 */
    { 0xF0, 0x88, OP_OR, 0 }, /* 0xF8 */
    { 0xF0, 0x66, OP_ORC, 0 }, /* 0xF9 */
    { 0xF0, 0xAA, OP_OR, F_CHEAP }, /* 0xFA */
    { 0xF3, 0xAA, OP_OR, 0 }, /* 0xFB */
    { 0xF0, 0xCC, OP_OR, F_CHEAP }, /* 0xFC */
    { 0xF0, 0xDD, OP_OR, 0 }, /* 0xFD */
    { 0xF0, 0xEE, OP_OR, 0 }, /* 0xFE */
    { 0xF0, 0xF0, OP_EQV, F_CHEAP }, /* 0xFF */
};

typedef struct TernlogCtx_i64 {
    TCGv_i64 in[3];
    TCGv_i64 tmp[2];
} TernlogCtx_i64;

typedef void (*TernlogOpFn_i64)(TCGv_i64, TCGv_i64, TCGv_i64);

static const TernlogOpFn_i64 ternlog_ops_i64[] = {
    [OP_AND] = tcg_gen_and_i64,
    [OP_OR] = tcg_gen_or_i64,
    [OP_XOR] = tcg_gen_xor_i64,
    [OP_ANDC] = tcg_gen_andc_i64,
    [OP_ORC] = tcg_gen_orc_i64,
    [OP_NAND] = tcg_gen_nand_i64,
    [OP_NOR] = tcg_gen_nor_i64,
    [OP_EQV] = tcg_gen_eqv_i64,
};

static TCGv_i64 ternlog_alloc_temp_i64(TernlogCtx_i64 *c, int *n_temps)
{
    int slot = (*n_temps)++;

    g_assert(slot < ARRAY_SIZE(c->tmp));
    if (!c->tmp[slot]) {
        c->tmp[slot] = tcg_temp_new_i64();
    }
    return c->tmp[slot];
}

/*
 * Return a value that holds the function IMM, trying to use DEST for
 * temporaries if possible.  Use temporaries starting at *N_TEMPS and, on
 * return, leave *N_TEMPS incremented if the result is in a temporary.
 */
static TCGv_i64 ternlog_eval_i64(TernlogCtx_i64 *c, uint8_t imm,
                                 TCGv_i64 dest, int *n_temps)
{
    const TernlogNode *n = &ternlog_nodes[imm];
    int n_temps_start = *n_temps;
    TCGv_i64 x, y;

    if (n->op >= OP_A) {
        return c->in[n->op - OP_A];
    }

    /*
     * After emitting our op the operands are dead, so the result register
     * can be used as a temporary.  Use DEST for the right operand unless
     * it is already the left operand and would be overwritten.
     */
    x = ternlog_eval_i64(c, n->left, NULL, n_temps);
    y = ternlog_eval_i64(c, n->right, x == dest ? NULL : dest, n_temps);
    *n_temps = n_temps_start;

    if (!dest) {
        dest = ternlog_alloc_temp_i64(c, n_temps);
    }
    if (x == y && n->op == OP_NAND) {
        /* Negated variable */
        tcg_gen_not_i64(dest, x);
    } else {
        ternlog_ops_i64[n->op](dest, x, y);
    }
    return dest;
}

void tcg_gen_ternlog_i64(TCGv_i64 d, TCGv_i64 a, TCGv_i64 b, TCGv_i64 c,
                         uint8_t imm)
{
    TernlogCtx_i64 ctx = { .in = { a, b, c } };
    int n_temps = 0;
    TCGv_i64 r;

    if (imm == 0x00 || imm == 0xff) {
        tcg_gen_movi_i64(d, imm ? -1 : 0);
        return;
    }

    r = ternlog_eval_i64(&ctx, imm, d, &n_temps);
    /* R is not D if the function is one of A, B, C.  */
    tcg_gen_mov_i64(d, r);

    for (int i = 0; i < ARRAY_SIZE(ctx.tmp); i++) {
        if (ctx.tmp[i]) {
            tcg_temp_free_i64(ctx.tmp[i]);
        }
    }
}

typedef struct TernlogCtx_vec {
    TCGv_vec d;
    TCGv_vec in[3];
    TCGv_vec tmp[2];
    unsigned vece;
} TernlogCtx_vec;

typedef void (*TernlogOpFn_vec)(unsigned, TCGv_vec, TCGv_vec, TCGv_vec);

static const TernlogOpFn_vec ternlog_ops_vec[] = {
    [OP_AND] = tcg_gen_and_vec,
    [OP_OR] = tcg_gen_or_vec,
    [OP_XOR] = tcg_gen_xor_vec,
    [OP_ANDC] = tcg_gen_andc_vec,
    [OP_ORC] = tcg_gen_orc_vec,
    [OP_NAND] = tcg_gen_nand_vec,
    [OP_NOR] = tcg_gen_nor_vec,
    [OP_EQV] = tcg_gen_eqv_vec,
};

static TCGv_vec ternlog_alloc_temp_vec(TernlogCtx_vec *c, int *n_temps)
{
    int slot = (*n_temps)++;

    g_assert(slot < ARRAY_SIZE(c->tmp));
    if (!c->tmp[slot]) {
        c->tmp[slot] = tcg_temp_new_vec_matching(c->d);
    }
    return c->tmp[slot];
}

/*
 * Return a value that holds the function IMM, trying to use DEST for
 * temporaries if possible.  Use temporaries starting at *N_TEMPS and, on
 * return, leave *N_TEMPS incremented if the result is in a temporary.
 */
static TCGv_vec ternlog_eval_vec(TernlogCtx_vec *c, uint8_t imm,
                                 TCGv_vec dest, int *n_temps)
{
    const TernlogNode *n = &ternlog_nodes[imm];
    int n_temps_start = *n_temps;
    TCGv_vec x, y;

    if (n->op >= OP_A) {
        return c->in[n->op - OP_A];
    }

    /*
     * After emitting our op the operands are dead, so the result register
     * can be used as a temporary.  Use DEST for the right operand unless
     * it is already the left operand and would be overwritten.
     */
    x = ternlog_eval_vec(c, n->left, NULL, n_temps);
    y = ternlog_eval_vec(c, n->right, x == dest ? NULL : dest, n_temps);
    *n_temps = n_temps_start;

    if (!dest) {
        dest = ternlog_alloc_temp_vec(c, n_temps);
    }
    if (x == y && n->op == OP_NAND) {
        /* Negated variable */
        tcg_gen_not_vec(c->vece, dest, x);
    } else {
        ternlog_ops_vec[n->op](c->vece, dest, x, y);
    }
    return dest;
}

void tcg_gen_ternlog_vec(unsigned vece, TCGv_vec d, TCGv_vec a, TCGv_vec b,
                         TCGv_vec c, uint8_t imm)
{
    TernlogCtx_vec ctx = { .vece = vece, .d = d, .in = { a, b, c } };
    int n_temps = 0;
    TCGv_vec r;

    /* Cases that are better implemented without logical operations.  */
    switch (imm) {
    case 0x00:
    case 0xff:
        tcg_gen_dupi_vec(vece, d, imm ? -1 : 0);
        return;
    case 0xca: /* A ? B : C */
        tcg_gen_bitsel_vec(vece, d, a, b, c);
        return;
    case 0xac: /* A ? C : B */
        tcg_gen_bitsel_vec(vece, d, a, c, b);
        return;
    case 0xe2: /* B ? A : C */
        tcg_gen_bitsel_vec(vece, d, b, a, c);
        return;
    case 0xb8: /* B ? C : A */
        tcg_gen_bitsel_vec(vece, d, b, c, a);
        return;
    case 0xe4: /* C ? A : B */
        tcg_gen_bitsel_vec(vece, d, c, a, b);
        return;
    case 0xd8: /* C ? B : A */
        tcg_gen_bitsel_vec(vece, d, c, b, a);
        return;
    }

    /*
     * F_CHEAP means a single operation suffices, which is never worse than a
     * native ternlog instruction.
     */
    if (TCG_TARGET_HAS_ternlog_vec && !(ternlog_nodes[imm].flags & F_CHEAP)) {
        TCGTemp *dt = tcgv_vec_temp(d);
        TCGTemp *at = tcgv_vec_temp(a);
        TCGTemp *bt = tcgv_vec_temp(b);
        TCGTemp *ct = tcgv_vec_temp(c);
        TCGType type = dt->base_type;

        tcg_debug_assert(at->base_type >= type);
        tcg_debug_assert(bt->base_type >= type);
        tcg_debug_assert(ct->base_type >= type);
        vec_gen_5(INDEX_op_ternlog_vec, type, MO_8, temp_arg(dt),
                  temp_arg(at), temp_arg(bt), temp_arg(ct), imm);
        return;
    }

    r = ternlog_eval_vec(&ctx, imm, d, &n_temps);
    /* R is not D if the function is one of A, B, C.  */
    tcg_gen_mov_vec(d, r);

    for (int i = 0; i < ARRAY_SIZE(ctx.tmp); i++) {
        if (ctx.tmp[i]) {
            tcg_temp_free_vec(ctx.tmp[i]);
        }
    }
}

static void gen_ternlog_i64(TCGv_i64 d, TCGv_i64 a, TCGv_i64 b, TCGv_i64 c,
                            int64_t imm)
{
    tcg_gen_ternlog_i64(d, a, b, c, imm);
}

static void gen_ternlog_vec(unsigned vece, TCGv_vec d, TCGv_vec a, TCGv_vec b,
                            TCGv_vec c, int64_t imm)
{
    tcg_gen_ternlog_vec(vece, d, a, b, c, imm);
}

void tcg_gen_gvec_ternlog(uint32_t dofs, uint32_t aofs, uint32_t bofs,
                          uint32_t cofs, uint32_t oprsz, uint32_t maxsz,
                          uint8_t imm)
{
    static const GVecGen4i g = {
        .fni8 = gen_ternlog_i64,
        .fniv = gen_ternlog_vec,
        .vece = MO_64
    };

    tcg_gen_gvec_4i(dofs, aofs, bofs, cofs, oprsz, maxsz, imm, &g);
}
