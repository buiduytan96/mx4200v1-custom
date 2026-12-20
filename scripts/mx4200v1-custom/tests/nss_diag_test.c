/* Offline unit test for the shared NSS diagnostic counter logic (schema v2). */
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned long long u64;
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
#define READ_ONCE(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
#define WRITE_ONCE(x, v) do { \
	__atomic_store_n(&(x), (v), __ATOMIC_RELAXED); \
} while (0)
#define smp_wmb() do { } while (0)
#define smp_rmb() do { } while (0)

#include "nss_diag.h"

_Static_assert(sizeof(struct nss_diag) % 64 == 0,
	       "struct nss_diag must pad to a full cacheline");
_Static_assert(_Alignof(struct nss_diag) >= 64,
	       "struct nss_diag must be aligned to 64 bytes");

#define DIAG_ASSERT_U64(field) \
	_Static_assert(__builtin_types_compatible_p( \
		__typeof__(((struct nss_diag *)0)->field[0]), u64), \
		#field " must be u64")
#define DIAG_ASSERT_ATOMIC64(field) \
	_Static_assert(__builtin_types_compatible_p( \
		__typeof__(((struct nss_diag *)0)->field), atomic64_t), \
		#field " must stay atomic64_t")
DIAG_ASSERT_U64(refill_posted);
DIAG_ASSERT_U64(full_budget);
DIAG_ASSERT_U64(full_ring);
DIAG_ASSERT_U64(full_other);
DIAG_ASSERT_U64(partial_ring);
DIAG_ASSERT_U64(partial_cap);
DIAG_ASSERT_U64(partial_alloc);
DIAG_ASSERT_U64(partial_map);
DIAG_ASSERT_U64(partial_lent);
DIAG_ASSERT_U64(partial_other);
DIAG_ASSERT_U64(zero_cap);
DIAG_ASSERT_U64(zero_ring);
DIAG_ASSERT_U64(zero_alloc);
DIAG_ASSERT_U64(zero_map);
DIAG_ASSERT_U64(zero_lent);
DIAG_ASSERT_U64(zero_other);
DIAG_ASSERT_ATOMIC64(snapshot_seq);
DIAG_ASSERT_ATOMIC64(irq_sos);
DIAG_ASSERT_ATOMIC64(sos_polls);

/* One shared ring lock, same mutual exclusion as core->h2n[0].lock. */
static pthread_mutex_t ring_lock = PTHREAD_MUTEX_INITIALIZER;
static void ring_lock_acquire(void)
{
	if (pthread_mutex_lock(&ring_lock) != 0)
		exit(2);
}
static void ring_lock_release(void)
{
	if (pthread_mutex_unlock(&ring_lock) != 0)
		exit(2);
}

#define CAP 16384
#define RING_CAP 127
struct capture { char buf[CAP]; size_t len; };

static const char *const expected_keys[] = {
	"diag_version", "snapshot_valid", "snapshot_seq", "irq_sos",
	"sos_polls", "sos_polls_zero",
	"sos_zero_cap", "sos_zero_ring_full", "sos_zero_alloc_fail",
	"sos_zero_map_fail", "sos_zero_lent_fail", "sos_zero_other",
	"refill_calls_sos", "refill_calls_n2h",
	"refill_posted_total", "refill_posted_sos", "refill_posted_n2h",
	"refill_full_sos", "refill_full_n2h",
	"refill_full_budget_sos", "refill_full_budget_n2h",
	"refill_full_ring_sos", "refill_full_ring_n2h",
	"refill_full_other_sos", "refill_full_other_n2h",
	"refill_partial_sos", "refill_partial_n2h",
	"refill_partial_ring_sos", "refill_partial_ring_n2h",
	"refill_partial_cap_sos", "refill_partial_cap_n2h",
	"refill_partial_alloc_fail_sos", "refill_partial_alloc_fail_n2h",
	"refill_partial_map_fail_sos", "refill_partial_map_fail_n2h",
	"refill_partial_lent_fail_sos", "refill_partial_lent_fail_n2h",
	"refill_partial_other_sos", "refill_partial_other_n2h",
	"refill_zero_sos", "refill_zero_n2h",
	"refill_fail_alloc_sos", "refill_fail_alloc_n2h",
	"refill_fail_map_sos", "refill_fail_map_n2h",
	"refill_fail_lent_sos", "refill_fail_lent_n2h",
};
#define NKEYS ((int)(sizeof(expected_keys) / sizeof(expected_keys[0])))
static int failures;

static void fail(const char *name, const char *msg)
{
	fprintf(stderr, "FAIL [%s]: %s\n", name, msg);
	failures++;
}
static void emit_cb(void *ctx, const char *key, u64 value)
{
	struct capture *c = ctx;
	int n;

	if (!key || !c || c->len >= CAP)
		exit(2);
	n = snprintf(c->buf + c->len, CAP - c->len, "%s %llu\n", key, value);
	if (n < 0 || (size_t)n >= CAP - c->len)
		exit(2);
	c->len += (size_t)n;
}
static void render(struct nss_diag *d, struct capture *c)
{
	memset(c, 0, sizeof(*c));
	nss_diag_emit(d, emit_cb, c);
}
static int get_val(const struct capture *c, const char *key, u64 *out)
{
	size_t klen = strlen(key);
	const char *p = c->buf;

	while (*p) {
		const char *nl = strchr(p, '\n');
		if (!nl)
			return 0;
		if ((size_t)(nl - p) > klen && strncmp(p, key, klen) == 0 &&
		    p[klen] == ' ') {
			*out = strtoull(p + klen + 1, NULL, 10);
			return 1;
		}
		p = nl + 1;
	}
	return 0;
}
static void check_schema(const struct capture *c, const char *name)
{
	const char *p = c->buf;
	int i;

	for (i = 0; i < NKEYS; i++) {
		const char *nl = strchr(p, '\n');
		size_t klen = strlen(expected_keys[i]);
		const char *q;

		if (!nl || (size_t)(nl - p) <= klen ||
		    strncmp(p, expected_keys[i], klen) != 0 ||
		    p[klen] != ' ') {
			fail(name, "unexpected/missing fixed key line");
			return;
		}
		for (q = p + klen + 1; q < nl; q++) {
			if (*q < '0' || *q > '9') {
				fail(name, "non-decimal data in output");
				return;
			}
		}
		p = nl + 1;
	}
	if (*p != 0)
		fail(name, "extra lines in output");
	if (strstr(c->buf, "0x") || strstr(c->buf, "(nil)") ||
	    strstr(c->buf, "ptr"))
		fail(name, "pointer-like data in output");
}
static void expect_val(const struct capture *c, const char *name,
		       const char *key, u64 want)
{
	u64 got = 0;
	char msg[192];

	if (!get_val(c, key, &got) || got != want) {
		snprintf(msg, sizeof(msg), "%s got %llu want %llu",
			 key, got, want);
		fail(name, msg);
	}
}
static void expect_zero_all(const struct capture *c, const char *name)
{
	int i;

	expect_val(c, name, "diag_version", 2);
	expect_val(c, name, "snapshot_valid", 1);
	for (i = 3; i < NKEYS; i++)
		expect_val(c, name, expected_keys[i], 0);
}
static void fresh(struct nss_diag *d)
{
	nss_diag_init(d);
	nss_diag_reset(d);
}

static void call(struct nss_diag *d, enum nss_refill_src src,
		 int budget, int filled, enum nss_refill_stop stop)
{
	ring_lock_acquire();
	nss_diag_refill_done(d, src, budget, filled, stop, RING_CAP);
	ring_lock_release();
}

struct thread_arg { struct nss_diag *d; int iters; };
static void *worker(void *arg)
{
	struct thread_arg *a = arg;
	int i;

	for (i = 0; i < a->iters; i++) {
		call(a->d, NSS_REFILL_SRC_SOS, 128, 127,
		     NSS_REFILL_STOP_RING_FULL);
		nss_diag_sos_poll_done(a->d, 127);
		nss_diag_note_irq_sos(a->d);
	}
	return NULL;
}

struct reader_arg {
	struct nss_diag *d;
	int *started;
	int *stop;
	u64 final_calls;
	int snapshots;
	int in_flight;
	int errors;
};
static void *reader_worker(void *arg)
{
	struct reader_arg *a = arg;
	struct capture c;
	u64 prev_calls = 0, prev_posted = 0;

	__atomic_store_n(a->started, 1, __ATOMIC_RELEASE);
	do {
		u64 version, valid, calls, posted;

		render(a->d, &c);
		if (!get_val(&c, "diag_version", &version) || version != 2 ||
		    !get_val(&c, "snapshot_valid", &valid) || valid != 1 ||
		    !get_val(&c, "refill_calls_sos", &calls) ||
		    !get_val(&c, "refill_posted_sos", &posted) ||
		    calls < prev_calls || posted < prev_posted) {
			a->errors++;
			break;
		}
		prev_calls = calls;
		prev_posted = posted;
		if (calls > 0 && calls < a->final_calls)
			a->in_flight++;
		a->snapshots++;
	} while (!__atomic_load_n(a->stop, __ATOMIC_ACQUIRE));
	return NULL;
}

static void case_reset_read_schema(void)
{
	struct nss_diag d;
	struct capture a, b;

	memset(&d, 0x5a, sizeof(d));
	nss_diag_init(&d);
	render(&d, &a);
	check_schema(&a, "init");
	expect_zero_all(&a, "init");
	expect_val(&a, "init", "snapshot_seq", 0);
	render(&d, &b);
	if (a.len != b.len || memcmp(a.buf, b.buf, a.len) != 0)
		fail("init", "reading changed output");

	nss_diag_reset(&d);
	render(&d, &a);
	check_schema(&a, "reset");
	expect_zero_all(&a, "reset");
	expect_val(&a, "reset", "snapshot_seq", 2);
	render(&d, &b);
	if (a.len != b.len || memcmp(a.buf, b.buf, a.len) != 0)
		fail("reset", "reading changed output");
	call(&d, NSS_REFILL_SRC_SOS, 3, 3, NSS_REFILL_STOP_BUDGET);
	render(&d, &a);
	render(&d, &b);
	if (a.len != b.len || memcmp(a.buf, b.buf, a.len) != 0)
		fail("no-reset", "second read changed counters");
	call(&d, NSS_REFILL_SRC_SOS, 3, 2, NSS_REFILL_STOP_BUDGET);
	render(&d, &a);
	check_schema(&a, "fresh-read");
	expect_val(&a, "fresh-read", "snapshot_valid", 1);
	expect_val(&a, "fresh-read", "refill_calls_sos", 2);
	expect_val(&a, "fresh-read", "refill_posted_sos", 5);
	nss_diag_reset(&d);
	render(&d, &a);
	expect_zero_all(&a, "reset2");
	expect_val(&a, "reset2", "snapshot_seq", 4);
}

static void case_full_budget_and_ring(void)
{
	struct nss_diag d;
	struct capture c;

	fresh(&d);
	call(&d, NSS_REFILL_SRC_SOS, 3, 3, NSS_REFILL_STOP_BUDGET);
	nss_diag_sos_poll_done(&d, 3);
	render(&d, &c);
	check_schema(&c, "full-budget");
	expect_val(&c, "full-budget", "refill_calls_sos", 1);
	expect_val(&c, "full-budget", "refill_posted_sos", 3);
	expect_val(&c, "full-budget", "refill_posted_total", 3);
	expect_val(&c, "full-budget", "refill_full_sos", 1);
	expect_val(&c, "full-budget", "refill_full_budget_sos", 1);
	expect_val(&c, "full-budget", "refill_full_ring_sos", 0);
	expect_val(&c, "full-budget", "refill_full_other_sos", 0);
	expect_val(&c, "full-budget", "refill_partial_sos", 0);
	expect_val(&c, "full-budget", "refill_zero_sos", 0);
	expect_val(&c, "full-budget", "sos_polls", 1);
	expect_val(&c, "full-budget", "sos_polls_zero", 0);

	fresh(&d);
	call(&d, NSS_REFILL_SRC_SOS, 128, 127, NSS_REFILL_STOP_RING_FULL);
	nss_diag_sos_poll_done(&d, 127);
	render(&d, &c);
	expect_val(&c, "full-ring", "refill_posted_sos", 127);
	expect_val(&c, "full-ring", "refill_full_sos", 1);
	expect_val(&c, "full-ring", "refill_full_ring_sos", 1);
	expect_val(&c, "full-ring", "refill_full_budget_sos", 0);
	expect_val(&c, "full-ring", "refill_partial_sos", 0);
	expect_val(&c, "full-ring", "refill_zero_sos", 0);

	fresh(&d);
	call(&d, NSS_REFILL_SRC_SOS, 128, 127, NSS_REFILL_STOP_CAP);
	render(&d, &c);
	expect_val(&c, "full-other", "refill_full_sos", 1);
	expect_val(&c, "full-other", "refill_full_other_sos", 1);
	expect_val(&c, "full-other", "refill_full_ring_sos", 0);
}

static void case_partial_reasons(void)
{
	struct nss_diag d;
	struct capture c;

	fresh(&d);
	call(&d, NSS_REFILL_SRC_SOS, 128, 12, NSS_REFILL_STOP_RING_FULL);
	call(&d, NSS_REFILL_SRC_SOS, 128, 5, NSS_REFILL_STOP_CAP);
	call(&d, NSS_REFILL_SRC_SOS, 128, 3, NSS_REFILL_STOP_ALLOC_FAIL);
	call(&d, NSS_REFILL_SRC_SOS, 128, 2, NSS_REFILL_STOP_MAP_FAIL);
	call(&d, NSS_REFILL_SRC_SOS, 128, 1, NSS_REFILL_STOP_LENT_FAIL);
	call(&d, NSS_REFILL_SRC_SOS, 128, 4, NSS_REFILL_STOP_OTHER);
	render(&d, &c);
	check_schema(&c, "partial");
	expect_val(&c, "partial", "refill_calls_sos", 6);
	expect_val(&c, "partial", "refill_posted_sos", 27);
	expect_val(&c, "partial", "refill_partial_sos", 6);
	expect_val(&c, "partial", "refill_partial_ring_sos", 1);
	expect_val(&c, "partial", "refill_partial_cap_sos", 1);
	expect_val(&c, "partial", "refill_partial_alloc_fail_sos", 1);
	expect_val(&c, "partial", "refill_partial_map_fail_sos", 1);
	expect_val(&c, "partial", "refill_partial_lent_fail_sos", 1);
	expect_val(&c, "partial", "refill_partial_other_sos", 1);
	expect_val(&c, "partial", "refill_full_sos", 0);
	expect_val(&c, "partial", "refill_zero_sos", 0);
	expect_val(&c, "partial", "refill_fail_alloc_sos", 1);
	expect_val(&c, "partial", "refill_fail_map_sos", 1);
	expect_val(&c, "partial", "refill_fail_lent_sos", 1);
	expect_val(&c, "partial", "sos_zero_alloc_fail", 0);
}

static void case_zero_reasons_sos(void)
{
	struct nss_diag d;
	struct capture c;

	fresh(&d);
	call(&d, NSS_REFILL_SRC_SOS, 128, 0, NSS_REFILL_STOP_CAP);
	nss_diag_sos_poll_done(&d, 0);
	call(&d, NSS_REFILL_SRC_SOS, 128, 0, NSS_REFILL_STOP_RING_FULL);
	nss_diag_sos_poll_done(&d, 0);
	call(&d, NSS_REFILL_SRC_SOS, 128, 0, NSS_REFILL_STOP_ALLOC_FAIL);
	nss_diag_sos_poll_done(&d, 0);
	call(&d, NSS_REFILL_SRC_SOS, 128, 0, NSS_REFILL_STOP_MAP_FAIL);
	nss_diag_sos_poll_done(&d, 0);
	call(&d, NSS_REFILL_SRC_SOS, 128, 0, NSS_REFILL_STOP_LENT_FAIL);
	nss_diag_sos_poll_done(&d, 0);
	call(&d, NSS_REFILL_SRC_SOS, 0, 0, NSS_REFILL_STOP_OTHER);
	nss_diag_sos_poll_done(&d, 0);
	render(&d, &c);
	check_schema(&c, "zero");
	expect_val(&c, "zero", "refill_calls_sos", 6);
	expect_val(&c, "zero", "refill_zero_sos", 6);
	expect_val(&c, "zero", "sos_polls_zero", 6);
	expect_val(&c, "zero", "sos_zero_cap", 1);
	expect_val(&c, "zero", "sos_zero_ring_full", 1);
	expect_val(&c, "zero", "sos_zero_alloc_fail", 1);
	expect_val(&c, "zero", "sos_zero_map_fail", 1);
	expect_val(&c, "zero", "sos_zero_lent_fail", 1);
	expect_val(&c, "zero", "sos_zero_other", 1);
	expect_val(&c, "zero", "refill_partial_sos", 0);
	expect_val(&c, "zero", "refill_full_sos", 0);
	expect_val(&c, "zero", "refill_fail_alloc_sos", 1);
	expect_val(&c, "zero", "refill_fail_map_sos", 1);
	expect_val(&c, "zero", "refill_fail_lent_sos", 1);
	expect_val(&c, "zero", "sos_polls", 6);
	expect_val(&c, "zero", "sos_polls_zero", 6);
}

static void case_sources(void)
{
	struct nss_diag d;
	struct capture c;

	fresh(&d);
	call(&d, NSS_REFILL_SRC_N2H, 128, 127, NSS_REFILL_STOP_RING_FULL);
	call(&d, NSS_REFILL_SRC_N2H, 128, 50, NSS_REFILL_STOP_ALLOC_FAIL);
	call(&d, NSS_REFILL_SRC_N2H, 128, 0, NSS_REFILL_STOP_CAP);
	call(&d, NSS_REFILL_SRC_SOS, 128, 0, NSS_REFILL_STOP_CAP);
	nss_diag_sos_poll_done(&d, 0);
	render(&d, &c);
	check_schema(&c, "sources");
	expect_val(&c, "sources", "refill_calls_sos", 1);
	expect_val(&c, "sources", "refill_calls_n2h", 3);
	expect_val(&c, "sources", "refill_posted_sos", 0);
	expect_val(&c, "sources", "refill_posted_n2h", 177);
	expect_val(&c, "sources", "refill_posted_total", 177);
	expect_val(&c, "sources", "refill_full_ring_n2h", 1);
	expect_val(&c, "sources", "refill_full_ring_sos", 0);
	expect_val(&c, "sources", "refill_partial_alloc_fail_n2h", 1);
	expect_val(&c, "sources", "refill_partial_alloc_fail_sos", 0);
	expect_val(&c, "sources", "refill_zero_sos", 1);
	expect_val(&c, "sources", "sos_zero_cap", 1);
	expect_val(&c, "sources", "refill_zero_n2h", 1);
	expect_val(&c, "sources", "sos_polls", 1);
	expect_val(&c, "sources", "sos_polls_zero", 1);
	expect_val(&c, "sources", "refill_fail_alloc_n2h", 1);
	expect_val(&c, "sources", "refill_fail_alloc_sos", 0);
}

static void case_large_and_concurrency(void)
{
	struct nss_diag d;
	struct capture c;
	pthread_t th[4];
	struct thread_arg arg = { .d = &d, .iters = 25000 };
	u64 calls = 4ULL * arg.iters;
	u64 want = 3ULL * (u64)INT_MAX;

	fresh(&d);
	for (int i = 0; i < 3; i++)
		call(&d, NSS_REFILL_SRC_SOS, INT_MAX, INT_MAX,
		     NSS_REFILL_STOP_BUDGET);
	render(&d, &c);
	check_schema(&c, "large");
	expect_val(&c, "large", "refill_calls_sos", 3);
	expect_val(&c, "large", "refill_full_sos", 3);
	expect_val(&c, "large", "refill_full_budget_sos", 3);
	expect_val(&c, "large", "refill_posted_sos", want);
	expect_val(&c, "large", "refill_posted_total", want);
	if (want <= 0xffffffffULL)
		fail("large", "test value is not beyond 32 bits");

	fresh(&d);
	{
		int reader_started = 0, reader_stop = 0;
		struct reader_arg rd = {
			.d = &d,
			.started = &reader_started,
			.stop = &reader_stop,
			.final_calls = calls,
		};
		pthread_t rth;

		if (pthread_create(&rth, NULL, reader_worker, &rd) != 0) {
			fail("concurrency", "reader pthread_create failed");
			return;
		}
		while (!__atomic_load_n(&reader_started, __ATOMIC_ACQUIRE))
			sched_yield();
		for (int i = 0; i < 4; i++)
			if (pthread_create(&th[i], NULL, worker, &arg) != 0) {
				fail("concurrency", "pthread_create failed");
				return;
			}
		for (int i = 0; i < 4; i++)
			pthread_join(th[i], NULL);
		__atomic_store_n(&reader_stop, 1, __ATOMIC_RELEASE);
		pthread_join(rth, NULL);
		if (rd.errors != 0 || rd.snapshots <= 0) {
			char msg[96];

			snprintf(msg, sizeof(msg),
				 "reader errors=%d snapshots=%d in_flight=%d",
				 rd.errors, rd.snapshots, rd.in_flight);
			fail("concurrency-reader", msg);
		}
	}
	render(&d, &c);
	check_schema(&c, "concurrency");
	expect_val(&c, "concurrency", "refill_calls_sos", calls);
	expect_val(&c, "concurrency", "refill_posted_sos", calls * 127ULL);
	expect_val(&c, "concurrency", "refill_posted_total", calls * 127ULL);
	expect_val(&c, "concurrency", "refill_full_ring_sos", calls);
	expect_val(&c, "concurrency", "refill_partial_sos", 0);
	expect_val(&c, "concurrency", "sos_polls", calls);
	expect_val(&c, "concurrency", "sos_polls_zero", 0);
	expect_val(&c, "concurrency", "irq_sos", calls);
	expect_val(&c, "concurrency", "refill_calls_n2h", 0);
}

int main(void)
{
	case_reset_read_schema();
	case_full_budget_and_ring();
	case_partial_reasons();
	case_zero_reasons_sos();
	case_sources();
	case_large_and_concurrency();
	if (failures) {
		fprintf(stderr, "NSS-DIAG UNIT FAILED: %d failure(s)\n", failures);
		return 1;
	}
	printf("NSS-DIAG UNIT OK: schema v2 target min(budget,127) full budget/ring/other, partial/zero reasons, fails, sources, large 64-bit, concurrency+reader under shared ring lock, irq/poll atomic, fresh read, no reset on read\n");
	return 0;
}