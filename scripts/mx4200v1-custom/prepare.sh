#!/usr/bin/env bash
# Prepare an OpenWrt build tree for the MX4200v1 custom image:
# pinned feeds, seed config + defconfig + symbol verification, rootfs overlay.
# No root, no host package installs, no secrets.
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../.." && pwd)
cd "$ROOT"
export TZ=UTC LC_ALL=C

BASE_COMMIT=eae922e512a38f052f4a1cacdefc2f812c72fc4f
SEED=configs/mx4200v1-custom.config
OVERLAY=custom-rootfs
VERIFY="$ROOT/scripts/mx4200v1-custom/verify-config.sh"
SKB_CACHE_2K="${MX4200V1_SKB_CACHE:-0}"
SKB_CACHE_TRIAL="${MX4200V1_SKB_CACHE_TRIAL:-0}"
USB_EARLY="${MX4200V1_USB_EARLY:-0}"
case "$SKB_CACHE_2K" in
	0|1) ;;
	*) echo "MX4200V1_SKB_CACHE must be 0 or 1" >&2; exit 1 ;;
esac
case "$SKB_CACHE_TRIAL" in
	0|1) ;;
	*) echo "MX4200V1_SKB_CACHE_TRIAL must be 0 or 1" >&2; exit 1 ;;
esac
case "$USB_EARLY" in
	0|1) ;;
	*) echo "MX4200V1_USB_EARLY must be 0 or 1" >&2; exit 1 ;;
esac
if [[ "$SKB_CACHE_TRIAL" == 1 && "$SKB_CACHE_2K" != 1 ]]; then
	echo "MX4200V1_SKB_CACHE_TRIAL=1 requires MX4200V1_SKB_CACHE=1" >&2
	exit 1
fi
if [[ "$SKB_CACHE_2K" == 1 ]]; then
	[[ -f target/linux/qualcommax/patches-7.3/0999-net-core-skbuff-add-dma-2k-head-cache.patch ]] || {
		echo "opt-in skb cache kernel patch missing" >&2; exit 1; }
	grep -q 'ifdef NSS_SKB_CACHE_2K' target/linux/qualcommax/patches-7.3/0999-net-core-skbuff-add-dma-2k-head-cache.patch || {
		echo "opt-in skb cache kernel guard missing" >&2; exit 1; }
	grep -q 'NSS_SKB_CACHE_2K' package/kernel/nss-wifi-drv/src/nss_ring.c || {
		echo "opt-in skb cache module guard missing" >&2; exit 1; }
fi

gawk --version 2>/dev/null | grep GNU >/dev/null || { echo "GNU awk (gawk) is required" >&2; exit 1; }
wget --version 2>/dev/null | grep GNU >/dev/null || { echo "GNU wget is required" >&2; exit 1; }
git merge-base --is-ancestor "$BASE_COMMIT" HEAD || {
	echo "HEAD does not descend from pinned upstream base $BASE_COMMIT" >&2
	exit 1
}

cp feeds.conf.default feeds.conf
./scripts/feeds update -a

# Every feed must be pinned by ^commit and checked out at exactly that commit.
while read -r kind name url; do
	[[ "$kind" == "src-git" ]] || continue
	pin="${url#*^}"
	if [[ "$pin" == "$url" || ! "$pin" =~ ^[0-9a-f]{40}$ ]]; then
		echo "feed $name is not pinned to a 40-hex commit: $url" >&2
		exit 1
	fi
	got=$(git -C "feeds/$name" rev-parse HEAD)
	if [[ "$got" != "$pin" ]]; then
		echo "feed $name drift: HEAD $got != pinned $pin" >&2
		exit 1
	fi
done < <(grep -E '^src-git[[:space:]]' feeds.conf.default)

./scripts/feeds install -a

cp "$SEED" .config
if [[ "$SKB_CACHE_2K" == 1 ]]; then
	printf 'CONFIG_KERNEL_CFLAGS="-DNSS_SKB_CACHE_2K=1"\n' >> .config
fi
make defconfig
bash "$VERIFY" "$SEED" .config
if [[ "$SKB_CACHE_2K" == 1 ]]; then
	grep -qxF 'CONFIG_KERNEL_CFLAGS="-DNSS_SKB_CACHE_2K=1"' .config || {
		echo "opt-in skb cache build flag missing from resolved config" >&2; exit 1; }
else
	if grep -q '^CONFIG_KERNEL_CFLAGS=.*NSS_SKB_CACHE_2K' .config; then
		echo "default build unexpectedly enables skb cache" >&2; exit 1
	fi
fi

# Copy only the overlay files; keep anything else already present in files/.
mkdir -p files
cp -a "$OVERLAY/." files/
# An incremental tree may still hold the exact legacy hook file written by an
# older prepare after the overlay stopped shipping rc.local. Remove only that
# byte-identical debug file; a customized rc.local is never touched.
LEGACY_RCLOCAL='# MX4DBG debug hook (debug branch only; remove this file to restore stock rc.local).
# Keep the stock rc.local behavior: run once at the end of init, never fail boot.
[ -x /usr/sbin/mx4dbg-snapshot ] && /usr/sbin/mx4dbg-snapshot boot >/dev/null 2>&1 || true
exit 0'
if [[ -f files/etc/rc.local ]] &&
   cmp -s files/etc/rc.local <(printf '%s\n' "$LEGACY_RCLOCAL"); then
	rm -f files/etc/rc.local
fi
bash scripts/mx4200v1-custom/trial/install.sh "$ROOT" "$ROOT/files" "$SKB_CACHE_TRIAL"
bash scripts/mx4200v1-custom/trial/usb-early.sh "$ROOT" "$ROOT/files" "$USB_EARLY"
chmod 0755 files/etc/uci-defaults/99-mx4200v1-custom
chmod 0755 files/etc/uci-defaults/98-mx4200v1-openwifi
chmod 0755 files/etc/init.d/mx4200v1-openwifi
chmod 0755 files/etc/hotplug.d/ieee80211/90-mx4200v1-openwifi
if [[ -f files/usr/sbin/mx4dbg-snapshot ]]; then
	chmod 0755 files/usr/sbin/mx4dbg-snapshot
fi
if [[ -f files/etc/init.d/mx4dbg ]]; then
	chmod 0755 files/etc/init.d/mx4dbg
fi
if [[ -f files/etc/init.d/usb-vbus-reset ]]; then
	chmod 0755 files/etc/init.d/usb-vbus-reset
fi
mkdir -p files/etc/rc.d
ln -sfn ../init.d/mx4dbg files/etc/rc.d/S97mx4dbg
ln -sfn ../init.d/mx4200v1-openwifi files/etc/rc.d/S21mx4200v1-openwifi
ln -sfn ../init.d/usb-vbus-reset files/etc/rc.d/S12usb-vbus-reset
echo "prepare OK: pinned feeds, verified config, overlay copied to files/"
