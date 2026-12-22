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
void gvm_init_remote_cpus(void);
void gvm_notify_unplug(void);
void gvm_wait_for_unplug(CPUState *cpu);
void gvm_wake_remote_cpus(void);

static inline bool gvm_enabled(void)
{
    return current_machine && current_machine->gvm_enabled;
}

static inline bool gvm_cpu_is_local(int index)
{
    MachineState *ms = current_machine;

    return !gvm_enabled() ||
           (index >= ms->local_cpu_start_index &&
            index < ms->local_cpu_start_index + ms->local_cpus);
}

static inline bool gvm_is_bsp(void)
{
    return gvm_enabled() && current_machine->local_cpu_start_index == 0;
}

static inline bool gvm_is_ap(void)
{
    return gvm_enabled() && current_machine->local_cpu_start_index != 0;
}

#endif /* SYSTEM_GVM_H */
