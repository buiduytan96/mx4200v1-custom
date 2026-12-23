#!/usr/bin/env bash
# Offline tests for the passive N2H L4-VALID vs software TCP checksum diagnostic:
# 1) independent Python fixture/oracle generator (synthetic IPv4/IPv6/TCP)
# 2) shared header unit test (fixtures, exclusions, no sample/match/mismatch,
#    accessors, concurrency) incl. ASan/UBSan run
# 3) harness compiling the real nss_data_recv()/nss_poll_n2h() from nss_ring.c
# 4) mutation moving flush after napi_complete/enable_irq must fail
# 5) static ABI/fail-closed/lifecycle/old-diag checks
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
SRC="$ROOT/package/kernel/nss-wifi-drv/src"
TESTS="$ROOT/scripts/mx4200v1-custom/tests"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

CC_BIN="${CC:-cc}"
command -v "$CC_BIN" >/dev/null 2>&1 || {
	echo "NSS-CSUM-DIAG MOCK FAILED: C compiler missing" >&2
	exit 1
}

python3 "$TESTS/nss_csum_diag_oracle.py" "$TMP/nss_csum_diag_fixtures.h"
"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -pthread \
	-I"$TMP" -I"$SRC" \
	"$TESTS/nss_csum_diag_test.c" -o "$TMP/nss_csum_diag_test"
"$TMP/nss_csum_diag_test"

# Sanitizer pass on the same real header/fixtures (alignment sanitizer off:
# network headers are intentionally unaligned like the kernel path).
if "$CC_BIN" -std=c11 -O1 -g -Wall -Wextra -Werror -pthread \
	-fsanitize=address,undefined -fno-sanitize=alignment \
	-I"$TMP" -I"$SRC" "$TESTS/nss_csum_diag_test.c" \
	-o "$TMP/nss_csum_diag_test_asan" 2>"$TMP/asan-build.log"; then
	ASAN_OPTIONS=detect_leaks=0 "$TMP/nss_csum_diag_test_asan"
else
	echo "NSS-CSUM-DIAG MOCK FAILED: sanitizer build failed" >&2
	cat "$TMP/asan-build.log" >&2
	exit 1
fi

python3 "$TESTS/nss_refill_extract.py" extract-csum \
	"$SRC/nss_ring.c" "$TMP/nss_csum_generated.h"
"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
	-Wno-sign-compare -I"$TMP" -I"$SRC" \
	"$TESTS/nss_csum_diag_harness.c" -o "$TMP/nss_csum_diag_harness"
"$TMP/nss_csum_diag_harness"

# Exact canonical 120-step mixed trace (zero-init deferral must not change it).
MIXED_SHA=86529bf0d37d657ef5fb0348500d09efba0cb63c983373a6a08330a1abadf0f3
"$TMP/nss_csum_diag_harness" --mixed-trace > "$TMP/mixed-trace.txt"
mixed_sha=$(sha256sum "$TMP/mixed-trace.txt" | awk '{print $1}')
if [[ "$mixed_sha" != "$MIXED_SHA" ]]; then
	echo "NSS-CSUM-DIAG MOCK FAILED: 120-step mixed trace sha256=$mixed_sha want=$MIXED_SHA" >&2
	exit 1
fi
grep -qx 'MIXED_TEST_OK steps=120' "$TMP/mixed-trace.txt" || {
	echo "NSS-CSUM-DIAG MOCK FAILED: mixed trace missing 120-step marker" >&2
	exit 1
}
echo "NSS-CSUM-DIAG MIXED TRACE OK: 120 steps sha256=$mixed_sha"

# Mutation: move the observer+diagnostic flush block after
# napi_complete()/enable_irq(); the real-poll harness must catch it.
mkdir -p "$TMP/mut"
python3 "$TESTS/nss_csum_obs_mutation.py" "$SRC/nss_ring.c" "$TMP/mut/nss_ring.c"
python3 "$TESTS/nss_refill_extract.py" extract-csum \
	"$TMP/mut/nss_ring.c" "$TMP/mut/nss_csum_generated.h"
