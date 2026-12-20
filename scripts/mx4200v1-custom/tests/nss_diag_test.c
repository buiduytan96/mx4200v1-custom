/* Offline unit test for the shared NSS diagnostic counter logic. */
#include <limits.h>
#include <pthread.h>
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

#include "nss_diag.h"

#define CAP 16384
struct capture {
	char buf[CAP];
	size_t len;
};

static const char *const expected_keys[] = {
	"diag_version",
	"irq_sos",
	"sos_polls",
	"sos_polls_zero",
	"sos_zero_cap",
	"sos_zero_ring_full",
	"sos_zero_alloc_fail",
	"sos_zero_map_fail",
	"sos_zero_lent_fail",
	"sos_zero_other",
	"refill_calls_sos",
	"refill_calls_n2h",
	"refill_posted_total",
	"refill_posted_sos",
	"refill_posted_n2h",
	"refill_full_sos",
	"refill_full_n2h",
	"refill_partial_sos",
	"refill_partial_n2h",
	"refill_zero_sos",
	"refill_zero_n2h",
	"refill_fail_alloc_sos",
	"refill_fail_alloc_n2h",
	"refill_fail_map_sos",
	"refill_fail_map_n2h",
	"refill_fail_lent_sos",
	"refill_fail_lent_n2h",
};
#define NKEYS ((int)(sizeof(expected_keys) / sizeof(expected_keys[0])))

static int failures;

static void fail(const char *name, const char *msg)
{
	fprintf(stderr, "FAIL [%s]: %s\n", name, msg);
	failures++;
}

static void capture_emit(void *ctx, const char *key, u64 value)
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
	nss_diag_emit(d, capture_emit, c);
}

static int key_value(const struct capture *c, const char *key, u64 *out)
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
				fail(name, "non-decimal data in diag output");
				return;
			}
		}
		p = nl + 1;
	}
	if (*p != 0)
		fail(name, "extra lines in diag output");
	if (strstr(c->buf, "0x") || strstr(c->buf, "(nil)") ||
	    strstr(c->buf, "ptr"))
		fail(name, "pointer-like data in diag output");
}

static void expect_val(const struct capture *c, const char *name,
		       const char *key, u64 want)
{
	u64 got = 0;
	char msg[160];

	if (!key_value(c, key, &got) || got != want) {
		snprintf(msg, sizeof(msg), "%s got %llu want %llu",
			 key, got, want);
		fail(name, msg);
	}
}

static void expect_zero_except(const struct capture *c, const char *name,
			       const char *except, u64 except_val)
{
	int i;

	for (i = 1; i < NKEYS; i++) {
		u64 want = strcmp(expected_keys[i], except) == 0 ? except_val : 0;
		expect_val(c, name, expected_keys[i], want);
	}
}

struct thread_arg {
	struct nss_diag *d;
	int iters;
};

static void *diag_worker(void *arg)
{
	struct thread_arg *a = arg;
	int i;

	for (i = 0; i < a->iters; i++) {
		nss_diag_note_irq_sos(a->d);
		nss_diag_refill_done(a->d, NSS_REFILL_SRC_SOS, 128, 128,
				     NSS_REFILL_STOP_BUDGET);
		nss_diag_sos_poll_done(a->d, 128);
	}
	return NULL;
}

static void case_reset_and_no_reset_on_read(void)
{
	struct nss_diag d;
	struct capture a, b;
	u64 v;

	nss_diag_reset(&d);
	render(&d, &a);
	check_schema(&a, "reset");
	expect_val(&a, "reset", "diag_version", 1);
	expect_zero_except(&a, "reset", "diag_version", 1);
	render(&d, &b);
	if (a.len != b.len || memcmp(a.buf, b.buf, a.len) != 0)
		fail("reset", "reading changed output");

	nss_diag_note_irq_sos(&d);
	render(&d, &a);
	render(&d, &b);
	expect_val(&a, "no-reset-read", "irq_sos", 1);
	if (a.len != b.len || memcmp(a.buf, b.buf, a.len) != 0)
		fail("no-reset-read", "second read reset/changed counters");
	(void)v;
}

