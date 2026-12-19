#!/usr/bin/env bash
# Offline mock tests for linksys_mx_pre_upgrade and its platform_do_upgrade callers.
set -o pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
TARGET="${1:-$ROOT/target/linux/qualcommax/ipq807x/base-files/lib/upgrade/platform.sh}"
[[ -f "$TARGET" ]] || { echo "target platform.sh not found: $TARGET" >&2; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/bin" "$tmp/envtmp"
export TMPDIR="$tmp/envtmp"
export MOCK_ENV_FILE="$tmp/uboot_env"
export MOCK_READ_FAIL_VAR=""
export MOCK_WRITE_FAIL=0
export MOCK_SETENV_CALLS="$tmp/setenv.calls"
export MOCK_SETENV_CONTENT="$tmp/setenv.content"
export MOCK_CALL_LOG="$tmp/calls.log"
export MOCK_LOGGER_LOG="$tmp/logger.log"
export MX4DBG_DEV_KMSG="$tmp/kmsg.log"
export MX4DBG_DEV_CONSOLE="$tmp/console.log"
export MX4DBG_DEV_LOG="$tmp/no-socket"
export MX4DBG_PROC=/proc

cat > "$tmp/bin/logger" <<'EOF'
#!/bin/sh
[ "${MOCK_LOGGER_MODE:-ok}" = fail ] && exit 1
printf '%s\n' "$*" >> "$MOCK_LOGGER_LOG"
EOF
cat > "$tmp/bin/fw_printenv" <<'EOF'
#!/bin/sh
var=""
[ "${1:-}" = "-n" ] && var="${2:-}"
if [ -n "${MOCK_READ_FAIL_VAR:-}" ] && [ "$var" = "$MOCK_READ_FAIL_VAR" ]; then
	echo "mock fw_printenv: forced read failure for $var" >&2
	exit 2
fi
val=$(awk -v k="$var" '$1 == k { sub(/^[^ ]+ /, ""); print; exit }' "$MOCK_ENV_FILE")
[ -n "$val" ] || exit 1
printf '%s\n' "$val"
EOF
cat > "$tmp/bin/fw_setenv" <<'EOF'
#!/bin/sh
echo "call:$*" >> "$MOCK_SETENV_CALLS"
if [ "${1:-}" = "-s" ]; then
	[ -f "${2:-}" ] || exit 1
	{ echo "---"; cat "$2"; } >> "$MOCK_SETENV_CONTENT"
	[ "${MOCK_WRITE_FAIL:-0}" = 1 ] && exit 1
	exit 0
fi
exit 1
EOF
chmod 0755 "$tmp/bin/fw_printenv" "$tmp/bin/fw_setenv" "$tmp/bin/logger"
export PATH="$tmp/bin:$PATH"

# shellcheck disable=SC1090
. "$TARGET"

# Replace flash-touching helpers with logging stubs.
remove_oem_ubi_volume() { echo "remove:$1" >> "$MOCK_CALL_LOG"; return 0; }
nand_do_upgrade() { echo "nand:$1" >> "$MOCK_CALL_LOG"; return 0; }
board_name() { echo "${MOCK_BOARD:-linksys,mx4200v1}"; }

failures=0
ok() { echo "  ok: $1"; }
bad() { echo "  FAIL: $1" >&2; failures=$((failures + 1)); }
expect_eq() { [ "$1" = "$2" ] && ok "$3" || bad "$3 (got '$1', wanted '$2')"; }
expect_nonzero() { if [ "$1" -ne 0 ]; then ok "$2"; else bad "$2"; fi; }
expect_zero() { if [ "$1" -eq 0 ]; then ok "$2"; else bad "$2"; fi; }
expect_no_setenv() {
	if [ -e "$MOCK_SETENV_CALLS" ] && [ -s "$MOCK_SETENV_CALLS" ]; then
		bad "$1 (fw_setenv was called: $(cat "$MOCK_SETENV_CALLS"))"
	else
		ok "$1"
	fi
}
expect_no_calls() {
	if [ -e "$MOCK_CALL_LOG" ] && [ -s "$MOCK_CALL_LOG" ]; then
		bad "$1 (calls: $(cat "$MOCK_CALL_LOG"))"
	else
		ok "$1"
	fi
}
expect_no_temp_left() {
	if find "$TMPDIR" -maxdepth 1 -name 'fw_env_upgrade.*' | grep -q .; then
		bad "$1 (temp file left: $(find "$TMPDIR" -maxdepth 1 -name 'fw_env_upgrade.*'))"
	else
		ok "$1"
	fi
}
write_env() {
	printf '%s\n' "$@" > "$MOCK_ENV_FILE"
}
reset_case() {
	rm -f "$MOCK_SETENV_CALLS" "$MOCK_SETENV_CONTENT" "$MOCK_CALL_LOG"
	rm -f "$TMPDIR"/fw_env_upgrade.* 2>/dev/null || true
	: > "$MOCK_LOGGER_LOG"; : > "$MX4DBG_DEV_KMSG"; : > "$MX4DBG_DEV_CONSOLE"
	unset CI_UBIPART CI_KERNPART UPGRADE_OPT_USE_CURR_PART MOCK_READ_FAIL_VAR MOCK_WRITE_FAIL MOCK_BOARD MOCK_LOGGER_MODE
	export MOCK_WRITE_FAIL=0
}

echo "== slot 1 -> slot 2 (normal) =="
reset_case
write_env "boot_part 1" "boot_part_ready 3" "auto_recovery yes"
linksys_mx_pre_upgrade image.bin; rc=$?
expect_zero "$rc" "slot 1 pre_upgrade succeeds"
expect_eq "${CI_UBIPART:-}" alt_rootfs "slot 1 targets alt_rootfs"
expect_eq "${CI_KERNPART:-}" alt_kernel "slot 1 targets alt_kernel"
grep -qxF "boot_part 2" "$MOCK_SETENV_CONTENT" && ok "slot 1 writes boot_part 2" || bad "slot 1 writes boot_part 2"
[ "$(grep -cv '^---$' "$MOCK_SETENV_CONTENT")" -eq 1 ] && ok "slot 1 writes only boot_part" || bad "slot 1 unexpected extra env lines: $(cat "$MOCK_SETENV_CONTENT")"
expect_no_temp_left "slot 1 removes temp script"

echo "== slot 2 -> slot 1 (normal) =="
reset_case
write_env "boot_part 2" "boot_part_ready 1" "auto_recovery no"
linksys_mx_pre_upgrade image.bin; rc=$?
expect_zero "$rc" "slot 2 pre_upgrade succeeds"
expect_eq "${CI_UBIPART:-}" rootfs "slot 2 targets rootfs"
expect_eq "${CI_KERNPART:-}" "" "slot 2 keeps default kernel"
for line in "boot_part 1" "boot_part_ready 3" "auto_recovery yes"; do
	grep -qxF "$line" "$MOCK_SETENV_CONTENT" && ok "slot 2 writes: $line" || bad "slot 2 writes: $line"
done
expect_no_temp_left "slot 2 removes temp script"

echo "== preserve current slot 1 =="
reset_case
write_env "boot_part 1" "boot_part_ready 3" "auto_recovery yes"
export UPGRADE_OPT_USE_CURR_PART=1
linksys_mx_pre_upgrade image.bin; rc=$?
expect_zero "$rc" "keep slot 1 succeeds"
expect_eq "${CI_UBIPART:-}" rootfs "keep slot 1 stays rootfs"
expect_eq "${CI_KERNPART:-alt}" alt "keep slot 1 does not switch kernel"
expect_no_setenv "keep slot 1 writes no env when already ready"

echo "== preserve current slot 2 =="
reset_case
write_env "boot_part 2" "boot_part_ready 3" "auto_recovery yes"
export UPGRADE_OPT_USE_CURR_PART=1
linksys_mx_pre_upgrade image.bin; rc=$?
expect_zero "$rc" "keep slot 2 succeeds"
expect_eq "${CI_UBIPART:-}" alt_rootfs "keep slot 2 stays alt_rootfs"
expect_eq "${CI_KERNPART:-}" alt_kernel "keep slot 2 stays alt_kernel"
expect_no_setenv "keep slot 2 writes no env when already ready"

echo "== invalid boot_part values abort without writing =="
for val in 0 3 abc 01 "1 2"; do
	reset_case
	write_env "boot_part $val" "boot_part_ready 3" "auto_recovery yes"
	linksys_mx_pre_upgrade image.bin; rc=$?
	expect_nonzero "$rc" "boot_part='$val' aborts"
	expect_no_setenv "boot_part='$val' does not call fw_setenv"
done

echo "== boot_part read failure aborts =="
reset_case
write_env "boot_part 1" "boot_part_ready 3" "auto_recovery yes"
export MOCK_READ_FAIL_VAR=boot_part
linksys_mx_pre_upgrade image.bin; rc=$?
expect_nonzero "$rc" "boot_part read error aborts"
expect_no_setenv "boot_part read error does not call fw_setenv"
reset_case
write_env "boot_part_ready 3" "auto_recovery yes"
linksys_mx_pre_upgrade image.bin; rc=$?
expect_nonzero "$rc" "missing boot_part aborts"
expect_no_setenv "missing boot_part does not call fw_setenv"

echo "== stale temp file is not reused =="
reset_case
write_env "boot_part 1" "boot_part_ready 3" "auto_recovery yes"
printf 'STALE COMMAND\n' > "$TMPDIR/fw_env_upgrade"
linksys_mx_pre_upgrade image.bin; rc=$?
expect_zero "$rc" "stale temp file case succeeds"
! grep -q "STALE COMMAND" "$MOCK_SETENV_CONTENT" && ok "stale temp content not reused" || bad "stale temp content reused"
expect_no_temp_left "stale temp case removes its own temp script"
rm -f "$TMPDIR/fw_env_upgrade"

echo "== update list creation failure aborts =="
reset_case
write_env "boot_part 1" "boot_part_ready 3" "auto_recovery yes"
mkdir -p "$tmp/badbin"
cat > "$tmp/badbin/mktemp" <<EOF
#!/bin/sh
echo "$tmp/no-such-dir/fw_env_upgrade.bad"
EOF
chmod 0755 "$tmp/badbin/mktemp"
saved_path="$PATH"
PATH="$tmp/badbin:$PATH"
linksys_mx_pre_upgrade image.bin; rc=$?
PATH="$saved_path"
expect_nonzero "$rc" "list creation failure returns nonzero"
expect_no_setenv "list creation failure does not call fw_setenv"

echo "== fw_setenv write failure aborts and cleans up =="
reset_case
write_env "boot_part 1" "boot_part_ready 3" "auto_recovery yes"
export MOCK_WRITE_FAIL=1
linksys_mx_pre_upgrade image.bin; rc=$?
expect_nonzero "$rc" "fw_setenv failure returns nonzero"
expect_no_temp_left "fw_setenv failure removes temp script"

echo "== temp script creation failure aborts =="
reset_case
write_env "boot_part 1" "boot_part_ready 3" "auto_recovery yes"
export TMPDIR="$tmp/does-not-exist"
linksys_mx_pre_upgrade image.bin; rc=$?
expect_nonzero "$rc" "mktemp failure returns nonzero"
expect_no_setenv "mktemp failure does not call fw_setenv"
export TMPDIR="$tmp/envtmp"

echo "== callers stop before remove_oem/nand on pre_upgrade failure =="
for board in linksys,mx4200v1 linksys,mx4300 linksys,mx5300 linksys,mx8500; do
	for mode in readfail invalid writefail; do
		reset_case
		write_env "boot_part 1" "boot_part_ready 3" "auto_recovery yes"
		export MOCK_BOARD="$board"
		case "$mode" in
		readfail) export MOCK_READ_FAIL_VAR=boot_part ;;
		invalid) write_env "boot_part 3" "boot_part_ready 3" "auto_recovery yes" ;;
		writefail) export MOCK_WRITE_FAIL=1 ;;
		esac
		platform_do_upgrade image.bin; rc=$?
		expect_nonzero "$rc" "$board/$mode platform_do_upgrade fails"
		expect_no_calls "$board/$mode does not call remove_oem/nand"
	done
