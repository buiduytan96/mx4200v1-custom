#!/usr/bin/env bash
# Offline regression: a sysupgrade backup restoring stock/custom/legacy /etc/rc.local
# must not remove or duplicate the MX4DBG boot snapshot. Temp mock rootfs only;
# no router, no build, no real /etc/rc.local.
set -uo pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
SRC="$ROOT/custom-rootfs"
TMP=$(mktemp -d)
ORIG_PATH="$PATH"
failures=0

ok() { echo "  ok: $1"; }
bad() { echo "  FAIL: $1" >&2; failures=$((failures + 1)); }
cleanup() { rm -rf "$TMP"; }
trap cleanup EXIT

echo "== static overlay checks =="
if [ ! -e "$SRC/etc/rc.local" ]; then
	ok "debug overlay does not ship /etc/rc.local"
else
	bad "debug overlay still ships /etc/rc.local and can be overwritten by restore"
fi
if [ -x "$SRC/etc/init.d/mx4dbg" ]; then
	ok "dedicated init service exists and is executable"
else
	bad "missing executable init service custom-rootfs/etc/init.d/mx4dbg"
fi
if [ -L "$SRC/etc/rc.d/S97mx4dbg" ] && [ "$(readlink "$SRC/etc/rc.d/S97mx4dbg")" = "../init.d/mx4dbg" ]; then
	ok "init service enabled as S97mx4dbg"
else
	bad "missing enabled rc.d symlink S97mx4dbg -> ../init.d/mx4dbg"
fi
if [ -f "$SRC/etc/init.d/mx4dbg" ] && grep -q '^START=97$' "$SRC/etc/init.d/mx4dbg"; then
	ok "init service START=97 runs after S95done/rc.local"
else
	bad "init service START=97 missing or wrong"
fi
KEEP="$ROOT/package/base-files/files/lib/upgrade/keep.d/base-files-essential"
if [ -f "$KEEP" ] && grep -qx '/etc/rc.local' "$KEEP"; then
	ok "keep list includes /etc/rc.local (restore can overwrite legacy hook)"
else
	bad "keep list no longer includes /etc/rc.local; regression premise changed"
fi
if [ -f "$KEEP" ] && ! grep -qE 'mx4dbg|S97mx4dbg' "$KEEP"; then
	ok "init service and rc.d symlink are not in keep list"
else
	bad "init service/rc.d symlink unexpectedly in keep list"
fi

prepare_case() {
	name="$1"
	CASE="$TMP/$name"
	root="$CASE/root"
	mkdir -p "$root" "$CASE/proc" "$CASE/sys" "$CASE/run" "$CASE/dev" "$CASE/mockbin"
	cp -a "$SRC/." "$root/"
	mkdir -p "$root/etc"
	cat > "$root/etc/rc.common" <<'EOF'
#!/bin/sh
initscript=$1
action=$2
[ -n "$action" ] || action=help
shift 2
. "$initscript"
"$action" "$@"
EOF
	chmod 0755 "$root/etc/rc.common"

	cat > "$CASE/mockbin/fw_printenv" <<'EOF'
#!/bin/sh
sleep 1
: > "$MOCK_FW_MARKER"
echo 1
EOF
	cat > "$CASE/mockbin/uci" <<'EOF'
#!/bin/sh
exit 1
EOF
	chmod 0755 "$CASE/mockbin/"*

	printf '42.50 10.00\n' > "$CASE/proc/uptime"
	printf 'MemTotal: 524288 kB\nMemFree: 300000 kB\nMemAvailable: 400000 kB\nSwapTotal: 0 kB\nSwapFree: 0 kB\n' > "$CASE/proc/meminfo"
	printf '0.10 0.20 0.30 1/100 123\n' > "$CASE/proc/loadavg"
	printf 'cpu  100 0 50 850 0 0 0 0\n' > "$CASE/proc/stat"
	printf 'overlay /overlay overlay rw 0 0\n' > "$CASE/proc/mounts"
	: > "$CASE/proc/mtd"
	: > "$CASE/dev/kmsg"
	: > "$CASE/dev/console"

	export MX4DBG_LIB="$root/lib/mx4dbg.sh"
	export MX4DBG_PROC="$CASE/proc"
	export MX4DBG_SYS="$CASE/sys"
	export MX4DBG_ETC="$root/etc"
	export MX4DBG_TMP="$CASE/run"
	export MX4DBG_DEV_LOG="$CASE/dev/no-socket"
	export MX4DBG_DEV_KMSG="$CASE/dev/kmsg"
	export MX4DBG_DEV_CONSOLE="$CASE/dev/console"
	export MX4DBG_SLEEP1=0.05
	export MX4DBG_SLEEP2=0.05
	export MX4DBG_SLEEP3=0.05
	export MX4DBG_SNAPSHOT="$root/usr/sbin/mx4dbg-snapshot"
	export MOCK_FW_MARKER="$CASE/fw.done"
	export MOCK_RC_MARKER="$CASE/user-rc.ran"
	export PATH="$CASE/mockbin:$ORIG_PATH"
}

