/*
 * QEMU base architecture bit definitions
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef QEMU_BASE_ARCH_DEFS_H
#define QEMU_BASE_ARCH_DEFS_H

#include "qapi/qapi-types-machine.h"

/* Takes an integer value for SYS_EMU_TARGET_xxx constant */
#define QEMU_ARCH_BIT(target) (1ULL << (target))

#define _QEMU_ARCH_1(a) QEMU_ARCH_BIT(SYS_EMU_TARGET_##a)
#define _QEMU_ARCH_2(a, ...) (_QEMU_ARCH_1(a) | _QEMU_ARCH_1(__VA_ARGS__))
#define _QEMU_ARCH_3(a, ...) (_QEMU_ARCH_1(a) | _QEMU_ARCH_2(__VA_ARGS__))
#define _QEMU_ARCH_4(a, ...) (_QEMU_ARCH_1(a) | _QEMU_ARCH_3(__VA_ARGS__))
#define _QEMU_ARCH_5(a, ...) (_QEMU_ARCH_1(a) | _QEMU_ARCH_4(__VA_ARGS__))
#define _QEMU_ARCH_6(a, ...) (_QEMU_ARCH_1(a) | _QEMU_ARCH_5(__VA_ARGS__))
#define _QEMU_ARCH_7(a, ...) (_QEMU_ARCH_1(a) | _QEMU_ARCH_6(__VA_ARGS__))
#define _QEMU_ARCH_8(a, ...) (_QEMU_ARCH_1(a) | _QEMU_ARCH_7(__VA_ARGS__))

#define _QEMU_ARCH_SELECT(_1, _2, _3, _4, _5, _6, _7, _8, NAME, ...) NAME

/* Takes a list of SYS_EMU_TARGET_ suffixes */
#define QEMU_ARCH(...) \
    (_QEMU_ARCH_SELECT(__VA_ARGS__, \
                       _QEMU_ARCH_8, _QEMU_ARCH_7, \
                       _QEMU_ARCH_6, _QEMU_ARCH_5, \
                       _QEMU_ARCH_4, _QEMU_ARCH_3, \
                       _QEMU_ARCH_2, _QEMU_ARCH_1)(__VA_ARGS__))

enum {
    QEMU_ARCH_ALPHA =       QEMU_ARCH_BIT(SYS_EMU_TARGET_ALPHA),
    QEMU_ARCH_ARM =         QEMU_ARCH_BIT(SYS_EMU_TARGET_ARM) |
                            QEMU_ARCH_BIT(SYS_EMU_TARGET_AARCH64),
    QEMU_ARCH_I386 =        QEMU_ARCH_BIT(SYS_EMU_TARGET_I386) |
                            QEMU_ARCH_BIT(SYS_EMU_TARGET_X86_64),
    QEMU_ARCH_M68K =        QEMU_ARCH_BIT(SYS_EMU_TARGET_M68K),
    QEMU_ARCH_MICROBLAZE =  QEMU_ARCH_BIT(SYS_EMU_TARGET_MICROBLAZE),
    QEMU_ARCH_MIPS =        QEMU_ARCH_BIT(SYS_EMU_TARGET_MIPS) |
                            QEMU_ARCH_BIT(SYS_EMU_TARGET_MIPSEL) |
                            QEMU_ARCH_BIT(SYS_EMU_TARGET_MIPS64) |
                            QEMU_ARCH_BIT(SYS_EMU_TARGET_MIPS64EL),
    QEMU_ARCH_PPC =         QEMU_ARCH_BIT(SYS_EMU_TARGET_PPC) |
                            QEMU_ARCH_BIT(SYS_EMU_TARGET_PPC64),
    QEMU_ARCH_S390X =       QEMU_ARCH_BIT(SYS_EMU_TARGET_S390X),
    QEMU_ARCH_SH4 =         QEMU_ARCH_BIT(SYS_EMU_TARGET_SH4) |
                            QEMU_ARCH_BIT(SYS_EMU_TARGET_SH4EB),
    QEMU_ARCH_SPARC =       QEMU_ARCH_BIT(SYS_EMU_TARGET_SPARC) |
                            QEMU_ARCH_BIT(SYS_EMU_TARGET_SPARC64),
    QEMU_ARCH_XTENSA =      QEMU_ARCH_BIT(SYS_EMU_TARGET_XTENSA) |
                            QEMU_ARCH_BIT(SYS_EMU_TARGET_XTENSAEB),
    QEMU_ARCH_OR1K =        QEMU_ARCH_BIT(SYS_EMU_TARGET_OR1K),
    QEMU_ARCH_TRICORE =     QEMU_ARCH_BIT(SYS_EMU_TARGET_TRICORE),
    QEMU_ARCH_HPPA =        QEMU_ARCH_BIT(SYS_EMU_TARGET_HPPA),
    QEMU_ARCH_RISCV =       QEMU_ARCH_BIT(SYS_EMU_TARGET_RISCV32) |
                            QEMU_ARCH_BIT(SYS_EMU_TARGET_RISCV64),
    QEMU_ARCH_RX =          QEMU_ARCH_BIT(SYS_EMU_TARGET_RX),
    QEMU_ARCH_AVR =         QEMU_ARCH_BIT(SYS_EMU_TARGET_AVR),
    QEMU_ARCH_HEXAGON =     QEMU_ARCH_BIT(SYS_EMU_TARGET_HEXAGON),
    QEMU_ARCH_LOONGARCH =   QEMU_ARCH_BIT(SYS_EMU_TARGET_LOONGARCH64),
    QEMU_ARCH_ALL =         QEMU_ARCH_BIT(SYS_EMU_TARGET__MAX) - 1,
};

/* Keep target-specific masks within qemu_opt_set_number()'s int64_t range. */
QEMU_BUILD_BUG_ON(SYS_EMU_TARGET__MAX > 63);

/**
 * qemu_arch_available:
 * @arch_bitmask: bitmask of QEMU_ARCH_* constants
 *
 * Return whether the current target architecture is contained in @arch_bitmask
 */
bool qemu_arch_available(uint64_t arch_bitmask);

#endif
