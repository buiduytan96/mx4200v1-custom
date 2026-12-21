/* SPDX-License-Identifier: GPL-2.0-only */
/* Offline unit/oracle test for passive N2H L4-VALID vs software TCP checksum. */
#include <pthread.h>
#include <stdatomic.h>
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
typedef u16 __u16;
typedef u16 __be16;
typedef u32 __be32;
typedef u16 __sum16;
typedef u32 __wsum;

#ifndef __aligned
#define __aligned(x) __attribute__((aligned(x)))
#endif
#define __LITTLE_ENDIAN_BITFIELD 1
#define ETH_P_IP 0x0800
#define ETH_P_IPV6 0x86DD
#define ETH_P_8021Q 0x8100
#define ETH_P_8021AD 0x88A8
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
#define CHECKSUM_NONE 0
#define CHECKSUM_UNNECESSARY 1
#define CHECKSUM_COMPLETE 2
#define CHECKSUM_PARTIAL 3
#define VLAN_TAG_PRESENT 0x1000

static inline u16 htons(u16 x) { return __builtin_bswap16(x); }
static inline u16 ntohs(u16 x) { return __builtin_bswap16(x); }

struct in6_addr {
	union {
		u8 u6_addr8[16];
		__be32 s6_addr32[4];
	};
};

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

struct sk_buff {
	const unsigned char *data;
	unsigned int len;
	unsigned int data_len;
	int ip_summed;
	u16 protocol;
	bool encapsulation;
	u16 vlan_tci;
};

_Static_assert(sizeof(struct iphdr) == 20, "iphdr size");
_Static_assert(sizeof(struct ipv6hdr) == 40, "ipv6hdr size");
_Static_assert(sizeof(struct tcphdr) == 20, "tcphdr size");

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

static int trace_oob_calls;
static int trace_checksum_calls;

static inline __wsum csum_add(__wsum csum, __wsum addend)
{
	u32 res = (u32)csum;
	u32 add = (u32)addend;

	res += add;
	return (__wsum)(res + (res < add));
}

static inline __wsum csum_unfold(__sum16 n)
{
	return (__wsum)n;
}

/* Match Linux lib/checksum.c raw little-endian __wsum representation. */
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
static inline u16 csum_from32to16(u32 sum)
{
	sum += (sum >> 16) | (sum << 16);
	return (u16)(sum >> 16);
}
static inline __sum16 csum_fold(__wsum csum)
{
	u32 sum = (u32)csum;

	return (__sum16)((~sum - ((sum >> 16) | (sum << 16))) >> 16);
}
static inline __wsum csum_tracked(const void *buf, int len, __wsum wsum)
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
	result = csum_from32to16(result);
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
	u32 sum = (u32)csum;
	u32 ulen = __builtin_bswap32(len);
	u32 uproto = __builtin_bswap32(proto);
	int i;

	for (i = 0; i < 4; i++) {
		u32 w = saddr->s6_addr32[i];
		u32 old = sum;

		sum += w;
		sum += sum < old;
	}
	for (i = 0; i < 4; i++) {
		u32 w = daddr->s6_addr32[i];
		u32 old = sum;

		sum += w;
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

static __wsum skb_checksum_stub(const struct sk_buff *skb, int offset, int len,
				__wsum csum)
{
	if (offset < 0 || len < 0 || (unsigned int)offset > skb->len ||
	    (unsigned int)len > skb->len - (unsigned int)offset) {
		trace_oob_calls++;
		return 0;
	}
	if (!skb->data) {
		trace_oob_calls++;
		return 0;
	}
	trace_checksum_calls++;
	return csum_tracked(skb->data + offset, len, csum);
}

static long access_read_calls, access_write_calls;
static inline u64 track_read64(const u64 *p)
{
	__atomic_fetch_add(&access_read_calls, 1, __ATOMIC_RELAXED);
	return *(const volatile u64 *)p;
}
static inline u32 track_read32(const u32 *p)
{
	__atomic_fetch_add(&access_read_calls, 1, __ATOMIC_RELAXED);
	return *(const volatile u32 *)p;
}
static inline void track_write64(u64 *p, u64 v)
{
	__atomic_fetch_add(&access_write_calls, 1, __ATOMIC_RELAXED);
	*(volatile u64 *)p = v;
}
static inline void track_write32(u32 *p, u32 v)
{
	__atomic_fetch_add(&access_write_calls, 1, __ATOMIC_RELAXED);
	*(volatile u32 *)p = v;
}
#define READ_ONCE(x) (sizeof(x) == 8 ? (u64)track_read64((const u64 *)&(x)) : \
				     (u64)track_read32((const u32 *)&(x)))
