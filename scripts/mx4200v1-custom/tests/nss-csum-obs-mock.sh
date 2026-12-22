#!/usr/bin/env bash
# Offline tests for the observer-only N2H checksum flag counters:
# 1) shared header unit test (classification, aggregate, schema, reset)
# 2) harness compiling the real nss_data_recv()/nss_poll_n2h() bodies
#    extracted from nss_ring.c with safe stubs
# 3) static ABI/lifecycle/wiring checks on the real driver sources
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
SRC="$ROOT/package/kernel/nss-wifi-drv/src"
TESTS="$ROOT/scripts/mx4200v1-custom/tests"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

CC_BIN="${CC:-cc}"
command -v "$CC_BIN" >/dev/null 2>&1 || {
	echo "NSS-CSUM-OBS MOCK FAILED: C compiler missing" >&2
	exit 1
}

"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -I"$SRC" \
	"$TESTS/nss_csum_obs_test.c" -o "$TMP/nss_csum_obs_test"
"$TMP/nss_csum_obs_test"

python3 "$TESTS/nss_refill_extract.py" extract-csum \
	"$SRC/nss_ring.c" "$TMP/nss_csum_generated.h"
"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
	-Wno-sign-compare -I"$TMP" -I"$SRC" \
	"$TESTS/nss_csum_obs_harness.c" -o "$TMP/nss_csum_obs_harness"
"$TMP/nss_csum_obs_harness"

# Mutation: move the batch flush after napi_complete()/enable_irq(); the
# harness must fail because those stubs snapshot flushed counters.
mkdir -p "$TMP/mut"
python3 "$TESTS/nss_csum_obs_mutation.py" "$SRC/nss_ring.c" "$TMP/mut/nss_ring.c"
python3 "$TESTS/nss_refill_extract.py" extract-csum \
	"$TMP/mut/nss_ring.c" "$TMP/mut/nss_csum_generated.h"
"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
	-Wno-sign-compare -I"$TMP/mut" -I"$SRC" \
	"$TESTS/nss_csum_obs_harness.c" -o "$TMP/mut/nss_csum_obs_harness_mut"
set +e
"$TMP/mut/nss_csum_obs_harness_mut" > "$TMP/mut/mutation.log" 2>&1
mrc=$?
set -e
if [ "$mrc" -eq 0 ] || ! grep -q 'HARNESS FAIL' "$TMP/mut/mutation.log"; then
	echo "NSS-CSUM-OBS MOCK FAILED: flush-after-rearm mutation not caught (rc=$mrc)" >&2
	cat "$TMP/mut/mutation.log" >&2
	exit 1
fi
echo "NSS-CSUM-OBS MUTATION OK: flush moved after napi_complete/enable_irq caught (rc=$mrc)"

need() {
	local pattern="$1" file="$2" label="$3"
	grep -qF -- "$pattern" "$file" || {
		echo "NSS-CSUM-OBS MOCK FAILED: missing $label ($pattern in $file)" >&2
		exit 1
	}
}
reject() {
	local pattern="$1" file="$2" label="$3"
	if grep -qE -- "$pattern" "$file"; then
		echo "NSS-CSUM-OBS MOCK FAILED: $label ($pattern in $file)" >&2
		exit 1
	fi
}

