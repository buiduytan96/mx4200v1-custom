#!/usr/bin/env bash
# Offline tests for the MX4200v1 fresh-install open guest WiFi defaults.
# Test-first: the firmware scripts are exercised with a real UCI-compatible
# stateful mock, mock nft/ubus/logger and an isolated marker/state directory.
# No router, network, NSS restart or flash access is used.
set -uo pipefail
ROOT=$(cd "$(dirname -- "$0")/../../.." && pwd)
PREINIT="$ROOT/custom-rootfs/lib/preinit/81_mx4200v1_openwifi"
LIB="$ROOT/custom-rootfs/lib/mx4200v1-openwifi.sh"
GUEST_DEFAULT="$ROOT/custom-rootfs/etc/uci-defaults/98-mx4200v1-openwifi"
INIT="$ROOT/custom-rootfs/etc/init.d/mx4200v1-openwifi"
HOTPLUG="$ROOT/custom-rootfs/etc/hotplug.d/ieee80211/90-mx4200v1-openwifi"

for f in "$PREINIT" "$LIB" "$GUEST_DEFAULT" "$INIT" "$HOTPLUG"; do
	[ -f "$f" ] || { echo "openwifi-mock: missing $f" >&2; exit 1; }
	[ -s "$f" ] || { echo "openwifi-mock: empty $f" >&2; exit 1; }
done

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/bin" "$tmp/sysinfo" "$tmp/config"

# Stateful UCI mock. It keeps working/committed copies so commit failures,
# reverts and "reboot did not change committed config" are observable.
cat > "$tmp/bin/uci" <<'PY'
#!/usr/bin/env python3
import copy, json, os, sys

state_path = os.environ["FAKE_UCI_STATE"]
log_path = os.environ.get("FAKE_UCI_LOG", "")
mock_log_path = os.environ.get("MOCK_LOG", "")
fail_commit = os.environ.get("FAKE_UCI_FAIL_COMMIT", "")
fail_set = os.environ.get("FAKE_UCI_FAIL_SET", "")

try:
    with open(state_path, encoding="utf-8") as fh:
        state = json.load(fh)
except FileNotFoundError:
    state = {"committed": {}, "working": {}}
state.setdefault("committed", {})
state.setdefault("working", {})

def save():
    with open(state_path, "w", encoding="utf-8") as fh:
        json.dump(state, fh, sort_keys=True)

def log(msg):
    if log_path:
        with open(log_path, "a", encoding="utf-8") as fh:
            fh.write(msg + "\n")
    if mock_log_path:
        with open(mock_log_path, "a", encoding="utf-8") as fh:
            fh.write(msg + "\n")

args = sys.argv[1:]
if args and args[0] == "-q":
    args = args[1:]
if not args:
    sys.exit(1)
cmd = args[0]
log("uci " + " ".join(args))

def cfg_work(cfg):
    return state["working"].setdefault(cfg, {})

def split_key(key):
    parts = key.split(".")
    if len(parts) == 2:
        return parts[0], parts[1], None
    if len(parts) == 3:
        return parts[0], parts[1], parts[2]
    sys.exit(1)

def get_value(cfg, sec, opt):
    w = state["working"].get(cfg, {})
    if sec not in w:
        return None
    data = w[sec]
    if opt is None:
        return data.get("type", "")
    return data.get("options", {}).get(opt)

def parse_kv(arg):
    if "=" not in arg:
        sys.exit(1)
    return arg.split("=", 1)

if cmd == "get":
    if len(args) != 2:
        sys.exit(1)
    cfg, sec, opt = split_key(args[1])
    val = get_value(cfg, sec, opt)
    if val is None:
        sys.exit(1)
    if isinstance(val, list):
        sys.stdout.write("\n".join(str(v) for v in val) + "\n")
    else:
        sys.stdout.write(str(val) + "\n")
    sys.exit(0)

if cmd == "set":
    if len(args) != 2:
        sys.exit(1)
    key, val = parse_kv(args[1])
    if fail_set and fail_set in key:
        sys.exit(1)
    cfg, sec, opt = split_key(key)
    work = cfg_work(cfg)
    if opt is None:
        if sec not in work:
            work[sec] = {"type": val, "options": {}}
        else:
            work[sec]["type"] = val
    else:
        if sec not in work:
            sys.exit(1)
        work[sec].setdefault("options", {})[opt] = val
    save()
    sys.exit(0)

if cmd == "add_list":
    if len(args) != 2:
        sys.exit(1)
    key, val = parse_kv(args[1])
    if fail_set and fail_set in key:
        sys.exit(1)
    cfg, sec, opt = split_key(key)
    if opt is None:
        sys.exit(1)
    work = state["working"].get(cfg, {})
    if sec not in work:
        sys.exit(1)
    opts = work[sec].setdefault("options", {})
    cur = opts.get(opt)
    if cur is None:
        opts[opt] = [val]
    elif isinstance(cur, list):
        cur.append(val)
    else:
        opts[opt] = [cur, val]
    save()
    sys.exit(0)

if cmd == "delete":
    if len(args) != 2:
        sys.exit(1)
    key = args[1]
    if "." not in key:
        state["working"].pop(key, None)
        save()
        sys.exit(0)
    cfg, sec, opt = split_key(key)
    work = state["working"].get(cfg, {})
    if sec not in work:
        sys.exit(1)
    if opt is None:
        del work[sec]
    else:
        work[sec].get("options", {}).pop(opt, None)
    save()
    sys.exit(0)

if cmd == "revert":
    if len(args) != 2:
        sys.exit(1)
    cfg = args[1]
    if cfg in state["committed"]:
        state["working"][cfg] = copy.deepcopy(state["committed"][cfg])
    else:
        state["working"].pop(cfg, None)
    save()
    sys.exit(0)

if cmd == "commit":
    if len(args) != 2:
        sys.exit(1)
    cfg = args[1]
    if fail_commit and cfg == fail_commit:
        sys.exit(1)
    state["committed"][cfg] = copy.deepcopy(state["working"].get(cfg, {}))
    save()
    sys.exit(0)

if cmd == "show":
    if len(args) != 2:
        sys.exit(1)
    cfg = args[1]
    work = state["working"].get(cfg)
    if work is None:
        sys.exit(1)
    for sec, data in work.items():
        print(f"{cfg}.{sec}={data.get('type', '')}")
        for opt, val in data.get("options", {}).items():
            if isinstance(val, list):
                print(f"{cfg}.{sec}.{opt}=" + " ".join("'" + str(v) + "'" for v in val))
            else:
                print(f"{cfg}.{sec}.{opt}='{val}'")
    sys.exit(0)

sys.exit(1)
PY
chmod 0755 "$tmp/bin/uci"

