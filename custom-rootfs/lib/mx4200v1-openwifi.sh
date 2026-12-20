# shellcheck shell=sh
# MX4200v1 fresh-install open guest WiFi defaults.
# Firmware-only: callers gate this on the boot-local preinit fresh marker.
# No user config is changed on a sysupgrade restore or a later boot.

MXOW_FRESH="${MXOW_FRESH:-/tmp/mx4200v1_openwifi_fresh}"
MXOW_GUEST="${MXOW_GUEST:-/tmp/mx4200v1_openwifi_guest}"
MXOW_LOCK="${MXOW_LOCK:-/tmp/mx4200v1_openwifi.lock}"
MXOW_SYSINFO="${MXOW_SYSINFO:-/tmp/sysinfo}"
MXOW_RESTORE_TGZ="${MXOW_RESTORE_TGZ:-/sysupgrade.tgz}"
MXOW_RESTORE_TAR="${MXOW_RESTORE_TAR:-/tmp/sysupgrade.tar}"
MXOW_BOARD=linksys,mx4200v1
MXOW_SSID=Linksys-MX4200
MXOW_COUNTRY=VN
MXOW_NET=mxguest
MXOW_BRIDGE=br-mxguest
MXOW_IPADDR=192.168.77.1/24
MXOW_NETIFD_WAIT="${MXOW_NETIFD_WAIT:-10}"

mxow_log() {
	logger -t mx4200v1-openwifi "$*" 2>/dev/null || true
}

mxow_board_name() {
	cat "$MXOW_SYSINFO/board_name" 2>/dev/null
}

mxow_restore_pending() {
	[ -e "$MXOW_RESTORE_TGZ" ] || [ -e "$MXOW_RESTORE_TAR" ]
}

mxow_fail_fresh() {
	mxow_log "$*"
	rm -f "$MXOW_FRESH" "$MXOW_GUEST" 2>/dev/null || true
	return 1
}

mxow_apply_lines() {
	local line key

	while IFS= read -r line; do
		[ -n "$line" ] || continue
		key="${line%%=*}"
		if ! uci -q set "$line"; then
			mxow_log "uci set failed: $key"
			return 1
		fi
	done
	return 0
}

mxow_add_list() {
	local key="$1" val

	shift
	for val in "$@"; do
		if ! uci -q add_list "$key=$val"; then
			mxow_log "uci add_list failed: $key"
			return 1
		fi
	done
	return 0
}

mxow_uci_eq() {
	local val

	val=$(uci -q get "$1" 2>/dev/null) || return 1
	[ "$val" = "$2" ]
}

mxow_uci_has() {
	local val

	val=$(uci -q get "$1" 2>/dev/null) || return 1
	val=$(printf '%s' "$val" | tr '\n' ' ')
	case " $val " in
		*" $2 "*) return 0 ;;
	esac
	return 1
}

