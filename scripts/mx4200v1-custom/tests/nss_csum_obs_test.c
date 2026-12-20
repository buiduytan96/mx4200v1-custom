/* SPDX-License-Identifier: GPL-2.0-only */
/* Offline unit test for the observer-only N2H checksum flag counters. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned short u16;
typedef unsigned long long u64;
#ifndef __aligned
#define __aligned(x) __attribute__((aligned(x)))
#endif
/* Track READ_ONCE/WRITE_ONCE at the shared u64 boundary so the test fails
 * unless both updates and reads use the kernel accessors. */
static int rd_once_calls, wr_once_calls;
static inline u64 obs_track_read(const u64 *p)
{
	rd_once_calls++;
	return *(const volatile u64 *)p;
}
static inline void obs_track_write(u64 *p, u64 v)
{
	wr_once_calls++;
	*(volatile u64 *)p = v;
}
#define READ_ONCE(x) obs_track_read(&(x))
#define WRITE_ONCE(x, v) obs_track_write(&(x), (v))

#include "nss_csum_obs.h"

/* Local N2H descriptor layout at the 12.5 ABI commit; nss_drv.h asserts the
 * same facts in the kernel build. */
struct test_n2h_descriptor {
	uint32_t interface_num;
	uint32_t buffer;
	uint16_t buffer_len;
	uint16_t payload_len;
	uint16_t payload_offs;
	uint16_t bit_flags;
	uint8_t buffer_type;
	uint8_t response_type;
	uint8_t pri;
	uint8_t service_code;
	uint32_t reserved;
	uint64_t opaque;
};

_Static_assert(sizeof(struct test_n2h_descriptor) == 32, "N2H size");
_Static_assert(offsetof(struct test_n2h_descriptor, bit_flags) == 14,
	       "N2H bit_flags offset");
_Static_assert(offsetof(struct test_n2h_descriptor, buffer_type) == 16,
	       "N2H buffer_type offset");
_Static_assert(NSS_N2H_FLAG_IPV4_IP_CHECKSUM_VALID == 0x0001, "0x1 flag");
_Static_assert(NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID == 0x0002,
	       "0x2 flag");
_Static_assert(sizeof(struct nss_csum_obs_queue) == 64, "queue cacheline");
_Static_assert(_Alignof(struct nss_csum_obs_queue) >= 64, "queue align");
_Static_assert(sizeof(struct nss_csum_obs) == 256, "observer size");
_Static_assert(_Alignof(struct nss_csum_obs) >= 64, "observer align");

#define CAP 8192
struct capture { char buf[CAP]; size_t len; };
static int failures;

static void fail(const char *name, const char *msg)
{
	fprintf(stderr, "FAIL [%s]: %s\n", name, msg);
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

static void expect_class(const char *name, u16 flags, unsigned int want)
{
	unsigned int got = nss_csum_obs_class(flags);

	if (got != want) {
		char msg[128];

		snprintf(msg, sizeof(msg), "flags %#x got %u want %u",
			 flags, got, want);
		fail(name, msg);
	}
}

static void case_flags_classification(void)
{
	expect_class("class", 0x0000, 0);
	expect_class("class", 0x0001, 1);
	expect_class("class", 0x0002, 2);
	expect_class("class", 0x0003, 3);
	/* FIRST/LAST segment, ABI high bits and unknown bits do not change
	 * the low two checksum-valid verdicts. */
	expect_class("class", 0x0004, 0);
	expect_class("class", 0x0008, 0);
	expect_class("class", 0x000c, 0);
	expect_class("class", 0x8004, 0);
	expect_class("class", 0x8001, 1);
	expect_class("class", 0x4002, 2);
	expect_class("class", 0x4003, 3);
	expect_class("class", 0xfffe, 2);
	expect_class("class", 0xffff, 3);
	expect_class("class", 0x001c, 0);
	expect_class("class", 0x001f, 3);
}

static const char *const expected_keys[] = {
	"csum_obs_version",
	"q0_total", "q0_none", "q0_hdr_only", "q0_l4_only", "q0_both",
	"q1_total", "q1_none", "q1_hdr_only", "q1_l4_only", "q1_both",
	"q2_total", "q2_none", "q2_hdr_only", "q2_l4_only", "q2_both",
	"q3_total", "q3_none", "q3_hdr_only", "q3_l4_only", "q3_both",
	"total", "flags_none", "flags_hdr_only", "flags_l4_only",
	"flags_both", "flags_l4_clear", "flags_l4_set", "flags_hdr_clear",
	"flags_hdr_set",
};
#define NKEYS ((int)(sizeof(expected_keys) / sizeof(expected_keys[0])))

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
			fail(name, "unexpected/missing key order");
			return;
		}
		for (q = p + klen + 1; q < nl; q++) {
			if (*q < '0' || *q > '9') {
				fail(name, "non-decimal output");
				return;
			}
		}
		p = nl + 1;
	}
	if (*p != 0)
		fail(name, "extra output lines");
	if (strstr(c->buf, "0x") || strstr(c->buf, "iface") ||
	    strstr(c->buf, "ptr") || strstr(c->buf, "MAC"))
		fail(name, "identifier-like output");
}