cat > "$tmp/bin/logger" <<'SH'
#!/bin/sh
echo "logger: $*" >> "$MOCK_LOG"
SH
cat > "$tmp/bin/nft" <<'SH'
#!/bin/sh
echo "nft $*" >> "$MOCK_LOG"
mode="${MOCK_NFT_MODE:-active}"
[ "$mode" = "inactive" ] && exit 1
case "$*" in
	"list chain inet fw4 input_mxguest")
		[ "$mode" = "missing_rule" ] && { echo 'chain input_mxguest { jump reject_from_mxguest }'; exit 0; }
		echo 'chain input_mxguest { tcp dport 53 accept comment "!fw4: MXGuest-DNS"; udp dport 67 accept comment "!fw4: MXGuest-DHCP"; jump reject_from_mxguest; }'
		;;
	"list chain inet fw4 forward_mxguest")
		echo 'chain forward_mxguest { ip daddr { 10.0.0.0/8, 192.168.0.0/16 } reject comment "!fw4: MXGuest-Block-Private"; jump accept_to_wan comment "!fw4: Accept mxguest to wan IPv4 forwarding"; }'
		;;
	*) exit 1 ;;
esac
SH
cat > "$tmp/bin/ubus" <<'SH'
#!/bin/sh
echo "ubus $*" >> "$MOCK_LOG"
case "$*" in
	"call network.wireless status")
		[ "${MOCK_NETIFD_READY:-1}" = "1" ] || exit 1
		echo '{"radio0":{}}'
		;;
	"call network reload")
		[ "${MOCK_RELOAD_FAIL:-0}" = "1" ] && exit 1
		exit 0
		;;
	*) exit 1 ;;
esac
SH
cat > "$tmp/bin/sleep" <<'SH'
#!/bin/sh
echo "sleep $*" >> "$MOCK_LOG"
SH
cat > "$tmp/bin/modprobe" <<'SH'
#!/bin/sh
echo "modprobe $*" >> "$MOCK_LOG"
SH
cat > "$tmp/bin/reboot" <<'SH'
#!/bin/sh
echo "reboot $*" >> "$MOCK_LOG"
SH
chmod 0755 "$tmp/bin/"*

export PATH="$tmp/bin:$PATH"
export MXOW_FRESH="$tmp/openwifi.fresh"
export MXOW_GUEST="$tmp/openwifi.guest"
export MXOW_LOCK="$tmp/openwifi.lock"
export MXOW_SYSINFO="$tmp/sysinfo"
export MXOW_CONFIG_DIR="$tmp/config"
export MXOW_RESTORE_TGZ="$tmp/sysupgrade.tgz"
export MXOW_RESTORE_TAR="$tmp/sysupgrade.tar"
export MXOW_LIB="$LIB"
export FAKE_UCI_STATE="$tmp/uci.json"
export FAKE_UCI_LOG="$tmp/uci.log"
export MOCK_LOG="$tmp/mock.log"
export MOCK_HOOK_FILE="$tmp/hook"
export MXOW_NETIFD_WAIT=0

cat > "$tmp/base.json" <<'JSON'
{
  "committed": {
    "network": {
      "lan": {"type": "interface", "options": {"device": "br-lan", "proto": "static", "ipaddr": "192.168.1.1/24"}},
      "wan": {"type": "interface", "options": {"device": "wan", "proto": "dhcp"}}
    },
    "dhcp": {
      "@dnsmasq[0]": {"type": "dnsmasq", "options": {"domainneeded": "1", "localservice": "1", "nonwildcard": "1"}},
      "lan": {"type": "dhcp", "options": {"interface": "lan", "start": "100", "limit": "150", "leasetime": "12h", "dhcpv4": "server", "dhcpv6": "server", "ra": "server"}},
      "wan": {"type": "dhcp", "options": {"interface": "wan", "ignore": "1"}}
    },
    "firewall": {
      "@defaults[0]": {"type": "defaults", "options": {"input": "REJECT", "output": "ACCEPT", "forward": "REJECT"}},
      "@zone[0]": {"type": "zone", "options": {"name": "lan", "network": ["lan"], "input": "ACCEPT", "output": "ACCEPT", "forward": "ACCEPT"}},
      "@zone[1]": {"type": "zone", "options": {"name": "wan", "network": ["wan", "wan6"], "input": "REJECT", "output": "ACCEPT", "forward": "DROP", "masq": "1", "mtu_fix": "1"}},
      "@forwarding[0]": {"type": "forwarding", "options": {"src": "lan", "dest": "wan"}}
    },
    "wireless": {
      "radio0": {"type": "wifi-device", "options": {"type": "mac80211", "path": "platform/soc@0/c000000.wifi", "band": "5g", "channel": "36", "htmode": "HE80"}},
      "default_radio0": {"type": "wifi-iface", "options": {"device": "radio0", "network": "lan", "mode": "ap", "encryption": "none", "disabled": "1"}},
      "radio1": {"type": "wifi-device", "options": {"type": "mac80211", "path": "platform/soc@0/c000000.wifi+1", "band": "2g", "channel": "1", "htmode": "HE20"}},
      "default_radio1": {"type": "wifi-iface", "options": {"device": "radio1", "network": "lan", "mode": "ap", "encryption": "none", "disabled": "1"}},
      "radio2": {"type": "wifi-device", "options": {"type": "mac80211", "path": "platform/soc@0/c000000.wifi+2", "band": "5g", "channel": "100", "htmode": "HE80"}},
      "default_radio2": {"type": "wifi-iface", "options": {"device": "radio2", "network": "lan", "mode": "ap", "encryption": "none", "disabled": "1"}}
    }
  }
}
JSON
python3 - "$tmp/base.json" <<'PY'
import json, sys
p = sys.argv[1]
d = json.load(open(p, encoding="utf-8"))
d["working"] = d["committed"]
json.dump(d, open(p, "w", encoding="utf-8"), sort_keys=True)
PY

failures=0
ok() { echo "  ok: $1"; }
bad() { echo "  FAIL: $1" >&2; failures=$((failures + 1)); }
expect_eq() { [ "$1" = "$2" ] && ok "$3" || bad "$3 (got '$1', wanted '$2')"; }
expect_has() {
	local got
	got=$(printf '%s' "$1" | tr '\n' ' ')
	case " $got " in *" $2 "*) ok "$3" ;; *) bad "$3 (got '$got', wanted token '$2')" ;; esac
}
expect_grep() { grep -qE "$1" "$2" && ok "$3" || bad "$3 (missing /$1/ in $2)"; }
expect_no_grep() { ! grep -qE "$1" "$2" && ok "$3" || bad "$3 (unexpected /$1/ in $2)"; }
uci_get() { "$tmp/bin/uci" -q get "$1" 2>/dev/null; }
expect_uci() { local got; got=$(uci_get "$1"); expect_eq "$got" "$2" "$3"; }
expect_uci_has() { local got; got=$(uci_get "$1"); expect_has "$got" "$2" "$3"; }
expect_uci_missing() { if uci_get "$1" >/dev/null 2>&1; then bad "$2 (unexpected key $1)"; else ok "$2"; fi; }
expect_absent() { [ ! -e "$1" ] && ok "$2" || bad "$2 (unexpected $1)"; }
expect_present() { [ -e "$1" ] && ok "$2" || bad "$2 (missing $1)"; }