mxow_prepare_guest() {
	local net_cfg fw_cfg dhcp_cfg

	[ -e "$MXOW_FRESH" ] || return 0

	if [ "$(mxow_board_name)" != "$MXOW_BOARD" ] || mxow_restore_pending; then
		mxow_log "skip: not a clean MX4200v1 boot"
		rm -f "$MXOW_FRESH" 2>/dev/null || true
		return 0
	fi

	command -v uci >/dev/null 2>&1 || {
		mxow_fail_fresh "fail: uci missing"
		return 1
	}

	net_cfg=$(uci -q show network 2>/dev/null) || {
		mxow_fail_fresh "fail: network config missing"
		return 1
	}
	dhcp_cfg=$(uci -q show dhcp 2>/dev/null) || {
		mxow_fail_fresh "fail: dhcp config missing"
		return 1
	}
	fw_cfg=$(uci -q show firewall 2>/dev/null) || {
		mxow_fail_fresh "fail: firewall config missing"
		return 1
	}

	if ! printf '%s\n' "$net_cfg" | grep -qE '^network\.lan=' ||
	   ! printf '%s\n' "$net_cfg" | grep -qE '^network\.wan=' ||
	   ! printf '%s\n' "$dhcp_cfg" | grep -qE '^dhcp\.lan=' ||
	   ! printf '%s\n' "$dhcp_cfg" | grep -qE '=dnsmasq$' ||
	   ! printf '%s\n' "$fw_cfg" | grep -qE '^firewall\.(@defaults\[[0-9]+\]|[^.]+)=defaults$' ||
	   ! printf '%s\n' "$fw_cfg" | grep -qE "\.name='wan'$"; then
		mxow_fail_fresh "fail: stock network/dhcp/firewall prerequisites missing"
		return 1
	fi

	# Fail closed on any overlap with the fixed guest subnet/names or any
	# existing section that could make the UCI additions ambiguous.
	if printf '%s\n' "$net_cfg" | grep -qE '^network\.(mxguest|mxguest_dev)=|br-mxguest|192\.168\.77\.'; then
		mxow_fail_fresh "fail: guest network conflict or subnet in use"
		return 1
	fi
	if printf '%s\n' "$fw_cfg" | grep -qE '^firewall\.(mxguest|mxguest_dns|mxguest_dhcp|mxguest_wan|mxguest_block_private|mxguest_block_ipv6)=|\.(name|src|dest)='"'"'mxguest'"'"'$'; then
		mxow_fail_fresh "fail: guest firewall section/zone conflict"
		return 1
	fi
	if printf '%s\n' "$dhcp_cfg" | grep -qE '^dhcp\.mxguest=|\.interface='"'"'mxguest'"'"'$'; then
		mxow_fail_fresh "fail: guest dhcp section conflict"
		return 1
	fi

	if ! mxow_apply_lines <<'EOF'
network.mxguest_dev=device
network.mxguest_dev.name=br-mxguest
network.mxguest_dev.type=bridge
network.mxguest=interface
network.mxguest.device=br-mxguest
network.mxguest.proto=static
network.mxguest.ipaddr=192.168.77.1/24
network.mxguest.delegate=0
EOF
	then
		uci -q revert network 2>/dev/null || true
		mxow_fail_fresh "fail: guest network setup failed"
		return 1
	fi
	if ! uci -q commit network; then
		uci -q revert network 2>/dev/null || true
		mxow_fail_fresh "fail: guest network commit failed"
		return 1
	fi

	if ! mxow_apply_lines <<'EOF'
dhcp.mxguest=dhcp
dhcp.mxguest.interface=mxguest
dhcp.mxguest.start=100
dhcp.mxguest.limit=150
dhcp.mxguest.leasetime=12h
dhcp.mxguest.dhcpv4=server
dhcp.mxguest.dhcpv6=disabled
dhcp.mxguest.ra=disabled
dhcp.mxguest.ndp=disabled
EOF
	then
		uci -q revert dhcp 2>/dev/null || true
		mxow_fail_fresh "fail: guest dhcp setup failed"
		return 1
	fi
	if ! uci -q commit dhcp; then
		uci -q revert dhcp 2>/dev/null || true
		mxow_fail_fresh "fail: guest dhcp commit failed"
		return 1
	fi

	if ! mxow_apply_lines <<'EOF'
firewall.mxguest=zone
firewall.mxguest.name=mxguest
firewall.mxguest.input=REJECT
firewall.mxguest.output=ACCEPT
firewall.mxguest.forward=REJECT
firewall.mxguest_dns=rule
firewall.mxguest_dns.name=MXGuest-DNS
firewall.mxguest_dns.src=mxguest
firewall.mxguest_dns.family=ipv4
firewall.mxguest_dns.dest_port=53
firewall.mxguest_dns.target=ACCEPT
firewall.mxguest_dhcp=rule
firewall.mxguest_dhcp.name=MXGuest-DHCP
firewall.mxguest_dhcp.src=mxguest
firewall.mxguest_dhcp.family=ipv4
firewall.mxguest_dhcp.proto=udp
firewall.mxguest_dhcp.dest_port=67
firewall.mxguest_dhcp.target=ACCEPT
firewall.mxguest_block_ipv6=rule
firewall.mxguest_block_ipv6.name=MXGuest-Block-IPv6
firewall.mxguest_block_ipv6.src=mxguest
firewall.mxguest_block_ipv6.dest=*
firewall.mxguest_block_ipv6.family=ipv6
firewall.mxguest_block_ipv6.proto=all
firewall.mxguest_block_ipv6.target=REJECT
firewall.mxguest_block_private=rule
firewall.mxguest_block_private.name=MXGuest-Block-Private
firewall.mxguest_block_private.src=mxguest
firewall.mxguest_block_private.dest=wan
firewall.mxguest_block_private.family=ipv4
firewall.mxguest_block_private.proto=all
firewall.mxguest_block_private.target=REJECT
firewall.mxguest_wan=forwarding
firewall.mxguest_wan.name=MXGuest-WAN
firewall.mxguest_wan.src=mxguest
firewall.mxguest_wan.dest=wan
firewall.mxguest_wan.family=ipv4
EOF
	then
		uci -q revert firewall 2>/dev/null || true
		mxow_fail_fresh "fail: guest firewall setup failed"
		return 1
	fi
	if ! mxow_add_list firewall.mxguest.network mxguest ||
	   ! mxow_add_list firewall.mxguest.device "$MXOW_BRIDGE" ||
	   ! mxow_add_list firewall.mxguest_dns.proto tcp udp ||
	   ! mxow_add_list firewall.mxguest_block_private.dest_ip \
		0.0.0.0/8 10.0.0.0/8 100.64.0.0/10 127.0.0.0/8 \
		169.254.0.0/16 172.16.0.0/12 192.0.0.0/24 192.0.2.0/24 \
		192.168.0.0/16 198.18.0.0/15 198.51.100.0/24 \
		203.0.113.0/24 224.0.0.0/4 240.0.0.0/4; then
		uci -q revert firewall 2>/dev/null || true
		mxow_fail_fresh "fail: guest firewall list setup failed"
		return 1
	fi
	if ! uci -q commit firewall; then
		uci -q revert firewall 2>/dev/null || true
		mxow_fail_fresh "fail: guest firewall commit failed"
		return 1
	fi

	if ! ( umask 077; printf 'ready\n' > "$MXOW_GUEST" ) 2>/dev/null; then
		rm -f "$MXOW_GUEST" 2>/dev/null || true
		mxow_fail_fresh "fail: guest marker write failed"
		return 1
	fi
	mxow_log "guest prepared: $MXOW_BRIDGE $MXOW_IPADDR"
	return 0
}