#define WRITE_ONCE(x, v) do { \
	if (sizeof(x) == 8) { \
		track_write64((u64 *)&(x), (u64)(v)); \
	} else { \
		track_write32((u32 *)&(x), (u32)(v)); \
	} \
} while (0)

static unsigned long jiffies = 0x12345678UL;

#define skb_checksum skb_checksum_stub
#include "nss_csum_diag.h"
#undef skb_checksum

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

#define CAP 16384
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
static void render(const struct nss_csum_diag *d, struct capture *c)
{
	memset(c, 0, sizeof(*c));
	nss_csum_diag_emit(d, emit_cb, c);
}
static int get_val(const struct capture *c, const char *key, u64 *out)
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

	if (!get_val(c, key, &got) || got != want) {
		snprintf(msg, sizeof(msg), "%s got %llu want %llu",
			 key, got, want);
		fail(name, msg);
	}
}

/* Independent byte-wise oracle: never uses production header parsing or the
 * C checksum helpers above. */
static u32 oracle_sum(const u8 *data, unsigned int len)
{
	u32 sum = 0;
	unsigned int i;

	for (i = 0; i < len; i += 2) {
		u32 w = (u32)data[i] << 8;

		if (i + 1 < len)
			w |= data[i + 1];
		sum += w;
	}
	while (sum >> 16)
		sum = (sum & 0xffff) + (sum >> 16);
	return sum;
}
static bool fixture_sw_good(const struct nss_csum_diag_fixture *f)
{
	const u8 *ip = f->frame + 14;
	unsigned int ip_len = f->len - 14;
	u8 pseudo[40 + 8];
	unsigned int plen = 0;
	unsigned int l4_off, l4_len;
	u16 ipver = (u16)((f->frame[12] << 8) | f->frame[13]);

	if (ipver == ETH_P_IP) {
		unsigned int ihl = (ip[0] & 0xf) * 4;
		unsigned int tot = ((unsigned int)ip[2] << 8) | ip[3];

		l4_off = ihl;
		l4_len = tot - ihl;
		memcpy(pseudo, ip + 12, 8);
		pseudo[8] = 0;
		pseudo[9] = 6;
		pseudo[10] = (u8)(l4_len >> 8);
		pseudo[11] = (u8)l4_len;
		plen = 12;
	} else {
		l4_off = 40;
		l4_len = ip_len - 40;
		memcpy(pseudo, ip + 8, 32);
		pseudo[32] = (u8)(l4_len >> 24);
		pseudo[33] = (u8)(l4_len >> 16);
		pseudo[34] = (u8)(l4_len >> 8);
		pseudo[35] = (u8)l4_len;
		pseudo[36] = pseudo[37] = pseudo[38] = 0;
		pseudo[39] = 6;
		plen = 40;
	}
	{
		u8 *tmp = malloc(plen + l4_len);
		u32 sum;

		memcpy(tmp, pseudo, plen);
		memcpy(tmp + plen, ip + l4_off, l4_len);
		sum = oracle_sum(tmp, plen + l4_len);
		free(tmp);
		return sum == 0xffff;
	}
}
static int expected_counter(const struct nss_csum_diag_fixture *f)
{
	bool v4 = ((f->frame[12] << 8) | f->frame[13]) == ETH_P_IP;
	bool flag = (f->flags & NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID) != 0;

	switch (f->expect) {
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
		(void)flag;
		return -1;
	}
}

static struct sk_buff fixture_skb(const u8 *frame, unsigned int len,
				  u8 **owned)
{
	struct sk_buff skb;
	u16 ethertype = (u16)((frame[12] << 8) | frame[13]);

	memset(&skb, 0, sizeof(skb));
	*owned = malloc(len);
	if (!*owned)
		exit(2);
	memcpy(*owned, frame, len);
	skb.data = *owned + 14;
	skb.len = len - 14;
	skb.ip_summed = CHECKSUM_NONE;
	skb.protocol = htons(ethertype);
	return skb;
}