reset_all() {
	rm -rf "$MXOW_FRESH" "$MXOW_GUEST" "$MXOW_LOCK" "$MXOW_SYSINFO" "$MXOW_CONFIG_DIR"
	rm -f "$MXOW_RESTORE_TGZ" "$MXOW_RESTORE_TAR" "$MOCK_LOG" "$FAKE_UCI_LOG" "$MOCK_HOOK_FILE"
	mkdir -p "$MXOW_SYSINFO" "$MXOW_CONFIG_DIR" "$tmp/bin"
	: > "$MOCK_LOG"
	echo linksys,mx4200v1 > "$MXOW_SYSINFO/board_name"
	cp "$tmp/base.json" "$FAKE_UCI_STATE"
	export MOCK_NFT_MODE=active MOCK_NETIFD_READY=1 MOCK_RELOAD_FAIL=0
	unset FAKE_UCI_FAIL_COMMIT FAKE_UCI_FAIL_SET || true
}

set_fresh_marker() { printf 'fresh\n' > "$MXOW_FRESH"; }
run_preinit() {
	rm -f "$MOCK_HOOK_FILE"
	sh -c '
		boot_hook_add() { printf "%s\n" "$2" > "$MOCK_HOOK_FILE"; }
		. "$1"
		[ -s "$MOCK_HOOK_FILE" ] && "$(cat "$MOCK_HOOK_FILE")"
		return 0
	' sh "$PREINIT"
}
run_guest_default() { sh "$GUEST_DEFAULT"; }
run_apply() { sh -c '. "$1"; mxow_apply_wireless' sh "$LIB"; }
run_hotplug() { ACTION="${1:-add}" sh "$HOTPLUG"; }
run_init_start() { sh -c '. "$1"; start' sh "$INIT"; }

# Prepare a clean-boot state: fresh marker + guest prep committed, then clear logs.
setup_fresh_guest() {
	reset_all
	set_fresh_marker
	run_guest_default || { bad "setup guest prep failed"; return 1; }
	: > "$MOCK_LOG"
	: > "$FAKE_UCI_LOG"
	return 0
}

# ---------------------------------------------------------------------------
echo "== preinit: fresh clean MX4200v1 marks only this boot =="
reset_all
run_preinit
expect_present "$MXOW_FRESH" "fresh marker created"
expect_eq "$(cat "$MOCK_HOOK_FILE" 2>/dev/null)" "mx4ow_preinit_mark_fresh" "hook added to preinit_main"
expect_no_grep "restore|config" "$MOCK_LOG" "preinit does not log private data"

echo "== preinit: restore archives suppress fresh marker (stale marker removed) =="
for artifact in "$MXOW_RESTORE_TGZ" "$MXOW_RESTORE_TAR"; do
	reset_all
	set_fresh_marker
	: > "$artifact"
	run_preinit
	expect_absent "$MXOW_FRESH" "restore $(basename "$artifact") prevents fresh marker"
done

echo "== preinit: existing network/system/wireless config suppresses fresh marker =="
for cfg in network system wireless; do
	reset_all
	set_fresh_marker
	: > "$MXOW_CONFIG_DIR/$cfg"
	run_preinit
	expect_absent "$MXOW_FRESH" "existing $cfg config prevents fresh marker"
done

echo "== preinit: other board and marker write failure are fail-closed =="
reset_all
echo linksys,mx4200v2 > "$MXOW_SYSINFO/board_name"
run_preinit
expect_absent "$MXOW_FRESH" "other board gets no fresh marker"

reset_all
MXOW_FRESH="$tmp/missing-dir/fresh" run_preinit
expect_absent "$tmp/missing-dir/fresh" "unwritable marker is not created"
expect_absent "$tmp/missing-dir" "missing marker directory not created"

reset_all
rm -f "$MOCK_HOOK_FILE"
INITRAMFS=1 sh -c '
	boot_hook_add() { printf "%s\n" "$2" > "$MOCK_HOOK_FILE"; }
	. "$1"
	[ -s "$MOCK_HOOK_FILE" ] && "$(cat "$MOCK_HOOK_FILE")"
	return 0
' sh "$PREINIT"
expect_absent "$MXOW_FRESH" "initramfs does not mark rootfs fresh"
expect_absent "$MOCK_HOOK_FILE" "initramfs does not register preinit_main hook"

# ---------------------------------------------------------------------------
echo "== guest: no fresh marker => no-op (restore / reboot) =="
reset_all
before=$(sha256sum "$FAKE_UCI_STATE" | cut -d' ' -f1)
run_guest_default; rc=$?
after=$(sha256sum "$FAKE_UCI_STATE" | cut -d' ' -f1)
expect_eq "$rc" 0 "no-marker guest prep returns 0"
expect_eq "$after" "$before" "no-marker guest prep does not touch UCI"
expect_absent "$MXOW_GUEST" "no guest-ready marker without fresh marker"
expect_uci_missing network.mxguest "no guest interface without fresh marker"

echo "== guest: restore marker present => remove fresh marker, no config =="
reset_all
set_fresh_marker
: > "$MXOW_RESTORE_TGZ"
run_guest_default; rc=$?
expect_eq "$rc" 0 "restore-path guest prep returns 0"
expect_absent "$MXOW_FRESH" "restore path removes fresh marker"
expect_absent "$MXOW_GUEST" "restore path writes no guest marker"
expect_uci_missing network.mxguest "restore path writes no guest interface"
expect_uci_missing firewall.mxguest "restore path writes no guest zone"