mxow_guest_config_ok() {
	local net

	mxow_uci_eq network.mxguest_dev.type bridge || return 1
	mxow_uci_eq network.mxguest_dev.name "$MXOW_BRIDGE" || return 1
	mxow_uci_eq network.mxguest.proto static || return 1
	mxow_uci_eq network.mxguest.device "$MXOW_BRIDGE" || return 1
	mxow_uci_eq network.mxguest.ipaddr "$MXOW_IPADDR" || return 1
	mxow_uci_eq network.mxguest.delegate 0 || return 1
	mxow_uci_eq dhcp.mxguest.interface mxguest || return 1
	mxow_uci_eq dhcp.mxguest.dhcpv4 server || return 1
	mxow_uci_eq dhcp.mxguest.dhcpv6 disabled || return 1
	mxow_uci_eq dhcp.mxguest.ra disabled || return 1
	mxow_uci_eq dhcp.mxguest.ndp disabled || return 1
	mxow_uci_eq firewall.mxguest.name mxguest || return 1
	mxow_uci_eq firewall.mxguest.input REJECT || return 1
	mxow_uci_eq firewall.mxguest.output ACCEPT || return 1
	mxow_uci_eq firewall.mxguest.forward REJECT || return 1
	mxow_uci_has firewall.mxguest.network mxguest || return 1
	if mxow_uci_has firewall.mxguest.network lan; then
		return 1
	fi
	mxow_uci_has firewall.mxguest.device "$MXOW_BRIDGE" || return 1
	if mxow_uci_has firewall.mxguest.device br-lan; then
		return 1
	fi
	mxow_uci_eq firewall.mxguest_wan.src mxguest || return 1
	mxow_uci_eq firewall.mxguest_wan.dest wan || return 1
	mxow_uci_eq firewall.mxguest_wan.family ipv4 || return 1
	mxow_uci_eq firewall.mxguest_wan forwarding || return 1
	mxow_uci_eq firewall.mxguest_dns.src mxguest || return 1
	mxow_uci_eq firewall.mxguest_dns.family ipv4 || return 1
	mxow_uci_eq firewall.mxguest_dns.dest_port 53 || return 1
	mxow_uci_eq firewall.mxguest_dns.target ACCEPT || return 1
	mxow_uci_has firewall.mxguest_dns.proto tcp || return 1
	mxow_uci_has firewall.mxguest_dns.proto udp || return 1
	mxow_uci_eq firewall.mxguest_dhcp.src mxguest || return 1
	mxow_uci_eq firewall.mxguest_dhcp.family ipv4 || return 1
	mxow_uci_eq firewall.mxguest_dhcp.proto udp || return 1
	mxow_uci_eq firewall.mxguest_dhcp.dest_port 67 || return 1
	mxow_uci_eq firewall.mxguest_dhcp.target ACCEPT || return 1
	mxow_uci_eq firewall.mxguest_block_ipv6.src mxguest || return 1
	mxow_uci_eq firewall.mxguest_block_ipv6.dest '*' || return 1
	mxow_uci_eq firewall.mxguest_block_ipv6.family ipv6 || return 1
	mxow_uci_eq firewall.mxguest_block_ipv6.proto all || return 1
	mxow_uci_eq firewall.mxguest_block_ipv6.target REJECT || return 1
	mxow_uci_eq firewall.mxguest_block_private.src mxguest || return 1
	mxow_uci_eq firewall.mxguest_block_private.dest wan || return 1
	mxow_uci_eq firewall.mxguest_block_private.family ipv4 || return 1
	mxow_uci_eq firewall.mxguest_block_private.proto all || return 1
	mxow_uci_eq firewall.mxguest_block_private.target REJECT || return 1
	for net in 0.0.0.0/8 10.0.0.0/8 100.64.0.0/10 127.0.0.0/8 \
		169.254.0.0/16 172.16.0.0/12 192.0.0.0/24 192.0.2.0/24 \
		192.168.0.0/16 198.18.0.0/15 198.51.100.0/24 \
		203.0.113.0/24 224.0.0.0/4 240.0.0.0/4; do
		mxow_uci_has firewall.mxguest_block_private.dest_ip "$net" || return 1
	done
	return 0
}

