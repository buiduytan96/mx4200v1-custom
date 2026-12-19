# shellcheck shell=sh
# MX4DBG debug logger for the debug-only MX4200v1 image.
# All failures are ignored: logging never changes boot/upgrade/rollback status.
MX4DBG_PROC="${MX4DBG_PROC:-/proc}"
MX4DBG_SYS="${MX4DBG_SYS:-/sys}"
MX4DBG_DEV_LOG="${MX4DBG_DEV_LOG:-/dev/log}"
MX4DBG_DEV_KMSG="${MX4DBG_DEV_KMSG:-/dev/kmsg}"
MX4DBG_DEV_CONSOLE="${MX4DBG_DEV_CONSOLE:-/dev/console}"

mx4dbg() {
	_mx_evt="${1:-UNKNOWN}"
	shift 2>/dev/null || true
	_mx_up="unknown"
	if [ -r "$MX4DBG_PROC/uptime" ]; then
		read -r _mx_up _ < "$MX4DBG_PROC/uptime" 2>/dev/null || true
	fi
	[ -n "$_mx_up" ] || _mx_up="unknown"
	_mx_line="MX4DBG t=$_mx_up evt=$_mx_evt $*"
	# Bound one line; total volume is bounded by the finite event set and logd RAM ring.
	_mx_trim=$(printf '%s' "$_mx_line" | cut -c1-480 2>/dev/null) && _mx_line="$_mx_trim"
	if [ -S "$MX4DBG_DEV_LOG" ] && command -v logger >/dev/null 2>&1; then
		if ! logger -t MX4DBG "$_mx_line" 2>/dev/null; then
			if [ -w "$MX4DBG_DEV_KMSG" ]; then
				printf '%s\n' "$_mx_line" >> "$MX4DBG_DEV_KMSG" 2>/dev/null || true
			fi
		fi
	elif [ -w "$MX4DBG_DEV_KMSG" ]; then
		printf '%s\n' "$_mx_line" >> "$MX4DBG_DEV_KMSG" 2>/dev/null || true
	fi
	return 0
}

mx4dbg_console() {
	_mx_evt="${1:-UNKNOWN}"
	shift 2>/dev/null || true
	_mx_up="unknown"
	if [ -r "$MX4DBG_PROC/uptime" ]; then
		read -r _mx_up _ < "$MX4DBG_PROC/uptime" 2>/dev/null || true
	fi
	[ -n "$_mx_up" ] || _mx_up="unknown"
	_mx_line="MX4DBG t=$_mx_up evt=$_mx_evt $*"
	if [ -w "$MX4DBG_DEV_CONSOLE" ]; then
		printf '%s\n' "$_mx_line" > "$MX4DBG_DEV_CONSOLE" 2>/dev/null || true
	fi
	return 0
}
