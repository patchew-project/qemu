/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef QEMU_MESSAGE_FORMAT_H
#define QEMU_MESSAGE_FORMAT_H

#include "qapi/error.h"


typedef struct QMessageFormat QMessageFormat;

typedef enum QMessageLevel {
    QMESSAGE_LEVEL_DEBUG,
    QMESSAGE_LEVEL_INFO,
    QMESSAGE_LEVEL_WARN,
    QMESSAGE_LEVEL_ERROR,

    QMESSAGE_LEVEL__MAX
} QMessageLevel;

typedef void (*QMessageWriteFunc)(void *opaque, const char *buf, size_t len);

/**
 * qmessage_format_new_from_string:
 * @formatstr: the message formatting specification
 * @errp: NULL initialized pointer to an error object
 *
 * Create a new message format object by parsing the
 * specification in @formatstr, which can contain a
 * mixture of literal text and placeholders. A
 * placeholder can either be a plain subsitution:
 *
 *   {variablename}
 *
 * Or can have an prefix and suffix added, if-and-only-if
 * the expanded variable has a value set.
 *
 *   {?prefix{variablename}suffix}
 *
 * In either the literal text, or the prefix and suffix
 * of a conditional placeholder, '\' can be used to
 * escape the special meaning of '{', '}' and '\'.
 *
 * As example:
 *
 *   "Demo {pid}{? (in program '{progname}')}"
 *
 * Given a 'pid' value of '123' will print
 *
 *    "Demo 123"
 *
 * or, if the program name is available, will print:
 *
 *    "Demo 123 (in program 'qemu')"
 *
 * Currently defined placeholders are:
 *
 *  - 'timestamp': the ISO 8601 formatted current time in UTC
 *  - 'progname': the current program name
 *  - 'thread': the current thread name
 *  - 'tid': the thread ID
 *  - 'pid': the process ID
 *  - 'location': the current input location
 *  - 'progloc': the current program name & location combined,
 *               with whitespace separate if location is a
 *               command line arg
 *  - 'guestname': the current guest name
 *  - 'level': the message level (debug, info, warning, error)
 *  - 'levelalt': as 'level' but no string printed for 'error'
 *                or 'debug'
 *
 * Returns: a new message format, or NULL on error
 */
QMessageFormat *qmessage_format_new_from_string(const char *formatstr,
                                                Error **errp);

/**
 * qmessage_format_free:
 * @format: the message format to free
 *
 * Free the message format
 */
void qmessage_format_free(QMessageFormat *format);

/**
 * qmessage_format_emit:
 * @format: the message format to apply
 * @level: the message level
 * @writefn: the callback to write data with
 * @opaque: data to provide to @writefn
 *
 * Emit a format string identified by @format to @writefn
 */
void qmessage_format_emit(QMessageFormat *format,
                          QMessageLevel level,
                          QMessageWriteFunc writefn,
                          void *opaque);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(QMessageFormat, qmessage_format_free);

#endif /* QEMU_MESSAGE_H */
