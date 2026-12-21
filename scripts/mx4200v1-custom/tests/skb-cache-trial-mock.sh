#!/usr/bin/env bash
# Offline tests for the image-local 2K NSS skb cache trial opt-in.
# No router, no firmware/kernel build, no shared build artifacts, no UCI writes.
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

TRIAL="$ROOT/scripts/mx4200v1-custom/trial/install.sh"
PATCH="$ROOT/scripts/mx4200v1-custom/trial/nss-wifi-trial.patch"
PREP="$ROOT/scripts/mx4200v1-custom/prepare.sh"
VC="$ROOT/scripts/mx4200v1-custom/verify-config.sh"
VA="$ROOT/scripts/mx4200v1-custom/verify-artifacts.sh"
BASE_INIT="$ROOT/package/kernel/nss-wifi-drv/files/nss-wifi.init"
BASE_CFG="$ROOT/package/kernel/nss-wifi-drv/files/nss-wifi.config"
SEED="$ROOT/configs/mx4200v1-custom.config"
SRC="$ROOT/package/kernel/nss-wifi-drv/src"

fail() { echo "SKB-CACHE TRIAL MOCK FAILED: $*" >&2; exit 1; }
ok() { echo "  ok: $*"; }
expect_eq() { [ "$1" = "$2" ] || fail "$3 (got '$1', wanted '$2')"; ok "$3"; }
expect_grep() { grep -qE "$1" "$2" || fail "$3"; ok "$3"; }
expect_no_grep() { ! grep -qE "$1" "$2" || fail "$3"; ok "$3"; }

echo "== build opt-in guard: flags, helper, default sources =="
[[ -f "$TRIAL" ]] || fail "trial overlay helper missing: $TRIAL"
[[ -f "$PATCH" ]] || fail "trial init patch missing: $PATCH"
expect_no_grep 'cache_trial|NSS_WIFI_CACHE_TRIAL' "$BASE_INIT" "baseline package init carries no trial logic"
expect_no_grep 'skb_cache_2k|list[[:space:]]+param' "$BASE_CFG" "baseline package config carries no cache opt-in"
expect_no_grep 'trial|cache-trial' "$ROOT/custom-rootfs/etc/uci-defaults/99-mx4200v1-custom" "overlay uci-defaults carries no trial UCI change"

# Baseline init is byte-identical to the verified f951 source.
printf '%s  %s\n' "$(sha256sum "$BASE_INIT" | awk '{print $1}')" "nss-wifi.init baseline"
[ "$(sha256sum "$BASE_INIT" | awk '{print $1}')" = "3b37e73b5034943567c87cad7803b76464de9d38d48079f07be8d74c2de7e7c1" ] ||
	fail "baseline package init changed from f951"
ok "baseline package init sha256 unchanged from f951"
[ "$(sha256sum "$BASE_CFG" | awk '{print $1}')" = "7edf84228fbb5e22b6a6f9153a535c18d2b3d5cbc426acc27c23a7b7b89306fb" ] ||
	fail "baseline package config changed from f951"
ok "baseline package config sha256 unchanged from f951"

# The trial helper requires a valid 0/1 flag.
if bash "$TRIAL" "$ROOT" "$TMP/bad-files" 2 >"$TMP/trial-bad.log" 2>&1; then
	fail "trial helper accepted invalid flag"
fi
ok "trial helper rejects invalid flag"

# Flag off: removes stale generated files only; leaves unrelated files alone.
mkdir -p "$TMP/default/files/etc/init.d" "$TMP/default/files/usr/share/nss-wifi" \
	"$TMP/default/files/etc/keep"
echo stale > "$TMP/default/files/etc/init.d/nss-wifi"
echo stale > "$TMP/default/files/usr/share/nss-wifi/cache-trial"
echo keep > "$TMP/default/files/etc/keep/keep"
bash "$TRIAL" "$ROOT" "$TMP/default/files" 0
[ ! -e "$TMP/default/files/etc/init.d/nss-wifi" ] || fail "flag-off left trial init"
[ ! -e "$TMP/default/files/usr/share/nss-wifi/cache-trial" ] || fail "flag-off left trial marker"
[ -e "$TMP/default/files/etc/keep/keep" ] || fail "flag-off removed unrelated overlay file"
ok "flag-off cleans only generated trial files"
mkdir -p "$TMP/preserve/files/etc/init.d"
printf '# custom overlay\n' > "$TMP/preserve/files/etc/init.d/nss-wifi"
bash "$TRIAL" "$ROOT" "$TMP/preserve/files" 0
cmp -s "$TMP/preserve/files/etc/init.d/nss-wifi" <(printf '# custom overlay\n') ||
	fail "flag-off deleted unrelated overlay init"
