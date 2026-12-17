/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "qemu/osdep.h"
#include "monitor/hmp.h"

#ifdef CONFIG_HMP

int monitor_puts_len(Monitor *mon, const char *str, size_t len)
{
    if (g_test_initialized() && !g_test_subprocess() &&
        getenv("QTEST_SILENT_ERRORS")) {
        g_test_message("%.*s", (int)len, str);
        return len;
    }
    return -1;
}

#endif
