#!/usr/bin/env bash
# Offline checks for the first-boot overlay and the UCI parser used by
# verify-rootfs.py. No router, network, or OpenWrt runtime is needed.
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../.." && pwd)
OVERLAY="${1:-$ROOT/files/etc/uci-defaults/99-mx4200v1-custom}"
[[ -f "$OVERLAY" ]] || OVERLAY="$ROOT/custom-rootfs/etc/uci-defaults/99-mx4200v1-custom"
[[ -f "$OVERLAY" ]] || { echo "overlay script not found" >&2; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/bin" "$tmp/state/state" "$tmp/state/pending"

cat > "$tmp/bin/uci" <<'EOF'
#!/bin/sh
state="$FAKE_UCI_STATE"
[ "${1:-}" = "-q" ] && shift
cmd="${1:-}"; shift || exit 1
get() {
	key="$1"
	if [ -f "$state/pending/$key" ]; then
		cat "$state/pending/$key"
	elif [ -f "$state/state/$key" ]; then
		cat "$state/state/$key"
	else
		return 1
	fi
}
case "$cmd" in
	get)
		[ "$#" -eq 1 ] || exit 1
		get "$1"
		;;
	set)
		[ "$#" -eq 1 ] || exit 1
		kv="$1"
		key="${kv%%=*}"
		val="${kv#*=}"
		mkdir -p "$state/pending"
		printf '%s' "$val" > "$state/pending/$key"
		;;
	commit)
		[ "$#" -eq 1 ] || exit 1
		cfg="$1"
		[ "${FAKE_UCI_FAIL_COMMIT:-}" = "$cfg" ] && exit 1
		for f in "$state"/pending/"$cfg".*; do
			[ -e "$f" ] || continue
			mv "$f" "$state/state/${f##*/}"
		done
		;;
	*)
		exit 1
		;;
esac
exit 0
EOF
chmod 0755 "$tmp/bin/uci"
export FAKE_UCI_STATE="$tmp/state"
export PATH="$tmp/bin:$PATH"

reset_state() {
	rm -rf "$tmp/state"
	mkdir -p "$tmp/state/state" "$tmp/state/pending"
	set_state uhttpd.main.redirect_https 0
	set_state sqm.eth1.script piece_of_cake.qos
	set_state sqm.eth1.enabled 0
	set_state sqm.eth1.qdisc cake
	set_state sqm.eth1.interface eth1
	set_state network.wan.device wan.7
}
set_state() { printf '%s' "$2" > "$tmp/state/state/$1"; }
expect_val() {
	local key="$1" want="$2" got
	got=$(uci -q get "$key" 2>/dev/null || true)
	[ "$got" = "$want" ] || {
		echo "OFFLINE FAILED: $key = '$got', wanted '$want'" >&2
		exit 1
	}
}
expect_missing() {
	if [ -e "$tmp/state/state/$1" ]; then
		echo "OFFLINE FAILED: $1 should not be committed" >&2
		exit 1
	fi
}

# 1. Stock config: redirect HTTPS, retarget only sqm.eth1, keep disabled, mark.
reset_state
unset FAKE_UCI_FAIL_COMMIT || true
sh "$OVERLAY"
expect_val uhttpd.main.redirect_https 1
expect_val sqm.eth1.script ppe_cake.qos
expect_val sqm.eth1.qdisc cake
expect_val sqm.eth1.enabled 0
expect_val sqm.eth1.interface wan
expect_val system.@system[0].mx4200v1_custom_defaults 1

# 2. A failed marker commit must fail the script and leave marker uncommitted.
reset_state
FAKE_UCI_FAIL_COMMIT=system sh "$OVERLAY" && {
	echo "OFFLINE FAILED: overlay succeeded despite system commit failure" >&2
	exit 1
} || true
expect_missing system.@system[0].mx4200v1_custom_defaults

# 3. A user-modified SQM queue is left alone; HTTPS overlay still applies.
reset_state
set_state sqm.eth1.enabled 1
set_state sqm.eth1.script piece_of_cake.qos
set_state sqm.eth1.interface eth0
sh "$OVERLAY"
expect_val uhttpd.main.redirect_https 1
expect_val sqm.eth1.enabled 1
expect_val sqm.eth1.script piece_of_cake.qos
expect_val sqm.eth1.interface eth0
expect_val system.@system[0].mx4200v1_custom_defaults 1

# 4. UCI parser must ignore commented listeners and parse active list entries.
python3 - "$ROOT/scripts/mx4200v1-custom/verify-rootfs.py" "$tmp" <<'PY'
import importlib.util
import os
import sys

spec = importlib.util.spec_from_file_location("verify_rootfs", sys.argv[1])
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
root = sys.argv[2]
os.makedirs(os.path.join(root, "etc/config"), exist_ok=True)
with open(os.path.join(root, "etc/config/uhttpd"), "w", encoding="utf-8") as fh:
    fh.write("config uhttpd main\n\t# list listen_https 0.0.0.0:443\n\toption redirect_https 0\n")
mod.root = root
sec = mod.find_section(mod.parse_uci("etc/config/uhttpd"), "uhttpd", "main")
assert sec is not None
assert sec["lists"].get("listen_https", []) == [], "comment was parsed as listener"
assert "listen_https" not in sec["options"], "comment was parsed as option"
with open(os.path.join(root, "etc/config/uhttpd"), "w", encoding="utf-8") as fh:
    fh.write("config uhttpd main\n\tlist listen_https 0.0.0.0:443\n\tlist listen_https [::]:443\n\toption redirect_https 0\n")
sec = mod.find_section(mod.parse_uci("etc/config/uhttpd"), "uhttpd", "main")
assert sec["lists"].get("listen_https") == ["0.0.0.0:443", "[::]:443"], sec
print("UCI comment/list parser OK")
PY

echo "OFFLINE DEFAULTS OK: eth1 overlay, failed commit handling, user queue preserved, HTTPS comment ignored"
