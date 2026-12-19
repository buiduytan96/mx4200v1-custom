#!/usr/bin/env bash
# Offline mock tests for MX4DBG userspace logging, finite boot snapshots,
# logger failure handling, line limits and absence of mock secret leakage.
set -uo pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
LIB="${1:-$ROOT/custom-rootfs/lib/mx4dbg.sh}"
SNAP="${2:-$ROOT/custom-rootfs/usr/sbin/mx4dbg-snapshot}"
[[ -f "$LIB" && -f "$SNAP" ]] || { echo "MX4DBG mock files missing: $LIB $SNAP" >&2; exit 1; }

tmp=$(mktemp -d)
sock_pid=""
cleanup() { [ -n "$sock_pid" ] && kill "$sock_pid" 2>/dev/null || true; rm -rf "$tmp"; }
trap cleanup EXIT
mkdir -p "$tmp/bin" "$tmp/emptybin" "$tmp/sys" "$tmp/proc" "$tmp/etc" "$tmp/tmp" "$tmp/dev"
export MOCK_LOGGER_LOG="$tmp/logger.log"
export MOCK_SLEEP_LOG="$tmp/sleep.log"
export PATH="$tmp/bin:$PATH"

cat > "$tmp/bin/logger" <<'EOF'
#!/bin/sh
if [ "${MOCK_LOGGER_MODE:-ok}" = "fail" ]; then
	exit 1
fi
printf '%s\n' "$*" >> "$MOCK_LOGGER_LOG"
EOF
cat > "$tmp/bin/sleep" <<'EOF'
#!/bin/sh
printf '%s\n' "$*" >> "$MOCK_SLEEP_LOG"
EOF
cat > "$tmp/bin/fw_printenv" <<'EOF'
#!/bin/sh
echo 1
EOF
cat > "$tmp/bin/uci" <<'EOF'
#!/bin/sh
[ "${1:-}" = "-q" ] && shift
[ "${1:-}" = "get" ] || exit 1
case "${2:-}" in
	firewall.@defaults[0].flow_offloading_hw) echo 1 ;;
	firewall.@defaults[0].flow_offloading) echo 1 ;;
	network.wan.device) echo wan ;;
	sqm.eth1.enabled) echo 0 ;;
	sqm.eth1.script) echo ppe_cake.qos ;;
	sqm.eth1.qdisc) echo cake ;;
	pbr.config.enabled) echo 0 ;;
	adblock-fast.config.enabled) echo 0 ;;
	*) exit 1 ;;
esac
EOF
chmod 0755 "$tmp/bin/"*

# Mock sysfs/procfs/etc; secrets are planted in files that must never be logged.
mkdir -p "$tmp/sys/class/ubi/ubi0" "$tmp/sys/fs/pstore" "$tmp/sys/module/ramoops" \
	"$tmp/sys/module/nss_wifi_drv" "$tmp/sys/kernel/debug/core.nss" \
	"$tmp/sys/module/ath11k" "$tmp/sys/class/ieee80211/phy0" \
	"$tmp/sys/class/remoteproc/remoteproc0" "$tmp/sys/module/dwc3" \
	"$tmp/sys/module/xhci_hcd" "$tmp/sys/module/usb_storage" \
	"$tmp/sys/bus/usb/devices/1-1" "$tmp/sys/class/phy/phy0" \
	"$tmp/sys/class/net/wan" "$tmp/sys/class/net/eth0" \
	"$tmp/sys/devices/system/cpu/cpu0/cpufreq" \
	"$tmp/sys/class/thermal/thermal_zone0" "$tmp/sys/class/thermal/thermal_zone1" \
	"$tmp/sys/class/watchdog/watchdog0" "$tmp/sys/block/zram0" \
	"$tmp/sys/bus/i2c/devices/i2c-0" "$tmp/sys/class/leds/led0" \
	"$tmp/sys/bus/gpio/devices/gpiochip0" "$tmp/sys/class/bluetooth"
