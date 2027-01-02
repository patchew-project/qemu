/*
 * Check that aio_notify() can still wake the main loop after a vCPU thread has
 * run aio_poll() on the main loop's AioContext.
 *
 * A vCPU thread does that when a device model does synchronous block I/O, such
 * as a write to pflash, while the main loop sleeps in ppoll().  To keep timing
 * out of it, one thread plays both parts here, and polls the main loop's fds to
 * see whether ppoll() would return.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/aio.h"
#include "qemu/main-loop.h"

enum { MAX_FDS = 16, WAKE_TIMEOUT_MS = 1000 };

static void nop(void *opaque)
{
}

static void test_lost_wakeup(void)
{
    AioContext *ctx = qemu_get_aio_context();
    GMainContext *main_context = g_main_context_default();
    QEMUBH *bh = aio_bh_new(ctx, nop, NULL);
    GPollFD fds[MAX_FDS];
    int nfds, priority, timeout;

    while (g_main_context_iteration(main_context, false)) {
        /* Finish what initialization left to do */
    }

    /* The main loop prepares to sleep, and has no reason to wake */
    g_assert_true(g_main_context_acquire(main_context));
    g_main_context_prepare(main_context, &priority);
    nfds = g_main_context_query(main_context, priority, &timeout, fds, MAX_FDS);
    g_assert_cmpint(nfds, <=, MAX_FDS);
    g_assert_cmpint(timeout, ==, -1);
    g_assert_cmpint(g_poll(fds, nfds, 0), ==, 0);

    /* Something notifies it, but a vCPU thread handles that first */
    qemu_bh_schedule(bh);
    g_assert_cmpint(g_poll(fds, nfds, WAKE_TIMEOUT_MS), >, 0);
    aio_poll(ctx, true);

    /* The main loop may have slept through that, but not through this */
    qemu_bh_schedule(bh);
    g_assert_cmpint(g_poll(fds, nfds, WAKE_TIMEOUT_MS), >, 0);

    if (g_main_context_check(main_context, priority, fds, nfds)) {
        g_main_context_dispatch(main_context);
    }
    g_main_context_release(main_context);
    qemu_bh_delete(bh);
}

int main(int argc, char **argv)
{
    qemu_init_main_loop(&error_fatal);
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/aio/lost-wakeup", test_lost_wakeup);
    return g_test_run();
}
