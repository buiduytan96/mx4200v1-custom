/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __NSS_DIAG_H
#define __NSS_DIAG_H

/* Debug-only per-core counters for the SOS/refill path. The caller provides
 * u64, atomic64_t and the kernel atomic64 accessors; the same header is
 * compiled by offline tests with real atomic builtins.
 *
 * Ring structure: NSS_RING_ENTRIES=128 descriptors, but the h2n refill loop
 * keeps one slot empty (next == nss_index stops it), so at most 127 buffers
 * can be posted per call. The outcome target is min(budget, ring usable).
 * Updates are one outcome atomic per refill call (plus one posted atomic
 * when filled>0), never per buffer.
 *
 * Caller provides u64, atomic64_t, atomic64 accessors and Linux
 * smp_wmb()/smp_rmb() barriers. nss_diag_init() initializes all fields
 * explicitly; nss_diag_reset() is the single reset writer on the cold ring
 * startup path (never on IRQ/refill/poll hot paths).
 *
 * Refill posted/outcome fields are u64 written only by nss_diag_refill_done(),
 * called with the single h2n empty-buffer ring spinlock held for both SOS and
 * N2H, so they have one writer at a time. READ_ONCE/WRITE_ONCE keep aligned
 * single-copy accesses for concurrent nss_diag_emit() without atomic RMW.
 * snapshot_seq, irq_sos and sos_polls stay atomic64_t: reset, IRQ and poll
 * paths do not share that ring lock.
 */
enum nss_refill_src {
	NSS_REFILL_SRC_SOS = 0,
	NSS_REFILL_SRC_N2H = 1,
	NSS_DIAG_SRC_MAX,
};

enum nss_refill_stop {
	NSS_REFILL_STOP_BUDGET = 0,
	NSS_REFILL_STOP_CAP,
	NSS_REFILL_STOP_RING_FULL,
	NSS_REFILL_STOP_ALLOC_FAIL,
	NSS_REFILL_STOP_MAP_FAIL,
	NSS_REFILL_STOP_LENT_FAIL,
	NSS_REFILL_STOP_OTHER,
};

struct nss_diag {
	atomic64_t snapshot_seq;
	atomic64_t irq_sos;
	atomic64_t sos_polls;
	u64 refill_posted[NSS_DIAG_SRC_MAX];
	u64 full_budget[NSS_DIAG_SRC_MAX];
	u64 full_ring[NSS_DIAG_SRC_MAX];
	u64 full_other[NSS_DIAG_SRC_MAX];
	u64 partial_ring[NSS_DIAG_SRC_MAX];
	u64 partial_cap[NSS_DIAG_SRC_MAX];
	u64 partial_alloc[NSS_DIAG_SRC_MAX];
	u64 partial_map[NSS_DIAG_SRC_MAX];
	u64 partial_lent[NSS_DIAG_SRC_MAX];
	u64 partial_other[NSS_DIAG_SRC_MAX];
	u64 zero_cap[NSS_DIAG_SRC_MAX];
	u64 zero_ring[NSS_DIAG_SRC_MAX];
	u64 zero_alloc[NSS_DIAG_SRC_MAX];
	u64 zero_map[NSS_DIAG_SRC_MAX];
	u64 zero_lent[NSS_DIAG_SRC_MAX];
	u64 zero_other[NSS_DIAG_SRC_MAX];
} __aligned(64);

typedef void (*nss_diag_emit_fn)(void *ctx, const char *key, u64 value);

static inline void nss_diag_clear(struct nss_diag *d)
{
	unsigned int src;

	atomic64_set(&d->irq_sos, 0);
	atomic64_set(&d->sos_polls, 0);
	for (src = 0; src < NSS_DIAG_SRC_MAX; src++) {
		WRITE_ONCE(d->refill_posted[src], 0);
		WRITE_ONCE(d->full_budget[src], 0);
		WRITE_ONCE(d->full_ring[src], 0);
		WRITE_ONCE(d->full_other[src], 0);
		WRITE_ONCE(d->partial_ring[src], 0);
		WRITE_ONCE(d->partial_cap[src], 0);
		WRITE_ONCE(d->partial_alloc[src], 0);
		WRITE_ONCE(d->partial_map[src], 0);
		WRITE_ONCE(d->partial_lent[src], 0);
		WRITE_ONCE(d->partial_other[src], 0);
		WRITE_ONCE(d->zero_cap[src], 0);
		WRITE_ONCE(d->zero_ring[src], 0);
		WRITE_ONCE(d->zero_alloc[src], 0);
		WRITE_ONCE(d->zero_map[src], 0);
		WRITE_ONCE(d->zero_lent[src], 0);
		WRITE_ONCE(d->zero_other[src], 0);
	}
}

