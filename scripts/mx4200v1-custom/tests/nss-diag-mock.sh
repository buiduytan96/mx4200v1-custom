#!/usr/bin/env bash
# Offline unit + wiring checks for the NSS diagnostic counters.
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
SRC="$ROOT/package/kernel/nss-wifi-drv/src"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

CC_BIN="${CC:-cc}"
command -v "$CC_BIN" >/dev/null 2>&1 || { echo "NSS-DIAG MOCK FAILED: C compiler missing" >&2; exit 1; }

"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -pthread \
	-I"$SRC" "$ROOT/scripts/mx4200v1-custom/tests/nss_diag_test.c" \
	-o "$TMP/nss_diag_test"
"$TMP/nss_diag_test"

need() {
	local pattern="$1" file="$2" label="$3"
	grep -qF -- "$pattern" "$file" || {
		echo "NSS-DIAG MOCK FAILED: missing $label ($pattern in $file)" >&2
		exit 1
	}
}
need '#include "nss_diag.h"' "$SRC/nss_drv.h" "diag header include"
need 'struct nss_diag diag;' "$SRC/nss_drv.h" "per-core diag state"
need 'nss_diag_note_irq_sos' "$SRC/nss_ring.c" "SOS IRQ counter"
need 'nss_diag_sos_poll_done' "$SRC/nss_ring.c" "SOS poll counter"
need 'nss_diag_refill_done' "$SRC/nss_ring.c" "refill outcome counter"
need 'nss_diag_reset' "$SRC/nss_ring.c" "ring-start counter reset"
need 'NSS_REFILL_SRC_SOS' "$SRC/nss_ring.c" "SOS refill source"
need 'NSS_REFILL_SRC_N2H' "$SRC/nss_ring.c" "N2H refill source"
for r in CAP RING_FULL ALLOC_FAIL MAP_FAIL LENT_FAIL OTHER; do
	need "NSS_REFILL_STOP_$r" "$SRC/nss_ring.c" "refill stop $r"
done
need 'debugfs_create_file("diag", 0400' "$SRC/nss_core.c" "read-only diag debugfs file"
need 'DEFINE_SHOW_ATTRIBUTE(nss_diag)' "$SRC/nss_core.c" "read-only diag show handler"
need 'nss_diag_emit' "$SRC/nss_core.c" "diag emitter"
need 'MX4DBG evt=NSS_DIAG' "$SRC/nss_core.c" "compiled diag marker"
# No per-IRQ/buffer printk added beside the existing ratelimited refill failure lines.
! grep -qE 'pr_(info|err|warn).*nss_diag_(refill_done|sos_poll_done|note_irq_sos)' "$SRC/nss_ring.c" || {
	echo "NSS-DIAG MOCK FAILED: printk on counter hot path" >&2
	exit 1
}
echo "NSS-DIAG MOCK OK: real header logic full/partial/zero/fails/sources/large/concurrency; driver wiring and read-only debugfs marker"