need '#include "nss_csum_obs.h"' "$SRC/nss_drv.h" "observer header include"
need 'struct nss_csum_obs csum_obs;' "$SRC/nss_drv.h" "per-core observer state"
need 'static_assert(sizeof(struct n2h_descriptor) == 32);' "$SRC/nss_drv.h" "N2H descriptor size assert"
need 'static_assert(offsetof(struct n2h_descriptor, bit_flags) == 14);' "$SRC/nss_drv.h" "bit_flags offset 14 assert"
need 'static_assert(offsetof(struct n2h_descriptor, buffer_type) == 16);' "$SRC/nss_drv.h" "buffer_type offset 16 assert"
need '#define NSS_N2H_FLAG_IPV4_IP_CHECKSUM_VALID' "$SRC/nss_csum_obs.h" "0x0001 flag"
need '#define NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID' "$SRC/nss_csum_obs.h" "0x0002 flag"
need 'flags & (NSS_N2H_FLAG_IPV4_IP_CHECKSUM_VALID |' "$SRC/nss_csum_obs.h" "mask low two verdict bits"
need 'NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID);' "$SRC/nss_csum_obs.h" "mask ends before unknown bits"
need 'READ_ONCE(obs->q[queue].count[c])' "$SRC/nss_csum_obs.h" "reader accessor on flush update"
need 'WRITE_ONCE(obs->q[queue].count[c], val + batch->count[c]);' "$SRC/nss_csum_obs.h" "WRITE_ONCE flush update"
need 'WRITE_ONCE(obs->q[q].count[c], 0);' "$SRC/nss_csum_obs.h" "WRITE_ONCE reset update"
need 'struct nss_csum_obs_queue' "$SRC/nss_csum_obs.h" "aligned per-queue state"
need '} __aligned(64);' "$SRC/nss_csum_obs.h" "cacheline alignment"
need 'nss_csum_obs_note' "$SRC/nss_ring.c" "batch note in data recv"
need 'nss_csum_obs_flush' "$SRC/nss_ring.c" "batch flush in poll"
need 'nss_csum_obs_reset(&core->csum_obs);' "$SRC/nss_ring.c" "ring-start observer reset"
need 'nss_csum_obs_init(&core->csum_obs);' "$SRC/nss_core.c" "probe observer init"
need 'debugfs_create_file("n2h_csum", 0400' "$SRC/nss_core.c" "read-only observer debugfs file"
need 'DEFINE_SHOW_ATTRIBUTE(nss_csum_obs);' "$SRC/nss_core.c" "read-only show handler"
need 'nss_csum_obs_emit(&core->csum_obs' "$SRC/nss_core.c" "observer emitter"
need 'if (!IS_ERR_OR_NULL(csum_obs_file))' "$SRC/nss_core.c" "debugfs success check"
need 'MX4DBG evt=NSS_CSUM_OBS result=ok file=n2h_csum' "$SRC/nss_core.c" "success marker"
need 'MX4DBG evt=NSS_CSUM_OBS result=fail file=n2h_csum' "$SRC/nss_core.c" "failure marker"

# Legacy diag schema stays v2 and untouched by the observer header.
need 'emit(ctx, "diag_version", 2);' "$SRC/nss_diag.h" "legacy diag schema version"
reject 'csum_obs' "$SRC/nss_diag.h" "legacy diag must not depend on observer"

