# shellcheck shell=sh disable=SC3043
# Based on Qualcommax_NSS_Builder devices/common/files/lib/upgrade/keep-apk-conffiles.sh
# (GPL-2.0, tag ppe-nss-20261219T055642Z-50451511596). Keeps runtime-created
# apk conffiles, such as pbr/adblock-fast state, in sysupgrade backups.
keep_apk_conffiles() {
	local list="$1" f

	[ -d /lib/apk/packages ] || return 0
	cat /lib/apk/packages/*.conffiles_static 2>/dev/null | cut -d' ' -f1 >"$list.shipped"
	cat /lib/apk/packages/*.conffiles 2>/dev/null | sort -u | while read -r f; do
		[ -e "$f" ] && find "$f" \( -type f -o -type l \)
	done | while read -r f; do
		cmp -s "$f" "/rom$f" || echo "$f"
	done | grep -vxF -f "$list.shipped" | cat "$list" - | sort -u >"$list.all"
	mv "$list.all" "$list"
	rm -f "$list.shipped"
}

append sysupgrade_init_conffiles keep_apk_conffiles