if bash "$TRIAL" "$ROOT" "$TMP/preserve/files" 1 >/dev/null 2>&1; then
	fail "trial flag accepted conflicting overlay init"
fi
ok "overlay helper preserves unrelated files and rejects conflicts"

# Flag on: creates marker + patched init in the files overlay, not in repo source.
mkdir -p "$TMP/trial/files"
bash "$TRIAL" "$ROOT" "$TMP/trial/files" 1
TRIAL_INIT="$TMP/trial/files/etc/init.d/nss-wifi"
TRIAL_MARKER="$TMP/trial/files/usr/share/nss-wifi/cache-trial"
[[ -f "$TRIAL_INIT" && -x "$TRIAL_INIT" ]] || fail "trial init not generated/executable"
[[ -f "$TRIAL_MARKER" ]] || fail "trial marker not generated"
sh -n "$TRIAL_INIT" || fail "trial init syntax invalid"
cmp -s "$BASE_INIT" "$TRIAL_INIT" && fail "trial init is identical to baseline"
expect_grep 'skb_cache_2k' "$TRIAL_INIT" "trial init names skb_cache_2k"
expect_grep '/usr/share/nss-wifi/cache-trial' "$TRIAL_INIT" "trial init uses image-local marker path"
expect_no_grep '^[[:space:]]*uci[[:space:]]+(set|add|del|commit|delete)' "$TRIAL_INIT" "trial init never mutates UCI"
ok "trial helper generates overlay-only marker and UCI-read-only init"

# prepare.sh wires the explicit flag and fails closed before side effects.
expect_grep 'MX4200V1_SKB_CACHE_TRIAL' "$PREP" "prepare.sh recognizes explicit trial flag"
expect_grep 'trial/install.sh' "$PREP" "prepare.sh invokes trial overlay helper"
expect_grep 'MX4200V1_SKB_CACHE_TRIAL' "$VA" "verify-artifacts.sh recognizes explicit trial flag"
if MX4200V1_SKB_CACHE=0 MX4200V1_SKB_CACHE_TRIAL=1 bash "$PREP" >"$TMP/prep-no-cache.log" 2>&1; then
	fail "prepare accepted trial without cache build opt-in"
fi
expect_grep 'trial|SKB_CACHE' "$TMP/prep-no-cache.log" "prepare rejects trial without cache opt-in"
if MX4200V1_SKB_CACHE=1 MX4200V1_SKB_CACHE_TRIAL=2 bash "$PREP" >"$TMP/prep-bad.log" 2>&1; then
	fail "prepare accepted invalid trial flag"
fi
ok "prepare fails closed for invalid/unsupported trial flag"

echo "== verify-config.sh opt-in guard =="
awk '/^required=\(/,/^\)/ { if (match($0, /'"'"'[^'"'"']+'"'"'/)) print substr($0, RSTART+1, RLENGTH-2) }' "$VC" > "$TMP/req"
cat "$SEED" "$TMP/req" | awk '!seen[$0]++' > "$TMP/default.config"
OPT='CONFIG_KERNEL_CFLAGS="-DNSS_SKB_CACHE_2K=1"'
grep -vFx "$OPT" "$TMP/default.config" > "$TMP/off.config"
{ cat "$TMP/default.config"; printf '%s\n' "$OPT"; } > "$TMP/on.config"
run_vc() {
	local cache="$1" trial="$2" cfg="$3"
	if MX4200V1_SKB_CACHE="$cache" MX4200V1_SKB_CACHE_TRIAL="$trial" \
		bash "$VC" "$SEED" "$cfg" >"$TMP/vc.out" 2>&1; then return 0; fi
	return 1
}
run_vc 0 0 "$TMP/off.config" || { cat "$TMP/vc.out" >&2; fail "default config rejected"; }
ok "default config without trial accepted"
if run_vc 0 1 "$TMP/on.config"; then fail "trial accepted without MX4200V1_SKB_CACHE=1"; fi
ok "trial rejected without cache build opt-in"
if run_vc 1 1 "$TMP/off.config"; then fail "trial accepted without resolved kernel cache flag"; fi
ok "trial rejected without resolved kernel flag"
run_vc 1 1 "$TMP/on.config" || { cat "$TMP/vc.out" >&2; fail "valid trial config rejected"; }
ok "valid trial config accepted"
if run_vc 1 2 "$TMP/on.config"; then fail "invalid trial flag accepted"; fi
ok "invalid trial flag rejected"

