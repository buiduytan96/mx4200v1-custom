/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __NSS_RX_BATCH_H
#define __NSS_RX_BATCH_H

/*
 * Per-poll batching of the RX accounting in nss_poll_n2h(), mirroring the
 * checksum observer/diag batches: one poll accumulates locally and flushes
 * once at poll end, before the trailing refill, instead of touching shared
 * counters per descriptor.
 *
 * Requires NSS_RING_ENTRIES to be defined before inclusion (nss_drv.h
 * defines it at the top; the offline harness defines the same value
 * before including this header). u32/u64/u16 and atomic_t /
 * atomic_sub() likewise come from the including context, as with
 * nss_csum_obs.h.
 *
 * Semantics preserved:
 * - rx_type[]/rx_iface[] are a debugfs-only census (sole reader:
 *   nss_rx_show() in nss_core.c, reset at ring start in nss_meminfo.c).
 *   Their visibility shifts from per-descriptor to poll end; no functional
 *   reader exists. They were already plain u64s updated racily by the
 *   concurrent per-queue polls, and the flush keeps that (+=), so totals
 *   after a poll are identical.
 * - buffers_queued stays an atomic_t custody counter. Its decrements are
 *   applied once per poll, but the flush runs before the same poll's
 *   refill, so the refill ceiling check (atomic_read + filled >=
 *   pool_size) still sees the exact value. A concurrent refill from
 *   another poll/SOS between a descriptor's claim and this poll's flush
 *   sees a transiently higher count and therefore under-fills to the same
 *   ceiling; it can never over-fill, and the next refill tops up.
 * - The batch only counts events the old code counted: rx_type/rx_iface
 *   at the top of the loop for every descriptor, and queued_dec only
 *   after a successful lent claim on the RX path (never on desync,
 *   claim-failure, TX-return, message-completion or fall-through
 *   no-claim paths). Totals are therefore identical after every poll.
 *
 * Distinct interfaces per poll are bounded by NSS_RING_ENTRIES: a poll
 * processes at most count <= (ring entries - 1) descriptors (the index
 * difference is masked to NSS_RING_ENTRIES), and each new touched entry
 * consumes one descriptor, so iface_id[]/iface_cnt[] can never fill.
 * The note helper still reports overflow so the caller can fall back to
 * the old direct increment rather than lose a count.
 */
struct nss_rx_batch {
	u64 rx_type[8];
	u32 queued_dec;
	u32 iface_n;
	u16 iface_id[NSS_RING_ENTRIES];
	u16 iface_cnt[NSS_RING_ENTRIES];
};

static inline void nss_rx_batch_init(struct nss_rx_batch *batch)
{
	unsigned int i;

	for (i = 0; i < 8; i++)
		batch->rx_type[i] = 0;
	batch->queued_dec = 0;
	batch->iface_n = 0;
}

/* Record one touched interface. Returns false only if the touched table
 * is full, which the capacity bound above makes unreachable; the caller
 * then counts directly into core->rx_iface[] as before.
 */
static inline bool nss_rx_batch_note_iface(struct nss_rx_batch *batch,
					   unsigned int interface_num)
{
	u32 i;

	for (i = 0; i < batch->iface_n; i++) {
		if (batch->iface_id[i] == interface_num) {
			batch->iface_cnt[i]++;
			return true;
		}
	}
	if (batch->iface_n >= NSS_RING_ENTRIES)
		return false;
	batch->iface_id[batch->iface_n] = interface_num;
	batch->iface_cnt[batch->iface_n] = 1;
	batch->iface_n++;
	return true;
}

static inline void nss_rx_batch_flush(struct nss_rx_batch *batch,
				      u64 *rx_type, u64 *rx_iface,
				      atomic_t *buffers_queued)
{
	unsigned int i;
	u32 j;

	for (i = 0; i < 8; i++) {
		if (batch->rx_type[i])
			rx_type[i] += batch->rx_type[i];
	}
	for (j = 0; j < batch->iface_n; j++)
		rx_iface[batch->iface_id[j]] += batch->iface_cnt[j];
	if (batch->queued_dec)
		atomic_sub(batch->queued_dec, buffers_queued);
}

#endif /* __NSS_RX_BATCH_H */