static void case_fixtures(void)
{
	unsigned int i;

	for (i = 0; i < NSS_CSUM_DIAG_FIXTURE_COUNT; i++) {
		const struct nss_csum_diag_fixture *f =
			&nss_csum_diag_fixtures[i];
		struct nss_csum_diag_batch batch;
		struct sk_buff skb, before;
		u8 *owned, *snapshot;
		unsigned int c;
		int want, before_checksum = trace_checksum_calls;
		bool eligible = f->expect == FX_MATCH ||
				f->expect == FX_FP || f->expect == FX_FN;
		bool flag = (f->flags &
			     NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID) != 0;

		skb = fixture_skb(f->frame, f->len, &owned);
		before = skb;
		snapshot = malloc(f->len);
		memcpy(snapshot, owned, f->len);
		memset(&batch, 0, sizeof(batch));
		batch.sample_at = 0;
		before_checksum = trace_checksum_calls;
		nss_csum_diag_check(&batch, &skb, f->flags);
		expect_int(f->name, "skb struct unchanged",
			   memcmp(&skb, &before, sizeof(skb)), 0);
		expect_int(f->name, "frame bytes unchanged",
			   memcmp(owned, snapshot, f->len), 0);
		expect_int(f->name, "oob checksum calls", trace_oob_calls, 0);
		expect_int(f->name, "checksum call delta",
			   trace_checksum_calls - before_checksum,
			   eligible ? 1 : 0);
		if (eligible) {
			u32 sum = oracle_sum(owned + 14, f->len - 14);
			bool sw_good = fixture_sw_good(f);

			(void)sum;
			if (f->expect == FX_FP &&
			    !((flag && !sw_good)))
				fail(f->name, "oracle disagrees FP");
			if (f->expect == FX_FN &&
			    !((!flag && sw_good)))
				fail(f->name, "oracle disagrees FN");
			if (f->expect == FX_MATCH &&
			    (flag != sw_good))
				fail(f->name, "oracle disagrees MATCH");
		}
		want = expected_counter(f);
		if (want < 0) {
			fail(f->name, "no expected counter");
		} else {
			for (c = 0; c < NSS_CSUM_DIAG_COUNTERS; c++) {
				u64 exp = (c == (unsigned int)want ||
					   c == NSS_CSUM_DIAG_SELECTED) ? 1 : 0;

				expect_int(f->name, nss_csum_diag_field_keys[c],
					   batch.count[c], exp);
			}
			expect_int(f->name, "raw packet position",
				   batch.raw_seen, 1);
		}
		free(snapshot);
		free(owned);
	}
	printf("fixtures=%u checked against independent byte oracle\n",
	       NSS_CSUM_DIAG_FIXTURE_COUNT);
}

static const struct nss_csum_diag_fixture *fixture_by_name(const char *name)
{
	unsigned int i;

	for (i = 0; i < NSS_CSUM_DIAG_FIXTURE_COUNT; i++)
		if (strcmp(nss_csum_diag_fixtures[i].name, name) == 0)
			return &nss_csum_diag_fixtures[i];
	exit(2);
}