echo "== trial init: ordering, config precedence, fail-closed, no UCI writes =="
MOCKBIN="$TMP/mockbin"
mkdir -p "$MOCKBIN"
cat > "$MOCKBIN/logger" <<'EOF'
#!/bin/sh
msg="$*"
if [ ! -t 0 ]; then
	line=""
	IFS= read -r line || true
	[ -n "$line" ] && msg="$msg $line"
fi
echo "logger: $msg" >> "$MOCK_LOG"
EOF
cat > "$MOCKBIN/modprobe" <<'EOF'
#!/bin/sh
p="${NSS_WIFI_SYSFS}/module/nss_wifi_drv/parameters/skb_cache_2k"
snap=absent
[ -f "$p" ] && snap=$(cat "$p" 2>/dev/null || echo unreadable)
echo "modprobe: $* snapshot=${snap}" >> "$MOCK_LOG"
exit 0
EOF
cat > "$MOCKBIN/uci" <<'EOF'
#!/bin/sh
echo "uci: $*" >> "$MOCK_UCI_LOG"
[ "${1:-}" = "-q" ] && shift
[ "${1:-}" = "get" ] || exit 1
case "${2:-}" in
	nss-wifi.general.offload) printf '%s\n' "${MOCK_OFFLOAD:-1}" ;;
	nss-wifi.general.firmware) printf '%s\n' "${MOCK_FIRMWARE:-12.5}" ;;
	nss-wifi.general.param)
		[ -n "${MOCK_PARAMS:-}" ] || exit 1
		printf '%s\n' "$MOCK_PARAMS"
		;;
	*) exit 1 ;;
esac
EOF
cat > "$MOCKBIN/dmesg" <<'EOF'
#!/bin/sh
cat "$MOCK_DMESG_FILE" 2>/dev/null
EOF
cat > "$MOCKBIN/sleep" <<'EOF'
#!/bin/sh
echo "sleep $*" >> "$MOCK_SLEEP_LOG"
EOF
cat > "$MOCKBIN/sync" <<'EOF'
#!/bin/sh
echo "sync" >> "$MOCK_LOG"
EOF
chmod 0755 "$MOCKBIN/"*
export PATH="$MOCKBIN:$PATH"
export MX4DBG_LIB="$ROOT/custom-rootfs/lib/mx4dbg.sh"
export MX4DBG_PROC=/proc

