/*
 * Migration handshake logic.
 *
 * Copyright (c) 2026 Red Hat Inc
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"

#include "handshake.h"
#include "migration.h"

void migration_handshake_enable(void)
{
    MigrationState *s = migrate_get_current();

    /* Only enable if the user selected */
    if (s->parameters.handshake) {
        s->handshake_enabled = true;
    }
}
