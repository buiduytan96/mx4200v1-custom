#!/usr/bin/env bash
# Verify the single built MX4200v1 sysupgrade and stage evidence in dist/.
# Usage: verify-artifacts.sh <target-output-dir> [dist-dir]
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../.." && pwd)
OUT="${1:?target output directory required}"
DIST="${2:-dist}"
[[ "$DIST" = /* ]] || DIST="$ROOT/$DIST"
FWTOOL="${FWTOOL:-$ROOT/staging_dir/host/bin/fwtool}"
UNSQUASHFS="${UNSQUASHFS:-$ROOT/staging_dir/host/bin/unsquashfs4}"

KERNEL_LIMIT=6291456
REF_KERNEL_SIZE=6149008
EXPECTED_IMAGE=openwrt-mx4200v1-custom-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin

fail() { echo "VERIFY FAILED: $*" >&2; exit 1; }

[[ -d "$OUT" ]] || fail "output directory missing: $OUT"
[[ -x "$FWTOOL" ]] || fail "host fwtool missing: $FWTOOL"
[[ -x "$UNSQUASHFS" ]] || fail "host unsquashfs4 missing: $UNSQUASHFS"
[[ -f "$ROOT/scripts/mx4200v1-custom/verify-rootfs.py" ]] || fail "verify-rootfs.py missing"

rm -rf "$DIST"
mkdir -p "$DIST"
exec > >(tee "$DIST/verify-artifacts.log") 2>&1

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

mapfile -t images < <(find "$OUT" -maxdepth 1 -type f -name '*-squashfs-sysupgrade.bin' | sort)
(( ${#images[@]} == 1 )) || fail "expected exactly 1 sysupgrade image, found ${#images[@]}"
IMG="${images[0]}"
IMG_NAME=$(basename "$IMG")
[[ "$IMG_NAME" == "$EXPECTED_IMAGE" ]] || fail "unexpected image name: $IMG_NAME"
echo "image name OK: $IMG_NAME"

# Checksum against OpenWrt's own sha256sums and copy assets.
[[ -f "$OUT/sha256sums" ]] || fail "sha256sums missing in $OUT"
expected_sha=$(awk -v n="$IMG_NAME" '$2 == n || $2 == "*" n { print $1; exit }' "$OUT/sha256sums")
[[ "$expected_sha" =~ ^[0-9a-f]{64}$ ]] || fail "no sha256sums entry for $IMG_NAME"
actual_sha=$(sha256sum "$IMG" | awk '{print $1}')
[[ "$actual_sha" == "$expected_sha" ]] || fail "sha256 mismatch: $actual_sha != $expected_sha"
echo "sha256 OK: $actual_sha"

cp -f "$IMG" "$DIST/$IMG_NAME"
for f in config.buildinfo profiles.json sha256sums; do
	[[ -f "$OUT/$f" ]] || fail "missing build output: $f"
	cp -f "$OUT/$f" "$DIST/$f"
done
shopt -s nullglob
manifests=("$OUT"/*.manifest)
(( ${#manifests[@]} > 0 )) || fail "no package manifest in $OUT"
cp -f "${manifests[@]}" "$DIST/"

# FIT kernel: extract from sysupgrade tar, check magic and 6 MiB limit.
tar -xf "$DIST/$IMG_NAME" -C "$tmp"
KDIR="$tmp/sysupgrade-linksys_mx4200v1"
[[ -f "$KDIR/kernel" && -f "$KDIR/root" && -f "$KDIR/CONTROL" ]] ||
	fail "unexpected sysupgrade tar layout"
ksize=$(stat -c %s "$KDIR/kernel")
kmagic=$(od -An -tx1 -N4 "$KDIR/kernel" | tr -d ' \n')
[[ "$kmagic" == "d00dfeed" ]] || fail "kernel is not a FIT image (magic $kmagic)"
(( ksize <= KERNEL_LIMIT )) || fail "FIT kernel $ksize bytes exceeds $KERNEL_LIMIT"
headroom=$((KERNEL_LIMIT - ksize))
delta_ref=$((ksize - REF_KERNEL_SIZE))
echo "FIT kernel OK: $ksize bytes; limit $KERNEL_LIMIT; headroom $headroom; reference $REF_KERNEL_SIZE; delta $delta_ref"

# Sysupgrade metadata trailer.
"$FWTOOL" -q -i "$tmp/meta.json" "$DIST/$IMG_NAME" || fail "fwtool found no metadata trailer"
python3 - "$tmp/meta.json" > "$DIST/sysupgrade-metadata.json" <<'PY'
import json
import sys

raw = open(sys.argv[1], encoding="utf-8").read()
data = json.loads(raw[raw.index("{"):])
checks = {
    "metadata_version": "1.1",
    "compat_version": "1.0",
    "supported_devices": ["linksys,mx4200v1"],
}
for key, want in checks.items():
    if data.get(key) != want:
        raise SystemExit(f"metadata {key}: {data.get(key)!r} != {want!r}")
ver = data.get("version", {})
expected = {
    "dist": "OpenWrt-MX4200v1-Custom",
    "version": "custom-1.0",
    "target": "qualcommax/ipq807x",
    "board": "linksys_mx4200v1",
}
for key, want in expected.items():
    if ver.get(key) != want:
        raise SystemExit(f"metadata version.{key}: {ver.get(key)!r} != {want!r}")
if not ver.get("revision"):
    raise SystemExit("metadata version.revision is empty")
print(json.dumps(data, indent=2, sort_keys=True))
PY
echo "sysupgrade metadata OK: compatible linksys,mx4200v1, custom label"

# Buildinfo must match the verified group/config.
for line in \
	'CONFIG_TARGET_DEVICE_qualcommax_ipq807x_DEVICE_linksys_mx4200v1=y' \
	'CONFIG_KERNEL_CC_STACKPROTECTOR_REGULAR=y' \
	'# CONFIG_KERNEL_CC_STACKPROTECTOR_STRONG is not set' \
	'# CONFIG_KERNEL_RUST is not set' \
	'CONFIG_PACKAGE_kmod-nss-wifi-drv=y' \
	'CONFIG_ATH11K_NSS_WIFI=y' \
	'CONFIG_PACKAGE_qca-ppe-qos=y' \
	'CONFIG_PACKAGE_sqm-scripts=y' \
	'CONFIG_PACKAGE_adblock-fast=y' \
	'CONFIG_PACKAGE_pbr=y' \
	'CONFIG_PACKAGE_luci-ssl-openssl=y' \
	'CONFIG_VERSION_DIST="OpenWrt-MX4200v1-Custom"' \
	'CONFIG_VERSION_NUMBER="custom-1.0"'; do
	grep -qxF "$line" "$DIST/config.buildinfo" || fail "config.buildinfo missing: $line"
done
echo "config.buildinfo OK"

# Rootfs contents: installed services, firmware, defaults and no baked password.
rm -rf "$tmp/rootfs"
"$UNSQUASHFS" -no-progress -d "$tmp/rootfs" "$KDIR/root" >"$tmp/unsquashfs.log" 2>&1 ||
	{ cat "$tmp/unsquashfs.log" >&2; fail "unsquashfs failed"; }
python3 "$ROOT/scripts/mx4200v1-custom/verify-rootfs.py" "$tmp/rootfs"

[[ -f "$ROOT/build.log" ]] && cp -f "$ROOT/build.log" "$DIST/build.log"

(
	cd "$DIST"
	sha256sum "$IMG_NAME" config.buildinfo sysupgrade-metadata.json >SHA256SUMS
	sha256sum -c SHA256SUMS >/dev/null
)
image_size=$(stat -c %s "$DIST/$IMG_NAME")
echo "IMAGE_PATH: $DIST/$IMG_NAME"
echo "IMAGE_SIZE_BYTES: $image_size"
echo "IMAGE_SHA256: $actual_sha"
echo "DIST_SHA256SUMS:"
cat "$DIST/SHA256SUMS"
echo "VERIFY OK"