"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
	-Wno-sign-compare -I"$TMP/mut" -I"$TMP" -I"$SRC" \
	"$TESTS/nss_csum_diag_harness.c" -o "$TMP/mut/harness_mut"
set +e
"$TMP/mut/harness_mut" > "$TMP/mut/mutation.log" 2>&1
mrc=$?
set -e
if [ "$mrc" -eq 0 ] || ! grep -q 'HARNESS FAIL' "$TMP/mut/mutation.log"; then
	echo "NSS-CSUM-DIAG MOCK FAILED: flush-after-rearm mutation not caught (rc=$mrc)" >&2
	cat "$TMP/mut/mutation.log" >&2
	exit 1
fi
echo "NSS-CSUM-DIAG MUTATION OK: flush moved after napi_complete/enable_irq caught (rc=$mrc)"

# Mutation: advance sampling state only when the poll has work, skipping the
# required one PRNG step on empty/budget0 data polls. Both the normal harness
# and the canonical mixed trace must catch it.
mkdir -p "$TMP/mut-empty"
python3 - "$SRC/nss_ring.c" "$TMP/mut-empty/nss_ring.c" <<'PY'
from pathlib import Path
import sys

src = Path(sys.argv[1]).read_text(encoding="utf-8")
advance = ("\tif (csum_qid >= 0)\n"
           "\t\tdiag_sample_at = nss_csum_diag_poll_advance(&core->csum_diag,\n"
           "\t\t\t\t\t\t\t   csum_qid);\n")
guard = "\tif (count) {\n"
if src.count(advance) != 1:
    raise SystemExit("expected one poll_advance call block")
if src.count(guard) != 1:
    raise SystemExit("expected one work guard")
out = src.replace(advance, "", 1)
out = out.replace(guard, guard +
    "\t\tif (csum_qid >= 0)\n"
    "\t\t\tdiag_sample_at = nss_csum_diag_poll_advance(&core->csum_diag,\n"
    "\t\t\t\t\t\t\t   csum_qid);\n", 1)
Path(sys.argv[2]).write_text(out, encoding="utf-8", newline="\n")
PY
python3 "$TESTS/nss_refill_extract.py" extract-csum \
	"$TMP/mut-empty/nss_ring.c" "$TMP/mut-empty/nss_csum_generated.h"
"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
	-Wno-sign-compare -Wno-maybe-uninitialized \
	-I"$TMP/mut-empty" -I"$TMP" -I"$SRC" \
	"$TESTS/nss_csum_diag_harness.c" -o "$TMP/mut-empty/harness_mut"
set +e
"$TMP/mut-empty/harness_mut" > "$TMP/mut-empty/normal.log" 2>&1
nrc=$?
"$TMP/mut-empty/harness_mut" --mixed-trace > "$TMP/mut-empty/mixed.txt" \
	2> "$TMP/mut-empty/mixed.err"
emrc=$?
set -e
empty_sha=$(sha256sum "$TMP/mut-empty/mixed.txt" | awk '{print $1}')
if [[ "$nrc" -eq 0 ]] || ! grep -q 'HARNESS FAIL\|MIXED FAILED' "$TMP/mut-empty/normal.log"; then
	echo "NSS-CSUM-DIAG MOCK FAILED: skipped-empty-advance mutation not caught" \
		"by harness (rc=$nrc)" >&2
	exit 1
fi
if [[ "$emrc" -eq 0 || "$empty_sha" == "$MIXED_SHA" ]]; then
	echo "NSS-CSUM-DIAG MOCK FAILED: skipped-empty-advance mutation not caught" \
		"by mixed trace (rc=$emrc sha=$empty_sha)" >&2
	exit 1
fi
echo "NSS-CSUM-DIAG EMPTY-POLL MUTATION OK: skipped empty/budget0 advance" \
	"caught (harness rc=$nrc mixed rc=$emrc)"

