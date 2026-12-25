/*
 * MPAM emulation
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef _MPAM_H_
#define _MPAM_H_

#include "qom/object.h"
#include "qapi/qapi-commands-mpam.h"

#define TYPE_MPAM_MSC_MEM "mpam-msc-mem"
#define TYPE_MPAM_MSC_CACHE "mpam-msc-cache"

/*
 * MMIO window of one MSC: IHI 0099 places the register block in a 16 KiB
 * region (0x4000).
 */
#define MPAM_SIZE 0x4000
#define MPAM_MSC_SLOTS 256
/* IHI 0099: MPAMCFG_PART_SEL.RIS is 4 bits. */
#define MPAM_MSC_MAX_NUM_RIS 16

void mpam_cache_fill_info(Object *obj, MpamCacheInfo *info);

#endif /* _MPAM_H_ */
