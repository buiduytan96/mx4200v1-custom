#!/usr/bin/env bash
# Verify that make defconfig kept every requested symbol and all MX4200v1
# requirements. Usage: verify-config.sh <seed.config> <resolved .config>
set -euo pipefail
seed="${1:?seed config required}"
resolved="${2:?resolved .config required}"
[[ -f "$seed" && -f "$resolved" ]] || { echo "config file missing" >&2; exit 1; }

fail=0
dropped=()
while IFS= read -r req; do
	grep -qxF "$req" "$resolved" || dropped+=("$req")
done < <(grep -E '^CONFIG_[A-Za-z0-9_-]+=' "$seed" |
	awk -F= '{ last[$1] = $0 } END { for (s in last) print last[s] }' |
	grep -vE '=n$')
if ((${#dropped[@]})); then
	echo "defconfig dropped ${#dropped[@]} requested symbol(s):" >&2
	printf '  %s\n' "${dropped[@]}" >&2
	fail=1
fi

required=(
	'CONFIG_TARGET_qualcommax=y'
	'CONFIG_TARGET_qualcommax_ipq807x=y'
	'CONFIG_TARGET_MULTI_PROFILE=y'
	'CONFIG_TARGET_PER_DEVICE_ROOTFS=y'
	'CONFIG_TARGET_DEVICE_qualcommax_ipq807x_DEVICE_linksys_mx4200v1=y'
	'CONFIG_TARGET_DEVICE_PACKAGES_qualcommax_ipq807x_DEVICE_linksys_mx4200v1="zram-swap"'
	'CONFIG_KERNEL_CC_STACKPROTECTOR_REGULAR=y'
	'# CONFIG_KERNEL_CC_STACKPROTECTOR_STRONG is not set'
	'CONFIG_RUST_TOOLCHAINOPTS=y'
	'# CONFIG_KERNEL_RUST is not set'
	'CONFIG_PACKAGE_nss-firmware=y'
	'CONFIG_PACKAGE_nss-firmware-ipq807x=y'
	'CONFIG_PACKAGE_kmod-nss-wifi-drv=y'
	'CONFIG_ATH11K_NSS_WIFI=y'
	'CONFIG_NSS_FIRMWARE_VERSION_12_5=y'
	'CONFIG_PACKAGE_qca-ppe-qos=y'
	'CONFIG_PACKAGE_luci-app-qca-ppe-qos=y'
	'CONFIG_PACKAGE_sqm-scripts=y'
	'CONFIG_PACKAGE_luci-app-sqm=y'
	'CONFIG_PACKAGE_adblock-fast=y'
	'CONFIG_PACKAGE_luci-app-adblock-fast=y'
	'CONFIG_PACKAGE_pbr=y'
	'CONFIG_PACKAGE_luci-app-pbr=y'
	'CONFIG_PACKAGE_ip-full=y'
	'CONFIG_PACKAGE_devlink=y'
	'CONFIG_PACKAGE_luci-ssl-openssl=y'
	'CONFIG_PACKAGE_luci=y'
	'CONFIG_PACKAGE_zram-swap=m'
	'CONFIG_PACKAGE_kmod-zram=m'
	'CONFIG_PACKAGE_kmod-nft-offload=y'
	'CONFIG_PACKAGE_openssh-server=y'
	'CONFIG_VERSION_DIST="OpenWrt-MX4200v1-Debug"'
	'CONFIG_VERSION_NUMBER="debug-1.0"'
	'CONFIG_VERSION_CODE=""'
	'# CONFIG_VERSION_FILENAMES is not set'
	'# CONFIG_VERSION_CODE_FILENAMES is not set'
)
for line in "${required[@]}"; do
	if ! grep -qxF "$line" "$resolved"; then
		echo "missing required symbol: $line" >&2
		fail=1
	fi
done

forbidden=(
	'CONFIG_PACKAGE_bcp38=y'
	'CONFIG_PACKAGE_luci-app-bcp38=y'
	'CONFIG_PACKAGE_ip-tiny=y'
)
for line in "${forbidden[@]}"; do
	if grep -qxF "$line" "$resolved"; then
		echo "forbidden symbol present: $line" >&2
		fail=1
	fi
done
if ! grep -qxF '# CONFIG_TARGET_ROOTFS_INITRAMFS is not set' "$resolved"; then
	echo "initramfs must stay disabled" >&2
	fail=1
fi

devices=$(grep -E '^CONFIG_TARGET_DEVICE_qualcommax_ipq807x_DEVICE_.*=y$' "$resolved" || true)
if [[ "$devices" != 'CONFIG_TARGET_DEVICE_qualcommax_ipq807x_DEVICE_linksys_mx4200v1=y' ]]; then
	echo "expected exactly linksys_mx4200v1, got:" >&2
	echo "$devices" >&2
	fail=1
fi

if grep -qE '^CONFIG_TARGET_qualcommax_(ipq60xx|ipq50xx)=y$' "$resolved"; then
	echo "unexpected extra subtarget selected" >&2
	fail=1
fi

skb_cache_trial="${MX4200V1_SKB_CACHE_TRIAL:-0}"
case "$skb_cache_trial" in
	0|1) ;;
	*) echo "MX4200V1_SKB_CACHE_TRIAL must be 0 or 1" >&2; fail=1 ;;
esac
if [[ "${skb_cache_trial}" == 1 && "${MX4200V1_SKB_CACHE:-0}" != 1 ]]; then
	echo "MX4200V1_SKB_CACHE_TRIAL=1 requires MX4200V1_SKB_CACHE=1" >&2
	fail=1
fi
if [[ "${MX4200V1_SKB_CACHE:-0}" == 1 ]]; then
	grep -qxF 'CONFIG_KERNEL_CFLAGS="-DNSS_SKB_CACHE_2K=1"' "$resolved" || {
		echo "opt-in skb cache flag missing" >&2; fail=1; }
else
	if grep -q '^CONFIG_KERNEL_CFLAGS=.*NSS_SKB_CACHE_2K' "$resolved"; then
		echo "default build must not enable skb cache" >&2; fail=1
	fi
fi
(( fail == 0 )) || { echo "config verification FAILED" >&2; exit 1; }
echo "config verification OK: requested symbols kept, single MX4200v1 image"
