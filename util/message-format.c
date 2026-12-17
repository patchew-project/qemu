/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "qemu/osdep.h"
#include "qemu/message-format.h"
#include "qemu/thread.h"
#include "qemu/location.h"
#include "qemu/error-report.h"


typedef enum QMessageFormatType {
    QMESSAGE_FORMAT_TYPE_LITERAL,
    QMESSAGE_FORMAT_TYPE_VARIABLE,
    QMESSAGE_FORMAT_TYPE_EXPRESSION,
} QMessageFormatType;

typedef enum QMessageFormatVariable {
    QMESSAGE_FORMAT_VAR_UNKNOWN = -1,
    QMESSAGE_FORMAT_VAR_TIMESTAMP,
    QMESSAGE_FORMAT_VAR_PROGNAME,
    QMESSAGE_FORMAT_VAR_THREAD,
    QMESSAGE_FORMAT_VAR_TID,
    QMESSAGE_FORMAT_VAR_PID,
    QMESSAGE_FORMAT_VAR_LOCATION,
    QMESSAGE_FORMAT_VAR_PROGLOC,
    QMESSAGE_FORMAT_VAR_GUESTNAME,
    QMESSAGE_FORMAT_VAR_LEVEL,
    QMESSAGE_FORMAT_VAR_LEVELALT,
} QMessageFormatVariable;

typedef struct QMessageFormatField {
    QMessageFormatType type;
    union {
        char *literal;
        QMessageFormatVariable variable;
        struct {
            QMessageFormatVariable variable;
            bool negation;
            QMessageFormat *format;
        } expression;
    } data;
} QMessageFormatField;

struct QMessageFormat {
    QMessageFormatField *fields;
    size_t nfields;
};


static QMessageFormatVariable
qmessage_format_variable_from_str(const char *formatstr,
                                  const char *str,
                                  Error **errp)
{
    if (g_str_equal(str, "timestamp")) {
        return QMESSAGE_FORMAT_VAR_TIMESTAMP;
    } else if (g_str_equal(str, "progname")) {
        return QMESSAGE_FORMAT_VAR_PROGNAME;
    } else if (g_str_equal(str, "thread")) {
        return QMESSAGE_FORMAT_VAR_THREAD;
    } else if (g_str_equal(str, "tid")) {
        return QMESSAGE_FORMAT_VAR_TID;
    } else if (g_str_equal(str, "pid")) {
        return QMESSAGE_FORMAT_VAR_PID;
    } else if (g_str_equal(str, "location")) {
        return QMESSAGE_FORMAT_VAR_LOCATION;
    } else if (g_str_equal(str, "progloc")) {
        return QMESSAGE_FORMAT_VAR_PROGLOC;
    } else if (g_str_equal(str, "guestname")) {
        return QMESSAGE_FORMAT_VAR_GUESTNAME;
    } else if (g_str_equal(str, "level")) {
        return QMESSAGE_FORMAT_VAR_LEVEL;
    } else if (g_str_equal(str, "levelalt")) {
        return QMESSAGE_FORMAT_VAR_LEVELALT;
    }

    error_setg(errp, "Unknown message format field '%s' in %s",
               str, formatstr);
    return QMESSAGE_FORMAT_VAR_UNKNOWN;
}


static char *qmessage_format_unescape_text(const char *text,
                                           size_t textlen)
{
    size_t i, n;
    bool escape = false;
    char *rawtext = g_new0(char, textlen + 1);
    for (i = 0, n = 0; i < textlen; i++) {
        /*
         * Assumption: qmessage_format_end_of_literal
         * has already validate permitted escape chars
         * so don't repeat the check here
         */
        if (escape || text[i] != '\\') {
            rawtext[n++] = text[i];
            escape = false;
        } else {
            escape = true;
        }
    }
    rawtext[n] = '\0';
    rawtext = g_renew(char, rawtext, n + 1);
    return rawtext;
}


static void qmessage_format_add_literal(QMessageFormat *format,
                                        const char *text,
                                        size_t textlen)
{
    format->fields = g_renew(QMessageFormatField,
                             format->fields, format->nfields + 1);
    format->fields[format->nfields].type = QMESSAGE_FORMAT_TYPE_LITERAL;
    format->fields[format->nfields].data.literal =
        qmessage_format_unescape_text(text, textlen);
    format->nfields++;
}


static void qmessage_format_add_variable(QMessageFormat *format,
                                         QMessageFormatVariable variable)
{
    format->fields = g_renew(QMessageFormatField,
                             format->fields, format->nfields + 1);
    format->fields[format->nfields].type = QMESSAGE_FORMAT_TYPE_VARIABLE;
    format->fields[format->nfields].data.variable = variable;
    format->nfields++;
}


