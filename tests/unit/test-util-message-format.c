/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "qemu/osdep.h"
#include "qemu/message-format.h"
#include "qemu/location.h"
#include "qemu/error-report.h"


/*
 * functions we "mock" override to give predictable
 * output for testing
 */
GDateTime *g_date_time_new_now_utc(void)
{
    return g_date_time_new_from_unix_utc(872835240);
}


static bool emptyprgname;
const char *g_get_prgname(void)
{
    return emptyprgname ? NULL : "skynet";
}


int qemu_get_thread_id(void)
{
    return 1000;
}


int getpid(void)
{
    return 9003;
}


static void str_write(void *opaque, const char *buf, size_t len)
{
    GString *str = (GString *)opaque;
    g_string_append_len(str, buf, len);
}


static void test_util_message_format_null(void)
{
    g_autoptr(GString) str = g_string_new(NULL);
    g_autoptr(QMessageFormat) format =
        qmessage_format_new_from_string(NULL, &error_abort);

    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);

    g_assert_cmpstr(str->str, ==, "");
}


static void test_util_message_format_empty(void)
{
    g_autoptr(GString) str = g_string_new(NULL);
    g_autoptr(QMessageFormat) format =
        qmessage_format_new_from_string("", &error_abort);

    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);

    g_assert_cmpstr(str->str, ==, "");
}


static void test_util_message_format_literal(void)
{
    g_autoptr(GString) str = g_string_new(NULL);
    g_autoptr(QMessageFormat) format =
        qmessage_format_new_from_string("Test", &error_abort);

    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);

    g_assert_cmpstr(str->str, ==, "Test");
}


static void test_util_message_format_variable(void)
{
    g_autoptr(GString) str = g_string_new(NULL);
    g_autoptr(QMessageFormat) format =
        qmessage_format_new_from_string("{progname}", &error_abort);

    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);

    g_assert_cmpstr(str->str, ==, "skynet");
}


static void test_util_message_format_expression(void)
{
    g_autoptr(GString) str = g_string_new(NULL);
    g_autoptr(QMessageFormat) format =
        qmessage_format_new_from_string(
            "Test at {location}{?{location}: OK}{!{location}<unset> NOT OK}!",
            &error_abort);

    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);
    loc_set_file("demo.c", 100);
    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);
    loc_set_none();

    g_assert_cmpstr(str->str, ==,
                    "Test at <unset> NOT OK!Test at demo.c:100: OK!");
}


static void test_util_message_format_bad(void)
{
    const char *badformats[] = {
         /* regular placeholder, no final closing '}' */
        "{message",
        /* conditional placeholder, missing inner opening '{' */
        "{?message",
        /* conditional placeholder, missing inner closing '}' */
        "{?some{message",
        /* conditional placeholder, missing inner opening '{' */
        "{?some\\{message",
        /* conditional placeholder, missing final closing '}' */
        "{?some{message}\\}",
        /* conditional placeholder, missing final closing '}' */
        "{?some{message}some\\}",
        /* unknown variable name */
        "{bogus}",
    };
    size_t i;
    for (i = 0; i < G_N_ELEMENTS(badformats); i++) {
        Error *local_err = NULL;
        QMessageFormat *format;
        g_test_message("Check '%s'", badformats[i]);
        format = qmessage_format_new_from_string(badformats[i], &local_err);
        g_assert(local_err != NULL);
        g_assert(format == NULL);
        error_free(local_err);
    }
}


static void test_util_message_format_escapes(void)
{
    g_autoptr(GString) str = g_string_new(NULL);
    g_autoptr(QMessageFormat) format =
        qmessage_format_new_from_string(
            "Test: {progname}{?{progname}\\\\\\}\\\\}!", &error_abort);

    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);

    g_assert_cmpstr(str->str, ==, "Test: skynet\\}\\!");
}


static void test_util_message_format_nested(void)
{
    g_autoptr(GString) str = g_string_new(NULL);
    g_autoptr(QMessageFormat) format =
        qmessage_format_new_from_string(
            "{timestamp}: {progname}{?{progname}:"
            "{!{location} }}{location}{?{location}: }OK",
            &error_abort);

    emptyprgname = true;
    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);
    loc_set_file("demo.c", 100);
    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);
    loc_set_none();
    emptyprgname = false;
    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);
    loc_set_file("demo.c", 100);
    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);
    loc_set_none();

    g_assert_cmpstr(str->str, ==,
                    "1997-08-29T06:14:00Z: OK"
                    "1997-08-29T06:14:00Z: demo.c:100: OK"
                    "1997-08-29T06:14:00Z: skynet: OK"
                    "1997-08-29T06:14:00Z: skynet:demo.c:100: OK");
}


static void test_util_message_format_everything(void)
{
    const char *const locargv[] = { "testprog", "-device", "t100" };
    g_autoptr(GString) str = g_string_new(NULL);
    g_autoptr(QMessageFormat) format =
        qmessage_format_new_from_string(
            "{timestamp}: [{level}:{levelalt}] {progname}:"
            "{location}({pid}:[{thread}:{tid}]): {guestname}: OK"
            "({progloc})",
            &error_abort);

    loc_set_file("demo.c", 100);
    error_guest_name = "t1000";
    qmessage_format_emit(format, QMESSAGE_LEVEL_DEBUG, str_write, str);
    error_guest_name = NULL;
    loc_set_none();

    g_assert_cmpstr(str->str, ==,
                    "1997-08-29T06:14:00Z: [debug:] "
                    "skynet:demo.c:100(9003:[main:1000]): t1000: OK"
                    "(skynet:demo.c:100)");

    g_string_truncate(str, 0);

    loc_set_cmdline((char **)locargv, 1, 2);
    error_guest_name = "t1000";
    qmessage_format_emit(format, QMESSAGE_LEVEL_WARN, str_write, str);
    error_guest_name = NULL;
    loc_set_none();

    g_assert_cmpstr(str->str, ==,
                    "1997-08-29T06:14:00Z: [warning:warning] "
                    "skynet:-device t100(9003:[main:1000]): t1000: OK"
                    "(skynet: -device t100)");
}


int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/util/message/format/null",
                    test_util_message_format_null);
    g_test_add_func("/util/message/format/empty",
                    test_util_message_format_empty);
    g_test_add_func("/util/message/format/literal",
                    test_util_message_format_literal);
    g_test_add_func("/util/message/format/variable",
                    test_util_message_format_variable);
    g_test_add_func("/util/message/format/expression",
                    test_util_message_format_expression);
    g_test_add_func("/util/message/format/bad",
                    test_util_message_format_bad);
    g_test_add_func("/util/message/format/escapes",
                    test_util_message_format_escapes);
    g_test_add_func("/util/message/format/nested",
                    test_util_message_format_nested);
    g_test_add_func("/util/message/format/everything",
                    test_util_message_format_everything);

    return g_test_run();
}