need() {
	local pattern="$1" file="$2" label="$3"
	grep -qF -- "$pattern" "$file" || {
		echo "NSS-CSUM-DIAG MOCK FAILED: missing $label ($pattern in $file)" >&2
		exit 1
	}
}
reject() {
	local pattern="$1" file="$2" label="$3"
	if grep -qE -- "$pattern" "$file"; then
		echo "NSS-CSUM-DIAG MOCK FAILED: $label ($pattern in $file)" >&2
		exit 1
	fi
}

need '#include "nss_csum_diag.h"' "$SRC/nss_drv.h" "diag header include"
need 'struct nss_csum_diag csum_diag;' "$SRC/nss_drv.h" "per-core diag state"
need 'nss_csum_diag_init(&core->csum_diag);' "$SRC/nss_core.c" "probe diag init"
need 'debugfs_create_file("n2h_csum_check", 0400' "$SRC/nss_core.c" "read-only diag debugfs file"
need 'DEFINE_SHOW_ATTRIBUTE(nss_csum_diag);' "$SRC/nss_core.c" "read-only diag show handler"
need 'MX4DBG evt=NSS_CSUM_CHECK result=ok file=n2h_csum_check' "$SRC/nss_core.c" "diag success marker"
need 'MX4DBG evt=NSS_CSUM_CHECK result=fail file=n2h_csum_check' "$SRC/nss_core.c" "diag failure marker"
need 'nss_csum_diag_reset(&core->csum_diag);' "$SRC/nss_ring.c" "ring-start diag reset"
need 'nss_csum_diag_poll_advance(&core->csum_diag' "$SRC/nss_ring.c" "per-poll sampling advance"
need 'diag_sample_at = nss_csum_diag_poll_advance' "$SRC/nss_ring.c" "advance before work"
need 'if (count) {' "$SRC/nss_ring.c" "batch init guarded by count"
need 'nss_rx_batch_init(&rx_batch);' "$SRC/nss_ring.c" "rx batch init guarded by count"
need 'if (csum_qid >= 0 && done)' "$SRC/nss_ring.c" "batch flush guarded by done"
advance_sig='static inline u32 nss_csum_diag_poll_advance(const struct '"
advance_sig+='nss_csum_diag *diag'"
need "$advance_sig" "$SRC/nss_csum_diag.h" "single PRNG advance helper"
reject 'nss_csum_diag_poll_start' "$SRC/nss_ring.c" "old poll_start call removed from ring"
reject 'nss_csum_diag_poll_start' "$SRC/nss_csum_diag.h" "no dead test-only poll_start wrapper"
need 'nss_csum_diag_check(csum_diag, skb, desc->bit_flags);' "$SRC/nss_ring.c" "pre-GRO packet check"
need 'nss_csum_diag_flush(&core->csum_diag' "$SRC/nss_ring.c" "batch diag flush"
need 'skb_checksum(skb, (int)l4_off, (int)l4_len, 0)' "$SRC/nss_csum_diag.h" "Linux skb_checksum reuse"
need 'csum_tcpudp_nofold(' "$SRC/nss_csum_diag.h" "IPv4 pseudo checksum helper"
need 'csum_ipv6_magic(' "$SRC/nss_csum_diag.h" "IPv6 pseudo checksum helper"
need '&ip6->saddr, &ip6->daddr' "$SRC/nss_csum_diag.h" "IPv6 pseudo addresses"
need 'skb_is_nonlinear(skb)' "$SRC/nss_csum_diag.h" "non-linear fail-closed"
need 'skb_vlan_tag_present(skb)' "$SRC/nss_csum_diag.h" "VLAN fail-closed"
need 'ip_is_fragment(iph)' "$SRC/nss_csum_diag.h" "fragment fail-closed"
need 'skb->ip_summed != CHECKSUM_NONE' "$SRC/nss_csum_diag.h" "checksum-state fail-closed"
need 'iph->ihl > 5' "$SRC/nss_csum_diag.h" "IPv4 options fail-closed"
need 'ip6->nexthdr == IPPROTO_FRAGMENT' "$SRC/nss_csum_diag.h" "IPv6 fragment fail-closed"
need 'nss_csum_diag_ipv6_ext(ip6->nexthdr)' "$SRC/nss_csum_diag.h" "IPv6 extension fail-closed"
need 'iph->protocol != IPPROTO_TCP' "$SRC/nss_csum_diag.h" "IPv4 TCP-only"
need 'ip6->nexthdr != IPPROTO_TCP' "$SRC/nss_csum_diag.h" "IPv6 TCP-only"
need 'tot != skb->len' "$SRC/nss_csum_diag.h" "IPv4 length fail-closed"
need 'plen + l4_off != skb->len' "$SRC/nss_csum_diag.h" "IPv6 length fail-closed"
need 'th->doff < 5 || (u32)th->doff * 4 > l4_len' "$SRC/nss_csum_diag.h" "TCP header fail-closed"
need 'NSS_CSUM_DIAG_VERDICT_NO_SAMPLE' "$SRC/nss_csum_diag.h" "no-sample verdict"
need 'NSS_CSUM_DIAG_VERDICT_MATCH' "$SRC/nss_csum_diag.h" "match verdict"
need 'NSS_CSUM_DIAG_VERDICT_MISMATCH' "$SRC/nss_csum_diag.h" "mismatch verdict"
need 'NSS_CSUM_DIAG_SAMPLE_DIVISOR	128' "$SRC/nss_csum_diag.h" \
	"1/128 sampling divisor"
