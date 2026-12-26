/* Nintendo DS Interprocess Communication: IPCSYNC and bidirectional 16-word IPCFIFO.
 * GPL-2.0-or-later. Written from GBATEK "DS Interprocess Communication (IPC)". */
#include <string.h>
#include "nds_internal.h"

void nds_ipc_reset(bb_nds *nds)
{
	memset(&nds->ipc, 0, sizeof(nds->ipc));
}

uint16_t nds_ipc_read_sync(const bb_nds *nds, unsigned cpu_idx)
{
	if (cpu_idx == 0) nds_sched_sync_peer((bb_nds *)nds);
	unsigned remote = cpu_idx ^ 1u;
	uint16_t in = (uint16_t)((nds->ipc.sync[remote] >> 8) & 0x0Fu);
	return (uint16_t)((nds->ipc.sync[cpu_idx] & 0x4F00u) | in);
}

void nds_ipc_write_sync(bb_nds *nds, unsigned cpu_idx, uint16_t val)
{
	if (cpu_idx == 0) nds_sched_sync_peer(nds);
	unsigned remote = cpu_idx ^ 1u;
	nds->ipc.sync[cpu_idx] = (uint16_t)(val & 0x4F00u);
	if ((val & (1u << 13)) && (nds->ipc.sync[remote] & (1u << 14)))
		nds_irq_raise(nds, remote, NDS_IRQ_IPCSYNC);
	(cpu_idx == 0 ? &nds->arm9 : &nds->arm7)->yield_req = true;
}

uint16_t nds_ipc_read_fifocnt(const bb_nds *nds, unsigned cpu_idx)
{
	if (cpu_idx == 0) nds_sched_sync_peer((bb_nds *)nds);
	unsigned remote = cpu_idx ^ 1u;
	const nds_fifo *tx = &nds->ipc.fifo[cpu_idx];
	const nds_fifo *rx = &nds->ipc.fifo[remote];
	uint16_t v = (uint16_t)(nds->ipc.fifocnt[cpu_idx] & 0xC404u);
	if (tx->count == 0) v |= 1u << 0;
	if (tx->count == 16) v |= 1u << 1;
	if (rx->count == 0) v |= 1u << 8;
	if (rx->count == 16) v |= 1u << 9;
	return v;
}

void nds_ipc_write_fifocnt(bb_nds *nds, unsigned cpu_idx, uint16_t val)
{
	if (cpu_idx == 0) nds_sched_sync_peer(nds);
	unsigned remote = cpu_idx ^ 1u;
	nds_fifo *tx = &nds->ipc.fifo[cpu_idx];
	nds_fifo *rx = &nds->ipc.fifo[remote];
	uint16_t old = nds->ipc.fifocnt[cpu_idx];

	if (val & (1u << 3)) {
		tx->head = tx->tail = tx->count = 0;
		tx->last_read = 0;
	}
	uint16_t err = (val & (1u << 14)) ? 0u : (old & (1u << 14));
	uint16_t next = (uint16_t)((val & 0x8404u) | err);
	nds->ipc.fifocnt[cpu_idx] = next;

	/* Enabling send-empty IRQ while already empty, or recv-not-empty IRQ while non-empty, triggers immediately. */
	if (!(old & (1u << 2)) && (next & (1u << 2)) && tx->count == 0)
		nds_irq_raise(nds, cpu_idx, NDS_IRQ_IPC_EMPTY);
	if (!(old & (1u << 10)) && (next & (1u << 10)) && rx->count > 0)
		nds_irq_raise(nds, cpu_idx, NDS_IRQ_IPC_RECV);
	(cpu_idx == 0 ? &nds->arm9 : &nds->arm7)->yield_req = true;
}

void nds_ipc_fifo_send(bb_nds *nds, unsigned cpu_idx, uint32_t val)
{
	if (cpu_idx == 0) nds_sched_sync_peer(nds);
	unsigned remote = cpu_idx ^ 1u;
	if (!(nds->ipc.fifocnt[cpu_idx] & (1u << 15)))
		return;
	nds_fifo *tx = &nds->ipc.fifo[cpu_idx];
	if (tx->count >= 16) {
		nds->ipc.fifocnt[cpu_idx] |= (1u << 14);
		return;
	}
	bool was_empty = (tx->count == 0);
	tx->buf[tx->tail] = val;
	tx->tail = (uint8_t)((tx->tail + 1u) & 15u);
	tx->count++;
	if (was_empty && (nds->ipc.fifocnt[remote] & (1u << 10)))
		nds_irq_raise(nds, remote, NDS_IRQ_IPC_RECV);
	(cpu_idx == 0 ? &nds->arm9 : &nds->arm7)->yield_req = true;
}

uint32_t nds_ipc_fifo_recv(bb_nds *nds, unsigned cpu_idx)
{
	if (cpu_idx == 0) nds_sched_sync_peer(nds);
	unsigned remote = cpu_idx ^ 1u;
	nds_fifo *rx = &nds->ipc.fifo[remote];
	if (!(nds->ipc.fifocnt[cpu_idx] & (1u << 15)))
		return rx->count > 0 ? rx->buf[rx->head] : rx->last_read;
	if (rx->count == 0) {
		nds->ipc.fifocnt[cpu_idx] |= (1u << 14);
		return rx->last_read;
	}
	uint32_t val = rx->buf[rx->head];
	rx->head = (uint8_t)((rx->head + 1u) & 15u);
	rx->count--;
	rx->last_read = val;
	if (rx->count == 0 && (nds->ipc.fifocnt[remote] & (1u << 2)))
		nds_irq_raise(nds, remote, NDS_IRQ_IPC_EMPTY);
	(cpu_idx == 0 ? &nds->arm9 : &nds->arm7)->yield_req = true;
	return val;
}
