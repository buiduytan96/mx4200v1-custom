/* SPDX-License-Identifier: GPL-2.0-only */
/* Offline harness: compiles the real nss_data_recv() and nss_poll_n2h() from
 * nss_ring.c with safe stubs to exercise observer-only flag counters and
 * confirm the checksum/GRO path is not altered. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef unsigned short __u16;
typedef unsigned short __be16;
typedef unsigned int __be32;
typedef unsigned short __sum16;
typedef unsigned int __wsum;
static unsigned long jiffies = 0x12345678UL;
typedef long long s64;
typedef unsigned long long dma_addr_t;

typedef struct { long long counter; } atomic64_t;
static inline long long atomic64_read(const atomic64_t *v)
{
	return __atomic_load_n(&v->counter, __ATOMIC_RELAXED);
}
static inline void atomic64_inc(atomic64_t *v)
{
	__atomic_fetch_add(&v->counter, 1, __ATOMIC_RELAXED);
}
typedef struct { int v; } atomic_t;
static inline int atomic_read(const atomic_t *a) { return a->v; }
static inline void atomic_dec(atomic_t *a) { a->v--; }
static inline void atomic_set(atomic_t *a, int v) { a->v = v; }
static inline void atomic_sub(int i, atomic_t *a) { a->v -= i; }

#ifndef __aligned
#define __aligned(x) __attribute__((aligned(x)))
#endif
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, v) ((x) = (v))
#define dma_rmb() do { } while (0)
#define min_t(type, a, b) ({ type __a = (a); type __b = (b); __a < __b ? __a : __b; })
#define container_of(ptr, type, member) 	((type *)((char *)(ptr) - offsetof(type, member)))
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#endif

#define nss_csum_obs_flush harness_real_obs_flush
#include "nss_csum_obs.h"
#undef nss_csum_obs_flush
static int obs_flush_calls;
static inline void nss_csum_obs_flush(struct nss_csum_obs *obs, int queue,
				      const struct nss_csum_obs_batch *batch)
{
	obs_flush_calls++;
	harness_real_obs_flush(obs, queue, batch);
}

#define NSS_RING_ENTRIES 128
#define NSS_N2H_RINGS 5
#define NSS_N2H_RING_EMPTY_BUF 0
#define NSS_INTERFACE_MAX 228
#define NSS_EMPTY_BUFFER_ALLOC 2016
#define ETH_HLEN 14
#define NSS_N2H_BUFFER_EMPTY 1
#define NSS_N2H_BUFFER_PACKET 3
#define NSS_N2H_BUFFER_STATUS 6
#define NSS_N2H_BUFFER_PACKET_VIRTUAL 10
#define NSS_N2H_BUFFER_PACKET_EXT 13
#define NSS_REFILL_SRC_N2H 1
#define DMA_FROM_DEVICE 0
#define NSS_CAUSE_EMPTY_BUFFER_QUEUE 1
#define NSS_CAUSE_DATA_QUEUE_0 3
#define NSS_CAUSE_DATA_QUEUE_1 4
#define NSS_CAUSE_DATA_QUEUE_2 5
#define NSS_CAUSE_DATA_QUEUE_3 6
#define CHECKSUM_NONE 0
#define CHECKSUM_UNNECESSARY 1
#define CHECKSUM_COMPLETE 2
#define CHECKSUM_PARTIAL 3
#define PACKET_HOST 0
#define PACKET_MULTICAST 3
#define ETH_P_IP 0x0800
#define ETH_P_IPV6 0x86dd
#define ETH_P_8021Q 0x8100
#define ETH_P_8021AD 0x88a8
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define IPPROTO_HOPOPTS 0
#define IPPROTO_ROUTING 43
#define IPPROTO_FRAGMENT 44
#define IPPROTO_ESP 50
#define IPPROTO_AH 51
#define IPPROTO_DSTOPTS 60
#define IPPROTO_MH 135
#define IPPROTO_HIP 139
#define IPPROTO_SHIM6 140
#define IP_MF 0x2000
#define IP_OFFSET 0x1fff
#define VLAN_TAG_PRESENT 0x1000
static inline u16 htons(u16 x) { return __builtin_bswap16(x); }
static inline u16 ntohs(u16 x) { return __builtin_bswap16(x); }
struct in6_addr { union { u8 u6_addr8[16]; __be32 s6_addr32[4]; }; };
struct iphdr {
	u8 ihl:4;
	u8 version:4;
	u8 tos;
	__be16 tot_len;
	__be16 id;
	__be16 frag_off;
	u8 ttl;
	u8 protocol;
	__sum16 check;
	__be32 saddr;
	__be32 daddr;
};
struct ipv6hdr {
	u8 priority:4;
	u8 version:4;
	u8 flow_lbl[3];
	__be16 payload_len;
	u8 nexthdr;
	u8 hop_limit;
	struct in6_addr saddr;
	struct in6_addr daddr;
};
struct tcphdr {
	__be16 source;
	__be16 dest;
	__be32 seq;
	__be32 ack_seq;
	__u16 res1:4;
	__u16 doff:4;
	__u16 fin:1;
	__u16 syn:1;
	__u16 rst:1;
	__u16 psh:1;
	__u16 ack:1;
	__u16 urg:1;
	__u16 ece:1;
	__u16 cwr:1;
	__be16 window;
	__sum16 check;
	__be16 urg_ptr;
};

#include "nss_rx_batch.h"

struct n2h_descriptor {
	u32 interface_num;
	u32 buffer;
	u16 buffer_len;
	u16 payload_len;
	u16 payload_offs;
	u16 bit_flags;
	u8 buffer_type;
	u8 response_type;
	u8 pri;
	u8 service_code;
	u32 reserved;
	u64 opaque;
};
_Static_assert(sizeof(struct n2h_descriptor) == 32, "N2H descriptor size");
_Static_assert(offsetof(struct n2h_descriptor, bit_flags) == 14,
	       "N2H bit_flags offset");

struct nss_skb_cb {
	dma_addr_t dma;
	bool tx;
	bool bidir;
	u32 slot;
};
struct sk_buff {
	unsigned char *head;
	unsigned char *data;
	unsigned char cb[64] __attribute__((aligned(8)));
	unsigned int len;
	unsigned int data_len;
	unsigned int cap;
	int ip_summed;
	unsigned int pkt_type;
	u16 protocol;
	bool encapsulation;
	u16 vlan_tci;
};
#define NSS_SKB_CB(skb) ((struct nss_skb_cb *)(skb)->cb)
#define skb_end_pointer(skb) ((skb)->head + (skb)->cap)
static inline unsigned char *skb_put(struct sk_buff *skb, unsigned int len)
{
	unsigned char *p = skb->data + skb->len;

	skb->len += len;
	return p;
}
static inline void skb_reserve(struct sk_buff *skb, int len)
{
	skb->data += len;
}
static inline bool skb_is_nonlinear(const struct sk_buff *skb)
{
	return skb->data_len != 0;
}
static inline bool skb_vlan_tag_present(const struct sk_buff *skb)
{
	return (skb->vlan_tci & VLAN_TAG_PRESENT) != 0;
}
static inline bool ip_is_fragment(const struct iphdr *iph)
{
	return (iph->frag_off & htons(IP_MF | IP_OFFSET)) != 0;
}
static int harness_checksum_calls, harness_oob_calls, harness_gro_order;
static int harness_first_checksum_order, harness_first_gro_order;
static const struct sk_buff *last_checksum_skb;
static inline __wsum csum_add(__wsum csum, __wsum addend)
{
	u32 res = (u32)csum, add = (u32)addend;

	res += add;
	return (__wsum)(res + (res < add));
}
static inline __wsum csum_unfold(__sum16 n) { return (__wsum)n; }
static inline u16 raw16(const u8 *p)
{
	u16 v;

	memcpy(&v, p, sizeof(v));
	return v;
}
static inline u32 raw32(const u8 *p)
{
	u32 v;

	memcpy(&v, p, sizeof(v));
	return v;
}
static inline u16 harness_csum_from32to16(u32 sum)
{
	sum += (sum >> 16) | (sum << 16);
	return (u16)(sum >> 16);
}
static inline __sum16 csum_fold(__wsum csum)
{
	u32 sum = (u32)csum;

	return (__sum16)((~sum - ((sum >> 16) | (sum << 16))) >> 16);
}
static __wsum harness_csum_partial(const void *buf, int len, __wsum wsum)
{
	const u8 *p = buf;
	u32 result = 0, sum = (u32)wsum;
	int odd = 1 & (unsigned long)p;

	if (len <= 0)
		goto out;
	if (odd) {
		result += (u32)(*p) << 8;
		len--;
		p++;
	}
	if (len >= 2) {
		if (2 & (unsigned long)p) {
			result += raw16(p);
			len -= 2;
			p += 2;
		}
		if (len >= 4) {
			const u8 *end = p + ((unsigned int)len & ~3u);
			u32 carry = 0;

			do {
				u32 w = raw32(p);

				p += 4;
				result += carry;
				result += w;
				carry = w > result;
			} while (p < end);
			result += carry;
			result = (result & 0xffff) + (result >> 16);
		}
		if (len & 2) {
			result += raw16(p);
			p += 2;
		}
	}
	if (len & 1)
		result += *p;
	result = harness_csum_from32to16(result);
	if (odd)
		result = ((result >> 8) & 0xff) | ((result & 0xff) << 8);
out:
	result += sum;
	if (sum > result)
		result += 1;
	return (__wsum)result;
}
static __wsum csum_tcpudp_nofold(__be32 saddr, __be32 daddr, u32 len,
				 u8 proto, __wsum sum)
{
	u64 s = (u32)sum;

	s += (u32)saddr;
	s += (u32)daddr;
	s += (u32)((proto + len) << 8);
	s = (s & 0xffffffffULL) + (s >> 32);
	s = (s & 0xffffffffULL) + (s >> 32);
	return (__wsum)(u32)s;
}
static __sum16 csum_ipv6_magic(const struct in6_addr *saddr,
			       const struct in6_addr *daddr,
			       u32 len, u8 proto, __wsum csum)
{
	u32 sum = (u32)csum, ulen = __builtin_bswap32(len);
	u32 uproto = __builtin_bswap32(proto);
	int i;

	for (i = 0; i < 4; i++) {
		u32 old = sum;

		sum += saddr->s6_addr32[i];
		sum += sum < old;
	}
	for (i = 0; i < 4; i++) {
		u32 old = sum;

		sum += daddr->s6_addr32[i];
		sum += sum < old;
	}
	{
		u32 old = sum;

		sum += ulen;
		sum += sum < old;
	}
	{
		u32 old = sum;

		sum += uproto;
		sum += sum < old;
	}
	return csum_fold((__wsum)sum);
}
static __wsum skb_checksum(const struct sk_buff *skb, int offset, int len,
			   __wsum csum)
{
	if (offset < 0 || len < 0 || (unsigned int)offset > skb->len ||
	    (unsigned int)len > skb->len - (unsigned int)offset) {
		harness_oob_calls++;
		return 0;
	}
	if (!harness_checksum_calls && harness_first_checksum_order == 0)
		harness_first_checksum_order = ++harness_gro_order;
	last_checksum_skb = skb;
	harness_checksum_calls++;
	return harness_csum_partial(skb->data + offset, len, csum);
}
#define nss_csum_diag_poll_advance harness_real_diag_poll_advance
#define nss_csum_diag_flush harness_real_diag_flush
#include "nss_csum_diag.h"
#undef nss_csum_diag_poll_advance
#undef nss_csum_diag_flush
static int diag_poll_advance_calls, diag_flush_calls;
static inline u32 nss_csum_diag_poll_advance(const struct nss_csum_diag *diag,
					     int queue)
{
	diag_poll_advance_calls++;
	return harness_real_diag_poll_advance(diag, queue);
}
static inline void nss_csum_diag_flush(struct nss_csum_diag *diag, int queue,
				       const struct nss_csum_diag_batch *batch)
{
	diag_flush_calls++;
	harness_real_diag_flush(diag, queue, batch);
}
struct net_device { int dummy; };
struct napi_struct { int dummy; };
struct nss_if_mem_map {
	u32 n2h_nss_index[NSS_N2H_RINGS];
	u32 n2h_hlos_index[NSS_N2H_RINGS];
};
struct nss_n2h_ring {
	struct n2h_descriptor *desc;
	u32 hlos_index;
};
struct nss_core;
struct nss_irq_ctx {
	struct nss_core *core;
	struct napi_struct napi;
	int irq;
	int cause;
	bool napi_added;
};
struct nss_core {
	struct nss_csum_obs csum_obs;
	struct nss_csum_diag csum_diag;
	struct nss_if_mem_map *if_map;
	struct nss_n2h_ring n2h[NSS_N2H_RINGS];
	u64 rx_type[8];
	u64 rx_iface[NSS_INTERFACE_MAX];
	atomic64_t rx_desync;
	atomic64_t tx_done;
	u64 tx_dup;
	atomic_t buffers_queued;
	void *dev;
	struct net_device *iface[NSS_INTERFACE_MAX];
};

static struct nss_if_mem_map test_map;
static struct nss_n2h_ring test_ring[NSS_N2H_RINGS];
static struct n2h_descriptor test_desc[4][NSS_RING_ENTRIES];
static struct sk_buff test_skb[4][NSS_RING_ENTRIES];
static unsigned char test_frame_buf[4][NSS_RING_ENTRIES][2048];
static struct net_device test_netdev[NSS_INTERFACE_MAX];

static int gro_calls, snoop_calls, unmap_calls, free_calls, refill_calls;
static int queued_at_refill;
static int wifili_take;
static int napi_complete_calls, enable_irq_calls;
static struct nss_core *watched_core;
static struct nss_csum_diag_snapshot snap_at_complete;
static struct nss_csum_diag_snapshot snap_at_enable;
static int failures;

static void fail(const char *name, const char *msg)
{
	fprintf(stderr, "HARNESS FAIL [%s]: %s\n", name, msg);
	failures++;
}

static void expect_int(const char *name, const char *what, long long got,
		       long long want)
{
	char msg[192];

	if (got != want) {
		snprintf(msg, sizeof(msg), "%s got %lld want %lld",
			 what, got, want);
		fail(name, msg);
	}
}

#define rcu_dereference_bh(p) (p)
static bool nss_wifili_rx_80211(u32 ifnum, struct net_device *dev,
				struct sk_buff *skb, struct napi_struct *napi)
{
	(void)ifnum;
	(void)dev;
	(void)skb;
	(void)napi;
	return wifili_take;
}
static void nss_wifili_me_snoop(u32 ifnum, struct sk_buff *skb)
{
	(void)ifnum;
	(void)skb;
	snoop_calls++;
}
static dma_addr_t eth_type_trans(struct sk_buff *skb, struct net_device *dev)
{
	u16 proto;

	(void)dev;
	memcpy(&proto, skb->data + 12, 2);
	skb->data += ETH_HLEN;
	skb->len -= ETH_HLEN;
	skb->protocol = proto;
	skb->pkt_type = PACKET_HOST;
	return proto;
}
static void dev_sw_netstats_rx_add(struct net_device *dev, u32 len)
{
	(void)dev;
	(void)len;
}
static int napi_gro_receive(struct napi_struct *napi, struct sk_buff *skb)
{
	(void)napi;
	gro_calls++;
	if (harness_first_gro_order == 0)
		harness_first_gro_order = ++harness_gro_order;
	if (skb->ip_summed != CHECKSUM_NONE &&
	    skb->ip_summed != CHECKSUM_COMPLETE &&
	    skb->ip_summed != CHECKSUM_UNNECESSARY)
		fail("gro", "unexpected ip_summed mutation");
	return 0;
}
static void dma_unmap_single(void *dev, dma_addr_t dma, size_t len, int dir)
{
	(void)dev;
	(void)dma;
	(void)len;
	(void)dir;
	unmap_calls++;
}
static bool nss_msg_complete(struct nss_core *core,
			     const struct n2h_descriptor *desc)
{
	(void)core;
	(void)desc;
	return false;
}
static bool virt_addr_valid(const void *p) { return !!p; }
static bool nss_lent_claim(struct nss_core *core, u32 slot, struct sk_buff *skb)
{
	(void)core;
	(void)slot;
	return skb != NULL;
}
static void dev_warn_ratelimited(const void *dev, const char *fmt, ...)
{
	(void)dev;
	(void)fmt;
}
static bool nss_redir_recv(struct nss_core *core,
			   const struct n2h_descriptor *desc,
			   struct sk_buff *skb)
{
	(void)core;
	(void)desc;
	(void)skb;
	return false;
}
static bool nss_mesh_recv(struct nss_core *core, struct napi_struct *napi,
			  const struct n2h_descriptor *desc,
			  struct sk_buff *skb)
{
	(void)core;
	(void)napi;
	(void)desc;
	(void)skb;
	return false;
}
static int nss_tx_dir(const struct sk_buff *skb)
{
	(void)skb;
	return 0;
}
static int nss_refill(struct nss_core *core, int budget, int src)
{
	(void)budget;
	(void)src;
	refill_calls++;
	if (core)
		queued_at_refill = atomic_read(&core->buffers_queued);
	(void)queued_at_refill;
	return 0;
}
static void nss_ext_take(struct nss_core *core,
			 const struct n2h_descriptor *desc,
			 struct sk_buff *skb)
{
	(void)core;
	(void)desc;
	(void)skb;
}
static void nss_notify_recv(struct nss_core *core,
			    const struct n2h_descriptor *desc,
			    struct sk_buff *skb)
{
	(void)core;
	(void)desc;
	(void)skb;
}
static void dev_kfree_skb_any(struct sk_buff *skb)
{
	(void)skb;
	free_calls++;
}
static inline bool napi_complete(struct napi_struct *napi)
{
	(void)napi;
	napi_complete_calls++;
	if (watched_core)
		nss_csum_diag_read(&watched_core->csum_diag, &snap_at_complete);
	return true;
}
static inline void enable_irq(int irq)
{
	(void)irq;
	enable_irq_calls++;
	if (watched_core)
		nss_csum_diag_read(&watched_core->csum_diag, &snap_at_enable);
}

#include "nss_csum_generated.h"

static void reset_stubs(void)
{
	obs_flush_calls = diag_poll_advance_calls = diag_flush_calls = 0;
	gro_calls = snoop_calls = unmap_calls = free_calls = refill_calls = 0;
	queued_at_refill = -1;
	wifili_take = 0;
	harness_checksum_calls = harness_oob_calls = harness_gro_order = 0;
	harness_first_checksum_order = harness_first_gro_order = 0;
	last_checksum_skb = NULL;
	napi_complete_calls = enable_irq_calls = 0;
	watched_core = NULL;
	memset(&snap_at_complete, 0, sizeof(snap_at_complete));
	memset(&snap_at_enable, 0, sizeof(snap_at_enable));
}

static void watch_core(struct nss_core *core)
{
	watched_core = core;
	napi_complete_calls = enable_irq_calls = 0;
	memset(&snap_at_complete, 0, sizeof(snap_at_complete));
	memset(&snap_at_enable, 0, sizeof(snap_at_enable));
}

static void init_core(struct nss_core *core)
{
	unsigned int i;

	memset(core, 0, sizeof(*core));
	memset(&test_map, 0, sizeof(test_map));
	memset(test_ring, 0, sizeof(test_ring));
	memset(test_desc, 0, sizeof(test_desc));
	memset(test_skb, 0, sizeof(test_skb));
	memset(test_netdev, 0, sizeof(test_netdev));
	nss_csum_obs_init(&core->csum_obs);
	nss_csum_diag_init(&core->csum_diag);
	nss_csum_diag_reset(&core->csum_diag);
	core->if_map = &test_map;
	atomic_set(&core->buffers_queued, 10000);
	for (i = 0; i < NSS_INTERFACE_MAX; i++)
		core->iface[i] = &test_netdev[i];
	for (i = 0; i < NSS_N2H_RINGS; i++) {
		core->n2h[i].desc = i > 0 ? test_desc[i - 1] : NULL;
		core->n2h[i].hlos_index = 0;
	}
	reset_stubs();
}


enum fx_expect {
	FX_MATCH = 0,
	FX_FP,
	FX_FN,
	FX_SKIP_NONLINEAR,
	FX_SKIP_CSUM_STATE,
	FX_SKIP_VLAN_TUNNEL,
	FX_SKIP_PROTOCOL,
	FX_SKIP_SHORT,
	FX_SKIP_IP_OPTIONS,
	FX_SKIP_FRAGMENT,
	FX_SKIP_LENGTH,
};
#include "nss_csum_diag_fixtures.h"

static u32 xorshift32(u32 x)
{
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	return x;
}

static u32 seed_for_target(u32 target)
{
	u32 s = 1;

	while ((xorshift32(s) & NSS_CSUM_DIAG_SAMPLE_MASK) != target)
		s++;
	return s;
}

static const struct nss_csum_diag_fixture *fx(const char *name)
{
	unsigned int i;

	for (i = 0; i < NSS_CSUM_DIAG_FIXTURE_COUNT; i++)
		if (strcmp(nss_csum_diag_fixtures[i].name, name) == 0)
			return &nss_csum_diag_fixtures[i];
	fprintf(stderr, "missing fixture %s\n", name);
	exit(2);
}

static void put_fixture(struct nss_core *core, int qid, u32 pos,
			const struct nss_csum_diag_fixture *f, u8 type)
{
	u32 idx = (core->n2h[qid].hlos_index + pos) & (NSS_RING_ENTRIES - 1);
	struct n2h_descriptor *desc = &core->n2h[qid].desc[idx];
	struct sk_buff *skb = &test_skb[qid - 1][idx];
	unsigned char *buf = test_frame_buf[qid - 1][idx];

	memset(desc, 0, sizeof(*desc));
	memset(skb, 0, sizeof(*skb));
	memset(buf, 0, 64);
	memcpy(buf, f->frame, f->len);
	skb->head = buf;
	skb->data = buf;
	skb->cap = 2048;
	skb->len = 0;
	skb->data_len = 0;
	skb->ip_summed = CHECKSUM_NONE;
	skb->pkt_type = PACKET_HOST;
	desc->interface_num = 3;
	desc->buffer = 0x1000 + idx + qid * 0x100;
	desc->buffer_len = 2048;
	desc->payload_len = f->len;
	desc->payload_offs = 0;
	desc->bit_flags = f->flags;
	desc->buffer_type = type;
	desc->opaque = (uintptr_t)skb;
	NSS_SKB_CB(skb)->dma = desc->buffer;
	NSS_SKB_CB(skb)->slot = idx;
	NSS_SKB_CB(skb)->tx = false;
}

static void publish_count(struct nss_core *core, int qid, u32 count)
{
	core->if_map->n2h_nss_index[qid] =
		(core->n2h[qid].hlos_index + count) & (NSS_RING_ENTRIES - 1);
}

static int poll_data(struct nss_core *core, int budget, int cause)
{
	struct nss_irq_ctx ctx;

	memset(&ctx, 0, sizeof(ctx));
	ctx.core = core;
	ctx.cause = cause;
	ctx.irq = 100 + cause;
	return nss_poll_n2h(&ctx.napi, budget);
}

static void expect_snap(const char *name, const char *what,
			const struct nss_csum_diag_snapshot *snap,
			unsigned int q, unsigned int ctr, u64 want)
{
	if (snap->q[q][ctr] != want) {
		char msg[192];

		snprintf(msg, sizeof(msg), "%s q%u ctr%u got %llu want %llu",
			 what, q, ctr, (unsigned long long)snap->q[q][ctr],
			 (unsigned long long)want);
		fail(name, msg);
	}
}

static void check_fixture_unchanged(const char *name,
				    struct nss_core *core, int qid, u32 idx,
				    const struct nss_csum_diag_fixture *f)
{
	struct sk_buff *skb = &test_skb[qid - 1][idx];

	(void)core;
	if (memcmp(test_frame_buf[qid - 1][idx], f->frame, f->len) != 0)
		fail(name, "frame bytes mutated");
	{
		/* Mirror of the hardened ring gate, computed from the
		 * fixture bytes: flagged TCP v4/v6 with agreeing lengths
		 * only; UDP, fragments, ihl>5, v6 ext/nexthdr!=TCP and
		 * length mismatches stay CHECKSUM_NONE.
		 */
		u16 ethertype = (u16)((f->frame[12] << 8) | f->frame[13]);
		const unsigned char *ip = f->frame + ETH_HLEN;
		unsigned int iplen = f->len - ETH_HLEN;
		bool eligible = false;

		if ((f->flags &
		     NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID) &&
		    !skb_is_nonlinear(skb) &&
		    !skb_vlan_tag_present(skb) &&
		    !skb->encapsulation) {
			if (ethertype == ETH_P_IP && iplen >= 20 &&
			    (ip[0] >> 4) == 4 && (ip[0] & 0x0f) == 5 &&
			    ((ip[6] & 0x20) != 0 ||
			     (ip[6] & 0x1f) != 0 || ip[7] != 0) == false &&
			    ip[9] == IPPROTO_TCP) {
				unsigned int tot =
					((unsigned int)ip[2] << 8) | ip[3];

				if (tot == iplen && tot >= 40) {
					unsigned int doff =
						ip[20 + 12] >> 4;

					eligible = doff >= 5 &&
						   doff * 4 <= tot - 20;
				}
			} else if (ethertype == ETH_P_IPV6 && iplen >= 40 &&
				   (ip[0] >> 4) == 6 &&
				   ip[6] == IPPROTO_TCP) {
				unsigned int plen =
					((unsigned int)ip[4] << 8) | ip[5];

				if (plen >= 20 && plen + 40 == iplen) {
					unsigned int doff =
						ip[40 + 12] >> 4;

					eligible = doff >= 5 &&
						   doff * 4 <= plen;
				}
			}
		}
		if (skb->ip_summed !=
		    (eligible ? CHECKSUM_UNNECESSARY : CHECKSUM_NONE))
			fail(name, "ip_summed mutated");
	}
	if (skb->data != skb->head + ETH_HLEN ||
	    skb->len != f->len - ETH_HLEN)
		fail(name, "skb data/len did not follow eth_type_trans");
}

