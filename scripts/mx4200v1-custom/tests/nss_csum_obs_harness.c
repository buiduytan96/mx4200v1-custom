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

#include "nss_csum_obs.h"

/* Stubs for the newer checksum diagnostic; this harness isolates observer flags. */
struct nss_csum_diag { int dummy; };
struct nss_csum_diag_batch { u32 sample_at; };
static inline void nss_csum_diag_reset(struct nss_csum_diag *d) { (void)d; }
#define NSS_CSUM_DIAG_NEVER_SAMPLE	128
static inline u32 nss_csum_diag_poll_advance(const struct nss_csum_diag *d,
					     int q)
{ (void)d; (void)q; return NSS_CSUM_DIAG_NEVER_SAMPLE; }
static inline void nss_csum_diag_flush(struct nss_csum_diag *d, int q,
				       const struct nss_csum_diag_batch *b)
{ (void)d; (void)q; (void)b; }
static inline void nss_csum_diag_check(struct nss_csum_diag_batch *b,
				       const void *skb, u16 flags)
{ (void)b; (void)skb; (void)flags; }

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
#define ETH_P_IP 0x0800
#define ETH_P_IPV6 0x86dd
#define VLAN_TAG_PRESENT 0x1000
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define IPPROTO_HOPOPTS 0
#define IP_MF 0x2000
#define IP_OFFSET 0x1fff
typedef unsigned int __be32;
typedef unsigned short __sum16;
typedef unsigned short __be16;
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
	u16 res1:4;
	u16 doff:4;
	u16 fin:1;
	u16 syn:1;
	u16 rst:1;
	u16 psh:1;
	u16 ack:1;
	u16 urg:1;
	u16 ece:1;
	u16 cwr:1;
	__be16 window;
	__sum16 check;
	__be16 urg_ptr;
};
static inline bool ip_is_fragment(const struct iphdr *iph)
{
	return (iph->frag_off & htons(IP_MF | IP_OFFSET)) != 0;
}
#define PACKET_HOST 0
#define PACKET_MULTICAST 3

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
	unsigned char head[512];
	unsigned char *data;
	unsigned int len;
	unsigned char cb[64] __attribute__((aligned(8)));
	int ip_summed;
	unsigned int pkt_type;
	u16 protocol;
	unsigned int data_len;
	bool encapsulation;
	u16 vlan_tci;
};
static inline bool skb_is_nonlinear(const struct sk_buff *skb)
{
	return skb->data_len != 0;
}
static inline bool skb_vlan_tag_present(const struct sk_buff *skb)
{
	return (skb->vlan_tci & VLAN_TAG_PRESENT) != 0;
}
#define NSS_SKB_CB(skb) ((struct nss_skb_cb *)(skb)->cb)
#define skb_end_pointer(skb) ((skb)->head + sizeof((skb)->head))
static inline unsigned char *skb_put(struct sk_buff *skb, unsigned int len)
{
	unsigned char *p;

	if (!skb->data)
		skb->data = skb->head;
	p = skb->data + skb->len;
	skb->len += len;
	return p;
}
static inline void skb_reserve(struct sk_buff *skb, int len)
{
	if (!skb->data)
		skb->data = skb->head;
	skb->data += len;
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
static struct net_device test_netdev[NSS_INTERFACE_MAX];

static int gro_calls, snoop_calls, unmap_calls, free_calls, refill_calls;
static int mesh_calls, redir_calls, ext_take_calls, notify_calls;
static int wifili_take;
static int mesh_take, redir_take;
static int lent_claim_ok;
static int queued_at_refill;
static u8 mesh_last_type;
static int napi_complete_calls, enable_irq_calls;
static struct nss_core *watched_core;
static struct nss_csum_obs_snapshot snap_at_complete;
static struct nss_csum_obs_snapshot snap_at_enable;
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
static u16 test_eth_proto = 0; /* htons(ETH_P_IP) when set by a case */
static int gro_last_ip_summed;
static dma_addr_t eth_type_trans(struct sk_buff *skb, struct net_device *dev)
{
	u16 proto = 0;

	(void)dev;
	memcpy(&proto, skb->data + 12, 2);
	skb->data += ETH_HLEN;
	skb->len -= ETH_HLEN;
	skb->pkt_type = PACKET_HOST;
	skb->protocol = test_eth_proto ? test_eth_proto : proto;
	return skb->protocol;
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
	gro_last_ip_summed = skb->ip_summed;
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
	return lent_claim_ok && skb != NULL;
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
	redir_calls++;
	return redir_take;
}
static bool nss_mesh_recv(struct nss_core *core, struct napi_struct *napi,
			  const struct n2h_descriptor *desc,
			  struct sk_buff *skb)
{
	(void)core;
	(void)napi;
	(void)skb;
	mesh_calls++;
	mesh_last_type = desc->buffer_type;
	return mesh_take;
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
	/* Snapshot the custody counter at refill entry: the poll flush must
	 * already have applied this poll's decrements, or the real refill
	 * ceiling check would read a stale buffers_queued. */
	if (core)
		queued_at_refill = atomic_read(&core->buffers_queued);
	return 0;
}
static void nss_ext_take(struct nss_core *core,
			 const struct n2h_descriptor *desc,
			 struct sk_buff *skb)
{
	(void)core;
	(void)desc;
	(void)skb;
	ext_take_calls++;
}
static void nss_notify_recv(struct nss_core *core,
			    const struct n2h_descriptor *desc,
			    struct sk_buff *skb)
{
	(void)core;
	(void)desc;
	(void)skb;
	notify_calls++;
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
		nss_csum_obs_read(&watched_core->csum_obs, &snap_at_complete);
	return true;
}
static inline void enable_irq(int irq)
{
	(void)irq;
	enable_irq_calls++;
	if (watched_core)
		nss_csum_obs_read(&watched_core->csum_obs, &snap_at_enable);
}

#include "nss_csum_generated.h"

static void reset_stubs(void)
{
	gro_calls = snoop_calls = unmap_calls = free_calls = refill_calls = 0;
	mesh_calls = redir_calls = ext_take_calls = notify_calls = 0;
	wifili_take = 0;
	mesh_take = redir_take = 0;
	lent_claim_ok = 1;
	queued_at_refill = -1;
	mesh_last_type = 0;
	napi_complete_calls = enable_irq_calls = 0;
	watched_core = NULL;
	test_eth_proto = 0;
	gro_last_ip_summed = CHECKSUM_NONE;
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

static struct n2h_descriptor *put_desc(struct nss_core *core, int qid,
				       u32 pos, u16 flags, u8 type)
{
	struct n2h_descriptor *desc;
	struct sk_buff *skb;
	u32 idx = (core->n2h[qid].hlos_index + pos) & (NSS_RING_ENTRIES - 1);

	desc = &core->n2h[qid].desc[idx];
	skb = &test_skb[qid - 1][idx];
	memset(desc, 0, sizeof(*desc));
	memset(skb, 0, sizeof(*skb));
	skb->ip_summed = CHECKSUM_NONE;
	desc->interface_num = 3;
	desc->buffer = 0x1000 + idx + qid * 0x100;
	desc->buffer_len = NSS_EMPTY_BUFFER_ALLOC;
	desc->payload_len = 64;
	desc->payload_offs = 0;
	desc->bit_flags = flags;
	desc->buffer_type = type;
	desc->opaque = (uintptr_t)skb;
	NSS_SKB_CB(skb)->dma = desc->buffer;
	NSS_SKB_CB(skb)->slot = idx;
	NSS_SKB_CB(skb)->tx = false;
	return desc;
}

static void publish_count(struct nss_core *core, int qid, u32 count)
{
	core->if_map->n2h_nss_index[qid] =
		(core->n2h[qid].hlos_index + count) & (NSS_RING_ENTRIES - 1);
}

static int poll_data(struct nss_core *core, unsigned int q, int budget,
		     int cause)
{
	struct nss_irq_ctx ctx;

	memset(&ctx, 0, sizeof(ctx));
	ctx.core = core;
	ctx.cause = cause;
	ctx.irq = 100 + cause;
	return nss_poll_n2h(&ctx.napi, budget);
}

static void read_obs(struct nss_core *core, struct nss_csum_obs_snapshot *snap)
{
	nss_csum_obs_read(&core->csum_obs, snap);
}

static void case_direct_data_recv(void)
{
	struct nss_core core;
	struct nss_csum_obs_batch batch;
	struct n2h_descriptor desc;
	struct sk_buff skb;
	unsigned int c;

	init_core(&core);
	memset(&batch, 0, sizeof(batch));
	memset(&desc, 0, sizeof(desc));
	memset(&skb, 0, sizeof(skb));
	desc.interface_num = 3;
	desc.buffer = 0x1000;
	desc.buffer_len = NSS_EMPTY_BUFFER_ALLOC;
	desc.payload_len = 64;
	desc.payload_offs = 0;
	desc.buffer_type = NSS_N2H_BUFFER_PACKET;
	desc.opaque = (uintptr_t)&skb;
	NSS_SKB_CB(&skb)->dma = desc.buffer;

	/* Non-data types never count and never reach GRO. */
	for (u8 type = 0; type < 16; type++) {
		if (type == NSS_N2H_BUFFER_PACKET)
			continue;
		desc.buffer_type = type;
		desc.bit_flags = 0x0003;
		skb.ip_summed = CHECKSUM_NONE;
		if (nss_data_recv(&core, NULL, &desc, &skb, &batch, NULL, 0))
			fail("non-data", "non-data buffer accepted");
	}
	expect_int("non-data", "gro calls", gro_calls, 0);
	for (c = 0; c < NSS_CSUM_OBS_CLASSES; c++)
		expect_int("non-data", "batch counts", batch.count[c], 0);

	/* Rejected packet descriptors do not count. */
	desc.buffer_type = NSS_N2H_BUFFER_PACKET;
	desc.interface_num = NSS_INTERFACE_MAX;
	if (nss_data_recv(&core, NULL, &desc, &skb, &batch, NULL, 0))
		fail("reject-if", "out-of-range interface accepted");
	desc.interface_num = 3;
	core.iface[3] = NULL;
	if (nss_data_recv(&core, NULL, &desc, &skb, &batch, NULL, 0))
		fail("reject-if", "NULL interface accepted");
	core.iface[3] = &test_netdev[3];
	desc.payload_offs = NSS_EMPTY_BUFFER_ALLOC - 32;
	desc.payload_len = 64;
	if (nss_data_recv(&core, NULL, &desc, &skb, &batch, NULL, 0))
		fail("reject-end", "end bound not enforced");
	desc.payload_offs = 0;
	desc.payload_len = ETH_HLEN - 1;
	if (nss_data_recv(&core, NULL, &desc, &skb, &batch, NULL, 0))
		fail("reject-len", "short frame accepted");
	expect_int("reject", "gro calls", gro_calls, 0);

	/* A consumed wifili frame does not reach GRO, so it is not counted. */
	desc.payload_len = 64;
	wifili_take = 1;
	if (!nss_data_recv(&core, NULL, &desc, &skb, &batch, NULL, 0))
		fail("wifili", "wifili return lost");
	expect_int("wifili", "gro calls", gro_calls, 0);
	for (c = 0; c < NSS_CSUM_OBS_CLASSES; c++)
		expect_int("wifili", "batch counts", batch.count[c], 0);
	wifili_take = 0;

	/* Valid data at GRO: 0/1/2/3 plus unknown high/segment bits. */
	{
		static const u16 flags[] = {
			0x0000, 0x0001, 0x0002, 0x0003,
			0x8000, 0x8001, 0x4002, 0x4003, 0x000c,
		};
		static const unsigned int cls[] = { 0, 1, 2, 3, 0, 1, 2, 3, 0 };
		unsigned int want[4] = { 0, 0, 0, 0 };

		for (c = 0; c < sizeof(flags) / sizeof(flags[0]); c++) {
			int before = gro_calls;

			/* Zeroed head: ihl 0, so even a flagged frame
			 * fails the hardened header checks closed. */
			skb.data = skb.head;
			skb.len = 0;
			desc.bit_flags = flags[c];
			skb.ip_summed = c == 6 ? CHECKSUM_COMPLETE :
						 CHECKSUM_NONE;
			if (!nss_data_recv(&core, NULL, &desc, &skb,
					   &batch, NULL, 0))
				fail("valid", "valid descriptor rejected");
			expect_int("valid", "gro increment",
				   gro_calls - before, 1);
			expect_int("valid", "ip_summed guarded",
				   skb.ip_summed,
				   c == 6 ? CHECKSUM_COMPLETE :
					    CHECKSUM_NONE);
			expect_int("valid", "gro saw ip_summed",
				   gro_last_ip_summed, skb.ip_summed);
			want[cls[c]]++;
		}
		for (c = 0; c < NSS_CSUM_OBS_CLASSES; c++)
			expect_int("valid", "batch class", batch.count[c],
				   want[c]);
	}

	/* obsq < 0 (non-data N2H queue) is not counted. */
	memset(&batch, 0, sizeof(batch));
	skb.data = skb.head;
	skb.len = 0;
	if (!nss_data_recv(&core, NULL, &desc, &skb, &batch, NULL, -1))
		fail("no-queue", "packet rejected only for queue scope");
	expect_int("no-queue", "batch total", batch.count[0] +
		   batch.count[1] + batch.count[2] + batch.count[3], 0);

	/* A NULL accumulator is tolerated by the observer hook. */
	skb.data = skb.head;
	skb.len = 0;
	if (!nss_data_recv(&core, NULL, &desc, &skb, NULL, NULL, 0))
		fail("null-batch", "NULL batch rejected packet");
}

static void case_poll_queue_wiring(void)
{
	struct nss_core core;
	struct nss_csum_obs_snapshot snap;
	unsigned int q, c;
	static const u16 one_flag[4] = { 0x0000, 0x0001, 0x0002, 0x0003 };

	for (q = 0; q < NSS_CSUM_OBS_QUEUES; q++) {
		int rc;

		init_core(&core);
		put_desc(&core, q + 1, 0, one_flag[q], NSS_N2H_BUFFER_PACKET);
		publish_count(&core, q + 1, 1);
		rc = poll_data(&core, q, 64, NSS_CAUSE_DATA_QUEUE_0 + q);
		expect_int("queue-wiring", "poll return", rc, 1);
		expect_int("queue-wiring", "gro calls", gro_calls, 1);
		read_obs(&core, &snap);
		expect_int("queue-wiring", "total", snap.total, 1);
		for (c = 0; c < NSS_CSUM_OBS_CLASSES; c++)
			expect_int("queue-wiring", "class",
				   snap.q[q][c], c == q ? 1 : 0);
		expect_int("queue-wiring", "ring index",
			   core.n2h[q + 1].hlos_index, 1);
		expect_int("queue-wiring", "map index",
			   core.if_map->n2h_hlos_index[q + 1], 1);
	}
}

static void case_poll_batch_non_data_unknown(void)
{
	struct nss_core core;
	struct nss_csum_obs_snapshot snap;
	static const u16 flags[12] = {
		0x0000, 0x0001, 0x0002, 0x0003,
		0x0002, 0x0003, 0x0002, 0x0003,
		0x8000, 0x8001, 0x4002, 0x4003,
	};
	static const u8 types[12] = {
		3, 3, 3, 3,
		6, 1, 10, 13,
		3, 3, 3, 3,
	};
	unsigned int c;
	int rc;

	init_core(&core);
	for (c = 0; c < 12; c++)
		put_desc(&core, 1, c, flags[c], types[c]);
	/* Mark the first four unknown-bit cases to preserve checksum too. */
	test_skb[0][8].ip_summed = CHECKSUM_NONE;
	test_skb[0][9].ip_summed = CHECKSUM_COMPLETE;
	publish_count(&core, 1, 12);
	watch_core(&core);
	rc = poll_data(&core, 0, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("batch-poll", "poll return", rc, 12);
	expect_int("batch-poll", "napi_complete calls", napi_complete_calls, 1);
	expect_int("batch-poll", "enable_irq calls", enable_irq_calls, 1);
	expect_int("order-complete", "total flushed before complete",
		   snap_at_complete.total, 8);
	expect_int("order-complete", "none flushed before complete",
		   snap_at_complete.q[0][0], 2);
	expect_int("order-complete", "hdr flushed before complete",
		   snap_at_complete.q[0][1], 2);
	expect_int("order-complete", "l4 flushed before complete",
		   snap_at_complete.q[0][2], 2);
	expect_int("order-complete", "both flushed before complete",
		   snap_at_complete.q[0][3], 2);
	expect_int("order-enable", "total flushed before enable",
		   snap_at_enable.total, 8);
	expect_int("order-enable", "both flushed before enable",
		   snap_at_enable.q[0][3], 2);
	expect_int("batch-poll", "gro calls", gro_calls, 8);
	expect_int("batch-poll", "free calls", free_calls, 4);
	expect_int("batch-poll", "unmap calls", unmap_calls, 12);
	expect_int("batch-poll", "ip_summed preserved",
		   test_skb[0][9].ip_summed, CHECKSUM_COMPLETE);
	read_obs(&core, &snap);
	expect_int("batch-poll", "total", snap.total, 8);
	expect_int("batch-poll", "none", snap.q[0][0], 2);
	expect_int("batch-poll", "hdr_only", snap.q[0][1], 2);
	expect_int("batch-poll", "l4_only", snap.q[0][2], 2);
	expect_int("batch-poll", "both", snap.q[0][3], 2);
	expect_int("batch-poll", "other queue", snap.q[1][0] +
		   snap.q[1][1] + snap.q[1][2] + snap.q[1][3], 0);

	/* Reset lifecycle clears all queues before the next poll epoch. */
	nss_csum_obs_reset(&core.csum_obs);
	read_obs(&core, &snap);
	expect_int("reset", "total after reset", snap.total, 0);
	memset(test_desc, 0, sizeof(test_desc));
	memset(test_skb, 0, sizeof(test_skb));
	core.n2h[1].hlos_index = 0;
	core.if_map->n2h_hlos_index[1] = 0;
	put_desc(&core, 1, 0, 0x0002, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 1, 1);
	gro_calls = 0;
	rc = poll_data(&core, 0, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("post-reset", "poll return", rc, 1);
	read_obs(&core, &snap);
	expect_int("post-reset", "total", snap.total, 1);
	expect_int("post-reset", "l4_only", snap.q[0][2], 1);
}

static void case_poll_budget_and_wifili(void)
{
	struct nss_core core;
	struct nss_csum_obs_snapshot snap;
	static const u16 flags[4] = { 0x0000, 0x0001, 0x0002, 0x0003 };
	unsigned int c;
	int rc;

	init_core(&core);
	for (c = 0; c < 4; c++)
		put_desc(&core, 2, c, flags[c], NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 2, 4);
	watch_core(&core);
	rc = poll_data(&core, 1, 2, NSS_CAUSE_DATA_QUEUE_1);
	expect_int("budget", "first poll return", rc, 2);
	expect_int("budget", "first gro", gro_calls, 2);
	expect_int("budget", "exhausted no complete", napi_complete_calls, 0);
	expect_int("budget", "exhausted no enable", enable_irq_calls, 0);
	read_obs(&core, &snap);
	expect_int("budget", "first none", snap.q[1][0], 1);
	expect_int("budget", "first hdr", snap.q[1][1], 1);
	expect_int("budget", "first l4", snap.q[1][2], 0);
	expect_int("budget", "first both", snap.q[1][3], 0);
	watch_core(&core);
	rc = poll_data(&core, 1, 64, NSS_CAUSE_DATA_QUEUE_1);
	expect_int("budget", "second poll return", rc, 2);
	expect_int("budget", "total gro", gro_calls, 4);
	expect_int("budget", "second complete calls", napi_complete_calls, 1);
	expect_int("budget", "second enable calls", enable_irq_calls, 1);
	expect_int("budget", "flushed before complete", snap_at_complete.total, 4);
	expect_int("budget", "flushed before enable", snap_at_enable.total, 4);
	expect_int("budget", "l4 before complete", snap_at_complete.q[1][2], 1);
	expect_int("budget", "both before enable", snap_at_enable.q[1][3], 1);
	read_obs(&core, &snap);
	expect_int("budget", "second total", snap.total, 4);
	expect_int("budget", "second l4", snap.q[1][2], 1);
	expect_int("budget", "second both", snap.q[1][3], 1);

	/* wifili-consumed data descriptor must not count nor reach GRO. */
	init_core(&core);
	put_desc(&core, 3, 0, 0x0003, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 3, 1);
	wifili_take = 1;
	rc = poll_data(&core, 2, 64, NSS_CAUSE_DATA_QUEUE_2);
	expect_int("wifili-poll", "poll return", rc, 1);
	expect_int("wifili-poll", "gro calls", gro_calls, 0);
	read_obs(&core, &snap);
	expect_int("wifili-poll", "total", snap.total, 0);

	/* Empty-buffer queue cause is outside the four data queues. */
	init_core(&core);
	core.n2h[0].desc = test_desc[0];
	put_desc(&core, 1, 0, 0x0002, NSS_N2H_BUFFER_PACKET);
	core.n2h[0].desc[0] = core.n2h[1].desc[0];
	core.n2h[0].hlos_index = 0;
	core.if_map->n2h_nss_index[0] = 1;
	rc = poll_data(&core, 0, 64, NSS_CAUSE_EMPTY_BUFFER_QUEUE);
	expect_int("empty-queue", "poll return", rc, 1);
	expect_int("empty-queue", "gro calls", gro_calls, 1);
	read_obs(&core, &snap);
	expect_int("empty-queue", "not counted", snap.total, 0);
}

static void case_poll_mesh_gate(void)
{
	struct nss_core core;
	struct nss_csum_obs_snapshot snap;
	int rc;

	/* A regular PACKET must not enter the mesh hook; it still reaches
	 * GRO through nss_data_recv() and keeps its observer count.
	 */
	init_core(&core);
	put_desc(&core, 1, 0, 0x0003, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 1, 1);
	rc = poll_data(&core, 0, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("mesh-gate", "packet poll return", rc, 1);
	expect_int("mesh-gate", "packet mesh calls", mesh_calls, 0);
	expect_int("mesh-gate", "packet gro calls", gro_calls, 1);
	expect_int("mesh-gate", "packet unmap calls", unmap_calls, 1);
	expect_int("mesh-gate", "packet free calls", free_calls, 0);
	read_obs(&core, &snap);
	expect_int("mesh-gate", "packet total", snap.total, 1);
	expect_int("mesh-gate", "packet both", snap.q[0][3], 1);

	/* A PACKET_EXT frame taken by mesh is handed over once and finishes
	 * the slot without GRO, notify, ext_take, unmap or free.
	 */
	init_core(&core);
	put_desc(&core, 1, 0, 0x0002, NSS_N2H_BUFFER_PACKET_EXT);
	publish_count(&core, 1, 1);
	mesh_take = 1;
	rc = poll_data(&core, 0, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("mesh-gate", "ext poll return", rc, 1);
	expect_int("mesh-gate", "ext redir calls", redir_calls, 1);
	expect_int("mesh-gate", "ext mesh calls", mesh_calls, 1);
	expect_int("mesh-gate", "ext mesh type", mesh_last_type,
		   NSS_N2H_BUFFER_PACKET_EXT);
	expect_int("mesh-gate", "ext gro calls", gro_calls, 0);
	expect_int("mesh-gate", "ext snoop calls", snoop_calls, 0);
	expect_int("mesh-gate", "ext unmap calls", unmap_calls, 0);
	expect_int("mesh-gate", "ext free calls", free_calls, 0);
	expect_int("mesh-gate", "ext ext_take calls", ext_take_calls, 0);
	expect_int("mesh-gate", "ext notify calls", notify_calls, 0);
	read_obs(&core, &snap);
	expect_int("mesh-gate", "ext total", snap.total, 0);

	/* Redirect claims a matching PACKET before mesh is consulted. */
	init_core(&core);
	put_desc(&core, 1, 0, 0x0002, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 1, 1);
	redir_take = 1;
	rc = poll_data(&core, 0, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("mesh-gate", "redir poll return", rc, 1);
	expect_int("mesh-gate", "redir redir calls", redir_calls, 1);
	expect_int("mesh-gate", "redir mesh calls", mesh_calls, 0);
	expect_int("mesh-gate", "redir gro calls", gro_calls, 0);
	expect_int("mesh-gate", "redir free calls", free_calls, 0);
}

enum guard_kind {
	G_V4TCP, G_V4UDP, G_V4FRAG, G_V4IHL6, G_V4LENMIS,
	G_V6TCP, G_V6UDP, G_V6EXT, G_V6FRAG, G_V6LENMIS,
};

/* Build eth+IP+L4 bytes into the zeroed head; payload_len is the full
 * frame length in desc. TCP bodies carry doff=5 like the diag fixtures.
 */
static void guard_fill(struct sk_buff *skb, int kind, unsigned int payload_len)
{
	unsigned char *ip = skb->head + ETH_HLEN;
	unsigned int iplen = payload_len - ETH_HLEN;

	if (kind >= G_V6TCP) {
		u16 plen = (u16)(iplen - 40);

		skb->head[12] = 0x86;
		skb->head[13] = 0xdd;
		ip[0] = 0x60;
		if (kind == G_V6LENMIS)
			plen++;
		ip[4] = (u8)(plen >> 8);
		ip[5] = (u8)plen;
		ip[6] = kind == G_V6EXT ? IPPROTO_HOPOPTS :
			kind == G_V6UDP ? IPPROTO_UDP :
			kind == G_V6FRAG ? 44 : IPPROTO_TCP;
		ip[40 + 12] = 0x50;
	} else {
		u16 tot = (u16)iplen;

		skb->head[12] = 0x08;
		skb->head[13] = 0x00;
		ip[0] = kind == G_V4IHL6 ? 0x46 : 0x45;
		if (kind == G_V4LENMIS)
			tot++;
		ip[2] = (u8)(tot >> 8);
		ip[3] = (u8)tot;
		if (kind == G_V4FRAG)
			ip[6] = 0x20; /* MF */
		ip[9] = kind == G_V4UDP ? IPPROTO_UDP : IPPROTO_TCP;
		ip[20 + 12] = 0x50;
	}
}

static void case_csum_unnecessary_guards(void)
{
	struct nss_core core;
	struct n2h_descriptor desc;
	struct sk_buff skb;

	init_core(&core);
	memset(&desc, 0, sizeof(desc));
	desc.interface_num = 3;
	desc.buffer = 0x1000;
	desc.buffer_len = NSS_EMPTY_BUFFER_ALLOC;
	desc.payload_len = 128;
	desc.payload_offs = 0;
	desc.buffer_type = NSS_N2H_BUFFER_PACKET;
	desc.opaque = (uintptr_t)&skb;
	NSS_SKB_CB(&skb)->dma = desc.buffer;

#define GUARD_CASE(name, flags_, proto_, kind_, summed_, nonlinear_, vlan_, encap_, want_) do { \
		memset(&skb, 0, sizeof(skb)); \
		desc.bit_flags = (flags_); \
		test_eth_proto = (proto_); \
		guard_fill(&skb, (kind_), desc.payload_len); \
		skb.ip_summed = (summed_); \
		skb.data_len = (nonlinear_) ? 1 : 0; \
		skb.vlan_tci = (vlan_) ? VLAN_TAG_PRESENT : 0; \
		skb.encapsulation = (encap_); \
		gro_last_ip_summed = -1; \
		if (!nss_data_recv(&core, NULL, &desc, &skb, NULL, NULL, 0)) \
			fail(name, "packet rejected"); \
		expect_int(name, "ip_summed", skb.ip_summed, (want_)); \
		expect_int(name, "gro ip_summed", gro_last_ip_summed, (want_)); \
	} while (0)

	GUARD_CASE("csum-set-v4tcp", 0x0002, 0, G_V4TCP,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_UNNECESSARY);
	GUARD_CASE("csum-set-v6tcp", 0x0003, 0, G_V6TCP,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_UNNECESSARY);
	GUARD_CASE("csum-clear-v4tcp", 0x0001, 0, G_V4TCP,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-v4udp", 0x0002, 0, G_V4UDP,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-v6udp", 0x0002, 0, G_V6UDP,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-v4frag", 0x0002, 0, G_V4FRAG,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-v4ihl6", 0x0002, 0, G_V4IHL6,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-v6ext", 0x0002, 0, G_V6EXT,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-v6frag", 0x0002, 0, G_V6FRAG,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-v4lenmis", 0x0002, 0, G_V4LENMIS,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-v6lenmis", 0x0002, 0, G_V6LENMIS,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-nonip", 0x0002, htons(0x0806), G_V4TCP,
		   CHECKSUM_NONE, 0, 0, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-complete", 0x0002, 0, G_V4TCP,
		   CHECKSUM_COMPLETE, 0, 0, 0, CHECKSUM_COMPLETE);
	GUARD_CASE("csum-set-nonlinear", 0x0002, 0, G_V4TCP,
		   CHECKSUM_NONE, 1, 0, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-vlan", 0x0002, 0, G_V4TCP,
		   CHECKSUM_NONE, 0, 1, 0, CHECKSUM_NONE);
	GUARD_CASE("csum-set-encap", 0x0002, 0, G_V4TCP,
		   CHECKSUM_NONE, 0, 0, 1, CHECKSUM_NONE);
#undef GUARD_CASE
	test_eth_proto = 0;
}

/*
 * RX accounting equivalence for the per-poll batch in nss_poll_n2h():
 * rx_type/rx_iface totals and buffers_queued decrements after each poll
 * must match the old per-descriptor updates on every path, and the
 * decrements must be visible before the trailing refill (snapshot at
 * refill entry), including budget-exhausted polls. init_core() seeds
 * buffers_queued at 10000.
 */
static void case_poll_rx_accounting(void)
{
	struct nss_core core;
	struct nss_csum_obs_snapshot snap;
	int rc;
	u64 iface_total;
	unsigned int i;

	/* Mixed poll: data x3, mesh-taken EXT, TX return, STATUS
	 * fall-through, desync, out-of-range-interface desync.
	 * Old-code expectations: rx_type[3]=6 (pos 0,1,2,4,6,7),
	 * rx_type[5]=1 (EXT 13&7), rx_type[6]=1; rx_iface[3]=5
	 * (0,1,4,5,6), rx_iface[7]=2 (2,3), pos7 iface 300 skipped;
	 * queued_dec=5 (0,1,2,3,5) -> 9995.
	 */
	init_core(&core);
	put_desc(&core, 1, 0, 0x0003, NSS_N2H_BUFFER_PACKET);
	put_desc(&core, 1, 1, 0x0003, NSS_N2H_BUFFER_PACKET);
	put_desc(&core, 1, 2, 0x0003, NSS_N2H_BUFFER_PACKET);
	core.n2h[1].desc[2].interface_num = 7;
	put_desc(&core, 1, 3, 0x0002, NSS_N2H_BUFFER_PACKET_EXT);
	core.n2h[1].desc[3].interface_num = 7;
	put_desc(&core, 1, 4, 0x0000, NSS_N2H_BUFFER_PACKET);
	NSS_SKB_CB(&test_skb[0][4])->tx = true;
	put_desc(&core, 1, 5, 0x0000, NSS_N2H_BUFFER_STATUS);
	put_desc(&core, 1, 6, 0x0000, NSS_N2H_BUFFER_PACKET);
	NSS_SKB_CB(&test_skb[0][6])->dma ^= 0x9999;
	put_desc(&core, 1, 7, 0x0000, NSS_N2H_BUFFER_PACKET);
	core.n2h[1].desc[7].interface_num = 300;
	NSS_SKB_CB(&test_skb[0][7])->dma ^= 0x9999;
	publish_count(&core, 1, 8);
	mesh_take = 1;
	rc = poll_data(&core, 0, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("rx-acct-mixed", "poll return", rc, 8);
	expect_int("rx-acct-mixed", "type3", core.rx_type[3], 6);
	expect_int("rx-acct-mixed", "type5(ext)", core.rx_type[5], 1);
	expect_int("rx-acct-mixed", "type6", core.rx_type[6], 1);
	iface_total = 0;
	for (i = 0; i < NSS_INTERFACE_MAX; i++)
		iface_total += core.rx_iface[i];
	expect_int("rx-acct-mixed", "iface total", iface_total, 7);
	expect_int("rx-acct-mixed", "iface3", core.rx_iface[3], 5);
	expect_int("rx-acct-mixed", "iface7", core.rx_iface[7], 2);
	expect_int("rx-acct-mixed", "queued after poll",
		   atomic_read(&core.buffers_queued), 9995);
	expect_int("rx-acct-mixed", "queued at refill (flush-before-refill)",
		   queued_at_refill, 9995);
	expect_int("rx-acct-mixed", "refill calls", refill_calls, 1);
	expect_int("rx-acct-mixed", "tx_done", atomic64_read(&core.tx_done), 1);
	expect_int("rx-acct-mixed", "rx_desync",
		   atomic64_read(&core.rx_desync), 2);
	expect_int("rx-acct-mixed", "tx_dup", core.tx_dup, 0);
	expect_int("rx-acct-mixed", "gro", gro_calls, 3);
	expect_int("rx-acct-mixed", "mesh", mesh_calls, 1);
	expect_int("rx-acct-mixed", "free(tx+fallthrough)", free_calls, 2);
	expect_int("rx-acct-mixed", "unmap", unmap_calls, 5);

	/* Redirect still decrements: dec precedes the redir dispatch. */
	init_core(&core);
	put_desc(&core, 1, 0, 0x0001, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 1, 1);
	redir_take = 1;
	rc = poll_data(&core, 0, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("rx-acct-redir", "poll return", rc, 1);
	expect_int("rx-acct-redir", "queued", atomic_read(&core.buffers_queued),
		   9999);
	expect_int("rx-acct-redir", "queued at refill", queued_at_refill, 9999);
	expect_int("rx-acct-redir", "type3", core.rx_type[3], 1);
	expect_int("rx-acct-redir", "iface3", core.rx_iface[3], 1);
	expect_int("rx-acct-redir", "gro", gro_calls, 0);

	/* Claim failure: type/iface counted (top of loop), no decrement. */
	init_core(&core);
	put_desc(&core, 1, 0, 0x0000, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 1, 1);
	lent_claim_ok = 0;
	rc = poll_data(&core, 0, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("rx-acct-claimfail", "poll return", rc, 1);
	expect_int("rx-acct-claimfail", "queued unchanged",
		   atomic_read(&core.buffers_queued), 10000);
	expect_int("rx-acct-claimfail", "queued at refill", queued_at_refill,
		   10000);
	expect_int("rx-acct-claimfail", "type3", core.rx_type[3], 1);
	expect_int("rx-acct-claimfail", "iface3", core.rx_iface[3], 1);
	expect_int("rx-acct-claimfail", "rx_desync",
		   atomic64_read(&core.rx_desync), 1);

	/* Budget-exhausted poll flushes before its refill too, and totals
	 * accumulate identically across polls.
	 */
	init_core(&core);
	for (i = 0; i < 4; i++)
		put_desc(&core, 1, i, 0x0003, NSS_N2H_BUFFER_PACKET);
	publish_count(&core, 1, 4);
	rc = poll_data(&core, 0, 2, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("rx-acct-budget", "first return", rc, 2);
	expect_int("rx-acct-budget", "queued after first",
		   atomic_read(&core.buffers_queued), 9998);
	expect_int("rx-acct-budget", "queued at first refill",
		   queued_at_refill, 9998);
	expect_int("rx-acct-budget", "iface3 after first", core.rx_iface[3], 2);
	rc = poll_data(&core, 0, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("rx-acct-budget", "second return", rc, 2);
	expect_int("rx-acct-budget", "queued after second",
		   atomic_read(&core.buffers_queued), 9996);
	expect_int("rx-acct-budget", "type3 total", core.rx_type[3], 4);
	expect_int("rx-acct-budget", "iface3 total", core.rx_iface[3], 4);

	/* Empty-buffer queue: csum excluded, RX accounting still applies. */
	init_core(&core);
	core.n2h[0].desc = test_desc[0];
	put_desc(&core, 1, 0, 0x0002, NSS_N2H_BUFFER_PACKET);
	core.n2h[0].desc[0] = core.n2h[1].desc[0];
	core.n2h[0].hlos_index = 0;
	core.if_map->n2h_nss_index[0] = 1;
	rc = poll_data(&core, 0, 64, NSS_CAUSE_EMPTY_BUFFER_QUEUE);
	expect_int("rx-acct-emptyq", "poll return", rc, 1);
	expect_int("rx-acct-emptyq", "queued",
		   atomic_read(&core.buffers_queued), 9999);
	expect_int("rx-acct-emptyq", "queued at refill", queued_at_refill, 9999);
	expect_int("rx-acct-emptyq", "type3", core.rx_type[3], 1);
	expect_int("rx-acct-emptyq", "iface3", core.rx_iface[3], 1);
	read_obs(&core, &snap);
	expect_int("rx-acct-emptyq", "csum still excluded", snap.total, 0);

	/* Zero-descriptor poll: nothing flushed, refill sees seed value. */
	init_core(&core);
	publish_count(&core, 1, 0);
	rc = poll_data(&core, 0, 64, NSS_CAUSE_DATA_QUEUE_0);
	expect_int("rx-acct-zero", "poll return", rc, 0);
	expect_int("rx-acct-zero", "queued", atomic_read(&core.buffers_queued),
		   10000);
	expect_int("rx-acct-zero", "queued at refill", queued_at_refill, 10000);
	expect_int("rx-acct-zero", "type3", core.rx_type[3], 0);
	expect_int("rx-acct-zero", "iface3", core.rx_iface[3], 0);
}

int main(void)
{
	case_direct_data_recv();
	case_csum_unnecessary_guards();
	case_poll_queue_wiring();
	case_poll_batch_non_data_unknown();
	case_poll_budget_and_wifili();
	case_poll_mesh_gate();
	case_poll_rx_accounting();

	if (failures) {
		fprintf(stderr, "NSS-CSUM-OBS HARNESS FAILED: %d failure(s)\n",
			failures);
		return 1;
	}
	printf("NSS-CSUM-OBS HARNESS OK: real nss_data_recv/nss_poll_n2h, flags 0/1/2/3 + unknown, non-data/empty queue excluded, wifili no-GRO excluded, all 4 queues wired, budget batches, flush seen before napi_complete and enable_irq, exhausted budget flushed without rearm, guarded CHECKSUM_UNNECESSARY on L4-valid IP only, ip_summed preserved, reset, rx accounting equivalence (data/mesh/redir/tx/desync/claim-fail/empty-q/zero, flush-before-refill)\n");
	return 0;
}