echo "== guest: clean boot prepares isolated IPv4 guest, keeps other defaults =="
setup_fresh_guest
expect_present "$MXOW_GUEST" "guest-ready marker created"
expect_present "$MXOW_FRESH" "fresh marker kept until wireless apply"
expect_uci network.mxguest_dev.type bridge "guest bridge device is bridge"
expect_uci network.mxguest_dev.name br-mxguest "guest bridge name"
expect_uci network.mxguest.proto static "guest interface static"
expect_uci network.mxguest.device br-mxguest "guest interface device"
expect_uci network.mxguest.ipaddr 192.168.77.1/24 "guest subnet 192.168.77.1/24"
expect_uci network.mxguest.delegate 0 "guest IPv6 delegation off"
expect_uci network.lan.ipaddr 192.168.1.1/24 "LAN default unchanged"
expect_uci dhcp.mxguest.interface mxguest "guest DHCP interface"
expect_uci dhcp.mxguest.dhcpv4 server "guest DHCPv4 server"
expect_uci dhcp.mxguest.dhcpv6 disabled "guest DHCPv6 disabled"
expect_uci dhcp.mxguest.ra disabled "guest RA disabled"
expect_uci dhcp.mxguest.ndp disabled "guest NDP disabled"
expect_uci firewall.mxguest.name mxguest "guest firewall zone name"
expect_uci firewall.mxguest.input REJECT "guest zone input REJECT"
expect_uci firewall.mxguest.forward REJECT "guest zone forward REJECT"
expect_uci_has firewall.mxguest.network mxguest "guest zone bound to mxguest network"
expect_uci_has firewall.mxguest.device br-mxguest "guest zone bound to br-mxguest device"
expect_uci firewall.mxguest_block_private.proto all "private block covers all protocols"
expect_uci firewall.mxguest_block_ipv6.proto all "IPv6 block covers all protocols"
expect_uci firewall.mxguest_wan forwarding "guest forwarding section exists"
expect_uci firewall.mxguest_wan.src mxguest "guest forwarding source"
expect_uci firewall.mxguest_wan.dest wan "guest forwarding only to wan"
expect_uci firewall.mxguest_wan.family ipv4 "guest forwarding IPv4-only"
expect_uci firewall.mxguest_dns.src mxguest "guest DNS rule source"
expect_uci firewall.mxguest_dns.family ipv4 "guest DNS rule IPv4"
expect_uci firewall.mxguest_dns.dest_port 53 "guest DNS rule port 53"
expect_uci firewall.mxguest_dns.target ACCEPT "guest DNS rule accept"
expect_uci_has firewall.mxguest_dns.proto tcp "guest DNS rule TCP"
expect_uci_has firewall.mxguest_dns.proto udp "guest DNS rule UDP"
expect_uci firewall.mxguest_dhcp.src mxguest "guest DHCP rule source"
expect_uci firewall.mxguest_dhcp.family ipv4 "guest DHCP rule IPv4"
expect_uci firewall.mxguest_dhcp.dest_port 67 "guest DHCP rule port 67"
expect_uci firewall.mxguest_dhcp.proto udp "guest DHCP rule UDP"
expect_uci firewall.mxguest_dhcp.target ACCEPT "guest DHCP rule accept"
expect_uci firewall.mxguest_block_private.src mxguest "block-private source"
expect_uci firewall.mxguest_block_private.dest wan "block-private dest wan"
expect_uci firewall.mxguest_block_private.family ipv4 "block-private IPv4"
expect_uci firewall.mxguest_block_private.target REJECT "block-private target REJECT"
for net in 0.0.0.0/8 10.0.0.0/8 100.64.0.0/10 127.0.0.0/8 169.254.0.0/16 172.16.0.0/12 192.168.0.0/16 198.18.0.0/15 224.0.0.0/4 240.0.0.0/4; do
	expect_uci_has firewall.mxguest_block_private.dest_ip "$net" "block private/upstream $net"
done
expect_uci firewall.mxguest_block_ipv6.src mxguest "IPv6 block source"
expect_uci firewall.mxguest_block_ipv6.family ipv6 "IPv6 block family"
expect_uci firewall.mxguest_block_ipv6.target REJECT "IPv6 block target REJECT"
expect_uci firewall.@zone[1].name wan "WAN zone default unchanged"
expect_uci firewall.@forwarding[0].src lan "LAN->WAN forwarding default unchanged"
expect_uci_has firewall.@forwarding[0].dest wan "LAN->WAN forwarding dest unchanged"
expect_uci dhcp.lan.dhcpv6 server "LAN DHCPv6 default unchanged"
expect_no_grep "network=lan|access from guest to lan|SSH|LuCI" "$MOCK_LOG" "no LAN/SSH/LuCI allow generated"
if "$tmp/bin/uci" -q show wireless | grep -q mxguest; then
	bad "guest prep modified wireless"
else
	ok "guest prep leaves wireless untouched"
fi

echo "== guest: duplicate subnet or existing guest section fails closed =="
reset_all
set_fresh_marker
"$tmp/bin/uci" -q set network.lan.ipaddr=192.168.77.1/24
"$tmp/bin/uci" -q commit network
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_guest_default; rc=$?
expect_eq "$rc" 1 "subnet conflict returns failure"
expect_absent "$MXOW_FRESH" "subnet conflict consumes fresh marker"
expect_absent "$MXOW_GUEST" "subnet conflict writes no guest marker"
expect_uci_missing network.mxguest "subnet conflict commits no guest interface"
expect_uci_missing firewall.mxguest "subnet conflict commits no guest zone"

reset_all
set_fresh_marker
"$tmp/bin/uci" -q set network.mxguest=interface
"$tmp/bin/uci" -q set network.mxguest.device=br-old
"$tmp/bin/uci" -q commit network
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_guest_default; rc=$?
expect_eq "$rc" 1 "existing mxguest section returns failure"
expect_absent "$MXOW_GUEST" "existing section writes no guest marker"
expect_uci network.mxguest.device br-old "existing user section left untouched"

echo "== guest: missing stock prerequisites fails closed =="
for mutation in no_wan no_dnsmasq no_wan_zone no_defaults; do
	reset_all
	set_fresh_marker
	case "$mutation" in
		no_wan) "$tmp/bin/uci" -q delete network.wan ;;
		no_dnsmasq) "$tmp/bin/uci" -q delete 'dhcp.@dnsmasq[0]' ;;
		no_wan_zone) "$tmp/bin/uci" -q set 'firewall.@zone[1].name=other' ;;
		no_defaults) "$tmp/bin/uci" -q delete 'firewall.@defaults[0]' ;;
	esac
	"$tmp/bin/uci" -q commit network
	"$tmp/bin/uci" -q commit dhcp
	"$tmp/bin/uci" -q commit firewall
	: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
	run_guest_default; rc=$?
	expect_eq "$rc" 1 "$mutation returns failure"
	expect_absent "$MXOW_GUEST" "$mutation writes no guest marker"
	expect_absent "$MXOW_FRESH" "$mutation consumes fresh marker"
	expect_uci_missing network.mxguest "$mutation commits no guest interface"
	expect_uci_missing firewall.mxguest "$mutation commits no guest zone"
done

echo "== guest: commit failure fails closed and reverts pending firewall =="
reset_all
set_fresh_marker
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
FAKE_UCI_FAIL_COMMIT=firewall run_guest_default; rc=$?
expect_eq "$rc" 1 "firewall commit failure returns failure"
expect_absent "$MXOW_GUEST" "commit failure writes no guest marker"
expect_absent "$MXOW_FRESH" "commit failure consumes fresh marker"
expect_uci_missing firewall.mxguest "commit failure leaves no guest zone committed/working"
expect_grep "^uci revert firewall$" "$FAKE_UCI_LOG" "commit failure reverts pending firewall delta"
if "$tmp/bin/uci" -q show wireless | grep -q mxguest; then
	bad "commit failure modified wireless"
else
	ok "commit failure leaves wireless untouched"
fi

echo "== restore without wireless config never applies guest/wireless =="
reset_all
: > "$MXOW_CONFIG_DIR/network"
: > "$MXOW_CONFIG_DIR/system"
"$tmp/bin/uci" -q delete wireless
"$tmp/bin/uci" -q commit wireless
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_preinit
expect_absent "$MXOW_FRESH" "restore with network/system, no wireless, makes no fresh marker"
expect_absent "$MXOW_CONFIG_DIR/wireless" "restore without wireless does not create wireless file"
run_guest_default
expect_uci_missing network.mxguest "restore without wireless gets no guest interface"
expect_uci_missing firewall.mxguest "restore without wireless gets no guest zone"
run_apply
expect_uci_missing wireless.mxguest_2g "restore without fresh marker never creates guest AP"
expect_absent "$MXOW_GUEST" "restore without wireless gets no guest marker"