static void case_full(void)
{
	struct nss_diag d;
	struct capture c;

	nss_diag_reset(&d);
	nss_diag_note_irq_sos(&d);
	nss_diag_refill_done(&d, NSS_REFILL_SRC_SOS, 128, 128,
			     NSS_REFILL_STOP_BUDGET);
	nss_diag_sos_poll_done(&d, 128);
	render(&d, &c);
	check_schema(&c, "full");
	expect_val(&c, "full", "irq_sos", 1);
	expect_val(&c, "full", "sos_polls", 1);
	expect_val(&c, "full", "sos_polls_zero", 0);
	expect_val(&c, "full", "refill_calls_sos", 1);
	expect_val(&c, "full", "refill_posted_sos", 128);
	expect_val(&c, "full", "refill_posted_total", 128);
	expect_val(&c, "full", "refill_full_sos", 1);
	expect_val(&c, "full", "refill_partial_sos", 0);
	expect_val(&c, "full", "refill_zero_sos", 0);
	expect_val(&c, "full", "refill_fail_alloc_sos", 0);
	expect_val(&c, "full", "refill_fail_map_sos", 0);
	expect_val(&c, "full", "refill_fail_lent_sos", 0);
}

static void case_partial_cap_and_partial_fail(void)
{
	struct nss_diag d;
	struct capture c;

	nss_diag_reset(&d);
	nss_diag_refill_done(&d, NSS_REFILL_SRC_SOS, 128, 64,
			     NSS_REFILL_STOP_CAP);
	nss_diag_sos_poll_done(&d, 64);
	render(&d, &c);
	expect_val(&c, "partial-cap", "refill_partial_sos", 1);
	expect_val(&c, "partial-cap", "refill_full_sos", 0);
	expect_val(&c, "partial-cap", "refill_zero_sos", 0);
	expect_val(&c, "partial-cap", "refill_posted_sos", 64);
	expect_val(&c, "partial-cap", "refill_posted_total", 64);
	expect_val(&c, "partial-cap", "sos_polls", 1);
	expect_val(&c, "partial-cap", "sos_polls_zero", 0);
	expect_val(&c, "partial-cap", "sos_zero_cap", 0);
	expect_val(&c, "partial-cap", "refill_fail_alloc_sos", 0);

	nss_diag_reset(&d);
	nss_diag_refill_done(&d, NSS_REFILL_SRC_SOS, 128, 10,
			     NSS_REFILL_STOP_ALLOC_FAIL);
	nss_diag_sos_poll_done(&d, 10);
	render(&d, &c);
	expect_val(&c, "partial-fail", "refill_partial_sos", 1);
	expect_val(&c, "partial-fail", "refill_fail_alloc_sos", 1);
	expect_val(&c, "partial-fail", "refill_zero_sos", 0);
	expect_val(&c, "partial-fail", "sos_zero_alloc_fail", 0);
	expect_val(&c, "partial-fail", "refill_posted_sos", 10);
}

static void case_zero_reason(const char *name, enum nss_refill_stop stop,
			     const char *reason_key, const char *fail_key)
{
	struct nss_diag d;
	struct capture c;

	nss_diag_reset(&d);
	nss_diag_refill_done(&d, NSS_REFILL_SRC_SOS, 128, 0, stop);
	nss_diag_sos_poll_done(&d, 0);
	render(&d, &c);
	check_schema(&c, name);
	expect_val(&c, name, "irq_sos", 0);
	expect_val(&c, name, "sos_polls", 1);
	expect_val(&c, name, "sos_polls_zero", 1);
	expect_val(&c, name, "refill_calls_sos", 1);
	expect_val(&c, name, "refill_posted_sos", 0);
	expect_val(&c, name, "refill_posted_total", 0);
	expect_val(&c, name, "refill_full_sos", 0);
	expect_val(&c, name, "refill_partial_sos", 0);
	expect_val(&c, name, "refill_zero_sos", 1);
	expect_val(&c, name, reason_key, 1);
	if (fail_key)
		expect_val(&c, name, fail_key, 1);
	else
		expect_val(&c, name, "refill_fail_alloc_sos", 0);
}

