/*
 * Error reporting
 *
 * Copyright (C) 2010 Red Hat Inc.
 *
 * Authors:
 *  Markus Armbruster <armbru@redhat.com>,
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 */

#include "qemu/osdep.h"
#include "monitor/hmp.h"
#include "qemu/error-report.h"
#include "qemu/message-format.h"

/*
 * @report_type is the type of message: error, warning or
 * informational.
 */
typedef enum {
    REPORT_TYPE_ERROR,
    REPORT_TYPE_WARNING,
    REPORT_TYPE_INFO,

    REPORT_TYPE__MAX
} report_type;

/* Prepend timestamp to messages */
bool message_with_timestamp;
bool error_with_guestname;
const char *error_guest_name;
QMessageFormat *error_format;
QMessageFormat *hmp_format;

static const QMessageLevel levelmap[] = {
    QMESSAGE_LEVEL_ERROR,
    QMESSAGE_LEVEL_WARN,
    QMESSAGE_LEVEL_INFO,
};
QEMU_BUILD_BUG_ON(G_N_ELEMENTS(levelmap) != REPORT_TYPE__MAX);


#define PROGNAME_FMT "{progname}{?{progname}: }"
#define LOCATION_FMT "{location}{?{location}: }"
#define LEVEL_FMT "{levelalt}{?{levelalt}: }"
#define HMP_FMT LOCATION_FMT LEVEL_FMT
#define STDIO_FMT PROGNAME_FMT HMP_FMT

static void msg_writefn(void *opaque, const char *buf, size_t len)
{
    FILE *fp = opaque;
    ignore_value(fwrite(buf, 1, len, fp));
}


static void error_message_format_emit_stdio(FILE *fp, report_type type)
{

    if (!error_format) {
        const char *formatstr;
        if (message_with_timestamp && error_with_guestname) {
            formatstr = "{timestamp} {guestname} " STDIO_FMT;
        } else if (message_with_timestamp) {
            formatstr = "{timestamp} " STDIO_FMT;
        } else if (error_with_guestname) {
            formatstr = "{guestname} " STDIO_FMT;
        } else {
            formatstr = STDIO_FMT;
        }
        error_format = qmessage_format_new_from_string(formatstr, &error_abort);
    }

    qmessage_format_emit(error_format, levelmap[type], msg_writefn, fp);
}

static void hmp_writefn(void *opaque, const char *buf, size_t len)
{
    MonitorHMP *hmp = opaque;
    monitor_puts_len(MONITOR(hmp), buf, len);
}

static void error_message_format_emit_hmp(MonitorHMP *hmp, report_type type)
{
    if (!hmp_format) {
        hmp_format = qmessage_format_new_from_string(HMP_FMT, &error_abort);
    }

    qmessage_format_emit(hmp_format, levelmap[type], hmp_writefn, hmp);
}

void error_set_format(QMessageFormat *format)
{
    qmessage_format_free(error_format);
    error_format = format;
}

/*
 * Print to the @hmp monitor, else to stderr.
 */
static int G_GNUC_PRINTF(2, 0)
error_vprintf_hmp(MonitorHMP *hmp, const char *fmt, va_list ap)
{
#ifdef CONFIG_HMP
    if (hmp) {
        return monitor_hmp_vprintf(hmp, fmt, ap);
    }
#endif
    return vfprintf(stderr, fmt, ap);
}

/*
 * Print to the @hmp monitor, else to stderr.
 */
static int G_GNUC_PRINTF(2, 3)
error_printf_hmp(MonitorHMP *hmp, const char *fmt, ...)
{
    va_list ap;
    int ret;

    va_start(ap, fmt);
    ret = error_vprintf_hmp(hmp, fmt, ap);
    va_end(ap);
    return ret;
}

/*
 * Print to the current HMP monitor if we have one, else to stderr.
 */
int error_vprintf(const char *fmt, va_list ap)
{
    return error_vprintf_hmp(monitor_cur_hmp(), fmt, ap);
}

/*
 * Print to the current HMP monitor if we have one, else to stderr.
 */
int error_printf(const char *fmt, ...)
{
    va_list ap;
    int ret;

    va_start(ap, fmt);
    ret = error_vprintf_hmp(monitor_cur_hmp(), fmt, ap);
    va_end(ap);
    return ret;
}


/*
 * Print a message to current HMP monitor if we have one, else to
 * stderr.
 * @report_type is the type of message: error, warning or informational.
 * Format arguments like vsprintf().  The resulting message should be
 * a single phrase, with no newline or trailing punctuation.
 * Prepend the current location and append a newline.
 */
G_GNUC_PRINTF(2, 0)
static void vreport(report_type type, const char *fmt, va_list ap)
{
    MonitorHMP *hmp = monitor_cur_hmp();

    if (hmp) {
        error_message_format_emit_hmp(hmp, type);
    } else {
        qemu_flockfile(stderr);
        error_message_format_emit_stdio(stderr, type);
    }

    error_vprintf_hmp(hmp, fmt, ap);
    error_printf_hmp(hmp, "\n");

    if (!hmp) {
        qemu_funlockfile(stderr);
    }
}