write_stock_rc() {
	cat > "$root/etc/rc.local" <<'EOF'
#!/bin/sh
# Put your custom commands here that should be executed once
# the system init finished. By default this file does nothing.

exit 0
EOF
}

write_custom_rc() {
	cat > "$root/etc/rc.local" <<'EOF'
#!/bin/sh
# User custom rc.local preserved by sysupgrade.
echo USER_RC_RAN > "$MOCK_RC_MARKER"
exit 0
EOF
}

write_legacy_rc() {
	cat > "$root/etc/rc.local" <<EOF
# MX4DBG debug hook (debug branch only; remove this file to restore stock rc.local).
# Keep the stock rc.local behavior: run once at the end of init, never fail boot.
[ -x "$root/usr/sbin/mx4dbg-snapshot" ] && "$root/usr/sbin/mx4dbg-snapshot" boot >/dev/null 2>&1 || true
exit 0
EOF
}

run_service() {
	[ -x "$root/etc/init.d/mx4dbg" ] || return 127
	MX4DBG_SNAPSHOT="$root/usr/sbin/mx4dbg-snapshot" sh "$root/etc/rc.common" "$root/etc/init.d/mx4dbg" boot >/dev/null 2>&1
}

wait_worker() {
	i=0
	while [ "$i" -lt 140 ]; do
		grep -q 'evt=RES phase=post180' "$MX4DBG_DEV_KMSG" 2>/dev/null && return 0
		/bin/sleep 0.05
		i=$((i + 1))
	done
	return 1
}

run_case() {
	name="$1"
	kind="$2"
	echo "== restore $name /etc/rc.local =="
	prepare_case "$name"
	case "$kind" in
		stock) write_stock_rc ;;
		custom) write_custom_rc ;;
		legacy) write_legacy_rc ;;
		*) bad "unknown fixture $kind"; return ;;
	esac
	before=$(sha256sum "$root/etc/rc.local" | awk '{print $1}')
	rm -f "$MOCK_FW_MARKER" "$MOCK_RC_MARKER"
	: > "$MX4DBG_DEV_KMSG"

	# Boot order: S95done runs restored /etc/rc.local, then S97mx4dbg init service.
	start_ms=$(date +%s%3N)
	sh "$root/etc/rc.local" >/dev/null 2>&1 || true
	if [ -x "$root/etc/init.d/mx4dbg" ]; then
		run_service || bad "$name: init service returned nonzero"
	else
		bad "$name: no init service to run snapshot after restore"
	fi
	end_ms=$(date +%s%3N)
	elapsed=$((end_ms - start_ms))
	if [ "$elapsed" -lt 900 ] && [ ! -e "$MOCK_FW_MARKER" ]; then
		ok "$name: hook returned asynchronously (elapsed_ms=$elapsed)"
	else
		bad "$name: hook blocked boot or ran synchronously (elapsed_ms=$elapsed marker=$([ -e "$MOCK_FW_MARKER" ] && echo yes || echo no))"
	fi
	if wait_worker; then
		ok "$name: bounded snapshot worker completed"
	else
		bad "$name: snapshot worker did not finish"
	fi
	count=$(grep -c 'evt=BOOT phase=init' "$MX4DBG_DEV_KMSG" 2>/dev/null || true)
	if [ "$count" = "1" ]; then
		ok "$name: snapshot boot logged exactly once"
	else
		bad "$name: snapshot boot count=$count (expected 1)"
	fi
	if grep -q 'evt=DRV ' "$MX4DBG_DEV_KMSG" 2>/dev/null; then
		ok "$name: snapshot DRV event logged"
	else
		bad "$name: snapshot DRV event missing"
	fi
	after=$(sha256sum "$root/etc/rc.local" | awk '{print $1}')
	if [ "$before" = "$after" ]; then
		ok "$name: /etc/rc.local unchanged by debug service"
	else
		bad "$name: /etc/rc.local was modified"
	fi
	if [ "$kind" = "custom" ]; then
		if [ -f "$MOCK_RC_MARKER" ] && grep -q '^USER_RC_RAN$' "$MOCK_RC_MARKER"; then
			ok "custom: user rc.local command still runs"
		else
			bad "custom: user rc.local command did not run"
		fi
	fi
	if [ -x "$root/etc/init.d/mx4dbg" ]; then
		run_service || bad "$name: second init service call failed"
		/bin/sleep 0.15
		count2=$(grep -c 'evt=BOOT phase=init' "$MX4DBG_DEV_KMSG" 2>/dev/null || true)
		if [ "$count2" = "1" ]; then
			ok "$name: guard suppresses duplicate service invocation"
		else
			bad "$name: duplicate service invocation count=$count2"
		fi
	fi
}

run_case stock stock
run_case custom custom
run_case legacy legacy

if [ "$failures" -gt 0 ]; then
	echo "RC-LOCAL RESTORE MOCK FAILED: $failures failure(s)" >&2
	exit 1
fi
echo "RC-LOCAL RESTORE MOCK OK: stock/custom/legacy rc.local restore keeps one async snapshot"