echo running > "$tmp/sys/class/remoteproc/remoteproc0/state"
echo up > "$tmp/sys/class/net/wan/operstate"
echo down > "$tmp/sys/class/net/eth0/operstate"
echo 'MOCK_SECRET_MAC_AA:BB:CC:DD:EE:FF' > "$tmp/sys/class/net/wan/address"
echo 1017600 > "$tmp/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq"
echo 45000 > "$tmp/sys/class/thermal/thermal_zone0/temp"
echo 55000 > "$tmp/sys/class/thermal/thermal_zone1/temp"
echo active > "$tmp/sys/class/watchdog/watchdog0/state"
echo 268435456 > "$tmp/sys/block/zram0/disksize"
echo "42.50 10.00" > "$tmp/proc/uptime"
echo "Linksys MX4200v1" > "$tmp/proc/device-tree-model"
mkdir -p "$tmp/proc/device-tree" && mv "$tmp/proc/device-tree-model" "$tmp/proc/device-tree/model"
cat > "$tmp/proc/meminfo" <<'EOF'
MemTotal:        524288 kB
MemFree:         300000 kB
MemAvailable:    400000 kB
SwapTotal:        65536 kB
SwapFree:         65000 kB
EOF
echo "0.10 0.20 0.30 1/100 123" > "$tmp/proc/loadavg"
printf 'cpu  100 0 50 850 0 0 0 0\n' > "$tmp/proc/stat"
printf 'dev:    size   erasesize  name\nmtd0: 00100000 00001000 "0:sbl1"\n' > "$tmp/proc/mtd"
printf 'overlay /overlay overlay rw 0 0\n' > "$tmp/proc/mounts"
printf 'MOCK_SECRET_CMDLINE_IP_192.0.2.123\n' > "$tmp/proc/cmdline"
echo 'r0+debug-1' > "$tmp/etc/openwrt_version"
cat > "$tmp/etc/openwrt_release" <<'EOF'
DISTRIB_ID='OpenWrt-MX4200v1-Debug'
DISTRIB_RELEASE='debug-1.0'
DISTRIB_REVISION='r0+debug-1'
DISTRIB_TARGET='qualcommax/ipq807x'
EOF
echo 'root:$6$MOCK_SECRET_PASS_LEAK:0:0:99999:7:::' > "$tmp/etc/shadow"
echo 'MOCK_SECRET_SSID_LEAK' > "$tmp/etc/wireless-secret"

export MX4DBG_LIB="$LIB"
export MX4DBG_PROC="$tmp/proc" MX4DBG_SYS="$tmp/sys" MX4DBG_ETC="$tmp/etc"
export MX4DBG_TMP="$tmp/tmp" MX4DBG_DEV_KMSG="$tmp/dev/kmsg" MX4DBG_DEV_CONSOLE="$tmp/dev/console"
export MX4DBG_DEV_LOG="$tmp/dev/log"
: > "$tmp/dev/kmsg"; : > "$tmp/dev/console"; : > "$MOCK_LOGGER_LOG"; : > "$MOCK_SLEEP_LOG"

failures=0
ok() { echo "  ok: $1"; }
bad() { echo "  FAIL: $1" >&2; failures=$((failures + 1)); }
expect_grep() { grep -qE "$1" "$2" && ok "$3" || bad "$3 ($2: $(tr '\n' ' ' < "$2" 2>/dev/null))"; }
expect_no_grep() { ! grep -qE "$1" "$2" && ok "$3" || bad "$3 (found '$1' in $2)"; }

# Create a UNIX socket so mx4dbg takes the syslog-RAM path.
python3 - "$MX4DBG_DEV_LOG" <<'PY' &
import socket, sys, time
s = socket.socket(socket.AF_UNIX)
s.bind(sys.argv[1])
time.sleep(30)
PY
sock_pid=$!
for _ in $(seq 1 40); do [ -S "$MX4DBG_DEV_LOG" ] && break; /bin/sleep 0.05; done
[ -S "$MX4DBG_DEV_LOG" ] || bad "mock unix socket not ready"

echo "== helper success/limit/secret =="
# shellcheck disable=SC1090
. "$LIB"
mx4dbg TEST ok=1 "long=$(printf 'A%.0s' $(seq 1 1500))" "secret=does-not-matter"
rc=$?
[ "$rc" -eq 0 ] && ok "mx4dbg returns 0" || bad "mx4dbg returned $rc"
expect_grep "MX4DBG t=42.50 evt=TEST ok=1" "$MOCK_LOGGER_LOG" "mx4dbg writes uptime/event code"
line=$(tail -1 "$MOCK_LOGGER_LOG")
[ "${#line}" -le 500 ] && ok "mx4dbg line capped (len=${#line})" || bad "line not capped: ${#line}"
expect_no_grep "MOCK_SECRET" "$MOCK_LOGGER_LOG" "helper output has no planted secret"

echo "== logger failure falls back to kmsg, still returns 0 =="
MOCK_LOGGER_MODE=fail mx4dbg TEST fallback=1
rc=$?
[ "$rc" -eq 0 ] && ok "mx4dbg logger failure returns 0" || bad "logger failure altered status $rc"
expect_grep "evt=TEST fallback=1" "$MX4DBG_DEV_KMSG" "logger failure writes kmsg fallback"

echo "== missing log socket uses kmsg =="
: > "$MX4DBG_DEV_KMSG"
MX4DBG_DEV_LOG="$tmp/dev/no-socket" mx4dbg TEST early=1
rc=$?
[ "$rc" -eq 0 ] && ok "missing log socket returns 0" || bad "missing socket altered status $rc"
expect_grep "evt=TEST early=1" "$MX4DBG_DEV_KMSG" "missing log socket writes kmsg"