/*
 * Print an error message to current HMP monitor if we have one, else
 * to stderr.
 * Format arguments like vsprintf().  The resulting message should be
 * a single phrase, with no newline or trailing punctuation.
 * Prepend the current location and append a newline.
 * It's wrong to call this in a QMP monitor.  Use error_setg() there.
 */
void error_vreport(const char *fmt, va_list ap)
{
    vreport(REPORT_TYPE_ERROR, fmt, ap);
}

/*
 * Print a warning message to current HMP monitor if we have one, else
 * to stderr.
 * Format arguments like vsprintf().  The resulting message should be
 * a single phrase, with no newline or trailing punctuation.
 * Prepend the current location and append a newline.
 */
void warn_vreport(const char *fmt, va_list ap)
{
    vreport(REPORT_TYPE_WARNING, fmt, ap);
}

/*
 * Print an information message to current HMP monitor if we have one,
 * else to stderr.
 * Format arguments like vsprintf().  The resulting message should be
 * a single phrase, with no newline or trailing punctuation.
 * Prepend the current location and append a newline.
 */
void info_vreport(const char *fmt, va_list ap)
{
    vreport(REPORT_TYPE_INFO, fmt, ap);
}

/*
 * Print an error message to current HMP monitor if we have one, else
 * to stderr.
 * Format arguments like sprintf().  The resulting message should be
 * a single phrase, with no newline or trailing punctuation.
 * Prepend the current location and append a newline.
 * It's wrong to call this in a QMP monitor.  Use error_setg() there.
 */
void error_report(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vreport(REPORT_TYPE_ERROR, fmt, ap);
    va_end(ap);
}

/*
 * Print a warning message to current HMP monitor if we have one, else
 * to stderr.
 * Format arguments like sprintf(). The resulting message should be a
 * single phrase, with no newline or trailing punctuation.
 * Prepend the current location and append a newline.
 */
void warn_report(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vreport(REPORT_TYPE_WARNING, fmt, ap);
    va_end(ap);
}

/*
 * Print an information message to current HMP monitor if we have one,
 * else to stderr.
 * Format arguments like sprintf(). The resulting message should be a
 * single phrase, with no newline or trailing punctuation.
 * Prepend the current location and append a newline.
 */
void info_report(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vreport(REPORT_TYPE_INFO, fmt, ap);
    va_end(ap);
}

/*
 * Like error_report(), except print just once.
 * If *printed is false, print the message, and flip *printed to true.
 * Return whether the message was printed.
 */
bool error_report_once_cond(bool *printed, const char *fmt, ...)
{
    va_list ap;

    assert(printed);
    if (*printed) {
        return false;
    }
    *printed = true;
    va_start(ap, fmt);
    vreport(REPORT_TYPE_ERROR, fmt, ap);
    va_end(ap);
    return true;
}

/*
 * Like warn_report(), except print just once.
 * If *printed is false, print the message, and flip *printed to true.
 * Return whether the message was printed.
 */
bool warn_report_once_cond(bool *printed, const char *fmt, ...)
{
    va_list ap;

    assert(printed);
    if (*printed) {
        return false;
    }
    *printed = true;
    va_start(ap, fmt);
    vreport(REPORT_TYPE_WARNING, fmt, ap);
    va_end(ap);
    return true;
}

static char *qemu_glog_domains;

static void qemu_log_func(const gchar *log_domain,
                          GLogLevelFlags log_level,
                          const gchar *message,
                          gpointer user_data)
{
    switch (log_level & G_LOG_LEVEL_MASK) {
    case G_LOG_LEVEL_DEBUG:
    case G_LOG_LEVEL_INFO:
        /*
         * Use same G_MESSAGES_DEBUG logic as glib to enable/disable debug
         * messages
         */
        if (qemu_glog_domains == NULL) {
            break;
        }
        if (strcmp(qemu_glog_domains, "all") != 0 &&
          (log_domain == NULL || !strstr(qemu_glog_domains, log_domain))) {
            break;
        }
        /* Fall through */
    case G_LOG_LEVEL_MESSAGE:
        info_report("%s%s%s",
                    log_domain ?: "", log_domain ? ": " : "", message);

        break;
    case G_LOG_LEVEL_WARNING:
        warn_report("%s%s%s",
                    log_domain ?: "", log_domain ? ": " : "", message);
        break;
    case G_LOG_LEVEL_CRITICAL:
    case G_LOG_LEVEL_ERROR:
        error_report("%s%s%s",
                     log_domain ?: "", log_domain ? ": " : "", message);
        break;
    }
}

void error_init(const char *argv0)
{
    const char *p = strrchr(argv0, '/');

    /* Set the program name for error_print_loc(). */
    g_set_prgname(p ? p + 1 : argv0);

    /*
     * This sets up glib logging so libraries using it also print their logs
     * through error_report(), warn_report(), info_report().
     */
    g_log_set_default_handler(qemu_log_func, NULL);
    g_warn_if_fail(qemu_glog_domains == NULL);
    qemu_glog_domains = g_strdup(g_getenv("G_MESSAGES_DEBUG"));
}
