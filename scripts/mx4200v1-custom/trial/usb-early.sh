#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Install/remove the image-local early USB host module-order overlay.
# Usage: usb-early.sh <repo-root> <files-dir> <0|1>
# This only writes symlinks under <files-dir>; it never edits kernel config,
# modules.d, persistence, or hardware state.
set -euo pipefail
ROOT="${1:?repo root required}"
FILES="${2:?files dir required}"
ENABLE="${3:?0 or 1 required}"
case "$ENABLE" in
	0|1) ;;
	*) echo "MX4200V1_USB_EARLY must be 0 or 1" >&2; exit 1 ;;
esac

[[ -d "$ROOT/scripts/mx4200v1-custom" ]] || {
	echo "repo root invalid: $ROOT" >&2
	exit 1
}
BOOT_DST="$FILES/etc/modules-boot.d"
NAMES=(21-usb-dwc3-qcom 22-usb3)
TARGETS=(../modules.d/53-usb-dwc3-qcom ../modules.d/54-usb3)

# Remove only our own exact symlinks; never delete unrelated overlay files.
for i in "${!NAMES[@]}"; do
	p="$BOOT_DST/${NAMES[$i]}"
	if [[ -L "$p" && "$(readlink "$p")" == "${TARGETS[$i]}" ]]; then
		rm -f "$p"
	fi
done

if [[ "$ENABLE" == 0 ]]; then
	rmdir "$BOOT_DST" 2>/dev/null || true
	rmdir "$FILES/etc" 2>/dev/null || true
	rmdir "$FILES" 2>/dev/null || true
	exit 0
fi

for i in "${!NAMES[@]}"; do
	p="$BOOT_DST/${NAMES[$i]}"
	if [[ -e "$p" || -L "$p" ]]; then
		echo "early USB overlay conflicts with existing path: $p" >&2
		exit 1
	fi
done

mkdir -p "$BOOT_DST"
for i in "${!NAMES[@]}"; do
	ln -s "${TARGETS[$i]}" "$BOOT_DST/${NAMES[$i]}"
done
