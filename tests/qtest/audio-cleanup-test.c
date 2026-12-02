/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "libqtest.h"

static void test_wav_cleanup_on_quit(void)
{
    g_autofree char *path = g_build_filename(g_get_tmp_dir(),
                                             "qtest-audio-cleanup-XXXXXX",
                                             NULL);
    g_autofree char *data = NULL;
    gsize size = 0;
    QTestState *qts;
    int fd;

    fd = g_mkstemp(path);
    g_assert_cmpint(fd, >=, 0);
    close(fd);

    qts = qtest_initf("-M pc -nodefaults -S "
                      "-audiodev wav,id=wav0,path=%s "
                      "-device AC97,audiodev=wav0",
                      path);
    qtest_qmp_assert_success(qts, "{'execute':'quit'}");
    qtest_wait_qemu(qts);
    qtest_quit(qts);

    g_assert_true(g_file_get_contents(path, &data, &size, NULL));
    g_assert_cmpuint(size, ==, 44);
    g_assert_cmpmem(data, 4, "RIFF", 4);
    g_assert_cmpuint(ldl_le_p(data + 4), ==, 36);
    g_assert_cmpmem(data + 8, 4, "WAVE", 4);
    g_assert_cmpmem(data + 12, 4, "fmt ", 4);
    g_assert_cmpmem(data + 36, 4, "data", 4);
    g_assert_cmpuint(ldl_le_p(data + 40), ==, 0);

    g_assert_cmpint(g_unlink(path), ==, 0);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    if (qtest_has_machine("pc") && qtest_has_device("AC97")) {
        qtest_add_func("/audio-cleanup/wav-quit", test_wav_cleanup_on_quit);
    }

    return g_test_run();
}
