#!/usr/bin/env bash
# Install/remove the image-local 2K NSS skb cache trial overlay.
# Usage: install.sh <repo-root> <files-dir> <0|1>
# This only generates files under <files-dir>; it never edits UCI config.
set -euo pipefail
ROOT="${1:?repo root required}"
FILES="${2:?files dir required}"
ENABLE="${3:?0 or 1 required}"
case "$ENABLE" in
	0|1) ;;
	*) echo "MX4200V1_SKB_CACHE_TRIAL must be 0 or 1" >&2; exit 1 ;;
esac

INIT_SRC="$ROOT/package/kernel/nss-wifi-drv/files/nss-wifi.init"
INIT_DST="$FILES/etc/init.d/nss-wifi"
MARKER="$FILES/usr/share/nss-wifi/cache-trial"
PATCH="$ROOT/scripts/mx4200v1-custom/trial/nss-wifi-trial.patch"

# Remove only our previously generated overlay files so a reused build tree
# cannot leak a trial into a default build. Never delete an unrelated overlay.
if [[ -f "$MARKER" ]] || { [[ -f "$INIT_DST" ]] && grep -q 'CACHE_TRIAL=' "$INIT_DST"; }; then
	rm -f "$INIT_DST" "$MARKER"
	rmdir "$FILES/usr/share/nss-wifi" 2>/dev/null || true
	rmdir "$FILES/usr/share" 2>/dev/null || true
fi

if [[ "$ENABLE" == 0 ]]; then
	exit 0
fi

[[ ! -e "$INIT_DST" && ! -e "$MARKER" ]] || {
	echo "trial overlay conflicts with existing files under $FILES" >&2
	exit 1
}
[[ -f "$INIT_SRC" ]] || { echo "trial init baseline missing: $INIT_SRC" >&2; exit 1; }
[[ -f "$PATCH" ]] || { echo "trial init patch missing: $PATCH" >&2; exit 1; }
mkdir -p "$(dirname "$INIT_DST")" "$(dirname "$MARKER")"
if ! patch --batch --forward --fuzz=0 -o "$INIT_DST" "$INIT_SRC" < "$PATCH" >/dev/null; then
	rm -f "$INIT_DST"
	exit 1
fi
chmod 0755 "$INIT_DST"
sh -n "$INIT_DST"
printf '%s\n' \
	'Image-local NSS 2K skb cache trial marker.' \
	'Remove this image (flash back to stock/f951) to disable the trial; not UCI config.' \
	> "$MARKER"
chmod 0644 "$MARKER"
