#!/usr/bin/env bash
# Run all offline mock tests for the MX4200v1 custom build checks.
set -euo pipefail
ROOT=$(cd "$(dirname -- "$0")/../.." && pwd)
bash "$ROOT/scripts/mx4200v1-custom/tests/upgrade-mock.sh" \
	"$ROOT/target/linux/qualcommax/ipq807x/base-files/lib/upgrade/platform.sh"
bash "$ROOT/scripts/mx4200v1-custom/tests/nss-wifi-mock.sh" \
	"$ROOT/package/kernel/nss-wifi-drv/files/nss-wifi.init"
bash "$ROOT/scripts/mx4200v1-custom/tests/openwifi-mock.sh"
bash "$ROOT/scripts/mx4200v1-custom/tests/mx4dbg-mock.sh"
bash "$ROOT/scripts/mx4200v1-custom/tests/rc-local-restore-mock.sh"
bash "$ROOT/scripts/mx4200v1-custom/tests/nss-diag-mock.sh"
bash "$ROOT/scripts/mx4200v1-custom/tests/nss-csum-obs-mock.sh"
bash "$ROOT/scripts/mx4200v1-custom/tests/nss-csum-diag-mock.sh"
bash "$ROOT/scripts/mx4200v1-custom/tests/nss-log-shadow-mock.sh"
bash "$ROOT/scripts/mx4200v1-custom/tests/skb-cache-optin-mock.sh"
bash "$ROOT/scripts/mx4200v1-custom/tests/skb-cache-trial-mock.sh"
