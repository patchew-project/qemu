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
#include "multifd.h"
#include "options.h"
#include "postcopy-ram.h"
#include "qapi/error.h"
#include "qemu-file.h"
#include "qemu/error-report.h"
#include "qobject/json-parser.h"
#include "qobject/qjson.h"
#include "qobject/qdict.h"
#include "qobject/qlist.h"
#include "qobject/qobject.h"
#include "qobject/qstring.h"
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

typedef struct {
    const char *name;
    outgoing_handler outgoing_handler;
    incoming_handler incoming_handler;
    /*
     * If this feature needs to happen during a postcopy recovery?
     * In most cases, this should be no..
     */
    bool postcopy_recovery_enabled;
    /* Internally used only, feature provider can ignore this */
    bool incoming_enabled;
} MigHandshakeFeature;

static bool handshake_channel_sync_outgoing(MigrationState *s,
                                            QIOChannel *ioc,
                                            Error **errp);
static bool handshake_channel_sync_incoming(MigrationIncomingState *mis,
                                            QIOChannel *ioc,
                                            Error **errp);

static MigHandshakeFeature handshake_features[] = {
    {
        .name = "channel-sync",
        /* This feature needs to run during a postcopy recovery */
        .postcopy_recovery_enabled = true,
        .outgoing_handler = handshake_channel_sync_outgoing,
        .incoming_handler = handshake_channel_sync_incoming,
    },
    { 0 },
};

typedef struct {
    const char *name;
    bool setup_done;
    bool (*enabled)(void);
} MigChannelInfo;

static MigChannelInfo handshake_channels[CH_NUM] = {
    [CH_MULTIFD] = {
        .name = "multifd",
        .enabled = migrate_multifd,
    },
    [CH_POSTCOPY] = {
        .name = "postcopy-preempt",
        .enabled = migrate_postcopy_preempt,
    },
};

#define  HANDSHAKE_FEATURES_FOREACH(feature)  \
    for (feature = handshake_features; feature->name; feature++)

/*
 * We don't care about MAIN channel here, only the rest, because handshake
 * happens on the main channel.
 */
#define  HANDSHAKE_CHANNEL_FOREACH(chan)            \
    for (chan = &handshake_channels[CH_MAIN + 1];   \
         chan <= &handshake_channels[CH_NUM - 1];    \
         chan++)

static void co_event_ready(EventNotifier *e)
{
    CoEvent *ev = container_of(e, CoEvent, e);

    aio_set_event_notifier(ev->ctx, &ev->e, NULL, NULL, NULL);
    aio_co_wake(ev->co);
}

static void coroutine_fn co_event_wait(CoEvent *ev)
{
    assert(qemu_in_coroutine());
    ev->ctx = qemu_get_current_aio_context();
    ev->co = qemu_coroutine_self();
    aio_set_event_notifier(ev->ctx, &ev->e, co_event_ready, NULL, NULL);
    qemu_coroutine_yield();
}

void mig_event_init(MigEvent *event)
{
    event_notifier_init(&event->co_event.e, 0);
    qemu_event_init(&event->thread_event, 0);
}

void mig_event_reset(MigEvent *event)
{
    /* Always reset both... even if only one will be used depending on ctx */
    event_notifier_test_and_clear(&event->co_event.e);
    qemu_event_reset(&event->thread_event);
}

void mig_event_set(MigEvent *event)
{
    event_notifier_set(&event->co_event.e);
    qemu_event_set(&event->thread_event);
}

/* This works for either a coroutine or a thread! */
void mig_event_wait(MigEvent *event)
{
    if (qemu_in_coroutine()) {
        co_event_wait(&event->co_event);
    } else {
        qemu_event_wait(&event->thread_event);
    }
}

void migration_handshake_incoming_state_init(MigIncomingHandshakeState *hs)
{
    hs->channel_current = CH_NONE;
    hs->channel_remaining = 0;
    mig_event_init(&hs->channel_done);
}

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

