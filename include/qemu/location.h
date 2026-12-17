/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef QEMU_LOCATION_H
#define QEMU_LOCATION_H

typedef struct Location {
    /* all members are private to location.c */
    enum { LOC_NONE, LOC_CMDLINE, LOC_FILE } kind;
    int num;
    const void *ptr;
    struct Location *prev;
} Location;

Location *loc_push_restore(Location *loc);
Location *loc_push_none(Location *loc);
Location *loc_pop(Location *loc);
Location *loc_save(Location *loc);
void loc_restore(Location *loc);
void loc_set_none(void);
void loc_set_cmdline(char **argv, int idx, int cnt);
void loc_set_file(const char *fname, int lno);
char *loc_as_string(const char *sep);
bool loc_is_none(void);

#endif /* QEMU_LOCATION_H */
