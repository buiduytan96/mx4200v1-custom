/* Verify smp_wmb/smp_rmb ordering of the real nss_diag.h on both reset edges
 * and both reader edges with event-recording atomic/barrier stubs.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned long long u64;
typedef struct { long long counter; } atomic64_t;

enum ev_type {
	EV_SEQ_SET = 1,
	EV_SEQ_INC,
	EV_SEQ_READ,
	EV_CLEAR,
	EV_INC,
	EV_ADD,
	EV_READ,
	EV_WMB,
	EV_RMB,
};
#define MAX_EV 4096
static int events[MAX_EV];
static int nev;
static atomic64_t *active_seq;

static void rec(int ev)
{
	if (nev < MAX_EV)
		events[nev++] = ev;
}
static int is_seq(const atomic64_t *v)
{
	return active_seq && v == (const atomic64_t *)active_seq;
}
static long long atomic64_read(const atomic64_t *v)
{
	rec(is_seq(v) ? EV_SEQ_READ : EV_READ);
	return __atomic_load_n(&v->counter, __ATOMIC_RELAXED);
}
static void atomic64_set(atomic64_t *v, long long i)
{
	rec(is_seq(v) ? EV_SEQ_SET : EV_CLEAR);
	__atomic_store_n(&v->counter, i, __ATOMIC_RELAXED);
}
static void atomic64_inc(atomic64_t *v)
{
	rec(is_seq(v) ? EV_SEQ_INC : EV_INC);
	__atomic_fetch_add(&v->counter, 1, __ATOMIC_RELAXED);
}
#ifndef __aligned
#define __aligned(x) __attribute__((aligned(x)))
#endif
#define READ_ONCE(x) \
	(rec(EV_READ), __atomic_load_n(&(x), __ATOMIC_RELAXED))
#define WRITE_ONCE(x, v) do { \
	rec(EV_CLEAR); \
	__atomic_store_n(&(x), (v), __ATOMIC_RELAXED); \
} while (0)
#define smp_wmb() rec(EV_WMB)
#define smp_rmb() rec(EV_RMB)

#include "nss_diag.h"

static int failures;
static void fail(const char *name, const char *msg)
{
	fprintf(stderr, "BARRIER FAIL [%s]: %s\n", name, msg);
	failures++;
}
static void noop_emit(void *ctx, const char *key, u64 value)
{
	(void)ctx;
	(void)key;
	(void)value;
}
static long long seq_val(struct nss_diag *d)
{
	return __atomic_load_n(&d->snapshot_seq.counter, __ATOMIC_RELAXED);
}

int main(void)
{
	struct nss_diag d;
	int i, nclear = 0, nread = 0;

	/* Cold init must clear an uninitialized stack object and set seq=0. */
	memset(&d, 0x5a, sizeof(d));
	active_seq = NULL;
	nss_diag_init(&d);
	if (seq_val(&d) != 0)
		fail("init", "snapshot_seq not zero");
	active_seq = &d.snapshot_seq;
	nev = 0;
	nss_diag_emit(&d, noop_emit, NULL);
	active_seq = NULL;
	if (events[0] != EV_SEQ_READ || events[1] != EV_RMB)
		fail("init-emit", "missing first reader rmb");
	if (events[nev - 2] != EV_RMB || events[nev - 1] != EV_SEQ_READ)
		fail("init-emit", "missing second reader rmb");

	/* Writer: seq odd -> wmb -> clear data -> wmb -> seq even. */
	nev = 0;
	active_seq = &d.snapshot_seq;
	nss_diag_reset(&d);
	active_seq = NULL;
	if (nev < 4)
		fail("reset", "too few events");
	if (events[0] != EV_SEQ_INC || events[1] != EV_WMB)
		fail("reset", "first edge must be seq odd then smp_wmb");
	if (events[nev - 2] != EV_WMB || events[nev - 1] != EV_SEQ_INC)
		fail("reset", "second edge must be smp_wmb then seq even");
	for (i = 2; i < nev - 2; i++) {
		if (events[i] == EV_CLEAR)
			nclear++;
		else
			fail("reset", "unexpected event inside reset data window");
	}
	if (nclear != 34)
		fail("reset", "expected all 34 counters cleared between wmb edges");
	if (seq_val(&d) != 2)
		fail("reset", "snapshot_seq must be 2 after first reset");
	if (events[0] != EV_SEQ_INC || events[nev - 1] != EV_SEQ_INC)
		fail("reset", "seq increments missing at both edges");

	/* Reader: seq -> rmb -> data reads -> rmb -> seq. */
	nev = 0;
	active_seq = &d.snapshot_seq;
	nss_diag_emit(&d, noop_emit, NULL);
	active_seq = NULL;
	if (nev < 4)
		fail("emit", "too few events");
	if (events[0] != EV_SEQ_READ || events[1] != EV_RMB)
		fail("emit", "first edge must be seq read then smp_rmb");
	if (events[nev - 2] != EV_RMB || events[nev - 1] != EV_SEQ_READ)
		fail("emit", "second edge must be smp_rmb then seq read");
	for (i = 2; i < nev - 2; i++) {
		if (events[i] == EV_READ)
			nread++;
		else
			fail("emit", "unexpected event inside emit data window");
	}
	if (nread != 34)
		fail("emit", "expected all 34 counters read between rmb edges");
	if (seq_val(&d) != 2)
		fail("emit", "read must not reset seq");

	if (failures) {
		fprintf(stderr, "NSS-DIAG BARRIER FAILED: %d failure(s)\n", failures);
		return 1;
	}
	printf("NSS-DIAG BARRIER OK: init/write/read order; wmb after odd and before even; rmb after/before seq edges; 34 clears/reads incl READ_ONCE/WRITE_ONCE\n");
	return 0;
}