static void case_source_separation(void)
{
	struct nss_diag d;
	struct capture c;

	nss_diag_reset(&d);
	nss_diag_refill_done(&d, NSS_REFILL_SRC_N2H, 128, 128,
			     NSS_REFILL_STOP_BUDGET);
	nss_diag_refill_done(&d, NSS_REFILL_SRC_N2H, 128, 0,
			     NSS_REFILL_STOP_RING_FULL);
	nss_diag_refill_done(&d, NSS_REFILL_SRC_N2H, 128, 50,
			     NSS_REFILL_STOP_ALLOC_FAIL);
	nss_diag_refill_done(&d, NSS_REFILL_SRC_SOS, 128, 0,
			     NSS_REFILL_STOP_CAP);
	nss_diag_sos_poll_done(&d, 0);
	render(&d, &c);
	check_schema(&c, "sources");
	expect_val(&c, "sources", "irq_sos", 0);
	expect_val(&c, "sources", "sos_polls", 1);
	expect_val(&c, "sources", "sos_polls_zero", 1);
	expect_val(&c, "sources", "sos_zero_cap", 1);
	expect_val(&c, "sources", "sos_zero_ring_full", 0);
	expect_val(&c, "sources", "sos_zero_alloc_fail", 0);
	expect_val(&c, "sources", "refill_calls_sos", 1);
	expect_val(&c, "sources", "refill_calls_n2h", 3);
	expect_val(&c, "sources", "refill_posted_sos", 0);
	expect_val(&c, "sources", "refill_posted_n2h", 178);
	expect_val(&c, "sources", "refill_posted_total", 178);
	expect_val(&c, "sources", "refill_full_sos", 0);
	expect_val(&c, "sources", "refill_full_n2h", 1);
	expect_val(&c, "sources", "refill_partial_sos", 0);
	expect_val(&c, "sources", "refill_partial_n2h", 1);
	expect_val(&c, "sources", "refill_zero_sos", 1);
	expect_val(&c, "sources", "refill_zero_n2h", 1);
	expect_val(&c, "sources", "refill_fail_alloc_sos", 0);
	expect_val(&c, "sources", "refill_fail_alloc_n2h", 1);
	expect_val(&c, "sources", "refill_fail_map_sos", 0);
	expect_val(&c, "sources", "refill_fail_lent_sos", 0);
}

static void case_large_values(void)
{
	struct nss_diag d;
	struct capture c;
	u64 want = 3ULL * 2147483647ULL;

	nss_diag_reset(&d);
	for (int i = 0; i < 3; i++)
		nss_diag_refill_done(&d, NSS_REFILL_SRC_SOS, INT_MAX,
				     INT_MAX, NSS_REFILL_STOP_BUDGET);
	render(&d, &c);
	check_schema(&c, "large");
	expect_val(&c, "large", "refill_calls_sos", 3);
	expect_val(&c, "large", "refill_full_sos", 3);
	expect_val(&c, "large", "refill_posted_sos", want);
	expect_val(&c, "large", "refill_posted_total", want);
	if (want <= 0xffffffffULL)
		fail("large", "test value is not beyond 32 bits");
}

static void case_concurrency(void)
{
	struct nss_diag d;
	struct capture c;
	pthread_t th[4];
	struct thread_arg arg = { .d = &d, .iters = 25000 };
	u64 calls = 4ULL * arg.iters;

	nss_diag_reset(&d);
	for (int i = 0; i < 4; i++)
		if (pthread_create(&th[i], NULL, diag_worker, &arg) != 0) {
			fail("concurrency", "pthread_create failed");
			return;
		}
	for (int i = 0; i < 4; i++)
		pthread_join(th[i], NULL);
	render(&d, &c);
	check_schema(&c, "concurrency");
	expect_val(&c, "concurrency", "irq_sos", calls);
	expect_val(&c, "concurrency", "sos_polls", calls);
	expect_val(&c, "concurrency", "sos_polls_zero", 0);
	expect_val(&c, "concurrency", "refill_calls_sos", calls);
	expect_val(&c, "concurrency", "refill_posted_sos", calls * 128ULL);
	expect_val(&c, "concurrency", "refill_posted_total", calls * 128ULL);
	expect_val(&c, "concurrency", "refill_full_sos", calls);
	expect_val(&c, "concurrency", "refill_calls_n2h", 0);
}

int main(void)
{
	case_reset_and_no_reset_on_read();
	case_full();
	case_partial_cap_and_partial_fail();
	case_zero_reason("zero-cap", NSS_REFILL_STOP_CAP, "sos_zero_cap", NULL);
	case_zero_reason("zero-ring-full", NSS_REFILL_STOP_RING_FULL,
			 "sos_zero_ring_full", NULL);
	case_zero_reason("zero-alloc-fail", NSS_REFILL_STOP_ALLOC_FAIL,
			 "sos_zero_alloc_fail", "refill_fail_alloc_sos");
	case_zero_reason("zero-map-fail", NSS_REFILL_STOP_MAP_FAIL,
			 "sos_zero_map_fail", "refill_fail_map_sos");
	case_zero_reason("zero-lent-fail", NSS_REFILL_STOP_LENT_FAIL,
			 "sos_zero_lent_fail", "refill_fail_lent_sos");
	case_zero_reason("zero-other", NSS_REFILL_STOP_OTHER,
			 "sos_zero_other", NULL);
	case_source_separation();
	case_large_values();
	case_concurrency();

	if (failures) {
		fprintf(stderr, "NSS-DIAG UNIT FAILED: %d failure(s)\n", failures);
		return 1;
	}
	printf("NSS-DIAG UNIT OK: full/partial/zero/cap/ring_full/alloc/map/lent/noop, sources, large, concurrency, read-only stable\n");
	return 0;
}