# ---------------------------------------------------------------------------
echo "== wireless: clean boot applies isolated open guest AP after protection =="
setup_fresh_guest
run_apply; rc=$?
expect_eq "$rc" 0 "wireless apply returns 0"
expect_uci wireless.radio1.band 2g "radio1 remains 2.4 band"
expect_uci wireless.radio1.channel 1 "2.4 uses channel 1"
expect_uci wireless.radio1.htmode HE20 "2.4 uses HE20"
expect_uci wireless.radio1.country VN "2.4 country VN"
expect_uci wireless.radio1.disabled 0 "2.4 radio enabled"
expect_uci wireless.radio0.band 5g "radio0 remains 5 band"
expect_uci wireless.radio0.channel 36 "low-5 uses non-DFS channel 36"
expect_uci wireless.radio0.htmode HE80 "low-5 uses HE80"
expect_uci wireless.radio0.country VN "low-5 country VN"
expect_uci wireless.radio0.disabled 0 "low-5 radio enabled"
expect_uci wireless.radio2.band 5g "radio2 remains 5 band"
expect_uci wireless.radio2.channel 149 "high-5 uses preferred non-DFS channel 149"
expect_uci wireless.radio2.htmode HE80 "high-5 uses HE80"
expect_uci wireless.radio2.country VN "high-5 country VN"
expect_uci wireless.radio2.disabled 0 "high-5 radio enabled for AP"
expect_uci wireless.default_radio0.disabled 1 "default LAN AP 0 stays disabled"
expect_uci wireless.default_radio1.disabled 1 "default LAN AP 1 stays disabled"
expect_uci wireless.default_radio2.disabled 1 "default LAN AP 2 stays disabled"
expect_uci wireless.mxguest_2g.device radio1 "2.4 guest AP bound to 2.4 radio"
expect_uci wireless.mxguest_2g.network mxguest "2.4 guest AP on mxguest"
expect_uci wireless.mxguest_2g.mode ap "2.4 guest AP mode"
expect_uci wireless.mxguest_2g.ssid Linksys-MX4200 "2.4 guest SSID"
expect_uci wireless.mxguest_2g.encryption none "2.4 guest open"
expect_uci wireless.mxguest_2g.disabled 0 "2.4 guest AP enabled"
expect_uci wireless.mxguest_2g.isolate 1 "2.4 guest isolate=1"
expect_uci wireless.mxguest_2g.bridge_isolate 1 "2.4 guest bridge_isolate=1"
expect_uci wireless.mxguest_5g_low.device radio0 "low-5 guest AP bound to low-5 radio"
expect_uci wireless.mxguest_5g_low.network mxguest "low-5 guest AP on mxguest"
expect_uci wireless.mxguest_5g_low.mode ap "low-5 guest AP mode"
expect_uci wireless.mxguest_5g_low.ssid Linksys-MX4200 "low-5 guest SSID"
expect_uci wireless.mxguest_5g_low.encryption none "low-5 guest open"
expect_uci wireless.mxguest_5g_low.disabled 0 "low-5 guest AP enabled"
expect_uci wireless.mxguest_5g_low.isolate 1 "low-5 guest isolate=1"
expect_uci wireless.mxguest_5g_low.bridge_isolate 1 "low-5 guest bridge_isolate=1"
expect_uci wireless.mxguest_5g_high.device radio2 "high-5 guest AP bound to high-5 radio"
expect_uci wireless.mxguest_5g_high.network mxguest "high-5 guest AP on mxguest"
expect_uci wireless.mxguest_5g_high.mode ap "high-5 guest AP mode"
expect_uci wireless.mxguest_5g_high.ssid Linksys-MX4200 "high-5 guest SSID"
expect_uci wireless.mxguest_5g_high.encryption none "high-5 guest open"
expect_uci wireless.mxguest_5g_high.disabled 0 "high-5 guest AP enabled"
expect_uci wireless.mxguest_5g_high.isolate 1 "high-5 guest isolate=1"
expect_uci wireless.mxguest_5g_high.bridge_isolate 1 "high-5 guest bridge_isolate=1"
for sec in $(printf '%s\n' "$( "$tmp/bin/uci" -q show wireless )" | sed -n 's/^wireless\.\([^.=]*\)=wifi-iface$/\1/p'); do
	if [ "$(uci_get "wireless.$sec.disabled")" != "1" ]; then
		expect_eq "$(uci_get "wireless.$sec.mode")" ap "active iface $sec is AP (no STA/mesh)"
	fi
done
expect_eq "$(printf '%s\n' "$( "$tmp/bin/uci" -q show wireless )" | grep -c "^wireless\.mxguest_.*=wifi-iface$")" 3 "exactly three guest BSS sections"
expect_absent "$MXOW_FRESH" "fresh marker removed after successful apply"
expect_absent "$MXOW_GUEST" "guest marker removed after successful apply"
nft_line=$(grep -n '^nft list chain inet fw4 forward_mxguest$' "$MOCK_LOG" | head -1 | cut -d: -f1)
commit_line=$(grep -n '^uci commit wireless$' "$MOCK_LOG" | head -1 | cut -d: -f1)
reload_line=$(grep -n '^ubus call network reload$' "$MOCK_LOG" | head -1 | cut -d: -f1)
[ -n "$nft_line" ] && [ -n "$commit_line" ] && [ "$nft_line" -lt "$commit_line" ] &&
	ok "firewall verified before wireless commit" || bad "firewall verification not before commit (nft=$nft_line commit=$commit_line)"
[ -n "$commit_line" ] && [ -n "$reload_line" ] && [ "$commit_line" -lt "$reload_line" ] &&
	ok "network reload only after wireless commit" || bad "reload not after commit (commit=$commit_line reload=$reload_line)"
expect_no_grep '^(modprobe|reboot|wifi |/etc/init.d/nss)' "$MOCK_LOG" "no NSS restart, modprobe or reboot"