/**
 * qlist_str_contains(): Whether @qlist contains the string @str
 *
 * Entries that are not QString are ignored.  A NULL @qlist or @str
 * contains nothing.  It doesn't care how many times a string entry will
 * appear (once or multiple times).
 */
static bool qlist_str_contains(const QList *qlist, const char *str)
{
    QListEntry *entry;

    if (!qlist || !str) {
        return false;
    }

    QLIST_FOREACH_ENTRY(qlist, entry) {
        QString *qstr = qobject_to(QString, qlist_entry_obj(entry));

        if (qstr && strcmp(qstring_get_str(qstr), str) == 0) {
            return true;
        }
    }

    return false;
}

/**
 * qlist_str_subset(): Intersection of the strings in @qlist1 and @qlist2
 *
 * Returns a new QList containing the strings found in both lists, with no
 * duplications.  Entries that are not QString are ignored.
 */
static QList *qlist_str_subset(const QList *qlist1, const QList *qlist2)
{
    QList *result = qlist_new();
    QListEntry *entry;

    if (!qlist1 || !qlist2) {
        return result;
    }

    QLIST_FOREACH_ENTRY(qlist1, entry) {
        QString *qstr = qobject_to(QString, qlist_entry_obj(entry));
        const char *val;

        if (!qstr) {
            continue;
        }
        val = qstring_get_str(qstr);

        /* Check qlist2 and guard against duplicates in result */
        if (qlist_str_contains(qlist2, val) &&
            !qlist_str_contains(result, val)) {
            qlist_append_str(result, val);
        }
    }

    return result;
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

/* Send a message, waiting for an OK message afterwards */
static bool handshake_msg_send_ack(QIOChannel *ioc, const char *type,
                                   Error **errp)
{
    if (!handshake_msg_send(ioc, type, NULL, errp)) {
        return false;
    }

    if (!handshake_ok_recv(ioc, errp)) {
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

static bool handshake_features_list_send(QIOChannel *ioc, QList *list,
                                         Error **errp)
{
    g_autoptr(QDict) dict = qdict_new();

    qdict_put_obj(dict, "features", qobject_ref(QOBJECT(list)));

    if (!handshake_msg_send(ioc, "features-list", dict, errp)) {
        return false;
    }

    return true;
}

static bool handshake_features_list_recv(QIOChannel *ioc, QList **listp,
                                         Error **errp)
{
    g_autofree const char *type = NULL;
    g_autoptr(QDict) dict = NULL;
    QList *list;

    if (!handshake_msg_recv(ioc, &type, &dict, errp)) {
        return false;
    }

    if (strcmp(type, "features-list")) {
        error_setg(errp, "Expected message 'features-list' (rather than '%s')",
                   type);
        return false;
    }

    if (!dict) {
        error_setg(errp, "Expected 'features' for 'features-list' message");
        return false;
    }

    list = qobject_to(QList, qdict_get(dict, "features"));
    if (!list) {
        error_setg(errp, "Missing 'features' in 'features-list' message");
        return false;
    }

    if (listp) {
        *listp = qobject_ref(list);
    }

    return true;
}

static MigHandshakeFeature *handshake_feature_get(const char *name)
{
    MigHandshakeFeature *feature;

    HANDSHAKE_FEATURES_FOREACH(feature) {
        if (!strcmp(feature->name, name)) {
            return feature;
        }
    }

    return NULL;
}

static bool
handshake_feature_msg_send(QIOChannel *ioc, const char *type,
                           const char *feat, Error **errp)
{
    g_autoptr(QDict) dict = qdict_new();

    qdict_put_obj(dict, "name", QOBJECT(qstring_from_str(feat)));

    if (!handshake_msg_send(ioc, type, dict, errp)) {
        return false;
    }

    if (!handshake_ok_recv(ioc, errp)) {
        return false;
    }

    return true;
}

/* Caller needs to g_free() the string when returned */
static const char *
handshake_feature_msg_recv(QIOChannel *ioc, const char *expected, Error **errp)
{
    g_autoptr(QDict) dict = NULL;
    g_autofree const char *type = NULL;
    const char *name;

    if (!handshake_msg_recv(ioc, &type, &dict, errp)) {
        return NULL;
    }

    if (strcmp(type, expected)) {
        error_setg(errp, "Expected message '%s', got '%s' instead",
                   expected, type);
        return NULL;
    }

    if (!dict) {
        error_setg(errp, "Expected 'name' for '%s' message", expected);
        return NULL;
    }

    name = qdict_get_try_str(dict, "name");
    if (!name) {
        error_setg(errp, "No feature name found");
        return NULL;
    }

    if (!handshake_feature_get(name)) {
        error_setg(errp, "Feature '%s' unsupported", name);
        return NULL;
    }

    if (!handshake_ok_send(ioc, errp)) {
        return NULL;
    }

    return g_strdup(name);
}

static bool
handshake_feature_outgoing(MigrationState *s, QIOChannel *ioc,
                           const char *name, Error **errp)
{
    MigHandshakeFeature *feature = handshake_feature_get(name);

    /*
     * Since we're initiating the handshake, when reaching here, we must
     * have verified the feature exists
     */
    assert(feature);

    if (!handshake_feature_msg_send(ioc, "feature-start", name, errp)) {
        return false;
    }

    if (!feature->outgoing_handler(s, ioc, errp)) {
        return false;
    }

    if (!handshake_feature_msg_send(ioc, "feature-end", name, errp)) {
        return false;
    }

    return true;
}

static bool
handshake_feature_incoming(MigrationIncomingState *mis, QIOChannel *ioc,
                           Error **errp)
{
    g_autofree const char *name = NULL;
    g_autofree const char *name2 = NULL;
    MigHandshakeFeature *feature;

    name = handshake_feature_msg_recv(ioc, "feature-start", errp);
    if (!name) {
        return false;
    }

    feature = handshake_feature_get(name);
    if (!feature) {
        /*
         * This shouldn't happen, but still be careful on incoming side
         * because logically anything can happen
         */
        error_setg(errp, "Feature '%s' unsupported", name);
        return false;
    }

    if (!feature->incoming_handler(mis, ioc, errp)) {
        return false;
    }

    name2 = handshake_feature_msg_recv(ioc, "feature-end", errp);
    if (!name2) {
        return false;
    }

    if (strcmp(name, name2)) {
        error_setg(errp, "Getting unpaired 'feature-end' (%s != %s)",
                   name, name2);
        return false;
    }

    return true;
}

/* Owner needs to free the QList* returned */
static QList *handshake_features_list_get(void)
{
    MigHandshakeFeature *feature;
    QList *qlist = qlist_new();

    HANDSHAKE_FEATURES_FOREACH(feature) {
        if (migration_in_postcopy()) {
            /*
             * Handshake only happens during postcopy recovery, only
             * select the ones that are enabled for it.
             */
            if (!feature->postcopy_recovery_enabled) {
                continue;
            }
        }
        qlist_append_str(qlist, feature->name);
    }

    return qlist;
}

void migration_handshake_enable(void)
{
    MigrationState *s = migrate_get_current();

    /* Only enable if the user selected */
    if (s->parameters.handshake) {
        s->handshake_enabled = true;
    }
}

/*
 * Implementation of handshake v1: exchange list of sub-features, and run
 * each of them.  After both sides know features supported on each other,
 * they can find the subset of features and enable them.  Either side can
 * remove some feature, or decide to fail the migration if some feature is
 * required instead.
 *
 * # Source sends its own list of features
 * Send: { "type": "features-list",
 *         "contents": { "features": [ "feat1", "feat2", "feat3", ... ] } }
 *
 * # Dest responds with its preferred list of features
 * Recv: { "type": "features-list",
 *         "contents": { "features": [ "feat1", "feat2", "feat4", ... ] } }
 *
 * # Source sends final list of features to use
 * Send: { "type": "features-list",
 *         "contents": { "features": [ "feat1", "feat2" ] } }
 *
 * # Dest ack
 * Recv: { "type": "ok" }
 *
 * (for each feature... do below)
 *
 * # Source starts handshake feature "feat1"
 * Send: { "type": "feature-start", "contents": { "name": "feat1" } }
 *
 * # Dest ack
 * Recv: { "type": "ok" }
 *
 * # (feature protocol happens...)
 *
 * # Source ends the handshake process of "feat1"
 * Send: { "type": "feature-end", "contents": { "name": "feat1" } }
 *
 * # Dest ack
 * Recv: { "type": "ok" }
 *
 * (after running all features...)
 *
 * # Source says, handshake all complete
 * Send: { "type": "handshake-complete" }
 *
 * # Dest ack
 * Recv: { "type": "ok" }
 */
static bool migration_handshake_v1(MigrationState *s, QIOChannel *ioc,
                                   Error **errp)
{
    g_autoptr(QList) src_list = handshake_features_list_get();
    g_autoptr(QList) dst_list = NULL;
    g_autoptr(QList) min_list = NULL;
    QListEntry *entry;

    if (!handshake_features_list_send(ioc, src_list, errp)) {
        return false;
    }

    if (!handshake_features_list_recv(ioc, &dst_list, errp)) {
        return false;
    }

    /*
     * Normally, dest QEMU should have already removed unsupported
     * features, but still.. do not trust it to happen.
     */
    min_list = qlist_str_subset(src_list, dst_list);
    if (!handshake_features_list_send(ioc, min_list, errp)) {
        return false;
    }

    if (!handshake_ok_recv(ioc, errp)) {
        return false;
    }

    QLIST_FOREACH_ENTRY(min_list, entry) {
        QString *qstr = qobject_to(QString, qlist_entry_obj(entry));

        if (!handshake_feature_outgoing(s, ioc, qstring_get_str(qstr), errp)) {
            return false;
        }
    }

    if (!handshake_msg_send(ioc, "handshake-complete", NULL, errp)) {
        return false;
    }

    if (!handshake_ok_recv(ioc, errp)) {
        return false;
    }

    return true;
}

static bool migration_handshake_v1_incoming(MigrationIncomingState *mis,
                                            QIOChannel *ioc, Error **errp)
{
    g_autoptr(QList) src_list = NULL;
    g_autoptr(QList) dst_list = handshake_features_list_get();
    g_autoptr(QList) min_list = NULL;
    g_autoptr(QList) final_list = NULL;
    g_autofree const char *type = NULL;
    MigHandshakeFeature *feature;
    uint32_t features = 0;
    QListEntry *entry;

    if (!handshake_features_list_recv(ioc, &src_list, errp)) {
        return false;
    }

    /* Currently use the simplest protocol: enable subset of features */
    min_list = qlist_str_subset(src_list, dst_list);
    if (!handshake_features_list_send(ioc, min_list, errp)) {
        return false;
    }

    if (!handshake_features_list_recv(ioc, &final_list, errp)) {
        return false;
    }

    /* Disable all and enable one by one */
    HANDSHAKE_FEATURES_FOREACH(feature) {
        feature->incoming_enabled = false;
    }

    /* Verify we support all features in the final list */
    QLIST_FOREACH_ENTRY(final_list, entry) {
        QString *qstr = qobject_to(QString, qlist_entry_obj(entry));
        const char *name = qstring_get_str(qstr);

        feature = handshake_feature_get(name);
        if (!feature) {
            error_setg(errp, "Feature '%s' in final list isn't supported",
                       name);
            return false;
        }

        if (feature->incoming_enabled) {
            error_setg(errp, "Duplicated feature '%s' in the list",
                       feature->name);
            return false;
        }

        feature->incoming_enabled = true;
        features++;
    }

    /* Verified all features, ACK */
    if (!handshake_ok_send(ioc, errp)) {
        return false;
    }

    /* Source QEMU can drive the handshake features in any order */
    while (features--) {
        if (!handshake_feature_incoming(mis, ioc, errp)) {
            return false;
        }
    }

    if (!handshake_msg_recv(ioc, &type, NULL, errp)) {
        return false;
    }

    if (strcmp(type, "handshake-complete")) {
        error_setg(errp, "Expected 'handshake-complete', got '%s'", type);
        return false;
    }

    if (!handshake_ok_send(ioc, errp)) {
        return false;
    }

    return true;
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

    if (!migration_handshake_v1(s, ioc, errp)) {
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

    if (!migration_handshake_v1_incoming(mis, ioc, errp)) {
        return false;
    }

    return true;
}

void migration_handshake_channel_prepare(MigrationIncomingState *mis,
                                         MigChannelType ch, unsigned int num)
{
    MigIncomingHandshakeState *hs = &mis->handshake;

    hs->channel_current = ch;
    hs->channel_remaining = num;
    mig_event_reset(&hs->channel_done);
}

/*
 * After this function returns successfully, the dest QEMU should be ready
 * to receive the connect()s from this specific type of channel.
 */
static bool handshake_channel_sync_setup(QIOChannel *ioc, const char *type,
                                         int64_t num, Error **errp)
{
    g_autoptr(QDict) dict = qdict_new();

    qdict_put_str(dict, "channel-type", type);
    qdict_put_int(dict, "channel-num", num);

    if (!handshake_msg_send(ioc, "setup-channels-start", dict, errp)) {
        return false;
    }

    if (!handshake_ok_recv(ioc, errp)) {
        return false;
    }

    return true;
}

/*
 * After this function returns, all the channels of this type should have
 * been established properly on both sides (including accept()s).
 */
static bool handshake_channel_sync_ready(QIOChannel *ioc, Error **errp)
{
    return handshake_msg_send_ack(ioc, "setup-channels-ready", errp);
}

static bool handshake_channel_sync_complete(QIOChannel *ioc, Error **errp)
{
    return handshake_msg_send_ack(ioc, "setup-channels-complete", errp);
}

/*
 * # Source request for channel setup for a specific type
 * Send: { "type": "setup-channels-start",
 *         "contents": { "channel-type": "multifd", "channel-num": 8 } }
 *
 * # Dest responds, after this, source can safely start connect()s
 * Recv: { "type": "ok" }
 *
 * (Source initiates connections to the other side...)
 *
 * # Source sends ready event saying all connections initiated
 * Send: { "type": "setup-channels-ready" }
 *
 * (Dest accept()s the channels one by one until all done...)
 *
 * # Dest ack, all connections are correctly established
 * Recv: { "type": "ok" }
 *
 * (Source repeats setup all kinds of channels... finally...)
 *
 * # This is the ending message.
 * Send: { "type": "setup-channels-complete" }
 *
 * # Dest ack
 * Recv: { "type": "ok" }
 */
static bool handshake_channel_sync_outgoing(MigrationState *s,
                                            QIOChannel *ioc,
                                            Error **errp)
{
    if (migrate_multifd()) {
        if (!handshake_channel_sync_setup(ioc, "multifd",
                                          migrate_multifd_channels(), errp)) {
            return false;
        }

        if (!multifd_send_setup(errp)) {
            return false;
        }

        if (!handshake_channel_sync_ready(ioc, errp)) {
            return false;
        }
    }

    if (migrate_postcopy_preempt()) {
        if (!handshake_channel_sync_setup(ioc, "postcopy-preempt",
                                          1, errp)) {
            return false;
        }

        /*
         * Note: here we should only setup the channel, rather than
         * postcopy_preempt_channel_wait(): it's done later.
         */
        postcopy_preempt_setup(s);

        if (!handshake_channel_sync_ready(ioc, errp)) {
            return false;
        }
    }

    if (!handshake_channel_sync_complete(ioc, errp)) {
        return false;
    }

    return true;
}

static MigChannelInfo *handshake_channel_find(const char *name)
{
    MigChannelInfo *channel;

    HANDSHAKE_CHANNEL_FOREACH(channel) {
        if (!strcmp(channel->name, name)) {
            return channel;
        }
    }

    return NULL;
}

static bool handshake_channel_sync_incoming(MigrationIncomingState *mis,
                                            QIOChannel *ioc,
                                            Error **errp)
{
    g_autofree const char *type = NULL;
    g_autoptr(QDict) dict = NULL;
    MigChannelInfo *channel;

    /* Normally incoming shouldn't happen twice, but just in case */
    HANDSHAKE_CHANNEL_FOREACH(channel) {
        channel->setup_done = false;
    }

    /* Establish all channels required, driven by source QEMU */
    while (1) {
        const char *channel_type;
        int64_t num;

        if (!handshake_msg_recv(ioc, &type, &dict, errp)) {
            return false;
        }

        if (!strcmp(type, "setup-channels-complete")) {
            /* all done */
            break;
        } else if (strcmp(type, "setup-channels-start")) {
            error_setg(errp, "Unknown message: '%s'", type);
            return false;
        }

        if (!dict) {
            error_setg(errp, "Expected parameters for 'setup-channels-start'");
            return false;
        }

        channel_type = qdict_get_try_str(dict, "channel-type");
        if (!channel_type) {
            error_setg(errp, "Invalid 'channel-type' in 'setup-channels'");
            return false;
        }

        num = qdict_get_try_int(dict, "channel-num", -1);
        if (num < 0) {
            error_setg(errp, "Invalid 'channel-num' in 'setup-channels'");
            return false;
        }

        channel = handshake_channel_find(channel_type);
        if (!channel) {
            error_setg(errp, "Unknown channel type: '%s'", channel_type);
            return false;
        }

        if (channel->setup_done) {
            error_setg(errp, "Channel '%s' already setup", channel_type);
            return false;
        }

        if (!channel->enabled()) {
            error_setg(errp, "Feature '%s' not enabled", channel->name);
            return false;
        }

        migration_handshake_channel_prepare(mis,
                                            channel - handshake_channels,
                                            num);

        /*
         * Send OK only after listen ports all ready; source can start
         * connections right after getting it.
         */
        if (!handshake_ok_send(ioc, errp)) {
            return false;
        }

        g_clear_pointer((char **)&type, g_free);
        if (!handshake_msg_recv(ioc, &type, NULL, errp)) {
            return false;
        }

        if (strcmp(type, "setup-channels-ready")) {
            error_setg(errp, "Expecting 'setup-channels-ready', got '%s'",
                       type);
            return false;
        }

        /* Now source sends all connect()s, wait for them to all establish */
        trace_mig_handshake_channel_wait(channel->name, 0);
        mig_event_wait(&mis->handshake.channel_done);
        trace_mig_handshake_channel_wait(channel->name, 1);

        if (!handshake_ok_send(ioc, errp)) {
            return false;
        }

        channel->setup_done = true;

        qobject_unref(dict);
        dict = NULL;
        g_clear_pointer((char **)&type, g_free);
    }

    /* At completion, making sure all required channels are setup */
    HANDSHAKE_CHANNEL_FOREACH(channel) {
        if (channel->enabled() && !channel->setup_done) {
            error_setg(errp, "Channel '%s' required but not setup",
                       channel->name);
            return false;
        }
    }

    /* Reset channel info to catch bug */
    migration_handshake_channel_prepare(mis, CH_NONE, 0);

    if (!handshake_ok_send(ioc, errp)) {
        return false;
    }

    return true;
}