setup_case() {
	local name="$1"
	CASE_DIR="$TMP/case.$name"
	rm -rf "$CASE_DIR"
	mkdir -p "$CASE_DIR/bin" "$CASE_DIR/sys/kernel/debug/test.nss" \
		"$CASE_DIR/sys/module/nss_wifi_drv/parameters" \
		"$CASE_DIR/sys/module/ath11k/parameters" \
		"$CASE_DIR/sys/bus/platform/drivers/ath11k/dev1/ieee80211/phy0" \
		"$CASE_DIR/sys/bus/pci/devices/pci0" \
		"$CASE_DIR/proc/device-tree/soc0/wifi@a000000" \
		"$CASE_DIR/etc"
	echo 0x1234 > "$CASE_DIR/sys/bus/pci/devices/pci0/vendor"
	echo 0x5678 > "$CASE_DIR/sys/bus/pci/devices/pci0/device"
	echo 'qcom,ipq8074-wifi' > "$CASE_DIR/proc/device-tree/soc0/wifi@a000000/compatible"
	echo wifili_start_marker > "$CASE_DIR/sys/kernel/debug/test.nss/wifili_start"
	echo 0 > "$CASE_DIR/sys/module/nss_wifi_drv/parameters/skb_cache_2k"
	echo 0 > "$CASE_DIR/sys/module/ath11k/parameters/nss_offload"
	echo 0 > "$CASE_DIR/sys/module/ath11k/parameters/frame_mode"
	echo "12.5" > "$CASE_DIR/sys/module/nss_wifi_drv/parameters/firmware"
	echo '[ 1.000000] nss-wifi-drv: radio0 ready' > "$CASE_DIR/dmesg"
	: > "$CASE_DIR/log"
	: > "$CASE_DIR/uci.log"
	: > "$CASE_DIR/sleep.log"
	: > "$CASE_DIR/kmsg.log"
	: > "$CASE_DIR/console.log"
	export NSS_WIFI_SYSFS="$CASE_DIR/sys"
	export NSS_WIFI_PROCFS="$CASE_DIR/proc"
	export NSS_WIFI_PENDING="$CASE_DIR/etc/nss-wifi.pending"
	export NSS_WIFI_CACHE_TRIAL="$CASE_DIR/etc/no-marker"
	export MOCK_LOG="$CASE_DIR/log"
	export MOCK_UCI_LOG="$CASE_DIR/uci.log"
	export MOCK_SLEEP_LOG="$CASE_DIR/sleep.log"
	export MOCK_DMESG_FILE="$CASE_DIR/dmesg"
	export MX4DBG_DEV_LOG="$CASE_DIR/no-socket"
	export MX4DBG_DEV_KMSG="$CASE_DIR/kmsg.log"
	export MX4DBG_DEV_CONSOLE="$CASE_DIR/console.log"
	export MOCK_OFFLOAD=1
	export MOCK_FIRMWARE=12.5
	export MOCK_PARAMS=""
	BOOT_FILE="$CASE_DIR/sys/kernel/debug/test.nss/boot"
	CACHE_FILE="$CASE_DIR/sys/module/nss_wifi_drv/parameters/skb_cache_2k"
	FW_FILE="$CASE_DIR/sys/module/nss_wifi_drv/parameters/firmware"
	PAYLOAD_FILE="$CASE_DIR/sys/module/nss_wifi_drv/parameters/payloads"
}
with_marker() { : > "$NSS_WIFI_CACHE_TRIAL"; }
run_trial_start() { sh -c '. "$1"; start_service' sh "$TRIAL_INIT"; }
assert_readonly_uci() {
	if grep -vE '^uci: (-q )?get ' "$MOCK_UCI_LOG" | grep -q .; then
		fail "init performed non-get UCI call: $(grep -vE '^uci: (-q )?get ' "$MOCK_UCI_LOG" | tr '\n' ' ')"
	fi
	ok "$1: UCI commands are read-only"
}

# 1. Trial image, stock config: default image-local opt-in before latch.
setup_case default-on
with_marker
run_trial_start
expect_eq "$(cat "$BOOT_FILE" 2>/dev/null)" 1 "trial image boots core"
expect_eq "$(cat "$CACHE_FILE")" 1 "trial default sets skb_cache_2k=1"
expect_eq "$(cat "$FW_FILE")" 12.5 "firmware parameter still written"
expect_grep '^modprobe: ath11k .*snapshot=1$' "$MOCK_LOG" "param visible before ath11k probe"
expect_grep '^logger: -t nss-wifi cache_trial skb_cache_2k=1$' "$MOCK_LOG" "trial default logged"
expect_no_grep '^modprobe: ath11k .*snapshot=0$' "$MOCK_LOG" "no pre-write snapshot at ath11k"
line_mod=$(grep -n '^modprobe: nss-wifi-drv' "$MOCK_LOG" | head -1 | cut -d: -f1)
line_def=$(grep -n '^logger: -t nss-wifi cache_trial skb_cache_2k=1$' "$MOCK_LOG" | head -1 | cut -d: -f1)
line_ath=$(grep -n '^modprobe: ath11k ' "$MOCK_LOG" | head -1 | cut -d: -f1)
[ -n "$line_mod" ] && [ -n "$line_def" ] && [ -n "$line_ath" ] &&
	[ "$line_mod" -lt "$line_def" ] && [ "$line_def" -lt "$line_ath" ] ||
	fail "order not modprobe(nss-wifi-drv) < trial write < modprobe(ath11k): mod=$line_mod def=$line_def ath=$line_ath"
ok "module load < trial parameter write < ath11k/core latch point"
expect_grep 'evt=WIFI_CORE result=up' "$MX4DBG_DEV_KMSG" "core reached up after boot latch"
assert_readonly_uci "trial default"

