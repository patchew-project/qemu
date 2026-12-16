/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef S390X_LOAD_PARM_H
#define S390X_LOAD_PARM_H

#include "qom/object.h"

#define TYPE_SUPPORTS_LOAD_PARM "supports-load-parm"

bool machine_supports_load_parm(void);

#endif /* S390X_LOAD_PARM_H */
