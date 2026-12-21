/* Offline harness: compiles the real nss_refill()/nss_poll_sos() and the real
 * nss_poll_n2h() refill call extracted from nss_ring.c, with safe kernel stubs.
 * Not the helper-only unit test.
 */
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
static inline void atomic64_set(atomic64_t *v, long long i)
{
	__atomic_store_n(&v->counter, i, __ATOMIC_RELAXED);
}
static inline void atomic64_inc(atomic64_t *v)
{
	__atomic_fetch_add(&v->counter, 1, __ATOMIC_RELAXED);
}
static inline void atomic64_add(long long i, atomic64_t *v)
{
	__atomic_fetch_add(&v->counter, i, __ATOMIC_RELAXED);
}
#ifndef __aligned
#define __aligned(x) __attribute__((aligned(x)))
#endif
#define smp_wmb() do { } while (0)
#define smp_rmb() do { } while (0)
typedef struct { int v; } atomic_t;
static inline int atomic_read(const atomic_t *a) { return a->v; }
static inline void atomic_add(int i, atomic_t *a) { a->v += i; }
static inline void atomic_set(atomic_t *a, int v) { a->v = v; }

#ifndef READ_ONCE
#define READ_ONCE(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
#endif
#ifndef WRITE_ONCE
#define WRITE_ONCE(x, v) do { \
	__atomic_store_n(&(x), (v), __ATOMIC_RELAXED); \
} while (0)
#endif
#include "nss_diag.h"
#include "nss_csum_obs.h"

struct nss_csum_diag { int dummy; };
static int csum_diag_reset_calls;
static inline void nss_csum_diag_reset(struct nss_csum_diag *d)
{
	(void)d;
	csum_diag_reset_calls++;
}

#define NSS_RING_ENTRIES 128
#define NSS_RING_USABLE_ENTRIES (NSS_RING_ENTRIES - 1)
#define NSS_RING_STRIDE_ENTRIES (NSS_RING_ENTRIES + 2)
#define NSS_H2N_RING_SLOTS 16
#define NSS_H2N_RINGS 11
#define NSS_H2N_RING_EMPTY_BUF 0
#define NSS_H2N_BUFFER_EMPTY 0
#define NET_SKB_PAD 64
#define NSS_EMPTY_BUFFER_SIZE 1984
#define NSS_EMPTY_BUFFER_ALLOC (NSS_EMPTY_BUFFER_SIZE + NET_SKB_PAD)
#define NSS_H2N_INTR_EMPTY_BUF 0
#define GFP_ATOMIC 0
#define DMA_FROM_DEVICE 0

#define NSS_CAUSE_EMPTY_BUFFER_SOS 0
#define NSS_CAUSE_EMPTY_BUFFER_QUEUE 1
#define NSS_CAUSE_TX_UNBLOCKED 2
#define NSS_CAUSE_DATA_QUEUE_0 3
#define NSS_CAUSE_DATA_QUEUE_1 4
#define NSS_CAUSE_DATA_QUEUE_2 5
#define NSS_CAUSE_DATA_QUEUE_3 6
#define NSS_CAUSE_COREDUMP_COMPLETE 7
#define NSS_CAUSE_PAGED_EMPTY_BUFFER_SOS 8
#define NSS_CAUSE_PROFILE_DMA 9
#define NSS_CAUSE_MAX 10
#define NSS_NAPI_WEIGHT 64
#define IRQ_HANDLED 1
#define IRQF_NO_AUTOEN 0UL
#define NUMA_NO_NODE (-1)
typedef int irqreturn_t;
struct platform_device { int dummy; };
#define to_platform_device(x) ((struct platform_device *)(x))

/* One fake ring lock, same role as core->h2n[0].lock in the real driver. */
struct fake_spinlock { int v; };
static _Thread_local struct fake_spinlock *tls_held_lock;
static int lockdep_assert_calls, lockdep_assert_missing;
static inline void fake_spin_lock(struct fake_spinlock *l)
{
	while (__atomic_exchange_n(&l->v, 1, __ATOMIC_ACQUIRE)) {
		while (__atomic_load_n(&l->v, __ATOMIC_RELAXED))
			;
	}
	tls_held_lock = l;
}
static inline void fake_spin_unlock(struct fake_spinlock *l)
{
	tls_held_lock = NULL;
	__atomic_store_n(&l->v, 0, __ATOMIC_RELEASE);
}
static inline void harness_lockdep_assert_held(const struct fake_spinlock *l)
{
	lockdep_assert_calls++;
	if (tls_held_lock != l) {
		lockdep_assert_missing++;
		fprintf(stderr,
			"HARNESS FAIL [lockdep]: nss_refill ring lock not held\n");
		fflush(stderr);
		abort();
	}
}
#define lockdep_assert_held(lock) harness_lockdep_assert_held(lock)

struct h2n_descriptor {
	u32 interface_num;
	u32 buffer;
	u32 qos_tag;
	u16 buffer_len;
	u16 payload_len;
	u16 mss;
	u16 payload_offs;
	u16 bit_flags;
	u8 buffer_type;
	u8 reserved;
	u64 opaque;
};
struct nss_if_mem_map {
	u32 h2n_hlos_index[NSS_H2N_RING_SLOTS];
	u32 h2n_nss_index[NSS_H2N_RING_SLOTS];
};
struct nss_h2n_ring {
	struct h2n_descriptor *desc;
	struct fake_spinlock lock;
	u32 hlos_index;
};
struct nss_skb_cb {
	dma_addr_t dma;
	bool tx;
	bool bidir;
	u32 slot;
};
struct sk_buff {
	unsigned char head[64];
	unsigned char cb[64];
};
#define NSS_SKB_CB(skb) ((struct nss_skb_cb *)(skb)->cb)