static int last_checksum_slot(void)
{
	unsigned int q, slot;

	if (!last_checksum_skb)
		return -1;
	for (q = 0; q < 4; q++)
		for (slot = 0; slot < NSS_RING_ENTRIES; slot++)
			if (&test_skb[q][slot] == last_checksum_skb)
				return (int)slot;
	return -1;
}

static void reset_ring_skbs(int qid, unsigned int n)
{
	unsigned int i;

	for (i = 0; i < n; i++) {
		struct sk_buff *skb = &test_skb[qid - 1][i];

		skb->data = skb->head;
		skb->len = 0;
		skb->data_len = 0;
		skb->ip_summed = CHECKSUM_NONE;
		skb->protocol = 0;
		skb->pkt_type = PACKET_HOST;
		skb->encapsulation = false;
		skb->vlan_tci = 0;
	}
}

static void case_poll_wiring_order_and_fail_closed(void)
{
	static const char *const names[] = {
		"ipv4_good_set", "ipv4_good_clear", "ipv4_bad_set",
		"ipv4_bad_clear", "ipv6_good_set", "ipv4_udp_like",
		"ipv4_ip_options_set", "ipv4_fragment_set",
		"ipv4_totlen_mismatch", "ipv4_short", "vlan_frame",
		"ipv4_bad_version",
	};
	struct nss_core core;
	struct nss_csum_diag_snapshot snap;
	unsigned int i;
	int rc;

	init_core(&core);
	core.csum_diag.q[0].sample_state = seed_for_target(0);
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		put_fixture(&core, 1, i, fx(names[i]), NSS_N2H_BUFFER_PACKET);
	/* Non-data descriptor in the same poll must not be diagnosed. */
	put_fixture(&core, 1, i, fx("ipv4_good_set"),
		    NSS_N2H_BUFFER_STATUS);
	publish_count(&core, 1, i + 1);
	watch_core(&core);
	rc = poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("poll-wiring", "return", rc, 13);
	expect_int("poll-wiring", "gro calls", gro_calls, 12);
	expect_int("poll-wiring", "napi_complete order",
		   napi_complete_calls, 1);
	expect_int("poll-wiring", "enable_irq order", enable_irq_calls, 1);
	expect_int("poll-wiring", "one checksum", harness_checksum_calls, 1);
	expect_int("poll-wiring", "checksum slot", last_checksum_slot(), 0);
	expect_int("poll-wiring", "no oob", harness_oob_calls, 0);
	/* Selected slot 0 (ipv4_good_set) was audited above, then handed
	 * to GRO as UNNECESSARY; slot 1 (ipv4_good_clear) stays NONE.
	 * Hardened gate: flagged eligible TCP v6 (slot 4) is UNNECESSARY,
	 * flagged UDP (5), ihl>5 (6), fragment (7) and tot_len mismatch
	 * (8) all stay NONE.
	 */
	expect_int("poll-wiring", "selected set ip_summed",
		   test_skb[0][0].ip_summed, CHECKSUM_UNNECESSARY);
	expect_int("poll-wiring", "clear ip_summed",
		   test_skb[0][1].ip_summed, CHECKSUM_NONE);
	expect_int("poll-wiring", "v6 tcp set ip_summed",
		   test_skb[0][4].ip_summed, CHECKSUM_UNNECESSARY);
	expect_int("poll-wiring", "udp set ip_summed",
		   test_skb[0][5].ip_summed, CHECKSUM_NONE);
	expect_int("poll-wiring", "ihl6 set ip_summed",
		   test_skb[0][6].ip_summed, CHECKSUM_NONE);
	expect_int("poll-wiring", "fragment set ip_summed",
		   test_skb[0][7].ip_summed, CHECKSUM_NONE);
	expect_int("poll-wiring", "lenmis set ip_summed",
		   test_skb[0][8].ip_summed, CHECKSUM_NONE);
	if (harness_first_checksum_order == 0 ||
	    harness_first_gro_order == 0 ||
	    harness_first_checksum_order >= harness_first_gro_order)
		fail("poll-wiring", "sampled checksum did not precede GRO");
	nss_csum_diag_read(&core.csum_diag, &snap);
	expect_snap("poll-wiring", "post", &snap, 0,
		    NSS_CSUM_DIAG_PACKETS_SEEN, 12);
	expect_snap("poll-wiring", "post", &snap, 0,
		    NSS_CSUM_DIAG_SELECTED, 1);
	expect_snap("poll-wiring", "post", &snap, 0,
		    NSS_CSUM_DIAG_V4_MATCH, 1);
	for (i = NSS_CSUM_DIAG_SELECTED_SKIP_NONLINEAR;
	     i <= NSS_CSUM_DIAG_SELECTED_SKIP_LENGTH; i++)
		expect_snap("poll-wiring", "post skip zero", &snap, 0, i, 0);
	expect_snap("poll-wiring", "at complete", &snap_at_complete, 0,
		    NSS_CSUM_DIAG_PACKETS_SEEN, 12);
	expect_snap("poll-wiring", "at complete", &snap_at_complete, 0,
		    NSS_CSUM_DIAG_SELECTED, 1);
	expect_snap("poll-wiring", "at complete", &snap_at_complete, 0,
		    NSS_CSUM_DIAG_V4_MATCH, 1);
	expect_snap("poll-wiring", "at enable", &snap_at_enable, 0,
		    NSS_CSUM_DIAG_PACKETS_SEEN, 12);
	expect_snap("poll-wiring", "at enable", &snap_at_enable, 0,
		    NSS_CSUM_DIAG_SELECTED, 1);
	expect_snap("poll-wiring", "at enable", &snap_at_enable, 0,
		    NSS_CSUM_DIAG_V4_MATCH, 1);
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		check_fixture_unchanged("poll-wiring", &core, 1, i,
					fx(names[i]));
}