static void qmessage_format_add_expression(QMessageFormat *format,
                                           QMessageFormatVariable variable,
                                           bool negation,
                                           QMessageFormat *subformat)
{
    format->fields = g_renew(QMessageFormatField,
                             format->fields, format->nfields + 1);
    format->fields[format->nfields].type = QMESSAGE_FORMAT_TYPE_EXPRESSION;
    format->fields[format->nfields].data.expression.variable = variable;
    format->fields[format->nfields].data.expression.negation = negation;
    format->fields[format->nfields].data.expression.format = subformat;
    format->nfields++;
}


static const char *
qmessage_format_end_of_literal(const char *formatstr,
                               const char *tmp,
                               char terminator,
                               Error **errp)
{
    bool escape = false;
    while (1) {
        if (escape) {
            if (*tmp == '\0') {
                error_setg(errp,
                           "Unterminated escape at end of format string '%s'",
                           formatstr);
                return NULL;
            } else if (*tmp != '\\' && *tmp != '{' && *tmp != '}') {
                error_setg(errp,
                           "Unrecognised escape char '\\%c' in string '%s'",
                           *tmp, formatstr);
                return NULL;
            }
            escape = false;
        } else {
            switch (*tmp) {
            case '\\':
                escape = true;
                break;
            case '{':
            case '}':
            case '\0':
                return tmp;
            }
        }
        tmp++;
    }
    g_assert_not_reached();
}


static QMessageFormat *
qmessage_format_new_internal(const char *formatstr,
                             const char **tmpptr,
                             char terminator,
                             Error **errp)
{
    g_autoptr(QMessageFormat) format = g_new0(QMessageFormat, 1);
    const char *tmp = *tmpptr;

    /*
     * We're parsing 'formatstr' which can be a concatenation
     * of any of the following
     *
     * a. literal text:
     *
     *  text
     *
     * b. variable substitution
     *
     *  {variable}
     *
     * c. expression with literal text
     *
     *  {?{variable}formatstr}
     *  {!{variable}formatstr}
     *
     * Literal 'text' can use '\' to escape '{', '}' or '\'
     */

    while (tmp && *tmp) {
        const char *prev = tmp;
        const char *start;
        const char *end;
        bool expression = false;
        bool negation = false;
        g_autofree char *varname = NULL;
        QMessageFormatVariable variable;

        tmp = qmessage_format_end_of_literal(formatstr, tmp, '{', errp);
        if (!tmp) {
            return NULL;
        }
        if (tmp != prev) {
            qmessage_format_add_literal(format, prev, tmp - prev);
        }
        if (*tmp == terminator) {
            break;
        }
        if (*tmp != '{') {
            error_setg(errp, "Unterminated format string '%s'",
                       formatstr);
            return NULL;
        }

        tmp++; /* skip over '{' */

        if (*tmp == '?' || *tmp == '!') {
            expression = true;
            negation = *tmp == '!';

            tmp++; /* skip over '?' / '!' */
            if (*tmp != '{') {
                error_setg(
                    errp,
                    "Missing expression variable name in format string '%s'",
                    formatstr);
                return NULL;
            }
            tmp++; /* skip over '{' */
        }

        start = tmp;
        while (*tmp && *tmp != '}') {
            if (!g_ascii_isalpha(*tmp)) {
                error_setg(
                    errp,
                    "Non-alphanumeric variable name in format string '%s'",
                    formatstr);
                return NULL;
            }
            tmp++;
        }
        end = strchr(tmp, '}');
        if (!end) {
            error_setg(errp,
                       "Unterminated variable name in format string '%s'",
                       formatstr);
            return NULL;
        }

        varname = g_strndup(start, end - start);
        tmp = end + 1; /* skip over variable name and '}' */
        variable = qmessage_format_variable_from_str(formatstr, varname, errp);
        if (variable == QMESSAGE_FORMAT_VAR_UNKNOWN) {
            return NULL;
        }

        if (expression) {
            QMessageFormat *subformat =
                qmessage_format_new_internal(formatstr, &tmp, '}', errp);
            if (!subformat) {
                return NULL;
            }

            tmp++; /* skip over '}' */
            qmessage_format_add_expression(format, variable, negation,
                                           subformat);
        } else {
            qmessage_format_add_variable(format, variable);
        }
    }

    *tmpptr = tmp;
    return g_steal_pointer(&format);
}


QMessageFormat *qmessage_format_new_from_string(const char *formatstr,
                                                Error **errp)
{
    const char *tmp = formatstr;
    return qmessage_format_new_internal(formatstr, &tmp, '\0', errp);
}


void qmessage_format_free(QMessageFormat *format)
{
    size_t i;
    if (!format) {
        return;
    }
    for (i = 0; i < format->nfields; i++) {
        switch (format->fields[i].type) {
        case QMESSAGE_FORMAT_TYPE_LITERAL:
            g_free(format->fields[i].data.literal);
            break;
        case QMESSAGE_FORMAT_TYPE_EXPRESSION:
            qmessage_format_free(format->fields[i].data.expression.format);
            break;
        default:
            break;
        }
    }
    g_free(format->fields);
    g_free(format);
}