struct nss_core;
struct napi_struct { int dummy; };
struct nss_irq_ctx {
	struct nss_core *core;
	struct napi_struct napi;
	int irq;
	int cause;
	bool napi_added;
};
struct nss_core {
	struct nss_diag diag;
	struct nss_csum_obs csum_obs;
	struct nss_csum_diag csum_diag;
	struct nss_h2n_ring h2n[NSS_H2N_RINGS];
	struct nss_if_mem_map *if_map;
	u32 pool_size;
	atomic_t buffers_queued;
	void *dev;
	struct nss_irq_ctx irq[NSS_CAUSE_MAX];
	void *ndev;
	u32 id;
};

static int disable_irq_calls, napi_schedule_calls, request_irq_calls;
static int napi_schedule_irqoff_calls, disable_irq_calls_at_schedule;
static int first_request_seq = -1, first_request_posted = -1;
static int first_request_csum = -1;
static int first_request_diag_reset = -1;
static int netdev_dummy;
static int fail_netdev_dummy;
static int nss_poll_sos(struct napi_struct *napi, int budget);
typedef int (*nss_poll_t)(struct napi_struct *napi, int budget);
static inline void disable_irq_nosync(int irq)
{
	(void)irq;
	disable_irq_calls++;
}
static inline void napi_schedule(struct napi_struct *n)
{
	(void)n;
	napi_schedule_calls++;
}
static inline void napi_schedule_irqoff(struct napi_struct *n)
{
	(void)n;
	disable_irq_calls_at_schedule = disable_irq_calls;
	napi_schedule_irqoff_calls++;
}
static inline const char *dev_name(const void *dev)
{
	(void)dev;
	return "nss";
}
static inline void *alloc_netdev_dummy(int n)
{
	(void)n;
	if (fail_netdev_dummy)
		return NULL;
	return &netdev_dummy;
}
static inline int nss_pool_ceiling(void) { return 8; }
static inline int nss_lent_init(struct nss_core *core, u32 n)
{
	(void)core;
	(void)n;
	return 0;
}
static nss_poll_t nss_poll_fn(int cause)
{
	if (cause == 0 || cause == 1 || (cause >= 3 && cause <= 7))
		return nss_poll_sos;
	return NULL;
}
static inline void nss_rings_stop(struct nss_core *core) { (void)core; }
static inline int platform_get_irq(struct platform_device *pdev, unsigned int i)
{
	(void)pdev;
	return 100 + (int)i;
}
static inline int request_irq(unsigned int irq,
			      irqreturn_t (*handler)(int, void *),
			      unsigned long flags, const char *name, void *data)
{
	struct nss_irq_ctx *ctx = data;

	(void)irq;
	(void)handler;
	(void)flags;
	(void)name;
	if (!request_irq_calls) {
		long long posted;

		first_request_seq = (int)atomic64_read(&ctx->core->diag.snapshot_seq);
		memcpy(&posted,
		       &ctx->core->diag.refill_posted[NSS_REFILL_SRC_SOS],
		       sizeof(posted));
		first_request_posted = (int)posted;
		first_request_diag_reset = csum_diag_reset_calls;
		first_request_csum = (int)(ctx->core->csum_obs.q[0].count[0] +
					   ctx->core->csum_obs.q[0].count[1] +
					   ctx->core->csum_obs.q[0].count[2] +
					   ctx->core->csum_obs.q[0].count[3]);
	}
	request_irq_calls++;
	return 0;
}
static inline unsigned int cpumask_local_spread(unsigned int i, int node)
{
	(void)i;
	(void)node;
	return 0;
}
#define cpumask_of(cpu) ((const void *)(long)(cpu))
static inline void irq_set_affinity_and_hint(int irq, const void *mask)
{
	(void)irq;
	(void)mask;
}
static inline void netif_napi_add_weight(void *dev, struct napi_struct *napi,
					 nss_poll_t poll, int weight)
{
	(void)dev;
	(void)napi;
	(void)poll;
	(void)weight;
}
static inline void napi_enable(struct napi_struct *n) { (void)n; }
#define ENOMEM 12
#define pr_info(...) do { } while (0)