static int outcome_counter(int expect, bool v4)
{
	switch (expect) {
	case FX_MATCH:
		return v4 ? NSS_CSUM_DIAG_V4_MATCH : NSS_CSUM_DIAG_V6_MATCH;
	case FX_FP:
		return v4 ? NSS_CSUM_DIAG_V4_SET_SW_BAD :
			    NSS_CSUM_DIAG_V6_SET_SW_BAD;
	case FX_FN:
		return v4 ? NSS_CSUM_DIAG_V4_CLEAR_SW_GOOD :
			    NSS_CSUM_DIAG_V6_CLEAR_SW_GOOD;
	case FX_SKIP_NONLINEAR:
		return NSS_CSUM_DIAG_SELECTED_SKIP_NONLINEAR;
	case FX_SKIP_CSUM_STATE:
		return NSS_CSUM_DIAG_SELECTED_SKIP_CSUM_STATE;
	case FX_SKIP_VLAN_TUNNEL:
		return NSS_CSUM_DIAG_SELECTED_SKIP_VLAN_TUNNEL;
	case FX_SKIP_PROTOCOL:
		return NSS_CSUM_DIAG_SELECTED_SKIP_PROTOCOL;
	case FX_SKIP_SHORT:
		return NSS_CSUM_DIAG_SELECTED_SKIP_SHORT;
	case FX_SKIP_IP_OPTIONS:
		return NSS_CSUM_DIAG_SELECTED_SKIP_IP_OPTIONS;
	case FX_SKIP_FRAGMENT:
		return NSS_CSUM_DIAG_SELECTED_SKIP_FRAGMENT;
	case FX_SKIP_LENGTH:
		return NSS_CSUM_DIAG_SELECTED_SKIP_LENGTH;
	default:
		return -1;
	}
}