static void render(struct nss_csum_obs *obs, struct capture *c)
{
	memset(c, 0, sizeof(*c));
	nss_csum_obs_emit(obs, emit_cb, c);
}

static void expect_zero_output(struct nss_csum_obs *obs, const char *name)
{
	struct capture c;

	render(obs, &c);
	check_schema(&c, name);
	expect_val(&c, name, "csum_obs_version", 1);
	for (int i = 1; i < NKEYS; i++)
		expect_val(&c, name, expected_keys[i], 0);
}

static void case_init_reset_and_read_only(void)
{
	struct nss_csum_obs obs;
	struct capture a, b;
	int r0, w0;

	memset(&obs, 0x5a, sizeof(obs));
	r0 = rd_once_calls;
	w0 = wr_once_calls;
	nss_csum_obs_init(&obs);
	expect_int("init-accessors", "reset writes", wr_once_calls - w0, 16);
	expect_int("init-accessors", "reset reads", rd_once_calls - r0, 0);
	expect_zero_output(&obs, "init");
	render(&obs, &a);
	render(&obs, &b);
	if (a.len != b.len || memcmp(a.buf, b.buf, a.len) != 0)
		fail("init", "reading mutated observer state");

	r0 = rd_once_calls;
	w0 = wr_once_calls;
	nss_csum_obs_reset(&obs);
	expect_int("reset-accessors", "writes", wr_once_calls - w0, 16);
	expect_int("reset-accessors", "reads", rd_once_calls - r0, 0);
	expect_zero_output(&obs, "reset-empty");

	nss_csum_obs_reset(&obs);
	expect_zero_output(&obs, "reset-again");
}

