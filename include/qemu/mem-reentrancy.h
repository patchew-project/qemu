/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef QEMU_MEM_REENTRANCY_H
#define QEMU_MEM_REENTRANCY_H 1

typedef struct MemReentrancyGuard {
    bool engaged_in_io;
} MemReentrancyGuard;

/**
 * engage_reentrancy_guard: Engage the guard and return its previous state
 * @g: guard
 *
 * Engage the specified reentrancy guard, returning whatever
 * its previous status was. If this function returns true, then the
 * owner of the guard was already performing an IO or similar operation.
 * The caller will probably want to log or trace this, and may wish
 * to ignore or fail its action rather than calling into the device.
 */
static inline bool engage_reentrancy_guard(MemReentrancyGuard *g)
{
    bool prev = g->engaged_in_io;
    g->engaged_in_io = true;
    return prev;
}

/**
 * restore_reentrancy_guard: Restore guard to its previous state
 * @g: guard
 8 @prev: previous status (returned by engage_reentrancy_guard())
 *
 * Return the reentrancy guard to the state it had before
 * engage_reentrancy_guard() was called.
 */
static inline void restore_reentrancy_guard(MemReentrancyGuard *g, bool prev)
{
    g->engaged_in_io = prev;
}

#endif