static void case_real_poll_all_fixtures(void)
{
	unsigned int i;

	for (i = 0; i < NSS_CSUM_DIAG_FIXTURE_COUNT; i++) {
		const struct nss_csum_diag_fixture *f =
			&nss_csum_diag_fixtures[i];
		struct nss_core core;
		struct nss_csum_diag_snapshot snap;
		bool v4 = ((f->frame[12] << 8) | f->frame[13]) == ETH_P_IP;
		bool eligible = f->expect == FX_MATCH ||
				f->expect == FX_FP || f->expect == FX_FN;
		int want = outcome_counter(f->expect, v4);
		unsigned int c;
		int rc;

		init_core(&core);
		core.csum_diag.q[0].sample_state = seed_for_target(0);
		put_fixture(&core, 1, 0, f, NSS_N2H_BUFFER_PACKET);
		publish_count(&core, 1, 1);
		last_checksum_skb = NULL;
		rc = poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_0);
		expect_int(f->name, "poll return", rc, 1);
		expect_int(f->name, "gro", gro_calls, 1);
		expect_int(f->name, "checksum calls", harness_checksum_calls,
			   eligible ? 1 : 0);
		expect_int(f->name, "no oob", harness_oob_calls, 0);
		check_fixture_unchanged(f->name, &core, 1, 0, f);
		if (eligible) {
			if (harness_first_checksum_order == 0 ||
			    harness_first_gro_order == 0 ||
			    harness_first_checksum_order >=
				    harness_first_gro_order)
				fail(f->name, "checksum not before GRO");
			expect_int(f->name, "checksum slot",
				   last_checksum_slot(), 0);
		}
		nss_csum_diag_read(&core.csum_diag, &snap);
		for (c = 0; c < NSS_CSUM_DIAG_COUNTERS; c++) {
			u64 want_count = 0;

			if (c == NSS_CSUM_DIAG_PACKETS_SEEN ||
			    c == NSS_CSUM_DIAG_SELECTED ||
			    (int)c == want)
				want_count = 1;
			expect_snap(f->name, "fixture counter", &snap, 0, c,
				    want_count);
		}
	}
}

