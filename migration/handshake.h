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

/* Source QEMU entrance of handshake code, who drives the handshake */
bool migration_handshake_outgoing(MigrationState *s, Error **errp);

/* Dest QEMU entrance of handshake code, who waits for the handshake */
bool migration_handshake_incoming(MigrationIncomingState *s, Error **errp);

/* Enable handshake for socket migrations (if machine supports) */
void migration_handshake_enable(void);

#endif /* MIGRATION_HANDSHAKE_H */
