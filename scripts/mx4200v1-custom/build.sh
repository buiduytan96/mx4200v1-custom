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

LOG="$ROOT/build.log"
: > "$LOG"
exec > >(tee -a "$LOG") 2>&1

bash scripts/mx4200v1-custom/prepare.sh

echo "Starting build: SOURCE_DATE_EPOCH=$SOURCE_DATE_EPOCH jobs=$(nproc)"
make -j"$(nproc)"

OUT=$(dirname "$(find bin/targets/qualcommax/ipq807x -maxdepth 2 -name sha256sums -print -quit)")
[[ -n "$OUT" && -d "$OUT" ]] || { echo "target output directory not found" >&2; exit 1; }
bash scripts/mx4200v1-custom/verify-artifacts.sh "$OUT" dist
