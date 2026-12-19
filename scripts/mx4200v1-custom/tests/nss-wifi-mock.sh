#!/usr/bin/env bash
# Offline mock tests for nss-wifi.init: radio wait timeout, ready path,
# protection marker creation, and no core boot on failure.
set -o pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
SCRIPT="${1:-$ROOT/package/kernel/nss-wifi-drv/files/nss-wifi.init}"
[[ -f "$SCRIPT" ]] || { echo "nss-wifi.init not found: $SCRIPT" >&2; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/bin"
export NSS_WIFI_SYSFS="$tmp/sys"
export NSS_WIFI_PROCFS="$tmp/proc"
export NSS_WIFI_PENDING="$tmp/etc/nss-wifi.pending"
export MOCK_LOG="$tmp/log"
export MOCK_DMESG_FILE="$tmp/dmesg"
export MOCK_SLEEP_LOG="$tmp/sleep.log"
export MX4DBG_LIB="$ROOT/custom-rootfs/lib/mx4dbg.sh"
export MX4DBG_DEV_LOG="$tmp/no-socket"
export MX4DBG_DEV_KMSG="$tmp/kmsg.log"
export MX4DBG_DEV_CONSOLE="$tmp/console.log"
export MX4DBG_PROC=/proc
export MOCK_LOGGER_MODE=ok

cat > "$tmp/bin/logger" <<'EOF'
#!/bin/sh
[ "${MOCK_LOGGER_MODE:-ok}" = fail ] && exit 1
msg="$*"
if [ ! -t 0 ]; then
	line=""
	IFS= read -r line || true
	[ -n "$line" ] && msg="$msg $line"
fi
echo "logger: $msg" >> "$MOCK_LOG"
EOF
cat > "$tmp/bin/modprobe" <<'EOF'
#!/bin/sh
echo "modprobe: $*" >> "$MOCK_LOG"
exit 0
EOF
cat > "$tmp/bin/uci" <<'EOF'
#!/bin/sh
[ "${1:-}" = "-q" ] && shift
[ "${1:-}" = "get" ] || exit 1
case "${2:-}" in
	nss-wifi.general.offload) echo "${MOCK_OFFLOAD:-1}" ;;
	nss-wifi.general.firmware) echo "12.5" ;;
	nss-wifi.general.param) exit 1 ;;
	*) exit 1 ;;
esac
EOF
cat > "$tmp/bin/dmesg" <<'EOF'
#!/bin/sh
cat "$MOCK_DMESG_FILE" 2>/dev/null
EOF
cat > "$tmp/bin/sleep" <<'EOF'
#!/bin/sh
echo "sleep $*" >> "$MOCK_SLEEP_LOG"
EOF
cat > "$tmp/bin/sync" <<'EOF'
#!/bin/sh
echo "sync" >> "$MOCK_LOG"
EOF
chmod 0755 "$tmp/bin/"*
export PATH="$tmp/bin:$PATH"

failures=0
ok() { echo "  ok: $1"; }
bad() { echo "  FAIL: $1" >&2; failures=$((failures + 1)); }
expect_eq() { [ "$1" = "$2" ] && ok "$3" || bad "$3 (got '$1', wanted '$2')"; }
expect_grep() { grep -qE "$1" "$2" && ok "$3" || bad "$3 (log: $(tr '\n' ' ' < "$2"))"; }
expect_no_grep() { ! grep -qE "$1" "$2" && ok "$3" || bad "$3 (log: $(tr '\n' ' ' < "$2"))"; }

setup_tree() {
	export NSS_WIFI_PENDING="$tmp/etc/nss-wifi.pending"
	rm -rf "$NSS_WIFI_SYSFS" "$NSS_WIFI_PROCFS" "$tmp/etc" "$MOCK_LOG" "$MOCK_SLEEP_LOG"
	: > "$MX4DBG_DEV_KMSG"; : > "$MX4DBG_DEV_CONSOLE"
	export MOCK_LOGGER_MODE=ok
	mkdir -p "$NSS_WIFI_SYSFS/kernel/debug/test.nss"
	mkdir -p "$NSS_WIFI_SYSFS/module/nss_wifi_drv/parameters"
	mkdir -p "$NSS_WIFI_SYSFS/module/ath11k/parameters"
	mkdir -p "$NSS_WIFI_SYSFS/bus/pci/devices/pci0"
	echo 0x1234 > "$NSS_WIFI_SYSFS/bus/pci/devices/pci0/vendor"
	echo 0x5678 > "$NSS_WIFI_SYSFS/bus/pci/devices/pci0/device"
	mkdir -p "$NSS_WIFI_SYSFS/bus/platform/drivers/ath11k"
	mkdir -p "$NSS_WIFI_PROCFS/device-tree/soc0/wifi@a000000"
	echo 'qcom,ipq8074-wifi' > "$NSS_WIFI_PROCFS/device-tree/soc0/wifi@a000000/compatible"
	mkdir -p "$(dirname "$NSS_WIFI_PENDING")"
	echo "wifili_start_marker" > "$NSS_WIFI_SYSFS/kernel/debug/test.nss/wifili_start"
	: > "$MOCK_DMESG_FILE"
	: > "$MOCK_LOG"
	: > "$MOCK_SLEEP_LOG"
}

run_start() {
	sh -c '. "$1"; start_service' sh "$SCRIPT"
}

boot_file="$NSS_WIFI_SYSFS/kernel/debug/test.nss/boot"

