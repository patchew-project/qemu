/*
 * Migration handshake logic.
 *
 * Copyright (c) 2026 Red Hat Inc
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"

#include "handshake.h"
#include "io/channel.h"
#include "migration.h"
#include "options.h"
#include "qapi/error.h"
#include "qemu-file.h"
#include "qemu/error-report.h"
#include "qobject/json-parser.h"
#include "qobject/qjson.h"
#include "qobject/qdict.h"
#include "qobject/qobject.h"
#include "trace.h"

/* Magic for all messages to "eXchange MIGration" information, aka, handshake */
#define  MIG_HANDSHAKE_MAGIC             "XMIG"
#define  MIG_HANDSHAKE_VERSION_CURRENT   (1)

/* Provide a high limit of size of JSON messages, 1MB should be far enough */
#define  MIG_HANDSHAKE_MESSAGE_LEN_MAX   (1UL << 20)

/* Used as header in every handshake message, @len makes sure */
typedef struct {
    uint32_t magic;
    uint32_t len;
} QEMU_PACKED MigHandshakeMsgHeader;

/*
 * Send one handshake message ({"type": TYPE, "contents": CONTENTS }).
 * When @contents==NULL, will skip the field.
 */
static bool handshake_msg_send(QIOChannel *ioc, const char *type,
                               QDict *contents, Error **errp)
{
    g_autoptr(QDict) top = qdict_new();
    g_autoptr(GString) gstr = NULL;
    MigHandshakeMsgHeader header;

    assert(type);
    qdict_put_str(top, "type", type);
    if (contents) {
        qdict_put_obj(top, "contents", qobject_ref(QOBJECT(contents)));
    }
    /* Always use pretty form in handshake to make reading a trace easy */
    gstr = qobject_to_json_pretty(QOBJECT(top), true);
    trace_mig_handshake_msg_send(gstr->str);

    if (gstr->len > MIG_HANDSHAKE_MESSAGE_LEN_MAX) {
        error_setg(errp, "Handshake message too big (%zu > %lu)",
                   gstr->len, MIG_HANDSHAKE_MESSAGE_LEN_MAX);
        return false;
    }

    /* Write header first, then the JSON message */
    memcpy(&header.magic, MIG_HANDSHAKE_MAGIC, sizeof(header.magic));
    header.len = cpu_to_be32(gstr->len);

    if (qio_channel_write_all(ioc, &header, sizeof(header), errp)) {
        /* Failed, with error set */
        assert(*errp);
        return false;
    }

    return !qio_channel_write_all(ioc, gstr->str, gstr->len, errp);
}

typedef struct {
    /* Set @msg to imply success */
    QDict *msg;
    /* Set @error to imply error */
    Error *error;
} MigHandshakeRecvState;

static void handshake_msg_recv_on_json(void *opaque, QObject *json, Error *err)
{
    MigHandshakeRecvState *s = opaque;

    if (err) {
        error_propagate(&s->error, err);
        return;
    }

    if (s->msg) {
        /* Should not happen unless malicious */
        error_report("%s: Detected more than one JSON blob in one read! "
                     "Dropping the old one.", __func__);
        qobject_unref(s->msg);
    }

    s->msg = qobject_to(QDict, json);
    if (s->msg) {
        /* Take an extra reference for the response object */
        qobject_ref(s->msg);
    } else {
        error_setg(&s->error, "Corrupted JSON object in migration handshake");
    }

    qobject_unref(json);
}

/*
 * Receive one handshake message.
 *
 * When succeeded, put the results into @type and @contents, in which case
 * the owner must free both of them after use (g_free() for type,
 * qobject_unref() for contents), and returns true.
 *
 * When failed, returns false with both @type and @contents untouched.
 */
static bool handshake_msg_recv(QIOChannel *ioc, const char **typep,
                               QDict **contentsp, Error **errp)
{
    MigHandshakeRecvState state = { 0 };
    MigHandshakeMsgHeader header;
    g_autofree char *buf = NULL;
    JSONMessageParser parser;
    QObject *contents;
    const char *type;
    QDict *dict;
    ssize_t n;

    ERRP_GUARD();

    n = qio_channel_read_all(ioc, &header, sizeof(header), errp);
    if (n) {
        error_prepend(errp, "Channel read error: ");
        return false;
    }

    if (memcmp(&header.magic, MIG_HANDSHAKE_MAGIC, sizeof(header.magic))) {
        error_setg(errp, "Unknown handshake magic: 0x%"PRIx32, header.magic);
        return false;
    }

    header.len = be32_to_cpu(header.len);
    if (header.len > MIG_HANDSHAKE_MESSAGE_LEN_MAX) {
        error_setg(errp, "Handshake message too big (%"PRId32" > %lu)",
                   header.len, MIG_HANDSHAKE_MESSAGE_LEN_MAX);
        return false;
    }

    json_message_parser_init(&parser, handshake_msg_recv_on_json, &state, NULL);
    /*
     * Read the JSON blob, leave at least 1 byte for ending '\0', only to
     * make trace easier.
     */
    buf = g_malloc0(header.len + 1);

    if (qio_channel_read_all(ioc, buf, header.len, errp)) {
        error_prepend(errp, "Channel read error: ");
    } else {
        /* Read success */
        trace_mig_handshake_msg_recv(buf);
        json_message_parser_feed(&parser, buf, header.len);
        if (state.error) {
            error_propagate(errp, state.error);
        } else if (!state.msg) {
            /* No error, but no complete JSON either? */
            error_setg(errp, "Incomplete JSON message");
        }
    }

    json_message_parser_destroy(&parser);

    if (*errp) {
        return false;
    }

    /* We must have got a complete JSON object */
    assert(state.msg);
    type = qdict_get_try_str(state.msg, "type");
    if (!type) {
        error_setg(errp, "Missing 'type' field in handshake message");
        qobject_unref(QOBJECT(state.msg));
        return false;
    }

    contents = qdict_get(state.msg, "contents");
    if (contents) {
        dict = qobject_to(QDict, contents);
        if (!dict) {
            error_setg(errp, "Field 'contents' must be a QDict");
            qobject_unref(QOBJECT(state.msg));
            return false;
        }
    } else {
        dict = NULL;
    }

    if (typep) {
        *typep = g_strdup(type);
    }
    if (contentsp) {
        *contentsp = qobject_ref(dict);
    }
    qobject_unref(QOBJECT(state.msg));

    return true;
}