/* Explicit cold init for a fresh instance (after kzalloc in probe). */
static inline void nss_diag_init(struct nss_diag *d)
{
	atomic64_set(&d->snapshot_seq, 0);
	nss_diag_clear(d);
}

/* Single reset writer: cold ring-start path under core lifecycle before any
 * IRQ is requested. Odd seq means reset in progress; even seq is complete.
 * smp_wmb pairs with the reader smp_rmb on both sequence edges.
 */
static inline void nss_diag_reset(struct nss_diag *d)
{
	atomic64_inc(&d->snapshot_seq);
	smp_wmb();	/* publish odd seq before clearing counters */
	nss_diag_clear(d);
	smp_wmb();	/* publish cleared counters before even seq */
	atomic64_inc(&d->snapshot_seq);
}

/* One atomic per actual SOS interrupt; other causes are not counted here. */
static inline void nss_diag_note_irq_sos(struct nss_diag *d)
{
	atomic64_inc(&d->irq_sos);
}

/* One atomic per SOS NAPI poll. sos_polls_zero is derived from SOS zero
 * outcomes at emit (every SOS poll calls nss_refill() exactly once).
 */
static inline void nss_diag_sos_poll_done(struct nss_diag *d, int filled)
{
	(void)filled;
	atomic64_inc(&d->sos_polls);
}

/* Explicit, reachable target: min(budget, ring usable slots). */
static inline int nss_diag_refill_target(int budget, int ring_capacity)
{
	if (budget <= 0 || ring_capacity <= 0)
		return 0;
	return budget < ring_capacity ? budget : ring_capacity;
}

/* Caller holds the h2n empty-buffer ring spinlock: one writer at a time. */
static inline void nss_diag_inc_locked(u64 *v)
{
	WRITE_ONCE(*v, READ_ONCE(*v) + 1);
}

static inline void nss_diag_add_locked(u64 *v, int n)
{
	WRITE_ONCE(*v, READ_ONCE(*v) + (u64)n);
}

/* One outcome update per nss_refill() call, plus one posted add if filled>0.
 * filled==0: zero_* reason only (no-op cap/ring/other are not failures).
 * 0<filled<target: partial_* reason; alloc/map/lent are real failures.
 * filled>=target (target>0): full_* reason:
 *   full_budget = stopped by budget (budget <= usable ring),
 *   full_ring   = stopped by ring guard (filled == usable ring),
 *   full_other  = reached target by cap/other stop.
 * A failure stop before target is partial_*_fail, never full.
 */
static inline void nss_diag_refill_done(struct nss_diag *d,
					enum nss_refill_src src,
					int budget, int filled,
					enum nss_refill_stop stop,
					int ring_capacity)
{
	int target;

	if ((unsigned int)src >= NSS_DIAG_SRC_MAX)
		return;

	target = nss_diag_refill_target(budget, ring_capacity);
	if (filled > 0)
		nss_diag_add_locked(&d->refill_posted[src], filled);

	if (filled <= 0) {
		switch (stop) {
		case NSS_REFILL_STOP_CAP:
			nss_diag_inc_locked(&d->zero_cap[src]);
			break;
		case NSS_REFILL_STOP_RING_FULL:
			nss_diag_inc_locked(&d->zero_ring[src]);
			break;
		case NSS_REFILL_STOP_ALLOC_FAIL:
			nss_diag_inc_locked(&d->zero_alloc[src]);
			break;
		case NSS_REFILL_STOP_MAP_FAIL:
			nss_diag_inc_locked(&d->zero_map[src]);
			break;
		case NSS_REFILL_STOP_LENT_FAIL:
			nss_diag_inc_locked(&d->zero_lent[src]);
			break;
		default:
			nss_diag_inc_locked(&d->zero_other[src]);
			break;
		}
		return;
	}

	if (target > 0 && filled >= target) {
		switch (stop) {
		case NSS_REFILL_STOP_BUDGET:
			nss_diag_inc_locked(&d->full_budget[src]);
			break;
		case NSS_REFILL_STOP_RING_FULL:
			nss_diag_inc_locked(&d->full_ring[src]);
			break;
		default:
			nss_diag_inc_locked(&d->full_other[src]);
			break;
		}
		return;
	}

	switch (stop) {
	case NSS_REFILL_STOP_RING_FULL:
		nss_diag_inc_locked(&d->partial_ring[src]);
		break;
	case NSS_REFILL_STOP_CAP:
		nss_diag_inc_locked(&d->partial_cap[src]);
		break;
	case NSS_REFILL_STOP_ALLOC_FAIL:
		nss_diag_inc_locked(&d->partial_alloc[src]);
		break;
	case NSS_REFILL_STOP_MAP_FAIL:
		nss_diag_inc_locked(&d->partial_map[src]);
		break;
	case NSS_REFILL_STOP_LENT_FAIL:
		nss_diag_inc_locked(&d->partial_lent[src]);
		break;
	default:
		nss_diag_inc_locked(&d->partial_other[src]);
		break;
	}
}