static void case_budget_exhausted_flush(void)
{
	struct nss_core core;
	struct nss_csum_diag_snapshot snap;
	const struct nss_csum_diag_fixture *f = fx("ipv4_good_set");
	int rc;

	init_core(&core);
	core.csum_diag.q[1].sample_state = seed_for_target(0);
	put_fixture(&core, 2, 0, f, NSS_N2H_BUFFER_PACKET);
	put_fixture(&core, 2, 1, f, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 2, 2);
	watch_core(&core);
	rc = poll_data(&core, 1, NSS_CAUSE_DATA_QUEUE_1);
	expect_int("budget-exhausted", "first return", rc, 1);
	expect_int("budget-exhausted", "no complete", napi_complete_calls, 0);
	expect_int("budget-exhausted", "no enable", enable_irq_calls, 0);
	nss_csum_diag_read(&core.csum_diag, &snap);
	expect_snap("budget-exhausted", "flushed no rearm", &snap, 1,
		    NSS_CSUM_DIAG_V4_MATCH, 1);
	expect_snap("budget-exhausted", "packets_seen", &snap, 1,
		    NSS_CSUM_DIAG_PACKETS_SEEN, 1);
	expect_snap("budget-exhausted", "selected", &snap, 1,
		    NSS_CSUM_DIAG_SELECTED, 1);
	expect_snap("budget-exhausted", "snap complete empty", &snap_at_complete,
		    1, NSS_CSUM_DIAG_PACKETS_SEEN, 0);

	core.csum_diag.q[1].sample_state = seed_for_target(0);
	watch_core(&core);
	rc = poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_1);
	expect_int("budget-next", "second return", rc, 1);
	expect_int("budget-next", "complete called", napi_complete_calls, 1);
	expect_int("budget-next", "enable called", enable_irq_calls, 1);
	expect_int("budget-next", "two checksums", harness_checksum_calls, 2);
	expect_snap("budget-next", "complete sees prior+new", &snap_at_complete,
		    1, NSS_CSUM_DIAG_V4_MATCH, 2);
	expect_snap("budget-next", "complete selected", &snap_at_complete,
		    1, NSS_CSUM_DIAG_SELECTED, 2);
	expect_snap("budget-next", "enable sees prior+new", &snap_at_enable,
		    1, NSS_CSUM_DIAG_PACKETS_SEEN, 2);
	expect_snap("budget-next", "enable selected", &snap_at_enable,
		    1, NSS_CSUM_DIAG_SELECTED, 2);
	check_fixture_unchanged("budget-next", &core, 2, 1, f);
}

static void case_no_sample_vs_match(void)
{
	struct nss_core core;
	struct nss_csum_diag_snapshot snap;
	const struct nss_csum_diag_fixture *f = fx("ipv4_good_set");
	int rc;

	init_core(&core);
	core.csum_diag.q[2].sample_state = seed_for_target(5);
	put_fixture(&core, 3, 0, f, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 3, 1);
	rc = poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_2);
	expect_int("no-sample", "poll return", rc, 1);
	nss_csum_diag_read(&core.csum_diag, &snap);
	expect_snap("no-sample", "packets_seen", &snap, 2,
		    NSS_CSUM_DIAG_PACKETS_SEEN, 1);
	expect_snap("no-sample", "selected", &snap, 2,
		    NSS_CSUM_DIAG_SELECTED, 0);
	expect_snap("no-sample", "no match", &snap, 2,
		    NSS_CSUM_DIAG_V4_MATCH, 0);
	expect_int("no-sample", "no checksum", harness_checksum_calls, 0);

	core.csum_diag.q[2].sample_state = seed_for_target(0);
	core.n2h[3].hlos_index = 0;
	core.if_map->n2h_hlos_index[3] = 0;
	put_fixture(&core, 3, 0, f, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 3, 1);
	rc = poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_2);
	expect_int("match", "poll return", rc, 1);
	expect_int("match", "checksum calls", harness_checksum_calls, 1);
	nss_csum_diag_read(&core.csum_diag, &snap);
	expect_snap("match", "packets_seen", &snap, 2,
		    NSS_CSUM_DIAG_PACKETS_SEEN, 2);
	expect_snap("match", "selected", &snap, 2,
		    NSS_CSUM_DIAG_SELECTED, 1);
	expect_snap("match", "match", &snap, 2,
		    NSS_CSUM_DIAG_V4_MATCH, 1);
}

