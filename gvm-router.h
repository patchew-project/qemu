/*
 * GiantVM I/O and interrupt routing.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef GVM_ROUTER_H
#define GVM_ROUTER_H

#include "exec/hwaddr.h"
#include "exec/memattrs.h"

struct kvm_coalesced_mmio;
struct kvm_irq_routing;
struct kvm_run;

int gvm_kvm_enable_irq_forwarding(void);
int gvm_router_handle_irq(struct kvm_run *run);
void gvm_router_forward_eoi(int vector);

void gvm_router_start(void);
void gvm_router_stop(void);
bool gvm_router_is_ready(void);

void gvm_router_forward_mmio(hwaddr addr, MemTxAttrs attrs, uint8_t *data,
                             int len, bool is_write);
void gvm_router_forward_pio(uint16_t port, MemTxAttrs attrs, void *data,
                            int direction, int size, uint32_t count,
                            bool broadcast);
void gvm_router_forward_coalesced_io(struct kvm_coalesced_mmio *ent);

void gvm_router_forward_ioapic_irq(int irq, int level);
void gvm_router_forward_irq_routes(struct kvm_irq_routing *routing);

void gvm_router_forward_shutdown(void);
void gvm_router_forward_reset(void);
void gvm_router_fetch_kvmclock(uint64_t *clock);

#endif /* GVM_ROUTER_H */
