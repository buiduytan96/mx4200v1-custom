/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __NSS_CSUM_DIAG_H
#define __NSS_CSUM_DIAG_H

#ifndef NSS_N2H_FLAG_IPV4_IP_CHECKSUM_VALID
#define NSS_N2H_FLAG_IPV4_IP_CHECKSUM_VALID	0x0001
#endif
#ifndef NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID
#define NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID	0x0002
#endif

/* Not all kernels define these extension-header protocol numbers. */
#define NSS_CSUM_DIAG_IPPROTO_HIP	139
#define NSS_CSUM_DIAG_IPPROTO_SHIM6	140

#define NSS_CSUM_DIAG_QUEUES	4
/* Raw positions 0..126 (the 128-entry ring leaves 127 usable entries);
 * sample_at is uniform over 0..127, so every raw packet has inclusion
 * probability about 1/128 (half the v1 1/64 density). A poll with fewer
 * packets, or sample_at=127, simply has no sample: never force a pick.
 */
#define NSS_CSUM_DIAG_SAMPLE_DIVISOR	128
#define NSS_CSUM_DIAG_SAMPLE_MASK	127
#define NSS_CSUM_DIAG_NEVER_SAMPLE	NSS_CSUM_DIAG_SAMPLE_DIVISOR

#define NSS_CSUM_DIAG_VERDICT_NO_SAMPLE	0
#define NSS_CSUM_DIAG_VERDICT_MATCH	1
#define NSS_CSUM_DIAG_VERDICT_MISMATCH	2

/* Batch outcome is the selected counter index; 0 means no sample. */
#define NSS_CSUM_DIAG_NO_OUTCOME	0

/* Diagnostic-only counters, schema v2: raw-packet indexed sampling.
 *
 * poll_advance draws sample_at uniformly in 0..127 once per queue per poll
 * before any packet is parsed. Every packet reaching the pre-GRO hook
 * advances raw_seen without reading packet headers; only the packet at raw
 * position sample_at is validated fail-closed and, when eligible, has its
 * software TCP checksum computed. Raw position 0..126 each has inclusion
 * probability about 1/128 (half the v1 1/64 eligible density); sample_at
 * >= packet count gives no sample and is never clamped or renormalised.
 * At most one checksum is computed per poll.
 *
 * packets_seen counts all packets reaching the hook, while selected and
 * selected_skip_* describe only the sampled packet. Schema v1 exact
 * eligible/excluded totals are intentionally not kept because they require
 * parsing every packet. Output declares sample_divisor=128.
 */
enum nss_csum_diag_counter {
	NSS_CSUM_DIAG_PACKETS_SEEN = 0,
	NSS_CSUM_DIAG_SELECTED,
	NSS_CSUM_DIAG_V4_MATCH,
	NSS_CSUM_DIAG_V4_SET_SW_BAD,
	NSS_CSUM_DIAG_V4_CLEAR_SW_GOOD,
	NSS_CSUM_DIAG_V6_MATCH,
	NSS_CSUM_DIAG_V6_SET_SW_BAD,
	NSS_CSUM_DIAG_V6_CLEAR_SW_GOOD,
	NSS_CSUM_DIAG_SELECTED_SKIP_NONLINEAR,
	NSS_CSUM_DIAG_SELECTED_SKIP_CSUM_STATE,
	NSS_CSUM_DIAG_SELECTED_SKIP_VLAN_TUNNEL,
	NSS_CSUM_DIAG_SELECTED_SKIP_PROTOCOL,
	NSS_CSUM_DIAG_SELECTED_SKIP_SHORT,
	NSS_CSUM_DIAG_SELECTED_SKIP_IP_OPTIONS,
	NSS_CSUM_DIAG_SELECTED_SKIP_FRAGMENT,
	NSS_CSUM_DIAG_SELECTED_SKIP_LENGTH,
	NSS_CSUM_DIAG_COUNTERS
};

/* raw_seen counts every packet in this poll; flush folds it into the
 * packets_seen counter so the fast path has one counter update per packet.
 * At most one packet is selected per poll, so the selected outcome is one
 * counter index (0 when no packet was selected) instead of a counter array.
 */
struct nss_csum_diag_batch {
	u32 sample_at;
	u32 raw_seen;
	u8 outcome;
};

struct nss_csum_diag_queue {
	u64 count[NSS_CSUM_DIAG_COUNTERS];
	u32 sample_state;
	u32 pad32;
	u64 pad[7];
} __aligned(64);

struct nss_csum_diag {
	struct nss_csum_diag_queue q[NSS_CSUM_DIAG_QUEUES];
} __aligned(64);

