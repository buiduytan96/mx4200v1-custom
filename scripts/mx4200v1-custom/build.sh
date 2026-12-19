#!/usr/bin/env bash
# Build and verify the single MX4200v1 custom sysupgrade.
# Deterministic inputs: pinned source base + pinned feeds + fixed SOURCE_DATE_EPOCH.
# Note: OpenWrt generates a new APK signing key per build unless one is supplied;
# no key or secret is embedded here, so byte-identical rebuilds are not claimed.
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../.." && pwd)
cd "$ROOT"
export TZ=UTC LC_ALL=C
export LC_ALL=C
export KBUILD_BUILD_USER=mx4200v1-custom
export KBUILD_BUILD_HOST=custom-build
export SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-1797642806}"
# Bound every mirror attempt so a slow source falls through to the next mirror.
# OpenWrt still verifies each downloaded file against its Makefile hash.
export CURL_OPTIONS="${CURL_OPTIONS:---silent --show-error --connect-timeout 10 --max-time 1200 --speed-limit 131072 --speed-time 15 --retry 1 --retry-delay 1}"
export WGET_OPTIONS="${WGET_OPTIONS:---timeout=30 --tries=2 --read-timeout=30}"

# WSL: the Windows host IPv6 route reaches mirrors far faster than WSL IPv4.
# Use it only when present; hashes are still checked by scripts/download.pl.
CURL_TOOLS=""
if [[ -x /mnt/c/Windows/System32/curl.exe ]]; then
	CURL_TOOLS="$ROOT/tmp/mx4200v1-curl"
	mkdir -p "$CURL_TOOLS"
	cp scripts/mx4200v1-custom/curl-wsl.sh "$CURL_TOOLS/curl"
	chmod 0755 "$CURL_TOOLS/curl"
fi

# OpenWrt rules.mk splits PATH on whitespace, so drop relative or spaced WSL
# Windows PATH entries (for example "/mnt/c/Program Files/...") before make.
SAFE_PATH=""
while IFS= read -r entry; do
	case "$entry" in
	/*) case "$entry" in
		*" "*) ;;
		*) SAFE_PATH="${SAFE_PATH:+$SAFE_PATH:}$entry" ;;
		esac ;;
	esac
done < <(printf '%s\n' "$PATH" | tr ':' '\n')
export PATH="${CURL_TOOLS:+$CURL_TOOLS:}${SAFE_PATH:-/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin}"

LOG="$ROOT/build.log"
: > "$LOG"
exec > >(tee -a "$LOG") 2>&1

bash scripts/mx4200v1-custom/prepare.sh

echo "Starting build: SOURCE_DATE_EPOCH=$SOURCE_DATE_EPOCH jobs=$(nproc)"
make -j"$(nproc)"

OUT=$(dirname "$(find bin/targets/qualcommax/ipq807x -maxdepth 2 -name sha256sums -print -quit)")
[[ -n "$OUT" && -d "$OUT" ]] || { echo "target output directory not found" >&2; exit 1; }
bash scripts/mx4200v1-custom/verify-artifacts.sh "$OUT" dist-debug
