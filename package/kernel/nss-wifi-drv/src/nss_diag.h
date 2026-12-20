/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __NSS_DIAG_H
#define __NSS_DIAG_H

/* Debug-only per-core counters for the SOS/refill path. The caller provides
 * u64, atomic64_t and the kernel atomic64 accessors; the same header is
 * compiled by the offline userspace unit test with real atomic builtins.
 * Updates are batched once per refill/poll, never per buffer.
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
	atomic64_t irq_sos;
	atomic64_t sos_polls;
	atomic64_t sos_polls_zero;
	atomic64_t refill_calls[NSS_DIAG_SRC_MAX];
	atomic64_t refill_posted[NSS_DIAG_SRC_MAX];
	atomic64_t refill_full[NSS_DIAG_SRC_MAX];
	atomic64_t refill_partial[NSS_DIAG_SRC_MAX];
	atomic64_t refill_zero[NSS_DIAG_SRC_MAX];
	atomic64_t refill_zero_cap[NSS_DIAG_SRC_MAX];
	atomic64_t refill_zero_ring_full[NSS_DIAG_SRC_MAX];
	atomic64_t refill_zero_alloc[NSS_DIAG_SRC_MAX];
	atomic64_t refill_zero_map[NSS_DIAG_SRC_MAX];
	atomic64_t refill_zero_lent[NSS_DIAG_SRC_MAX];
	atomic64_t refill_zero_other[NSS_DIAG_SRC_MAX];
	atomic64_t refill_fail_alloc[NSS_DIAG_SRC_MAX];
	atomic64_t refill_fail_map[NSS_DIAG_SRC_MAX];
	atomic64_t refill_fail_lent[NSS_DIAG_SRC_MAX];
};

typedef void (*nss_diag_emit_fn)(void *ctx, const char *key, u64 value);

static inline void nss_diag_reset(struct nss_diag *d)
{
	unsigned int src;

	atomic64_set(&d->irq_sos, 0);
	atomic64_set(&d->sos_polls, 0);
	atomic64_set(&d->sos_polls_zero, 0);
	for (src = 0; src < NSS_DIAG_SRC_MAX; src++) {
		atomic64_set(&d->refill_calls[src], 0);
		atomic64_set(&d->refill_posted[src], 0);
		atomic64_set(&d->refill_full[src], 0);
		atomic64_set(&d->refill_partial[src], 0);
		atomic64_set(&d->refill_zero[src], 0);
		atomic64_set(&d->refill_zero_cap[src], 0);
		atomic64_set(&d->refill_zero_ring_full[src], 0);
		atomic64_set(&d->refill_zero_alloc[src], 0);
		atomic64_set(&d->refill_zero_map[src], 0);
		atomic64_set(&d->refill_zero_lent[src], 0);
		atomic64_set(&d->refill_zero_other[src], 0);
		atomic64_set(&d->refill_fail_alloc[src], 0);
		atomic64_set(&d->refill_fail_map[src], 0);
		atomic64_set(&d->refill_fail_lent[src], 0);
	}
}

/* One atomic per actual SOS interrupt; other causes are not counted here. */
static inline void nss_diag_note_irq_sos(struct nss_diag *d)
{
	atomic64_inc(&d->irq_sos);
}

/* One update per SOS NAPI poll, after its single refill call returned. */
static inline void nss_diag_sos_poll_done(struct nss_diag *d, int filled)
{
	atomic64_inc(&d->sos_polls);
	if (!filled)
		atomic64_inc(&d->sos_polls_zero);
}

/* One batched update per nss_refill() call.
 * filled == 0: zero outcome and exactly one stop/no-op reason.
 * 0 < filled < budget: partial; any real alloc/map/lent failure is counted.
 * filled >= budget (budget > 0): full.
 * Cap, ring-full and no-op are not failures; only real error exits increment
 * refill_fail_*.
 */
static inline void nss_diag_refill_done(struct nss_diag *d,
					enum nss_refill_src src,
					int budget, int filled,
					enum nss_refill_stop stop)
{
	if ((unsigned int)src >= NSS_DIAG_SRC_MAX)
		return;

	atomic64_inc(&d->refill_calls[src]);
	if (filled > 0)
		atomic64_add(filled, &d->refill_posted[src]);

	if (filled <= 0) {
		atomic64_inc(&d->refill_zero[src]);
		switch (stop) {
		case NSS_REFILL_STOP_CAP:
			atomic64_inc(&d->refill_zero_cap[src]);
			break;
		case NSS_REFILL_STOP_RING_FULL:
			atomic64_inc(&d->refill_zero_ring_full[src]);
			break;
		case NSS_REFILL_STOP_ALLOC_FAIL:
			atomic64_inc(&d->refill_zero_alloc[src]);
			atomic64_inc(&d->refill_fail_alloc[src]);
			break;
		case NSS_REFILL_STOP_MAP_FAIL:
			atomic64_inc(&d->refill_zero_map[src]);
			atomic64_inc(&d->refill_fail_map[src]);
			break;
		case NSS_REFILL_STOP_LENT_FAIL:
			atomic64_inc(&d->refill_zero_lent[src]);
			atomic64_inc(&d->refill_fail_lent[src]);
			break;
		default:
			atomic64_inc(&d->refill_zero_other[src]);
			break;
		}
		return;
	}

