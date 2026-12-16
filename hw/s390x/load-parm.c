/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "qemu/osdep.h"
#include "hw/s390x/load-parm.h"
#include "hw/core/boards.h"

static const TypeInfo supports_load_parm_info = {
    .parent = TYPE_INTERFACE,
    .name = TYPE_SUPPORTS_LOAD_PARM,
};

static void
supports_load_parm_register_types(void)
{
    type_register_static(&supports_load_parm_info);
}
type_init(supports_load_parm_register_types);

bool machine_supports_load_parm(void)
{
    return object_dynamic_cast(OBJECT(current_machine),
                               TYPE_SUPPORTS_LOAD_PARM) != NULL;
}