echo "== wireless: selects by band/channel, not by radio number/path/MAC =="
reset_all
"$tmp/bin/uci" -q delete wireless
"$tmp/bin/uci" -q set wireless.wifiA=wifi-device
"$tmp/bin/uci" -q set wireless.wifiA.type=mac80211
"$tmp/bin/uci" -q set wireless.wifiA.path=platform/fake/high
"$tmp/bin/uci" -q set wireless.wifiA.band=5g
"$tmp/bin/uci" -q set wireless.wifiA.channel=100
"$tmp/bin/uci" -q set wireless.wifiA.htmode=HE80
"$tmp/bin/uci" -q set wireless.defaultA=wifi-iface
"$tmp/bin/uci" -q set wireless.defaultA.device=wifiA
"$tmp/bin/uci" -q set wireless.defaultA.network=lan
"$tmp/bin/uci" -q set wireless.defaultA.disabled=1
"$tmp/bin/uci" -q set wireless.wifiB=wifi-device
"$tmp/bin/uci" -q set wireless.wifiB.type=mac80211
"$tmp/bin/uci" -q set wireless.wifiB.path=platform/fake/24
"$tmp/bin/uci" -q set wireless.wifiB.band=2g
"$tmp/bin/uci" -q set wireless.wifiB.channel=6
"$tmp/bin/uci" -q set wireless.wifiB.htmode=HE20
"$tmp/bin/uci" -q set wireless.defaultB=wifi-iface
"$tmp/bin/uci" -q set wireless.defaultB.device=wifiB
"$tmp/bin/uci" -q set wireless.defaultB.network=lan
"$tmp/bin/uci" -q set wireless.defaultB.disabled=1
"$tmp/bin/uci" -q set wireless.wifiC=wifi-device
"$tmp/bin/uci" -q set wireless.wifiC.type=mac80211
"$tmp/bin/uci" -q set wireless.wifiC.path=platform/fake/low
"$tmp/bin/uci" -q set wireless.wifiC.band=5g
"$tmp/bin/uci" -q set wireless.wifiC.channel=40
"$tmp/bin/uci" -q set wireless.wifiC.htmode=HE80
"$tmp/bin/uci" -q set wireless.defaultC=wifi-iface
"$tmp/bin/uci" -q set wireless.defaultC.device=wifiC
"$tmp/bin/uci" -q set wireless.defaultC.network=lan
"$tmp/bin/uci" -q set wireless.defaultC.disabled=1
"$tmp/bin/uci" -q commit wireless
set_fresh_marker
run_guest_default || bad "permuted setup guest prep failed"
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_apply; rc=$?
expect_eq "$rc" 0 "permuted apply returns 0"
expect_uci wireless.wifiB.channel 1 "2.4 selected by band, channel normalized to 1"
expect_uci wireless.wifiB.htmode HE20 "2.4 selected by band HE20"
expect_uci wireless.wifiB.country VN "2.4 selected by band country VN"
expect_uci wireless.wifiB.disabled 0 "2.4 selected radio enabled"
expect_uci wireless.wifiC.channel 36 "low-5 selected by non-DFS channel, normalized to 36"
expect_uci wireless.wifiC.htmode HE80 "low-5 selected by channel HE80"
expect_uci wireless.wifiC.country VN "low-5 selected by channel country VN"
expect_uci wireless.wifiC.disabled 0 "low-5 selected radio enabled"
expect_uci wireless.wifiA.channel 149 "high-5 selected by channel 100 uses preferred 149"
expect_uci wireless.wifiA.htmode HE80 "high-5 selected by channel 100 HE80"
expect_uci wireless.wifiA.country VN "high-5 selected by channel 100 country VN"
expect_uci wireless.wifiA.disabled 0 "high-5 radio selected by channel 100 enabled"
expect_uci wireless.mxguest_2g.device wifiB "guest 2.4 points at selected 2g radio"
expect_uci wireless.mxguest_5g_low.device wifiC "guest low-5 points at selected low-5 radio"
expect_uci wireless.mxguest_5g_high.device wifiA "guest high-5 points at selected high-5 radio"
expect_uci_missing wireless.mxguest_2g.macaddr "no MAC hardcoded on 2.4 guest"
expect_uci_missing wireless.mxguest_5g_low.macaddr "no MAC hardcoded on low-5 guest"
expect_uci_missing wireless.mxguest_5g_high.macaddr "no MAC hardcoded on high-5 guest"

echo "== wireless: late radio detection stays pending then hotplug applies once =="
reset_all
"$tmp/bin/uci" -q delete wireless
"$tmp/bin/uci" -q set wireless.radioH=wifi-device
"$tmp/bin/uci" -q set wireless.radioH.type=mac80211
"$tmp/bin/uci" -q set wireless.radioH.band=5g
"$tmp/bin/uci" -q set wireless.radioH.channel=100
"$tmp/bin/uci" -q set wireless.radioH.htmode=HE80
"$tmp/bin/uci" -q set wireless.defaultH=wifi-iface
"$tmp/bin/uci" -q set wireless.defaultH.device=radioH
"$tmp/bin/uci" -q set wireless.defaultH.network=lan
"$tmp/bin/uci" -q set wireless.defaultH.disabled=1
"$tmp/bin/uci" -q set wireless.radioG=wifi-device
"$tmp/bin/uci" -q set wireless.radioG.type=mac80211
"$tmp/bin/uci" -q set wireless.radioG.band=2g
"$tmp/bin/uci" -q set wireless.radioG.channel=1
"$tmp/bin/uci" -q set wireless.radioG.htmode=HE20
"$tmp/bin/uci" -q set wireless.defaultG=wifi-iface
"$tmp/bin/uci" -q set wireless.defaultG.device=radioG
"$tmp/bin/uci" -q set wireless.defaultG.network=lan
"$tmp/bin/uci" -q set wireless.defaultG.disabled=1
"$tmp/bin/uci" -q commit wireless
set_fresh_marker
run_guest_default || bad "late-detect setup guest prep failed"
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_apply; rc=$?
expect_eq "$rc" 0 "partial radios return pending without error"
expect_uci_missing wireless.mxguest_2g "partial radios commit no 2.4 guest AP"
expect_uci_missing wireless.mxguest_5g_low "partial radios commit no 5 guest AP"
expect_present "$MXOW_FRESH" "partial radios keep fresh marker"
expect_present "$MXOW_GUEST" "partial radios keep guest marker"
expect_no_grep '^uci commit wireless$' "$FAKE_UCI_LOG" "partial radios do not commit wireless"
run_hotplug add
expect_uci_missing wireless.mxguest_2g "hotplug with partial radios still does not commit"
expect_present "$MXOW_FRESH" "hotplug partial radios keep fresh marker"
# Late low-5 radio appears (the hotplug 10-wifi-detect equivalent ran first).
"$tmp/bin/uci" -q set wireless.radioL=wifi-device
"$tmp/bin/uci" -q set wireless.radioL.type=mac80211
"$tmp/bin/uci" -q set wireless.radioL.band=5g
"$tmp/bin/uci" -q set wireless.radioL.channel=36
"$tmp/bin/uci" -q set wireless.radioL.htmode=HE80
"$tmp/bin/uci" -q set wireless.defaultL=wifi-iface
"$tmp/bin/uci" -q set wireless.defaultL.device=radioL
"$tmp/bin/uci" -q set wireless.defaultL.network=lan
"$tmp/bin/uci" -q set wireless.defaultL.disabled=1
"$tmp/bin/uci" -q commit wireless
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_hotplug remove
expect_uci_missing wireless.mxguest_2g "hotplug remove does not apply"
run_hotplug add; rc=$?
expect_eq "$rc" 0 "late hotplug apply returns 0"
expect_uci wireless.mxguest_2g.device radioG "late 2.4 AP bound to existing 2.4 radio"
expect_uci wireless.mxguest_5g_low.device radioL "late low-5 AP bound to newly detected low-5 radio"
expect_uci wireless.mxguest_5g_high.device radioH "late high-5 AP bound to existing high-5 radio"
expect_uci wireless.radioL.channel 36 "late low-5 channel 36"
expect_uci wireless.radioL.htmode HE80 "late low-5 HE80"
expect_uci wireless.radioL.country VN "late low-5 country VN"
expect_uci wireless.radioG.channel 1 "existing 2.4 channel 1"
expect_uci wireless.radioH.channel 149 "late high-5 channel 149"
expect_uci wireless.radioH.htmode HE80 "late high-5 HE80"
expect_uci wireless.radioH.country VN "late high-5 country VN"
expect_uci wireless.radioH.disabled 0 "late high-5 enabled for AP"
expect_absent "$MXOW_FRESH" "late apply removes fresh marker"
expect_grep '^uci commit wireless$' "$FAKE_UCI_LOG" "late apply commits wireless once"
run_hotplug add
expect_eq "$(grep -c '^uci commit wireless$' "$FAKE_UCI_LOG")" 1 "second hotplug adds no duplicate wireless commit"