struct nss_csum_diag_snapshot {
	u64 q[NSS_CSUM_DIAG_QUEUES][NSS_CSUM_DIAG_COUNTERS];
};

typedef void (*nss_csum_diag_emit_fn)(void *ctx, const char *key, u64 value);

static const char *const nss_csum_diag_field_keys[NSS_CSUM_DIAG_COUNTERS] = {
	"packets_seen", "selected", "match_v4", "set_sw_bad_v4",
	"clear_sw_good_v4", "match_v6", "set_sw_bad_v6",
	"clear_sw_good_v6", "selected_skip_nonlinear",
	"selected_skip_csum_state", "selected_skip_vlan_tunnel",
	"selected_skip_protocol", "selected_skip_short",
	"selected_skip_ip_options", "selected_skip_fragment",
	"selected_skip_length",
};

static inline void nss_csum_diag_reset(struct nss_csum_diag *diag)
{
	unsigned int q, c;

	for (q = 0; q < NSS_CSUM_DIAG_QUEUES; q++) {
		u32 seed = (u32)jiffies + 0x9e3779b9u * (q + 1);

		if (!seed)
			seed = 0x85ebca6bu + q;
		for (c = 0; c < NSS_CSUM_DIAG_COUNTERS; c++)
			WRITE_ONCE(diag->q[q].count[c], 0);
		WRITE_ONCE(diag->q[q].sample_state, seed);
	}
}

static inline void nss_csum_diag_init(struct nss_csum_diag *diag)
{
	nss_csum_diag_reset(diag);
}

/* Advance one queue's sampling state and draw sample_at 0..127 once per
 * data-queue poll, before any packet is parsed.
 */
static inline u32 nss_csum_diag_poll_advance(const struct nss_csum_diag *diag,
					     int queue)
{
	struct nss_csum_diag_queue *q;
	u32 state;

	if (queue < 0 || queue >= NSS_CSUM_DIAG_QUEUES)
		return NSS_CSUM_DIAG_NEVER_SAMPLE;

	/* Reset is cold and before IRQs; debugfs never reads sample_state. */
	q = (struct nss_csum_diag_queue *)&diag->q[queue];
	state = READ_ONCE(q->sample_state);
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	if (!state)
		state = 0x9e3779b9u;
	WRITE_ONCE(q->sample_state, state);
	return state & NSS_CSUM_DIAG_SAMPLE_MASK;
}

static inline void nss_csum_diag_flush(struct nss_csum_diag *diag, int queue,
				       const struct nss_csum_diag_batch *batch)
{
	u8 outcome;
	u32 raw;
	u64 val;

	if (queue < 0 || queue >= NSS_CSUM_DIAG_QUEUES)
		return;

	raw = batch->raw_seen;
	if (!raw)
		return;
	outcome = batch->outcome;

	/* raw_seen counts every packet in this poll without a second
	 * per-packet counter update on the fast path.
	 */
	val = READ_ONCE(diag->q[queue].count[NSS_CSUM_DIAG_PACKETS_SEEN]);
	WRITE_ONCE(diag->q[queue].count[NSS_CSUM_DIAG_PACKETS_SEEN],
		   val + raw);
	/* Only selected-outcome counters can be stored here; reject
	 * NO_OUTCOME (0), SELECTED (1) and out-of-range indices.
	 */
	if (outcome < NSS_CSUM_DIAG_V4_MATCH ||
	    outcome >= NSS_CSUM_DIAG_COUNTERS)
		return;
	val = READ_ONCE(diag->q[queue].count[NSS_CSUM_DIAG_SELECTED]);
	WRITE_ONCE(diag->q[queue].count[NSS_CSUM_DIAG_SELECTED], val + 1);
	val = READ_ONCE(diag->q[queue].count[outcome]);
	WRITE_ONCE(diag->q[queue].count[outcome], val + 1);
}

static inline void nss_csum_diag_read(const struct nss_csum_diag *diag,
				      struct nss_csum_diag_snapshot *snap)
{
	unsigned int q, c;

	for (q = 0; q < NSS_CSUM_DIAG_QUEUES; q++)
		for (c = 0; c < NSS_CSUM_DIAG_COUNTERS; c++)
			snap->q[q][c] = READ_ONCE(diag->q[q].count[c]);
}

static inline bool nss_csum_diag_ipv6_ext(u8 nexthdr)
{
	switch (nexthdr) {
	case IPPROTO_HOPOPTS:
	case IPPROTO_ROUTING:
	case IPPROTO_ESP:
	case IPPROTO_AH:
	case IPPROTO_DSTOPTS:
	case IPPROTO_MH:
	case NSS_CSUM_DIAG_IPPROTO_HIP:
	case NSS_CSUM_DIAG_IPPROTO_SHIM6:
		return true;
	default:
		return false;
	}
}

