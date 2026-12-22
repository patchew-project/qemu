/*
 * GiantVM configuration and vCPU coordination.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef SYSTEM_GVM_H
#define SYSTEM_GVM_H

#include "hw/core/boards.h"

void gvm_parse_local_cpu(const char *arg);
void gvm_set_shm_path(const char *path);
void gvm_configure(MachineState *ms, bool incoming, bool preconfig_requested);

static inline bool gvm_enabled(void)
{
    return current_machine && current_machine->gvm_enabled;
}
#endif /* SYSTEM_GVM_H */
