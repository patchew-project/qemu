/*
 * Migration handshake logic.
 *
 * Copyright (c) 2026 Red Hat Inc
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef MIGRATION_HANDSHAKE_H
#define MIGRATION_HANDSHAKE_H

/* Enable handshake for socket migrations (if machine supports) */
void migration_handshake_enable(void);

#endif /* MIGRATION_HANDSHAKE_H */