static void case_queue_mapping_scope_and_reset(void)
{
	const struct nss_csum_diag_fixture *f = fx("ipv4_good_set");
	struct nss_csum_diag_snapshot snap;
	struct nss_core core;
	unsigned int q;
	int rc;

	for (q = 0; q < NSS_CSUM_DIAG_QUEUES; q++) {
		init_core(&core);
		core.csum_diag.q[q].sample_state = seed_for_target(0);
		put_fixture(&core, q + 1, 0, f, NSS_N2H_BUFFER_PACKET);
		publish_count(&core, q + 1, 1);
		rc = poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_0 + q);
		expect_int("queue-map", "return", rc, 1);
		nss_csum_diag_read(&core.csum_diag, &snap);
		expect_snap("queue-map", "own queue", &snap, q,
			    NSS_CSUM_DIAG_V4_MATCH, 1);
		expect_snap("queue-map", "own packets_seen", &snap, q,
			    NSS_CSUM_DIAG_PACKETS_SEEN, 1);
		expect_snap("queue-map", "own selected", &snap, q,
			    NSS_CSUM_DIAG_SELECTED, 1);
		for (unsigned int o = 0; o < NSS_CSUM_DIAG_QUEUES; o++)
			if (o != q) {
				expect_snap("queue-map", "other empty", &snap, o,
					    NSS_CSUM_DIAG_PACKETS_SEEN, 0);
				expect_snap("queue-map", "other selected", &snap, o,
					    NSS_CSUM_DIAG_SELECTED, 0);
			}
	}

	/* Empty-buffer ring 0 is outside the four data queues. */
	init_core(&core);
	core.csum_diag.q[0].sample_state = seed_for_target(0);
	put_fixture(&core, 1, 0, f, NSS_N2H_BUFFER_PACKET);
	core.n2h[0].desc = test_desc[0];
	core.n2h[0].desc[0] = core.n2h[1].desc[0];
	core.if_map->n2h_nss_index[0] = 1;
	rc = poll_data(&core, 64, NSS_CAUSE_EMPTY_BUFFER_QUEUE);
	expect_int("empty-queue", "return", rc, 1);
	expect_int("empty-queue", "gro", gro_calls, 1);
	nss_csum_diag_read(&core.csum_diag, &snap);
	for (q = 0; q < NSS_CSUM_DIAG_QUEUES; q++) {
		expect_snap("empty-queue", "not counted", &snap, q,
			    NSS_CSUM_DIAG_PACKETS_SEEN, 0);
		expect_snap("empty-queue", "not selected", &snap, q,
			    NSS_CSUM_DIAG_SELECTED, 0);
	}

	/* wifili-consumed frame never reaches GRO or diagnostic. */
	init_core(&core);
	core.csum_diag.q[2].sample_state = seed_for_target(0);
	put_fixture(&core, 3, 0, f, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 3, 1);
	wifili_take = 1;
	rc = poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_2);
	expect_int("wifili", "return", rc, 1);
	expect_int("wifili", "no gro", gro_calls, 0);
	expect_int("wifili", "no checksum", harness_checksum_calls, 0);
	nss_csum_diag_read(&core.csum_diag, &snap);
	expect_snap("wifili", "packets zero", &snap, 2,
		    NSS_CSUM_DIAG_PACKETS_SEEN, 0);
	expect_snap("wifili", "selected zero", &snap, 2,
		    NSS_CSUM_DIAG_SELECTED, 0);

	/* Reset lifecycle clears data queues after traffic. */
	init_core(&core);
	core.csum_diag.q[0].sample_state = seed_for_target(0);
	put_fixture(&core, 1, 0, f, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 1, 1);
	poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_0);
	nss_csum_diag_reset(&core.csum_diag);
	nss_csum_diag_read(&core.csum_diag, &snap);
	for (q = 0; q < NSS_CSUM_DIAG_QUEUES; q++) {
		expect_snap("reset", "cleared packets", &snap, q,
			    NSS_CSUM_DIAG_PACKETS_SEEN, 0);
		expect_snap("reset", "cleared selected", &snap, q,
			    NSS_CSUM_DIAG_SELECTED, 0);
	}
}

struct budget_case {
	int budget;
	unsigned int ring;
	u32 target;
	int expect_selected;
};

static void case_budget_positions_and_carry(void)
{
	static const char *const names[2] = {
		"ipv4_good_set", "ipv6_good_set",
	};
	static const struct budget_case cases[] = {
		{ 0, 127, 0, 0 },
		{ 1, 127, 0, 1 },
		{ 1, 127, 1, 0 },
		{ 64, 127, 63, 1 },
		{ 64, 127, 64, 0 },
		{ 64, 5, 4, 1 },
		{ 64, 5, 5, 0 },
		{ 65, 127, 64, 1 },
		{ 65, 127, 65, 0 },
		{ 127, 127, 126, 1 },
		{ 127, 127, 127, 0 },
		{ 65535, 127, 126, 1 },
		{ 65535, 127, 127, 0 },
	};
	struct nss_core core;
	struct nss_csum_diag_snapshot snap;
	unsigned int c, i;
	int rc;

	for (c = 0; c < ARRAY_SIZE(cases); c++) {
		const struct budget_case *bc = &cases[c];
		unsigned int processed = bc->ring;
		int want_complete;

		if ((unsigned int)bc->budget < processed)
			processed = (unsigned int)bc->budget;
		want_complete = bc->budget > 0 &&
				processed < (unsigned int)bc->budget;
		init_core(&core);
		for (i = 0; i < bc->ring; i++)
			put_fixture(&core, 1, i, fx(names[i % 2]),
				    NSS_N2H_BUFFER_PACKET);
		core.csum_diag.q[0].sample_state = seed_for_target(bc->target);
		publish_count(&core, 1, bc->ring);
		last_checksum_skb = NULL;
		rc = poll_data(&core, bc->budget, NSS_CAUSE_DATA_QUEUE_0);
		expect_int("budget-matrix", "poll return", rc,
			   (int)processed);
		expect_int("budget-matrix", "ring hlos",
			   core.n2h[1].hlos_index, (int)(processed & 127));
		expect_int("budget-matrix", "map hlos",
			   core.if_map->n2h_hlos_index[1],
			   (int)(processed & 127));
		expect_int("budget-matrix", "napi_complete",
			   napi_complete_calls, want_complete);
		expect_int("budget-matrix", "enable_irq",
			   enable_irq_calls, want_complete);
		expect_int("budget-matrix", "checksum calls",
			   harness_checksum_calls, bc->expect_selected);
		expect_int("budget-matrix", "checksum slot",
			   last_checksum_slot(),
			   bc->expect_selected ? (int)bc->target : -1);
		nss_csum_diag_read(&core.csum_diag, &snap);
		expect_snap("budget-matrix", "packets_seen", &snap, 0,
			    NSS_CSUM_DIAG_PACKETS_SEEN, processed);
		expect_snap("budget-matrix", "selected", &snap, 0,
			    NSS_CSUM_DIAG_SELECTED, bc->expect_selected);
		if (bc->expect_selected) {
			unsigned int out = (bc->target % 2) ?
				NSS_CSUM_DIAG_V6_MATCH :
				NSS_CSUM_DIAG_V4_MATCH;

			expect_snap("budget-matrix", "outcome", &snap, 0,
				    out, 1);
		}
		for (i = NSS_CSUM_DIAG_SELECTED_SKIP_NONLINEAR;
		     i <= NSS_CSUM_DIAG_SELECTED_SKIP_LENGTH; i++)
			expect_snap("budget-matrix", "skip zero", &snap, 0,
				    i, 0);
	}

	/* Budget 64 leaves slot 64 pending; next poll raw position 0 is slot 64. */
	init_core(&core);
	for (i = 0; i < 127; i++)
		put_fixture(&core, 1, i, fx(names[i % 2]),
			    NSS_N2H_BUFFER_PACKET);
	core.csum_diag.q[0].sample_state = seed_for_target(64);
	publish_count(&core, 1, 127);
	last_checksum_skb = NULL;
	rc = poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("carry", "first return", rc, 64);
	expect_int("carry", "first no checksum", harness_checksum_calls, 0);
	expect_int("carry", "first hlos", core.n2h[1].hlos_index, 64);
	nss_csum_diag_read(&core.csum_diag, &snap);
	expect_snap("carry", "first packets", &snap, 0,
		    NSS_CSUM_DIAG_PACKETS_SEEN, 64);
	expect_snap("carry", "first selected", &snap, 0,
		    NSS_CSUM_DIAG_SELECTED, 0);

	core.csum_diag.q[0].sample_state = seed_for_target(0);
	publish_count(&core, 1, 63);
	last_checksum_skb = NULL;
	rc = poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("carry", "second return", rc, 63);
	expect_int("carry", "second checksum", harness_checksum_calls, 1);
	expect_int("carry", "second slot", last_checksum_slot(), 64);
	expect_int("carry", "second hlos", core.n2h[1].hlos_index, 127);
	nss_csum_diag_read(&core.csum_diag, &snap);
	expect_snap("carry", "total packets", &snap, 0,
		    NSS_CSUM_DIAG_PACKETS_SEEN, 127);
	expect_snap("carry", "total selected", &snap, 0,
		    NSS_CSUM_DIAG_SELECTED, 1);
	expect_snap("carry", "second match v4", &snap, 0,
		    NSS_CSUM_DIAG_V4_MATCH, 1);
}