done

echo "== successful caller reaches remove_oem then nand =="
reset_case
write_env "boot_part 1" "boot_part_ready 3" "auto_recovery yes"
export MOCK_BOARD=linksys,mx4200v1
platform_do_upgrade image.bin; rc=$?
expect_zero "$rc" "mx4200v1 success exits 0"
[ "$(tr '\n' ' ' < "$MOCK_CALL_LOG")" = "remove:squashfs nand:image.bin " ] &&
	ok "mx4200v1 calls remove_oem then nand in order" ||
	bad "mx4200v1 call order: $(cat "$MOCK_CALL_LOG")"

echo "== debug events, logger failure/missing, console/kmsg, no env leak =="
reset_case
write_env "boot_part 1" "boot_part_ready 3" "auto_recovery yes" "MOCK_UBOOT_SECRET=do-not-log"
export MOCK_SECRET_ENV="MOCK_SECRET_ENV_DO_NOT_LOG"
linksys_mx_pre_upgrade image.bin; rc=$?
expect_zero "$rc" "debug event pre_upgrade succeeds"
grep -q "evt=UPG_PRE.*slot=1" "$MOCK_LOGGER_LOG" && ok "UPG_PRE logged" || bad "UPG_PRE missing"
grep -q "evt=UPG_ENV.*result=updated" "$MOCK_LOGGER_LOG" && ok "UPG_ENV logged" || bad "UPG_ENV missing"
grep -q "evt=UPG_PRE.*slot=1" "$MX4DBG_DEV_KMSG" && ok "UPG_PRE on kmsg" || bad "UPG_PRE kmsg missing"
grep -q "evt=UPG_PRE.*slot=1" "$MX4DBG_DEV_CONSOLE" && ok "UPG_PRE on console" || bad "UPG_PRE console missing"
! grep -q "MOCK_UBOOT_SECRET\|MOCK_SECRET_ENV" "$MOCK_LOGGER_LOG" "$MX4DBG_DEV_KMSG" "$MX4DBG_DEV_CONSOLE" &&
	ok "no full env/secret leaked" || bad "mock secret leaked in logs"

