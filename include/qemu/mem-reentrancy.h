/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef QEMU_MEM_REENTRANCY_H
#define QEMU_MEM_REENTRANCY_H 1

typedef struct MemReentrancyGuard MemReentrancyGuard;

struct MemReentrancyGuard {
    MemReentrancyGuard *other;
    bool internal_engaged_in_io;
};

/*
 * Utility routine to find the real guard (i.e. to resolve a possible
 * aliased guard); this is the one whose internal_engaged_in_io flag
 * is actually in use. Not intended for use by functions outside this
 * header file.
 */
static inline MemReentrancyGuard *resolve_reentrancy_guard(MemReentrancyGuard *g)
{
    if (g->other) {
        g = g->other;
    }
    return g;
}

/**
 * link_reentrancy_guard: Make a reentrancy guard link to another
 * @this: guard to make into a link
 * @other: guard to link it to
 *
 * If a device is composed of an outer wrapper which owns another
 * device that does most operations, there are two MemReentrancyGuard
 * structs, one for the outer wrapper and one for the inner device
 * it owns. (Examples of this include the xhci USB controller where
 * an outer TYPE_XHCI_PCI device wrapper owns a TYPE_XHCI device
 * which does all the work, and virtio where the PCI device itself
 * is the "transport" device separate from the backend device.)
 * If different parts of the system disagree about which guard to use,
 * this can result in reentrant operations being permitted when they
 * should not be. Linking the two guards together means that there is
 * only one flag of whether the guard is engaged, which is used
 * regardless of which MemReentrancyGuard is passed to the
 * engage_reentrancy_guard() and restore_reentrancy_guard() functions.
 *
 * For simplicity, this API permits only single links to be created
 * (enforced by assertions): neither @this nor @other can be already
 * linked to a third guard.
 *
 * The @other guard must have a lifetime at least as long as @this
 * (that is, any code using @this must be able to rely on @other
 * still being around). Generally this means that you want @this
 * to be the inner part and @other the outer. If the two parts
 * are destroyed separately, use unlink_reentrancy_guard(@this)
 * before destroying @other.
 */
static inline void link_reentrancy_guard(MemReentrancyGuard *this,
                                         MemReentrancyGuard *other)
{
    assert(!this->other);
    assert(!other->other);
    this->other = other;
}

/**
 * unlink_reentrancy_guard: Unlink a reentrancy guard
 * @this: guard to unlink
 *
 * Undo the effect of link_reentrancy_gurd(@this, other), so that
 * after @other is destroyed, attempts to use @this won't use it.
 */
static inline void unlink_reentrancy_guard(MemReentrancyGuard *this)
{
    this->other = NULL;
}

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
    bool prev;

    g = resolve_reentrancy_guard(g);
    prev = g->internal_engaged_in_io;
    g->internal_engaged_in_io = true;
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
    g = resolve_reentrancy_guard(g);
    g->internal_engaged_in_io = prev;
}

/**
 * check_reentrancy_guard: Check current state of guard
 * @g: guard
 *
 * Return the current state of the guard.
 */
static inline bool check_reentrancy_guard(MemReentrancyGuard *g)
{
    g = resolve_reentrancy_guard(g);
    return g->internal_engaged_in_io;
}

#endif
