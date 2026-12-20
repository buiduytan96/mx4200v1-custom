/* Offline regression harness: real nss_log_shadow_* functions from nss_ring.c. */
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long long u64;

#define NSS_LOG_COOKIE 0xff785634U
#define NSS_LOG_LINE_WIDTH 132
#define NSS_LOG_SHADOW_ENTRIES 1024
#define MAX_RING 2048
#define __aligned(x) __attribute__((aligned(x)))

struct nss_log_entry {
	u64 sequence_num;
	u32 cookie;
	u32 thread_num;
	u32 timestamp;
	char message[NSS_LOG_LINE_WIDTH];
} __aligned(32);
struct nss_log_descriptor {
	u32 cookie;
	u32 log_nentries;
	u32 current_entry;
	u8 pad[20];
	struct nss_log_entry log_ring_buffer[];
} __aligned(32);
struct seq_file { char buf[65536]; size_t len; };
struct device { int dummy; };
struct hrtimer { int active; u64 expires; };
typedef struct { int held; } spinlock_t;
struct nss_core {
	struct nss_log_descriptor *log;
	u32 log_entries;
	struct nss_log_entry *shadow;
	u32 shadow_seen;
	u32 shadow_held;
	struct hrtimer shadow_timer;
	spinlock_t shadow_lock;
	struct device *dev;
};

static unsigned int nss_log_poll_us = 200;
static u64 fake_now;
static int callbacks, starts, cancels, forwards;
static u64 forward_interval;
static char out_buf[65536];
static size_t out_len;
static char err_buf[65536];
static size_t err_len;