echo "== radio readiness timeout: do not boot core, keep marker, log =="
setup_tree
: > "$MOCK_DMESG_FILE"
run_start; rc=$?
expect_eq "$rc" 0 "timeout start_service returns safely"
[ ! -e "$boot_file" ] && ok "timeout does not write core boot" || bad "timeout wrote core boot: $(cat "$boot_file" 2>/dev/null)"
[ -e "$NSS_WIFI_PENDING" ] && ok "timeout keeps protection marker" || bad "timeout removed protection marker"
expect_grep "radios not ready|not booting NSS core|readiness" "$MOCK_LOG" "timeout logs readiness failure"
expect_grep "^sync$" "$MOCK_LOG" "marker creation is synced"
expect_no_grep "bring-up survived" "$MOCK_LOG" "timeout does not pretend bring-up survived"
expect_grep "evt=WIFI_MARKER marker=1" "$MX4DBG_DEV_KMSG" "debug marker event"
expect_grep "evt=WIFI_MOD module=nss-wifi-drv result=ok" "$MX4DBG_DEV_KMSG" "debug module event"
expect_grep "evt=WIFI_TIMEOUT .*marker=1 action=skip_boot" "$MX4DBG_DEV_KMSG" "debug timeout event"
expect_no_grep "evt=WIFI_CORE result=up" "$MX4DBG_DEV_KMSG" "timeout no debug core up"

echo "== ready path: boot core after marker and radios ready =="
setup_tree
mkdir -p "$NSS_WIFI_SYSFS/bus/platform/drivers/ath11k/dev1/ieee80211/phy0"
echo "[ 1.000000] nss-wifi-drv: radio0 ready" > "$MOCK_DMESG_FILE"
run_start; rc=$?
expect_eq "$rc" 0 "ready start_service returns 0"
expect_eq "$(cat "$boot_file" 2>/dev/null)" 1 "ready writes core boot=1"
expect_grep "wifili_start_marker" "$MOCK_LOG" "ready reads wifili_start and logs it"
expect_no_grep "radios not ready|not booting NSS core" "$MOCK_LOG" "ready path has no timeout error"
expect_grep "evt=WIFI_READY .*radios=1 qcn=0" "$MX4DBG_DEV_KMSG" "debug radio ready event"
expect_grep "evt=WIFI_CORE result=boot_requested" "$MX4DBG_DEV_KMSG" "debug core boot event"
expect_grep "evt=WIFI_CORE result=up" "$MX4DBG_DEV_KMSG" "debug core up event"
sync_line=$(grep -n '^sync$' "$MOCK_LOG" | head -1 | cut -d: -f1)
mod_line=$(grep -n '^modprobe: nss-wifi-drv' "$MOCK_LOG" | head -1 | cut -d: -f1)
[ -n "$sync_line" ] && [ -n "$mod_line" ] && [ "$sync_line" -lt "$mod_line" ] &&
	ok "marker is created/synced before nss-wifi-drv load" ||
	bad "marker not created before nss-wifi-drv (sync=$sync_line modprobe=$mod_line)"

echo "== marker creation failure: no nss-wifi-drv load, no core boot, host path fallback =="
setup_tree
export NSS_WIFI_PENDING="$tmp/no-such-dir/nss-wifi.pending"
run_start; rc=$?
expect_eq "$rc" 0 "marker failure start_service returns safely"
[ ! -e "$boot_file" ] && ok "marker failure does not write core boot" || bad "marker failure wrote core boot"
expect_no_grep "^modprobe: nss-wifi-drv" "$MOCK_LOG" "marker failure does not load nss-wifi-drv"
expect_grep "^modprobe: ath11k$" "$MOCK_LOG" "marker failure falls back to host wifi modules"
expect_grep "cannot create|protection marker" "$MOCK_LOG" "marker failure logs reason"
expect_no_grep "^sync$" "$MOCK_LOG" "marker failure does not sync a false marker"
expect_grep "evt=WIFI_FALLBACK reason=marker_create_fail marker=0" "$MX4DBG_DEV_KMSG" "debug marker failure event"

echo "== logger failure/missing does not change start_service exit =="
setup_tree
export MOCK_LOGGER_MODE=fail
: > "$MOCK_DMESG_FILE"
run_start; rc=$?
expect_eq "$rc" 0 "timeout with failing logger returns safely"
[ ! -e "$boot_file" ] && ok "failing logger timeout no core boot" || bad "failing logger booted core"
expect_grep "evt=WIFI_TIMEOUT" "$MX4DBG_DEV_KMSG" "failing logger debug event via kmsg"

setup_tree
export MOCK_LOGGER_MODE=ok
mv "$tmp/bin/logger" "$tmp/bin/logger.hidden"
mkdir -p "$NSS_WIFI_SYSFS/bus/platform/drivers/ath11k/dev1/ieee80211/phy0"
echo "[ 1.000000] nss-wifi-drv: radio0 ready" > "$MOCK_DMESG_FILE"
run_start 2>/dev/null; rc=$?
mv "$tmp/bin/logger.hidden" "$tmp/bin/logger"
expect_eq "$rc" 0 "missing logger ready path returns 0"
expect_eq "$(cat "$boot_file" 2>/dev/null)" 1 "missing logger ready still boots core"
expect_grep "evt=WIFI_CORE result=up" "$MX4DBG_DEV_KMSG" "missing logger debug event via kmsg"

if (( failures > 0 )); then
	echo "NSS-WIFI MOCK FAILED: $failures failure(s)" >&2
	exit 1
fi
echo "NSS-WIFI MOCK OK: timeout keeps marker and skips core boot; ready boots after marker; marker failure/logger loss stays safe"