need 'NSS_CSUM_DIAG_SAMPLE_MASK	127' "$SRC/nss_csum_diag.h" \
	"7-bit raw position mask"
need 'emit(ctx, "csum_check_version", 2);' "$SRC/nss_csum_diag.h" \
	"schema v2 version"
need 'emit(ctx, "sample_raw_packet", 1);' "$SRC/nss_csum_diag.h" \
	"raw packet sampling flag"
need 'emit(ctx, "sample_divisor", NSS_CSUM_DIAG_SAMPLE_DIVISOR);' \
	"$SRC/nss_csum_diag.h" "divisor output"
need '"sample_raw_packet"' \
	"$ROOT/scripts/mx4200v1-custom/tests/nss_csum_diag_test.c" \
	"test raw packet key"
need '"sample_divisor"' \
	"$ROOT/scripts/mx4200v1-custom/tests/nss_csum_diag_test.c" \
	"test sample divisor key"
need '"selected_skip_protocol"' "$SRC/nss_csum_diag.h" \
	"selected-only skip key"
need 'nss_csum_diag_field_keys' "$SRC/nss_csum_diag.h" "fixed output keys"
need 'static_assert(NSS_RING_ENTRIES <= NSS_CSUM_DIAG_SAMPLE_DIVISOR' \
	"$SRC/nss_drv.h" "ring/divisor compile-time bound"
need 'u8 outcome;' "$SRC/nss_csum_diag.h" "single outcome index in batch"
need '#define NSS_CSUM_DIAG_NO_OUTCOME	0' "$SRC/nss_csum_diag.h" \
	"no-sample outcome sentinel"
need '_Static_assert(sizeof(struct nss_csum_diag_batch) <= 16' \
	"$ROOT/scripts/mx4200v1-custom/tests/nss_csum_diag_test.c" \
	"compact batch size assertion"
batch_def=$(sed -n '/struct nss_csum_diag_batch {/,/};/p' "$SRC/nss_csum_diag.h")
if printf '%s\n' "$batch_def" | grep -q 'count\['; then
	echo "NSS-CSUM-DIAG MOCK FAILED: batch must not embed counter array" >&2
	exit 1
fi
for fn in poll_advance flush; do
	block=$(sed -n "/static inline .* nss_csum_diag_${fn}(/,/^}/p" \
		"$SRC/nss_csum_diag.h")
	if [ -z "$block" ]; then
		echo "NSS-CSUM-DIAG MOCK FAILED: missing ${fn} block" >&2
		exit 1
	fi
	if printf '%s\n' "$block" | grep -q 'for ('; then
		echo "NSS-CSUM-DIAG MOCK FAILED: ${fn} must not scan counters" >&2
		exit 1
	fi