void qmessage_format_emit(QMessageFormat *format,
                          QMessageLevel level,
                          QMessageWriteFunc writefn,
                          void *opaque)
{
    size_t i;

    for (i = 0; i < format->nfields; i++) {
        QMessageFormatField *field = &(format->fields[i]);
        bool empty = false;

        switch (field->type) {
        case QMESSAGE_FORMAT_TYPE_LITERAL:
            writefn(opaque, field->data.literal,
                    strlen(field->data.literal));
            break;

        case QMESSAGE_FORMAT_TYPE_VARIABLE:
            switch (field->data.variable) {
            case QMESSAGE_FORMAT_VAR_TIMESTAMP:
            {
                g_autoptr(GDateTime) dt = g_date_time_new_now_utc();
                g_autofree const char *timestr = g_date_time_format_iso8601(dt);
                writefn(opaque, timestr, strlen(timestr));
            }   break;
            case QMESSAGE_FORMAT_VAR_PROGNAME:
            {
                const char *pgnamestr = g_get_prgname();
                if (pgnamestr) {
                    writefn(opaque, pgnamestr, strlen(pgnamestr));
                }
            }   break;
            case QMESSAGE_FORMAT_VAR_THREAD:
            {
                const char *thnamestr = qemu_thread_get_name();
                if (thnamestr) {
                    writefn(opaque, thnamestr, strlen(thnamestr));
                }
            }   break;
            case QMESSAGE_FORMAT_VAR_TID:
            {
                char buf[21];
                unsigned int tid = qemu_get_thread_id();
                snprintf(buf, sizeof(buf), "%u", tid);
                writefn(opaque, buf, strlen(buf));
            }   break;
            case QMESSAGE_FORMAT_VAR_PID:
            {
                char buf[21];
                unsigned int pid = (int)getpid();
                snprintf(buf, sizeof(buf), "%u", pid);
                writefn(opaque, buf, strlen(buf));
            }   break;
            case QMESSAGE_FORMAT_VAR_LOCATION:
            {
                g_autofree char *loc = loc_as_string("");
                if (loc) {
                    writefn(opaque, loc, strlen(loc));
                }
            }   break;
            case QMESSAGE_FORMAT_VAR_PROGLOC:
            {
                const char *pgnamestr = g_get_prgname();
                g_autofree char *loc = loc_as_string(pgnamestr ? " " : "");
                if (pgnamestr) {
                    writefn(opaque, pgnamestr, strlen(pgnamestr));
                    if (loc && *loc) {
                        writefn(opaque, ":", 1);
                    }
                }
                if (loc) {
                    writefn(opaque, loc, strlen(loc));
                }
            }   break;
            case QMESSAGE_FORMAT_VAR_GUESTNAME:
            {
                if (error_guest_name) {
                    writefn(opaque, error_guest_name, strlen(error_guest_name));
                }
            }   break;
            case QMESSAGE_FORMAT_VAR_LEVEL:
            case QMESSAGE_FORMAT_VAR_LEVELALT:
            {
                const char *str;
                static const char *levelstr[] = {
                    "debug",
                    "info",
                    "warning",
                    "error",
                };
                QEMU_BUILD_BUG_ON(G_N_ELEMENTS(levelstr) !=
                                  QMESSAGE_LEVEL__MAX);
                str = levelstr[level];
                if ((field->data.variable == QMESSAGE_FORMAT_VAR_LEVEL) ||
                    (level != QMESSAGE_LEVEL_ERROR &&
                     level != QMESSAGE_LEVEL_DEBUG)) {
                    writefn(opaque, str, strlen(str));
                }
                break;
            }
            default:
                g_assert_not_reached();
            }
            break;

        case QMESSAGE_FORMAT_TYPE_EXPRESSION:
            switch (field->data.expression.variable) {
            case QMESSAGE_FORMAT_VAR_PROGNAME:
                empty = (g_get_prgname() == NULL);
                break;
            case QMESSAGE_FORMAT_VAR_THREAD:
                empty = (qemu_thread_get_name() == NULL);
                break;
            case QMESSAGE_FORMAT_VAR_LOCATION:
                empty = loc_is_none();
                break;
            case QMESSAGE_FORMAT_VAR_PROGLOC:
                empty = loc_is_none() && (g_get_prgname() == NULL);
                break;
            case QMESSAGE_FORMAT_VAR_GUESTNAME:
                empty = (error_guest_name == NULL);
                break;
            case QMESSAGE_FORMAT_VAR_LEVELALT:
                empty = (level == QMESSAGE_LEVEL_ERROR ||
                         level == QMESSAGE_LEVEL_DEBUG);
                break;
            default:
                empty = false;
            }
            if (empty ==
                field->data.expression.negation) {
                qmessage_format_emit(field->data.expression.format,
                                     level, writefn, opaque);
            }
            break;
        default:
            g_assert_not_reached();
        }
    }
}