# 2. Trial marker absent (default/f951 fallback behavior): no write, stock alloc.
setup_case default-off
run_trial_start
expect_eq "$(cat "$BOOT_FILE" 2>/dev/null)" 1 "marker-absent image boots core"
expect_eq "$(cat "$CACHE_FILE")" 0 "marker-absent image leaves skb_cache_2k=0"
expect_no_grep 'cache_trial' "$MOCK_LOG" "marker-absent image logs no trial write"
expect_grep '^modprobe: ath11k .*snapshot=0$' "$MOCK_LOG" "param stays 0 at ath11k probe"
assert_readonly_uci "marker absent"

# 3. Preserved user config with explicit off + other config: user wins.
setup_case explicit-off
with_marker
export MOCK_PARAMS="skb_cache_2k=0 payloads=32768"
run_trial_start
expect_eq "$(cat "$BOOT_FILE" 2>/dev/null)" 1 "explicit-off config boots core"
expect_eq "$(cat "$CACHE_FILE")" 0 "explicit skb_cache_2k=0 is preserved"
expect_eq "$(cat "$PAYLOAD_FILE")" 32768 "other user param persists"
expect_no_grep 'cache_trial' "$MOCK_LOG" "explicit-off config skips trial default"
expect_grep '^logger: -t nss-wifi skb_cache_2k=0$' "$MOCK_LOG" "explicit off written by UCI loop"
expect_grep '^modprobe: ath11k .*snapshot=0$' "$MOCK_LOG" "explicit off visible before latch"
assert_readonly_uci "explicit off"

# 4. Preserved user config with explicit on + other config: no duplicate write.
setup_case explicit-on
with_marker
export MOCK_PARAMS="skb_cache_2k=1 payloads=32768"
run_trial_start
expect_eq "$(cat "$CACHE_FILE")" 1 "explicit skb_cache_2k=1 is preserved"
expect_eq "$(cat "$PAYLOAD_FILE")" 32768 "other user param persists with explicit on"
expect_no_grep 'cache_trial' "$MOCK_LOG" "explicit-on config skips trial default"
[ "$(grep -c '^logger: -t nss-wifi skb_cache_2k=1$' "$MOCK_LOG")" -eq 1 ] ||
	fail "explicit skb_cache_2k=1 was written more than once"
ok "explicit skb_cache_2k=1 written once (no duplicate default)"
assert_readonly_uci "explicit on"

# 5. Preserved/modified config with other settings only: trial default + settings.
setup_case other-config
with_marker
export MOCK_PARAMS="payloads=32768"
run_trial_start
expect_eq "$(cat "$CACHE_FILE")" 1 "trial default applies with other user config"
expect_eq "$(cat "$PAYLOAD_FILE")" 32768 "other user config remains intact"
expect_grep '^modprobe: ath11k .*snapshot=1$' "$MOCK_LOG" "trial default and user config visible before latch"
assert_readonly_uci "other config"

# 6. offload=0: host path, no nss-wifi-drv load, no cache parameter write.
setup_case offload-off
with_marker
export MOCK_OFFLOAD=0
run_trial_start
[ ! -e "$BOOT_FILE" ] || fail "offload=0 booted NSS core"
expect_eq "$(cat "$CACHE_FILE")" 0 "offload=0 leaves cache off"
expect_no_grep '^modprobe: nss-wifi-drv' "$MOCK_LOG" "offload=0 does not load nss-wifi-drv"
expect_grep '^modprobe: ath11k( |$)' "$MOCK_LOG" "offload=0 loads host wifi"
assert_readonly_uci "offload off"

# 7. Unsupported variant: trial marker present but module parameter absent.
setup_case unsupported-param
with_marker
rm -f "$CACHE_FILE"
mkdir -p "$CACHE_FILE" # redirect fails like an unsupported/missing parameter
run_trial_start
expect_eq "$(cat "$BOOT_FILE" 2>/dev/null)" 1 "unsupported param still boots stock path"
[ -d "$CACHE_FILE" ] && [ ! -f "$CACHE_FILE" ] || fail "unsupported param path changed"
expect_grep 'cache_trial unsupported: skb_cache_2k unavailable' "$MOCK_LOG" "unsupported trial parameter fails closed with log"
expect_no_grep 'cache_trial skb_cache_2k=1' "$MOCK_LOG" "unsupported trial does not claim activation"
assert_readonly_uci "unsupported param"

