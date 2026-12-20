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
need 'alloc_pages_exact(' "$SRC/nss_ring.c" "exact page allocation"
need 'free_pages_exact(core->shadow, bytes);' "$SRC/nss_ring.c" "exact page free"
need 'devm_add_action_or_reset(core->dev, nss_log_shadow_free, core);' "$SRC/nss_ring.c" "devres action"
if grep -qF 'devm_kcalloc' "$SRC/nss_ring.c"; then
	echo "NSS-LOG-SHADOW MOCK FAILED: shadow still uses devm_kcalloc" >&2
	exit 1
fi
python3 - "$SRC/nss_core.c" "$SRC/nss_ring.c" <<'PY'
import sys
core = open(sys.argv[1], encoding="utf-8").read()
ring = open(sys.argv[2], encoding="utf-8").read()

def body(text, needle):
    i = text.index(needle)
    j = text.index("\n}\n", i)
    return text[i:j]

halt = body(core, "static void nss_core_halt(struct nss_core *core)")
assert halt.index("nss_log_shadow_stop(core);") < halt.index("nss_rings_stop(core);")
remove = body(core, "static void nss_remove(struct platform_device *pdev)")
assert remove.index("debugfs_remove_recursive(core->debugfs);") < remove.index("nss_core_halt(core);")
stop = body(ring, "void nss_log_shadow_stop(struct nss_core *core)")
assert stop.index("hrtimer_cancel(&core->shadow_timer);") < stop.index("nss_log_shadow_take(core);")
free_fn = body(ring, "static void nss_log_shadow_free(void *data)")
assert "hrtimer_cancel" not in free_fn and "nss_log_shadow_take" not in free_fn
assert "free_pages_exact(core->shadow, bytes);" in free_fn
init_fn = body(ring, "int nss_log_shadow_init(struct nss_core *core)")
assert "alloc_pages_exact(" in init_fn and "devm_add_action_or_reset(" in init_fn
assert init_fn.index("alloc_pages_exact(") < init_fn.index("devm_add_action_or_reset(")
assert "devm_kcalloc" not in init_fn
print("NSS-LOG-SHADOW source order OK: stop before rings; debugfs remove before halt; cancel before take/free; init alloc before devres")
PY
echo "NSS-LOG-SHADOW MOCK OK: source lifecycle wiring and real-function regression"