	if (budget > 0 && filled >= budget)
		atomic64_inc(&d->refill_full[src]);
	else
		atomic64_inc(&d->refill_partial[src]);

	switch (stop) {
	case NSS_REFILL_STOP_ALLOC_FAIL:
		atomic64_inc(&d->refill_fail_alloc[src]);
		break;
	case NSS_REFILL_STOP_MAP_FAIL:
		atomic64_inc(&d->refill_fail_map[src]);
		break;
	case NSS_REFILL_STOP_LENT_FAIL:
		atomic64_inc(&d->refill_fail_lent[src]);
		break;
	default:
		break;
	}
}

/* Stable key/value decimal lines for easy delta reads; read-only, no reset. */
static inline void nss_diag_emit(struct nss_diag *d, nss_diag_emit_fn emit,
				 void *ctx)
{
	u64 posted_total;

	emit(ctx, "diag_version", 1);
	emit(ctx, "irq_sos", (u64)atomic64_read(&d->irq_sos));
	emit(ctx, "sos_polls", (u64)atomic64_read(&d->sos_polls));
	emit(ctx, "sos_polls_zero", (u64)atomic64_read(&d->sos_polls_zero));
	emit(ctx, "sos_zero_cap",
	     (u64)atomic64_read(&d->refill_zero_cap[NSS_REFILL_SRC_SOS]));
	emit(ctx, "sos_zero_ring_full",
	     (u64)atomic64_read(&d->refill_zero_ring_full[NSS_REFILL_SRC_SOS]));
	emit(ctx, "sos_zero_alloc_fail",
	     (u64)atomic64_read(&d->refill_zero_alloc[NSS_REFILL_SRC_SOS]));
	emit(ctx, "sos_zero_map_fail",
	     (u64)atomic64_read(&d->refill_zero_map[NSS_REFILL_SRC_SOS]));
	emit(ctx, "sos_zero_lent_fail",
	     (u64)atomic64_read(&d->refill_zero_lent[NSS_REFILL_SRC_SOS]));
	emit(ctx, "sos_zero_other",
	     (u64)atomic64_read(&d->refill_zero_other[NSS_REFILL_SRC_SOS]));
	emit(ctx, "refill_calls_sos",
	     (u64)atomic64_read(&d->refill_calls[NSS_REFILL_SRC_SOS]));
	emit(ctx, "refill_calls_n2h",
	     (u64)atomic64_read(&d->refill_calls[NSS_REFILL_SRC_N2H]));

	posted_total = (u64)atomic64_read(&d->refill_posted[NSS_REFILL_SRC_SOS]) +
		       (u64)atomic64_read(&d->refill_posted[NSS_REFILL_SRC_N2H]);
	emit(ctx, "refill_posted_total", posted_total);
	emit(ctx, "refill_posted_sos",
	     (u64)atomic64_read(&d->refill_posted[NSS_REFILL_SRC_SOS]));
	emit(ctx, "refill_posted_n2h",
	     (u64)atomic64_read(&d->refill_posted[NSS_REFILL_SRC_N2H]));
	emit(ctx, "refill_full_sos",
	     (u64)atomic64_read(&d->refill_full[NSS_REFILL_SRC_SOS]));
	emit(ctx, "refill_full_n2h",
	     (u64)atomic64_read(&d->refill_full[NSS_REFILL_SRC_N2H]));
	emit(ctx, "refill_partial_sos",
	     (u64)atomic64_read(&d->refill_partial[NSS_REFILL_SRC_SOS]));
	emit(ctx, "refill_partial_n2h",
	     (u64)atomic64_read(&d->refill_partial[NSS_REFILL_SRC_N2H]));
	emit(ctx, "refill_zero_sos",
	     (u64)atomic64_read(&d->refill_zero[NSS_REFILL_SRC_SOS]));
	emit(ctx, "refill_zero_n2h",
	     (u64)atomic64_read(&d->refill_zero[NSS_REFILL_SRC_N2H]));
	emit(ctx, "refill_fail_alloc_sos",
	     (u64)atomic64_read(&d->refill_fail_alloc[NSS_REFILL_SRC_SOS]));
	emit(ctx, "refill_fail_alloc_n2h",
	     (u64)atomic64_read(&d->refill_fail_alloc[NSS_REFILL_SRC_N2H]));
	emit(ctx, "refill_fail_map_sos",
	     (u64)atomic64_read(&d->refill_fail_map[NSS_REFILL_SRC_SOS]));
	emit(ctx, "refill_fail_map_n2h",
	     (u64)atomic64_read(&d->refill_fail_map[NSS_REFILL_SRC_N2H]));
	emit(ctx, "refill_fail_lent_sos",
	     (u64)atomic64_read(&d->refill_fail_lent[NSS_REFILL_SRC_SOS]));
	emit(ctx, "refill_fail_lent_n2h",
	     (u64)atomic64_read(&d->refill_fail_lent[NSS_REFILL_SRC_N2H]));
}

#endif /* __NSS_DIAG_H */