# 8. Explicit malformed value is never overwritten by trial default.
setup_case explicit-malformed
with_marker
export MOCK_PARAMS="skb_cache_2k=bogus"
run_trial_start
expect_no_grep 'cache_trial' "$MOCK_LOG" "malformed explicit value skips trial default"
expect_grep '^modprobe: ath11k .*snapshot=bogus$' "$MOCK_LOG" "explicit value is the only value presented to module"
expect_eq "$(cat "$CACHE_FILE")" bogus "init does not replace explicit malformed value"
ok "explicit malformed value is not overridden (kernel rejects/keeps default off)"

# 9. Pending protection marker: skip offload entirely, trial does not write.
setup_case pending-marker
with_marker
: > "$NSS_WIFI_PENDING"
run_trial_start
[ ! -e "$BOOT_FILE" ] || fail "pending marker booted NSS core"
expect_eq "$(cat "$CACHE_FILE")" 0 "pending marker leaves cache off"
expect_no_grep '^modprobe: nss-wifi-drv' "$MOCK_LOG" "pending marker skips nss-wifi-drv"
expect_grep 'offload skipped' "$MOCK_LOG" "pending marker logs skip"
assert_readonly_uci "pending marker"

echo "== activation proof from real existing driver harness counters / fallback =="
CC_BIN="${CC:-cc}"
command -v "$CC_BIN" >/dev/null 2>&1 || fail "C compiler missing for real nss_refill harness"
HDIR="$TMP/harness"
mkdir -p "$HDIR"
python3 "$ROOT/scripts/mx4200v1-custom/tests/nss_refill_extract.py" extract \
	"$SRC/nss_ring.c" "$HDIR/nss_refill_generated.h"
"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-sign-compare \
	-DNSS_SKB_CACHE_2K=1 -I"$HDIR" -I"$SRC" \
	"$ROOT/scripts/mx4200v1-custom/tests/nss_refill_harness.c" -o "$HDIR/nss_refill_harness"
"$HDIR/nss_refill_harness" > "$HDIR/harness.out"
expect_grep 'NSS-REFILL HARNESS OK: real nss_refill/nss_poll_sos/nss_poll_n2h' "$HDIR/harness.out" "real driver harness passed"
# Static proof that the trial candidate leaves driver latch/fallback path unchanged.
git_src="$SRC/nss_ring.c"
expect_grep 'static bool nss_skb_cache_2k;' "$git_src" "driver runtime default remains zero-initialized"
expect_grep 'module_param_named\(skb_cache_2k, nss_skb_cache_2k, bool, 0644\);' "$git_src" "driver parameter mode remains 0644"
expect_grep 'if \(nss_skb_cache_2k && cache_line_size\(\) == 64\)' "$git_src" "driver latches only in rings_start and requires 64B line"
expect_grep 'return alloc_skb\(NSS_EMPTY_BUFFER_ALLOC, GFP_ATOMIC\);' "$git_src" "driver stock fallback remains"
expect_no_grep 'debugfs.*boot|debugfs_cycle|cache_trial' "$git_src" "no debugfs cycling added to driver"

echo "== preserved config precedence / marker not persisted =="
# The trial marker lives in image rootfs, not /etc/config and not backup lists.
expect_no_grep 'nss-wifi.cache-trial|usr/share/nss-wifi/cache-trial' \
	"$ROOT/package/base-files/files/etc/sysupgrade.conf" \
	"marker is not in sysupgrade.conf"
if grep -RqsE 'nss-wifi.cache-trial|usr/share/nss-wifi/cache-trial' \
	"$ROOT/package/base-files/files/lib/upgrade/keep.d" \
	"$ROOT/custom-rootfs/lib/upgrade"; then
	fail "trial marker appears in keep/restore path"
fi
ok "trial marker is not in keep/restore paths"
# Package config stays the stock conffile; trial never changes UCI config.
expect_no_grep 'skb_cache_2k|list[[:space:]]+param' \
	"$ROOT/package/kernel/nss-wifi-drv/files/nss-wifi.config" \
	"packaged UCI config remains untouched by trial"
expect_no_grep '^[[:space:]]*uci[[:space:]]+(set|add_list|del_list|commit|delete)' \
	"$TRIAL_INIT" "trial init has no UCI mutation path"

echo "SKB-CACHE TRIAL MOCK OK: explicit build opt-in; marker-only trial default; ordering before latch; explicit user off/other config preserved; unsupported/malformed fail closed; no UCI writes; real harness counter/fallback proof"
