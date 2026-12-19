#!/bin/sh
# Download helper for WSL builds: use the Windows host's IPv6 route through
# curl.exe (much faster here), falling back to the native curl elsewhere.
# Download verification is unchanged: OpenWrt checks every file hash itself.
win=/mnt/c/Windows/System32/curl.exe
if [ -x "$win" ] && [ "${MX4200_DISABLE_WIN_CURL:-0}" != 1 ]; then
	"$win" -6 "$@"
	rc=$?
	if [ "$rc" -eq 6 ] || [ "$rc" -eq 7 ]; then
		"$win" "$@"
		rc=$?
	fi
	exit "$rc"
fi
exec curl "$@"
