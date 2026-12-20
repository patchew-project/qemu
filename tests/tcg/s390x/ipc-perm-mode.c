/*
 * Test that IPC_STAT and IPC_SET preserve ipc_perm.mode.
 *
 * On s390x mode is 32 bits wide; converting it as 16 bits yields 0
 * on IPC_STAT and stores 0 on IPC_SET.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <sys/sem.h>
#include <sys/shm.h>

union semun {
    int val;
    struct semid_ds *buf;
};

static void test_shm(void)
{
    struct shmid_ds ds;
    int id;

    id = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0600);
    assert(id != -1);
    assert(shmctl(id, IPC_STAT, &ds) == 0);
    assert((ds.shm_perm.mode & 0777) == 0600);
    ds.shm_perm.mode = 0640;
    assert(shmctl(id, IPC_SET, &ds) == 0);
    assert(shmctl(id, IPC_STAT, &ds) == 0);
    assert((ds.shm_perm.mode & 0777) == 0640);
    assert(shmctl(id, IPC_RMID, NULL) == 0);
}

static void test_sem(void)
{
    struct semid_ds ds;
    union semun arg = { .buf = &ds };
    int id;

    id = semget(IPC_PRIVATE, 1, IPC_CREAT | 0600);
    assert(id != -1);
    assert(semctl(id, 0, IPC_STAT, arg) == 0);
    assert((ds.sem_perm.mode & 0777) == 0600);
    ds.sem_perm.mode = 0640;
    assert(semctl(id, 0, IPC_SET, arg) == 0);
    assert(semctl(id, 0, IPC_STAT, arg) == 0);
    assert((ds.sem_perm.mode & 0777) == 0640);
    assert(semctl(id, 0, IPC_RMID) == 0);
}

static void test_msg(void)
{
    struct msqid_ds ds;
    int id;

    id = msgget(IPC_PRIVATE, IPC_CREAT | 0600);
    assert(id != -1);
    assert(msgctl(id, IPC_STAT, &ds) == 0);
    assert((ds.msg_perm.mode & 0777) == 0600);
    ds.msg_perm.mode = 0640;
    assert(msgctl(id, IPC_SET, &ds) == 0);
    assert(msgctl(id, IPC_STAT, &ds) == 0);
    assert((ds.msg_perm.mode & 0777) == 0640);
    assert(msgctl(id, IPC_RMID, NULL) == 0);
}

int main(void)
{
    test_shm();
    test_sem();
    test_msg();
    return 0;
}