done
need 'version=2 sample_divisor=128' "$SRC/nss_core.c" \
	"marker version/sample rate"
need 'MX4DBG evt=NSS_CSUM_CHECK result=ok file=n2h_csum_check' \
	"$ROOT/scripts/mx4200v1-custom/verify-artifacts.sh" "verify marker"
need 'version=2 sample_divisor=128' \
	"$ROOT/scripts/mx4200v1-custom/verify-artifacts.sh" "verify marker rate"

# Hard safety/scope limits on the diagnostic and existing path.
reject 'skb->[A-Za-z0-9_]+[[:space:]]*=[^=]' "$SRC/nss_csum_diag.h" "diagnostic must not write skb fields"
# Ring RX assigns ip_summed only in the single guarded L4-valid block,
# which must sit after the diagnostic hook and before GRO (checked below).
need 'skb->ip_summed = CHECKSUM_UNNECESSARY;' "$SRC/nss_ring.c" "guarded CHECKSUM_UNNECESSARY in ring RX"
need 'skb->ip_summed == CHECKSUM_NONE' "$SRC/nss_ring.c" "checksum-state guard"
need '!skb_is_nonlinear(skb)' "$SRC/nss_ring.c" "nonlinear guard"
need '!skb_vlan_tag_present(skb)' "$SRC/nss_ring.c" "VLAN guard"
need '!skb->encapsulation' "$SRC/nss_ring.c" "encapsulation guard"
need 'skb->protocol == htons(ETH_P_IP)' "$SRC/nss_ring.c" "IPv4 ethertype guard"
need 'skb->protocol == htons(ETH_P_IPV6)' "$SRC/nss_ring.c" "IPv6 ethertype guard"
need 'iph->version == 4 && iph->ihl == 5' "$SRC/nss_ring.c" "ring IPv4 version/ihl==5 guard"
need '!ip_is_fragment(iph)' "$SRC/nss_ring.c" "ring IPv4 fragment guard"
need 'iph->protocol == IPPROTO_TCP' "$SRC/nss_ring.c" "ring IPv4 TCP-only guard (UDP stays NONE)"
need 'tot == skb->len' "$SRC/nss_ring.c" "ring IPv4 tot_len agreement guard"
need 'tot >= off + sizeof(struct tcphdr)' "$SRC/nss_ring.c" "ring IPv4 tot_len minimum guard"
need 'ip6->version == 6' "$SRC/nss_ring.c" "ring IPv6 version guard"
need 'ip6->nexthdr == IPPROTO_TCP' "$SRC/nss_ring.c" "ring IPv6 nexthdr-directly-TCP guard"
need 'plen + sizeof(struct ipv6hdr) ==' "$SRC/nss_ring.c" "ring IPv6 payload_len agreement guard"
need 'th->doff < 5 || (u32)th->doff * 4 > l4_len' "$SRC/nss_ring.c" "ring TCP doff guard"
need 'skb->len >= sizeof(struct iphdr)' "$SRC/nss_ring.c" "ring IPv4 length-before-deref guard"
need 'skb->len >= sizeof(struct ipv6hdr)' "$SRC/nss_ring.c" "ring IPv6 length-before-deref guard"
reject 'IPPROTO_UDP' "$SRC/nss_ring.c" "ring must not admit UDP to CHECKSUM_UNNECESSARY"
[ "$(grep -c 'skb->ip_summed = CHECKSUM_UNNECESSARY;' "$SRC/nss_ring.c")" -eq 1 ] || {
	echo "NSS-CSUM-DIAG MOCK FAILED: expected one guarded ip_summed assignment" >&2
	exit 1
}
reject 'CHECKSUM_UNNECESSARY' "$SRC/nss_csum_diag.h" "diagnostic must not set CHECKSUM_UNNECESSARY"
reject 'atomic64_|atomic_inc|atomic_add' "$SRC/nss_csum_diag.h" "no atomics in diagnostic"
reject 'smp_wmb|smp_rmb|dma_wmb|barrier\(' "$SRC/nss_csum_diag.h" "no new barriers in diagnostic"
reject 'printk|pr_info|pr_err|pr_warn|dev_warn|netdev_' "$SRC/nss_csum_diag.h" "no print in diagnostic"
reject 'skb_copy|skb_clone|skb_linearize|pskb_' "$SRC/nss_csum_diag.h" "no skb mutation/copy/linearize"
reject 'pr_(info|err|warn).*nss_csum_diag_' "$SRC/nss_ring.c" "no per-packet logging"
reject '"eligible_v4"|"eligible_v6"|"skip_nonlinear"' \
	"$SRC/nss_csum_diag.h" "v1 field names removed from v2 schema"

