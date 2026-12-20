#!/usr/bin/env bash
# Offline tests for NSS SOS/refill diagnostic counters:
# 1) shared header unit test (schema v2, helper logic)
# 2) barrier ordering test + per-barrier mutation on the real nss_diag.h
# 3) harness compiling the real nss_refill(), nss_poll_sos(), nss_poll_n2h()
#    call, nss_isr() and nss_rings_start() reset/IRQ wiring from nss_ring.c
# 4) mutation swap: swap SOS/N2H caller sources and require the harness to fail
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
SRC="$ROOT/package/kernel/nss-wifi-drv/src"
TESTS="$ROOT/scripts/mx4200v1-custom/tests"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

CC_BIN="${CC:-cc}"
command -v "$CC_BIN" >/dev/null 2>&1 || { echo "NSS-DIAG MOCK FAILED: C compiler missing" >&2; exit 1; }

"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -pthread \
	-I"$SRC" "$TESTS/nss_diag_test.c" -o "$TMP/nss_diag_test"
"$TMP/nss_diag_test"

"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror \
	-I"$SRC" "$TESTS/nss_diag_barrier_test.c" -o "$TMP/nss_diag_barrier_test"
"$TMP/nss_diag_barrier_test"

# Barrier mutation: remove each smp_wmb/smp_rmb call one at a time; the
# event-order barrier test against the real header must fail every time.
mkdir -p "$TMP/barrier-mut"
python3 "$TESTS/nss_diag_barrier_mutation.py" "$SRC/nss_diag.h" "$TMP/barrier-mut" > "$TMP/barrier-mut/list.txt"
while read -r idx token offset; do
	dir="$TMP/barrier-mut/mut$idx"
	"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -I"$dir" \
		"$TESTS/nss_diag_barrier_test.c" -o "$dir/test"
	set +e
	"$dir/test" > "$dir/log" 2>&1
	mrc=$?
	set -e
	if [ "$mrc" -eq 0 ]; then
		echo "NSS-DIAG MOCK FAILED: barrier mutation $idx ($token at $offset) not caught" >&2
		cat "$dir/log" >&2
		exit 1
	fi
	echo "NSS-DIAG BARRIER MUTATION OK: removed $token at $offset caught (rc=$mrc)"
done < "$TMP/barrier-mut/list.txt"

# Stale-read regression mutation: drop READ_ONCE from the real header; the
# barrier/read-event test must catch the lost reader edges.
mkdir -p "$TMP/stale-mut"
python3 - "$SRC/nss_diag.h" "$TMP/stale-mut/nss_diag.h" <<'PY'
from pathlib import Path
import sys

src = Path(sys.argv[1]).read_text(encoding="utf-8")
if "READ_ONCE(" not in src:
    raise SystemExit("no READ_ONCE calls to mutate")
out = src.replace("READ_ONCE(", "(")
Path(sys.argv[2]).write_text(out, encoding="utf-8", newline="\n")
PY
"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -I"$TMP/stale-mut" \
	"$TESTS/nss_diag_barrier_test.c" -o "$TMP/stale-mut/test"
set +e
"$TMP/stale-mut/test" > "$TMP/stale-mut/log" 2>&1
stale_rc=$?
set -e
if [ "$stale_rc" -eq 0 ] || ! grep -q 'BARRIER FAIL' "$TMP/stale-mut/log"; then
	echo "NSS-DIAG MOCK FAILED: READ_ONCE removal not caught" >&2
	cat "$TMP/stale-mut/log" >&2
	exit 1
fi
echo "NSS-DIAG STALE-READ MUTATION OK: READ_ONCE removal caught (rc=$stale_rc)"

build_harness() {
	local src="$1" out="$2" extra="${3:-}"
	local dir
	dir=$(mktemp -d "$TMP/harness.XXXXXX")
	python3 "$TESTS/nss_refill_extract.py" extract "$src" "$dir/nss_refill_generated.h"
	"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
		-Wno-sign-compare $extra -I"$dir" -I"$SRC" \
		"$TESTS/nss_refill_harness.c" -o "$out"
}

