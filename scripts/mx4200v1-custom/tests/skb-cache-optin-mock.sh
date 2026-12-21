#!/usr/bin/env bash
# Offline build-option mock: default refuses cache flag; opt-in requires it.
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
SEED="$ROOT/configs/mx4200v1-custom.config"
VC="$ROOT/scripts/mx4200v1-custom/verify-config.sh"
KP="$ROOT/target/linux/qualcommax/patches-7.3/0999-net-core-skbuff-add-dma-2k-head-cache.patch"
SRC="$ROOT/package/kernel/nss-wifi-drv/src/nss_ring.c"
OPT='CONFIG_KERNEL_CFLAGS="-DNSS_SKB_CACHE_2K=1"'

[ -f "$KP" ] && grep -q 'ifdef NSS_SKB_CACHE_2K' "$KP" || {
	echo "SKB-CACHE OPTIN MOCK FAILED: kernel guard missing" >&2; exit 1; }
grep -q 'nss_skb_cache_2k' "$SRC" && grep -q 'alloc_skb_dma_2k' "$SRC" || {
	echo "SKB-CACHE OPTIN MOCK FAILED: module path missing" >&2; exit 1; }

# Build a synthetic resolved config containing every required symbol.
awk '/^required=\(/,/^\)/ { if (match($0, /'"'"'[^'"'"']+'"'"'/)) print substr($0, RSTART+1, RLENGTH-2) }' "$VC" > "$TMP/req"
cat "$SEED" "$TMP/req" | awk '!seen[$0]++' > "$TMP/default.config"
grep -vFx "$OPT" "$TMP/default.config" > "$TMP/off.config"
{ cat "$TMP/default.config"; printf '%s\n' "$OPT"; } > "$TMP/on.config"

run_vc() {
	local envflag="$1" cfg="$2"
	if MX4200V1_SKB_CACHE="$envflag" MX4200V1_SKB_CACHE_TRIAL=0 \
		bash "$VC" "$SEED" "$cfg" >"$TMP/out" 2>&1; then return 0; fi
	return 1
}
# Default: no helper flag accepted, opt-in flag rejected.
run_vc 0 "$TMP/off.config" || { cat "$TMP/out" >&2; echo "SKB-CACHE OPTIN MOCK FAILED: default rejected" >&2; exit 1; }
if run_vc 0 "$TMP/on.config"; then
	echo "SKB-CACHE OPTIN MOCK FAILED: default accepted opt-in flag" >&2; exit 1
fi
# Opt-in: helper flag required, missing flag rejected.
run_vc 1 "$TMP/on.config" || { cat "$TMP/out" >&2; echo "SKB-CACHE OPTIN MOCK FAILED: opt-in rejected flag" >&2; exit 1; }
if run_vc 1 "$TMP/off.config"; then
	echo "SKB-CACHE OPTIN MOCK FAILED: opt-in accepted missing flag" >&2; exit 1
fi
VA="${ROOT}/scripts/mx4200v1-custom/verify-artifacts.sh"
grep -qF 'SYMVERS="${VMLINUX%/*}/Module.symvers"' "$VA" || {
	echo "SKB-CACHE OPTIN MOCK FAILED: SYMVERS not derived from VMLINUX" >&2; exit 1; }
if grep -qE 'SYMVERS=.*find .*Module\.symvers' "$VA"; then
	echo "SKB-CACHE OPTIN MOCK FAILED: SYMVERS may pick an external module" >&2; exit 1
fi
grep -qF 'default build nss-wifi-drv.ko contains skb_cache_2k' "$VA" || {
	echo "SKB-CACHE OPTIN MOCK FAILED: off build accepts stale cache module" >&2; exit 1; }
echo "SKB-CACHE OPTIN MOCK OK: default rejects opt-in flag; opt-in requires kernel+module guard flag; verify-artifacts uses VMLINUX Module.symvers and rejects stale module"
