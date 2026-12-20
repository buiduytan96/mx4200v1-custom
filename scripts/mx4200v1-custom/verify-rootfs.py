#!/usr/bin/env python3
"""Verify the built MX4200v1 squashfs rootfs without hardware."""
import os
import re
import sys

root = ""
errors = []


def require_file(rel, executable=False):
    path = os.path.join(root, rel)
    if not os.path.isfile(path):
        errors.append(f"missing file: /{rel}")
        return None
    if executable and not os.access(path, os.X_OK):
        errors.append(f"not executable: /{rel}")
    return path


def require_symlink(rel, target_rel, executable=False):
    path = os.path.join(root, rel)
    if not os.path.lexists(path):
        errors.append(f"missing symlink: /{rel}")
        return None
    if not os.path.islink(path):
        errors.append(f"not a symlink: /{rel}")
        return None
    target = os.readlink(path)
    if target.startswith("/"):
        resolved = target.lstrip("/")
    else:
        resolved = os.path.normpath(os.path.join(os.path.dirname(rel), target))
    if resolved != target_rel:
        errors.append(f"symlink /{rel} -> {target} != /{target_rel}")
        return None
    real = os.path.join(root, target_rel)
    if not os.path.isfile(real):
        errors.append(f"symlink target missing: /{target_rel}")
        return None
    if executable and not os.access(real, os.X_OK):
        errors.append(f"symlink target not executable: /{target_rel}")
        return None
    return real


def parse_uci(rel):
    """Parse the UCI subset used by package config files (comments ignored)."""
    path = require_file(rel)
    sections = []
    if not path:
        return sections
    cur = None
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        for raw in fh:
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            m = re.match(r"^config\s+(\S+)(?:\s+['\"]?([^'\"\s]+)['\"]?)?", line)
            if m:
                cur = {"type": m.group(1), "name": m.group(2), "options": {}, "lists": {}}
                sections.append(cur)
                continue
            m = re.match(r"^option\s+(\S+)\s+(.*)$", line)
            if m and cur is not None:
                val = m.group(2).strip()
                if len(val) >= 2 and val[0] == val[-1] and val[0] in "'\"":
                    val = val[1:-1]
                cur["options"][m.group(1)] = val
                continue
            m = re.match(r"^list\s+(\S+)\s+(.*)$", line)
            if m and cur is not None:
                val = m.group(2).strip()
                if len(val) >= 2 and val[0] == val[-1] and val[0] in "'\"":
                    val = val[1:-1]
                cur["lists"].setdefault(m.group(1), []).append(val)
    return sections


def find_section(sections, stype, name=None):
    for sec in sections:
        if sec["type"] == stype and (name is None or sec["name"] == name):
            return sec
    return None


def expect(cond, msg):
    if not cond:
        errors.append(msg)


def parse_release(rel):
    path = require_file(rel)
    values = {}
    if not path:
        return values
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        for raw in fh:
            m = re.match(r"^([A-Z_]+)=(.*)$", raw.strip())
            if not m:
                continue
            val = m.group(2).strip()
            if len(val) >= 2 and val[0] == val[-1] and val[0] in "'\"":
                val = val[1:-1]
            values[m.group(1)] = val
    return values


def active_sshd_options(root_dir):
    """Return active sshd_config directives from the main file and drop-ins."""
    opts = {}
    paths = ["etc/ssh/sshd_config"]
    dropin_dir = os.path.join(root_dir, "etc/ssh/sshd_config.d")
    if os.path.isdir(dropin_dir):
        for name in sorted(os.listdir(dropin_dir)):
            if name.endswith(".conf"):
                paths.append(f"etc/ssh/sshd_config.d/{name}")
    for rel in paths:
        path = os.path.join(root_dir, rel)
        if not os.path.isfile(path):
            continue
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            for raw in fh:
                line = raw.strip()
                if not line or line.startswith("#"):
                    continue
                parts = line.split(None, 1)
                key = parts[0].lower()
                val = parts[1].strip() if len(parts) > 1 else ""
                opts.setdefault(key, val)
    return opts