need 'emit(ctx, "diag_version", 2);' "$SRC/nss_diag.h" "legacy diag v2 unchanged"
need 'debugfs_create_file("n2h_csum", 0400' "$SRC/nss_core.c" "legacy observer debugfs still present"
need 'csum_obs_version' "$SRC/nss_csum_obs.h" "legacy n2h_csum schema still present"
need 'struct nss_csum_obs csum_obs;' "$SRC/nss_drv.h" "legacy observer state still present"

[ "$(grep -c 'nss_csum_diag_init(&core->csum_diag);' "$SRC/nss_core.c")" -eq 1 ] || {
	echo "NSS-CSUM-DIAG MOCK FAILED: expected one diag init in nss_core.c" >&2
	exit 1
}
[ "$(grep -c 'nss_csum_diag_reset(&core->csum_diag);' "$SRC/nss_ring.c")" -eq 1 ] || {
	echo "NSS-CSUM-DIAG MOCK FAILED: expected one diag reset in nss_ring.c" >&2
	exit 1
}
[ "$(grep -c 'nss_csum_diag_check(' "$SRC/nss_ring.c")" -eq 1 ] || {
	echo "NSS-CSUM-DIAG MOCK FAILED: expected one pre-GRO diag check" >&2
	exit 1
}
diag_line=$(grep -n 'nss_csum_diag_check(csum_diag' "$SRC/nss_ring.c" | cut -d: -f1)
gro_line=$(grep -n 'napi_gro_receive(napi, skb);' "$SRC/nss_ring.c" | cut -d: -f1)
[ "$diag_line" -lt "$gro_line" ] || {
	echo "NSS-CSUM-DIAG MOCK FAILED: diagnostic must precede napi_gro_receive" >&2
	exit 1
}
set_line=$(grep -n 'skb->ip_summed = CHECKSUM_UNNECESSARY;' "$SRC/nss_ring.c" | cut -d: -f1)
[ "$diag_line" -lt "$set_line" ] && [ "$set_line" -lt "$gro_line" ] || {
	echo "NSS-CSUM-DIAG MOCK FAILED: CHECKSUM_UNNECESSARY must follow diagnostic and precede napi_gro_receive" >&2
	exit 1
}
flush_line=$(grep -n 'nss_csum_diag_flush' "$SRC/nss_ring.c" | cut -d: -f1)
next_line=$(grep -n '^next:' "$SRC/nss_ring.c" | cut -d: -f1)
[ "$flush_line" -gt "$next_line" ] || {
	echo "NSS-CSUM-DIAG MOCK FAILED: diag flush must be outside descriptor loop" >&2
	exit 1
}
init_line=$(grep -n 'nss_csum_diag_init(&core->csum_diag);' "$SRC/nss_core.c" | cut -d: -f1)
file_line=$(grep -n 'debugfs_create_file("n2h_csum_check", 0400' "$SRC/nss_core.c" | cut -d: -f1)
[ "$init_line" -lt "$file_line" ] || {
	echo "NSS-CSUM-DIAG MOCK FAILED: diag init must precede debugfs" >&2
	exit 1
}
echo "NSS-CSUM-DIAG MOCK OK: v2 1/128 mask127, independent oracle fixtures" \
	"+ ASan/UBSan unit + real nss_data_recv/nss_poll_n2h harness" \
	"+ flush-after-rearm mutation + fail-closed/static safety checks" \
	"+ ring/divisor bound + legacy diag v2/n2h_csum intact"
