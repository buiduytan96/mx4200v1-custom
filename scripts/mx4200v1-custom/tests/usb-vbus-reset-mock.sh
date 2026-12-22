#!/bin/sh
# Offline mock checks for the MX4200v1 USB VBUS reset init script.
set -eu
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../../.." && pwd)
INIT="$ROOT/custom-rootfs/etc/init.d/usb-vbus-reset"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/bin"
cat > "$TMP/bin/logger" <<EOF
#!/bin/sh
printf '%s\n' "\$*" >> "$TMP/log"
EOF
chmod 0755 "$TMP/bin/logger"
fail() { echo "FAIL: $*" >&2; exit 1; }
ok() { echo "ok: $*"; }

mkdir -p "$TMP/sys/class/gpio/gpiochip512" "$TMP/sys/class/gpio/gpiochip582"
echo 512 > "$TMP/sys/class/gpio/gpiochip512/base"
echo 1000000.pinctrl > "$TMP/sys/class/gpio/gpiochip512/label"
echo 582 > "$TMP/sys/class/gpio/gpiochip582/base"
echo 200f000.spmi > "$TMP/sys/class/gpio/gpiochip582/label"
: > "$TMP/mounts"

# Case 1: already exported line, chip selected by label and base+30 used.
mkdir -p "$TMP/sys/class/gpio/gpio542"
: > "$TMP/log"
PATH="$TMP/bin:$PATH" USB_VBUS_SYSFS="$TMP/sys" USB_VBUS_PROC_MOUNTS="$TMP/mounts" USB_VBUS_DELAY=0 \
	sh -c '. "$1"; reset_usb_vbus' sh "$INIT"
[ "$(cat "$TMP/sys/class/gpio/gpio542/direction")" = "out" ] || fail "direction not out"
[ "$(cat "$TMP/sys/class/gpio/gpio542/value")" = "1" ] || fail "value not left high"
grep -q 'reset USB VBUS via GPIO 542' "$TMP/log" || fail "missing reset log"
ok "selects 1000000.pinctrl base+30 (542), drives low then high"

# Case 2: mounted USB block device -> no reset.
echo 9 > "$TMP/sys/class/gpio/gpio542/value"
printf '/dev/sda1 /mnt/sda1 ext4 ro 0 0\n' > "$TMP/mounts"
: > "$TMP/log"
PATH="$TMP/bin:$PATH" USB_VBUS_SYSFS="$TMP/sys" USB_VBUS_PROC_MOUNTS="$TMP/mounts" USB_VBUS_DELAY=0 \
	sh -c '. "$1"; reset_usb_vbus' sh "$INIT"
[ "$(cat "$TMP/sys/class/gpio/gpio542/value")" = "9" ] || fail "touched GPIO while mounted"
grep -q 'skipping VBUS reset' "$TMP/log" || fail "missing skip log"
ok "skips when a USB block device is mounted"

# Case 3: unexported line -> export receives base+30.
rm -rf "$TMP/sys/class/gpio/gpio542"
: > "$TMP/mounts"
: > "$TMP/log"
PATH="$TMP/bin:$PATH" USB_VBUS_SYSFS="$TMP/sys" USB_VBUS_PROC_MOUNTS="$TMP/mounts" USB_VBUS_DELAY=0 \
	sh -c '. "$1"; reset_usb_vbus' sh "$INIT"
[ "$(cat "$TMP/sys/class/gpio/export")" = "542" ] || fail "export did not receive 542"
ok "exports dynamic gpio number 542"

# Case 4: missing TLMM chip -> logged no-op, no export.
rm -rf "$TMP/sys/class/gpio" "$TMP/sys/class/gpio_absent"
mkdir -p "$TMP/sys/class/gpio"
echo other > "$TMP/sys/class/gpio/gpiochip0_label"
: > "$TMP/log"
PATH="$TMP/bin:$PATH" USB_VBUS_SYSFS="$TMP/sys" USB_VBUS_PROC_MOUNTS="$TMP/mounts" USB_VBUS_DELAY=0 \
	sh -c '. "$1"; reset_usb_vbus' sh "$INIT"
grep -q 'TLMM gpiochip not found' "$TMP/log" || fail "missing chip not logged"
[ ! -e "$TMP/sys/class/gpio/export" ] || fail "export written without chip"
ok "fails closed when TLMM gpiochip is absent"

# Case 5: syntax check.
sh -n "$INIT" || fail "syntax error"
ok "shell syntax valid"
echo "USB-VBUS-RESET MOCK OK"