mxow_wait_netifd() {
	local i=0

	command -v ubus >/dev/null 2>&1 || return 0
	while [ "$i" -lt "$MXOW_NETIFD_WAIT" ]; do
		ubus call network.wireless status >/dev/null 2>&1 && return 0
		i=$((i + 1))
		sleep 1
	done
	return 0
}

mxow_apply_wireless_locked() {
	local wcfg in_rules fwd_rules sec type band channel
	local c2g="" c5low="" c5high="" count2g=0 count5low=0 count5high=0
	local disabled

	[ -e "$MXOW_FRESH" ] || return 0
	if [ "$(mxow_board_name)" != "$MXOW_BOARD" ] || mxow_restore_pending; then
		mxow_fail_fresh "skip wireless: not a clean MX4200v1 boot"
		return 1
	fi
	if [ ! -e "$MXOW_GUEST" ]; then
		mxow_fail_fresh "refuse wireless: guest not prepared"
		return 1
	fi
	if ! mxow_guest_config_ok; then
		mxow_fail_fresh "refuse wireless: guest protection verification failed"
		return 1
	fi
	if ! command -v nft >/dev/null 2>&1; then
		mxow_fail_fresh "refuse wireless: nft missing"
		return 1
	fi
	in_rules=$(nft list chain inet fw4 input_mxguest 2>/dev/null) || {
		mxow_fail_fresh "refuse wireless: fw4 guest input chain not active"
		return 1
	}
	fwd_rules=$(nft list chain inet fw4 forward_mxguest 2>/dev/null) || {
		mxow_fail_fresh "refuse wireless: fw4 guest forward chain not active"
		return 1
	}
	if ! printf '%s\n' "$in_rules" | grep -q 'MXGuest-DNS' ||
	   ! printf '%s\n' "$in_rules" | grep -q 'MXGuest-DHCP' ||
	   ! printf '%s\n' "$fwd_rules" | grep -q 'MXGuest-Block-Private' ||
	   ! printf '%s\n' "$fwd_rules" | grep -q 'accept_to_wan'; then
		mxow_fail_fresh "refuse wireless: fw4 guest rules incomplete"
		return 1
	fi
	if ! command -v ubus >/dev/null 2>&1 ||
	   ! ubus call network.wireless status >/dev/null 2>&1; then
		mxow_log "waiting for netifd before wireless apply"
		return 0
	fi

	wcfg=$(uci -q show wireless 2>/dev/null) || wcfg=""
	[ -n "$wcfg" ] || {
		mxow_log "waiting for wireless radio config"
		return 0
	}

	if printf '%s\n' "$wcfg" | grep -qE '^wireless\.mxguest_'; then
		mxow_fail_fresh "refuse wireless: guest wireless section already exists"
		return 1
	fi
	for sec in $(printf '%s\n' "$wcfg" | sed -n 's/^wireless\.\([^.=]*\)=wifi-iface$/\1/p'); do
		disabled=$(uci -q get "wireless.$sec.disabled" 2>/dev/null || true)
		[ "$disabled" = "1" ] || {
			mxow_fail_fresh "refuse wireless: active non-guest wifi-iface $sec"
			return 1
		}
	done

	for sec in $(printf '%s\n' "$wcfg" | sed -n 's/^wireless\.\([^.=]*\)=wifi-device$/\1/p'); do
		type=$(uci -q get "wireless.$sec.type" 2>/dev/null || true)
		[ "$type" = "mac80211" ] || continue
		band=$(uci -q get "wireless.$sec.band" 2>/dev/null || true)
		channel=$(uci -q get "wireless.$sec.channel" 2>/dev/null || true)
		case "$band" in
			2g)
				case "$channel" in
					1|2|3|4|5|6|7|8|9|10|11|12|13)
						count2g=$((count2g + 1))
						[ "$count2g" -eq 1 ] && c2g="$sec"
						;;
				esac
				;;
			5g)
				case "$channel" in
					36|40|44|48)
						count5low=$((count5low + 1))
						[ "$count5low" -eq 1 ] && c5low="$sec"
						;;
					*)
						count5high=$((count5high + 1))
						[ "$count5high" -eq 1 ] && c5high="$sec"
						;;
				esac
				;;
		esac
	done

	if [ "$count2g" -eq 0 ] || [ "$count5low" -eq 0 ] || [ "$count5high" -eq 0 ]; then
		mxow_log "waiting for radios: 2g=$count2g low5=$count5low high5=$count5high"
		return 0
	fi
	if [ "$count2g" -gt 1 ] || [ "$count5low" -gt 1 ] || [ "$count5high" -gt 1 ]; then
		mxow_fail_fresh "refuse wireless: ambiguous radio candidates 2g=$count2g low5=$count5low high5=$count5high"
		return 1
	fi

	if ! mxow_apply_lines <<EOF