struct spinlock_bh_guard { struct fake_spinlock *lock; };
static void spinlock_bh_guard_dtor(struct spinlock_bh_guard *g)
{
	if (g->lock) {
		fake_spin_unlock(g->lock);
		g->lock = NULL;
	}
}
static inline struct spinlock_bh_guard
spinlock_bh_guard_ctor(struct fake_spinlock *lock)
{
	fake_spin_lock(lock);
	return (struct spinlock_bh_guard){ .lock = lock };
}
#define guard(_name)							\
	struct _name##_guard _name##_guard_var				\
		__attribute__((cleanup(_name##_guard_dtor))) =		\
		_name##_guard_ctor
#define dma_wmb() ((void)0)
#define container_of(ptr, type, member) \
	((type *)((char *)(ptr) - offsetof(type, member)))

static int alloc_calls, map_calls, lent_calls, unmap_calls, free_calls;
static int doorbell_calls, printk_calls;
static int fail_alloc_at = -1, fail_map_at = -1, fail_lent_at = -1;
static int skb_used;
static struct sk_buff skb_pool[512];
static dma_addr_t next_dma;
static struct h2n_descriptor test_desc[NSS_RING_ENTRIES];
static struct nss_if_mem_map test_map;

#define BAD_DMA ((dma_addr_t)0xdeadbeefULL)

#ifdef NSS_SKB_CACHE_2K
struct fake_static_key { bool enabled; };
static unsigned int harness_cache_line_size = 64;
static inline unsigned int cache_line_size(void)
{
	return harness_cache_line_size;
}
static bool nss_skb_cache_2k;
static struct fake_static_key nss_skb_cache_2k_key;
static int dma_alloc_calls, fail_dma_alloc_at = -1;
#define static_branch_unlikely(key) ((key)->enabled)
static inline void static_branch_enable(struct fake_static_key *k)
{
	k->enabled = true;
}
static inline void static_branch_disable(struct fake_static_key *k)
{
	k->enabled = false;
}
static struct sk_buff *alloc_skb_dma_2k(void)
{
	int idx = dma_alloc_calls++;

	if (fail_dma_alloc_at >= 0 && idx == fail_dma_alloc_at)
		return NULL;
	if (skb_used >= (int)(sizeof(skb_pool) / sizeof(skb_pool[0]))) {
		fprintf(stderr, "harness skb pool exhausted\n");
		exit(2);
	}
	memset(&skb_pool[skb_used], 0, sizeof(skb_pool[0]));
	return &skb_pool[skb_used++];
}
#endif

static void reset_stubs(void)
{
	alloc_calls = map_calls = lent_calls = unmap_calls = free_calls = 0;
	doorbell_calls = printk_calls = skb_used = 0;
	disable_irq_calls = napi_schedule_calls = request_irq_calls = 0;
	napi_schedule_irqoff_calls = 0;
	disable_irq_calls_at_schedule = 0;
	first_request_seq = first_request_posted = first_request_csum = -1;
	first_request_diag_reset = -1;
	csum_diag_reset_calls = 0;
	fail_alloc_at = fail_map_at = fail_lent_at = -1;
#ifdef NSS_SKB_CACHE_2K
	dma_alloc_calls = 0;
	fail_dma_alloc_at = -1;
	nss_skb_cache_2k = false;
	nss_skb_cache_2k_key.enabled = false;
	harness_cache_line_size = 64;
	fail_netdev_dummy = 0;
#endif
	next_dma = 0x1000;
}

static struct sk_buff *alloc_skb(size_t size, int gfp)
{
	int idx = alloc_calls++;

	(void)size;
	(void)gfp;
	if (fail_alloc_at >= 0 && idx == fail_alloc_at)
		return NULL;
	if (skb_used >= (int)(sizeof(skb_pool) / sizeof(skb_pool[0]))) {
		fprintf(stderr, "harness skb pool exhausted\n");
		exit(2);
	}
	memset(&skb_pool[skb_used], 0, sizeof(skb_pool[0]));
	return &skb_pool[skb_used++];
}
static void kfree_skb(struct sk_buff *skb) { (void)skb; free_calls++; }
static dma_addr_t dma_map_single(void *dev, void *ptr, size_t len, int dir)
{
	int idx = map_calls++;

	(void)dev;
	(void)ptr;
	(void)len;
	(void)dir;
	if (fail_map_at >= 0 && idx == fail_map_at)
		return BAD_DMA;
	return next_dma++;
}
static bool dma_mapping_error(void *dev, dma_addr_t dma)
{
	(void)dev;
	return dma == BAD_DMA;
}
static void dma_unmap_single(void *dev, dma_addr_t dma, size_t len, int dir)
{
	(void)dev;
	(void)dma;
	(void)len;
	(void)dir;
	unmap_calls++;
}
static int nss_lent_take(struct nss_core *core, struct sk_buff *skb)
{
	int idx = lent_calls++;

	(void)core;
	(void)skb;
	if (fail_lent_at >= 0 && idx == fail_lent_at)
		return -28; /* -ENOSPC */
	return idx;
}
static void nss_doorbell(struct nss_core *core, u32 which)
{
	(void)core;
	(void)which;
	doorbell_calls++;
}
#define pr_info_ratelimited(...) do { printk_calls++; } while (0)
static inline void nss_check_booted(struct nss_core *core) { (void)core; }
static inline bool napi_complete(struct napi_struct *n)
{
	(void)n;
	return true;
}
static inline void enable_irq(int irq) { (void)irq; }

#include "nss_refill_generated.h"

struct capture {
	char buf[16384];
	size_t len;
};

static int failures;

static void fail(const char *name, const char *msg)
{
	fprintf(stderr, "HARNESS FAIL [%s]: %s\n", name, msg);
	failures++;
}
static void emit_cap(void *ctx, const char *key, u64 value)
{
	struct capture *c = ctx;
	int n;

	if (c->len >= sizeof(c->buf))
		exit(2);
	n = snprintf(c->buf + c->len, sizeof(c->buf) - c->len,
		     "%s %llu\n", key, value);
	if (n < 0 || (size_t)n >= sizeof(c->buf) - c->len)
		exit(2);
	c->len += (size_t)n;
}
static void render(struct nss_core *core, struct capture *c)
{
	memset(c, 0, sizeof(*c));
	nss_diag_emit(&core->diag, emit_cap, c);
}
static int find_key(const struct capture *c, const char *key, u64 *out)
{
	size_t klen = strlen(key);
	const char *p = c->buf;

	while (*p) {
		const char *nl = strchr(p, '\n');
		if (!nl)
			return 0;
		if ((size_t)(nl - p) > klen &&
		    strncmp(p, key, klen) == 0 && p[klen] == ' ') {
			*out = strtoull(p + klen + 1, NULL, 10);
			return 1;
		}
		p = nl + 1;
	}
	return 0;
}
static void expect_val(const struct capture *c, const char *name,
		       const char *key, u64 want)
{
	u64 got = 0;
	char msg[192];

	if (!find_key(c, key, &got) || got != want) {
		snprintf(msg, sizeof(msg), "%s got %llu want %llu",
			 key, got, want);
		fail(name, msg);
	}
}
static void expect_int(const char *name, const char *what,
		       long long got, long long want)
{
	char msg[192];

	if (got != want) {
		snprintf(msg, sizeof(msg), "%s got %lld want %lld",
			 what, got, want);
		fail(name, msg);
	}
}

static void expect_isr_irqoff(const char *name)
{
	expect_int(name, "disable calls", disable_irq_calls, 1);
	expect_int(name, "disable calls at schedule",
		   disable_irq_calls_at_schedule, 1);
	expect_int(name, "napi schedule calls", napi_schedule_calls, 0);
	expect_int(name, "napi schedule irqoff calls",
		   napi_schedule_irqoff_calls, 1);
}

static void init_core(struct nss_core *core)
{
	memset(core, 0, sizeof(*core));
	tls_held_lock = NULL;
	memset(test_desc, 0, sizeof(test_desc));
	memset(&test_map, 0, sizeof(test_map));
	core->h2n[0].desc = test_desc;
	core->if_map = &test_map;
	core->pool_size = 1000;
	nss_diag_init(&core->diag);
	nss_diag_reset(&core->diag);
	nss_csum_obs_init(&core->csum_obs);
	nss_csum_obs_reset(&core->csum_obs);
	reset_stubs();
}

static void case_ring127_full_sos(void)
{
	const char *name = "ring127-full-sos";
	struct nss_core core;
	struct nss_irq_ctx ctx;
	struct capture c;
	int rc;

	init_core(&core);
	memset(&ctx, 0, sizeof(ctx));
	ctx.core = &core;
	ctx.irq = 67;
	rc = nss_poll_sos(&ctx.napi, 128);
	expect_int(name, "nss_poll_sos rc", rc, 0);
	expect_int(name, "hlos_index", core.h2n[0].hlos_index, 127);
	expect_int(name, "published index", test_map.h2n_hlos_index[0], 127);
	expect_int(name, "buffers_queued", core.buffers_queued.v, 127);
	expect_int(name, "alloc calls", alloc_calls, 127);
	expect_int(name, "map calls", map_calls, 127);
	expect_int(name, "lent calls", lent_calls, 127);
	expect_int(name, "doorbell calls", doorbell_calls, 1);
	expect_int(name, "printk calls", printk_calls, 0);
	expect_int(name, "desc0 written", test_desc[0].buffer != 0, 1);
	expect_int(name, "desc126 written", test_desc[126].buffer != 0, 1);
	expect_int(name, "desc127 empty", test_desc[127].buffer == 0, 1);
	render(&core, &c);
	expect_val(&c, name, "diag_version", 2);
	expect_val(&c, name, "snapshot_valid", 1);
	expect_val(&c, name, "sos_polls", 1);
	expect_val(&c, name, "sos_polls_zero", 0);
	expect_val(&c, name, "refill_calls_sos", 1);
	expect_val(&c, name, "refill_posted_sos", 127);
	expect_val(&c, name, "refill_posted_total", 127);
	expect_val(&c, name, "refill_full_sos", 1);
	expect_val(&c, name, "refill_full_ring_sos", 1);
	expect_val(&c, name, "refill_full_budget_sos", 0);
	expect_val(&c, name, "refill_partial_sos", 0);
	expect_val(&c, name, "refill_zero_sos", 0);
	expect_val(&c, name, "refill_fail_alloc_sos", 0);
	expect_val(&c, name, "refill_calls_n2h", 0);
	expect_val(&c, name, "irq_sos", 0);
}

static void case_wrap_and_occupied(void)
{
	const char *name = "wrap-occupied-n2h";
	struct nss_core core;
	struct capture c;

	init_core(&core);
	core.h2n[0].hlos_index = 120;
	test_map.h2n_nss_index[0] = 5;
	harness_call_n2h(&core);
	expect_int(name, "hlos_index", core.h2n[0].hlos_index, 4);
	expect_int(name, "published index", test_map.h2n_hlos_index[0], 4);
	expect_int(name, "buffers_queued", core.buffers_queued.v, 12);
	expect_int(name, "alloc calls", alloc_calls, 12);
	expect_int(name, "doorbell calls", doorbell_calls, 1);
	expect_int(name, "desc[4] untouched", test_desc[4].buffer == 0, 1);
	expect_int(name, "desc[120] written", test_desc[120].buffer != 0, 1);
	expect_int(name, "desc[127] written", test_desc[127].buffer != 0, 1);
	expect_int(name, "desc[0] written", test_desc[0].buffer != 0, 1);
	expect_int(name, "desc[3] written", test_desc[3].buffer != 0, 1);
	render(&core, &c);
	expect_val(&c, name, "refill_calls_sos", 0);
	expect_val(&c, name, "refill_calls_n2h", 1);
	expect_val(&c, name, "refill_posted_sos", 0);
	expect_val(&c, name, "refill_posted_n2h", 12);
	expect_val(&c, name, "refill_posted_total", 12);
	expect_val(&c, name, "refill_full_n2h", 0);
	expect_val(&c, name, "refill_full_ring_n2h", 0);
	expect_val(&c, name, "refill_partial_n2h", 1);
	expect_val(&c, name, "refill_partial_ring_n2h", 1);
	expect_val(&c, name, "refill_zero_n2h", 0);

	init_core(&core);
	core.h2n[0].hlos_index = 10;
	test_map.h2n_nss_index[0] = 20;
	expect_int("occupied-sos", "refill return",
		   nss_refill(&core, NSS_RING_ENTRIES, NSS_REFILL_SRC_SOS), 9);
	expect_int("occupied-sos", "hlos_index", core.h2n[0].hlos_index, 19);
	expect_int("occupied-sos", "desc[19] untouched",
		   test_desc[19].buffer == 0, 1);
	expect_int("occupied-sos", "doorbell calls", doorbell_calls, 1);
	render(&core, &c);
	expect_val(&c, "occupied-sos", "refill_posted_sos", 9);
	expect_val(&c, "occupied-sos", "refill_partial_sos", 1);
	expect_val(&c, "occupied-sos", "refill_partial_ring_sos", 1);
	expect_val(&c, "occupied-sos", "refill_full_sos", 0);
}

static void case_budget_small_and_zero(void)
{
	struct nss_core core;
	struct capture c;
	int rc;

	init_core(&core);
	rc = nss_refill(&core, 3, NSS_REFILL_SRC_SOS);
	expect_int("budget-3", "return", rc, 3);
	expect_int("budget-3", "hlos_index", core.h2n[0].hlos_index, 3);
	expect_int("budget-3", "desc[3] untouched",
		   test_desc[3].buffer == 0, 1);
	expect_int("budget-3", "alloc calls", alloc_calls, 3);
	expect_int("budget-3", "doorbell calls", doorbell_calls, 1);
	render(&core, &c);
	expect_val(&c, "budget-3", "refill_calls_sos", 1);
	expect_val(&c, "budget-3", "refill_posted_sos", 3);
	expect_val(&c, "budget-3", "refill_full_sos", 1);
	expect_val(&c, "budget-3", "refill_full_budget_sos", 1);
	expect_val(&c, "budget-3", "refill_full_ring_sos", 0);
	expect_val(&c, "budget-3", "refill_partial_sos", 0);
	expect_val(&c, "budget-3", "refill_zero_sos", 0);

	init_core(&core);
	rc = nss_refill(&core, 127, NSS_REFILL_SRC_SOS);
	expect_int("budget-127", "return", rc, 127);
	expect_int("budget-127", "hlos_index", core.h2n[0].hlos_index, 127);
	expect_int("budget-127", "desc[127] untouched",
		   test_desc[127].buffer == 0, 1);
	render(&core, &c);
	expect_val(&c, "budget-127", "refill_full_sos", 1);
	expect_val(&c, "budget-127", "refill_full_budget_sos", 1);
	expect_val(&c, "budget-127", "refill_full_ring_sos", 0);
	expect_val(&c, "budget-127", "refill_partial_sos", 0);

	init_core(&core);
	rc = nss_refill(&core, 200, NSS_REFILL_SRC_SOS);
	expect_int("budget-200", "return", rc, 127);
	expect_int("budget-200", "hlos_index", core.h2n[0].hlos_index, 127);
	render(&core, &c);
	expect_val(&c, "budget-200", "refill_full_sos", 1);
	expect_val(&c, "budget-200", "refill_full_budget_sos", 0);
	expect_val(&c, "budget-200", "refill_full_ring_sos", 1);
	expect_val(&c, "budget-200", "refill_partial_sos", 0);

	init_core(&core);
	rc = nss_refill(&core, 0, NSS_REFILL_SRC_SOS);
	expect_int("budget-0", "return", rc, 0);
	expect_int("budget-0", "hlos_index", core.h2n[0].hlos_index, 0);
	expect_int("budget-0", "alloc calls", alloc_calls, 0);
	expect_int("budget-0", "doorbell calls", doorbell_calls, 0);
	render(&core, &c);
	expect_val(&c, "budget-0", "refill_calls_sos", 1);
	expect_val(&c, "budget-0", "refill_zero_sos", 1);
	expect_val(&c, "budget-0", "sos_zero_other", 1);
	expect_val(&c, "budget-0", "sos_zero_cap", 0);
	expect_val(&c, "budget-0", "sos_zero_ring_full", 0);
	expect_val(&c, "budget-0", "refill_fail_alloc_sos", 0);
}

static void case_cap_and_ring_zero(void)
{
	struct nss_core core;
	struct capture c;
	int rc;

	init_core(&core);
	core.buffers_queued.v = 995;
	rc = nss_refill(&core, 128, NSS_REFILL_SRC_SOS);
	expect_int("cap-partial", "return", rc, 5);
	expect_int("cap-partial", "hlos_index", core.h2n[0].hlos_index, 5);
	expect_int("cap-partial", "buffers_queued",
		   core.buffers_queued.v, 1000);
	expect_int("cap-partial", "doorbell calls", doorbell_calls, 1);
	render(&core, &c);
	expect_val(&c, "cap-partial", "refill_posted_sos", 5);
	expect_val(&c, "cap-partial", "refill_partial_sos", 1);
	expect_val(&c, "cap-partial", "refill_partial_cap_sos", 1);
	expect_val(&c, "cap-partial", "refill_full_sos", 0);
	expect_val(&c, "cap-partial", "sos_zero_cap", 0);
	expect_val(&c, "cap-partial", "refill_fail_alloc_sos", 0);

	init_core(&core);
	core.buffers_queued.v = 1000;
	rc = nss_refill(&core, 128, NSS_REFILL_SRC_SOS);
	expect_int("cap-zero", "return", rc, 0);
	expect_int("cap-zero", "alloc calls", alloc_calls, 0);
	expect_int("cap-zero", "doorbell calls", doorbell_calls, 0);
	render(&core, &c);
	expect_val(&c, "cap-zero", "refill_zero_sos", 1);
	expect_val(&c, "cap-zero", "sos_zero_cap", 1);
	expect_val(&c, "cap-zero", "sos_zero_ring_full", 0);
	expect_val(&c, "cap-zero", "refill_fail_alloc_sos", 0);

	init_core(&core);
	core.pool_size = 0;
	test_map.h2n_nss_index[0] = 1; /* both cap and ring guard true; cap first */
	rc = nss_refill(&core, 128, NSS_REFILL_SRC_SOS);
	expect_int("cap-wins-ring", "return", rc, 0);
	render(&core, &c);
	expect_val(&c, "cap-wins-ring", "sos_zero_cap", 1);
	expect_val(&c, "cap-wins-ring", "sos_zero_ring_full", 0);

	init_core(&core);
	test_map.h2n_nss_index[0] = 1;
	rc = nss_refill(&core, 128, NSS_REFILL_SRC_SOS);
	expect_int("ring-zero", "return", rc, 0);
	expect_int("ring-zero", "alloc calls", alloc_calls, 0);
	expect_int("ring-zero", "doorbell calls", doorbell_calls, 0);
	render(&core, &c);
	expect_val(&c, "ring-zero", "refill_zero_sos", 1);
	expect_val(&c, "ring-zero", "sos_zero_ring_full", 1);
	expect_val(&c, "ring-zero", "sos_zero_cap", 0);
	expect_val(&c, "ring-zero", "refill_fail_alloc_sos", 0);
}

static void case_partial_and_zero_failures(void)
{
	struct nss_core core;
	struct capture c;
	int rc;

	init_core(&core);
	fail_alloc_at = 3;
	rc = nss_refill(&core, 128, NSS_REFILL_SRC_SOS);
	expect_int("alloc-partial", "return", rc, 3);
	expect_int("alloc-partial", "hlos_index", core.h2n[0].hlos_index, 3);
	expect_int("alloc-partial", "desc[3] untouched",
		   test_desc[3].buffer == 0, 1);
	expect_int("alloc-partial", "alloc calls", alloc_calls, 4);
	expect_int("alloc-partial", "doorbell calls", doorbell_calls, 1);
	expect_int("alloc-partial", "printk calls", printk_calls, 1);
	render(&core, &c);
	expect_val(&c, "alloc-partial", "refill_posted_sos", 3);
	expect_val(&c, "alloc-partial", "refill_partial_sos", 1);
	expect_val(&c, "alloc-partial", "refill_partial_alloc_fail_sos", 1);
	expect_val(&c, "alloc-partial", "refill_fail_alloc_sos", 1);
	expect_val(&c, "alloc-partial", "sos_zero_alloc_fail", 0);
	expect_val(&c, "alloc-partial", "refill_full_sos", 0);

	init_core(&core);
	fail_map_at = 2;
	rc = nss_refill(&core, 128, NSS_REFILL_SRC_SOS);
	expect_int("map-partial", "return", rc, 2);
	expect_int("map-partial", "alloc calls", alloc_calls, 3);
	expect_int("map-partial", "map calls", map_calls, 3);
	expect_int("map-partial", "lent calls", lent_calls, 2);
	expect_int("map-partial", "free calls", free_calls, 1);
	expect_int("map-partial", "unmap calls", unmap_calls, 0);
	expect_int("map-partial", "printk calls", printk_calls, 0);
	render(&core, &c);
	expect_val(&c, "map-partial", "refill_posted_sos", 2);
	expect_val(&c, "map-partial", "refill_partial_map_fail_sos", 1);
	expect_val(&c, "map-partial", "refill_fail_map_sos", 1);
	expect_val(&c, "map-partial", "refill_fail_alloc_sos", 0);
	expect_val(&c, "map-partial", "sos_zero_map_fail", 0);

	init_core(&core);
	fail_lent_at = 1;
	rc = nss_refill(&core, 128, NSS_REFILL_SRC_SOS);
	expect_int("lent-partial", "return", rc, 1);
	expect_int("lent-partial", "alloc calls", alloc_calls, 2);
	expect_int("lent-partial", "map calls", map_calls, 2);
	expect_int("lent-partial", "lent calls", lent_calls, 2);
	expect_int("lent-partial", "unmap calls", unmap_calls, 1);
	expect_int("lent-partial", "free calls", free_calls, 1);
	expect_int("lent-partial", "printk calls", printk_calls, 1);
	render(&core, &c);
	expect_val(&c, "lent-partial", "refill_posted_sos", 1);
	expect_val(&c, "lent-partial", "refill_partial_lent_fail_sos", 1);
	expect_val(&c, "lent-partial", "refill_fail_lent_sos", 1);
	expect_val(&c, "lent-partial", "refill_fail_map_sos", 0);
	expect_val(&c, "lent-partial", "sos_zero_lent_fail", 0);

	init_core(&core);
	fail_alloc_at = 0;
	rc = nss_refill(&core, 128, NSS_REFILL_SRC_SOS);
	expect_int("alloc-zero", "return", rc, 0);
	expect_int("alloc-zero", "alloc calls", alloc_calls, 1);
	expect_int("alloc-zero", "doorbell calls", doorbell_calls, 0);
	render(&core, &c);
	expect_val(&c, "alloc-zero", "refill_zero_sos", 1);
	expect_val(&c, "alloc-zero", "sos_zero_alloc_fail", 1);
	expect_val(&c, "alloc-zero", "refill_fail_alloc_sos", 1);
	expect_val(&c, "alloc-zero", "refill_partial_sos", 0);

	init_core(&core);
	fail_map_at = 0;
	rc = nss_refill(&core, 128, NSS_REFILL_SRC_SOS);
	expect_int("map-zero", "return", rc, 0);
	expect_int("map-zero", "free calls", free_calls, 1);
	expect_int("map-zero", "doorbell calls", doorbell_calls, 0);
	render(&core, &c);
	expect_val(&c, "map-zero", "sos_zero_map_fail", 1);
	expect_val(&c, "map-zero", "refill_fail_map_sos", 1);
	expect_val(&c, "map-zero", "refill_partial_sos", 0);

	init_core(&core);
	fail_lent_at = 0;
	rc = nss_refill(&core, 128, NSS_REFILL_SRC_SOS);
	expect_int("lent-zero", "return", rc, 0);
	expect_int("lent-zero", "unmap calls", unmap_calls, 1);
	expect_int("lent-zero", "free calls", free_calls, 1);
	expect_int("lent-zero", "doorbell calls", doorbell_calls, 0);
	render(&core, &c);
	expect_val(&c, "lent-zero", "sos_zero_lent_fail", 1);
	expect_val(&c, "lent-zero", "refill_fail_lent_sos", 1);
	expect_val(&c, "lent-zero", "refill_partial_sos", 0);
}

#ifdef NSS_SKB_CACHE_2K
static void case_skb_cache_optin(void)
{
	struct nss_core core;
	struct capture c;
	int rc;

	/* Default off: old alloc_skb path, helper never called. */
	init_core(&core);
	rc = nss_refill(&core, 1, NSS_REFILL_SRC_SOS);
	expect_int("optin-off", "return", rc, 1);
	expect_int("optin-off", "alloc calls", alloc_calls, 1);
	expect_int("optin-off", "dma alloc calls", dma_alloc_calls, 0);

	/* Non-64B cache line leaves the DMA cache key disabled. */
	init_core(&core);
	nss_skb_cache_2k = true;
	harness_cache_line_size = 128;
	rc = nss_rings_start(&core);
	expect_int("optin-line", "rings_start rc", rc, 0);
	expect_int("optin-line", "key enabled",
		   nss_skb_cache_2k_key.enabled, 0);

	/* alloc_netdev_dummy failure must not enable the key. */
	init_core(&core);
	nss_skb_cache_2k = true;
	fail_netdev_dummy = 1;
	rc = nss_rings_start(&core);
	expect_int("optin-enomem", "rings_start rc", rc, -ENOMEM);
	expect_int("optin-enomem", "key enabled",
		   nss_skb_cache_2k_key.enabled, 0);

	/* rings_start latches the opt-in switch before refill. */
	init_core(&core);
	nss_skb_cache_2k = true;
	rc = nss_rings_start(&core);
	expect_int("optin-latch", "rings_start rc", rc, 0);
	expect_int("optin-latch", "key enabled",
		   nss_skb_cache_2k_key.enabled, 1);
	init_core(&core);
	nss_skb_cache_2k = true;
	nss_skb_cache_2k_key.enabled = true;
	rc = nss_refill(&core, 1, NSS_REFILL_SRC_SOS);
	expect_int("optin-on", "return", rc, 1);
	expect_int("optin-on", "alloc calls", alloc_calls, 0);
	expect_int("optin-on", "dma alloc calls", dma_alloc_calls, 1);
	expect_int("optin-on", "map calls", map_calls, 1);
	expect_int("optin-on", "doorbell calls", doorbell_calls, 1);

	/* Dedicated cache fails: fallback alloc_skb one time. */
	init_core(&core);
	nss_skb_cache_2k = true;
	nss_skb_cache_2k_key.enabled = true;
	fail_dma_alloc_at = 0;
	rc = nss_refill(&core, 1, NSS_REFILL_SRC_SOS);
	expect_int("optin-fallback", "return", rc, 1);
	expect_int("optin-fallback", "alloc calls", alloc_calls, 1);
	expect_int("optin-fallback", "dma alloc calls", dma_alloc_calls, 1);
	expect_int("optin-fallback", "map calls", map_calls, 1);
	expect_int("optin-fallback", "printk calls", printk_calls, 0);

	/* Both paths fail: clean stop with one diagnostic. */
	init_core(&core);
	nss_skb_cache_2k = true;
	nss_skb_cache_2k_key.enabled = true;
	fail_dma_alloc_at = 0;
	fail_alloc_at = 0;
	rc = nss_refill(&core, 1, NSS_REFILL_SRC_SOS);
	expect_int("optin-fail", "return", rc, 0);
	expect_int("optin-fail", "alloc calls", alloc_calls, 1);
	expect_int("optin-fail", "dma alloc calls", dma_alloc_calls, 1);
	expect_int("optin-fail", "map calls", map_calls, 0);
	expect_int("optin-fail", "printk calls", printk_calls, 1);
	render(&core, &c);
	expect_val(&c, "optin-fail", "refill_zero_sos", 1);
	expect_val(&c, "optin-fail", "refill_fail_alloc_sos", 1);
}
#endif

static void case_sos_poll_and_source_separation(void)
{
	struct nss_core core;
	struct nss_irq_ctx ctx;
	struct capture c;

	init_core(&core);
	core.buffers_queued.v = 1000;
	memset(&ctx, 0, sizeof(ctx));
	ctx.core = &core;
	expect_int("poll-zero-cap", "nss_poll_sos rc",
		   nss_poll_sos(&ctx.napi, 128), 0);
	render(&core, &c);
	expect_val(&c, "poll-zero-cap", "sos_polls", 1);
	expect_val(&c, "poll-zero-cap", "sos_polls_zero", 1);
	expect_val(&c, "poll-zero-cap", "sos_zero_cap", 1);
	expect_val(&c, "poll-zero-cap", "refill_calls_sos", 1);
	expect_val(&c, "poll-zero-cap", "refill_calls_n2h", 0);
	expect_val(&c, "poll-zero-cap", "refill_fail_alloc_sos", 0);

	init_core(&core);
	test_map.h2n_nss_index[0] = 1;
	expect_int("poll-zero-ring", "nss_poll_sos rc",
		   nss_poll_sos(&ctx.napi, 128), 0);
	render(&core, &c);
	expect_val(&c, "poll-zero-ring", "sos_polls", 1);
	expect_val(&c, "poll-zero-ring", "sos_polls_zero", 1);
	expect_val(&c, "poll-zero-ring", "sos_zero_ring_full", 1);
	expect_val(&c, "poll-zero-ring", "sos_zero_cap", 0);
	expect_val(&c, "poll-zero-ring", "refill_calls_n2h", 0);

	init_core(&core);
	harness_call_n2h(&core);
	render(&core, &c);
	expect_val(&c, "n2h-only", "refill_calls_sos", 0);
	expect_val(&c, "n2h-only", "refill_calls_n2h", 1);
	expect_val(&c, "n2h-only", "refill_posted_sos", 0);
	expect_val(&c, "n2h-only", "refill_posted_n2h", 127);
	expect_val(&c, "n2h-only", "refill_full_ring_n2h", 1);
	expect_val(&c, "n2h-only", "refill_full_ring_sos", 0);
	expect_val(&c, "n2h-only", "sos_polls", 0);
	expect_val(&c, "n2h-only", "sos_polls_zero", 0);
	expect_val(&c, "n2h-only", "irq_sos", 0);
}

static void case_isr_and_reset_wiring(void)
{
	struct nss_core core;
	struct nss_irq_ctx ctx;
	struct capture c;
	struct nss_csum_obs_batch csum_batch = { { 0 } };
	irqreturn_t ret;
	int rc;

	/* Reset must run at nss_rings_start before the first request_irq. */
	init_core(&core);
	rc = nss_refill(&core, 3, NSS_REFILL_SRC_SOS);
	expect_int("reset-wiring", "prefill return", rc, 3);
	nss_diag_sos_poll_done(&core.diag, 3);
	nss_csum_obs_note(&csum_batch, 0x0002);
	nss_csum_obs_flush(&core.csum_obs, 0, &csum_batch);
	expect_int("reset-wiring", "pre-csum count",
		   core.csum_obs.q[0].count[2], 1);
	reset_stubs();
	rc = nss_rings_start(&core);
	expect_int("reset-wiring", "nss_rings_start rc", rc, 0);
	expect_int("reset-wiring", "request_irq calls", request_irq_calls, 7);
	expect_int("reset-wiring", "first request seq",
		   first_request_seq, 4);
	expect_int("reset-wiring", "first request posted",
		   first_request_posted, 0);
	expect_int("reset-wiring", "first request csum reset",
		   first_request_csum, 0);
	expect_int("reset-wiring", "first request diag reset",
		   first_request_diag_reset, 1);
	expect_int("reset-wiring", "post-start csum count",
		   core.csum_obs.q[0].count[2], 0);
	render(&core, &c);
	expect_val(&c, "reset-wiring", "snapshot_valid", 1);
	expect_val(&c, "reset-wiring", "snapshot_seq", 4);
	expect_val(&c, "reset-wiring", "refill_calls_sos", 0);
	expect_val(&c, "reset-wiring", "refill_posted_sos", 0);
	expect_val(&c, "reset-wiring", "sos_polls", 0);

	/* Actual nss_isr: only SOS cause increments irq_sos. */
	init_core(&core);
	memset(&ctx, 0, sizeof(ctx));
	ctx.core = &core;
	ctx.cause = NSS_CAUSE_EMPTY_BUFFER_SOS;
	ret = nss_isr(67, &ctx);
	expect_int("isr-sos", "isr return", ret, IRQ_HANDLED);
	expect_isr_irqoff("isr-sos");
	render(&core, &c);
	expect_val(&c, "isr-sos", "irq_sos", 1);
	expect_val(&c, "isr-sos", "sos_polls", 0);

	init_core(&core);
	ctx.cause = NSS_CAUSE_DATA_QUEUE_0;
	ret = nss_isr(69, &ctx);
	expect_int("isr-data", "isr return", ret, IRQ_HANDLED);
	expect_isr_irqoff("isr-data");
	render(&core, &c);
	expect_val(&c, "isr-data", "irq_sos", 0);
}

static void case_reset_snapshot(void)
{
	struct nss_core core;
	struct capture a, b;
	u64 seq1 = 0, seq2 = 0;
	int rc;

	init_core(&core);
	render(&core, &a);
	if (!find_key(&a, "snapshot_seq", &seq1))
		fail("reset-snapshot", "snapshot_seq missing");
	expect_val(&a, "reset-snapshot", "snapshot_valid", 1);
	expect_val(&a, "reset-snapshot", "diag_version", 2);
	expect_val(&a, "reset-snapshot", "refill_calls_sos", 0);

	rc = nss_refill(&core, 3, NSS_REFILL_SRC_SOS);
	expect_int("reset-snapshot", "refill return", rc, 3);
	render(&core, &a);
	expect_val(&a, "reset-snapshot", "refill_posted_sos", 3);
	expect_val(&a, "reset-snapshot", "refill_full_budget_sos", 1);
	nss_diag_reset(&core.diag);
	render(&core, &b);
	if (!find_key(&b, "snapshot_seq", &seq2))
		fail("reset-snapshot", "snapshot_seq missing after reset");
	expect_val(&b, "reset-snapshot", "snapshot_valid", 1);
	expect_val(&b, "reset-snapshot", "refill_calls_sos", 0);
	expect_val(&b, "reset-snapshot", "refill_posted_sos", 0);
	expect_val(&b, "reset-snapshot", "sos_polls", 0);
	expect_int("reset-snapshot", "snapshot_seq increased by 2", seq2, seq1 + 2);
	expect_int("reset-snapshot", "snapshot_seq even", seq2 % 2, 0);
}

int main(void)
{
	case_ring127_full_sos();
	case_wrap_and_occupied();
	case_budget_small_and_zero();
	case_cap_and_ring_zero();
	case_partial_and_zero_failures();
#ifdef NSS_SKB_CACHE_2K
	case_skb_cache_optin();
#endif
	case_sos_poll_and_source_separation();
	case_isr_and_reset_wiring();
	case_reset_snapshot();
	if (lockdep_assert_calls == 0)
		fail("lockdep", "nss_refill did not assert ring lock held");
	if (lockdep_assert_missing)
		fail("lockdep", "nss_refill ring lock assert saw unlocked calls");

	if (failures) {
		fprintf(stderr,
			"NSS-REFILL HARNESS FAILED: %d failure(s)\n", failures);
		return 1;
	}
	printf("NSS-REFILL HARNESS OK: real nss_refill/nss_poll_sos/nss_poll_n2h call, nss_isr cause wiring, nss_rings_start reset-before-request_irq with stubs; ring=128 usable=127; wrap/occupied/cap/zero/partial fails/full 127/budget small/zero/source separation/reset; refill_done lockdep assert calls=%d\n", lockdep_assert_calls);
	return 0;
}