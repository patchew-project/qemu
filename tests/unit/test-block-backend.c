/*
 * BlockBackend tests
 *
 * Copyright (c) 2017 Kevin Wolf <kwolf@redhat.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "qemu/osdep.h"
#include "block/block_int.h"
#include "system/block-backend.h"
#include "qapi/error.h"
#include "qemu/main-loop.h"

static void test_drain_aio_error_flush_cb(void *opaque, int ret)
{
    bool *completed = opaque;

    g_assert(ret == -ENOMEDIUM);
    *completed = true;
}

static void test_drain_aio_error(void)
{
    BlockBackend *blk = blk_new(qemu_get_aio_context(),
                                BLK_PERM_ALL, BLK_PERM_ALL);
    BlockAIOCB *acb;
    bool completed = false;

    acb = blk_aio_flush(blk, test_drain_aio_error_flush_cb, &completed);
    g_assert(acb != NULL);
    g_assert(completed == false);

    blk_drain(blk);
    g_assert(completed == true);

    blk_unref(blk);
}

static void test_drain_all_aio_error(void)
{
    BlockBackend *blk = blk_new(qemu_get_aio_context(),
                                BLK_PERM_ALL, BLK_PERM_ALL);
    BlockAIOCB *acb;
    bool completed = false;

    acb = blk_aio_flush(blk, test_drain_aio_error_flush_cb, &completed);
    g_assert(acb != NULL);
    g_assert(completed == false);

    blk_drain_all();
    g_assert(completed == true);

    blk_unref(blk);
}

typedef struct BDRVTestFUAState {
    int write_count;
    int flush_count;
    bool inject_flush_error;
} BDRVTestFUAState;

static int64_t coroutine_fn bdrv_test_fua_co_getlength(BlockDriverState *bs)
{
    return 65536;
}

static void bdrv_test_fua_refresh_limits(BlockDriverState *bs, Error **errp)
{
    bs->bl.request_alignment = 512;
}

static int coroutine_fn bdrv_test_fua_co_preadv(BlockDriverState *bs,
                                               int64_t offset, int64_t bytes,
                                               QEMUIOVector *qiov,
                                               BdrvRequestFlags flags)
{
    qemu_iovec_memset(qiov, 0, 0, bytes);
    return 0;
}

static int coroutine_fn bdrv_test_fua_co_pwritev(BlockDriverState *bs,
                                                int64_t offset, int64_t bytes,
                                                QEMUIOVector *qiov,
                                                BdrvRequestFlags flags)
{
    BDRVTestFUAState *s = bs->opaque;

    g_assert(!(flags & BDRV_REQ_FUA));
    s->write_count++;
    return 0;
}

static int coroutine_fn bdrv_test_fua_co_pwrite_zeroes(BlockDriverState *bs,
                                                       int64_t offset,
                                                       int64_t bytes,
                                                       BdrvRequestFlags flags)
{
    BDRVTestFUAState *s = bs->opaque;

    g_assert(!(flags & BDRV_REQ_FUA));
    s->write_count++;
    return 0;
}

static int coroutine_fn bdrv_test_fua_co_flush_to_disk(BlockDriverState *bs)
{
    BDRVTestFUAState *s = bs->opaque;

    s->flush_count++;
    return s->inject_flush_error ? -EIO : 0;
}

static BlockDriver bdrv_test_fua = {
    .format_name            = "test-fua",
    .instance_size          = sizeof(BDRVTestFUAState),
    .bdrv_co_getlength      = bdrv_test_fua_co_getlength,
    .bdrv_refresh_limits    = bdrv_test_fua_refresh_limits,
    .bdrv_co_preadv         = bdrv_test_fua_co_preadv,
    .bdrv_co_pwritev        = bdrv_test_fua_co_pwritev,
    .bdrv_co_pwrite_zeroes  = bdrv_test_fua_co_pwrite_zeroes,
    .bdrv_co_flush_to_disk  = bdrv_test_fua_co_flush_to_disk,
    .bdrv_child_perm        = bdrv_default_perms,
};

static BlockDriver bdrv_test_fua_no_zero = {
    .format_name            = "test-fua-no-zero",
    .instance_size          = sizeof(BDRVTestFUAState),
    .bdrv_co_getlength      = bdrv_test_fua_co_getlength,
    .bdrv_refresh_limits    = bdrv_test_fua_refresh_limits,
    .bdrv_co_preadv         = bdrv_test_fua_co_preadv,
    .bdrv_co_pwritev        = bdrv_test_fua_co_pwritev,
    .bdrv_co_flush_to_disk  = bdrv_test_fua_co_flush_to_disk,
    .bdrv_child_perm        = bdrv_default_perms,
};

static void test_emulate_fua_flush(void)
{
    BlockBackend *blk;
    BlockDriverState *bs;
    BDRVTestFUAState *s;
    uint8_t buf[8192] = { 0 };
    int ret;

    blk = blk_new(qemu_get_aio_context(), BLK_PERM_ALL, BLK_PERM_ALL);
    bs = bdrv_new_open_driver(&bdrv_test_fua, "fua-node", BDRV_O_RDWR,
                              &error_abort);
    s = bs->opaque;
    blk_insert_bs(blk, bs, &error_abort);
    bdrv_unref(bs);

    /*
     * A write with BDRV_REQ_FUA on a driver without native FUA support must
     * flush even when flushed_gen == write_gen prior to the write.
     */
    ret = blk_pwrite(blk, 0, 512, buf, BDRV_REQ_FUA);
    g_assert_cmpint(ret, ==, 0);
    g_assert_cmpint(s->write_count, ==, 1);
    g_assert_cmpint(s->flush_count, ==, 1);

    /* A subsequent explicit flush has no new writes to flush. */
    ret = blk_flush(blk);
    g_assert_cmpint(ret, ==, 0);
    g_assert_cmpint(s->flush_count, ==, 1);

    /* Write zeroes with BDRV_REQ_FUA must also flush reliably. */
    ret = blk_pwrite_zeroes(blk, 0, 512, BDRV_REQ_FUA);
    g_assert_cmpint(ret, ==, 0);
    g_assert_cmpint(s->write_count, ==, 2);
    g_assert_cmpint(s->flush_count, ==, 2);

    /* Follow-up flush must remain a no-op. */
    ret = blk_flush(blk);
    g_assert_cmpint(ret, ==, 0);
    g_assert_cmpint(s->flush_count, ==, 2);

    /* A request exceeding max_transfer splits writes but flushes once. */
    bs->bl.max_transfer = 4096;
    ret = blk_pwrite(blk, 0, sizeof(buf), buf, BDRV_REQ_FUA);
    g_assert_cmpint(ret, ==, 0);
    g_assert_cmpint(s->write_count, ==, 4);
    g_assert_cmpint(s->flush_count, ==, 3);

    /* Unaligned write (padding RMW) with FUA must still flush. */
    ret = blk_pwrite(blk, 100, 100, buf, BDRV_REQ_FUA);
    g_assert_cmpint(ret, ==, 0);
    g_assert_cmpint(s->write_count, ==, 5);
    g_assert_cmpint(s->flush_count, ==, 4);

    /* Flush error is propagated and does not mark write_gen as flushed. */
    s->inject_flush_error = true;
    ret = blk_pwrite(blk, 0, 512, buf, BDRV_REQ_FUA);
    g_assert_cmpint(ret, ==, -EIO);
    g_assert_cmpint(s->flush_count, ==, 5);

    s->inject_flush_error = false;
    ret = blk_flush(blk);
    g_assert_cmpint(ret, ==, 0);
    g_assert_cmpint(s->flush_count, ==, 6);

    blk_unref(blk);

    /* Write zeroes falling back to pwritev with FUA must flush once. */
    blk = blk_new(qemu_get_aio_context(), BLK_PERM_ALL, BLK_PERM_ALL);
    bs = bdrv_new_open_driver(&bdrv_test_fua_no_zero, "fua-no-zero",
                              BDRV_O_RDWR, &error_abort);
    s = bs->opaque;
    bs->bl.max_transfer = 4096;
    blk_insert_bs(blk, bs, &error_abort);
    bdrv_unref(bs);

    ret = blk_pwrite_zeroes(blk, 0, sizeof(buf), BDRV_REQ_FUA);
    g_assert_cmpint(ret, ==, 0);
    g_assert_cmpint(s->write_count, ==, 2);
    g_assert_cmpint(s->flush_count, ==, 1);

    ret = blk_flush(blk);
    g_assert_cmpint(ret, ==, 0);
    g_assert_cmpint(s->flush_count, ==, 1);

    blk_unref(blk);

    /* With BDRV_O_NO_FLUSH, FUA writes and zeroes must not flush to disk. */
    blk = blk_new(qemu_get_aio_context(), BLK_PERM_ALL, BLK_PERM_ALL);
    bs = bdrv_new_open_driver(&bdrv_test_fua, "fua-no-flush",
                              BDRV_O_RDWR | BDRV_O_NO_FLUSH, &error_abort);
    s = bs->opaque;
    blk_insert_bs(blk, bs, &error_abort);
    bdrv_unref(bs);

    ret = blk_pwrite(blk, 0, 512, buf, BDRV_REQ_FUA);
    g_assert_cmpint(ret, ==, 0);
    ret = blk_pwrite_zeroes(blk, 0, 512, BDRV_REQ_FUA);
    g_assert_cmpint(ret, ==, 0);
    g_assert_cmpint(s->write_count, ==, 2);
    g_assert_cmpint(s->flush_count, ==, 0);

    blk_unref(blk);
}

int main(int argc, char **argv)
{
    bdrv_init();
    qemu_init_main_loop(&error_abort);

    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/block-backend/drain_aio_error", test_drain_aio_error);
    g_test_add_func("/block-backend/drain_all_aio_error",
                    test_drain_all_aio_error);
    g_test_add_func("/block-backend/emulate_fua_flush",
                    test_emulate_fua_flush);

    return g_test_run();
}