build_harness "$SRC/nss_ring.c" "$TMP/nss_refill_harness"
"$TMP/nss_refill_harness"
build_harness "$SRC/nss_ring.c" "$TMP/nss_refill_harness_optin" "-DNSS_SKB_CACHE_2K=1"
"$TMP/nss_refill_harness_optin"

# Mutation: swap the two caller source arguments only; compile/run real
# extracted callers and require failure.
mkdir -p "$TMP/mut"
python3 "$TESTS/nss_refill_extract.py" mutate-swap "$SRC/nss_ring.c" "$TMP/mut/nss_ring.c"
build_harness "$TMP/mut/nss_ring.c" "$TMP/nss_refill_harness_mut"
set +e
"$TMP/nss_refill_harness_mut" > "$TMP/mut.log" 2>&1
mut_rc=$?
set -e
if [ "$mut_rc" -eq 0 ] || ! grep -q 'HARNESS FAIL' "$TMP/mut.log"; then
	echo "NSS-DIAG MOCK FAILED: caller SOS/N2H swap was not caught (rc=$mut_rc)" >&2
	cat "$TMP/mut.log" >&2
	exit 1
fi
echo "NSS-DIAG MUTATION OK: swapped SOS/N2H refill callers caught (rc=$mut_rc)"

# Lock regression mutation: move the shared ring guard after the diagnostic
# writes; lockdep_assert_held at the real call must catch it.
mkdir -p "$TMP/mut-unlock"
python3 "$TESTS/nss_refill_extract.py" mutate-unlock "$SRC/nss_ring.c" \
	"$TMP/mut-unlock/nss_ring.c"
build_harness "$TMP/mut-unlock/nss_ring.c" "$TMP/nss_refill_harness_unlock"
set +e
"$TMP/nss_refill_harness_unlock" > "$TMP/mut-unlock.log" 2>&1
unlock_rc=$?
set -e
if [ "$unlock_rc" -eq 0 ] || ! grep -q 'lockdep' "$TMP/mut-unlock.log"; then
	echo "NSS-DIAG MOCK FAILED: refill writes moved outside ring lock not caught (rc=$unlock_rc)" >&2
	cat "$TMP/mut-unlock.log" >&2
	exit 1
fi
echo "NSS-DIAG LOCK MUTATION OK: refill guard moved after diag writes caught (rc=$unlock_rc)"

