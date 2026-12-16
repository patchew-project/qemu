/*
 * QEMU base architecture bit definitions
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef QEMU_BASE_ARCH_DEFS_H
#define QEMU_BASE_ARCH_DEFS_H

#include "qapi/qapi-types-machine.h"

#define QEMU_ARCH_BIT(target) (1ULL << (target))
#define QEMU_ARCH(name) QEMU_ARCH_BIT(SYS_EMU_TARGET_ ## name)
#define QEMU_ARCH_ALL (QEMU_ARCH_BIT(SYS_EMU_TARGET__MAX) - 1)

/* Keep target-specific masks within qemu_opt_set_number()'s int64_t range. */
QEMU_BUILD_BUG_ON(SYS_EMU_TARGET__MAX > 63);

/**
 * qemu_arch_available:
 * @arch_bitmask: bitmask of QEMU_ARCH(...) constants
 *
 * Return whether the current target architecture is contained in @arch_bitmask
 */
bool qemu_arch_available(uint64_t arch_bitmask);

#endif