static void case_metadata_exclusions(void)
{
	const struct nss_csum_diag_fixture *f =
		fixture_by_name("ipv4_good_set");
	struct nss_csum_diag_batch batch;
	struct sk_buff skb;
	u8 *owned;

	skb = fixture_skb(f->frame, f->len, &owned);
	/* Order: non-linear first, then checksum state, then VLAN/tunnel. */
	skb.data_len = 1;
	memset(&batch, 0, sizeof(batch));
	batch.sample_at = 0;
	nss_csum_diag_check(&batch, &skb, 0x0002);
	expect_int("nonlinear", "skip nonlinear",
		   batch.count[NSS_CSUM_DIAG_SELECTED_SKIP_NONLINEAR], 1);
	expect_int("nonlinear", "selected",
		   batch.count[NSS_CSUM_DIAG_SELECTED], 1);
	expect_int("nonlinear", "no sample",
		   batch.count[NSS_CSUM_DIAG_V4_MATCH] +
		   batch.count[NSS_CSUM_DIAG_V4_SET_SW_BAD] +
		   batch.count[NSS_CSUM_DIAG_V4_CLEAR_SW_GOOD], 0);

	skb = fixture_skb(f->frame, f->len, &owned);
	skb.ip_summed = CHECKSUM_COMPLETE;
	batch.sample_at = batch.raw_seen;
	nss_csum_diag_check(&batch, &skb, 0x0002);
	expect_int("state", "skip complete",
		   batch.count[NSS_CSUM_DIAG_SELECTED_SKIP_CSUM_STATE], 1);
	skb.ip_summed = CHECKSUM_UNNECESSARY;
	batch.sample_at = batch.raw_seen;
	nss_csum_diag_check(&batch, &skb, 0x0002);
	expect_int("state", "skip unnecessary",
		   batch.count[NSS_CSUM_DIAG_SELECTED_SKIP_CSUM_STATE], 2);
	skb.ip_summed = CHECKSUM_PARTIAL;
	batch.sample_at = batch.raw_seen;
	nss_csum_diag_check(&batch, &skb, 0x0002);
	expect_int("state", "skip partial",
		   batch.count[NSS_CSUM_DIAG_SELECTED_SKIP_CSUM_STATE], 3);

	skb = fixture_skb(f->frame, f->len, &owned);
	skb.vlan_tci = VLAN_TAG_PRESENT;
	batch.sample_at = batch.raw_seen;
	nss_csum_diag_check(&batch, &skb, 0x0002);
	expect_int("vlan", "skip vlan tag",
		   batch.count[NSS_CSUM_DIAG_SELECTED_SKIP_VLAN_TUNNEL], 1);
	skb.vlan_tci = 0;
	skb.encapsulation = true;
	batch.sample_at = batch.raw_seen;
	nss_csum_diag_check(&batch, &skb, 0x0002);
	expect_int("vlan", "skip encap",
		   batch.count[NSS_CSUM_DIAG_SELECTED_SKIP_VLAN_TUNNEL], 2);

	skb = fixture_skb(f->frame, f->len, &owned);
	skb.data = NULL;
	skb.len = 0;
	memset(&batch, 0, sizeof(batch));
	batch.sample_at = 0;
	nss_csum_diag_check(&batch, &skb, 0x0002);
	expect_int("null-data", "skip short",
		   batch.count[NSS_CSUM_DIAG_SELECTED_SKIP_SHORT], 1);
	expect_int("null-data", "no oob", trace_oob_calls, 0);
}