wireless.$c2g.channel=1
wireless.$c2g.htmode=HE20
wireless.$c2g.country=$MXOW_COUNTRY
wireless.$c2g.disabled=0
wireless.$c5low.channel=36
wireless.$c5low.htmode=HE80
wireless.$c5low.country=$MXOW_COUNTRY
wireless.$c5low.disabled=0
wireless.$c5high.channel=149
wireless.$c5high.htmode=HE80
wireless.$c5high.country=$MXOW_COUNTRY
wireless.$c5high.disabled=0
wireless.mxguest_2g=wifi-iface
wireless.mxguest_2g.device=$c2g
wireless.mxguest_2g.network=mxguest
wireless.mxguest_2g.mode=ap
wireless.mxguest_2g.ssid=$MXOW_SSID
wireless.mxguest_2g.encryption=none
wireless.mxguest_2g.isolate=1
wireless.mxguest_2g.bridge_isolate=1
wireless.mxguest_2g.disabled=0
wireless.mxguest_5g_low=wifi-iface
wireless.mxguest_5g_low.device=$c5low
wireless.mxguest_5g_low.network=mxguest
wireless.mxguest_5g_low.mode=ap
wireless.mxguest_5g_low.ssid=$MXOW_SSID
wireless.mxguest_5g_low.encryption=none
wireless.mxguest_5g_low.isolate=1
wireless.mxguest_5g_low.bridge_isolate=1
wireless.mxguest_5g_low.disabled=0
wireless.mxguest_5g_high=wifi-iface
wireless.mxguest_5g_high.device=$c5high
wireless.mxguest_5g_high.network=mxguest
wireless.mxguest_5g_high.mode=ap
wireless.mxguest_5g_high.ssid=$MXOW_SSID
wireless.mxguest_5g_high.encryption=none
wireless.mxguest_5g_high.isolate=1
wireless.mxguest_5g_high.bridge_isolate=1
wireless.mxguest_5g_high.disabled=0
EOF
	then
		uci -q revert wireless 2>/dev/null || true
		mxow_fail_fresh "fail: wireless config write failed"
		return 1
	fi
	if ! uci -q commit wireless; then
		uci -q revert wireless 2>/dev/null || true
		mxow_fail_fresh "fail: wireless commit failed"
		return 1
	fi

	rm -f "$MXOW_FRESH" "$MXOW_GUEST" 2>/dev/null || true
	if ubus call network reload >/dev/null 2>&1; then
		mxow_log "guest wireless applied: 2g=$c2g low5=$c5low high5=$c5high reload=ok"
	else
		mxow_log "guest wireless committed: 2g=$c2g low5=$c5low high5=$c5high reload=deferred"
	fi
	return 0
}

mxow_apply_wireless() {
	local rc=0

	[ -e "$MXOW_FRESH" ] || return 0
	if ! mkdir "$MXOW_LOCK" 2>/dev/null; then
		mxow_log "wireless apply already in progress"
		return 0
	fi
	mxow_apply_wireless_locked || rc=$?
	rmdir "$MXOW_LOCK" 2>/dev/null || true
	return "$rc"
}