/* Read every atomic once into a local snapshot; totals/relations are computed
 * from those same reads. smp_rmb on both sequence edges (paired with the reset
 * writer smp_wmb) makes snapshot_valid=1 a valid reset-epoch check only: it
 * does NOT make traffic updates transactional. snapshot_valid=0 means reset
 * overlapped this read (seq odd or changed); discard that sample. Under
 * traffic discard deltas whose samples fail snapshot_valid/seq checks, are
 * unstable, or violate expected poll/zero relations (e.g. sos_polls_zero >
 * sos_polls); use repeated stable/idle samples.
 */
static inline void nss_diag_emit(struct nss_diag *d, nss_diag_emit_fn emit,
				 void *ctx)
{
	u64 seq_before = (u64)atomic64_read(&d->snapshot_seq);
	u64 irq_sos;
	u64 sos_polls;
	u64 posted[NSS_DIAG_SRC_MAX];
	u64 full_budget[NSS_DIAG_SRC_MAX];
	u64 full_ring[NSS_DIAG_SRC_MAX];
	u64 full_other[NSS_DIAG_SRC_MAX];
	u64 partial_ring[NSS_DIAG_SRC_MAX];
	u64 partial_cap[NSS_DIAG_SRC_MAX];
	u64 partial_alloc[NSS_DIAG_SRC_MAX];
	u64 partial_map[NSS_DIAG_SRC_MAX];
	u64 partial_lent[NSS_DIAG_SRC_MAX];
	u64 partial_other[NSS_DIAG_SRC_MAX];
	u64 zero_cap[NSS_DIAG_SRC_MAX];
	u64 zero_ring[NSS_DIAG_SRC_MAX];
	u64 zero_alloc[NSS_DIAG_SRC_MAX];
	u64 zero_map[NSS_DIAG_SRC_MAX];
	u64 zero_lent[NSS_DIAG_SRC_MAX];
	u64 zero_other[NSS_DIAG_SRC_MAX];
	u64 seq_after;
	u64 full[NSS_DIAG_SRC_MAX], partial[NSS_DIAG_SRC_MAX];
	u64 zero[NSS_DIAG_SRC_MAX], calls[NSS_DIAG_SRC_MAX];
	u64 zero_sos;
	unsigned int src;

	smp_rmb();	/* order counter reads after seq_before */
	irq_sos = (u64)atomic64_read(&d->irq_sos);
	sos_polls = (u64)atomic64_read(&d->sos_polls);
	for (src = 0; src < NSS_DIAG_SRC_MAX; src++) {
		posted[src] = READ_ONCE(d->refill_posted[src]);
		full_budget[src] = READ_ONCE(d->full_budget[src]);
		full_ring[src] = READ_ONCE(d->full_ring[src]);
		full_other[src] = READ_ONCE(d->full_other[src]);
		partial_ring[src] = READ_ONCE(d->partial_ring[src]);
		partial_cap[src] = READ_ONCE(d->partial_cap[src]);
		partial_alloc[src] = READ_ONCE(d->partial_alloc[src]);
		partial_map[src] = READ_ONCE(d->partial_map[src]);
		partial_lent[src] = READ_ONCE(d->partial_lent[src]);
		partial_other[src] = READ_ONCE(d->partial_other[src]);
		zero_cap[src] = READ_ONCE(d->zero_cap[src]);
		zero_ring[src] = READ_ONCE(d->zero_ring[src]);
		zero_alloc[src] = READ_ONCE(d->zero_alloc[src]);
		zero_map[src] = READ_ONCE(d->zero_map[src]);
		zero_lent[src] = READ_ONCE(d->zero_lent[src]);
		zero_other[src] = READ_ONCE(d->zero_other[src]);
		full[src] = full_budget[src] + full_ring[src] + full_other[src];
		partial[src] = partial_ring[src] + partial_cap[src] +
			       partial_alloc[src] + partial_map[src] +
			       partial_lent[src] + partial_other[src];
		zero[src] = zero_cap[src] + zero_ring[src] + zero_alloc[src] +
			    zero_map[src] + zero_lent[src] + zero_other[src];
		calls[src] = full[src] + partial[src] + zero[src];
	}
	smp_rmb();	/* order seq_after after counter reads */
	seq_after = (u64)atomic64_read(&d->snapshot_seq);
	zero_sos = zero[NSS_REFILL_SRC_SOS];

	emit(ctx, "diag_version", 2);
	emit(ctx, "snapshot_valid",
	     seq_before == seq_after && !(seq_before & 1) ? 1 : 0);
	emit(ctx, "snapshot_seq", seq_before);
	emit(ctx, "irq_sos", irq_sos);
	emit(ctx, "sos_polls", sos_polls);
	emit(ctx, "sos_polls_zero", zero_sos);
	emit(ctx, "sos_zero_cap", zero_cap[NSS_REFILL_SRC_SOS]);
	emit(ctx, "sos_zero_ring_full", zero_ring[NSS_REFILL_SRC_SOS]);
	emit(ctx, "sos_zero_alloc_fail", zero_alloc[NSS_REFILL_SRC_SOS]);
	emit(ctx, "sos_zero_map_fail", zero_map[NSS_REFILL_SRC_SOS]);
	emit(ctx, "sos_zero_lent_fail", zero_lent[NSS_REFILL_SRC_SOS]);
	emit(ctx, "sos_zero_other", zero_other[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_calls_sos", calls[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_calls_n2h", calls[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_posted_total",
	     posted[NSS_REFILL_SRC_SOS] + posted[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_posted_sos", posted[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_posted_n2h", posted[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_full_sos", full[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_full_n2h", full[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_full_budget_sos", full_budget[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_full_budget_n2h", full_budget[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_full_ring_sos", full_ring[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_full_ring_n2h", full_ring[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_full_other_sos", full_other[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_full_other_n2h", full_other[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_partial_sos", partial[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_partial_n2h", partial[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_partial_ring_sos", partial_ring[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_partial_ring_n2h", partial_ring[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_partial_cap_sos", partial_cap[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_partial_cap_n2h", partial_cap[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_partial_alloc_fail_sos",
	     partial_alloc[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_partial_alloc_fail_n2h",
	     partial_alloc[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_partial_map_fail_sos",
	     partial_map[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_partial_map_fail_n2h",
	     partial_map[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_partial_lent_fail_sos",
	     partial_lent[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_partial_lent_fail_n2h",
	     partial_lent[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_partial_other_sos",
	     partial_other[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_partial_other_n2h",
	     partial_other[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_zero_sos", zero[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_zero_n2h", zero[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_fail_alloc_sos",
	     zero_alloc[NSS_REFILL_SRC_SOS] + partial_alloc[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_fail_alloc_n2h",
	     zero_alloc[NSS_REFILL_SRC_N2H] + partial_alloc[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_fail_map_sos",
	     zero_map[NSS_REFILL_SRC_SOS] + partial_map[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_fail_map_n2h",
	     zero_map[NSS_REFILL_SRC_N2H] + partial_map[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_fail_lent_sos",
	     zero_lent[NSS_REFILL_SRC_SOS] + partial_lent[NSS_REFILL_SRC_SOS]);
	emit(ctx, "refill_fail_lent_n2h",
	     zero_lent[NSS_REFILL_SRC_N2H] + partial_lent[NSS_REFILL_SRC_N2H]);
}

#endif /* __NSS_DIAG_H */
