/*
 * Test that semctl(IPC_STAT) reports sem_otime and sem_ctime.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <string.h>
#include <sys/utsname.h>
#include <sys/ipc.h>
#include <sys/sem.h>
#include <time.h>

union semun {
    int val;
    struct semid_ds *buf;
};

int main(void)
{
    struct sembuf op = { .sem_num = 0, .sem_op = 1, .sem_flg = 0 };
    struct semid_ds ds;
    union semun arg = { .buf = &ds };
    time_t before, after;
    struct utsname u;
    int id;

    /*
     * hppa and 32-bit sparc put the high word of each time first, like
     * 32-bit ppc, but QEMU does not handle them yet.
     */
    assert(uname(&u) == 0);
    if (!strcmp(u.machine, "parisc") || !strcmp(u.machine, "sparc")) {
        return 0;
    }

    before = time(NULL);
    id = semget(IPC_PRIVATE, 1, IPC_CREAT | 0600);
    assert(id != -1);
    assert(semop(id, &op, 1) == 0);
    after = time(NULL);

    memset(&ds, 0, sizeof(ds));
    assert(semctl(id, 0, IPC_STAT, arg) == 0);
    assert(ds.sem_otime >= before && ds.sem_otime <= after);
    assert(ds.sem_ctime >= before && ds.sem_ctime <= after);
    assert(semctl(id, 0, IPC_RMID) == 0);
    return 0;
}