reset_case
write_env "boot_part 1" "boot_part_ready 3" "auto_recovery yes"
export MOCK_LOGGER_MODE=fail
platform_do_upgrade image.bin; rc=$?
expect_zero "$rc" "logger failure does not change caller exit"
grep -q "evt=UPG_NAND.*part=squashfs" "$MX4DBG_DEV_KMSG" && ok "logger failure falls back to kmsg" || bad "kmsg missing on logger fail"
grep -q "evt=UPG_NAND.*part=squashfs" "$MX4DBG_DEV_CONSOLE" && ok "UPG_NAND on console before handoff" || bad "console handoff missing"

reset_case
write_env "boot_part 3" "boot_part_ready 3" "auto_recovery yes"
FAKE_LOGGER=none logs_missing=1
# remove logger command from PATH for this check by using an empty PATH dir first is not enough;
# temporarily hide the mock logger and rely on kmsg/console fallback.
mv "$tmp/bin/logger" "$tmp/bin/logger.hidden"
platform_do_upgrade image.bin; rc=$?
mv "$tmp/bin/logger.hidden" "$tmp/bin/logger"
expect_nonzero "$rc" "missing logger preserves failure exit"
expect_no_calls "missing logger caller still stops"
grep -q "evt=UPG_FAIL.*stage=boot_part_invalid" "$MX4DBG_DEV_KMSG" && ok "missing logger kmsg diagnostic" || bad "missing logger kmsg missing"
grep -q "evt=UPG_FAIL.*stage=boot_part_invalid" "$MX4DBG_DEV_CONSOLE" && ok "missing logger console diagnostic" || bad "missing logger console missing"

if (( failures > 0 )); then
	echo "UPGRADE MOCK FAILED: $failures failure(s)" >&2
	exit 1
fi
echo "UPGRADE MOCK OK: slots, preserve-slot, invalid/read/write/mktemp errors, stale file, caller stop, debug logger fallback"