#define MIX_HARNESS_POLLS 8192
static void case_mixed_excluded_raw_rate(void)
{
	static const char *const names[4] = {
		"ipv4_good_set", "ipv6_good_set",
		"ipv4_udp_like", "vlan_frame",
	};
	unsigned int pred_slot[128] = { 0 };
	unsigned int exp_mod[4] = { 0 };
	unsigned int slot_hist[127] = { 0 };
	struct nss_core core;
	struct nss_csum_diag_snapshot snap;
	u32 st = 0x2468ace1u;
	unsigned int i, t;

	for (t = 0; t < MIX_HARNESS_POLLS; t++) {
		unsigned int idx;

		st = xorshift32(st);
		if (!st)
			st = 0x9e3779b9u;
		idx = st & NSS_CSUM_DIAG_SAMPLE_MASK;
		pred_slot[idx]++;
		if (idx < 127)
			exp_mod[idx % 4]++;
	}
	init_core(&core);
	core.csum_diag.q[0].sample_state = 0x2468ace1u;
	for (i = 0; i < 127; i++)
		put_fixture(&core, 1, i, fx(names[i % 4]),
			    NSS_N2H_BUFFER_PACKET);
	reset_stubs();
	core.csum_diag.q[0].sample_state = 0x2468ace1u;
	for (t = 0; t < MIX_HARNESS_POLLS; t++) {
		int rc, slot;

		reset_ring_skbs(1, 127);
		core.n2h[1].hlos_index = 0;
		core.if_map->n2h_hlos_index[1] = 0;
		publish_count(&core, 1, 127);
		last_checksum_skb = NULL;
		rc = poll_data(&core, 127, NSS_CAUSE_DATA_QUEUE_0);
		expect_int("mix-harness", "poll return", rc, 127);
		slot = last_checksum_slot();
		if (slot >= 0) {
			if (slot >= 127)
				fail("mix-harness", "slot out of range");
			else if ((slot % 4) >= 2)
				fail("mix-harness", "excluded checksummed");
			else
				slot_hist[slot]++;
		}
	}
	if (!pred_slot[127])
		fail("mix-harness", "sample_at 127 did not occur");
	nss_csum_diag_read(&core.csum_diag, &snap);
	expect_snap("mix-harness", "packets_seen", &snap, 0,
		    NSS_CSUM_DIAG_PACKETS_SEEN,
		    (u64)MIX_HARNESS_POLLS * 127);
	expect_snap("mix-harness", "selected", &snap, 0,
		    NSS_CSUM_DIAG_SELECTED,
		    MIX_HARNESS_POLLS - pred_slot[127]);
	expect_snap("mix-harness", "match_v4", &snap, 0,
		    NSS_CSUM_DIAG_V4_MATCH, exp_mod[0]);
	expect_snap("mix-harness", "match_v6", &snap, 0,
		    NSS_CSUM_DIAG_V6_MATCH, exp_mod[1]);
	expect_snap("mix-harness", "skip protocol", &snap, 0,
		    NSS_CSUM_DIAG_SELECTED_SKIP_PROTOCOL, exp_mod[2]);
	expect_snap("mix-harness", "skip vlan", &snap, 0,
		    NSS_CSUM_DIAG_SELECTED_SKIP_VLAN_TUNNEL, exp_mod[3]);
	expect_int("mix-harness", "checksum calls", harness_checksum_calls,
		   (int)(exp_mod[0] + exp_mod[1]));
	expect_int("mix-harness", "no oob", harness_oob_calls, 0);
	for (i = 0; i < 127; i++) {
		u64 want = (i % 4) < 2 ? pred_slot[i] : 0;

		if (slot_hist[i] != want) {
			char msg[128];

			snprintf(msg, sizeof(msg),
				 "slot %u got %u want %llu", i,
				 slot_hist[i], (unsigned long long)want);
			fail("mix-harness", msg);
			break;
		}
	}
	printf("MIX_HARNESS polls=%d packets=%u miss_at_127=%u selected=%u exp_mod=%u,%u,%u,%u\n",
	       MIX_HARNESS_POLLS, MIX_HARNESS_POLLS * 127, pred_slot[127],
	       MIX_HARNESS_POLLS - pred_slot[127], exp_mod[0], exp_mod[1],
	       exp_mod[2], exp_mod[3]);
}

static void case_poll_batch_idle_skip(void)
{
	struct nss_core core;
	struct nss_csum_diag_snapshot snap;
	const struct nss_csum_diag_fixture *f = fx("ipv4_good_set");
	u32 before;

	/* Empty-buffer queue 0 is outside the four data queues. */
	init_core(&core);
	before = core.csum_diag.q[0].sample_state;
	expect_int("qid0-batch", "poll return",
		   poll_data(&core, 64, NSS_CAUSE_EMPTY_BUFFER_QUEUE), 0);
	expect_int("qid0-batch", "poll_advance", diag_poll_advance_calls, 0);
	expect_int("qid0-batch", "state unchanged",
		   core.csum_diag.q[0].sample_state, before);
	expect_int("qid0-batch", "obs_flush", obs_flush_calls, 0);
	expect_int("qid0-batch", "diag_flush", diag_flush_calls, 0);

	/* Data poll with zero descriptors still advances sample_state once,
	 * but has no batch to flush.
	 */
	init_core(&core);
	before = core.csum_diag.q[0].sample_state;
	expect_int("idle-data-batch", "poll return",
		   poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_0), 0);
	expect_int("idle-data-batch", "poll_advance",
		   diag_poll_advance_calls, 1);
	expect_int("idle-data-batch", "obs_flush", obs_flush_calls, 0);
	expect_int("idle-data-batch", "diag_flush", diag_flush_calls, 0);
	expect_int("idle-data-batch", "state advanced once",
		   core.csum_diag.q[0].sample_state, xorshift32(before));
	nss_csum_diag_read(&core.csum_diag, &snap);
	expect_snap("idle-data-batch", "counters zero", &snap, 0,
		    NSS_CSUM_DIAG_PACKETS_SEEN, 0);

	/* Budget 0 with pending descriptors also advances state once, leaves
	 * every batch and ring index untouched, and does not flush.
	 */
	init_core(&core);
	put_fixture(&core, 1, 0, f, NSS_N2H_BUFFER_PACKET);
	put_fixture(&core, 1, 1, f, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 1, 2);
	core.csum_diag.q[0].sample_state = 1;
	expect_int("budget0-empty", "poll return",
		   poll_data(&core, 0, NSS_CAUSE_DATA_QUEUE_0), 0);
	expect_int("budget0-empty", "poll_advance",
		   diag_poll_advance_calls, 1);
	expect_int("budget0-empty", "obs_flush", obs_flush_calls, 0);
	expect_int("budget0-empty", "diag_flush", diag_flush_calls, 0);
	expect_int("budget0-empty", "checksum calls", harness_checksum_calls, 0);
	expect_int("budget0-empty", "state advanced once",
		   core.csum_diag.q[0].sample_state, xorshift32(1));
	expect_int("budget0-empty", "ring unchanged", core.n2h[1].hlos_index, 0);
	expect_int("budget0-empty", "map unchanged",
		   core.if_map->n2h_hlos_index[1], 0);
	nss_csum_diag_read(&core.csum_diag, &snap);
	expect_snap("budget0-empty", "packets not counted", &snap, 0,
		    NSS_CSUM_DIAG_PACKETS_SEEN, 0);

	/* Active data poll flushes once before napi_complete/enable_irq. */
	init_core(&core);
	core.csum_diag.q[0].sample_state = seed_for_target(0);
	put_fixture(&core, 1, 0, f, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 1, 1);
	watch_core(&core);
	expect_int("data-batch", "poll return",
		   poll_data(&core, 64, NSS_CAUSE_DATA_QUEUE_0), 1);
	expect_int("data-batch", "poll_advance",
		   diag_poll_advance_calls, 1);
	expect_int("data-batch", "obs_flush", obs_flush_calls, 1);
	expect_int("data-batch", "diag_flush", diag_flush_calls, 1);
	expect_int("data-batch", "checksum calls", harness_checksum_calls, 1);
	expect_snap("data-batch", "flushed before complete", &snap_at_complete,
		    0, NSS_CSUM_DIAG_V4_MATCH, 1);
	expect_snap("data-batch", "flushed before enable", &snap_at_enable,
		    0, NSS_CSUM_DIAG_V4_MATCH, 1);
	nss_csum_diag_read(&core.csum_diag, &snap);
	expect_snap("data-batch", "selected", &snap, 0,
		    NSS_CSUM_DIAG_SELECTED, 1);
	expect_snap("data-batch", "match", &snap, 0,
		    NSS_CSUM_DIAG_V4_MATCH, 1);
}

static void mixed_emit_step(int step, int qid, const char *tag,
			     struct nss_core *core, int rc)
{
	int mq = qid - 1;
	unsigned int c, i;
	unsigned int slot = mq >= 0 ? (unsigned int)mq : NSS_CSUM_DIAG_QUEUES - 1;