static void case_batch_aggregate_and_reset(void)
{
	struct nss_csum_obs obs;
	struct capture c;
	struct nss_csum_obs_snapshot snap;
	struct nss_csum_obs_batch b0 = { { 0 } };
	struct nss_csum_obs_batch b1 = { { 0 } };
	struct nss_csum_obs_batch b3 = { { 0 } };
	struct nss_csum_obs_batch zero = { { 0 } };
	int r0, w0;

	memset(&obs, 0x5a, sizeof(obs));
	nss_csum_obs_init(&obs);

	nss_csum_obs_note(&b0, 0x0000);
	nss_csum_obs_note(&b0, 0x0001);
	nss_csum_obs_note(&b0, 0x0002);
	nss_csum_obs_note(&b0, 0x0003);
	nss_csum_obs_note(&b0, 0x8000);
	nss_csum_obs_note(&b0, 0x8001);
	nss_csum_obs_note(&b0, 0x4002);
	nss_csum_obs_note(&b0, 0x4003);
	nss_csum_obs_note(&b0, 0xfffe);
	nss_csum_obs_note(&b0, 0xffff);
	/* q0: none=2 hdr=2 l4=3 both=3 total=10 */

	nss_csum_obs_note(&b1, 0x0000);
	nss_csum_obs_note(&b1, 0x0001);
	nss_csum_obs_note(&b1, 0x2002);
	nss_csum_obs_note(&b1, 0x2003);
	nss_csum_obs_note(&b1, 0x000c); /* both segment bits, no verdicts */
	/* q1: none=2 hdr=1 l4=1 both=1 total=5 */

	nss_csum_obs_note(&b3, 0x0003);
	/* q3: none=0 hdr=0 l4=0 both=1 total=1 */

	{
		int r0 = rd_once_calls, w0 = wr_once_calls;

		nss_csum_obs_flush(&obs, 0, &b0);
		expect_int("flush-accessors", "q0 writes",
			   wr_once_calls - w0, 4);
		expect_int("flush-accessors", "q0 reads",
			   rd_once_calls - r0, 4);
	}
	{
		int r0 = rd_once_calls, w0 = wr_once_calls;

		nss_csum_obs_flush(&obs, 1, &b1);
		expect_int("flush-accessors", "q1 writes",
			   wr_once_calls - w0, 4);
		expect_int("flush-accessors", "q1 reads",
			   rd_once_calls - r0, 4);
	}
	{
		int r0 = rd_once_calls, w0 = wr_once_calls;

		nss_csum_obs_flush(&obs, 1, &zero);
		expect_int("flush-zero", "writes", wr_once_calls - w0, 0);
		expect_int("flush-zero", "reads", rd_once_calls - r0, 0);
	}
	{
		int r0 = rd_once_calls, w0 = wr_once_calls;

		nss_csum_obs_flush(&obs, 3, &b3);
		expect_int("flush-one", "writes", wr_once_calls - w0, 1);
		expect_int("flush-one", "reads", rd_once_calls - r0, 1);
	}
	{
		int r0 = rd_once_calls, w0 = wr_once_calls;

		nss_csum_obs_flush(&obs, -1, &b0);
		nss_csum_obs_flush(&obs, NSS_CSUM_OBS_QUEUES, &b0);
		expect_int("flush-invalid", "writes", wr_once_calls - w0, 0);
		expect_int("flush-invalid", "reads", rd_once_calls - r0, 0);
	}

	r0 = rd_once_calls;
	w0 = wr_once_calls;
	nss_csum_obs_read(&obs, &snap);
	expect_int("read-accessors", "reads", rd_once_calls - r0, 16);
	expect_int("read-accessors", "writes", wr_once_calls - w0, 0);
	if (snap.total != 16 || snap.q[0][0] != 2 || snap.q[0][1] != 2 ||
	    snap.q[0][2] != 3 || snap.q[0][3] != 3 ||
	    snap.q[1][0] != 2 || snap.q[1][1] != 1 ||
	    snap.q[1][2] != 1 || snap.q[1][3] != 1 ||
	    snap.q[2][0] != 0 || snap.q[2][3] != 0 ||
	    snap.q[3][3] != 1)
		fail("aggregate", "queue snapshot mismatch");

	render(&obs, &c);
	check_schema(&c, "aggregate");
	expect_val(&c, "aggregate", "csum_obs_version", 1);
	expect_val(&c, "aggregate", "q0_total", 10);
	expect_val(&c, "aggregate", "q0_none", 2);
	expect_val(&c, "aggregate", "q0_hdr_only", 2);
	expect_val(&c, "aggregate", "q0_l4_only", 3);
	expect_val(&c, "aggregate", "q0_both", 3);
	expect_val(&c, "aggregate", "q1_total", 5);
	expect_val(&c, "aggregate", "q1_none", 2);
	expect_val(&c, "aggregate", "q1_hdr_only", 1);
	expect_val(&c, "aggregate", "q1_l4_only", 1);
	expect_val(&c, "aggregate", "q1_both", 1);
	expect_val(&c, "aggregate", "q2_total", 0);
	expect_val(&c, "aggregate", "q2_none", 0);
	expect_val(&c, "aggregate", "q2_both", 0);
	expect_val(&c, "aggregate", "q3_total", 1);
	expect_val(&c, "aggregate", "q3_both", 1);
	expect_val(&c, "aggregate", "total", 16);
	expect_val(&c, "aggregate", "flags_none", 4);
	expect_val(&c, "aggregate", "flags_hdr_only", 3);
	expect_val(&c, "aggregate", "flags_l4_only", 4);
	expect_val(&c, "aggregate", "flags_both", 5);
	expect_val(&c, "aggregate", "flags_l4_clear", 7);
	expect_val(&c, "aggregate", "flags_l4_set", 9);
	expect_val(&c, "aggregate", "flags_hdr_clear", 8);
	expect_val(&c, "aggregate", "flags_hdr_set", 8);

	/* A second flush adds; a flush of zero counts preserves totals. */
	nss_csum_obs_flush(&obs, 2, &zero);
	nss_csum_obs_flush(&obs, 3, &b3);
	render(&obs, &c);
	expect_val(&c, "aggregate2", "total", 17);
	expect_val(&c, "aggregate2", "q3_both", 2);
	expect_val(&c, "aggregate2", "flags_both", 6);

	r0 = rd_once_calls;
	w0 = wr_once_calls;
	nss_csum_obs_reset(&obs);
	expect_int("reset-traffic-accessors", "writes",
		   wr_once_calls - w0, 16);
	expect_int("reset-traffic-accessors", "reads",
		   rd_once_calls - r0, 0);
	expect_zero_output(&obs, "reset-after-traffic");
	memset(&b3, 0, sizeof(b3));
	nss_csum_obs_note(&b3, 0x0001);
	nss_csum_obs_flush(&obs, 3, &b3);
	render(&obs, &c);
	expect_val(&c, "post-reset", "total", 1);
	expect_val(&c, "post-reset", "flags_hdr_only", 1);
	expect_val(&c, "post-reset", "flags_l4_clear", 1);
	expect_val(&c, "post-reset", "flags_hdr_set", 1);
}

int main(void)
{
	case_flags_classification();
	case_init_reset_and_read_only();
	case_batch_aggregate_and_reset();

	if (failures) {
		fprintf(stderr, "NSS-CSUM-OBS UNIT FAILED: %d failure(s)\n",
			failures);
		return 1;
	}
	printf("NSS-CSUM-OBS UNIT OK: ABI offset/flag checks, 0/1/2/3 + unknown bits, per-queue batch aggregate, READ_ONCE/WRITE_ONCE updates+reset, reset/init, stable schema, no identifiers\n");
	return 0;
}
