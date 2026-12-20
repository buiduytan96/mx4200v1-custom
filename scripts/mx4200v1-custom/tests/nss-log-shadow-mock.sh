#!/usr/bin/env bash
# Offline regression for firmware log shadow timer stopping when full.
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
SRC="$ROOT/package/kernel/nss-wifi-drv/src"
TESTS="$ROOT/scripts/mx4200v1-custom/tests"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
CC_BIN="${CC:-cc}"

python3 "$TESTS/nss_log_shadow_extract.py" "$SRC/nss_ring.c" "$TMP/nss_log_shadow_generated.h"
"$CC_BIN" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-sign-compare \
	-I"$TMP" "$TESTS/nss_log_shadow_test.c" -o "$TMP/nss_log_shadow_test"
"$TMP/nss_log_shadow_test"

need() {
	local pattern="$1" file="$2" label="$3"
	grep -qF -- "$pattern" "$file" || {
		echo "NSS-LOG-SHADOW MOCK FAILED: missing $label ($pattern)" >&2
		exit 1
	}
}
need 'HRTIMER_NORESTART' "$SRC/nss_ring.c" "NORESTART on full shadow"
need 'nss_log_shadow_start(core);' "$SRC/nss_core.c" "boot shadow start"
[ "$(grep -c 'nss_log_shadow_start(core);' "$SRC/nss_core.c")" -eq 1 ] || {
	echo "NSS-LOG-SHADOW MOCK FAILED: expected one shadow start call" >&2; exit 1; }
need 'nss_log_shadow_stop(core);' "$SRC/nss_core.c" "halt shadow stop"
[ "$(grep -c 'nss_log_shadow_stop(core);' "$SRC/nss_core.c")" -eq 1 ] || {
	echo "NSS-LOG-SHADOW MOCK FAILED: expected one shadow stop call" >&2; exit 1; }
need 'nss_log_show_ring(core, s);' "$SRC/nss_core.c" "debugfs log reader"
need 'guard(spinlock_irqsave)(&core->shadow_lock);' "$SRC/nss_ring.c" "take shadow lock"
echo "NSS-LOG-SHADOW MOCK OK: source lifecycle wiring and real-function regression"
