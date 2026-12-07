/*
 * Migration handshake logic.
 *
 * Copyright (c) 2026 Red Hat Inc
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef MIGRATION_HANDSHAKE_H
#define MIGRATION_HANDSHAKE_H

#include "channel.h"

typedef bool (*outgoing_handler)(MigrationState *s, QIOChannel *ioc,
                                 Error **errp);
typedef bool (*incoming_handler)(MigrationIncomingState *mis, QIOChannel *ioc,
                                 Error **errp);

/*
 * @MigEvent: A generic event that can be used in either a coroutine or a
 * thread.  It contains one @CoEvent handling coroutine, and @QemuEvent
 * handling thread.
 *
 * When event happens, we simply set both events to make sure no matter
 * which context the caller is in, it got notified and kicked up.
 *
 * TBD: after we threadify loadvm, we can drop @CoEvent completely, IOW
 * switch @MigEvent to a @QemuEvent.
 */
typedef struct {
    EventNotifier e;
    AioContext *ctx;
    Coroutine *co;
} CoEvent;

typedef struct {
    CoEvent co_event;
    QemuEvent thread_event;
} MigEvent;

void mig_event_init(MigEvent *event);
void mig_event_reset(MigEvent *event);
void mig_event_set(MigEvent *event);
void mig_event_wait(MigEvent *event);

typedef struct {
    /* The type of channel to be accepted */
    MigChannelType channel_current;
    /* The number of such channels to be accepted */
    unsigned int channel_remaining;
    /* Notified when all channels of this type is established */
    MigEvent channel_done;
} MigIncomingHandshakeState;

void migration_handshake_incoming_state_init(MigIncomingHandshakeState *s);

/* Source QEMU entrance of handshake code, who drives the handshake */
bool migration_handshake_outgoing(MigrationState *s, Error **errp);

/* Dest QEMU entrance of handshake code, who waits for the handshake */
bool migration_handshake_incoming(MigrationIncomingState *s, Error **errp);

/* Enable handshake for socket migrations (if machine supports) */
void migration_handshake_enable(void);

/* Prepare for the upcoming channel establish routines for one specific type */
void migration_handshake_channel_prepare(MigrationIncomingState *mis,
                                         MigChannelType ch, unsigned int num);

#endif /* MIGRATION_HANDSHAKE_H */