static const char *const expected_emit_keys[] = {
	"csum_check_version", "sample_raw_packet",
	"sample_divisor", "queue",
	"packets_seen", "selected",
	"match_v4", "set_sw_bad_v4",
	"clear_sw_good_v4", "match_v6",
	"set_sw_bad_v6", "clear_sw_good_v6",
	"selected_skip_nonlinear", "selected_skip_csum_state",
	"selected_skip_vlan_tunnel", "selected_skip_protocol",
	"selected_skip_short", "selected_skip_ip_options",
	"selected_skip_fragment", "selected_skip_length",
	"queue", "packets_seen",
	"selected", "match_v4",
	"set_sw_bad_v4", "clear_sw_good_v4",
	"match_v6", "set_sw_bad_v6",
	"clear_sw_good_v6", "selected_skip_nonlinear",
	"selected_skip_csum_state", "selected_skip_vlan_tunnel",
	"selected_skip_protocol", "selected_skip_short",
	"selected_skip_ip_options", "selected_skip_fragment",
	"selected_skip_length", "queue",
	"packets_seen", "selected",
	"match_v4", "set_sw_bad_v4",
	"clear_sw_good_v4", "match_v6",
	"set_sw_bad_v6", "clear_sw_good_v6",
	"selected_skip_nonlinear", "selected_skip_csum_state",
	"selected_skip_vlan_tunnel", "selected_skip_protocol",
	"selected_skip_short", "selected_skip_ip_options",
	"selected_skip_fragment", "selected_skip_length",
	"queue", "packets_seen",
	"selected", "match_v4",
	"set_sw_bad_v4", "clear_sw_good_v4",
	"match_v6", "set_sw_bad_v6",
	"clear_sw_good_v6", "selected_skip_nonlinear",
	"selected_skip_csum_state", "selected_skip_vlan_tunnel",
	"selected_skip_protocol", "selected_skip_short",
	"selected_skip_ip_options", "selected_skip_fragment",
	"selected_skip_length", "totals",
	"packets_seen", "selected",
	"match_v4", "set_sw_bad_v4",
	"clear_sw_good_v4", "match_v6",
	"set_sw_bad_v6", "clear_sw_good_v6",
	"selected_skip_nonlinear", "selected_skip_csum_state",
	"selected_skip_vlan_tunnel", "selected_skip_protocol",
	"selected_skip_short", "selected_skip_ip_options",
	"selected_skip_fragment", "selected_skip_length",
	"sampled_v4", "sampled_v6",
	"sampled_total", "matched_total",
	"mismatched_total", "false_positive_total",
	"false_negative_total", "verdict"
};
#define N_EMIT_KEYS ((int)(sizeof(expected_emit_keys) / sizeof(expected_emit_keys[0])))
static void check_emit_schema(const struct capture *c, const char *name)
{
	const char *p = c->buf;
	int i;

	for (i = 0; i < N_EMIT_KEYS; i++) {
		const char *nl = strchr(p, '\n');
		size_t klen = strlen(expected_emit_keys[i]);
		const char *q;

		if (!nl || (size_t)(nl - p) <= klen ||
		    strncmp(p, expected_emit_keys[i], klen) != 0 ||
		    p[klen] != ' ') {
			fail(name, "schema key order mismatch");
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
	    strstr(c->buf, "MAC") || strstr(c->buf, "ptr"))
		fail(name, "identifier-like output");
}

static void case_no_sample_match_and_accessors(void)
{
	const struct nss_csum_diag_fixture *good =
		fixture_by_name("ipv4_good_set");
	const struct nss_csum_diag_fixture *bad =
		fixture_by_name("ipv4_bad_set");
	const struct nss_csum_diag_fixture *goodclear =
		fixture_by_name("ipv4_good_clear");
	struct nss_csum_diag d;
	struct nss_csum_diag_batch b;
	struct nss_csum_diag_snapshot snap;
	struct sk_buff skb;
	struct capture c;
	u8 *owned;
	long r0, w0;

	memset(&d, 0x5a, sizeof(d));
	r0 = access_read_calls;
	w0 = access_write_calls;
	nss_csum_diag_init(&d);
	expect_int("init-accessors", "writes", access_write_calls - w0, 68);
	expect_int("init-accessors", "reads", access_read_calls - r0, 0);

	memset(&b, 0, sizeof(b));
	b.sample_at = 5;
	skb = fixture_skb(good->frame, good->len, &owned);
	r0 = trace_checksum_calls;
	nss_csum_diag_check(&b, &skb, good->flags);
	expect_int("no-sample", "no checksum call", trace_checksum_calls - r0, 0);
	expect_int("no-sample", "raw position", b.raw_seen, 1);
	expect_int("no-sample", "selected", b.count[NSS_CSUM_DIAG_SELECTED], 0);
	expect_int("no-sample", "packets_seen deferred",
		   b.count[NSS_CSUM_DIAG_PACKETS_SEEN], 0);
	expect_int("no-sample", "not sampled", b.count[NSS_CSUM_DIAG_V4_MATCH] +
		   b.count[NSS_CSUM_DIAG_V4_SET_SW_BAD] +
		   b.count[NSS_CSUM_DIAG_V4_CLEAR_SW_GOOD], 0);
	render(&d, &c);
	expect_val(&c, "no-sample", "verdict", NSS_CSUM_DIAG_VERDICT_NO_SAMPLE);
	check_emit_schema(&c, "no-sample");

	memset(&b, 0, sizeof(b));
	b.sample_at = 0;
	nss_csum_diag_check(&b, &skb, good->flags);
	expect_int("match", "checksum call", trace_checksum_calls - r0, 1);
	expect_int("match", "selected", b.count[NSS_CSUM_DIAG_SELECTED], 1);
	expect_int("match", "match counted", b.count[NSS_CSUM_DIAG_V4_MATCH], 1);
	expect_int("match", "raw position", b.raw_seen, 1);
	r0 = access_read_calls;
	w0 = access_write_calls;
	nss_csum_diag_flush(&d, 0, &b);
	expect_int("flush", "reads", access_read_calls - r0, 3);
	expect_int("flush", "writes", access_write_calls - w0, 3);
	r0 = access_read_calls;
	w0 = access_write_calls;
	nss_csum_diag_read(&d, &snap);
	expect_int("read", "reads", access_read_calls - r0, 64);
	expect_int("read", "writes", access_write_calls - w0, 0);
	expect_int("read", "q0 packets_seen",
		   snap.q[0][NSS_CSUM_DIAG_PACKETS_SEEN], 1);
	expect_int("read", "q0 selected", snap.q[0][NSS_CSUM_DIAG_SELECTED], 1);
	expect_int("read", "q0 match", snap.q[0][NSS_CSUM_DIAG_V4_MATCH], 1);
	render(&d, &c);
	expect_val(&c, "match", "verdict", NSS_CSUM_DIAG_VERDICT_MATCH);
	expect_val(&c, "match", "sampled_v4", 1);
	expect_val(&c, "match", "matched_total", 1);
	expect_val(&c, "match", "mismatched_total", 0);
	check_emit_schema(&c, "match");

	memset(&b, 0, sizeof(b));
	b.sample_at = 0;
	skb = fixture_skb(bad->frame, bad->len, &owned);
	nss_csum_diag_check(&b, &skb, bad->flags);
	nss_csum_diag_flush(&d, 0, &b);
	render(&d, &c);
	expect_val(&c, "fp", "verdict", NSS_CSUM_DIAG_VERDICT_MISMATCH);
	expect_val(&c, "fp", "false_positive_total", 1);
	expect_val(&c, "fp", "mismatched_total", 1);

	memset(&b, 0, sizeof(b));
	b.sample_at = 0;
	skb = fixture_skb(goodclear->frame, goodclear->len, &owned);
	nss_csum_diag_check(&b, &skb, goodclear->flags);
	nss_csum_diag_flush(&d, 0, &b);
	render(&d, &c);
	expect_val(&c, "fn", "false_negative_total", 1);
	expect_val(&c, "fn", "mismatched_total", 2);

	/* Zero batch and invalid queue must not touch shared accessors. */
	memset(&b, 0, sizeof(b));
	r0 = access_read_calls;
	w0 = access_write_calls;
	nss_csum_diag_flush(&d, 1, &b);
	nss_csum_diag_flush(&d, -1, &b);
	nss_csum_diag_flush(&d, NSS_CSUM_DIAG_QUEUES, &b);
	expect_int("flush-empty", "reads", access_read_calls - r0, 0);
	expect_int("flush-empty", "writes", access_write_calls - w0, 0);

	r0 = access_read_calls;
	w0 = access_write_calls;
	nss_csum_diag_reset(&d);
	expect_int("reset", "writes", access_write_calls - w0, 68);
	expect_int("reset", "reads", access_read_calls - r0, 0);
	render(&d, &c);
	expect_val(&c, "reset", "verdict", NSS_CSUM_DIAG_VERDICT_NO_SAMPLE);
	expect_val(&c, "reset", "sampled_total", 0);
}

static u32 xorshift32(u32 x)
{
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	return x;
}

static void case_poll_advance_and_one_sample_per_batch(void)
{
	const struct nss_csum_diag_fixture *good =
		fixture_by_name("ipv4_good_set");
	struct nss_csum_diag d;
	struct nss_csum_diag_batch b;
	struct sk_buff skb;
	u8 *owned;
	u32 seed, state, got;
	int i;
	long r0, w0;

	memset(&d, 0, sizeof(d));
	nss_csum_diag_init(&d);
	seed = 1;
	while ((xorshift32(seed) & NSS_CSUM_DIAG_SAMPLE_MASK) != 5)
		seed++;
	d.q[2].sample_state = seed;
	r0 = access_read_calls;
	w0 = access_write_calls;
	got = nss_csum_diag_poll_advance(&d, 2);
	state = xorshift32(seed);
	expect_int("poll-advance", "read state", access_read_calls - r0, 1);
	expect_int("poll-advance", "write state", access_write_calls - w0, 1);
	expect_int("poll-advance", "sample_at", got,
		   state & NSS_CSUM_DIAG_SAMPLE_MASK);
	expect_int("poll-advance", "sample_at target", got, 5);
	expect_int("poll-advance", "sample divisor",
		   NSS_CSUM_DIAG_SAMPLE_DIVISOR, 128);
	expect_int("poll-advance", "state advanced", d.q[2].sample_state, state);

	r0 = access_read_calls;
	w0 = access_write_calls;
	got = nss_csum_diag_poll_advance(&d, -1);
	expect_int("poll-invalid", "sample_at never", got,
		   NSS_CSUM_DIAG_NEVER_SAMPLE);
	got = nss_csum_diag_poll_advance(&d, NSS_CSUM_DIAG_QUEUES);
	expect_int("poll-invalid", "sample_at never 2", got,
		   NSS_CSUM_DIAG_NEVER_SAMPLE);
	expect_int("poll-invalid", "no accessor read", access_read_calls - r0, 0);
	expect_int("poll-invalid", "no accessor write", access_write_calls - w0, 0);
	expect_int("poll-invalid", "state untouched", d.q[2].sample_state, state);

	/* xorshift32 zero escape remains covered by the shared advance helper. */
	d.q[3].sample_state = 0;
	got = nss_csum_diag_poll_advance(&d, 3);
	expect_int("poll-zero", "sample_at", got,
		   0x9e3779b9u & NSS_CSUM_DIAG_SAMPLE_MASK);
	expect_int("poll-zero", "state", d.q[3].sample_state, 0x9e3779b9u);

	/* At most one software checksum per batch, even with sample_at=0. */
	skb = fixture_skb(good->frame, good->len, &owned);
	memset(&b, 0, sizeof(b));
	b.sample_at = 0;
	r0 = trace_checksum_calls;
	for (i = 0; i < 5; i++)
		nss_csum_diag_check(&b, &skb, good->flags);
	expect_int("one-sample", "checksum calls",
		   trace_checksum_calls - r0, 1);
	expect_int("one-sample", "raw positions", b.raw_seen, 5);
	expect_int("one-sample", "selected", b.count[NSS_CSUM_DIAG_SELECTED], 1);
	expect_int("one-sample", "match", b.count[NSS_CSUM_DIAG_V4_MATCH], 1);
}

static void case_raw_positions_64_126_no_clamp(void)
{
	const struct nss_csum_diag_fixture *good =
		fixture_by_name("ipv4_good_set");
	struct nss_csum_diag_batch b;
	struct sk_buff skb;
	u8 *owned;
	long r0;
	int i;

	skb = fixture_skb(good->frame, good->len, &owned);

	/* Position 64 was unreachable with the old 6-bit mask. */
	memset(&b, 0, sizeof(b));
	b.sample_at = 64;
	r0 = trace_checksum_calls;
	for (i = 0; i < 64; i++)
		nss_csum_diag_check(&b, &skb, good->flags);
	expect_int("pos64", "raw_seen before", b.raw_seen, 64);
	expect_int("pos64", "not selected early", b.count[NSS_CSUM_DIAG_SELECTED], 0);
	expect_int("pos64", "no checksum early", trace_checksum_calls - r0, 0);
	nss_csum_diag_check(&b, &skb, good->flags);
	expect_int("pos64", "raw_seen after", b.raw_seen, 65);
	expect_int("pos64", "selected", b.count[NSS_CSUM_DIAG_SELECTED], 1);
	expect_int("pos64", "match", b.count[NSS_CSUM_DIAG_V4_MATCH], 1);
	expect_int("pos64", "one checksum", trace_checksum_calls - r0, 1);

	/* Last usable ring position 126. */
	memset(&b, 0, sizeof(b));
	b.sample_at = 126;
	r0 = trace_checksum_calls;
	for (i = 0; i < 126; i++)
		nss_csum_diag_check(&b, &skb, good->flags);
	expect_int("pos126", "raw_seen before", b.raw_seen, 126);
	expect_int("pos126", "not selected early", b.count[NSS_CSUM_DIAG_SELECTED], 0);
	expect_int("pos126", "no checksum early", trace_checksum_calls - r0, 0);
	nss_csum_diag_check(&b, &skb, good->flags);
	expect_int("pos126", "raw_seen after", b.raw_seen, 127);
	expect_int("pos126", "selected", b.count[NSS_CSUM_DIAG_SELECTED], 1);
	expect_int("pos126", "match", b.count[NSS_CSUM_DIAG_V4_MATCH], 1);
	expect_int("pos126", "one checksum", trace_checksum_calls - r0, 1);

	/* sample_at=127 is valid but beyond 127 usable descriptors: no clamp. */
	memset(&b, 0, sizeof(b));
	b.sample_at = 127;
	r0 = trace_checksum_calls;
	for (i = 0; i < 127; i++)
		nss_csum_diag_check(&b, &skb, good->flags);
	expect_int("no-clamp", "sample_at127 raw_seen", b.raw_seen, 127);
	expect_int("no-clamp", "sample_at127 selected",
		   b.count[NSS_CSUM_DIAG_SELECTED], 0);
	expect_int("no-clamp", "sample_at127 no checksum",
		   trace_checksum_calls - r0, 0);
	expect_int("no-clamp", "sample_at127 no outcome",
		   b.count[NSS_CSUM_DIAG_V4_MATCH] +
		   b.count[NSS_CSUM_DIAG_V4_SET_SW_BAD] +
		   b.count[NSS_CSUM_DIAG_V4_CLEAR_SW_GOOD], 0);

	/* Short poll: sample_at >= count is never forced to the last packet. */
	memset(&b, 0, sizeof(b));
	b.sample_at = 3;
	r0 = trace_checksum_calls;
	for (i = 0; i < 3; i++)
		nss_csum_diag_check(&b, &skb, good->flags);
	expect_int("no-clamp", "index==count selected",
		   b.count[NSS_CSUM_DIAG_SELECTED], 0);
	expect_int("no-clamp", "index==count no checksum",
		   trace_checksum_calls - r0, 0);
	expect_int("no-clamp", "index==count raw_seen", b.raw_seen, 3);
	memset(&b, 0, sizeof(b));
	b.sample_at = 5;
	for (i = 0; i < 2; i++)
		nss_csum_diag_check(&b, &skb, good->flags);
	expect_int("no-clamp", "index>count selected",
		   b.count[NSS_CSUM_DIAG_SELECTED], 0);
	expect_int("no-clamp", "index>count raw_seen", b.raw_seen, 2);

	free(owned);
}

struct thread_arg {
	struct nss_csum_diag *d;
	int q;
	atomic_bool *stop;
};
static void *writer_thread(void *arg)
{
	struct thread_arg *a = arg;
	int i;

	for (i = 0; i < 4000; i++) {
		struct nss_csum_diag_batch b;

		memset(&b, 0, sizeof(b));
		if (a->q == 3)
			b.count[NSS_CSUM_DIAG_V6_SET_SW_BAD] = 2;
		else
			b.count[NSS_CSUM_DIAG_V4_MATCH] = (u64)(a->q + 1);
		nss_csum_diag_flush(a->d, a->q, &b);
	}
	return NULL;
}
static void *reader_thread(void *arg)
{
	struct thread_arg *a = arg;
	struct nss_csum_diag_snapshot snap;

	while (!atomic_load(a->stop))
		nss_csum_diag_read(a->d, &snap);
	return NULL;
}
static void case_concurrency_order(void)
{
	struct nss_csum_diag d;
	struct nss_csum_diag_snapshot snap;
	pthread_t w[4], r;
	struct thread_arg args[4];
	atomic_bool stop = false;
	int i;

	memset(&d, 0, sizeof(d));
	nss_csum_diag_init(&d);
	for (i = 0; i < 4; i++) {
		args[i].d = &d;
		args[i].q = i;
		args[i].stop = &stop;
		if (pthread_create(&w[i], NULL, writer_thread, &args[i]) != 0) {
			fail("concurrency", "pthread_create writer");
			return;
		}
	}
	if (pthread_create(&r, NULL, reader_thread, &args[0]) != 0) {
		fail("concurrency", "pthread_create reader");
		return;
	}
	for (i = 0; i < 4; i++)
		pthread_join(w[i], NULL);
	atomic_store(&stop, true);
	pthread_join(r, NULL);
	nss_csum_diag_read(&d, &snap);
	expect_int("concurrency", "q0 match", snap.q[0][NSS_CSUM_DIAG_V4_MATCH], 4000);
	expect_int("concurrency", "q1 match", snap.q[1][NSS_CSUM_DIAG_V4_MATCH], 8000);
	expect_int("concurrency", "q2 match", snap.q[2][NSS_CSUM_DIAG_V4_MATCH], 12000);
	expect_int("concurrency", "q3 fp", snap.q[3][NSS_CSUM_DIAG_V6_SET_SW_BAD], 8000);
	expect_int("concurrency", "q0 other untouched", snap.q[0][NSS_CSUM_DIAG_V6_SET_SW_BAD], 0);
}

int main(void)
{
	case_fixtures();
	case_metadata_exclusions();
	case_no_sample_match_and_accessors();
	case_poll_advance_and_one_sample_per_batch();
	case_raw_positions_64_126_no_clamp();
	case_concurrency_order();
	if (trace_oob_calls) {
		printf("oob calls=%d\n", trace_oob_calls);
		fail("final", "out-of-bounds checksum call occurred");
	}
	if (failures) {
		fprintf(stderr, "NSS-CSUM-DIAG UNIT FAILED: %d failure(s)\n", failures);
		return 1;
	}
	puts("NSS-CSUM-DIAG UNIT OK: v2 raw 1/128 mask127, positions 64..126, no clamp,");
	puts("  IPv4/v6 valid/bad FP/FN, fail-closed, skb unchanged, max one sample/batch,");
	puts("  READ_ONCE/WRITE_ONCE flush/reset, concurrency/order, no identifiers");
	return 0;
}
