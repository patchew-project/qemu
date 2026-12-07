/*
 * QEMU IGVM interface
 *
 * Copyright (C) 2023-2024 SUSE
 *
 * Authors:
 *  Roy Hopkins <roy.hopkins@randomman.co.uk>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"

#include "system/igvm.h"
#include "system/igvm-cfg.h"
#include "system/igvm-internal.h"
#include "system/cpus.h"
#include "system/reset.h"
#include "system/runstate.h"
#include "qom/object_interfaces.h"
#include "hw/core/qdev.h"
#include "hw/core/boards.h"

#include "trace.h"

static char *get_igvm(Object *obj, Error **errp)
{
    IgvmCfg *igvm = IGVM_CFG(obj);
    return g_strdup(igvm->filename);
}

static void set_igvm(Object *obj, const char *value, Error **errp)
{
    IgvmCfg *igvm = IGVM_CFG(obj);
    g_free(igvm->filename);
    igvm->filename = g_strdup(value);
}

static char *get_cmdline(Object *obj, Error **errp)
{
    IgvmCfg *igvm = IGVM_CFG(obj);
    return g_strdup(igvm->cmdline);
}

static void set_cmdline(Object *obj, const char *value, Error **errp)
{
    IgvmCfg *igvm = IGVM_CFG(obj);
    g_free(igvm->cmdline);
    igvm->cmdline = g_strdup(value);
}

static ResettableState *igvm_reset_state(Object *obj)
{
    IgvmCfg *igvm = IGVM_CFG(obj);
    return &igvm->reset_state;
}

static void igvm_reset_enter(Object *obj, ResetType type)
{
    trace_igvm_reset_enter(type);
}

static void igvm_reset_hold(Object *obj, ResetType type)
{
    MachineState *ms = MACHINE(qdev_get_machine());
    IgvmCfg *igvm = IGVM_CFG(obj);

    trace_igvm_reset_hold(type);

    /* cleanup existing memory regions first */
    qigvm_cleanup_memory(igvm);
    qigvm_process_file(igvm, ms, false, &error_fatal);

    /*
     * During confidential guest initialization,
     * cpu_synchronize_all_post_init() is called from
     * qemu_machine_creation_done() -> qdev_machine_creation_done().
     * Thereafter, the same function qdev_machine_creation_done() calls
     * qemu_system_reset() -> pc_machine_reset() -> qemu_devices_reset()
     * which initiates a call to this reset function. Since the launch
     * state of the system is still unlocked, qemu_system_reset() subsequently
     * calls cpu_synchronize_all_post_reset() as this pushes the state of the
     * vcpus as was defined in IGVM from QEMU to kvm. Subsequently,
     * qmp_x_exit_preconfig() calls qmp_cont() -> vm_start() ->
     * vm_prepare_start() -> vm_state_notify() -> sev_vm_state_change()
     * -> launch_finish() which finalizes and locks-in the state.
     * When confidential SEV-SNP guests are reset, launch_finish() is called
     * from qemu_devices_reset() -> sev_handle_reset() in the reset exit stage
     * (so after this current function is called). Therefore,
     * cpu_synchronize_all_post_init() is not called from qemu_system_reset()
     * later (cpus_are_resettable() is false). Hence, the CPU state as has
     * been parsed by the IGVM loader is never pushed down to kvm.
     * In order to fix this, we need to call cpu_synchronize_all_post_init()
     * here when confidential guest state was rebuilt as a part of the reset
     * process.
     * For non-confidential guests, since the guest state is never locked,
     * the force rebuilding of the state will cause qemu_system_reset() to call
     * cpu_synchronize_all_post_init(). So there is no need to do anything
     * additionally here.
     */
    if (ms->cgs && guest_state_was_rebuilt()) {
        cpu_synchronize_all_post_init();
    }
}

static void igvm_reset_exit(Object *obj, ResetType type)
{
    trace_igvm_reset_exit(type);
}

static void igvm_complete(UserCreatable *uc, Error **errp)
{
    IgvmCfg *igvm = IGVM_CFG(uc);

    igvm->file = qigvm_file_init(igvm->filename, errp);
    QTAILQ_INIT(&igvm->memory_regions);
}

OBJECT_DEFINE_TYPE_WITH_INTERFACES(IgvmCfg, igvm_cfg, IGVM_CFG, OBJECT,
                                   { TYPE_USER_CREATABLE },
                                   { TYPE_RESETTABLE_INTERFACE },
                                   { NULL })

static void igvm_cfg_class_init(ObjectClass *oc, const void *data)
{
    IgvmCfgClass *igvmc = IGVM_CFG_CLASS(oc);
    ResettableClass *rc = RESETTABLE_CLASS(oc);
    UserCreatableClass *uc = USER_CREATABLE_CLASS(oc);

    object_class_property_add_str(oc, "file", get_igvm, set_igvm);
    object_class_property_set_description(oc, "file",
                                          "Set the IGVM filename to use");

    object_class_property_add_str(oc, "cmdline", get_cmdline, set_cmdline);
    object_class_property_set_description(oc, "cmdline",
                                          "Set the command line for the "
                                          "software loaded from the IGVM "
                                          "file (copied verbatim, not "
                                          "parsed by QEMU)");

    igvmc->process = qigvm_process_file;

    rc->get_state = igvm_reset_state;
    rc->phases.enter = igvm_reset_enter;
    rc->phases.hold = igvm_reset_hold;
    rc->phases.exit = igvm_reset_exit;

    uc->complete = igvm_complete;
}

static void igvm_cfg_init(Object *obj)
{
    IgvmCfg *igvm = IGVM_CFG(obj);

    igvm->file = -1;
    qemu_register_resettable(obj);
}

static void igvm_cfg_finalize(Object *obj)
{
    IgvmCfg *igvm = IGVM_CFG(obj);

    qemu_unregister_resettable(obj);
    if (igvm->file >= 0) {
        igvm_free(igvm->file);
    }
    g_free(igvm->filename);
    g_free(igvm->cmdline);
}
