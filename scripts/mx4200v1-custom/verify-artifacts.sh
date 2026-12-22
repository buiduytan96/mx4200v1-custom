#!/usr/bin/env bash
# Verify the single built MX4200v1 sysupgrade and stage evidence in dist/.
# All checks run in a staging directory; dist/ is replaced only after every
# check passes, so a failed run keeps the last good dist/ untouched.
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
EXPECTED_IMAGE=openwrt-mx4200v1-debug-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin

fail() { echo "VERIFY FAILED: $*" >&2; exit 1; }

[[ -d "$OUT" ]] || fail "output directory missing: $OUT"
[[ -x "$FWTOOL" ]] || fail "host fwtool missing: $FWTOOL"
[[ -x "$UNSQUASHFS" ]] || fail "host unsquashfs4 missing: $UNSQUASHFS"
[[ -f "$ROOT/scripts/mx4200v1-custom/verify-rootfs.py" ]] || fail "verify-rootfs.py missing"
[[ -f "$ROOT/.config" ]] || fail "full .config missing: $ROOT/.config"

mkdir -p "$(dirname "$DIST")"
STAGE=$(mktemp -d "$(dirname "$DIST")/.$(basename "$DIST").new.XXXXXX")
tmp=$(mktemp -d)
cleanup() {
	local rc=$?
	if [[ -n "${tmp:-}" && -d "$tmp" ]]; then rm -rf "$tmp"; fi
	if [[ -n "${STAGE:-}" && -d "$STAGE" ]]; then
		if (( rc != 0 )) && [[ -f "$STAGE/verify-artifacts.log" ]]; then
			cp -f "$STAGE/verify-artifacts.log" "$DIST.failed.log" 2>/dev/null || true
		fi
		rm -rf "$STAGE"
	fi
}
trap cleanup EXIT
exec > >(tee "$STAGE/verify-artifacts.log") 2>&1