echo "== boot snapshot success/events/no secret leak =="
: > "$MOCK_LOGGER_LOG"; : > "$MX4DBG_DEV_KMSG"; : > "$MX4DBG_DEV_CONSOLE"
MX4DBG_NO_SPAWN=1 sh "$SNAP" boot; rc=$?
[ "$rc" -eq 0 ] && ok "snapshot boot exits 0" || bad "snapshot boot exited $rc"
for ev in BOOT IDENT BOOTPART UBI_OVERLAY PSTORE WIFI USB EDMA_PPE WAN SVC DRV; do
	expect_grep "evt=$ev " "$MOCK_LOGGER_LOG" "snapshot logs $ev"
done
for secret in MOCK_SECRET_SSID_LEAK MOCK_SECRET_PASS_LEAK MOCK_SECRET_CMDLINE MOCK_SECRET_MAC AA:BB:CC:DD:EE:FF 192.0.2.123; do
	expect_no_grep "$secret" "$MOCK_LOGGER_LOG" "snapshot does not leak $secret"
done
expect_no_grep "MOCK_SECRET" "$MX4DBG_DEV_KMSG" "kmsg has no secret"

echo "== post-boot resource snapshot =="
: > "$MOCK_LOGGER_LOG"
MX4DBG_NO_SPAWN=1 sh "$SNAP" phase post15; rc=$?
[ "$rc" -eq 0 ] && ok "post snapshot exits 0" || bad "post snapshot exited $rc"
expect_grep "evt=RES phase=post15" "$MOCK_LOGGER_LOG" "post snapshot logs RAM/zram/CPU"
expect_grep "mem_avail_kb=400000" "$MOCK_LOGGER_LOG" "post snapshot logs MemAvailable"
expect_grep "thermal_max_mC=55000" "$MOCK_LOGGER_LOG" "post snapshot logs thermal max"
expect_grep "zram_bytes=268435456" "$MOCK_LOGGER_LOG" "post snapshot logs zram size"
expect_no_grep "MOCK_SECRET" "$MOCK_LOGGER_LOG" "post snapshot has no secret"

echo "== logger failure during snapshot still exits 0 and falls back =="
: > "$MOCK_LOGGER_LOG"; : > "$MX4DBG_DEV_KMSG"; rm -f "$MX4DBG_TMP/.mx4dbg_boot_done"
MOCK_LOGGER_MODE=fail MX4DBG_NO_SPAWN=1 sh "$SNAP" boot; rc=$?
[ "$rc" -eq 0 ] && ok "snapshot logger failure exits 0" || bad "snapshot logger failure exit $rc"
expect_grep "evt=BOOT phase=init" "$MX4DBG_DEV_KMSG" "snapshot fallback writes BOOT to kmsg"

echo "== finite post-boot schedule (default 15/45/120) =="
: > "$MOCK_LOGGER_LOG"; : > "$MOCK_SLEEP_LOG"; rm -f "$MX4DBG_TMP/.mx4dbg_boot_done"
MX4DBG_NO_SPAWN=0 sh "$SNAP" boot
for _ in $(seq 1 80); do
	grep -q "phase=post180" "$MOCK_LOGGER_LOG" && break
	/bin/sleep 0.05
done
expect_grep "^15$" "$MOCK_SLEEP_LOG" "schedule sleeps 15s first"
expect_grep "^45$" "$MOCK_SLEEP_LOG" "schedule sleeps 45s second"
expect_grep "^120$" "$MOCK_SLEEP_LOG" "schedule sleeps 120s final"
[ "$(grep -c 'evt=RES phase=post' "$MOCK_LOGGER_LOG")" -eq 3 ] && ok "exactly 3 post-boot snapshots" || bad "post snapshots: $(grep -c 'evt=RES phase=post' "$MOCK_LOGGER_LOG")"
[ "$(grep -c 'evt=BOOT phase=init' "$MOCK_LOGGER_LOG")" -eq 1 ] && ok "boot logged once for schedule" || bad "boot log count: $(grep -c 'evt=BOOT phase=init' "$MOCK_LOGGER_LOG")"

echo "== duplicate boot invocation is suppressed =="
: > "$MOCK_LOGGER_LOG"
MX4DBG_NO_SPAWN=1 sh "$SNAP" boot
! grep -q "evt=BOOT phase=init" "$MOCK_LOGGER_LOG" && ok "duplicate boot snapshot suppressed" || bad "duplicate boot emitted BOOT"

if (( failures > 0 )); then
	echo "MX4DBG MOCK FAILED: $failures failure(s)" >&2
	exit 1
fi
echo "MX4DBG MOCK OK"
