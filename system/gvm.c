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