def main():
    global root, errors
    root = sys.argv[1] if len(sys.argv) > 1 else ""
    expected_revision = sys.argv[2] if len(sys.argv) > 2 else ""
    errors = []
    if not root or not os.path.isdir(root):
        print("rootfs directory missing", file=sys.stderr)
        raise SystemExit(1)

    # Required services and binaries.
    for rel, exe in [
        ("etc/init.d/zram", True),
        ("etc/init.d/sqm", True),
        ("etc/init.d/pbr", True),
        ("etc/init.d/adblock-fast", True),
        ("etc/init.d/qca-ppe-qos", True),
        ("etc/init.d/nss-wifi", True),
        ("etc/init.d/sshd", True),
        ("etc/uci-defaults/99-flow-offload", False),
        ("etc/uci-defaults/99-mx4200v1-custom", True),
        ("etc/config/nss-wifi", False),
        ("etc/config/qca-ppe-qos", False),
        ("etc/config/sqm", False),
        ("etc/config/pbr", False),
        ("etc/config/adblock-fast", False),
        ("etc/config/uhttpd", False),
        ("etc/config/rpcd", False),
        ("lib/mx4dbg.sh", False),
        ("lib/mx4200v1-openwifi.sh", False),
        ("lib/preinit/81_mx4200v1_openwifi", False),
        ("etc/uci-defaults/98-mx4200v1-openwifi", True),
        ("etc/init.d/mx4200v1-openwifi", True),
        ("etc/hotplug.d/ieee80211/90-mx4200v1-openwifi", True),
        ("usr/sbin/mx4dbg-snapshot", True),
        ("etc/rc.local", False),
        ("etc/ssh/sshd_config", False),
        ("usr/sbin/sshd", True),
        ("usr/bin/openssl", True),
        ("lib/libustream-ssl.so", False),
        ("lib/upgrade/keep-apk-conffiles.sh", False),
        ("sbin/sysupgrade", False),
        ("lib/upgrade/platform.sh", False),
        ("lib/firmware/qca-nss0-retail-12.5.bin", False),
        ("lib/firmware/qca-nss0-retail-11.4.bin", False),
        ("lib/firmware/qca-nss0-retail.bin", False),
        ("usr/share/luci/menu.d/luci-app-qca-ppe-qos.json", False),
        ("usr/share/luci/menu.d/luci-app-sqm.json", False),
        ("usr/share/luci/menu.d/luci-app-pbr.json", False),
        ("usr/share/luci/menu.d/luci-app-adblock-fast.json", False),
        ("www/luci-static/resources/view/network/qca-ppe-qos.js", False),
    ]:
        require_file(rel, exe)

    # Actual package database inside the image (the bin/*.manifest generated
    # by OpenWrt omits per-device extra packages).
    apk_db = require_file("lib/apk/db/installed")
    installed_pkgs = set()
    if apk_db:
        with open(apk_db, "r", encoding="utf-8", errors="replace") as fh:
            for raw in fh:
                if raw.startswith("P:"):
                    installed_pkgs.add(raw[2:].strip())
    for pkg in [
        "nss-firmware", "nss-firmware-ipq807x", "kmod-nss-wifi-drv",
        "qca-ppe-qos", "luci-app-qca-ppe-qos", "sqm-scripts", "luci-app-sqm",
        "adblock-fast", "luci-app-adblock-fast", "pbr", "luci-app-pbr",
        "luci", "luci-ssl-openssl", "uhttpd", "openssh-server",
        "openssh-keygen", "openssl-util", "libustream-openssl20201210",
        "zram-swap", "kmod-zram", "kmod-nft-offload",
        "ipq-wifi-linksys_mx4200", "kmod-hci-uart", "kmod-leds-pca963x",
        "logd", "ubox", "rpcd-mod-file", "luci-base", "luci-mod-status",
    ]:
        expect(pkg in installed_pkgs, f"package not installed in rootfs: {pkg}")

    # NSS Wi-Fi: original Julius stack, enabled with firmware 12.5.
    nss = parse_uci("etc/config/nss-wifi")
    sec = find_section(nss, "general")
    expect(sec is not None and sec["options"].get("offload") == "1",
           "nss-wifi.general.offload must be 1")
    expect(sec is not None and sec["options"].get("firmware") == "12.5",
           "nss-wifi.general.firmware must be 12.5")

    # PPE hardware QoS: shipped enabled, DNS rule active, other examples off.
    qos = parse_uci("etc/config/qca-ppe-qos")
    sec = find_section(qos, "global")
    expect(sec is not None and sec["options"].get("enabled") == "1",
           "qca-ppe-qos.global.enabled must be 1")
    for rule in [s for s in qos if s["type"] == "rule"]:
        enabled = rule["options"].get("enabled", "0")
        name = rule["options"].get("name", "?")
        if name == "DNS":
            expect(enabled == "1", "qca-ppe-qos DNS rule must be enabled")
        else:
            expect(enabled == "0", f"qca-ppe-qos example rule {name!r} must stay disabled")

    # SQM: the feed ships one stock queue named 'eth1'. It must be CAKE and
    # disabled, pointing at piece_of_cake.qos until the first-boot overlay.
    sqm = parse_uci("etc/config/sqm")
    sec = find_section(sqm, "queue", "eth1")
    expect(sec is not None, "missing stock sqm queue named 'eth1'")
    if sec is not None:
        expect(sec["options"].get("enabled") == "0",
               "sqm.eth1 must ship disabled")
        expect(sec["options"].get("qdisc") == "cake",
               "sqm.eth1 qdisc must be cake")
        expect(sec["options"].get("script") == "piece_of_cake.qos",
               "stock sqm.eth1 script must be piece_of_cake.qos before first-boot overlay")

    overlay = require_file("etc/uci-defaults/99-mx4200v1-custom")
    if overlay:
        text = open(overlay, encoding="utf-8").read()
        expect("sqm.eth1.script" in text, "first-boot overlay must target sqm.eth1")
        expect("ppe_cake.qos" in text, "first-boot overlay must select ppe_cake.qos")
        expect("redirect_https" in text, "first-boot overlay must enable uhttpd HTTPS redirect")
        expect("mx4dbg UCI_" in text, "debug overlay must emit MX4DBG UCI events")

    # Optional services: every shipped switch/rule/list must default to disabled.
    ab = parse_uci("etc/config/adblock-fast")
    sec = find_section(ab, "adblock-fast", "config")
    expect(sec is not None and sec["options"].get("enabled") == "0",
           "adblock-fast.config.enabled must be 0")
    for item in [s for s in ab if s["type"] == "file_url"]:
        expect(item["options"].get("enabled", "0") == "0",
               f"adblock-fast list {item['options'].get('name', '?')!r} must be disabled")

    pbr = parse_uci("etc/config/pbr")
    sec = find_section(pbr, "pbr", "config")
    expect(sec is not None and sec["options"].get("enabled") == "0",
           "pbr.config.enabled must be 0")
    for item in [s for s in pbr if s["type"] in ("include", "dns_policy", "policy")]:
        expect(item["options"].get("enabled", "0") == "0",
               f"pbr {item['type']} {item['options'].get('name', '?')!r} must be disabled")

    # uhttpd: HTTPS listener must be a real parsed list/option, not a comment,
    # and stock redirect_https must be 0 until the first-boot overlay.
    uhttpd = parse_uci("etc/config/uhttpd")
    main_sec = find_section(uhttpd, "uhttpd", "main")
    expect(main_sec is not None, "missing uhttpd main section")
    if main_sec is not None:
        listeners = list(main_sec["lists"].get("listen_https", []))
        if "listen_https" in main_sec["options"]:
            listeners.append(main_sec["options"]["listen_https"])
        listeners = [v.strip() for v in listeners if v.strip()]
        expect(len(listeners) > 0 and any(":" in v for v in listeners),
               "uhttpd main has no active listen_https listener")
        expect(main_sec["options"].get("redirect_https") == "0",
               "stock uhttpd.redirect_https must be 0 before first-boot overlay")
        expect(main_sec["options"].get("cert") == "/etc/uhttpd.crt" and
               main_sec["options"].get("key") == "/etc/uhttpd.key",
               "uhttpd cert/key paths must match first-boot generation paths")

    # OpenSSH defaults: no root password login or empty-password login.
    sshd_opts = active_sshd_options(root)
    permit_root = sshd_opts.get("permitrootlogin", "prohibit-password").lower()
    expect(permit_root in ("prohibit-password", "no", "forced-commands-only"),
           f"sshd PermitRootLogin must not allow passwords (got {permit_root!r})")
    permit_empty = sshd_opts.get("permitemptypasswords", "no").lower()
    expect(permit_empty == "no",
           f"sshd PermitEmptyPasswords must be no (got {permit_empty!r})")

    rpcd = parse_uci("etc/config/rpcd")
    login = next((s for s in rpcd if s["type"] == "login" and
                  s["options"].get("username") == "root"), None)
    expect(login is not None and login["options"].get("password") == "$p$root",
           "rpcd root login must reference system shadow (password '$p$root')")

    # Build label and revision inside the image. /etc/openwrt_version is
    # VERSION_CODE (falling back to REVISION), not VERSION_NUMBER.
    relmap = parse_release("etc/openwrt_release")
    expect(relmap.get("DISTRIB_ID") == "OpenWrt-MX4200v1-Debug", "wrong DISTRIB_ID")
    expect(relmap.get("DISTRIB_RELEASE") == "debug-1.0", "wrong DISTRIB_RELEASE")
    expect(relmap.get("DISTRIB_TARGET") == "qualcommax/ipq807x", "wrong DISTRIB_TARGET")
    revision = relmap.get("DISTRIB_REVISION", "")
    expect(bool(revision), "DISTRIB_REVISION is empty")
    ver = require_file("etc/openwrt_version")
    if ver:
        embedded_rev = open(ver, encoding="utf-8").read().strip()
        expect(bool(embedded_rev), "/etc/openwrt_version is empty")
        expect(embedded_rev == revision,
               f"/etc/openwrt_version {embedded_rev!r} != DISTRIB_REVISION {revision!r}")
        if expected_revision:
            expect(embedded_rev == expected_revision,
                   f"/etc/openwrt_version {embedded_rev!r} != metadata revision {expected_revision!r}")

    # Stock OpenWrt root shadow field stays empty (no baked password); thereby
    # LuCI/rpcd can initialize the admin account over LAN on first boot.
    shadow = require_file("etc/shadow")
    root_line = None
    if shadow:
        for line in open(shadow, encoding="utf-8", errors="replace"):
            parts = line.rstrip("\n").split(":")
            if parts and parts[0] == "root":
                root_line = parts
                break
        expect(root_line is not None, "root entry missing from /etc/shadow")
        if root_line is not None:
            pw = root_line[1] if len(root_line) > 1 else ""
            expect(pw == "",
                   "root password field must stay stock-empty (no baked hash)")

    # keep-apk-conffiles.sh hook must be installed and register its function.
    hook = require_file("lib/upgrade/keep-apk-conffiles.sh")
    if hook:
        htext = open(hook, encoding="utf-8").read()
        expect("keep_apk_conffiles()" in htext and
               "append sysupgrade_init_conffiles keep_apk_conffiles" in htext,
               "keep-apk-conffiles.sh hook is incomplete")

    # Upgrade safety and NSS Wi-Fi timeout guards must be in the built rootfs.
    platform = require_file("lib/upgrade/platform.sh")
    if platform:
        ptext = open(platform, encoding="utf-8").read()
        expect("failed to read boot_part from U-Boot environment" in ptext and
               "invalid boot_part" in ptext and
               "failed to write U-Boot environment update list" in ptext and
               "mktemp" in ptext and
               'if ! linksys_mx_pre_upgrade "$1"; then' in ptext,
               "platform.sh linksys upgrade guards missing")
        expect("mx4dbg_upg" in ptext and
               "UPG_PRE" in ptext and "UPG_NAND" in ptext and "UPG_FAIL" in ptext,
               "platform.sh MX4DBG upgrade markers missing")
    nss_init = require_file("etc/init.d/nss-wifi")
    if nss_init:
        ntext = open(nss_init, encoding="utf-8").read()
        expect("radios not ready after timeout" in ntext and
               "not booting NSS core" in ntext and
               "cannot create protection marker" in ntext,
               "nss-wifi.init timeout/marker guards missing")
        expect("WIFI_TIMEOUT" in ntext and "WIFI_CORE" in ntext and
               "WIFI_MARKER" in ntext and "WIFI_FALLBACK" in ntext,
               "nss-wifi.init MX4DBG markers missing")
    snap = require_file("usr/sbin/mx4dbg-snapshot")
    if snap:
        stext = open(snap, encoding="utf-8").read()
        for ev in ["BOOT", "IDENT", "BOOTPART", "UBI_OVERLAY", "PSTORE",
                   "WIFI", "USB", "EDMA_PPE", "WAN", "SVC", "DRV", "RES",
                   "SSH_HOSTKEY"]:
            expect(f"mx4dbg {ev} " in stext or f"mx4dbg {ev} \"" in stext,
                   f"mx4dbg-snapshot missing event {ev}")
        expect("MX4DBG_SLEEP1" in stext and "MX4DBG_SLEEP3" in stext and
               "phase post180" in stext, "mx4dbg-snapshot finite schedule missing")
        expect('( set -C; : > "$DONE" )' in stext and
               'run_boot_snapshot </dev/null >/dev/null 2>&1 &' in stext,
               "mx4dbg-snapshot async boot/atomic guard missing")
        expect(stext.count("log_ssh_hostkey") >= 3,
               "mx4dbg-snapshot must call log_ssh_hostkey at boot and post-boot snapshots")
        expect('MX4DBG_SSH_KEYGEN:-/usr/bin/ssh-keygen' in stext and
               'ssh_host_ed25519_key.pub' in stext and
               '-l -E sha256 -f "$pub"' in stext and
               'fp="unavailable"' in stext and
               'mx4dbg SSH_HOSTKEY "fp=$fp"' in stext,
               "mx4dbg-snapshot SSH_HOSTKEY helper/path/format missing")

    # OpenSSH host key creation/use and LuCI System Log RAM reading chain.
    sshd_init = require_file("etc/init.d/sshd")
    if sshd_init:
        itext = open(sshd_init, encoding="utf-8").read()
        expect("for type in rsa ed25519 mldsa44-ed25519" in itext and
               "key=/etc/ssh/ssh_host_$(echo $type | tr - _)_key" in itext and
               "/usr/bin/ssh-keygen -N '' -t $type -f $key" in itext,
               "sshd init must generate host key and .pub via /usr/bin/ssh-keygen")
    sshd_cfg = require_file("etc/ssh/sshd_config")
    if sshd_cfg:
        ctext = open(sshd_cfg, encoding="utf-8").read()
        expect("HostKey /etc/ssh/ssh_host_ed25519_key" in ctext,
               "sshd_config must use /etc/ssh/ssh_host_ed25519_key")
    require_symlink("usr/bin/ssh-keygen", "usr/libexec/ssh-keygen-openssh",
                    executable=True)

    syslog_view = require_file("www/luci-static/resources/view/status/syslog.js")
    if syslog_view:
        expect("LogreadBox" in open(syslog_view, encoding="utf-8").read(),
               "LuCI System Log view must use LogreadBox")
    status_menu = require_file("usr/share/luci/menu.d/luci-mod-status.json")
    if status_menu:
        mtext = open(status_menu, encoding="utf-8").read()
        expect('"admin/status/logs/syslog"' in mtext and
               '"path": "status/syslog"' in mtext,
               "LuCI System Log menu entry missing")
    syslog_acl = require_file("usr/share/rpcd/acl.d/luci-mod-status.json")
    if syslog_acl:
        atext = open(syslog_acl, encoding="utf-8").read()
        expect('"/usr/libexec/syslog-wrapper"' in atext and '"exec"' in atext,
               "LuCI System Log ACL must allow syslog-wrapper exec")
    syslog_wrapper = require_file("usr/libexec/syslog-wrapper", executable=True)
    if syslog_wrapper:
        wtext = open(syslog_wrapper, encoding="utf-8").read()
        expect("/sbin/logread -e ^" in wtext and "log_file=" in wtext,
               "syslog-wrapper must read syslog RAM via /sbin/logread")
    require_file("sbin/logd", executable=True)
    require_symlink("sbin/logread", "usr/libexec/logread-ubox", executable=True)
    require_symlink("usr/bin/logger", "bin/busybox", executable=True)
    rc_local = require_file("etc/rc.local")
    if rc_local:
        rtext = open(rc_local, encoding="utf-8").read()
        expect("mx4dbg" not in rtext.lower() and "MX4DBG" not in rtext,
               "debug hook must not be installed in /etc/rc.local")
    init_service = require_file("etc/init.d/mx4dbg", executable=True)
    if init_service:
        itext = open(init_service, encoding="utf-8").read()
        expect("START=97" in itext and
               'snap="${MX4DBG_SNAPSHOT:-/usr/sbin/mx4dbg-snapshot}"' in itext and
               '"$snap" boot </dev/null >/dev/null 2>&1 &' in itext and
               "start() {" in itext and "boot() {" in itext and
               "return 0" in itext,
               "mx4dbg init service async launcher missing")
    require_symlink("etc/rc.d/S97mx4dbg", "etc/init.d/mx4dbg", executable=True)
    require_symlink("etc/rc.d/S21mx4200v1-openwifi",
                    "etc/init.d/mx4200v1-openwifi", executable=True)

    # Fresh-install open guest WiFi overlay (firmware only; no baked wireless).
    expect(not os.path.lexists(os.path.join(root, "etc/config/wireless")),
           "rootfs must not bake /etc/config/wireless; clean boot generates radios")
    preinit = require_file("lib/preinit/81_mx4200v1_openwifi")
    if preinit:
        ptext = open(preinit, encoding="utf-8").read()
        expect("preinit_main" in ptext and "mx4ow_preinit_mark_fresh" in ptext,
               "openwifi preinit hook is not registered in preinit_main")
        expect("linksys,mx4200v1" in ptext and
               "/sysupgrade.tgz" in ptext and "/tmp/sysupgrade.tar" in ptext,
               "openwifi preinit hook lacks board/restore guards")
        expect("for cfg in network system wireless" in ptext and
               'MXOW_FRESH:-/tmp/mx4200v1_openwifi_fresh' in ptext,
               "openwifi preinit hook lacks clean-config /tmp marker guards")
    owlib = require_file("lib/mx4200v1-openwifi.sh")
    if owlib:
        otext = open(owlib, encoding="utf-8").read()
        for marker in [
            "mxow_prepare_guest", "mxow_apply_wireless",
            "br-mxguest", "192.168.77.1/24",
            "firewall.mxguest_block_private.proto=all",
            "firewall.mxguest_block_ipv6.proto=all",
            "mxow_add_list firewall.mxguest.network mxguest",
            "mxow_add_list firewall.mxguest.device",
            "wireless.mxguest_2g=wifi-iface",
            "wireless.mxguest_5g_low=wifi-iface",
            "wireless.mxguest_5g_high=wifi-iface",
            "wireless.$c2g.channel=1",
            "wireless.$c5low.channel=36",
            "wireless.$c5high.channel=149",
            "wireless.$c2g.htmode=HE20",
            "wireless.$c5low.htmode=HE80",
            "wireless.$c5high.htmode=HE80",
            "wireless.mxguest_2g.isolate=1",
            "wireless.mxguest_2g.bridge_isolate=1",
            "wireless.mxguest_5g_low.isolate=1",
            "wireless.mxguest_5g_low.bridge_isolate=1",
            "wireless.mxguest_5g_high.isolate=1",
            "wireless.mxguest_5g_high.bridge_isolate=1",
            "firewall.mxguest_wan.family=ipv4",
            "input_mxguest", "forward_mxguest",
        ]:
            expect(marker in otext, f"openwifi library missing {marker!r}")
        expect("mode=sta" not in otext and "mode=mesh" not in otext,
               "openwifi library must not configure STA/mesh")
    ode = require_file("etc/uci-defaults/98-mx4200v1-openwifi")
    if ode:
        expect("mxow_prepare_guest" in open(ode, encoding="utf-8").read(),
               "openwifi uci-defaults does not run guest preparation")
    oinit = require_file("etc/init.d/mx4200v1-openwifi")
    if oinit:
        itext = open(oinit, encoding="utf-8").read()
        expect("START=21" in itext and "mxow_apply_wireless" in itext and
               "mxow_wait_netifd" in itext and "boot()" in itext,
               "openwifi S21 init service incomplete")
    ohot = require_file("etc/hotplug.d/ieee80211/90-mx4200v1-openwifi")
    if ohot:
        htext = open(ohot, encoding="utf-8").read()
        expect('ACTION:-' in htext and '"add"' in htext and
               "mxow_apply_wireless" in htext,
               "openwifi hotplug hook incomplete")

    if errors:
        print("rootfs verification FAILED:", file=sys.stderr)
        for err in errors:
            print(f"  - {err}", file=sys.stderr)
        raise SystemExit(1)

    print("rootfs verification OK: NSS 12.5, PPE QoS, CAKE+SQM overlay, LuCI HTTPS overlay")
    print("rootfs auth defaults OK: stock empty root shadow (LAN LuCI first-boot setup), "
          "OpenSSH root password/empty-password login disabled")
    print("rootfs optional services default off: adblock-fast=0, pbr=0, sqm=0")


if __name__ == "__main__":
    main()
