/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __NSS_CSUM_OBS_H
#define __NSS_CSUM_OBS_H

/* Observer-only N2H L4 checksum-valid flags from the 12.5 descriptor ABI.
 * These are the low two N2H bit_flags verdicts; 0x0004/0x0008 are segment
 * bits and unknown bits must not affect classification. Nothing here sets
 * skb->ip_summed or changes checksum handling.
 */
#define NSS_N2H_FLAG_IPV4_IP_CHECKSUM_VALID	0x0001
#define NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID	0x0002

#define NSS_CSUM_OBS_QUEUES	4
#define NSS_CSUM_OBS_CLASSES	4

/* One NAPI poll accumulates locally; flush adds once per class at the end.
 * Each data-queue slot is its own cacheline, written only by that queue's
 * NAPI instance and read by debugfs.
 */
struct nss_csum_obs_batch {
	u64 count[NSS_CSUM_OBS_CLASSES];
};

struct nss_csum_obs_queue {
	u64 count[NSS_CSUM_OBS_CLASSES];
	u64 pad[4];
} __aligned(64);

struct nss_csum_obs {
	struct nss_csum_obs_queue q[NSS_CSUM_OBS_QUEUES];
} __aligned(64);

struct nss_csum_obs_snapshot {
	u64 q[NSS_CSUM_OBS_QUEUES][NSS_CSUM_OBS_CLASSES];
	u64 total;
};

typedef void (*nss_csum_obs_emit_fn)(void *ctx, const char *key, u64 value);

/* Classes: 0 none, 1 IPv4 header verdict only, 2 L4 transport only,
 * 3 both. Unknown bits are masked out.
 */
static inline unsigned int nss_csum_obs_class(u16 flags)
{
	return flags & (NSS_N2H_FLAG_IPV4_IP_CHECKSUM_VALID |
			NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID);
}

static inline void nss_csum_obs_note(struct nss_csum_obs_batch *batch,
				     u16 flags)
{
	batch->count[nss_csum_obs_class(flags)]++;
}

/* Single writer per queue: the queue's NAPI poll. One batch flush per poll
 * instead of a shared atomic per packet.
 */
static inline void nss_csum_obs_flush(struct nss_csum_obs *obs, int queue,
				      const struct nss_csum_obs_batch *batch)
{
	unsigned int c;

	if (queue < 0 || queue >= NSS_CSUM_OBS_QUEUES)
		return;

	for (c = 0; c < NSS_CSUM_OBS_CLASSES; c++) {
		u64 val;

		if (!batch->count[c])
			continue;
		val = READ_ONCE(obs->q[queue].count[c]);
		WRITE_ONCE(obs->q[queue].count[c], val + batch->count[c]);
	}
}

/* Cold lifecycle paths only: explicit init in probe and reset at ring start
 * before any IRQ/NAPI is enabled.
 */
static inline void nss_csum_obs_reset(struct nss_csum_obs *obs)
{
	unsigned int q, c;

	for (q = 0; q < NSS_CSUM_OBS_QUEUES; q++)
		for (c = 0; c < NSS_CSUM_OBS_CLASSES; c++)
			WRITE_ONCE(obs->q[q].count[c], 0);
}

static inline void nss_csum_obs_init(struct nss_csum_obs *obs)
{
	nss_csum_obs_reset(obs);
}

static inline void nss_csum_obs_read(const struct nss_csum_obs *obs,
				     struct nss_csum_obs_snapshot *snap)
{
	unsigned int q, c;

	snap->total = 0;
	for (q = 0; q < NSS_CSUM_OBS_QUEUES; q++) {
		for (c = 0; c < NSS_CSUM_OBS_CLASSES; c++) {
			snap->q[q][c] = READ_ONCE(obs->q[q].count[c]);
			snap->total += snap->q[q][c];
		}
	}
}

static inline void nss_csum_obs_emit(const struct nss_csum_obs *obs,
				     nss_csum_obs_emit_fn emit, void *ctx)
{
	static const char *const qkeys[NSS_CSUM_OBS_QUEUES][5] = {
		{ "q0_total", "q0_none", "q0_hdr_only", "q0_l4_only",
		  "q0_both" },
		{ "q1_total", "q1_none", "q1_hdr_only", "q1_l4_only",
		  "q1_both" },
		{ "q2_total", "q2_none", "q2_hdr_only", "q2_l4_only",
		  "q2_both" },
		{ "q3_total", "q3_none", "q3_hdr_only", "q3_l4_only",
		  "q3_both" },
	};
	struct nss_csum_obs_snapshot snap;
	u64 sum[NSS_CSUM_OBS_CLASSES] = { 0 };
	unsigned int q, c;

	nss_csum_obs_read(obs, &snap);
	emit(ctx, "csum_obs_version", 1);
	for (q = 0; q < NSS_CSUM_OBS_QUEUES; q++) {
		u64 total = 0;

		for (c = 0; c < NSS_CSUM_OBS_CLASSES; c++) {
			total += snap.q[q][c];
			sum[c] += snap.q[q][c];
		}
		emit(ctx, qkeys[q][0], total);
		for (c = 0; c < NSS_CSUM_OBS_CLASSES; c++)
			emit(ctx, qkeys[q][c + 1], snap.q[q][c]);
	}
	emit(ctx, "total", snap.total);
	emit(ctx, "flags_none", sum[0]);
	emit(ctx, "flags_hdr_only", sum[1]);
	emit(ctx, "flags_l4_only", sum[2]);
	emit(ctx, "flags_both", sum[3]);
	emit(ctx, "flags_l4_clear", sum[0] + sum[1]);
	emit(ctx, "flags_l4_set", sum[2] + sum[3]);
	emit(ctx, "flags_hdr_clear", sum[0] + sum[2]);
	emit(ctx, "flags_hdr_set", sum[1] + sum[3]);
}

#endif /* __NSS_CSUM_OBS_H */