# Observer hot path: no atomics, no packet content reads, no printk.
# Only metadata bit_flags is classified by the observer. The ring RX path
# may set CHECKSUM_UNNECESSARY only under the guarded L4-valid condition
# in nss_data_recv (after the observer/diag hooks, before GRO).
reject 'atomic64_|atomic_inc|atomic_add' "$SRC/nss_csum_obs.h" "no atomics in observer"
reject 'printk|pr_info|pr_err|pr_warn|dev_warn|netdev_' "$SRC/nss_csum_obs.h" "no print in observer"
reject 'skb->data|skb_headlen|skb_copy|payload' "$SRC/nss_csum_obs.h" "no packet content access"
need 'skb->ip_summed = CHECKSUM_UNNECESSARY;' "$SRC/nss_ring.c" "guarded CHECKSUM_UNNECESSARY in ring RX"
need 'NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID' "$SRC/nss_ring.c" "L4-valid flag guard"
need 'skb->ip_summed == CHECKSUM_NONE' "$SRC/nss_ring.c" "checksum-state guard"
need '!skb_is_nonlinear(skb)' "$SRC/nss_ring.c" "nonlinear guard"
need '!skb_vlan_tag_present(skb)' "$SRC/nss_ring.c" "VLAN guard"
need '!skb->encapsulation' "$SRC/nss_ring.c" "encapsulation guard"
need 'skb->protocol == htons(ETH_P_IP)' "$SRC/nss_ring.c" "IPv4 ethertype guard"
need 'skb->protocol == htons(ETH_P_IPV6)' "$SRC/nss_ring.c" "IPv6 ethertype guard"
need 'iph->version == 4 && iph->ihl == 5' "$SRC/nss_ring.c" "IPv4 version/ihl==5 guard"
need '!ip_is_fragment(iph)' "$SRC/nss_ring.c" "IPv4 fragment guard"
need 'iph->protocol == IPPROTO_TCP' "$SRC/nss_ring.c" "IPv4 TCP-only guard (UDP stays NONE)"
need 'tot == skb->len' "$SRC/nss_ring.c" "IPv4 tot_len agreement guard"
need 'tot >= off + sizeof(struct tcphdr)' "$SRC/nss_ring.c" "IPv4 tot_len minimum guard"
need 'ip6->version == 6' "$SRC/nss_ring.c" "IPv6 version guard"
need 'ip6->nexthdr == IPPROTO_TCP' "$SRC/nss_ring.c" "IPv6 nexthdr-directly-TCP guard"
need 'plen + sizeof(struct ipv6hdr) ==' "$SRC/nss_ring.c" "IPv6 payload_len agreement guard"
need 'th->doff < 5 || (u32)th->doff * 4 > l4_len' "$SRC/nss_ring.c" "TCP doff guard"
need 'skb->len >= sizeof(struct iphdr)' "$SRC/nss_ring.c" "IPv4 length-before-deref guard"
need 'skb->len >= sizeof(struct ipv6hdr)' "$SRC/nss_ring.c" "IPv6 length-before-deref guard"
reject 'IPPROTO_UDP' "$SRC/nss_ring.c" "UDP must stay CHECKSUM_NONE in ring RX"
reject 'CHECKSUM_UNNECESSARY' "$SRC/nss_csum_obs.h" "header must not set CHECKSUM_UNNECESSARY"
[ "$(grep -c 'skb->ip_summed = CHECKSUM_UNNECESSARY;' "$SRC/nss_ring.c")" -eq 1 ] || {
	echo "NSS-CSUM-OBS MOCK FAILED: expected one guarded ip_summed assignment" >&2
	exit 1
}
set_line=$(grep -n 'skb->ip_summed = CHECKSUM_UNNECESSARY;' "$SRC/nss_ring.c" | cut -d: -f1)
obs_line=$(grep -n 'nss_csum_obs_note(csum_obs' "$SRC/nss_ring.c" | cut -d: -f1)
gro_line=$(grep -n 'napi_gro_receive(napi, skb);' "$SRC/nss_ring.c" | cut -d: -f1)
[ "$obs_line" -lt "$set_line" ] && [ "$set_line" -lt "$gro_line" ] || {
	echo "NSS-CSUM-OBS MOCK FAILED: CHECKSUM_UNNECESSARY must follow observer hook and precede GRO" >&2
	exit 1
}
reject 'pr_(info|err|warn).*nss_csum_obs_' "$SRC/nss_ring.c" "no per-packet logging"

[ "$(grep -c 'nss_csum_obs_reset(&core->csum_obs);' "$SRC/nss_ring.c")" -eq 1 ] || {
	echo "NSS-CSUM-OBS MOCK FAILED: expected one observer reset in nss_ring.c" >&2
	exit 1
}
[ "$(grep -c 'nss_csum_obs_init(&core->csum_obs);' "$SRC/nss_core.c")" -eq 1 ] || {
	echo "NSS-CSUM-OBS MOCK FAILED: expected one observer init in nss_core.c" >&2
	exit 1
}
init_line=$(grep -n 'nss_csum_obs_init(&core->csum_obs);' "$SRC/nss_core.c" | cut -d: -f1)
file_line=$(grep -n 'debugfs_create_file("n2h_csum", 0400' "$SRC/nss_core.c" | cut -d: -f1)
[ "$init_line" -lt "$file_line" ] || {
	echo "NSS-CSUM-OBS MOCK FAILED: observer init must precede debugfs" >&2
	exit 1
}
[ "$(grep -c 'nss_csum_obs_flush' "$SRC/nss_ring.c")" -eq 1 ] || {
	echo "NSS-CSUM-OBS MOCK FAILED: expected one batch flush in nss_ring.c" >&2
	exit 1
}
flush_line=$(grep -n 'nss_csum_obs_flush' "$SRC/nss_ring.c" | cut -d: -f1)
next_line=$(grep -n '^next:' "$SRC/nss_ring.c" | cut -d: -f1)
[ "$flush_line" -gt "$next_line" ] || {
	echo "NSS-CSUM-OBS MOCK FAILED: batch flush must be outside the descriptor loop" >&2
	exit 1
}
echo "NSS-CSUM-OBS MOCK OK: unit + real nss_data_recv/nss_poll_n2h harness, READ_ONCE/WRITE_ONCE updates+reset, flush-before-complete/enable and budget-exhausted checks, flush-after-rearm mutation, ABI offset/flag checks, read-only debugfs, reset lifecycle, no atomics/printk, guarded CHECKSUM_UNNECESSARY only, legacy diag intact"