	printf("step=%d qid=%d tag=%s rc=%d state=%u ", step, qid, tag, rc,
	       mq >= 0 ? core->csum_diag.q[mq].sample_state : 0u);
	printf("s0=%u s1=%u s2=%u s3=%u chk=%d obs=%d diag=%d ring=%u map=%u\n",
	       core->csum_diag.q[0].sample_state,
	       core->csum_diag.q[1].sample_state,
	       core->csum_diag.q[2].sample_state,
	       core->csum_diag.q[3].sample_state,
	       harness_checksum_calls, obs_flush_calls, diag_flush_calls,
	       qid > 0 ? core->n2h[qid].hlos_index : 0u,
	       qid > 0 ? core->if_map->n2h_hlos_index[qid] : 0u);
	/* Keep the rx-lab trace oracle byte-identical: qid0 displays the last
	 * data slot, and its obsq field printed that slot's first diagnostic
	 * counters. MIXED_STEP asserts the live qid0 state separately.
	 */
	printf("  diagq=");
	for (c = 0; c < NSS_CSUM_DIAG_COUNTERS; c++)
		printf("%s%llu", c ? "," : "",
		       (unsigned long long)core->csum_diag.q[slot].count[c]);
	printf(" obsq=");
	for (i = 0; i < NSS_CSUM_OBS_CLASSES; i++)
		printf("%s%llu", i ? "," : "",
		       (unsigned long long)(mq >= 0 ?
			core->csum_obs.q[mq].count[i] :
			core->csum_diag.q[slot].count[i]));
	printf("\n");
}

#define MIXED_STEP(QID, BUDGET, TAG, WANT_RC, WANT_CHK, WANT_OBS, WANT_DIAG, WORK) do { \
	int mq = (int)(QID) - 1; \
	u32 ms_before[NSS_CSUM_DIAG_QUEUES]; \
	struct nss_csum_diag_snapshot mds_before, mds_after; \
	struct nss_csum_obs_snapshot mos_before, mos_after; \
	unsigned int mq_i; \
	u32 mwant; \
	reset_stubs(); \
	for (mq_i = 0; mq_i < NSS_CSUM_DIAG_QUEUES; mq_i++) \
		ms_before[mq_i] = core.csum_diag.q[mq_i].sample_state; \
	if (mq >= 0) { \
		nss_csum_diag_read(&core.csum_diag, &mds_before); \
		nss_csum_obs_read(&core.csum_obs, &mos_before); \
	} \
	rc = poll_data(&core, (BUDGET), (QID) > 0 ? \
		       NSS_CAUSE_DATA_QUEUE_0 + (QID) - 1 : \
		       NSS_CAUSE_EMPTY_BUFFER_QUEUE); \
	expect_int("mixed", TAG " return", rc, (WANT_RC)); \
	expect_int("mixed", TAG " advance", diag_poll_advance_calls, (QID) > 0 ? 1 : 0); \
	expect_int("mixed", TAG " checksum", harness_checksum_calls, (WANT_CHK)); \
	expect_int("mixed", TAG " obs flush", obs_flush_calls, (WANT_OBS)); \
	expect_int("mixed", TAG " diag flush", diag_flush_calls, (WANT_DIAG)); \
	for (mq_i = 0; mq_i < NSS_CSUM_DIAG_QUEUES; mq_i++) { \
		mwant = ms_before[mq_i]; \
		if ((int)mq_i == mq) \
			mwant = xorshift32(mwant); \
		expect_int("mixed", TAG " state", \
			   core.csum_diag.q[mq_i].sample_state, mwant); \
	} \
	if (mq >= 0 && !(WORK)) { \
		nss_csum_diag_read(&core.csum_diag, &mds_after); \
		nss_csum_obs_read(&core.csum_obs, &mos_after); \
		if (memcmp(&mds_before, &mds_after, sizeof(mds_before)) != 0) \
			fail("mixed", TAG " idle diag changed"); \
		if (memcmp(&mos_before, &mos_after, sizeof(mos_before)) != 0) \
			fail("mixed", TAG " idle obs changed"); \
	} \
	mixed_emit_step(step, (QID), TAG, &core, rc); \
	step++; \
} while (0)

static void case_mixed_120_step_trace(int *step_out)
{
	static const u32 base_seed[NSS_CSUM_DIAG_QUEUES] = {
		0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u,
	};
	static const u32 targets[] = { 0, 1, 2, 63, 64, 126, 127 };
	const struct nss_csum_diag_fixture *f = fx("ipv4_good_set");
	struct nss_core core;
	unsigned int qid, q, t, i;
	int step = 0, rc;

	for (qid = 1; qid <= 4; qid++) {
		init_core(&core);
		for (q = 0; q < NSS_CSUM_DIAG_QUEUES; q++)
			core.csum_diag.q[q].sample_state = base_seed[q];
		core.csum_diag.q[qid - 1].sample_state = 1;

		MIXED_STEP(qid, 64, "empty64_a", 0, 0, 0, 0, 0);
		for (i = 0; i < 2; i++)
			put_fixture(&core, qid, i, f, NSS_N2H_BUFFER_PACKET);
		publish_count(&core, qid, 2);
		MIXED_STEP(qid, 0, "budget0_pending2", 0, 0, 0, 0, 0);
		MIXED_STEP(qid, 64, "active2_after_budget0", 2, 0, 1, 1, 1);
		MIXED_STEP(qid, 64, "empty_after_active", 0, 0, 0, 0, 0);
		for (i = 0; i < 2; i++)
			put_fixture(&core, qid, i, f, NSS_N2H_BUFFER_PACKET);
		publish_count(&core, qid, 2);
		MIXED_STEP(qid, 1, "budget1_pending2", 1, 0, 1, 1, 1);
		MIXED_STEP(qid, 1, "carry1", 1, 0, 1, 1, 1);
		MIXED_STEP(0, 64, "empty_qid0", 0, 0, 0, 0, 0);
		MIXED_STEP(qid, 0, "budget0_empty", 0, 0, 0, 0, 0);
		MIXED_STEP(qid, 64, "empty64_b", 0, 0, 0, 0, 0);
		for (t = 0; t < ARRAY_SIZE(targets); t++) {
			MIXED_STEP(qid, 64, "empty_before_target", 0, 0, 0, 0, 0);
			core.csum_diag.q[qid - 1].sample_state =
				seed_for_target(targets[t]);
			for (i = 0; i < 2; i++)
				put_fixture(&core, qid, i, f,
					    NSS_N2H_BUFFER_PACKET);
			publish_count(&core, qid, 2);
			i = targets[t] <= 1 ? 1 : 0;
			MIXED_STEP(qid, 64, "active2_target", 2, i, 1, 1, 1);
			if ((core.csum_diag.q[qid - 1].sample_state &
			     NSS_CSUM_DIAG_SAMPLE_MASK) != targets[t])
				fail("mixed", "target position mismatch");
			MIXED_STEP(qid, 64, "empty_after_target", 0, 0, 0, 0, 0);
		}
	}
	if (step != 120)
		fail("mixed", "expected 120 steps");
	printf("MIXED_TEST_OK steps=%d\n", step);
	if (step_out)
		*step_out = step;
}

int main(int argc, char **argv)
{
	if (argc > 1) {
		if (argc != 2 || strcmp(argv[1], "--mixed-trace") != 0) {
			fprintf(stderr, "usage: %s [--mixed-trace]\n", argv[0]);
			return 2;
		}
		case_mixed_120_step_trace(NULL);
		if (failures) {
			fprintf(stderr, "NSS-CSUM-DIAG MIXED FAILED: %d failure(s)\n",
				failures);
			return 1;
		}
		return 0;
	}
	case_poll_wiring_order_and_fail_closed();
	case_real_poll_all_fixtures();
	case_budget_exhausted_flush();
	case_no_sample_vs_match();
	case_queue_mapping_scope_and_reset();
	case_budget_positions_and_carry();
	case_mixed_excluded_raw_rate();
	case_poll_batch_idle_skip();

	if (failures) {
		fprintf(stderr, "NSS-CSUM-DIAG HARNESS FAILED: %d failure(s)\n",
			failures);
		return 1;
	}
	puts("NSS-CSUM-DIAG HARNESS OK: real nss_data_recv/nss_poll_n2h, v2 raw 1/128 mask127,");
	puts("  31 fixtures per poll, positions 63/64/126 + sample_at 127 no clamp,");
	puts("  budgets 0/1/64/65/127/65535, mixed excluded, FP/FN, max one sample/poll,");
	puts("  flush before rearm/after exhausted, per-queue, skb unchanged, reset,");
	puts("  idle/budget0 state advance, 120-step mixed trace");
	return 0;
}
