/*
 * GiantVM configuration and vCPU coordination.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qemu/config-file.h"
#include "qemu/error-report.h"
#include "qemu/module.h"
#include "qemu/option.h"
#include "qemu/sockets.h"
#include "qemu/thread.h"
#include "hw/core/cpu.h"
#include "system/gvm.h"

static QemuOpts *gvm_opts;
static const char *gvm_shm_path;

static QemuOptsList qemu_local_cpu_opts = {
    .name = "local-cpu",
    .implied_opt_name = "cpus",
    .merge_lists = true,
    .head = QTAILQ_HEAD_INITIALIZER(qemu_local_cpu_opts.head),
    .desc = {
        { .name = "cpus", .type = QEMU_OPT_NUMBER },
        { .name = "start", .type = QEMU_OPT_NUMBER },
        { .name = "iplist", .type = QEMU_OPT_STRING },
        { /* end of list */ }
    },
};

static void gvm_register_opts(void)
{
    qemu_add_opts(&qemu_local_cpu_opts);
}
opts_init(gvm_register_opts);

void gvm_parse_local_cpu(const char *arg)
{
    if (gvm_opts) {
        error_report("-local-cpu may only be specified once");
        exit(EXIT_FAILURE);
    }
    gvm_opts = qemu_opts_parse_noisily(&qemu_local_cpu_opts, arg, false);
    if (!gvm_opts) {
        exit(EXIT_FAILURE);
    }
}

void gvm_set_shm_path(const char *path)
{
    gvm_shm_path = path;
}

/* Called after machine options, before accelerator and RAM initialization. */
void gvm_configure(MachineState *ms, bool incoming, bool preconfig_requested)
{
    uint64_t count, start;
    g_auto(GStrv) tokens = NULL;
    const char *iplist;
    unsigned int nodes = 0;
    int i;

    if (!gvm_opts) {
        if (gvm_shm_path) {
            error_report("-shm-path requires -local-cpu");
            exit(EXIT_FAILURE);
        }
        return;
    }

    count = qemu_opt_get_number(gvm_opts, "cpus", 0);
    start = qemu_opt_get_number(gvm_opts, "start", 0);
    iplist = qemu_opt_get(gvm_opts, "iplist");
    if (!gvm_shm_path || !*gvm_shm_path || !iplist || !*iplist) {
        error_report("GVM requires -shm-path and two peer IPv4 addresses");
        exit(EXIT_FAILURE);
    }
    if (!object_dynamic_cast(OBJECT(ms), "generic-pc-machine") ||
        ms->smp.max_cpus != ms->smp.cpus || ms->memdev ||
        ms->ram_slots || ms->cgs || incoming || preconfig_requested ||
        ms->ram_size != ms->maxram_size) {
        error_report("GVM requires a PC with fixed CPUs and RAM; explicit "
                     "memory backends, incoming migration and preconfig "
                     "are not supported");
        exit(EXIT_FAILURE);
    }
    if (!count || count > ms->smp.cpus / 2 ||
        count * 2 != ms->smp.cpus || (start != 0 && start != count)) {
        error_report("GVM requires two equal, aligned vCPU partitions");
        exit(EXIT_FAILURE);
    }

    tokens = g_strsplit_set(iplist, " \t\n\r\v\f", -1);
    for (i = 0; tokens[i]; i++) {
        struct in_addr address;

        if (!*tokens[i]) {
            continue;
        }
        if (inet_pton(AF_INET, tokens[i], &address) != 1) {
            error_report("GVM peer address is not IPv4: %s", tokens[i]);
            exit(EXIT_FAILURE);
        }
        nodes++;
    }
    if (nodes != 2) {
        error_report("GVM requires exactly two peer addresses");
        exit(EXIT_FAILURE);
    }

    ms->gvm_enabled = true;
    ms->shm_path = gvm_shm_path;
    ms->local_cpus = count;
    ms->local_cpu_start_index = start;
    ms->qemu_nums = nodes;
    ms->cluster_iplist = iplist;
}

/* Remote vCPU stop acknowledgements, protected by qemu_remote_mutex. */
static int wait_remote_cpu_count;
static unsigned int remote_cpu_wake_generation;
static unsigned int remote_cpu_request_generation;
static bool remote_cpu_request_in_progress;
static QemuCond qemu_remote_cpu_cond;
static QemuCond qemu_remote_cpu_ack_cond;
static QemuMutex qemu_remote_mutex;

void gvm_init_remote_cpus(void)
{
    qemu_cond_init(&qemu_remote_cpu_cond);
    qemu_cond_init(&qemu_remote_cpu_ack_cond);
    qemu_mutex_init(&qemu_remote_mutex);
}

void gvm_notify_unplug(void)
{
    qemu_mutex_lock(&qemu_remote_mutex);
    remote_cpu_wake_generation++;
    qemu_cond_broadcast(&qemu_remote_cpu_cond);
    qemu_mutex_unlock(&qemu_remote_mutex);
}

/* Serialize remote placeholder stop acknowledgements by request generation. */
void gvm_wait_for_unplug(CPUState *cpu)
{
    unsigned int generation = 0;

    qemu_mutex_lock(&qemu_remote_mutex);
    for (;;) {
        while (generation == remote_cpu_wake_generation) {
            qemu_cond_wait(&qemu_remote_cpu_cond, &qemu_remote_mutex);
        }
        if (cpu->unplug) {
            break;
        }
        generation = remote_cpu_wake_generation;
        cpu->stopped = true;
        /* Removing another placeholder does not require an ack. */
        if (remote_cpu_request_in_progress &&
            generation == remote_cpu_request_generation) {
            assert(wait_remote_cpu_count > 0);
            if (--wait_remote_cpu_count == 0) {
                qemu_cond_broadcast(&qemu_remote_cpu_ack_cond);
            }
        }
    }
    qemu_mutex_unlock(&qemu_remote_mutex);
}

void gvm_wake_remote_cpus(void)
{
    MachineState *ms = MACHINE(qdev_get_machine());

    if (!gvm_enabled()) {
        return;
    }

    qemu_mutex_lock(&qemu_remote_mutex);
    /* Do not overwrite another caller's outstanding acknowledgement count. */
    while (remote_cpu_request_in_progress) {
        qemu_cond_wait(&qemu_remote_cpu_ack_cond, &qemu_remote_mutex);
    }
    remote_cpu_request_in_progress = true;
    wait_remote_cpu_count = ms->smp.cpus - ms->local_cpus;
    remote_cpu_request_generation = ++remote_cpu_wake_generation;
    qemu_cond_broadcast(&qemu_remote_cpu_cond);
    while (wait_remote_cpu_count > 0) {
        qemu_cond_wait(&qemu_remote_cpu_ack_cond, &qemu_remote_mutex);
    }
    remote_cpu_request_in_progress = false;
    qemu_cond_broadcast(&qemu_remote_cpu_ack_cond);
    qemu_mutex_unlock(&qemu_remote_mutex);
}