mapfile -t images < <(find "$OUT" -maxdepth 1 -type f -name '*-squashfs-sysupgrade.bin' | sort)
(( ${#images[@]} == 1 )) || fail "expected exactly 1 sysupgrade image, found ${#images[@]}"
IMG="${images[0]}"
IMG_NAME=$(basename "$IMG")
[[ "$IMG_NAME" == "$EXPECTED_IMAGE" ]] || fail "unexpected image name: $IMG_NAME"
echo "image name OK: $IMG_NAME"

# Checksum against OpenWrt's own sha256sums and stage assets.
[[ -f "$OUT/sha256sums" ]] || fail "sha256sums missing in $OUT"
expected_sha=$(awk -v n="$IMG_NAME" '$2 == n || $2 == "*" n { print $1; exit }' "$OUT/sha256sums")
[[ "$expected_sha" =~ ^[0-9a-f]{64}$ ]] || fail "no sha256sums entry for $IMG_NAME"
actual_sha=$(sha256sum "$IMG" | awk '{print $1}')
[[ "$actual_sha" == "$expected_sha" ]] || fail "sha256 mismatch: $actual_sha != $expected_sha"
echo "sha256 OK: $actual_sha"

cp -f "$IMG" "$STAGE/$IMG_NAME"
for f in config.buildinfo profiles.json sha256sums; do
	[[ -f "$OUT/$f" ]] || fail "missing build output: $f"
	cp -f "$OUT/$f" "$STAGE/$f"
done
shopt -s nullglob
manifests=("$OUT"/*.manifest)
(( ${#manifests[@]} > 0 )) || fail "no package manifest in $OUT"
cp -f "${manifests[@]}" "$STAGE/"
MANIFEST="${manifests[0]}"

# FIT kernel: extract from sysupgrade tar, check magic and 6 MiB limit.
tar -xf "$STAGE/$IMG_NAME" -C "$tmp"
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
"$FWTOOL" -q -i "$tmp/meta.json" "$STAGE/$IMG_NAME" || fail "fwtool found no metadata trailer"
python3 - "$tmp/meta.json" "$tmp/revision" > "$STAGE/sysupgrade-metadata.json" <<'PY'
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
    "dist": "OpenWrt-MX4200v1-Debug",
    "version": "debug-1.0",
    "target": "qualcommax/ipq807x",
    "board": "linksys_mx4200v1",
}
for key, want in expected.items():
    if ver.get(key) != want:
        raise SystemExit(f"metadata version.{key}: {ver.get(key)!r} != {want!r}")
if not ver.get("revision"):
    raise SystemExit("metadata version.revision is empty")
with open(sys.argv[2], "w", encoding="utf-8") as fh:
    fh.write(ver["revision"])
print(json.dumps(data, indent=2, sort_keys=True))
PY
metadata_revision=$(cat "$tmp/revision")
echo "sysupgrade metadata OK: compatible linksys,mx4200v1, custom label, revision $metadata_revision"

# Symbol checks belong against the full resolved .config; config.buildinfo is a
# diffconfig and is kept as build evidence, not as the symbol source of truth.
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
	'CONFIG_VERSION_DIST="OpenWrt-MX4200v1-Debug"' \
	'CONFIG_VERSION_NUMBER="debug-1.0"'; do
	grep -qxF "$line" "$ROOT/.config" || fail "full .config missing: $line"
done
[[ -s "$STAGE/config.buildinfo" ]] || fail "config.buildinfo is empty"
echo "full .config symbols OK; config.buildinfo kept as evidence"

# The target output manifest is kept as evidence; required packages are
# checked against the real apk database inside the extracted rootfs below
# (OpenWrt's bin manifest omits per-device extra packages such as zram-swap).
[[ -s "$MANIFEST" ]] || fail "package manifest is empty"
echo "manifest present (checked as evidence); rootfs apk database will be checked"

# Rootfs contents: installed services, firmware, defaults and no baked password.
rm -rf "$tmp/rootfs"
"$UNSQUASHFS" -no-progress -ignore-errors -no-exit-code -d "$tmp/rootfs" "$KDIR/root" >"$tmp/unsquashfs.log" 2>&1 ||
	{ cat "$tmp/unsquashfs.log" >&2; fail "unsquashfs failed"; }
sh -n "$tmp/rootfs/lib/upgrade/keep-apk-conffiles.sh" || fail "keep-apk-conffiles.sh syntax invalid"
sh -n "$tmp/rootfs/lib/mx4dbg.sh" || fail "mx4dbg.sh syntax invalid"
sh -n "$tmp/rootfs/usr/sbin/mx4dbg-snapshot" || fail "mx4dbg-snapshot syntax invalid"
sh -n "$tmp/rootfs/etc/init.d/mx4dbg" || fail "mx4dbg init service syntax invalid"

# Debug markers must exist in the compiled kernel/modules, not only sources.
VMLINUX=$(find "$ROOT/build_dir" -path '*/linux-qualcommax_ipq807x/linux-*/vmlinux' -type f -print -quit)
[[ -f "$VMLINUX" ]] || fail "compiled vmlinux not found for marker check"
mapfile -t KO_FILES < <(find "$tmp/rootfs/lib/modules" -type f -name '*.ko' | sort)
(( ${#KO_FILES[@]} > 0 )) || fail "no compiled kernel modules in rootfs"
require_marker() {
	local marker="$1"; shift
	grep -a -q -F "$marker" "$@" 2>/dev/null ||
		fail "compiled marker missing: $marker"
	echo "compiled marker OK: $marker"
}
require_marker_file() {
	local basis="$1" marker="$2" file
	file=$(find "$tmp/rootfs/lib/modules" -type f -name "$basis" -print -quit)
	[[ -n "$file" && -f "$file" ]] || fail "compiled module missing: $basis"
	grep -a -q -F "$marker" "$file" 2>/dev/null ||
		fail "compiled marker '$marker' missing in module $basis"
	echo "module marker OK: $basis ($marker)"
}
for marker in "MX4DBG evt=EDMA_" "MX4DBG evt=PPE_" "MX4DBG evt=NAND_" \
	"MX4DBG evt=WCSS_" "MX4DBG evt=CPUFREQ_" "MX4DBG evt=CPR4_" \
	"MX4DBG evt=WDT_" "MX4DBG evt=TSENS_" "MX4DBG evt=ZRAM_" \
	"MX4DBG evt=I2C_QUP_" "MX4DBG evt=LED_PCA963X_" \
	"MX4DBG evt=USB_" "MX4DBG evt=NSS_" "MX4DBG evt=ATH11K_"; do
	require_marker "$marker" "$VMLINUX" "${KO_FILES[@]}"
done
for marker in "MX4DBG evt=EDMA_" "MX4DBG evt=PPE_" "MX4DBG evt=NAND_" "MX4DBG evt=WCSS_"; do
	require_marker "$marker" "$VMLINUX"
done
require_marker_file nss-wifi-drv.ko "MX4DBG evt=NSS_"
require_marker_file nss-wifi-drv.ko "MX4DBG evt=NSS_DIAG"
require_marker_file nss-wifi-drv.ko "snapshot_valid"
require_marker_file nss-wifi-drv.ko "refill_full_ring_sos"
require_marker_file nss-wifi-drv.ko "csum_obs_version"
require_marker_file nss-wifi-drv.ko "flags_l4_set"
require_marker_file nss-wifi-drv.ko "MX4DBG evt=NSS_CSUM_OBS result=ok file=n2h_csum"
require_marker_file nss-wifi-drv.ko "csum_check_version"
require_marker_file nss-wifi-drv.ko "clear_sw_good_v4"
require_marker_file nss-wifi-drv.ko "verdict"
require_marker_file nss-wifi-drv.ko "MX4DBG evt=NSS_CSUM_CHECK result=ok file=n2h_csum_check"
nss_csum_check_marker="MX4DBG evt=NSS_CSUM_CHECK result=ok file=n2h_csum_check"
require_marker_file nss-wifi-drv.ko "$nss_csum_check_marker version=2 sample_divisor=128"
require_marker_file ath11k.ko "MX4DBG evt=ATH11K_"
require_marker_file dwc3.ko "MX4DBG evt=USB_"
require_marker_file xhci-hcd.ko "MX4DBG evt=USB_"
require_marker_file usb-storage.ko "MX4DBG evt=USB_"
require_marker_file uas.ko "MX4DBG evt=USB_"
# 0992 boot diagnostics: QMP USB PHY is built-in (=y) on MX4200v1;
# the xHCI hub marker lives in the xhci-hcd module.
require_marker "MX4DBG evt=USB_QMP_POWER result=ok pcs=0x%08x" "$VMLINUX"
require_marker_file xhci-hcd.ko "MX4DBG evt=USB_XHCI_BOOT_PORTSC bus=%u port=%u %s 0x%08x"

# Optional 2 KiB skb-head cache: compile-time opt-in, runtime default off.
SKB_CACHE_TRIAL="${MX4200V1_SKB_CACHE_TRIAL:-0}"
case "$SKB_CACHE_TRIAL" in
	0|1) ;;
	*) fail "MX4200V1_SKB_CACHE_TRIAL must be 0 or 1" ;;
esac
if [[ "$SKB_CACHE_TRIAL" == 1 && "${MX4200V1_SKB_CACHE:-0}" != 1 ]]; then
	fail "MX4200V1_SKB_CACHE_TRIAL=1 requires MX4200V1_SKB_CACHE=1"
fi
NSS_KO=$(find "$tmp/rootfs/lib/modules" -name nss-wifi-drv.ko -print -quit)
[[ -n "$NSS_KO" ]] || fail "nss-wifi-drv.ko missing for skb cache check"
if [[ "${MX4200V1_SKB_CACHE:-0}" == "1" ]]; then
	SYMVERS="${VMLINUX%/*}/Module.symvers"
	[[ -f "$SYMVERS" ]] || fail "Module.symvers missing next to VMLINUX: $SYMVERS"
	awk -F '\t' '$2 == "alloc_skb_dma_2k" { found = 1 } END { exit found ? 0 : 1 }' "$SYMVERS" ||
		fail "opt-in kernel helper export missing in $SYMVERS"
	require_marker_file nss-wifi-drv.ko "skb_cache_2k"
	grep -a -q -F 'alloc_skb_dma_2k' "$NSS_KO" ||
		fail "opt-in module does not reference kernel helper"
	echo "opt-in skb cache OK: kernel export next to VMLINUX and module switch present (stripped-safe)"
else
	if grep -a -q -F 'skb_cache_2k' "$NSS_KO"; then
		fail "default build nss-wifi-drv.ko contains skb_cache_2k; rebuild without MX4200V1_SKB_CACHE=1"
	fi
fi

if [[ "$SKB_CACHE_TRIAL" == 1 ]]; then
	[[ -f "$ROOT/files/etc/init.d/nss-wifi" ]] ||
		fail "trial overlay init missing in files/"
	[[ -f "$tmp/rootfs/usr/share/nss-wifi/cache-trial" ]] ||
		fail "trial image marker missing in rootfs"
	grep -q 'Image-local NSS 2K skb cache trial marker' "$tmp/rootfs/usr/share/nss-wifi/cache-trial" ||
		fail "trial image marker content unexpected"
	cmp -s "$tmp/rootfs/etc/init.d/nss-wifi" "$ROOT/files/etc/init.d/nss-wifi" ||
		fail "rootfs nss-wifi.init does not match generated trial overlay"
	! cmp -s "$tmp/rootfs/etc/init.d/nss-wifi" "$ROOT/package/kernel/nss-wifi-drv/files/nss-wifi.init" ||
		fail "trial image shipped baseline nss-wifi.init"
	grep -q 'cache_trial' "$tmp/rootfs/etc/init.d/nss-wifi" ||
		fail "trial image init lacks cache_trial hook"
	echo "image-local skb cache trial overlay/marker OK"
else
	[[ ! -e "$tmp/rootfs/usr/share/nss-wifi/cache-trial" ]] ||
		fail "default build must not contain trial marker"
	cmp -s "$tmp/rootfs/etc/init.d/nss-wifi" "$ROOT/package/kernel/nss-wifi-drv/files/nss-wifi.init" ||
		fail "rootfs nss-wifi.init does not match packaged source"
fi
cmp -s "$tmp/rootfs/etc/config/nss-wifi" "$ROOT/package/kernel/nss-wifi-drv/files/nss-wifi.config" ||
	fail "rootfs /etc/config/nss-wifi differs from packaged default (must not persist trial opt-in)"
cmp -s "$tmp/rootfs/lib/upgrade/platform.sh" "$ROOT/target/linux/qualcommax/ipq807x/base-files/lib/upgrade/platform.sh" ||
	fail "rootfs platform.sh does not match packaged source"
[[ ! -e "$ROOT/custom-rootfs/etc/rc.local" ]] ||
	fail "debug overlay must not ship etc/rc.local"
cmp -s "$tmp/rootfs/etc/init.d/mx4dbg" "$ROOT/custom-rootfs/etc/init.d/mx4dbg" ||
	fail "rootfs mx4dbg init service does not match overlay source"
cmp -s "$tmp/rootfs/etc/init.d/usb-vbus-reset" "$ROOT/custom-rootfs/etc/init.d/usb-vbus-reset" ||
	fail "rootfs usb-vbus-reset init service does not match overlay source"
[[ "$(readlink "$tmp/rootfs/etc/rc.d/S12usb-vbus-reset")" = "../init.d/usb-vbus-reset" ]] ||
	fail "rootfs S12usb-vbus-reset symlink missing or wrong"
for rel in \
	lib/mx4200v1-openwifi.sh \
	lib/preinit/81_mx4200v1_openwifi \
	etc/uci-defaults/98-mx4200v1-openwifi \
	etc/init.d/mx4200v1-openwifi \
	etc/hotplug.d/ieee80211/90-mx4200v1-openwifi; do
	cmp -s "$tmp/rootfs/$rel" "$ROOT/custom-rootfs/$rel" ||
		fail "rootfs $rel does not match overlay source"
done
python3 "$ROOT/scripts/mx4200v1-custom/verify-rootfs.py" "$tmp/rootfs" "$metadata_revision"

# Offline tests for overlay/verifier consistency, UCI comments, upgrade and nss-wifi.
bash "$ROOT/scripts/mx4200v1-custom/verify-defaults.sh"
bash "$ROOT/scripts/mx4200v1-custom/verify-mocks.sh"

[[ -f "$ROOT/build.log" ]] && cp -f "$ROOT/build.log" "$STAGE/build.log"

(
	cd "$STAGE"
	sha256sum "$IMG_NAME" config.buildinfo sysupgrade-metadata.json >SHA256SUMS
	sha256sum -c SHA256SUMS >/dev/null
)
image_size=$(stat -c %s "$STAGE/$IMG_NAME")

# Publish only after every check passed; keep the old dist on any failure.
if [[ -e "$DIST" ]]; then
	old="${DIST}.old.$$"
	rm -rf "$old"
	mv "$DIST" "$old" || fail "cannot move old dist aside"
	if ! mv "$STAGE" "$DIST"; then
		mv "$old" "$DIST" || true
		fail "cannot publish new dist"
	fi
	rm -rf "$old"
else
	mv "$STAGE" "$DIST" || fail "cannot publish new dist"
fi
STAGE=""

{
	echo "IMAGE_PATH: $DIST/$IMG_NAME"
	echo "IMAGE_SIZE_BYTES: $image_size"
	echo "IMAGE_SHA256: $actual_sha"
	echo "DIST_SHA256SUMS:"
	cat "$DIST/SHA256SUMS"
	echo "VERIFY OK"
} | tee -a "$DIST/verify-artifacts.log"