struct fake_spinlock_irqsave_guard { spinlock_t *l; int once; };
static inline struct fake_spinlock_irqsave_guard
fake_spinlock_irqsave_ctor(spinlock_t *l)
{
	if (l->held)
		exit(2);
	l->held = 1;
	return (struct fake_spinlock_irqsave_guard){ .l = l, .once = 1 };
}
static inline void
fake_spinlock_irqsave_guard_dtor(struct fake_spinlock_irqsave_guard *g)
{
	if (g->l) {
		g->l->held = 0;
		g->l = NULL;
	}
}
#define guard(n) struct fake_##n##_guard n##_guard \
	__attribute__((cleanup(fake_##n##_guard_dtor))) = fake_##n##_ctor
#define scoped_guard(n, ...) \
	for (struct fake_##n##_guard n##_guard \
	     __attribute__((cleanup(fake_##n##_guard_dtor))) = \
			fake_##n##_ctor(__VA_ARGS__); \
	     n##_guard.once; n##_guard.once = 0)

#define READ_ONCE(x) (*(const volatile __typeof__(x) *)&(x))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
typedef u64 ktime_t;
enum hrtimer_restart { HRTIMER_NORESTART = 0, HRTIMER_RESTART = 1 };
#define HRTIMER_MODE_REL 0
#define CLOCK_MONOTONIC 0
static inline u64 us_to_ktime(unsigned int us) { return (u64)us * 1000; }
static int hrtimer_start(struct hrtimer *t, ktime_t iv, int mode)
{
	(void)mode;
	t->expires = fake_now + iv;
	t->active = 1;
	starts++;
	return 0;
}
static int hrtimer_cancel(struct hrtimer *t)
{
	int was = t->active;

	t->active = 0;
	cancels++;
	return was;
}
static u64 hrtimer_forward_now(struct hrtimer *t, ktime_t iv)
{
	t->expires = fake_now + iv;
	forwards++;
	forward_interval = iv;
	return 0;
}
static void append(char *b, size_t *n, size_t cap, const char *fmt, va_list ap)
{
	int r;

	if (*n >= cap - 1)
		return;
	r = vsnprintf(b + *n, cap - *n, fmt, ap);
	if (r > 0) {
		*n += (size_t)r;
		if (*n > cap - 1)
			*n = cap - 1;
	}
}
static void seq_printf(struct seq_file *s, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	append(s->buf, &s->len, sizeof(s->buf), fmt, ap);
	va_end(ap);
}
static void dev_err(struct device *d, const char *fmt, ...)
{
	va_list ap;

	(void)d;
	va_start(ap, fmt);
	append(err_buf, &err_len, sizeof(err_buf), fmt, ap);
	va_end(ap);
}

#include "nss_log_shadow_generated.h"

struct log_store_t { struct nss_log_descriptor d; struct nss_log_entry e[MAX_RING]; };
static struct log_store_t log_store;
static struct nss_log_entry shadow_store[NSS_LOG_SHADOW_ENTRIES];
static struct seq_file seq;
static int failures;

static void fail(const char *name, const char *msg)
{
	fprintf(stderr, "NSS-LOG-SHADOW FAIL [%s]: %s\n", name, msg);
	failures++;
}
static void expect_int(const char *name, const char *what, long long got,
		       long long want)
{
	char msg[192];

	if (got != want) {
		snprintf(msg, sizeof(msg), "%s got %lld want %lld", what, got, want);
		fail(name, msg);
	}
}
static void io_reset(void)
{
	memset(out_buf, 0, sizeof(out_buf));
	out_len = 0;
	memset(err_buf, 0, sizeof(err_buf));
	err_len = 0;
	memset(&seq, 0, sizeof(seq));
}
static void core_init(struct nss_core *c, u32 n)
{
	memset(c, 0, sizeof(*c));
	memset(&log_store, 0, sizeof(log_store));
	memset(shadow_store, 0, sizeof(shadow_store));
	c->log = &log_store.d;
	c->log_entries = n;
	c->shadow = shadow_store;
	log_store.d.log_nentries = n;
	log_store.d.cookie = NSS_LOG_COOKIE;
	fake_now = 0;
	callbacks = starts = cancels = forwards = 0;
	forward_interval = 0;
	io_reset();
}
static void firmware_advance(struct nss_core *c, u32 written)
{
	u32 n = c->log_entries, old = c->log->current_entry, first, seq;

	if (!c->log)
		return;
	if (!n || written <= old) {
		c->log->current_entry = written;
		return;
	}
	first = written > n ? written - n : 0;
	if (old > first)
		first = old;
	for (seq = first; seq < written; seq++) {
		struct nss_log_entry *e = &c->log->log_ring_buffer[seq % n];

		memset(e, 0, sizeof(*e));
		e->sequence_num = seq;
		e->cookie = NSS_LOG_COOKIE;
		snprintf(e->message, sizeof(e->message), "line-%u", seq);
	}
	c->log->current_entry = written;
}
static int sim_run(struct nss_core *c, int max_cb)
{
	int fired = 0;

	while (fired < max_cb && c->shadow_timer.active) {
		enum hrtimer_restart r;

		if (c->shadow_timer.expires > fake_now)
			fake_now = c->shadow_timer.expires;
		c->shadow_timer.active = 0;
		r = nss_log_shadow_tick(&c->shadow_timer);
		fired++;
		callbacks++;
		if (r == HRTIMER_RESTART) {
			if (c->shadow_timer.expires <= fake_now)
				exit(2);
			c->shadow_timer.active = 1;
		} else {
			c->shadow_timer.active = 0;
		}
	}
	return fired;
}
static void show(struct nss_core *c)
{
	io_reset();
	expect_int("show_ring", "rc", nss_log_show_ring(c, &seq), 0);
}
static int has_out(const char *s) { return strstr(seq.buf, s) != NULL; }
static int has_err(const char *s) { return strstr(err_buf, s) != NULL; }
static void expect_entries(const char *name, struct nss_core *c, u32 first,
			   u32 count)
{
	u32 i;

	expect_int(name, "held", c->shadow_held, count);
	for (i = 0; i < count; i++) {
		if (c->shadow[i].sequence_num != first + i ||
		    c->shadow[i].cookie != NSS_LOG_COOKIE) {
			char msg[128];

			snprintf(msg, sizeof(msg), "entry %u wrong seq=%llu", i,
				 c->shadow[i].sequence_num);
			fail(name, msg);
			return;
		}
	}
}

static void case_no_early_stop(void)
{
	struct nss_core c;

	/* incomplete/empty paths keep restarting */
	core_init(&c, 0);
	nss_log_shadow_start(&c);
	expect_int("zero-log", "ticks", sim_run(&c, 3), 3);
	expect_int("zero-log", "active", c.shadow_timer.active, 1);
	expect_int("zero-log", "lock", c.shadow_lock.held, 0);

	core_init(&c, MAX_RING);
	nss_log_shadow_start(&c);
	expect_int("seen-eq-no-new", "ticks", sim_run(&c, 3), 3);
	expect_int("seen-eq-no-new", "active", c.shadow_timer.active, 1);
	expect_int("seen-eq-no-new", "forwards", forwards, 3);
	expect_int("seen-eq-no-new", "interval", (long long)forward_interval, 200000);

	core_init(&c, MAX_RING);
	nss_log_shadow_start(&c);
	firmware_advance(&c, 1023);
	expect_int("below-full", "ticks", sim_run(&c, 3), 3);
	expect_int("below-full", "held", c.shadow_held, 1023);
	expect_int("below-full", "active", c.shadow_timer.active, 1);
	expect_int("below-full", "forwards", forwards, 3);
	expect_entries("below-full", &c, 0, 1023);
}

static void case_full_by_tick_and_reader(void)
{
	struct nss_core c;

	/* full during tick, written stationary afterwards */
	core_init(&c, MAX_RING);
	nss_log_shadow_start(&c);
	firmware_advance(&c, 1024);
	expect_int("tick-full", "callbacks", sim_run(&c, 200), 1);
	expect_int("tick-full", "active", c.shadow_timer.active, 0);
	expect_int("tick-full", "seen", c.shadow_seen, 1024);
	expect_int("tick-full", "forwards", forwards, 0);
	expect_entries("tick-full", &c, 0, 1024);
	expect_int("tick-full", "extra ticks", sim_run(&c, 200), 0);
	expect_entries("tick-full-kept", &c, 0, 1024);

	/* full by debugfs reader/walk; timer stays armed until next expiry */
	core_init(&c, MAX_RING);
	nss_log_shadow_start(&c);
	firmware_advance(&c, 1024);
	show(&c);
	expect_int("reader-full", "active after walk", c.shadow_timer.active, 1);
	expect_int("reader-full", "held", c.shadow_held, 1024);
	expect_int("reader-full", "ticks", sim_run(&c, 200), 1);
	expect_int("reader-full", "active after tick", c.shadow_timer.active, 0);
	expect_entries("reader-full-kept", &c, 0, 1024);
	show(&c);
	expect_int("reader-full", "no warning", has_out("lines arrived faster"), 0);

	/* reader fills, then new firmware writes: next tick stops, 1024 kept */
	core_init(&c, MAX_RING);
	nss_log_shadow_start(&c);
	firmware_advance(&c, 1024);
	show(&c);
	firmware_advance(&c, 1100);
	expect_int("reader-new", "ticks", sim_run(&c, 200), 1);
	expect_int("reader-new", "active", c.shadow_timer.active, 0);
	expect_int("reader-new", "held", c.shadow_held, 1024);
	expect_int("reader-new", "seen", c.shadow_seen, 1100);
	expect_entries("reader-new-kept", &c, 0, 1024);
	show(&c);
	expect_int("reader-new", "warning 76",
		   has_out("[76 lines arrived faster than they could be kept]"), 1);
}

static void case_warning_dump_overwrite(void)
{
	struct nss_core c;

	/* > cap and ring overwrite; warning only on seq read; dump unchanged */
	core_init(&c, 1500);
	nss_log_shadow_start(&c);
	firmware_advance(&c, 1500);
	expect_int("warning", "ticks", sim_run(&c, 200), 1);
	expect_int("warning", "active", c.shadow_timer.active, 0);
	expect_int("warning", "seen", c.shadow_seen, 1500);
	expect_entries("warning-kept", &c, 0, 1024);
	show(&c);
	expect_int("warning", "seq warning",
		   has_out("[476 lines arrived faster than they could be kept]"), 1);
	io_reset();
	nss_log_dump(&c, "coredump");
	expect_int("dump", "header", has_err("coredump: firmware log follows"), 1);
	expect_int("dump", "no warning", has_err("lines arrived faster"), 0);
	expect_int("dump", "first", has_err("fw[0] line-0"), 1);
	expect_int("dump", "last", has_err("fw[1023] line-1023"), 1);
	expect_int("dump", "stop", has_err("fw[1024]"), 0);

	/* overwrite before full keeps original ring calculation */
	core_init(&c, 32);
	nss_log_shadow_start(&c);
	firmware_advance(&c, 100);
	expect_int("overwrite", "tick", sim_run(&c, 1), 1);
	expect_int("overwrite", "held", c.shadow_held, 32);
	expect_int("overwrite", "active", c.shadow_timer.active, 1);
	expect_entries("overwrite-kept", &c, 68, 32);
	show(&c);
	expect_int("overwrite", "warning 68",
		   has_out("[68 lines arrived faster than they could be kept]"), 1);
}

static void case_stop_restart(void)
{
	struct nss_core c;

	core_init(&c, 1500);
	nss_log_shadow_start(&c);
	firmware_advance(&c, 1024);
	expect_int("restart", "fill", sim_run(&c, 200), 1);
	expect_int("restart", "inactive", c.shadow_timer.active, 0);
	expect_entries("restart-kept", &c, 0, 1024);
	nss_log_shadow_stop(&c);
	expect_int("restart", "cancel", cancels, 1);
	expect_int("restart", "still inactive", c.shadow_timer.active, 0);
	nss_log_shadow_start(&c);
	expect_int("restart", "rearmed", c.shadow_timer.active, 1);
	expect_int("restart", "reset held", c.shadow_held, 0);
	expect_int("restart", "reset seen", c.shadow_seen, 0);
	/* current_entry=1024, ring has 1024 entries, refill to full */
	expect_int("restart", "refill ticks", sim_run(&c, 200), 1);
	expect_int("restart", "refill held", c.shadow_held, 1024);
	expect_int("restart", "refill seen", c.shadow_seen, 1024);
	expect_int("restart", "inactive again", c.shadow_timer.active, 0);
	expect_entries("restart-refilled", &c, 0, 1024);
}

int main(void)
{
	case_no_early_stop();
	case_full_by_tick_and_reader();
	case_warning_dump_overwrite();
	case_stop_restart();
	if (failures) {
		fprintf(stderr, "NSS-LOG-SHADOW MOCK FAILED: %d failure(s)\n", failures);
		return 1;
	}
	printf("NSS-LOG-SHADOW MOCK OK: real take/tick/start/stop/walk/show/dump; no early stop; full tick/reader; kept entries; warning/dump; restart\n");
	return 0;
}