static bool handshake_ok_send(QIOChannel *ioc, Error **errp)
{
    return handshake_msg_send(ioc, "ok", NULL, errp);
}

static bool handshake_ok_recv(QIOChannel *ioc, Error **errp)
{
    g_autofree const char *type = NULL;

    if (!handshake_msg_recv(ioc, &type, NULL, errp)) {
        return false;
    }

    if (strcmp(type, "ok")) {
        error_setg(errp, "Expected 'ok' response, get '%s'", type);
        return false;
    }

    return true;
}

static bool handshake_version_send(QIOChannel *ioc, int version, Error **errp)
{
    g_autoptr(QDict) dict = qdict_new();
    qdict_put_int(dict, "version", version);

    if (!handshake_msg_send(ioc, "handshake-init", dict, errp)) {
        return false;
    }

    return true;
}

static bool handshake_version_recv(QIOChannel *ioc, int64_t *versionp,
                              Error **errp)
{
    g_autofree const char *type = NULL;
    g_autoptr(QDict) dict = NULL;
    int64_t version;

    if (!handshake_msg_recv(ioc, &type, &dict, errp)) {
        return false;
    }

    if (strcmp(type, "handshake-init")) {
        error_setg(errp, "Expecting 'handshake-init' message, got '%s' instead",
                   type);
        return false;
    }

    if (!dict) {
        error_setg(errp, "Expecting 'version' in 'handshake-init' message");
        return false;
    }

    version = qdict_get_try_int(dict, "version", -1);
    if (version < 0) {
        error_setg(errp, "Illegal handshake version: %"PRId64, version);
        return false;
    }

    *versionp = version;
    return true;
}

/*
 * Deciding protocol version of handshake.
 *
 * # Source sends its handshake version
 * Send: { "type": "handshake-init", "contents": { "version": v_src } }
 *
 * # Dest sends back its handshake version
 * Recv: { "type": "handshake-init", "contents": { "version": v_dst } }
 *
 * # Source sends the final version to use
 * Send: { "type": "handshake-init", "contents": { "version": v_final } }
 *
 * # Dest acknowledge
 * Recv: { "type": "ok" }
 */
static bool migration_handshake_init(QIOChannel *ioc, Error **errp)
{
    int64_t version;

    /* Tell the other side our version */
    if (!handshake_version_send(ioc, MIG_HANDSHAKE_VERSION_CURRENT, errp)) {
        return false;
    }

    /* Get the version from other side */
    if (!handshake_version_recv(ioc, &version, errp)) {
        return false;
    }

    /* Since we're source, it won't work if the other version is bigger */
    if (version != MIG_HANDSHAKE_VERSION_CURRENT) {
        error_setg(errp, "Unsupported version: %"PRId64, version);
        return false;
    }

    /*
     * Send again the version we'll use.  We only have one version for now,
     * so it's simple.
     */
    if (!handshake_version_send(ioc, version, errp)) {
        return false;
    }

    if (!handshake_ok_recv(ioc, errp)) {
        return false;
    }

    return true;
}

static bool migration_handshake_init_incoming(QIOChannel *ioc, Error **errp)
{
    g_autofree const char *type = NULL;
    g_autoptr(QDict) dict = NULL;
    int64_t version, final;

    /* Get to know the latest version source supports */
    if (!handshake_version_recv(ioc, &version, errp)) {
        return false;
    }

    /* We're dest, take smaller version and send back */
    version = MIN(version, MIG_HANDSHAKE_VERSION_CURRENT);

    if (!handshake_version_send(ioc, version, errp)) {
        return false;
    }

    if (!handshake_version_recv(ioc, &final, errp)) {
        return false;
    }

    /* Making sure source agreed on our proposal */
    if (version != final) {
        error_setg(errp, "Migration handshake version negociation issue "
                   "(min: %"PRId64", final: %"PRId64")", version, final);
        return false;
    }

    if (!handshake_ok_send(ioc, errp)) {
        return false;
    }

    return true;
}

void migration_handshake_enable(void)
{
    MigrationState *s = migrate_get_current();

    /* Only enable if the user selected */
    if (s->parameters.handshake) {
        s->handshake_enabled = true;
    }
}

bool migration_handshake_outgoing(MigrationState *s, Error **errp)
{
    QIOChannel *ioc;

    ioc = qemu_file_get_ioc(s->to_dst_file);
    /* We must exclusively own the iochannel now */
    assert(s->rp_state.from_dst_file == NULL);

    if (!migration_handshake_init(ioc, errp)) {
        return false;
    }

    return true;
}

bool migration_handshake_incoming(MigrationIncomingState *mis, Error **errp)
{
    QIOChannel *ioc;

    ioc = qemu_file_get_ioc(mis->from_src_file);
    /* We must exclusively own the iochannel now */
    assert(mis->to_src_file == NULL);

    if (!migration_handshake_init_incoming(ioc, errp)) {
        return false;
    }

    return true;
}
