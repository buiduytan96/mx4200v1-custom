#!/usr/bin/env python3
"""Verify the built MX4200v1 squashfs rootfs without hardware."""
import os
import re
import sys

root = sys.argv[1] if len(sys.argv) > 1 else ""
if not root or not os.path.isdir(root):
    print("rootfs directory missing", file=sys.stderr)
    raise SystemExit(1)

errors = []


def require_file(rel, executable=False):
    path = os.path.join(root, rel)
    if not os.path.isfile(path):
        errors.append(f"missing file: /{rel}")
        return None
    if executable and not os.access(path, os.X_OK):
        errors.append(f"not executable: /{rel}")
    return path


def parse_uci(rel):
    """Parse the simple UCI subset used by package config files."""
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
                cur = {"type": m.group(1), "name": m.group(2), "options": {}}
                sections.append(cur)
                continue
            m = re.match(r"^option\s+(\S+)\s+(.*)$", line)
            if m and cur is not None:
                val = m.group(2).strip()
                if len(val) >= 2 and val[0] == val[-1] and val[0] in "'\"":
                    val = val[1:-1]
                cur["options"][m.group(1)] = val
    return sections


def find_section(sections, stype, name=None):
    for sec in sections:
        if sec["type"] == stype and (name is None or sec["name"] == name):
            return sec
    return None


def expect(cond, msg):
    if not cond:
        errors.append(msg)


# Required services and binaries.
for rel, exe in [
    ("etc/init.d/zram", True),
    ("etc/init.d/sqm", True),
    ("etc/init.d/pbr", True),
    ("etc/init.d/adblock-fast", True),
    ("etc/init.d/qca-ppe-qos", True),
    ("etc/init.d/nss-wifi", True),
    ("etc/uci-defaults/99-flow-offload", True),
    ("etc/uci-defaults/99-mx4200v1-custom", True),
    ("etc/config/nss-wifi", False),
    ("etc/config/qca-ppe-qos", False),
    ("etc/config/sqm", False),
    ("etc/config/pbr", False),
    ("etc/config/adblock-fast", False),
    ("etc/config/uhttpd", False),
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

# SQM: stock queue is CAKE, disabled, and points at piece_of_cake until first boot.
sqm = parse_uci("etc/config/sqm")
sec = find_section(sqm, "queue", "eth1") or next((s for s in sqm if s["type"] == "queue"), None)
expect(sec is not None, "missing stock sqm queue")
if sec is not None:
    expect(sec["options"].get("enabled") == "0", "sqm queue must ship disabled")
    expect(sec["options"].get("qdisc") == "cake", "sqm qdisc must be cake")
    expect(sec["options"].get("script") == "piece_of_cake.qos",
           "stock sqm script must be piece_of_cake.qos before first-boot overlay")

overlay = require_file("etc/uci-defaults/99-mx4200v1-custom")
if overlay:
    text = open(overlay, encoding="utf-8").read()
    expect("ppe_cake.qos" in text, "first-boot overlay must select ppe_cake.qos")
    expect("redirect_https" in text, "first-boot overlay must enable uhttpd HTTPS redirect")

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

uhttpd = parse_uci("etc/config/uhttpd")
main = find_section(uhttpd, "uhttpd", "main")
expect(main is not None and "listen_https" in " ".join(
    open(os.path.join(root, "etc/config/uhttpd"), encoding="utf-8").read().splitlines()),
    "uhttpd HTTPS listener missing")
expect(main is not None and main["options"].get("redirect_https") == "0",
       "stock uhttpd.redirect_https must be 0 before first-boot overlay")

# Build label inside the image.
rel = require_file("etc/openwrt_release")
if rel:
    text = open(rel, encoding="utf-8").read()
    expect("DISTRIB_ID='OpenWrt-MX4200v1-Custom'" in text, "wrong DISTRIB_ID")
    expect("DISTRIB_RELEASE='custom-1.0'" in text, "wrong DISTRIB_RELEASE")
    expect("DISTRIB_TARGET='qualcommax/ipq807x'" in text, "wrong DISTRIB_TARGET")
ver = require_file("etc/openwrt_version")
if ver:
    expect(open(ver, encoding="utf-8").read().strip() == "custom-1.0",
           "wrong /etc/openwrt_version")

# No default password: root hash must stay empty or locked as shipped.
shadow = os.path.join(root, "etc/shadow")
if os.path.isfile(shadow):
    for line in open(shadow, encoding="utf-8", errors="replace"):
        parts = line.rstrip("\n").split(":")
        if parts and parts[0] == "root":
            pw = parts[1] if len(parts) > 1 else ""
            expect(pw == "" or pw.startswith("!") or pw.startswith("*"),
                   "root password field must not contain a baked-in password hash")
            break

if errors:
    print("rootfs verification FAILED:", file=sys.stderr)
    for err in errors:
        print(f"  - {err}", file=sys.stderr)
    raise SystemExit(1)

print("rootfs verification OK: NSS 12.5, PPE QoS, CAKE+SQM overlay, LuCI HTTPS overlay")
print("rootfs optional services default off: adblock-fast=0, pbr=0; no baked-in root password")