need() {
	local pattern="$1" file="$2" label="$3"
	grep -qF -- "$pattern" "$file" || {
		echo "NSS-DIAG MOCK FAILED: missing $label ($pattern in $file)" >&2
		exit 1
	}
}
need '#include "nss_diag.h"' "$SRC/nss_drv.h" "diag header include"
need '#define NSS_RING_ENTRIES	128' "$SRC/nss_drv.h" "actual ring entries 128"
need '#define NSS_RING_USABLE_ENTRIES	(NSS_RING_ENTRIES - 1)' "$SRC/nss_drv.h" "usable ring capacity"
need '} __aligned(64);' "$SRC/nss_diag.h" "cacheline-padded diag type"
need 'struct nss_diag diag;' "$SRC/nss_drv.h" "per-core diag state"
need '#include <asm/barrier.h>' "$SRC/nss_drv.h" "kernel barrier include"
need 'nss_diag_init' "$SRC/nss_diag.h" "explicit diag initialization"
need 'nss_diag_init(&core->diag);' "$SRC/nss_core.c" "probe calls diag init"
need 'smp_wmb();' "$SRC/nss_diag.h" "writer barriers"
need 'smp_rmb();' "$SRC/nss_diag.h" "reader barriers"
need 'nss_diag_refill_target' "$SRC/nss_diag.h" "target min(budget, ring usable)"
need 'snapshot_valid' "$SRC/nss_diag.h" "snapshot reset/validity guard"
need 'nss_diag_note_irq_sos' "$SRC/nss_ring.c" "SOS IRQ counter"
need 'nss_diag_sos_poll_done' "$SRC/nss_ring.c" "SOS poll counter"
need 'nss_diag_refill_done' "$SRC/nss_ring.c" "refill outcome counter"
need 'lockdep_assert_held(&ring->lock);' "$SRC/nss_ring.c" "refill ring lock guard"
need 'u64 refill_posted[NSS_DIAG_SRC_MAX];' "$SRC/nss_diag.h" "posted writer fields u64"
need 'atomic64_t irq_sos;' "$SRC/nss_diag.h" "IRQ counter stays atomic64"
need 'atomic64_t sos_polls;' "$SRC/nss_diag.h" "poll counter stays atomic64"
need 'NSS_RING_USABLE_ENTRIES' "$SRC/nss_ring.c" "refill target capacity argument"
need 'nss_diag_reset' "$SRC/nss_ring.c" "ring-start counter reset"
# Single reset writer across the driver, only in nss_ring.c; one explicit
# init in nss_core.c, before the diag debugfs file is created.
[ "$(grep -Rl 'nss_diag_reset(' "$SRC"/*.c | wc -l)" -eq 1 ] &&
[ "$(grep -Rl 'nss_diag_reset(' "$SRC"/*.c)" = "$SRC/nss_ring.c" ] &&
[ "$(grep -c 'nss_diag_reset(' "$SRC/nss_ring.c")" -eq 1 ] || {
	echo "NSS-DIAG MOCK FAILED: expected one nss_diag_reset call, only in nss_ring.c" >&2
	exit 1
}
[ "$(grep -Rl 'nss_diag_init(' "$SRC"/*.c | wc -l)" -eq 1 ] &&
[ "$(grep -c 'nss_diag_init(&core->diag);' "$SRC/nss_core.c")" -eq 1 ] || {
	echo "NSS-DIAG MOCK FAILED: expected one nss_diag_init call in nss_core.c" >&2
	exit 1
}
init_line=$(grep -n 'nss_diag_init(&core->diag);' "$SRC/nss_core.c" | cut -d: -f1)
diag_line=$(grep -n 'diag_file = debugfs_create_file("diag", 0400' "$SRC/nss_core.c" | cut -d: -f1)
[ "$init_line" -lt "$diag_line" ] || {
	echo "NSS-DIAG MOCK FAILED: diag init must precede debugfs diag file creation" >&2
	exit 1
}
# No memory barriers added to IRQ/refill/poll hot paths.
! grep -qE 'smp_(wmb|rmb)\(' "$SRC/nss_ring.c" "$SRC/nss_core.c" || {
	echo "NSS-DIAG MOCK FAILED: barrier added to nss_ring.c/nss_core.c hot path" >&2
	exit 1
}
need 'NSS_REFILL_SRC_SOS' "$SRC/nss_ring.c" "SOS refill source"
need 'NSS_REFILL_SRC_N2H' "$SRC/nss_ring.c" "N2H refill source"
for r in CAP RING_FULL ALLOC_FAIL MAP_FAIL LENT_FAIL OTHER BUDGET; do
	need "NSS_REFILL_STOP_$r" "$SRC/nss_ring.c" "refill stop $r"
done
need 'diag_file = debugfs_create_file("diag", 0400' "$SRC/nss_core.c" "read-only diag debugfs file"
need 'if (!IS_ERR_OR_NULL(diag_file))' "$SRC/nss_core.c" "debugfs success check"
need 'MX4DBG evt=NSS_DIAG result=ok file=diag' "$SRC/nss_core.c" "diag success marker"
need 'MX4DBG evt=NSS_DIAG result=fail file=diag' "$SRC/nss_core.c" "diag failure marker"
need 'DEFINE_SHOW_ATTRIBUTE(nss_diag)' "$SRC/nss_core.c" "read-only diag show handler"
need 'nss_diag_emit' "$SRC/nss_core.c" "diag emitter"
# No per-IRQ/buffer printk added beside the existing ratelimited refill failure lines.
! grep -qE 'pr_(info|err|warn).*nss_diag_(refill_done|sos_poll_done|note_irq_sos)' "$SRC/nss_ring.c" || {
	echo "NSS-DIAG MOCK FAILED: printk on counter hot path" >&2
	exit 1
}
echo "NSS-DIAG MOCK OK: real nss_refill/nss_isr/nss_rings_start harness (ring128/usable127, wrap, cap, zero, partial fail, full127/budget, sources, swap/unlock mutations, lockdep ring guard, reset-before-IRQ), shared ring lock unit concurrency+reader with atomic irq/poll, barrier order+mutation, stale-read mutation, single reset writer/init lifecycle, schema v2, debugfs success check"