/* Host-only compatibility for standalone kernel-stub tests; kernel builds
 * get noinline from compiler_attributes.h.
 */
#ifndef __KERNEL__
#ifndef noinline
#define noinline __attribute__((__noinline__))
#define NSS_CSUM_DIAG_UNDEF_NOINLINE
#endif
#endif

/* Rare selected-packet validation and checksum comparison. The per-packet
 * raw position advance and sample comparison stay inline in
 * nss_csum_diag_check(); this helper runs once per selected poll.
 */
static noinline void nss_csum_diag_check_selected(struct nss_csum_diag_batch *batch,
						  const struct sk_buff *skb, u16 flags)
{
	const struct iphdr *iph;
	const struct ipv6hdr *ip6;
	const struct tcphdr *th;
	unsigned int l4_off, l4_len;
	bool v4;
	u32 tot;

	if (skb_is_nonlinear(skb)) {
		batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_NONLINEAR;
		return;
	}
	if (skb->ip_summed != CHECKSUM_NONE) {
		batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_CSUM_STATE;
		return;
	}
	if (skb_vlan_tag_present(skb) || skb->encapsulation ||
	    skb->protocol == htons(ETH_P_8021Q) ||
	    skb->protocol == htons(ETH_P_8021AD)) {
		batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_VLAN_TUNNEL;
		return;
	}
	if (skb->protocol == htons(ETH_P_IP)) {
		v4 = true;
		if (!skb->data || skb->len < sizeof(struct iphdr)) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_SHORT;
			return;
		}
		iph = (const struct iphdr *)skb->data;
		if (iph->version != 4) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_PROTOCOL;
			return;
		}
		if (iph->ihl < 5) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_SHORT;
			return;
		}
		if (iph->ihl > 5) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_IP_OPTIONS;
			return;
		}
		if (ip_is_fragment(iph)) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_FRAGMENT;
			return;
		}
		if (iph->protocol != IPPROTO_TCP) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_PROTOCOL;
			return;
		}
		l4_off = (unsigned int)iph->ihl * 4;
		tot = ntohs(iph->tot_len);
		if (tot < l4_off + sizeof(struct tcphdr)) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_SHORT;
			return;
		}
		if (tot != skb->len) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_LENGTH;
			return;
		}
		l4_len = tot - l4_off;
	} else if (skb->protocol == htons(ETH_P_IPV6)) {
		u32 plen;

		v4 = false;
		if (!skb->data || skb->len < sizeof(struct ipv6hdr)) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_SHORT;
			return;
		}
		ip6 = (const struct ipv6hdr *)skb->data;
		if (ip6->version != 6) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_PROTOCOL;
			return;
		}
		if (ip6->nexthdr == IPPROTO_FRAGMENT) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_FRAGMENT;
			return;
		}
		if (nss_csum_diag_ipv6_ext(ip6->nexthdr)) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_IP_OPTIONS;
			return;
		}
		if (ip6->nexthdr != IPPROTO_TCP) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_PROTOCOL;
			return;
		}
		l4_off = sizeof(struct ipv6hdr);
		plen = ntohs(ip6->payload_len);
		if (plen < sizeof(struct tcphdr)) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_SHORT;
			return;
		}
		if (plen + l4_off != skb->len) {
			batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_LENGTH;
			return;
		}
		l4_len = plen;
	} else {
		batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_PROTOCOL;
		return;
	}

	th = (const struct tcphdr *)(skb->data + l4_off);
	if (th->doff < 5 || (u32)th->doff * 4 > l4_len) {
		batch->outcome = NSS_CSUM_DIAG_SELECTED_SKIP_SHORT;
		return;
	}

	{
		__wsum wsum = skb_checksum(skb, (int)l4_off, (int)l4_len, 0);
		__sum16 sum;
		bool flag_set = (flags &
				 NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID) != 0;
		bool sw_good;

		if (v4) {
			__wsum pseudo = csum_tcpudp_nofold(
				iph->saddr, iph->daddr, l4_len,
				IPPROTO_TCP, 0);

			sum = csum_fold(csum_add(pseudo, wsum));
		} else {
			__sum16 magic = csum_ipv6_magic(
				&ip6->saddr, &ip6->daddr, l4_len,
				IPPROTO_TCP, 0);
			__wsum pseudo = ~csum_unfold(magic);

			sum = csum_fold(csum_add(pseudo, wsum));
		}
		sw_good = (sum == 0);
		if (flag_set == sw_good) {
			batch->outcome = v4 ? NSS_CSUM_DIAG_V4_MATCH :
					      NSS_CSUM_DIAG_V6_MATCH;
		} else if (flag_set) {
			batch->outcome = v4 ? NSS_CSUM_DIAG_V4_SET_SW_BAD :
					      NSS_CSUM_DIAG_V6_SET_SW_BAD;
		} else {
			batch->outcome = v4 ? NSS_CSUM_DIAG_V4_CLEAR_SW_GOOD :
					      NSS_CSUM_DIAG_V6_CLEAR_SW_GOOD;
		}
	}
}