echo "== wireless: high-5 late also stays pending until all three radio roles exist =="
reset_all
"$tmp/bin/uci" -q delete wireless
"$tmp/bin/uci" -q set wireless.radioG=wifi-device
"$tmp/bin/uci" -q set wireless.radioG.type=mac80211
"$tmp/bin/uci" -q set wireless.radioG.band=2g
"$tmp/bin/uci" -q set wireless.radioG.channel=1
"$tmp/bin/uci" -q set wireless.radioG.htmode=HE20
"$tmp/bin/uci" -q set wireless.defaultG=wifi-iface
"$tmp/bin/uci" -q set wireless.defaultG.device=radioG
"$tmp/bin/uci" -q set wireless.defaultG.network=lan
"$tmp/bin/uci" -q set wireless.defaultG.disabled=1
"$tmp/bin/uci" -q set wireless.radioL=wifi-device
"$tmp/bin/uci" -q set wireless.radioL.type=mac80211
"$tmp/bin/uci" -q set wireless.radioL.band=5g
"$tmp/bin/uci" -q set wireless.radioL.channel=36
"$tmp/bin/uci" -q set wireless.radioL.htmode=HE80
"$tmp/bin/uci" -q set wireless.defaultL=wifi-iface
"$tmp/bin/uci" -q set wireless.defaultL.device=radioL
"$tmp/bin/uci" -q set wireless.defaultL.network=lan
"$tmp/bin/uci" -q set wireless.defaultL.disabled=1
"$tmp/bin/uci" -q commit wireless
set_fresh_marker
run_guest_default || bad "late-high setup guest prep failed"
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_apply; rc=$?
expect_eq "$rc" 0 "two radios (2g+low5) return pending without error"
expect_present "$MXOW_FRESH" "two radios keep fresh marker"
expect_uci_missing wireless.mxguest_2g "two radios commit no 2.4 guest AP"
expect_uci_missing wireless.mxguest_5g_low "two radios commit no low-5 guest AP"
expect_no_grep '^uci commit wireless$' "$FAKE_UCI_LOG" "two radios do not commit wireless"
"$tmp/bin/uci" -q set wireless.radioH=wifi-device
"$tmp/bin/uci" -q set wireless.radioH.type=mac80211
"$tmp/bin/uci" -q set wireless.radioH.band=5g
"$tmp/bin/uci" -q set wireless.radioH.channel=100
"$tmp/bin/uci" -q set wireless.radioH.htmode=HE80
"$tmp/bin/uci" -q set wireless.defaultH=wifi-iface
"$tmp/bin/uci" -q set wireless.defaultH.device=radioH
"$tmp/bin/uci" -q set wireless.defaultH.network=lan
"$tmp/bin/uci" -q set wireless.defaultH.disabled=1
"$tmp/bin/uci" -q commit wireless
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_hotplug add; rc=$?
expect_eq "$rc" 0 "late high-5 hotplug returns 0"
expect_uci wireless.mxguest_2g.device radioG "three radios bind 2.4 guest AP"
expect_uci wireless.mxguest_5g_low.device radioL "three radios bind low-5 guest AP"
expect_uci wireless.mxguest_5g_high.device radioH "three radios bind high-5 guest AP"
expect_uci wireless.radioH.channel 149 "late high-5 uses preferred channel 149"
expect_uci wireless.radioH.htmode HE80 "late high-5 uses HE80"
expect_uci wireless.radioH.country VN "late high-5 country VN"
expect_absent "$MXOW_FRESH" "late high-5 apply removes fresh marker"
expect_grep '^uci commit wireless$' "$FAKE_UCI_LOG" "late high-5 apply commits wireless once"

echo "== wireless: empty/missing wireless config stays pending =="
setup_fresh_guest
"$tmp/bin/uci" -q delete wireless
"$tmp/bin/uci" -q commit wireless
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_apply; rc=$?
expect_eq "$rc" 0 "empty wireless returns pending"
expect_present "$MXOW_FRESH" "empty wireless keeps fresh marker"
expect_no_grep '^uci commit wireless$' "$FAKE_UCI_LOG" "empty wireless does not commit wireless"

echo "== wireless: open LAN AP or existing guest section fails closed =="
setup_fresh_guest
"$tmp/bin/uci" -q set wireless.default_radio1.disabled=0
"$tmp/bin/uci" -q commit wireless
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_apply; rc=$?
expect_eq "$rc" 1 "active LAN iface fails closed"
expect_absent "$MXOW_FRESH" "active LAN failure consumes fresh marker"
expect_uci_missing wireless.mxguest_2g "active LAN failure commits no guest AP"
expect_uci_missing wireless.mxguest_5g_low "active LAN failure commits no 5 guest AP"
expect_uci wireless.radio0.country "" "active LAN failure does not edit radios"
expect_uci wireless.radio1.channel 1 "active LAN failure leaves radio channel unchanged"
expect_no_grep '^uci commit wireless$' "$FAKE_UCI_LOG" "active LAN failure does not commit wireless"
expect_no_grep '^ubus call network reload$' "$MOCK_LOG" "active LAN failure does not reload network"

setup_fresh_guest
"$tmp/bin/uci" -q set wireless.mxguest_2g=wifi-iface
"$tmp/bin/uci" -q set wireless.mxguest_2g.device=radio1
"$tmp/bin/uci" -q set wireless.mxguest_2g.disabled=1
"$tmp/bin/uci" -q commit wireless
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_apply; rc=$?
expect_eq "$rc" 1 "pre-existing guest section fails closed"
expect_absent "$MXOW_FRESH" "existing guest section consumes fresh marker"
expect_no_grep '^uci commit wireless$' "$FAKE_UCI_LOG" "existing guest section makes no wireless commit"
expect_uci_missing wireless.mxguest_5g_low "existing guest section makes no second guest AP"

echo "== wireless: missing guest/firewall prerequisites fails closed =="
for mutation in bad_forward missing_dns bad_subnet missing_guest_marker wrong_zone; do
	setup_fresh_guest
	case "$mutation" in
		bad_forward)
			"$tmp/bin/uci" -q set firewall.mxguest.forward=ACCEPT
			"$tmp/bin/uci" -q commit firewall ;;
		missing_dns)
			"$tmp/bin/uci" -q delete firewall.mxguest_dns
			"$tmp/bin/uci" -q commit firewall ;;
		bad_subnet)
			"$tmp/bin/uci" -q set network.mxguest.ipaddr=192.168.78.1/24
			"$tmp/bin/uci" -q commit network ;;
		missing_guest_marker)
			rm -f "$MXOW_GUEST" ;;
		wrong_zone)
			"$tmp/bin/uci" -q set firewall.mxguest.network=lan
			"$tmp/bin/uci" -q commit firewall ;;
	esac
	: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
	run_apply; rc=$?
	expect_eq "$rc" 1 "$mutation fails closed"
	expect_absent "$MXOW_FRESH" "$mutation consumes fresh marker"
	expect_uci_missing wireless.mxguest_2g "$mutation commits no 2.4 guest AP"
	expect_uci_missing wireless.mxguest_5g_low "$mutation commits no 5 guest AP"
	expect_no_grep '^uci commit wireless$' "$FAKE_UCI_LOG" "$mutation does not commit wireless"
	expect_no_grep '^ubus call network reload$' "$MOCK_LOG" "$mutation does not reload network"