#ifdef NSS_CSUM_DIAG_UNDEF_NOINLINE
#undef noinline
#undef NSS_CSUM_DIAG_UNDEF_NOINLINE
#endif

/* Passive pre-GRO hook. Unselected packets only advance the raw position.
 * The selected packet is validated fail-closed out of line and, if eligible,
 * gets the same software TCP checksum comparison as schema v1; never mutates
 * skb, its data, ip_summed or checksum state.
 */
static inline void nss_csum_diag_check(struct nss_csum_diag_batch *batch,
				       const struct sk_buff *skb, u16 flags)
{
	u32 pos;

	if (!batch || !skb)
		return;
	pos = batch->raw_seen++;
	if (pos != batch->sample_at ||
	    pos >= NSS_CSUM_DIAG_NEVER_SAMPLE)
		return;
	nss_csum_diag_check_selected(batch, skb, flags);
}

static inline void nss_csum_diag_emit(const struct nss_csum_diag *diag,
				      nss_csum_diag_emit_fn emit, void *ctx)
{
	struct nss_csum_diag_snapshot snap;
	u64 sum[NSS_CSUM_DIAG_COUNTERS] = { 0 };
	u64 samples_v4, samples_v6, samples, matches, mismatches;
	u64 fp, fn;
	unsigned int q, c;

	nss_csum_diag_read(diag, &snap);
	emit(ctx, "csum_check_version", 2);
	emit(ctx, "sample_raw_packet", 1);
	emit(ctx, "sample_divisor", NSS_CSUM_DIAG_SAMPLE_DIVISOR);
	for (q = 0; q < NSS_CSUM_DIAG_QUEUES; q++) {
		emit(ctx, "queue", q);
		for (c = 0; c < NSS_CSUM_DIAG_COUNTERS; c++) {
			emit(ctx, nss_csum_diag_field_keys[c], snap.q[q][c]);
			sum[c] += snap.q[q][c];
		}
	}
	emit(ctx, "totals", 1);
	for (c = 0; c < NSS_CSUM_DIAG_COUNTERS; c++)
		emit(ctx, nss_csum_diag_field_keys[c], sum[c]);

	samples_v4 = sum[NSS_CSUM_DIAG_V4_MATCH] +
		     sum[NSS_CSUM_DIAG_V4_SET_SW_BAD] +
		     sum[NSS_CSUM_DIAG_V4_CLEAR_SW_GOOD];
	samples_v6 = sum[NSS_CSUM_DIAG_V6_MATCH] +
		     sum[NSS_CSUM_DIAG_V6_SET_SW_BAD] +
		     sum[NSS_CSUM_DIAG_V6_CLEAR_SW_GOOD];
	samples = samples_v4 + samples_v6;
	matches = sum[NSS_CSUM_DIAG_V4_MATCH] +
		  sum[NSS_CSUM_DIAG_V6_MATCH];
	fp = sum[NSS_CSUM_DIAG_V4_SET_SW_BAD] +
	     sum[NSS_CSUM_DIAG_V6_SET_SW_BAD];
	fn = sum[NSS_CSUM_DIAG_V4_CLEAR_SW_GOOD] +
	     sum[NSS_CSUM_DIAG_V6_CLEAR_SW_GOOD];
	mismatches = fp + fn;
	emit(ctx, "sampled_v4", samples_v4);
	emit(ctx, "sampled_v6", samples_v6);
	emit(ctx, "sampled_total", samples);
	emit(ctx, "matched_total", matches);
	emit(ctx, "mismatched_total", mismatches);
	emit(ctx, "false_positive_total", fp);
	emit(ctx, "false_negative_total", fn);
	emit(ctx, "verdict", samples == 0 ?
	     NSS_CSUM_DIAG_VERDICT_NO_SAMPLE :
	     (mismatches ? NSS_CSUM_DIAG_VERDICT_MISMATCH :
			   NSS_CSUM_DIAG_VERDICT_MATCH));
}

#endif /* __NSS_CSUM_DIAG_H */