done

echo "== wireless: fw4 inactive or missing guest rules fails closed =="
for mode in inactive missing_rule; do
	setup_fresh_guest
	export MOCK_NFT_MODE="$mode"
	: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
	run_apply; rc=$?
	expect_eq "$rc" 1 "fw4 $mode fails closed"
	expect_absent "$MXOW_FRESH" "fw4 $mode consumes fresh marker"
	expect_uci_missing wireless.mxguest_2g "fw4 $mode commits no 2.4 guest AP"
	expect_uci_missing wireless.mxguest_5g_low "fw4 $mode commits no 5 guest AP"
	expect_no_grep '^uci commit wireless$' "$FAKE_UCI_LOG" "fw4 $mode does not commit wireless"
	expect_no_grep '^ubus call network reload$' "$MOCK_LOG" "fw4 $mode does not reload network"
done

echo "== wireless: netifd not ready stays pending, then init/hotplug can apply =="
setup_fresh_guest
export MOCK_NETIFD_READY=0
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_apply; rc=$?
expect_eq "$rc" 0 "netifd not ready returns pending"
expect_present "$MXOW_FRESH" "netifd pending keeps fresh marker"
expect_no_grep '^uci commit wireless$' "$FAKE_UCI_LOG" "netifd pending commits no wireless"
export MOCK_NETIFD_READY=1
run_init_start; rc=$?
expect_eq "$rc" 0 "init start returns 0"
expect_uci wireless.mxguest_2g.device radio1 "init start applies 2.4 guest AP"
expect_uci wireless.mxguest_5g_low.device radio0 "init start applies low-5 guest AP"
expect_uci wireless.mxguest_5g_high.device radio2 "init start applies high-5 guest AP"
expect_absent "$MXOW_FRESH" "init start removes fresh marker"
expect_grep '^ubus call network reload$' "$MOCK_LOG" "init start reloads network"
expect_grep '^START=21$' "$INIT" "init service is ordered after S20network"

echo "== wireless: commit failure reverts wireless and fails closed =="
setup_fresh_guest
commit_before=$(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(json.dumps(d["committed"]["wireless"],sort_keys=True))' "$FAKE_UCI_STATE")
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
FAKE_UCI_FAIL_COMMIT=wireless run_apply; rc=$?
expect_eq "$rc" 1 "wireless commit failure returns failure"
expect_absent "$MXOW_FRESH" "wireless commit failure consumes fresh marker"
expect_absent "$MXOW_GUEST" "wireless commit failure consumes guest marker"
expect_grep '^uci revert wireless$' "$FAKE_UCI_LOG" "wireless commit failure reverts pending delta"
expect_no_grep '^ubus call network reload$' "$MOCK_LOG" "wireless commit failure does not reload network"
expect_uci_missing wireless.mxguest_2g "wireless commit failure leaves no 2.4 guest AP pending"
expect_uci_missing wireless.mxguest_5g_low "wireless commit failure leaves no 5 guest AP pending"
commit_after=$(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(json.dumps(d["committed"]["wireless"],sort_keys=True))' "$FAKE_UCI_STATE")
expect_eq "$commit_after" "$commit_before" "wireless commit failure preserves committed wireless config"

echo "== reboot/disabled/custom: marker gone and choice is never overridden =="
setup_fresh_guest
run_apply || bad "setup normal apply failed"
# User changes choice after first boot.
"$tmp/bin/uci" -q set wireless.mxguest_2g.disabled=1
"$tmp/bin/uci" -q set wireless.mxguest_5g_low.disabled=1
"$tmp/bin/uci" -q set wireless.mxguest_5g_high.disabled=1
"$tmp/bin/uci" -q set wireless.mxguest_5g_low.ssid=MyPrivateGuest
"$tmp/bin/uci" -q set wireless.radio1.channel=11
"$tmp/bin/uci" -q commit wireless
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
for cfg in network system wireless; do : > "$MXOW_CONFIG_DIR/$cfg"; done
run_preinit
expect_absent "$MXOW_FRESH" "reboot with existing configs creates no fresh marker"
run_guest_default
run_apply
expect_uci wireless.mxguest_2g.disabled 1 "reboot leaves user-disabled 2.4 guest AP disabled"
expect_uci wireless.mxguest_5g_low.disabled 1 "reboot leaves user-disabled low-5 guest AP disabled"
expect_uci wireless.mxguest_5g_high.disabled 1 "reboot leaves user-disabled high-5 guest AP disabled"
expect_uci wireless.mxguest_5g_low.ssid MyPrivateGuest "reboot keeps custom SSID"
expect_uci wireless.radio1.channel 11 "reboot keeps user channel choice"
expect_absent "$MXOW_GUEST" "reboot with no fresh marker writes no marker"
expect_no_grep '^uci commit wireless$' "$FAKE_UCI_LOG" "reboot makes no wireless commit"
expect_no_grep '^uci set ' "$FAKE_UCI_LOG" "reboot makes no UCI changes"

echo "== restore preserved config: sysupgrade archive + custom wireless untouched =="
reset_all
for cfg in network system wireless; do : > "$MXOW_CONFIG_DIR/$cfg"; done
: > "$MXOW_RESTORE_TGZ"
# Simulate a preserved custom wireless choice (even though backup is still pending).
"$tmp/bin/uci" -q set wireless.default_radio0.disabled=0
"$tmp/bin/uci" -q set wireless.default_radio0.ssid=MyHome
"$tmp/bin/uci" -q commit wireless
before=$(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(json.dumps(d["committed"]["wireless"],sort_keys=True))' "$FAKE_UCI_STATE")
: > "$MOCK_LOG"; : > "$FAKE_UCI_LOG"
run_preinit
run_guest_default
run_apply
after=$(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(json.dumps(d["committed"]["wireless"],sort_keys=True))' "$FAKE_UCI_STATE")
expect_eq "$after" "$before" "restore leaves preserved wireless exactly unchanged"
expect_absent "$MXOW_FRESH" "restore writes no fresh marker"
expect_absent "$MXOW_GUEST" "restore writes no guest marker"
expect_no_grep '^uci commit ' "$FAKE_UCI_LOG" "restore makes no UCI commit at all"
expect_no_grep '^ubus call network reload$' "$MOCK_LOG" "restore makes no network reload"

if (( failures > 0 )); then
	echo "OPENWIFI MOCK FAILED: $failures failure(s)" >&2
	exit 1
fi
echo "OPENWIFI MOCK OK: fresh preinit marker, guest isolation, wireless apply ordering, late detection, restore/reboot no-op, fail-closed conflicts"