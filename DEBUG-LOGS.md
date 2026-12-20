# MX4200v1 DEBUG logs (nhánh `mx4200v1-custom-debug`)

Tài liệu này chỉ áp dụng cho **bản DEBUG** dựng từ nhánh `mx4200v1-custom-debug` (tách từ HEAD `e030101f21`, trên nền code commit `69df23a30b` / ảnh thường đã lưu bảng riêng). Bản debug có nhãn/filename riêng `OpenWrt-MX4200v1-Debug` / `openwrt-mx4200v1-debug-...`; nhánh production `mx4200v1-custom` và ảnh custom `69df23a30b` + bằng chứng cũ không bị thay đổi; ảnh debug trước `6197974752` cũng được giữ riêng, không ghi đè. Không flash, không chạm router, không thay đổi mạng.

## 1. Nguyên tắc chung

- Prefix nhất quán **`MX4DBG`**. Log người dùng: `MX4DBG t=<uptime_seconds> evt=<CODE> key=value...`. Kernel driver dùng `pr_info`/`pr_info_ratelimited` với `MX4DBG evt=<CODE> ...`; timestamp uptime do printk/dmesg cung cấp `[  12.345]`.
- Đích ghi:
  - Người dùng: `mx4dbg` ghi vào syslog RAM qua `logger -t MX4DBG` khi `/dev/log` tồn tại; nếu chưa có/không ghi được thì ghi `/dev/kmsg` (early boot, xem bằng `dmesg`). Không ghi file log xuống flash; chỉ marker UCI/protection có sẵn của ảnh mới được ghi như hành vi thường. Riêng `SSH_HOSTKEY` chỉ đi syslog RAM (fallback kmsg khi logger lỗi) để đọc qua LuCI System Log; không ghi flash.
  - Upgrade trong ramfs: `mx4dbg_upg` ghi `logger` + `/dev/kmsg` + `/dev/console` (nếu ghi được) cho các mốc `UPG_*`; console ramfs thấy được trên serial/console.
- Log syslog RAM bị giới hạn bởi ring buffer `logd` (RAM) và có thể mất khi reboot; kmsg bị giới hạn bởi kernel ring buffer. Mỗi dòng người dùng bị cắt còn tối đa **480 ký tự**; chỉ có số sự kiện hữu hạn, không polling vô hạn. Sau boot có đúng 3 ảnh chụp tại 15 s / 60 s / 180 s rồi tiến trình con kết thúc.
- Mọi lỗi logger/helper đều bị nuốt (`|| true`, helper luôn `return 0`); không ảnh hưởng exit status, boot, upgrade/rollback. Không có dependency bắt buộc: thiếu `/lib/mx4dbg.sh` thì script no-op.
- Không log mật khẩu/hash, khóa riêng, raw public key/comment, cookie, token phiên, SSID, IP, MAC, serial, VID/PID, tên thiết bị USB, full env/cmdline, cấu hình thô hay nội dung gói/URB. Ngoại lệ duy nhất: `SSH_HOSTKEY` chỉ ghi fingerprint SHA256 công khai của host key OpenSSH (token `SHA256:...` hoặc `unavailable`), không ghi nội dung khóa/comment. Không log per-packet/per-URB/per-IRQ; sự kiện lặp dùng `pr_info_ratelimited`. Không thêm timer tần số cao, không đọc/ghi thanh ghi ngoài luồng, không sửa timing/clock/voltage/buffer/thuật toán/return code.

## 2. Log người dùng và mốc boot

Helper: `custom-rootfs/lib/mx4dbg.sh` — `mx4dbg()` (dòng ~12) và `mx4dbg_console()` (~33), biến overrides chỉ dùng cho test offline (`MX4DBG_PROC/SYS/DEV_*`).

| File: hàm/dòng | Mã sự kiện | Mục đích / nội dung | Thời điểm |
|---|---|---|---|
| `custom-rootfs/etc/uci-defaults/99-mx4200v1-custom:10,14,19,23,26,34-58,64,68,71` | `UCI_SKIP`, `UCI_START`, `UCI_HTTPS`, `UCI_SQM`, `UCI_DONE`, `UCI_FAIL` | UCI defaults: marker cũ, bật redirect HTTPS, đổi queue `sqm.eth1` stock sang `ppe_cake.qos` (hoặc giữ queue user), lỗi từng stage, hoàn tất marker. Không log raw config. | Boot lần đầu (hoặc retry nếu commit lỗi) |
| `custom-rootfs/etc/init.d/mx4dbg` (`START=97`) + symlink `custom-rootfs/etc/rc.d/S97mx4dbg -> ../init.d/mx4dbg` | launcher `mx4dbg-snapshot boot` nền | Init service riêng, chạy sau `S95done/rc.local`; không nằm trong keep list backup nên restore stock/custom `/etc/rc.local` không đè được; không sửa rc.local người dùng; gọi snapshot trong nền, trả về ngay. Legacy hook trong rc.local cũ (nếu còn) gọi cùng snapshot, guard một lần. | S97 |
| `custom-rootfs/usr/sbin/mx4dbg-snapshot:193-227` | `BOOT phase=init` | `boot` nhận một lần bằng guard atomic `( set -C; : > "$DONE" ) 2>/dev/null || exit 0`; mặc định chạy `run_boot_snapshot` trong nền (`</dev/null >/dev/null 2>&1 &`) rồi trả về ngay; `MX4DBG_NO_SPAWN=1` chỉ dùng test offline để chạy đồng bộ. Worker nền log boot xong ngủ 15/45/120 s, chạy `phase` rồi thoát. | Cuối init (nền) + 15/60/180 s |
| `mx4dbg-snapshot:log_identity:32` | `IDENT` | `model`, `release`, `revision` (không dump file release). | Cuối init |
| `mx4dbg-snapshot:log_ssh_hostkey:35-54` (event `:54`; gọi run_boot `:196`, post `:230`) | `SSH_HOSTKEY fp=SHA256:...` hoặc `fp=unavailable` | Chỉ kiểm tra `/etc/ssh/ssh_host_ed25519_key.pub` là file regular, không symlink; gọi `/usr/bin/ssh-keygen -l -E sha256 -f` (không mở private); xác nhận đúng bit/type `(ED25519)`, một dòng, token `SHA256:` + 43 ký tự base64 OpenSSH (`A-Za-z0-9+/`); chỉ log token hoặc `unavailable`. | Cuối init + 15/60/180 s |
| `mx4dbg-snapshot:log_bootpart:66` | `BOOTPART slot=1|2|unknown` | `fw_printenv -n boot_part`, chỉ log khi đúng 1/2; không log full env. | Cuối init |
| `mx4dbg-snapshot:log_ubi_overlay:76` | `UBI_OVERLAY` | Số UBI volume, `overlay` mount yes/no, số MTD. | Cuối init |
| `mx4dbg-snapshot:log_pstore:84` | `PSTORE` | Số entry `/sys/fs/pstore`, `ramoops` module hiện diện; không đọc nội dung pstore. | Cuối init |
| `mx4dbg-snapshot:log_wifi:103` | `WIFI` | `nss_mod`, `marker`, số NSS debugfs dir, `ath11k_mod`, số `ieee80211` phy, số remoteproc và đang running. Không SSID/MAC. | Cuối init + 15/60/180 s |
| `mx4dbg-snapshot:log_usb:114` | `USB` | Module dwc3/xhci/usb-storage/uas hiện diện, số USB device, số PHY. Không tên/serial/VID/PID/địa chỉ. | Cuối init |
| `mx4dbg-snapshot:log_wan_svc:131` | `WAN state=up|down|other|not_up|unknown` | Trạng thái `operstate` của WAN hoặc boolean `ietf`; không IP/MAC. | Cuối init + 15/60/180 s |
| `mx4dbg-snapshot:log_wan_svc:135` | `EDMA_PPE` | `firewall.@defaults[0].flow_offloading_hw` / `flow_offloading`. | Cuối init + 15/60/180 s |
| `mx4dbg-snapshot:log_wan_svc:142` | `SVC` | `sqm.enabled/script/qdisc`, `pbr.enabled`, `adblock-fast.enabled` (boolean/tên script). | Cuối init + 15/60/180 s |
| `mx4dbg-snapshot:log_drivers:166` | `DRV` | `cpufreq` kHz, số thermal zone + max mC, watchdog count/state, số I2C device/LED/gpiochip/hci. Không đọc thanh ghi, chỉ sysfs. | Cuối init + 15/60/180 s |
| `mx4dbg-snapshot:log_res:190` | `RES phase=post15|post60|post180` | RAM (`MemTotal/MemAvailable/SwapTotal/SwapFree`), loadavg 1/5/15, CPU busy % mẫu 1 s trong tiến trình nền, `zram0/disksize`. | 15 s, 60 s, 180 s sau boot (hữu hạn, sau đó thoát) |

Lịch post-boot: worker nền của `mx4dbg-snapshot boot` log boot xong: `sleep 15 -> post15; sleep 45 -> post60; sleep 120 -> post180` (có thể override `MX4DBG_SLEEP1/2/3` chỉ khi test offline); đúng 3 lần `RES`, hữu hạn rồi thoát. `MX4DBG_NO_SPAWN=1` chỉ dùng test offline để chạy đồng bộ, không đưa vào ảnh.

**Vì sao dùng init service riêng thay `/etc/rc.local`?** `/etc/rc.local` nằm trong keep list sysupgrade (`package/base-files/files/lib/upgrade/keep.d/base-files-essential`), nên backup official/stock/custom ghi đè hook debug của ảnh cũ và làm mất snapshot. `/etc/init.d/mx4dbg` + `/etc/rc.d/S97mx4dbg` là file mới của image, không nằm trong keep list nên restore `/etc/rc.local` không đè được. Service không sửa `/etc/rc.local`; khi nâng cấp từ ảnh debug cũ còn legacy hook, cả hai đường đều gọi cùng snapshot nhưng guard atomic bảo đảm chỉ một lần, cả hai trả về nhanh (không chặn boot/SSH/network/bootcount).

## 3. WiFi/ath11k/NSS init (userspace)

`package/kernel/nss-wifi-drv/files/nss-wifi.init` (source được `cmp` với rootfs):

| Dòng/hàm | Mã | Ý nghĩa |
|---|---|---|
| :45 | `WIFI_OFFLOAD offload=0 action=host` | UCI tắt offload |
| :51,61 | `WIFI_SKIP` | Có marker cũ hoặc DT không khớp |
| :71,77,83 | `WIFI_FALLBACK` | Không tạo/không kiểm tra/sync được marker bảo vệ |
| :89 | `WIFI_MARKER marker=1` | Marker bảo vệ đã tạo/sync trước khi load module |
| :92,94 | `WIFI_MOD` | Kết quả `modprobe nss-wifi-drv` |
| :101,123 | `WIFI_FALLBACK` | Không có NSS core / ath11k không có parameter offload |
| :161 | `WIFI_TIMEOUT radios=... qcn=... attempts=... marker=1 action=skip_boot` | Hết 60 lần chờ radio: không boot core, giữ marker |
| :165 | `WIFI_READY radios=... qcn=... attempts=...` | Radio sẵn sàng |
| :169 | `WIFI_SKIP reason=marker_missing_before_boot action=skip_boot` | Marker mất trước khi boot core |
| :175,180,184,189 | `WIFI_CORE result=not_booted|boot_requested|not_stayed_up|up` | Kết quả ghi `boot` và kiểm tra core |
| :198 | `WIFI_CLEAR marker=0 survived=1` | Sau 120 s sống sót mới xóa marker |

## 4. Nâng cấp Linksys (ramfs/sysupgrade)

`target/linux/qualcommax/ipq807x/base-files/lib/upgrade/platform.sh` (`mx4dbg_upg` dòng 113; trong rootfs `/lib/upgrade/platform.sh`):

| Dòng | Mã | Ý nghĩa / console |
|---|---|---|
| :139,146,153,188,196 | `UPG_FAIL stage=boot_part_read|boot_part_invalid|mktemp|env_list_write|fw_setenv` | Lỗi trước khi ghi env/flash; có console/kmsg/logger |
| :170 | `UPG_PRE slot=1|2 use_curr=0|1 target_ubipart=... target_kernpart=...` | Trước khi đổi slot/ghi env; chỉ log tên biến đã kiểm, không dump env |
| :201,203 | `UPG_ENV result=updated|unchanged ...` | Sau `fw_setenv` hoặc khi không cần đổi env |
| :294,308 | `UPG_FAIL stage=pre_upgrade part=squashfs|ubifs` | Caller dừng trước `remove_oem_ubi_volume`/`nand_do_upgrade`; có console |
| :297,311 | `UPG_NAND part=squashfs|ubifs action=handoff` | Thông báo console/kmsg ngay trước khi bàn giao NAND |
| :300,314 | `UPG_FAIL stage=nand_do_upgrade part=...` | `nand_do_upgrade` trả lỗi |

**Giới hạn quan trọng**: các log `UPG_*` chỉ chạy khi script sysupgrade của ảnh debug/custom đang chạy trên router. Lần flash đầu từ firmware official dùng script của firmware official — ảnh debug không thể log được bước flash từ official; log chỉ bắt đầu từ lần nâng cấp tiếp theo sau khi ảnh custom đã chạy.

## 5. Driver kernel thêm trực tiếp qua patch (lưu trong fork, tái lập sau clean)

Các patch nằm trong fork, được OpenWrt áp lại khi prepare kernel/mac80211; không sửa cây kernel ngoài patch:

- `target/linux/qualcommax/patches-7.3/0990-mx4dbg-usb-core-xhci-dwc3-storage-phy.patch`
- `target/linux/qualcommax/patches-7.3/0991-mx4dbg-soc-mtd-wcss-clocks-thermal-storage.patch`
- `package/kernel/mac80211/patches/ath11k/999-mx4dbg-ath11k-lifecycle.patch`
- NSS WiFi source trực tiếp trong fork: `package/kernel/nss-wifi-drv/src/{nss_core.c,nss_wifili.c,nss_meminfo.c,nss_ring.c}` (Makefile copy `./src/*`, nên là nguồn chuẩn sau clean).
- Ethernet driver trong fork: `target/linux/qualcommax/files/drivers/net/ethernet/qualcomm/{qca_edma.c,qca_ppe_main.c,qca_ppe_flow_offload.c}`.

### 5.1 Bảng theo nhóm phần cứng MX4200v1 (từ DT thực, .config và module rootfs)

| Nhóm / node DT | Driver/file: hàm | Phương pháp / mã log | Ghi chú |
|---|---|---|---|
| Boot/overlay/UBI | `mx4dbg-snapshot`, `uci-defaults`, kernel UBI/MTD log sẵn có | Trực tiếp userspace + sysfs: `BOOT`, `IDENT`, `BOOTPART`, `UBI_OVERLAY`, `UCI_*`; log UBI/MTD sẵn có | Không ghi NAND |
| pstore/ramoops | DTS patch `0930-arm64-dts-qcom-ipq8074-add-ramoops.patch`, module `ramoops.ko`/`pstore.ko` | Sysfs presence/count: `PSTORE entries=... ramoops=yes/no` | Không đọc nội dung pstore |
| CPUfreq/CPR4 | `drivers/cpufreq/qcom-cpufreq-nvmem.c:qcom_cpufreq_probe`; `drivers/pmdomain/qcom/cpr4.c:cpr_probe` | Patch trực tiếp: `CPUFREQ_PROBE result=ok|fail`, `CPR4_PROBE result=ok|fail`; sysfs `DRV cpufreq_khz` | Không đổi xung/áp |
| Thermal (tsens) | `drivers/thermal/qcom/tsens.c:tsens_probe`; thermal-zones DTS | Patch trực tiếp: `TSENS_PROBE result=ok|fail sensors=...`; sysfs `DRV thermal_zones thermal_max_mC` | Không đọc thanh ghi trực tiếp |
| Watchdog | `watchdog@b017000`, `drivers/watchdog/qcom-wdt.c:qcom_wdt_probe` | Patch trực tiếp: `WDT_PROBE result=ok|fail`; sysfs `DRV wdt_count wdt_state` | Không pet/không đổi timeout |
| NAND/QPIC/ECC/UBI | `qpic_nand`/`qpic_bam`, `drivers/mtd/nand/raw/qcom_nandc.c:qcom_nandc_probe`; UBI/MTD core | Patch trực tiếp probe: `NAND_PROBE result=ok|fail rc=...`; log kernel sẵn có của NAND/ECC/UBI + `UBI_OVERLAY` | Chỉ log init/error; không đọc/ghi NAND ngoài luồng |
| Ethernet PPE/DSA | `switch: ppe@3a000000`, `edma: edma@3ab00000`, `qca8075` PHY, `uniphy0` | Trực tiếp trong `qca_edma.c`/`qca_ppe_main.c`/`qca_ppe_flow_offload.c` (bảng dưới); log sẵn có của DSA/qca807x/uniphy; snapshot `WAN`, `EDMA_PPE`, `PPE_LINK` | Không sửa đường packet/queue logic |
| USB3 host + PHY | `usb@8a00000` (`qcom,snps-dwc3`), `qusb_phy_0`, `ssphy_0`; module `dwc3-qcom/dwc3/xhci-plat-hcd/xhci-hcd/phy-qcom-qmp-usb/phy-qcom-qusb2` | Patch trực tiếp probe/link/speed/storage (bảng dưới) | Chỉ log init/lỗi/link/speed; không URB/packet; không tên/serial/VID/PID/address |
| USB storage | Class driver `usb-storage` / `uas` (`drivers/usb/storage/{usb.c,uas.c}`) | Patch trực tiếp: `USB_STORAGE driver=usb-storage|uas result=probe|ok|fail|unbind` | Nhận diện driver nào bind; không tên/VID/PID/serial |
| WiFi ath11k AHB | `wifi@c0000000`, module `ath11k.ko`/`ath11k_ahb.ko`, mac80211 backports 7.2 | Patch package: `ATH11K_CORE_INIT`, `ATH11K_AHB_PROBE`, `ATH11K_FW_START`, `ATH11K_FW_READY`; log sẵn có của NSS/mac80211 | Đúng source đang build (backports) |
| WCSS remoteproc | `drivers/remoteproc/qcom_q6v5_wcss_sec.c` | Patch trực tiếp: `WCSS_PROBE`, `WCSS_LOAD`, `WCSS_START`, `WCSS_STOP` result/rc | Không reset/ép timing |
| NSS WiFi core/radio | `package/kernel/nss-wifi-drv/src` | Trực tiếp trong driver (bảng dưới); debugfs counters sẵn có | Không per-packet/IRQ; lỗi dùng ratelimited |
| SQM/PBR/adblock-fast | UCI + init scripts; snapshot | Snapshot `SVC sqm=... pbr=... adblock=...`; log init sẵn có | Mặc định tắt giữ nguyên |
| zram | module `zram.ko`, `/etc/init.d/zram` | Patch trực tiếp: `ZRAM_ADD result=ok|fail id=...`; sysfs `RES ... zram_bytes=... swap_*` | Không đổi thuật toán/nén |
| GPIO/I2C/LED | `tlmm` keys, `blsp1_i2c2` + `pca9633` LEDs, module `i2c-qup`/`leds-pca963x` | Patch trực tiếp probe: `I2C_QUP_PROBE`, `LED_PCA963X_PROBE`; log kernel sẵn có + sysfs `DRV i2c_devs leds gpiochips` | Không đọc/ghi thanh ghi ngoài driver sẵn có |
| Bluetooth | DTS chỉ có `blsp1_uart3` EFR32MG21 IoT; không có node Bluetooth HCI trong DT MX4200v1; package `kmod-hci-uart` có mặt | Sysfs snapshot `DRV hci=N`; không thêm direct driver patch | Không có radio Bluetooth để test; ghi rõ "chưa hỗ trợ trực tiếp" |

### 5.2 USB (patch `0990`)

| File: hàm | Mã | Ý nghĩa |
|---|---|---|
| `drivers/usb/dwc3/dwc3-qcom.c:dwc3_qcom_probe` | `USB_GLUE_PROBE result=ok|fail mode=host|other` | Probe glue DWC3-QCOM |
| `drivers/usb/dwc3/core.c:dwc3_probe` | `USB_DWC3_PROBE result=ok|fail` | Probe core DWC3 |
| `drivers/usb/dwc3/host.c:dwc3_host_init` | `USB_DWC3_HOST result=ok|fail` | Đăng ký host platform xHCI |
| `drivers/usb/host/xhci-plat.c:xhci_plat_probe` | `USB_XHCI_PROBE result=ok|fail rc=` | Probe xHCI platform |
| `drivers/usb/host/xhci-hub.c:xhci_set_link_state`, `xhci_hub_control` | `USB_XHCI_LINK_STATE state=`, `USB_XHCI_PORT_RESET req=1` (ratelimited) | Link state/reset request, không log port address |
| `drivers/usb/core/hub.c:hub_port_init` | `USB_SPEED speed=<string> mbps=480|5000|...`, `USB_PORT_RETRY attempt=`, `USB_PORT_FAIL rc=` (ratelimited) | Tốc độ **link negotiated** (High-Speed 480, SuperSpeed 5000, ...), retry/fallback/lỗi enum. Đây không phải tốc độ thực đo |
| `drivers/usb/storage/uas.c:uas_probe/uas_disconnect` | `USB_STORAGE driver=uas result=ok|fail|unbind` | UAS bind/unbind, kèm speed link |
| `drivers/usb/storage/usb.c:usb_stor_probe1/2` | `USB_STORAGE driver=usb-storage result=probe|ok|fail` | usb-storage bind/lỗi |
| `drivers/phy/qualcomm/phy-qcom-qmp-usb.c:qmp_usb_probe` | `USB_PHY_QMP result=ok|fail` | Probe PHY QMP USB (SSPHY) |
| `drivers/phy/qualcomm/phy-qcom-qusb2.c:qusb2_phy_probe` | `USB_PHY_QUSB2 result=ok|fail` | Probe PHY QUSB2 (HS PHY) |

Không log tên thiết bị, serial, VID/PID, địa chỉ; không log per-URB/IRQ/packet.

### 5.3 NSS WiFi / PPE / EDMA

| File: hàm | Mã | Ý nghĩa |
|---|---|---|
| `nss_core.c:nss_probe`, `nss_module_init` (log sẵn có) | `NSS_PROBE start|result=ok` | Probe platform NSS |
| `nss_core.c:nss_core_boot` | `NSS_BOOT start|result=ok|result=fail rc=...`, `NSS_BOOT_TIMEOUT timeout_ms=...` | Boot firmware core, timeout/lỗi |
| `nss_core.c:nss_core_boot`, `nss_edma_settle` | `NSS_EDMA_CLAIM`, `NSS_EDMA_RESET`, `NSS_REMAP ring=0 rc=`, `NSS_PPE_RESTORE rc=`, `NSS_PPE_STEERING enabled=1 rc=` | Kết quả claim/remap queue CPU→ring 0, khôi phục bảng PPE, steering flow |
| `nss_core.c:nss_pool_configure`, `nss_wifi_pool_set`, `nss_pbuf_pool_add` | `NSS_POOL pool/low/high rc=`, `NSS_WIFI_POOL payloads rc=`, `NSS_PBUF pages/bytes rc=`; fail ratelimited | Cấp pool/watermark/pbuf |
| `nss_core.c:nss_core_fault/restart/halt`; `nss_wifili.c:nss_wifili_reset` | `NSS_FAULT`, `NSS_FAULT_LIMIT`, `NSS_HALT`, `NSS_WIFI_RESET started/reset` | Fault/reset/halt/fallback |
| `nss_meminfo.c:nss_meminfo_init` | `NSS_MEMINFO result=ok|fail rc=` | Khởi tạo meminfo/ring map |
| `nss_ring.c:nss_rings_start`, `nss_refill` | `NSS_RINGS result=ok|fail`, `NSS_REFILL_FAIL reason=alloc_skb|lent_take` (ratelimited) | Khởi tạo ring; thiếu buffer/lent table (descriptor exhaustion) |
| `nss_wifili.c:nss_wifi_soc_register/pdev_register/reset/vdev_register`, `nss_wifili_soc_start` | `NSS_WIFI_SOC_REG`, `NSS_WIFI_PDEV_REG`, `NSS_WIFI_RESET`, `NSS_VDEV_REG`, `NSS_WIFI_SOC_START/INIT/FAIL`, `NSS_WIFI_RADIO_NODE/INIT`, `NSS_WIFI_START` | Đăng ký radio/vdev, init/start firmware Wi-Fi, lỗi từng bước; không log MAC/SSID |
| `qca_edma.c:edma_probe/edma_reset/edma_qid2rid_fw_set/qca_edma_cpu_queues_to_ring/host/fw_claim/release` | `EDMA_PROBE`, `EDMA_RESET`, `EDMA_REMAP fw_ring=`, `EDMA_CPU_RING`, `EDMA_CPU_HOST`, `EDMA_FW_CLAIM`, `EDMA_FW_RELEASE` | Probe/reset/remap queue/claim firmware; `EDMA_RX_FILL_FAIL` ratelimited |
| `qca_ppe_main.c:qca_ppe_probe/setup/mac_link_up/down/fw_booted/fw_ports_set/fw_carrier_set` | `PPE_PROBE`, `PPE_SETUP`, `PPE_LINK result=up speed/duplex|down`, `PPE_RESTORE`, `PPE_PORTS`, `PPE_STEERING enabled=0|1` | Probe, link, khôi phục bảng PPE/steering |
| `qca_ppe_flow_offload.c:ppe_flow_drop_fw` | `PPE_FLOW_PURGE` | Purge flow khi firmware start/stop/steer |

**Đọc/tách wired vs WiFi (chỉ đọc, sau khi flash test)**:
- **Chỉ đọc danh sách hẹp đã kiểm chứng driver (không ghi/clear/reset/probe)**: tìm thư mục bằng `ls -d /sys/kernel/debug/*.nss` / `ls -d /sys/kernel/debug/*.ppe` (chỉ liệt kê tên thư mục); sau đó `cat` đúng file, **không `cat` wildcard** trong debugfs.
- **NSS đọc được (read-only, không clear/reset/probe)**: `<nss>/wifili_rx` (counter radio/vdev, `nss_wifili.c:429-468,927-959`), `<nss>/msgs` (census interface/type/count, `nss_msg.c:353-364`), `<nss>/fw_ports` (chỉ đọc mask, `nss_core.c:1325-1335`), `<nss>/rx` (chỉ đọc, `nss_core.c:1213-1272`; **lọc bỏ `ext`/`msg`/`last`** vì chứa raw word/địa chỉ, chỉ giữ `type`/`interface`/`notify`/`buffers`/`tx returned twice`), `<nss>/flows` (chỉ đọc, `nss_flow.c:1824-1875`, `nss_bridge.c:811-831`; **lọc bỏ `reject ...` có IP/port và dòng `proto ...` per-flow**, chỉ giữ dòng tổng hợp `bound`/`destroy records`/`rejected`/`node`/`bridged`).
- **NSS diag (bản debug có bộ đếm mới)**: chỉ đọc đúng file `<nss>/diag` (mode 0400, 47 dòng `key value` decimal schema v2 (`snapshot_valid` chỉ kiểm epoch reset/`snapshot_seq`, xem mục 5.4), không reset/pointer; không `cat` wildcard debugfs.
- **Không đọc NSS**: `<nss>/wifili_tx` (đọc là gửi tới 8 probe frame + `msleep(200)`, `nss_wifili.c:2324-2370`), `<nss>/wifili_start` (đọc là chạy start Wi-Fi/data plane, `nss_wifili.c:2906-2946`), `<nss>/msg_probe` (đọc là gửi probe/alloc/dealloc tới firmware, `nss_msg.c:280-318`). Không đọc `log`/`mcast`/`wifi_me`/`mesh`/`redir` cho phép đo này (là diagnostic, có tên/địa chỉ). **Không ghi** `<nss>/boot`, `<nss>/fault`, `<nss>/fw_ports` (ghi boot/halt, coredump, arm port).
- **PPE đọc được (read-only)**: `<ppe>/offload` (`qca_ppe_flow.c:299-355`), `<ppe>/l3_interface`, `<ppe>/drop_code`, `<ppe>/queues`, `<ppe>/queue_drops`, `<ppe>/bm`, `<ppe>/ingress`, `<ppe>/egress` (`qca_ppe_debugfs.c:1-6,28-391,430-450`: chỉ `regmap_read`/`seq_printf`). Không đọc `<ppe>/flows` trong phép đo này vì handler phát lệnh GET bảng flow (`qca_ppe_flow.c:121-148,237-280`), không phải counter thuần.
- Wired: `EDMA_*`, `PPE_*`, `NSS_REMAP`, `NSS_PPE_*`, `WAN`, `EDMA_PPE`, `PPE_LINK`, `PPE_FLOW_PURGE`.
- WiFi: `WIFI_*`, `WIFI_TIMEOUT/READY/CORE`, `ATH11K_*`, `WCSS_*`, `NSS_WIFI_*`, `NSS_VDEV_REG`, `NSS_POOL`/`NSS_WIFI_POOL`/`NSS_PBUF`, debugfs counter `wifili_rx` (không có `wifili_tx`).
- **Không dump nội dung gói/flow**: không lưu/dán raw `flows` (dòng reject chứa IP/port) hay raw `rx` (word chứa địa chỉ); chỉ giữ số đếm tổng hợp/delta đã lọc.
- **Xác nhận NSS/PPE chạy khi có tải (delta counter trước/sau)**: chỉ đọc các file allowlist trên, không ghi flash/debugfs. Ghi baseline số đếm vào terminal/bộ nhớ, chạy tải kiểm soát riêng **wired** (ví dụ `iperf3` client wired → router) và **WiFi** (client WiFi → router), sau đó đọc lại cùng file và chỉ so sánh delta. Wired đo PPE (`offload`, `l3_interface`, `drop_code`, `queues`, `queue_drops`, `bm`, `ingress`, `egress`); WiFi đo NSS (`wifili_rx`, `msgs`, `rx` đã lọc, `flows` đã lọc; `fw_ports` chỉ là mask trạng thái, không phải counter); không trộn NSS với PPE. Dấu hiệu NSS/PPE đang xử lý: `rx`/`wifili_rx`/`flows` (NSS) tăng tương ứng khi có tải; PPE `offload` (`offloaded`, `live_entries`, reject `nss_firmware_flow`) và `l3_interface`/`egress`/`queues` tăng theo chiều wired; log có `NSS_BOOT result=ok`, `NSS_REMAP ring=0 rc=0`, `NSS_PPE_RESTORE rc=0`, `NSS_PPE_STEERING enabled=1 rc=0`, `NSS_POOL/NSS_PBUF` rc=0, `NSS_WIFI_START rc=0`, `ATH11K_FW_READY/ATH11K_FW_START result=ok`. Cảnh báo: nếu counter không tăng khi có tải, hoặc có `WIFI_FALLBACK`, `WIFI_TIMEOUT`, `NSS_BOOT result=fail`, `NSS_FAULT`, `NSS_REFILL_FAIL`, `NSS_PBUF result=fail`, `NSS_WIFI_SOC_FAIL` (ratelimited), thì không kết luận NSS/PPE đang offload; kiểm tra `rx replenished hw_desc_unavailable/pool no_pb/alloc/alloc_fail`, `tx ... hw_ring_full/desc_fail/dropped` để thấy drop/descriptor exhaustion. Tách wired và WiFi bằng đúng nhóm counter/log trên; không suy từ link speed 5000 Mbps và không cần bật packet capture. Không đọc `wifili_tx`/`wifili_start`/`msg_probe`, không ghi `boot`/`fault`/`fw_ports`, không `cat` wildcard debugfs.

### 5.4 Bộ đếm chẩn đoán NSS SOS/refill (DEBUG-only, schema v2)

- **Vị trí/API**: `package/kernel/nss-wifi-drv/src/nss_diag.h:36-56` state (`} __aligned(64)`); `:60-84` clear; `:86-91` init; `:93-104` reset (barrier); `:106-119` IRQ/poll; `:121-127` target; `:129-212` refill outcome; `:214-346` emit (barrier). `package/kernel/nss-wifi-drv/src/nss_drv.h:13,35,37,449`: `#include <asm/barrier.h>`, `NSS_RING_ENTRIES=128`, `NSS_RING_USABLE_ENTRIES=127`, `struct nss_diag diag;`. `nss_ring.c:675-676,703-704,878,916`; `nss_core.c:1275-1290,1482-1487,1620-1625,1637`.
- **Xác minh độ dài ring/ngữ nghĩa budget** (không chạm router nên không đọc runtime firmware):
  - Struct/kernel contract: `NSS_RING_ENTRIES=128` (`nss_drv.h:34`), stride 130 (`:41`); `nss_meminfo.c:256,266` gửi descriptor size = `NSS_RING_ENTRIES` (128) cho mọi H2N/N2H ring firmware. Vòng refill dùng `next = (hlos_index + 1) & (NSS_RING_ENTRIES - 1)` và dừng khi `next == nss_index` trước khi ghi descriptor, nên tối đa thực tế lấp được **127** buffer (một slot luôn trống để phân biệt đầy/rỗng); `NSS_RING_USABLE_ENTRIES = 127` (`nss_drv.h:36`).
  - Caller thật vẫn truyền `budget = NSS_RING_ENTRIES = 128` (`nss_ring.c:703,841`); **không đổi** budget/callers/logic cấp buffer/barrier/IRQ/khóa. Bộ đếm dùng `target = min(budget, usable ring 127)` (`nss_diag.h:100-105`); `nss_refill` truyền `NSS_RING_USABLE_ENTRIES` vào helper (`nss_ring.c:675-676`). Nếu firmware/runtime có hình học khác, guard vòng lặp hiện tại vẫn giới hạn 127; không suy 128 slot = 128 buffer usable.
- **Ngữ nghĩa outcome** (`nss_diag.h:116-191`):
  - `filled == 0`: `zero_*`; lý do `cap` (trần `pool_size`, `nss_ring.c:608-609`), `ring_full` (`:612-614`), `alloc_fail` (`:623-627`), `map_fail` (`:632-635`), `lent_fail` (`:640-644`), `other` (budget<=0/no-op khác). `cap`/`ring_full`/`other` không phải lỗi; chỉ alloc/map/lent là lỗi thật.
  - `0 < filled < target`: `partial_*` theo lý do dừng `ring`/`cap`/`alloc_fail`/`map_fail`/`lent_fail`/`other`; partial + alloc/map/lent được tính vào `refill_fail_<kind>_<src>` (tổng = zero fail + partial fail cùng nguồn).
  - `target > 0 && filled >= target`: `full_*`: `full_budget` (hết budget, stop `NSS_REFILL_STOP_BUDGET`; ví dụ budget=3 → filled 3, budget=127 ring rỗng → filled 127); `full_ring` (đầy usable ring, stop `NSS_REFILL_STOP_RING_FULL`; ví dụ budget=128/200 ring rỗng → filled 127 rồi gặp guard ring); `full_other` (đạt target nhưng stop khác, ví dụ cap đúng target).
  - Ví dụ phân biệt: budget 128 ring rỗng → 127 buffer, `full_ring`; budget 127 ring rỗng → 127 buffer, `full_budget`; budget 3 → 3 buffer, `full_budget`; ring đã chiếm/wrap hlos=120/nss=5 → 12 buffer, `partial_ring`; `buffers_queued=995` pool=1000 → 5 buffer, `partial_cap`; alloc fail sau 3 → 3 buffer, `partial_alloc_fail` + `refill_fail_alloc`; zero cap/ring/fail/noop chỉ tăng zero reason tương ứng. Không có `post_fail` vì code không có nhánh lỗi sau descriptor hợp lệ (ghi descriptor + doorbell không trả mã lỗi); `refill_posted` là số buffer đăng thành công.
  - `refill_calls_<src>` = tổng full+partial+zero; `refill_posted_total` = posted_sos+posted_n2h; `refill_fail_<kind>_<src>` = zero_<kind> + partial_<kind>_fail; `sos_polls_zero` = tổng zero outcome của SOS (mỗi SOS poll gọi đúng một refill).
- **Chi phí/giảm atomic + căn cacheline**: mỗi lần `nss_refill` chỉ **một atomic outcome/reason** (+ một `refill_posted` atomic nếu `filled>0`): bình thường 2 atomic, zero 1 atomic; fail không thêm atomic riêng vì nằm trong outcome zero/partial; calls/zero/fail/total được suy ra lúc đọc. Mỗi SOS poll thêm một `sos_polls` atomic (không còn atomic `sos_polls_zero` riêng); mỗi ISR SOS thật một `irq_sos` atomic. `struct nss_diag` có 35 `atomic64_t` = 280 byte; **căn trên type** `struct nss_diag { ... } __aligned(64);` (`nss_diag.h:36-56`) cho `_Alignof=64`, `sizeof=320` (pad 40 byte cuối), nên member `diag` trong `struct nss_core` (`nss_drv.h:449`) bắt đầu ở bội 64 và chiếm trọn 5 cacheline; field kế cận không chung cacheline với counter. Vẫn có true sharing giữa các CPU cùng tăng counter của cùng core. Không lock/timer/printk mỗi buffer/IRQ; `smp_wmb`/`smp_rmb` chỉ nằm trong reset/emit của `nss_diag.h`, không thêm barrier/khóa ở IRQ/refill/poll; chỉ một dòng `MX4DBG evt=NSS_DIAG result=ok|fail` lúc probe sau khi kiểm tra return của `debugfs_create_file`.
- **Debugfs chỉ đọc, `<nss>/diag` mode `0400`** (`nss_core.c:1275-1290,1620-1625`): `debugfs_create_file` được gán `diag_file`; chỉ log `result=ok file=diag` khi `!IS_ERR_OR_NULL(diag_file)`, ngược lại `result=fail file=diag`. Show chỉ đọc atomic một lượt cố định, không deref ring/con trỏ, không ghi/clear/reset, không vòng retry/spin; `nss_diag_emit` luôn in đủ 47 dòng và trả về.
  - **47 dòng `key value` decimal, schema v2**: `diag_version=2`, `snapshot_valid`, `snapshot_seq`, `irq_sos`, `sos_polls`, `sos_polls_zero`, `sos_zero_cap`, `sos_zero_ring_full`, `sos_zero_alloc_fail`, `sos_zero_map_fail`, `sos_zero_lent_fail`, `sos_zero_other`, `refill_calls_sos`, `refill_calls_n2h`, `refill_posted_total`, `refill_posted_sos`, `refill_posted_n2h`, `refill_full_sos`, `refill_full_n2h`, `refill_full_budget_sos`, `refill_full_budget_n2h`, `refill_full_ring_sos`, `refill_full_ring_n2h`, `refill_full_other_sos`, `refill_full_other_n2h`, `refill_partial_sos`, `refill_partial_n2h`, `refill_partial_ring_sos`, `refill_partial_ring_n2h`, `refill_partial_cap_sos`, `refill_partial_cap_n2h`, `refill_partial_alloc_fail_sos`, `refill_partial_alloc_fail_n2h`, `refill_partial_map_fail_sos`, `refill_partial_map_fail_n2h`, `refill_partial_lent_fail_sos`, `refill_partial_lent_fail_n2h`, `refill_partial_other_sos`, `refill_partial_other_n2h`, `refill_zero_sos`, `refill_zero_n2h`, `refill_fail_alloc_sos`, `refill_fail_alloc_n2h`, `refill_fail_map_sos`, `refill_fail_map_n2h`, `refill_fail_lent_sos`, `refill_fail_lent_n2h`. Không pointer/raw data.
  - **Snapshot/reset (một writer, barrier ở cả hai biên, chỉ bảo vệ epoch reset)**: `nss_diag_reset` là writer duy nhất, gọi ở đầu `nss_rings_start` (`nss_ring.c:916`) trước `request_irq`; `nss_probe` gọi `nss_diag_init` một lần sau `devm_kzalloc` và trước khi tạo debugfs `diag` (`nss_core.c:1482-1487,1620-1621`). Init đặt `snapshot_seq=0` và xóa tường minh toàn bộ 34 counter (không dựa stack/zero ngầm). Thứ tự reset: `atomic64_inc(seq)` lẻ → `smp_wmb()` → xóa 34 counter → `smp_wmb()` → `atomic64_inc(seq)` chẵn (`nss_diag.h:93-104`). Thứ tự emit: đọc `seq_before` → `smp_rmb()` → đọc từng trong 34 counter đúng một lần vào local → `smp_rmb()` → đọc `seq_after` (`:214-280`); mọi tổng/tỉ lệ tính từ cùng local reads. Cặp barrier phát hành/đọc ở **cả hai biên** bảo đảm `snapshot_valid=1` (seq_before == seq_after và chẵn) chỉ có nghĩa **epoch reset không bị reset chen ngang**; nó **không** làm các update counter do traffic thành giao dịch và không bảo đảm 34 counter là ảnh chụp cùng thời điểm. Khi traffic, counter riêng lẻ có thể thuộc các thời điểm khác nhau dù tổng trong mẫu tự nhất quán; quan hệ giữa counter đọc tuần tự như `sos_polls_zero <= sos_polls` hay `refill_partial_sos <= refill_calls_sos` có thể tạm đảo ngay cả khi `snapshot_valid=1`. **Cách bỏ delta không nhất quán khi traffic**: bỏ mẫu nếu `snapshot_valid != 1`; bỏ delta nếu `snapshot_seq` khác hoặc giảm giữa hai mẫu; bỏ delta nếu counter giảm bất thường hoặc vi phạm quan hệ mong đợi (ví dụ `sos_polls_zero > sos_polls`, thành phần > tổng, `refill_posted_total != refill_posted_sos + refill_posted_n2h`, `refill_calls_<src> != full + partial + zero`); đọc lặp có giới hạn ở script đến khi hai mẫu liền kề giống hệt/ổn định (hoặc lúc idle) rồi mới lấy delta. Kernel không spin/khóa hot path; script tự loại mẫu.
  - **Đọc an toàn**: `ls -d /sys/kernel/debug/*.nss` chỉ tìm thư mục, rồi `cat /sys/kernel/debug/39000000.nss/diag` (không wildcard debugfs, không ghi). Delta:
    ```sh
    D=/sys/kernel/debug/39000000.nss/diag
    cat "$D" > /tmp/diag.a
    # ... đoạn cần đo ...
    cat "$D" > /tmp/diag.b
    awk 'NR==FNR{a[$1]=$2;next}{printf "%s +%d\n",$1,$2-a[$1]}' /tmp/diag.a /tmp/diag.b
    ```
- **Vòng đời/teardown**: `nss_diag_init` một lần ở `nss_probe` (`nss_core.c:1487`); reset duy nhất ở đầu `nss_rings_start` (`nss_ring.c:916`) trong `nss_core_boot` (`nss_core.c:967`), trước `request_irq`/`enable_irq`; không reset ở IRQ/refill/poll. Counter tồn tại sau halt đến lần start kế tiếp hoặc `nss_remove`; `nss_remove` gọi `debugfs_remove_recursive` trước halt/free (`nss_core.c:1637`); show chỉ đọc atomic, an toàn teardown; lỗi debugfs không ảnh hưởng boot/SSH/network/bootcount.
- **Gỡ**: xem mục 8; chỉ RAM theo `struct nss_core`, không file/pstore/flash; verifier kiểm `MX4DBG evt=NSS_DIAG`, `snapshot_valid`, `refill_full_ring_sos` trong `nss-wifi-drv.ko` rootfs.


## 6. Đọc, lọc và lưu log ra máy ngoài

Trên router (chỉ đọc, không ghi flash):
```sh
logread | grep 'MX4DBG'                 # syslog RAM
dmesg | grep 'MX4DBG'                   # kmsg/early boot + driver printk (có timestamp uptime)
logread | grep -E 'evt=(WIFI|USB|NSS|EDMA|PPE|ATH11K|WCSS|UPG)'
dmesg | grep -E 'evt=(USB|NSS|EDMA|PPE|NAND|WCSS|ATH11K|CPUFREQ|CPR4|WDT|TSENS|ZRAM|I2C|LED)'
```

### 6.1 Xác minh host key OpenSSH qua LuCI System Log (HTTPS đã pin)

Ảnh debug dùng OpenSSH (`openssh-server` + `openssh-keygen`); `/etc/init.d/sshd` (S50, chạy trước `rc.local`/S95done) tạo `/etc/ssh/ssh_host_ed25519_key` và file công khai `/etc/ssh/ssh_host_ed25519_key.pub` bằng `/usr/bin/ssh-keygen -N '' -t ed25519 -f ...`; `/etc/ssh/sshd_config` dùng `HostKey /etc/ssh/ssh_host_ed25519_key`. `mx4dbg-snapshot` chỉ đọc file `.pub` cố định, không mở private, và ghi `MX4DBG ... evt=SSH_HOSTKEY fp=SHA256:...` (hoặc `fp=unavailable`) vào syslog RAM tại boot và 15/60/180 s. LuCI System Log (`admin/status/logs/syslog` → `LogreadBox` → `/usr/libexec/syslog-wrapper` → `/sbin/logread -e ^`) đọc chính syslog RAM này.

Trước khi tin fingerprint mới, phải xác minh kênh HTTPS bằng SPKI đã lưu từ trước; không lấy chứng chỉ/SPKI từ kết nối mới làm tin cậy:

1. Trên máy quản trị cắm Ethernet, xác minh tuyến/neighbor theo mục 6.2.
2. So SPKI SHA-256 của `https://${ROUTER_LAN_IP}:443` với SPKI backup đã tin cậy. `BACKUP_CERT` phải là cert backup đã có từ trước, không phải cert lấy từ kết nối hiện tại:

```sh
BACKUP_CERT="${BACKUP_CERT:?duong dan cert backup da tin cay}"
pin_backup=$(openssl x509 -in "$BACKUP_CERT" -pubkey -noout | openssl pkey -pubin -outform DER | openssl dgst -sha256 -binary | openssl base64 -A)
pin_live=$(openssl s_client -connect "${ROUTER_LAN_IP}:443" -servername "${ROUTER_LAN_IP}" </dev/null 2>/dev/null | openssl x509 -pubkey -noout | openssl pkey -pubin -outform DER | openssl dgst -sha256 -binary | openssl base64 -A)
[ -n "$pin_backup" ] && [ "$pin_live" = "$pin_backup" ] || { echo "SPKI mismatch: STOP"; exit 1; }
```

   Nếu không có cert backup, không tính được/không khớp SPKI, hoặc trình duyệt báo lỗi chứng chỉ khác backup: **dừng**, không đăng nhập LuCI, không tin log/fingerprint từ kênh đó. Chỉ tiếp tục khi SPKI khớp backup; nếu dùng curl để kiểm tra thì phải kèm `--pinnedpubkey "sha256//${pin_backup}"`, không dùng `curl -k` đơn thuần.
3. Mở `https://${ROUTER_LAN_IP}/` → mục **System Log** (menu `System Log`, đường dẫn `admin/status/logs/syslog`). Lọc `MX4DBG` và tìm `evt=SSH_HOSTKEY`. Giá trị hợp lệ duy nhất là `fp=SHA256:...` (Ed25519); `fp=unavailable` nghĩa là không thể xác minh (thiếu/symlink/sai loại/lỗi keygen) → **không SSH**, dùng serial console hoặc kiểm tra lại.
4. Khi SSH lần đầu tới ảnh mới, dùng đúng alias và ép Ed25519 để so fingerprint hiển thị với `fp` đọc từ LuCI đã pin:

```sh
ssh -4 -b "${HOST_ETH_IP}" -o HostKeyAlias=mx4200v1-debug-lan -o HostKeyAlgorithms=ssh-ed25519 -o StrictHostKeyChecking=ask -o UpdateHostKeys=no root@"${ROUTER_LAN_IP}"
```

   Chỉ nhập `yes` khi fingerprint hiển thị **trùng khớp từng ký tự** với `fp` trên LuCI đã pin; đây là cách thêm khóa mới vào `known_hosts` cho alias `mx4200v1-debug-lan`. Không dùng `StrictHostKeyChecking=no`, `UserKnownHostsFile=/dev/null`, không tự động trả lời yes, không chép khóa cũ từ trước khi flash (kể cả `MX4200v1-admin.txt`/known_hosts cũ), không tin `ssh-keyscan` chưa đối chiếu. Nếu fingerprint khác, `unavailable`, hoặc không đọc được LuCI đã pin: dừng, không SSH.
5. Sau khi đã thêm và xác minh, các lệnh thu log dùng `StrictHostKeyChecking=yes` với cùng `HostKeyAlias` (mục 6.2). Nếu nhiều mốc `SSH_HOSTKEY` cho giá trị khác nhau hoặc đổi giữa chừng: không tin, không SSH; điều tra qua serial.

### 6.2 Thu log qua SSH chỉ trên tuyến Ethernet đã xác minh

**Cảnh báo**: không dùng địa chỉ mặc định `192.168.1.1` làm đích SSH, vì máy quản trị có thể đang có gateway WiFi khác cũng dùng IP đó. Chỉ dùng SSH khi ảnh đã có SSH hợp lệ (khóa/mật khẩu do người dùng tự cấu hình); ảnh debug mặc định **không** cho root đăng nhập SSH bằng mật khẩu/rỗng (xem mục 1 tài liệu custom). Không bật SSH, không đổi cấu hình mạng/flash, không dùng `StrictHostKeyChecking=no`, `UserKnownHostsFile=/dev/null` hay tự động chấp nhận host key mới/đổi sau flash. Chỉ dùng SSH sau khi đã xác minh fingerprint OpenSSH qua LuCI System Log HTTPS đã pin theo mục 6.1; nếu không, dừng.

Thực hiện trên máy quản trị đã cắm cáp Ethernet vào LAN MX4200v1 (không dùng WiFi của máy quản trị cho phiên này):

```sh
# 1. Xác định interface Ethernet vật lý và IPv4 DHCP hiện tại của nó (không dùng wlan/wl*).
ip -4 addr show
HOST_ETH_IF="${HOST_ETH_IF:?dat ten interface Ethernet da xac minh}"
HOST_ETH_IP="${HOST_ETH_IP:?dat IPv4 DHCP hien tai cua interface Ethernet da xac minh, khong dung IP WiFi}"
ROUTER_LAN_IP="${ROUTER_LAN_IP:?dat IPv4 LAN MX4200v1 da xac minh tu DHCP lease/neighbor}"

# 2. Xác nhận tuyến đi đúng interface Ethernet và có neighbor trên Ethernet đó.
ip -4 route get "${ROUTER_LAN_IP}" from "${HOST_ETH_IP}"   # phải hiện "dev ${HOST_ETH_IF}" và "src ${HOST_ETH_IP}"
ip -4 neigh show to "${ROUTER_LAN_IP}" dev "${HOST_ETH_IF}" # phải có lladdr đúng thiết bị (không dán MAC vào log)
```

Chỉ tiếp tục nếu `ip -4 route get` hiện đúng `dev ${HOST_ETH_IF}` và `src ${HOST_ETH_IP}`, và neighbor khớp thiết bị MX4200v1 đã biết. Nếu không xác nhận được tuyến/neighbor: **không SSH**; dùng trực tiếp LuCI System Log qua HTTPS đã đối chiếu SPKI theo mục 6.1 (hoặc `logread` qua serial console) trên tuyến đã xác minh, lọc/copy các dòng `MX4DBG`.

Khi đã có SSH hợp lệ, đã xác minh tuyến và đã đối chiếu `SSH_HOSTKEY` qua LuCI HTTPS pin (mục 6.1), dùng `ssh -b` theo IPv4 Ethernet hiện tại và `HostKeyAlias` riêng thiết bị (không trùng tên/địa chỉ với gateway WiFi cùng IP):

```sh
# Lần đầu: chỉ nhập yes khi fingerprint hiển thị trùng fp=... đọc từ LuCI HTTPS đã pin (mục 6.1).
ssh -4 -b "${HOST_ETH_IP}" -o HostKeyAlias=mx4200v1-debug-lan -o HostKeyAlgorithms=ssh-ed25519 -o StrictHostKeyChecking=ask -o UpdateHostKeys=no root@"${ROUTER_LAN_IP}"

# Sau khi alias đã được xác minh và thêm vào known_hosts:
ssh -4 -b "${HOST_ETH_IP}" -o HostKeyAlias=mx4200v1-debug-lan -o HostKeyAlgorithms=ssh-ed25519 -o StrictHostKeyChecking=yes root@"${ROUTER_LAN_IP}" 'logread | grep MX4DBG' > mx4200-debug-syslog.txt
ssh -4 -b "${HOST_ETH_IP}" -o HostKeyAlias=mx4200v1-debug-lan -o HostKeyAlgorithms=ssh-ed25519 -o StrictHostKeyChecking=yes root@"${ROUTER_LAN_IP}" 'dmesg | grep MX4DBG' > mx4200-debug-dmesg.txt
```

- Sau khi flash ảnh mới, host key OpenSSH có thể đổi (khóa trong `MX4200v1-admin.txt`/known_hosts cũ không được mặc định đúng); **không** tự xóa/chấp nhận key mới. Chỉ thêm/cập nhật `known_hosts` cho alias `mx4200v1-debug-lan` sau khi fingerprint Ed25519 hiển thị trùng `fp` của `SSH_HOSTKEY` đọc qua LuCI System Log HTTPS đã đối chiếu SPKI (mục 6.1). Nếu `fp=unavailable`, không đọc được LuCI, SPKI không khớp, hoặc fingerprint khác: không SSH; dùng serial console trên tuyến đã xác minh.
- Không đưa mật khẩu/khóa vào lệnh; không bật remote syslog (không đổi cấu hình mạng/flash). Trong ramfs/sysupgrade, log `UPG_*` ra console/kmsg; nếu cần lưu, chụp serial console hoặc đọc `logread`/`dmesg` trước khi reboot (RAM). Log mất khi reboot; pstore/ramoops chỉ được kiểm tra hiện diện, không được dùng để lưu log MX4DBG.

## 7. Hướng dẫn đo USB đọc không phá dữ liệu (chỉ sau khi tự flash, không thực hiện bởi agent)

Không ghi thiết bị USB, không format, không mount ghi. BusyBox trong ảnh **không có** `lsblk`, `blockdev` và `dd status=progress` (`CONFIG_LSBLK`/`CONFIG_BLOCKDEV`/`CONFIG_FEATURE_DD_STATUS` tắt); `dd` của BusyBox có `bs/count/if/of/iflag=direct` (`CONFIG_DD=y`, `CONFIG_FEATURE_DD_IBS_OBS=y`). Chỉ dùng lệnh có trong BusyBox:
```sh
# Liệt kê block device và kiểm tra đây đúng là ổ USB (chỉ xem tại chỗ, không dán serial/tên/MAC vào log).
ls /sys/block
SD=sdX                              # thay bằng tên ổ USB3 đã xác minh, KHÔNG đoán bừa
cat /sys/block/${SD}/removable      # phải là 1 với ổ USB rời
cat /sys/block/${SD}/size           # số sector 512 byte; tự tính giới hạn đọc, không vượt quá
readlink -f /sys/block/${SD}        # kiểm tra đường dẫn có thành phần usb; không dán đường dẫn vào log
grep -q " /dev/${SD}" /proc/mounts && echo "DANG MOUNT - KHONG DD" || echo "unmounted"

# Chỉ đọc, không bao giờ dùng of=/dev/sdX; count phải <= (size*512/1048576).
dd if=/dev/${SD} of=/dev/null bs=1M count=512 iflag=direct
```
- Kiểm tra kỹ `SD` là **đúng ổ USB3 test** và không mount trước khi chạy; nếu không chắc, dừng lại. Không ghi, không format, không dùng `dd of=` vào thiết bị; chỉ `if=/dev/${SD} of=/dev/null`. Nếu ổ nhỏ hơn 512 MiB, giảm `count` theo `size`; có thể dùng `count=1`/`count=64` để thử ngắn trước.
- `USB_SPEED speed=super-speed mbps=5000` / `speed=high-speed mbps=480` chỉ là tốc độ **link negotiated**; **không tính 5000 Mbps là thông lượng**. `dd` đo đọc thực tế (không ghi); ghi nhận thời gian bằng `date +%s` trước/sau nếu cần tính MB/s, hoặc đọc dòng tổng kết của `dd`/serial. So sánh với kỳ vọng USB3 SuperSpeed; nếu log chỉ High-Speed 480 hoặc có `USB_PORT_RETRY/FAIL`, kiểm tra cáp/port/nguồn/PHY. `USB_STORAGE driver=uas` vs `usb-storage` cho biết driver bind.
- Không log serial/VID/PID/tên thiết bị; không đưa tên/model ổ vào lệnh/log MX4DBG.

## 8. Giới hạn và cách tắt/gỡ sạch về bản thường

- Log chỉ có trong nhánh debug; nhánh `mx4200v1-custom` giữ nguyên (không debug file, không patch, nhãn Custom, ảnh cũ `69df23a30b` + bằng chứng cũ còn nguyên).
- Trên bản debug, mọi thứ tự động bật qua overlay/patch; không có switch runtime. Muốn về bản thường: checkout nhánh `mx4200v1-custom` (hoặc `git revert` các commit debug). Nếu gỡ thủ công:
  - Xóa `custom-rootfs/lib/mx4dbg.sh`, `custom-rootfs/usr/sbin/mx4dbg-snapshot`, `custom-rootfs/etc/init.d/mx4dbg`, symlink `custom-rootfs/etc/rc.d/S97mx4dbg`; khôi phục `custom-rootfs/etc/uci-defaults/99-mx4200v1-custom` về bản thường. Bản mới không còn `custom-rootfs/etc/rc.local`.
  - Khôi phục `package/kernel/nss-wifi-drv/files/nss-wifi.init`, `package/kernel/nss-wifi-drv/src/{nss_core.c,nss_wifili.c,nss_meminfo.c,nss_ring.c}`.
  - Khôi phục `target/linux/qualcommax/ipq807x/base-files/lib/upgrade/platform.sh`, `target/linux/qualcommax/files/drivers/net/ethernet/qualcomm/{qca_edma.c,qca_ppe_main.c,qca_ppe_flow_offload.c}`.
  - Xóa `target/linux/qualcommax/patches-7.3/0990-mx4dbg-usb-core-xhci-dwc3-storage-phy.patch`, `0991-mx4dbg-soc-mtd-wcss-clocks-thermal-storage.patch`, `package/kernel/mac80211/patches/ath11k/999-mx4dbg-ath11k-lifecycle.patch`.
  - Khôi phục config/verifier/build scripts về bản thường (`configs/mx4200v1-custom.config`, `scripts/mx4200v1-custom/{build.sh,prepare.sh,verify-config.sh,verify-artifacts.sh,verify-rootfs.py}`), xóa test `tests/mx4dbg-mock.sh`, `tests/rc-local-restore-mock.sh`; khôi phục `verify-mocks.sh`.
  - **Thiết bị đã từng chạy ảnh debug cũ**: gỡ legacy hook khỏi `/etc/rc.local` (xóa đúng comment/hook MX4DBG `mx4dbg-snapshot boot`, giữ lệnh người dùng; không để lại hook trong backup/production), xóa `/etc/init.d/mx4dbg` và `/etc/rc.d/S97mx4dbg` nếu có; kiểm tra `grep -nE 'MX4DBG|mx4dbg' /etc/rc.local` phải rỗng.
  - Xóa/khôi phục tài liệu nếu muốn; không có thay đổi thư mục mạng/không ghi flash nên chỉ cần build lại ảnh thường và kiểm tra.
  - **Gỡ bộ đếm NSS diag khỏi nguồn debug (khi về production)**: xóa `package/kernel/nss-wifi-drv/src/nss_diag.h`; bỏ `#include "nss_diag.h"` và `struct nss_diag diag;` trong `nss_drv.h` (và `#include <asm/barrier.h>` nếu không còn dùng); bỏ enum/lời gọi `nss_diag_*` và tham số nguồn `nss_refill(..., src)` trong `nss_ring.c` (trả lại `nss_refill(core, budget)`); bỏ `nss_diag_seq_emit/show/fops`, `debugfs_create_file("diag", ...)` và marker `MX4DBG evt=NSS_DIAG` trong `nss_core.c`; xóa test `tests/nss_diag_test.c`, `tests/nss_diag_barrier_test.c`, `tests/nss_diag_barrier_mutation.py`, `tests/nss_refill_harness.c`, `tests/nss_refill_extract.py`, `tests/nss-diag-mock.sh`; khôi phục `verify-mocks.sh`, `verify-artifacts.sh`, `prepare.sh` nếu muốn. Counter chỉ ở RAM theo `struct nss_core`, reset mỗi `nss_rings_start`, mất khi unload/revert; không có file/flash. Kiểm tra: `! grep -RInE 'nss_diag|NSS_DIAG|refill_posted_sos|snapshot_valid' package/kernel/nss-wifi-drv scripts/mx4200v1-custom --exclude=DEBUG-LOGS.md`.
- Kiểm tra đã gỡ sạch (trên bản thường):
  ```sh
  test ! -e custom-rootfs/lib/mx4dbg.sh
  test ! -e custom-rootfs/usr/sbin/mx4dbg-snapshot
  test ! -e custom-rootfs/etc/init.d/mx4dbg
  test ! -L custom-rootfs/etc/rc.d/S97mx4dbg
  test ! -e custom-rootfs/etc/rc.local
  test ! -e target/linux/qualcommax/patches-7.3/0990-mx4dbg-usb-core-xhci-dwc3-storage-phy.patch
  test ! -e package/kernel/mac80211/patches/ath11k/999-mx4dbg-ath11k-lifecycle.patch
  ! grep -RInE 'MX4DBG|mx4dbg|WIFI_TIMEOUT|WIFI_CORE|UPG_PRE|UPG_NAND' \
      custom-rootfs package target/linux/qualcommax scripts/mx4200v1-custom \
      --exclude=DEBUG-LOGS.md
  git diff e030101f21 -- . ':!DEBUG-LOGS.md'   # phải rỗng khi đã revert hết
  ```
- Không thêm phụ thuộc/build requirement; nếu helper/logger lỗi hoặc thiếu, boot/upgrade vẫn hoạt động như bản thường (đã kiểm bằng mock trước/sau cho success/fail/mất logger).

## 9. Bằng chứng build/debug và kiểm chứng

### 9.1 Bản build DEBUG trước (6197974752, giữ nguyên)

- **Nhánh/commit code**: `mx4200v1-custom-debug`, commit code `6197974752` (trên nền `e030101f21`/code thường `69df23a30b`); commit tài liệu sau đó chỉ sửa `DEBUG-LOGS.md`. Revision trong ảnh/metadata: `r0+39718-6197974752`.
- **Build**: WSL Debian 13 (trixie), user `taan`, incremental thật trong cây đã có cache (không `make clean`/không build lại từ đầu, không chạy trùng); `SOURCE_DATE_EPOCH=1797642806`. Kernel được prepare lại do tăng patch hash, áp `0990`/`0991`; mac80211 patch `999` áp vào backports; NSS/EDMA/PPE source trong fork được biên dịch lại; kết quả `exit=0`, `VERIFY OK`.
- **Ảnh debug xuất riêng Windows** (không ghi đè ảnh cũ):
  - `E:\wifi-free-blan\firmware\candidates\mx4200v1-custom-debug-6197974752\openwrt-mx4200v1-debug-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin`
  - size: `22446373` byte; SHA-256: `39976e90dc25670615c50615ead041d5786864ad060e3d2fe9b0567f1149df73`.
  - `SHA256SUMS`: `config.buildinfo` `eecc1559222de949b5dc5fed485e44d7056012e562505a2ecc3f5bd5e88d7671`; `sysupgrade-metadata.json` `2479f021132cde1f39ac4ccfc5a2786b9ca9618b73aa6089276cc4f79e25db96`; `sha256sum -c SHA256SUMS` OK.
- **Nhãn/metadata**: `DISTRIB_ID='OpenWrt-MX4200v1-Debug'`, `DISTRIB_RELEASE='debug-1.0'`; metadata `metadata_version 1.1`, `compat_version 1.0`, `supported_devices ["linksys,mx4200v1"]`, `dist OpenWrt-MX4200v1-Debug`, `version debug-1.0`, `target qualcommax/ipq807x`, `board linksys_mx4200v1`, `revision r0+39718-6197974752`.
- **FIT kernel**: `5959436` byte ≤ `6291456`, headroom `332020`, magic `d00dfeed`, delta so mốc tham chiếu `-189572`; `fit_limit` và `fit_structure`/`fit_hash` đều PASS bởi cross-check.
- **Marker thật trong kernel/module đã biên dịch** (`verify-artifacts.sh` báo):
  - Compiled marker OK: `MX4DBG evt=EDMA_`, `PPE_`, `NAND_`, `WCSS_`, `CPUFREQ_`, `CPR4_`, `WDT_`, `TSENS_`, `ZRAM_`, `I2C_QUP_`, `LED_PCA963X_`, `USB_`, `NSS_`, `ATH11K_` trong `vmlinux` + module rootfs; `EDMA_`, `PPE_`, `NAND_`, `WCSS_` xác nhận trong `vmlinux` (built-in).
  - Module marker OK: `nss-wifi-drv.ko` (`NSS_`), `ath11k.ko` (`ATH11K_`), `dwc3.ko`/`xhci-hcd.ko`/`usb-storage.ko`/`uas.ko` (`USB_`).
  - `cmp` xác nhận `/etc/init.d/nss-wifi` và `/lib/upgrade/platform.sh` trong rootfs trùng byte nguồn fork; rootfs có `/lib/mx4dbg.sh`, `/usr/sbin/mx4dbg-snapshot` executable, `/etc/rc.local` hook.
- **Offline mock (trước/sau, success/fail/mất logger, giới hạn log, mồi rò dữ liệu)**:
  - `UPGRADE MOCK OK: slots, preserve-slot, invalid/read/write/mktemp errors, stale file, caller stop, debug logger fallback` — test thêm `UPG_PRE/UPG_ENV/UPG_NAND/UPG_FAIL`, logger fail/mất logger vẫn đúng exit, fallback kmsg/console, không rò `MOCK_UBOOT_SECRET/MOCK_SECRET_ENV`.
  - `NSS-WIFI MOCK OK: timeout keeps marker and skips core boot; ready boots after marker; marker failure/logger loss stays safe` — test `WIFI_MARKER/MOD/TIMEOUT/READY/CORE/FALLBACK`, logger fail/mất logger không đổi exit/không boot sai.
  - `MX4DBG MOCK OK` — helper cắt dòng ≤480 ký tự (dòng log thực tế len 490 kèm tag logger), logger fail/mất socket fallback kmsg, snapshot đủ `BOOT/IDENT/BOOTPART/UBI_OVERLAY/PSTORE/WIFI/USB/EDMA_PPE/WAN/SVC/DRV/RES`, đúng 3 mốc 15/45/120 s, one-shot boot, không rò `MOCK_SECRET_*`/MAC/IP mồi.
  - `OFFLINE DEFAULTS OK: eth1 overlay, failed commit handling, user queue preserved, HTTPS comment ignored`.
- **Cross-check độc lập** bằng `recovery/mx4200v1-check/check-sysupgrade.ts` với SHA-256 bản debug:
  ```
  bun recovery/mx4200v1-check/check-sysupgrade.ts <debug-sysupgrade.bin> --sha256 39976e90dc25670615c50615ead041d5786864ad060e3d2fe9b0567f1149df73
  MX4200v1 offline sysupgrade precheck (read-only): PASS
  OK [sha256] match 39976e90...
  OK [fwtool] magic FWx0, version 1, metadata size 293, JAMCRC 0xdbcbacf7 verified
  OK [metadata] metadata 1.1, compat 1.0, board linksys_mx4200v1, target qualcommax/ipq807x, supported_devices [linksys,mx4200v1]
  OK [tar_layout] ustar entries ok ... zero padding before metadata
  OK [tar_control] CONTROL = "BOARD=linksys_mx4200v1\n"
  OK [fit_limit] FIT kernel 5959436 bytes <= 6291456 (headroom 332020)
  OK [fit_structure] FDT totalsize 5959436, structure/strings/rsvmap valid, 2 image node(s)
  OK [fit_hash] 4 FIT image hash(es) verified (crc32, sha1)
  OK [squashfs_root] squashfs 4.0, xz, block_size 262144, bytes_used 16473946, padding zero
  FLASH_ELIGIBLE: NO — Offline precheck only
  ```
- **Giữ ảnh custom 69df23a30b + bằng chứng cũ**: `E:\wifi-free-blan\firmware\candidates\mx4200v1-custom-69df23a30b\...squashfs-sysupgrade.bin` vẫn hash `b8628aab594c53e2d6ae1753cf717b2a770cece76fede908b5be64a6cc1afecd`; `dist/` Linux cũ vẫn hash trên; ảnh gốc official trong `firmware/` không bị ghi đè; ảnh thường trong `bin/targets/.../old-normal-69df23a30b/` chỉ được dời sang thư mục con để target output incremental chỉ còn đúng một ảnh debug, không xóa.
- **Kiểm tra gỡ sạch**: archive sạch của nhánh thường `mx4200v1-custom` (HEAD `e030101f21`) không có `custom-rootfs/lib/mx4dbg.sh`, `usr/sbin/mx4dbg-snapshot`, patch `0990/0991/999`; `grep -RInE 'MX4DBG|mx4dbg|WIFI_TIMEOUT|WIFI_CORE|UPG_PRE|UPG_NAND' custom-rootfs package target/linux/qualcommax scripts/mx4200v1-custom --exclude=DEBUG-LOGS.md` không có kết quả. Nhánh production/ảnh cũ giữ nguyên mặc định.
- **Dòng tham chiếu driver** (tại commit `6197974752`): `nss_core.c:448,451,534,749,856,861,882,926,933,944,947,984,999,1004,1009,1019,1029,1053,1084,1462,1601`; `nss_meminfo.c:365,367`; `nss_ring.c:619,634,946,950`; `nss_wifili.c:245,361,409,1173,2561,2712,2744,2749,2767,2806,2845`; `qca_edma.c:376,2669,2847,4428,4433,4459,4506,4535,5051,5066`; `qca_ppe_main.c:1081,1785,1860,3113,3122,3142,3177,3463,3474`; `qca_ppe_flow_offload.c:2307`. Kernel driver patch thêm: `0990-mx4dbg-usb-core-xhci-dwc3-storage-phy.patch` (dwc3-qcom/core/host, xhci-plat/hub, core/hub, uas/usb-storage, phy qmp/qusb2), `0991-mx4dbg-soc-mtd-wcss-clocks-thermal-storage.patch` (qcom_nandc, qcom_q6v5_wcss_sec, qcom-cpufreq-nvmem, cpr4, qcom-wdt, tsens, zram, i2c-qup, leds-pca963x), `999-mx4dbg-ath11k-lifecycle.patch` (ath11k core/ahb/qmi).
- **Giới hạn**: chưa flash/chạy trên phần cứng thật; mọi kiểm chứng là tĩnh/build/offline mock/cross-check. Không đo tốc độ USB thực hay NSS runtime trên router (theo yêu cầu không chạm router/không ghi USB); log USB chỉ cho biết link negotiated và driver storage/UAS, còn throughput phải đo đọc BusyBox-compatible `dd if=/dev/$SD of=/dev/null bs=1M count=... iflag=direct` sau khi tự flash. Log `UPG_*` không thấy bước flash đầu từ firmware official. Log nằm RAM/kmsg, mất khi reboot; không dùng pstore để lưu log.

### 9.2 Bản build DEBUG mới thêm SSH_HOSTKEY (c010692041)

> Lưu ý sau khi chạy thực tế: backup official giữ `/etc/rc.local` stock đè hook debug của ảnh này nên mất snapshot. Ảnh `c010692041` đã cài không bị sửa; fix nguồn cho lần build sau ở mục 9.3.
- **Nhánh/commit code**: `mx4200v1-custom-debug`, commit code `844a6542ac` (thêm `SSH_HOSTKEY`, verifier, mock) và `c010692041` (sửa điều kiện verifier default `/usr/bin/ssh-keygen`); commit tài liệu sau đó chỉ cập nhật `DEBUG-LOGS.md`. Revision trong ảnh/metadata: `r0+39722-c010692041`; `profiles.json` `git_commit=c01069204127d32498d3e8120971b775750f4081`.
- **Build incremental**: WSL Debian 13 (trixie), `PATH` có `local-tools/bin` cho `gawk`/`wget` host; `bash scripts/mx4200v1-custom/build.sh` (không `make clean`), `SOURCE_DATE_EPOCH=1797642806`; kết quả `BUILD_SH_EXIT=0`, `VERIFY OK`.
- **Ảnh debug mới xuất riêng** (không ghi đè ảnh cũ):
  - `E:\wifi-free-blan\firmware\candidates\mx4200v1-custom-debug-c010692041\openwrt-mx4200v1-debug-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin`
  - size `22446373` byte; SHA-256 `9f52c5233b7f8856b8f84405b148585882d1ba9136bebf3b694913482c472588`.
  - `sha256sums` trong candidate: `config.buildinfo` `eecc1559222de949b5dc5fed485e44d7056012e562505a2ecc3f5bd5e88d7671`; `sysupgrade-metadata.json` `df0e55cf9e6559c754e1b977f05b2c5f8bbde07fc3aef024c157306acfc6104c`; `verify-artifacts.log` kết thúc `VERIFY OK`.
- **Nhãn/metadata**: `DISTRIB_ID='OpenWrt-MX4200v1-Debug'`, `DISTRIB_RELEASE='debug-1.0'`; metadata `metadata_version 1.1`, `compat_version 1.0`, `supported_devices ["linksys,mx4200v1"]`, `dist OpenWrt-MX4200v1-Debug`, `version debug-1.0`, `target qualcommax/ipq807x`, `board linksys_mx4200v1`, `revision r0+39722-c010692041`.
- **FIT kernel**: `5959432` byte ≤ `6291456`, headroom `332024`, magic `d00dfeed`, delta so mốc tham chiếu `-189576`; `verify-artifacts.sh` báo `FIT kernel OK`; checker Bun xác nhận `fit_limit`, `fit_structure`, `fit_hash` (4 hash).
- **Rootfs verification**: `verify-rootfs.py` PASS các kiểm tra mới: `mx4dbg-snapshot` có `SSH_HOSTKEY`, gọi ở boot + post; file snapshot trong SquashFS có `SSH_KEYGEN="${MX4DBG_SSH_KEYGEN:-/usr/bin/ssh-keygen}"`, `ssh_host_ed25519_key.pub`, `ssh-keygen -l -E sha256 -f "$pub"`, `fp="unavailable"`; `/etc/init.d/sshd` sinh key bằng `/usr/bin/ssh-keygen -N '' -t $type -f $key`, `/etc/ssh/sshd_config` có `HostKey /etc/ssh/ssh_host_ed25519_key`, symlink `usr/bin/ssh-keygen -> /usr/libexec/ssh-keygen-openssh`; chuỗi LuCI System Log (`luci-mod-status` `syslog.js`/menu/ACL, `syslog-wrapper` → `/sbin/logread -e ^`, `/sbin/logd`, symlink `logread -> /usr/libexec/logread-ubox`, `logger -> busybox`) hiện diện; marker kernel/module và `cmp` nss/platform vẫn OK; output `VERIFY OK`.
- **Mock tests**: `UPGRADE MOCK OK`, `NSS-WIFI MOCK OK`, `MX4DBG MOCK OK`, `OFFLINE DEFAULTS OK` đều PASS. `mx4dbg-mock.sh` thêm test khóa công khai test thật (Ed25519 + RSA) và fake keygen: chỉ log token `fp=SHA256:...` (gồm token có `+`/`/`), không log raw pub/comment/private decoy/stderr; thiếu `.pub`, symlink, sai loại RSA, malformed, keygen lỗi/thiếu, token sai độ dài, sai type, nhiều dòng đều chỉ log `fp=unavailable`; boot + 3 mốc post ghi đúng 4 lần `SSH_HOSTKEY`; logger fail fallback kmsg vẫn chỉ token; exit luôn 0.
- **Checker Bun độc lập toàn bộ SquashFS**:
  - `bun recovery/mx4200v1-check/check-sysupgrade.ts <new.bin> --sha256 9f52c5233b7f8856b8f84405b148585882d1ba9136bebf3b694913482c472588` → `PASS`; fwtool `FWx0` metadata 293 JAMCRC `0xbb5fc1c2`; tar layout/CONTROL OK; FIT 5959432 bytes headroom 332024, 4 FIT hashes verified; squashfs 4.0 xz bytes_used `16474842`, padding zero; `FLASH_ELIGIBLE: NO`.
  - `bun recovery/mx4200v1-check/verify-squashfs-rootfs.ts <new.bin> --sha256 9f52c523...` → `PASS`; `rootfs_full_read`: 154 dirs, 1290 regular files (54993637 bytes), 277 symlinks (4106 bytes), 1 special char device `dev/console` (không tạo), 1723/1723 inodes, 58/58 fragments, 17 metadata + 243 data blocks; regular content SHA-256 `f6fa53fc09e558b795419f3b50f7f99e1e0b2b82517538f3173b26338e9740f4`; tree digest `fd9f1f9720b9bda91627b169449709afe5f3df7273f1eec3f1c61e6d26a165ef`; `FLASH_ELIGIBLE: NO`.
- **Ảnh cũ giữ nguyên**: debug `6197974752` vẫn SHA-256 `39976e90dc25670615c50615ead041d5786864ad060e3d2fe9b0567f1149df73`; custom `69df23a30b` vẫn `b8628aab594c53e2d6ae1753cf717b2a770cece76fede908b5be64a6cc1afecd`. Không chạm router, không flash; chỉ kiểm tra offline.
- **Review offline / giới hạn**: không thấy lỗi nghiêm trọng ngăn build trong instrumentation cũ; `log_ssh_hostkey` chỉ đọc `.pub`, validate chặt một dòng/type/token, mọi lỗi nuốt và không đổi exit; `ssh-keygen` chạy đồng bộ ngắn ở boot + 3 mốc hữu hạn, không sleep thêm. Chưa test phần cứng thật/không có UART; nếu `SSH_HOSTKEY` là `unavailable` hoặc fingerprint không khớp thì không được tin khóa mới/không SSH. Trước khi flash vẫn cần xác nhận thiết bị, slot, backup, khôi phục và phê duyệt rõ ràng; offline PASS không phải authorization.

### 9.3 Sửa hook boot sau ảnh c010692041 (chưa build ảnh mới)

- **Hiện tượng/nguyên nhân**: backup official giữ `/etc/rc.local` (`keep.d/base-files-essential`) và restore đè hook debug trong overlay `custom-rootfs/etc/rc.local` của ảnh c010; mất snapshot. Không sửa ảnh c010 đã cài, không build firmware mới, không truy cập router/backup thật.
- **Sửa nguồn** (commit `d02636f13d` trên `mx4200v1-custom-debug`): bỏ `custom-rootfs/etc/rc.local`; thêm init service `custom-rootfs/etc/init.d/mx4dbg` (`START=97`, gọi `mx4dbg-snapshot boot` nền, trả về ngay) + symlink chuẩn `custom-rootfs/etc/rc.d/S97mx4dbg -> ../init.d/mx4dbg`; `prepare.sh` giữ mode 0755 và tạo lại symlink. `mx4dbg-snapshot` nhận one-shot bằng `( set -C; : > "$DONE" )` atomic; mặc định `run_boot_snapshot` chạy nền hữu hạn (`MX4DBG_NO_SPAWN=1` chỉ test sync), không chặn boot; legacy `rc.local` hook (nếu backup cũ còn) và service mới cùng gọi nhưng guard chỉ cho một lần. Không sửa `/etc/rc.local` người dùng; service không chạm rc.local/SSH/network/bootcount.
- **Verifier**: `verify-rootfs.py` kiểm tra init service/symlink, không có hook MX4DBG trong `/etc/rc.local`, guard atomic/async; `verify-artifacts.sh` kiểm tra overlay không có `etc/rc.local`, init service khớp source, syntax; `verify-mocks.sh` chạy regression mới.
- **Regression test** `scripts/mx4200v1-custom/tests/rc-local-restore-mock.sh`: mô phỏng sysupgrade restore `/etc/rc.local` stock, custom và legacy hook lên overlay mới; đo thời gian hook, chờ worker hữu hạn `post180`, đếm `BOOT`, kiểm tra `DRV`, hash `/etc/rc.local` không đổi, lệnh custom còn chạy, gọi service lần hai vẫn một snapshot, keep list có `/etc/rc.local` và không có mx4dbg/S97mx4dbg.
  - **Trước khi sửa**: `RC-LOCAL RESTORE MOCK FAILED: 15 failure(s)` — overlay còn `rc.local`, thiếu init/symlink; restore stock/custom cho `BOOT count=0`; legacy hook chạy đồng bộ `elapsed_ms=1123`, marker đã có.
  - **Sau khi sửa**: `RC-LOCAL RESTORE MOCK OK` — stock/custom/legacy đều trả về nền (~4–6 ms), worker hữu hạn xong `phase=post180`, đúng 1 `BOOT` + có `DRV`, `/etc/rc.local` hash không đổi, lệnh custom vẫn chạy, gọi service lần 2 vẫn count=1. `verify-mocks.sh` đầy đủ: `UPGRADE MOCK OK`, `NSS-WIFI MOCK OK`, `MX4DBG MOCK OK`, `RC-LOCAL RESTORE MOCK OK`; syntax `py_compile`, `bash -n`, `sh -n` OK.
  - Verifier mới chạy trên rootfs trích từ ảnh c010 trong `/tmp` (không sửa ảnh) với overlay mới + stock `/etc/rc.local`: PASS; ca âm còn hook cũ: FAIL `debug hook must not be installed in /etc/rc.local`.
- **Chưa làm/giới hạn**: không build firmware mới, không đổi ảnh c010 `9f52c523...` hay ảnh cũ; không chạm router/backup thật; chưa chạy init service/procd thật trên router (chỉ mock `rc.common` + `/etc/rc.local` trong temp root); lần build sau cần chạy lại `verify-artifacts.sh`/`verify-rootfs.py`/checker và test thực tế trước khi dùng. Khi về production phải gỡ thêm legacy hook khỏi `/etc/rc.local` trên thiết bị (mục 8).

### 9.4 Bản build DEBUG bộ đếm NSS SOS/refill (61ffcc11c7) (schema v1 lịch sử; NO-GO đã sửa ở 9.5)

- **Commit (nhánh `mx4200v1-custom-debug`)**: `2f0b2fc611` driver + `nss_diag.h`; `98cfe4a7b7` test/verifier; `61ffcc11c7` dọn đúng file legacy `files/etc/rc.local` byte-identical khi incremental; commit tài liệu riêng sau đó. Cây WSL sync ở `61ffcc11c7`; ảnh mới gồm cả fix S97/9.3 và bộ đếm mới.
- **TDD**: RED `recovery/nss-diag-61ffcc11c7/red.log`: compile `nss_diag_test.c` lỗi `fatal error: nss_diag.h: No such file or directory`, `RED_RC=1`. GREEN `green.log`/`verify-mocks.log`: `NSS-DIAG UNIT OK`, `NSS-DIAG MOCK OK`, `UPGRADE MOCK OK`, `NSS-WIFI MOCK OK`, `MX4DBG MOCK OK`, `RC-LOCAL RESTORE MOCK OK`; `verify-defaults.sh`: `OFFLINE DEFAULTS OK`. Test C dùng logic thật `nss_diag.h` + atomic builtin: full/partial/zero/cap/ring_full/alloc/map/lent/other, tách nguồn SOS/N2H, giá trị >32-bit (`6,442,450,941`), 4 luồng × 25k, đọc không reset/không pointer.
- **Build incremental**: WSL `bash scripts/mx4200v1-custom/build.sh` (không clean), `BUILD_SH_EXIT=0`, `VERIFY OK`. Lần build đầu ở `98cfe4a7b7` fail verifier `debug hook must not be installed in /etc/rc.local` vì cây incremental còn `files/etc/rc.local` cũ; `61ffcc11c7` chỉ xóa đúng file legacy byte-identical trong `prepare.sh`, không sửa rc.local tùy biến; build lại pass.
- **Ảnh mới xuất riêng** (không ghi đè c010/ảnh cũ): `E:\wifi-free-blan\firmware\candidates\mx4200v1-custom-debug-61ffcc11c7\openwrt-mx4200v1-debug-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin`
  - size `22446373` byte; SHA-256 `e87beae1935d1612755f3fdc363b74834cef8bd7490ab5e8118210ac153a5eef`; metadata `r0+39728-61ffcc11c7`, `dist OpenWrt-MX4200v1-Debug`, `version debug-1.0`, `board linksys_mx4200v1`, target `qualcommax/ipq807x`; `config.buildinfo` `eecc1559...`; `sysupgrade-metadata.json` `90cb48bf...`.
  - **FIT kernel**: `5959424` byte ≤ `6291456`, headroom `332032`, magic `d00dfeed`; Bun `check-sysupgrade.ts --sha256 e87beae...`: PASS, fwtool `FWx0` metadata size `293` JAMCRC `0x252859a0`, 4 FIT hash verified, squashfs 4.0 xz bytes_used `16475922`, padding zero, `FLASH_ELIGIBLE: NO`.
  - **Rootfs/module**: `verify-artifacts.log` module marker `nss-wifi-drv.ko (MX4DBG evt=NSS_)`, `nss-wifi-drv.ko (MX4DBG evt=NSS_DIAG)`, rootfs verification OK, `VERIFY OK`. Rootfs thực: `etc/init.d/mx4dbg` 412 byte 0755; `etc/rc.d/S97mx4dbg -> ../init.d/mx4dbg`; `etc/rc.local` stock 132 byte không có MX4DBG; `etc/init.d/sshd`, `usr/bin/ssh-keygen`, snapshot còn `SSH_HOSTKEY`; APK DB có `kmod-nss-wifi-drv`, `openssh-server`, `openssh-keygen`, `logd`, `luci-mod-status`; `lib/modules/7.3.9/nss-wifi-drv.ko` ELF ARM aarch64 relocatable 220424 byte SHA-256 `377f2b0e5d8123fbbab5378c8d846b62973849d114e3ef62dd7d0a7316cc6f66`, marker `MX4DBG evt=NSS_DIAG`, `diag_version`, `irq_sos`, `sos_polls_zero`, `sos_zero_cap/ring_full`, `refill_posted_sos`, `refill_fail_alloc/map/lent_sos`.
  - **Bun full SquashFS**: `verify-squashfs-rootfs.ts --sha256 e87beae...`: PASS; 154 dirs, 1291 regular files (54999778 bytes), 278 symlinks (4122 bytes), 1 char dev `dev/console` (không tạo), 1725/1725 inodes, 58/58 fragments, regular content SHA-256 `0b2859bcb07c7b26020bb896ee6d23d6c43fdfd747d5a4fd816729afa6595d8b`, tree digest `4f4f6b82963832ab51e313d73fa2c25906f3f1c9706bdadd18d16d5820f90f79`; `FLASH_ELIGIBLE: NO`.
  - **Bằng chứng riêng**: `recovery/nss-diag-61ffcc11c7/{red,green,verify-mocks,verify-defaults,verify-artifacts,build,check-sysupgrade,verify-squashfs-rootfs}.log|json`, `inspect-rootfs.txt`, `commits.txt`, `diff-stat.txt`, `sha256-images.txt`. Ảnh cũ giữ nguyên: c010 `9f52c523...`, debug 619 `39976e90...`, custom 69df `b8628aab...`. Không chạm router/flash/publish.
- **Giới hạn**: test offline dùng header/atomic thật + wiring tĩnh; chưa chạy module/kernel trên router, chưa đo overhead thực tế (chỉ ước lượng: 1 atomic64_inc mỗi ISR SOS, một batch atomic mỗi refill call, 1–2 atomic mỗi SOS poll, 27 atomic mỗi lần đọc `diag`); không có `post_fail` vì code không có nhánh lỗi post; các dòng debugfs đọc atomic riêng nên snapshot không nhất quán tuyệt đối khi đang cập nhật; counter reset ở `nss_rings_start` kế tiếp và mất khi remove/revert; chưa xác nhận hành vi firmware thật.

### 9.5 Sửa NO-GO sau review 61ffcc11c7 (schema v2, 92ac11274d)

- **Review đầu vào**: `recovery/nss-diag-61ffcc11c7/independent-review.md` (NO-GO finding 1: full luôn 0 do tối đa 127; finding 2: test chỉ helper/grep; finding 3: log debugfs ok không kiểm return; finding 4: snapshot/reset) và `cost/summary.md`. Không chạm router, không load module, không flash.
- **Commit nhánh `mx4200v1-custom-debug`**: `a5f7296f96` driver v2; `92ac11274d` harness/test/verifier; commit tài liệu riêng sau đó. WSL ở `92ac11274d`.
- **Sửa**:
  - Finding 1: `NSS_RING_ENTRIES=128`, thêm `NSS_RING_USABLE_ENTRIES=127` (`nss_drv.h:34,36`); `nss_refill` vẫn budget 128 ở hai caller, lỗi lấp tối đa 127; helper dùng `target=min(budget,127)` (`nss_diag.h:100-105,116-191`), tách `full_budget`/`full_ring`/`full_other` và `partial_ring/cap/alloc/map/lent/other`; không đổi logic cấp buffer, caller budget, barrier, IRQ, khóa. Ghi rõ không đọc runtime firmware do không chạm router; contract descriptor size=128 trong `nss_meminfo.c:256,266`, usable thực tế theo guard là 127.
  - Finding 2: `nss_refill_extract.py` trích nguyên `nss_refill`, `nss_poll_sos` và call N2H thực từ `nss_ring.c`; `nss_refill_harness.c` biên dịch/chạy với stub an toàn cho ring 128 chừa 1, wrap/đã chiếm chỗ, cap, zero, partial alloc/map/lent fail, full 127, budget nhỏ (3/127/200/0), tách nguồn SOS/N2H, reset snapshot; `nss-diag-mock.sh` chạy thêm mutation swap caller SOS↔N2H và bắt buộc harness fail.
  - Finding 3: `nss_probe` lưu `diag_file = debugfs_create_file("diag", ...)`, chỉ in `result=ok` khi `!IS_ERR_OR_NULL(diag_file)`, còn lại `result=fail` (`nss_core.c:1619-1624`); verifier kiểm thêm marker `snapshot_valid`, `refill_full_ring_sos` trong `nss-wifi-drv.ko`.
  - Finding 4 + cost: schema v2 (47 dòng) đọc mỗi atomic một lần vào local, tính tổng từ cùng snapshot; thêm `snapshot_seq` lẻ/chẵn + `snapshot_valid`; ``struct nss_diag`` căn 64 byte; gom outcome/reason một atomic mỗi refill (+1 posted nếu filled>0), bỏ atomic riêng cho calls/zero/fail/ số poll zero, giảm writes so với v1; hướng dẫn bỏ mẫu `snapshot_valid=0`, seq đổi hoặc delta âm/không ổn định khi traffic.
- **RED/GREEN/mutation** (`recovery/nss-diag-92ac11274d/`):
  - `red-harness.log`: schema-v2 harness chạy trên source/header thật `61ffcc11c7` → `NSS-REFILL HARNESS FAILED: 30 failure(s)` (`RED_HARNESS_RC=1`), gồm `ring127-full-sos`: `refill_full_sos 0 != 1`, `refill_partial_sos 1 != 0`, `diag_version 1 != 2`; `budget-3`: thiếu `full_budget`; `wrap-occupied`: thiếu `partial_ring`; zero/partial fail/source/reset cũng fail.
  - `green.log`: `NSS-DIAG UNIT OK`, `NSS-REFILL HARNESS OK` (real `nss_refill`/`nss_poll_sos`/call N2H, ring=128 usable=127), `NSS-DIAG MUTATION OK`, `NSS-DIAG MOCK OK`. `verify-mocks.log`: `UPGRADE MOCK OK`, `NSS-WIFI MOCK OK`, `MX4DBG MOCK OK`, `RC-LOCAL RESTORE MOCK OK`, `NSS-DIAG UNIT/HARNESS/MUTATION/MOCK OK`; `verify-defaults.log`: `OFFLINE DEFAULTS OK`.
  - `mutation-swap.log`: copy source hoán đổi đúng hai đối số nguồn tại caller (`mutation-swap.diff`); harness thực fail `24 failure(s)`, `MUTATION_SWAP_RC=1`.
- **Build/ảnh mới** (incremental WSL, không clean): `BUILD_SH_EXIT=0`, `VERIFY OK`; candidate riêng `E:\wifi-free-blan\firmware\candidates\mx4200v1-custom-debug-92ac11274d\openwrt-mx4200v1-debug-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin` size `22446373`, SHA-256 `1897aabb8fe4febb69bb6b360a9fee49cd86b712509f19aabef1b6d39cbe8c78`; metadata revision `r0+39731-92ac11274d`, dist `OpenWrt-MX4200v1-Debug`, version `debug-1.0`, board `linksys_mx4200v1`, target `qualcommax/ipq807x`; `config.buildinfo` `eecc1559...`; `sysupgrade-metadata.json` `a92a0694...`. FIT kernel `5959424` ≤ `6291456`, headroom `332032`.
  - Rootfs/module: `verify-artifacts.log` marker module `MX4DBG evt=NSS_`, `NSS_DIAG`, `snapshot_valid`, `refill_full_ring_sos`, rootfs OK, `VERIFY OK`; `etc/init.d/mx4dbg`, symlink `S97mx4dbg -> ../init.d/mx4dbg`, `etc/rc.local` stock không MX4DBG, `SSH_HOSTKEY`/sshd/ssh-keygen còn; APK DB `kmod-nss-wifi-drv`, `openssh-server`, `openssh-keygen`, `logd`, `luci-mod-status`; module ARM64 relocatable `lib/modules/7.3.9/nss-wifi-drv.ko` `223848` byte SHA-256 `1254dc80248b11e20fe2b966084541b05b350fbe6235e7fc8062605153baf4a7`, marker `MX4DBG evt=NSS_DIAG`, `diag_version`, `snapshot_valid`, `refill_full_ring_sos`, `refill_full_budget_sos`, `refill_partial_ring_sos`, `refill_fail_alloc_sos`, `refill_posted_sos`.
  - Bun `check-sysupgrade.ts --sha256 1897...`: PASS; fwtool metadata 293 JAMCRC `0xd900e62c`; 4 FIT hash verified; squashfs xz bytes_used `16476470`; `FLASH_ELIGIBLE: NO`. Bun `verify-squashfs-rootfs.ts`: PASS; 154 dirs, 1291 regular files (`55003204` byte), 278 symlinks (4122 target byte), 1 char dev console, 1725/1725 inodes, 58/58 fragments, regular SHA-256 `380ae384317f5a48cc835bb4c371d9538f57c3446ace9b75e02a75c45e4094c7`, tree digest `54be369750f1513c4d4835368a11926ab30a4eb859b7e6f99c3f237b9b1d2093`; `FLASH_ELIGIBLE: NO`.
  - Ảnh cũ giữ nguyên: c010 `9f52c523...`, 61ff `e87beae1...`, 619 `39976e90...`, custom 69df `b8628aab...`. Không publish/flash.
- **Giới hạn**: harness dùng stub và trích nguyên hàm/caller, thay spinlock bằng stub; không chạy kernel/module/router; không đo overhead thực tế (v2 ước lượng: 1–2 atomic/refill call, 1 atomic/SOS poll, 1 atomic/SOS IRQ, 36 atomic đọc/lần `diag`); `snapshot_valid` chỉ phát hiện reset, không phát hiện mọi cập nhật đồng thời khi traffic; debugfs create success/fail mới kiểm source/static, chưa thử kernel không debugfs; firmware runtime ring size không đọc do không chạm router.

### 9.6 Sửa blocker review v2: barrier reset, init/alignment, wiring (171c9e20a4)

- **Review đầu vào**: `recovery/nss-diag-92ac11274d/independent-review.md` (NO-GO finding 1 thiếu barrier `snapshot_seq`/`snapshot_valid` trên ARM64; finding 2 test chưa init; finding 3 `__aligned(64)` gắn member không cô lập cacheline; finding 4 `nss_isr`/`nss_diag_reset` lifecycle chỉ grep, case zero/poll bất thực tế; finding 5 giới hạn semantics snapshot dưới traffic). Không chạm router, không load module, không flash, không publish.
- **Commit nhánh `mx4200v1-custom-debug`**: `c14263e714` driver barrier/init/alignment; `171c9e20a4` test barrier/wiring/mutation; commit tài liệu riêng sau đó. Cây WSL sync fast-forward lên `171c9e20a4` rồi build incremental.
- **Sửa**:
  - Finding 1: `nss_diag_reset()` (`nss_diag.h:93-104`) thành seqlock một writer: `atomic64_inc(snapshot_seq)` lẻ → `smp_wmb()` → xóa 34 counter → `smp_wmb()` → `atomic64_inc(snapshot_seq)` chẵn. `nss_diag_emit()` (`:214-281`) đọc `seq_before` → `smp_rmb()` → đọc 34 counter mỗi cái một lần → `smp_rmb()` → đọc `seq_after`. `nss_drv.h:13` thêm `#include <asm/barrier.h>`. Không thêm barrier/khóa vào `nss_ring.c`/`nss_core.c` hot path (static check); emit không vòng retry/spin, luôn in đủ 47 dòng.
  - Finding 2 + lifecycle: `nss_diag_init()` (`nss_diag.h:86-91`) đặt `snapshot_seq=0` và xóa tường minh 34 counter; `nss_probe` gọi đúng một lần sau `devm_kzalloc`, trước khi tạo debugfs `diag` (`nss_core.c:1482-1487,1620-1621`). Toàn driver chỉ có một call `nss_diag_reset()`, ở đầu `nss_rings_start` (`nss_ring.c:916`) trước `request_irq`/`enable_irq`; `nss_core_boot` gọi `nss_rings_start` (`nss_core.c:967`). Unit/barrier/harness đều init tường minh (garbage stack `0x5a` cho init test).
  - Finding 3: align trên **type** `struct nss_diag { ... } __aligned(64);` (`nss_diag.h:36-56`), `nss_drv.h:449` chỉ còn `struct nss_diag diag;`. Layout thực: `_Alignof=64`, `sizeof=320` (35 atomic64_t = 280 byte + pad 40 byte), chiếm trọn 5 cacheline, field kế cận không chung cacheline; static assert trong `nss_diag_test.c`. True sharing giữa CPU cùng tăng counter của cùng core vẫn còn.
  - Finding 4: `nss_diag_barrier_test.c` stub atomic/barrier ghi event thứ tự: reset phải `seq inc → wmb → 34 clear → wmb → seq inc`, emit phải `seq read → rmb → 34 read → rmb → seq read`; `nss_diag_barrier_mutation.py` bỏ từng barrier một và test phải fail. `nss_refill_extract.py`/harness trích thêm nguyên `nss_isr` và `nss_rings_start`; test cause SOS khác cause khác tăng `irq_sos`, và reset chạy trước `request_irq` (lần request đầu thấy `snapshot_seq=4`, `refill_posted_sos=0`, counter đã xóa). Case zero SOS gọi một `nss_diag_sos_poll_done` cho mỗi refill (6 poll, `sos_polls=6`, `sos_polls_zero=6`). Static check thêm: một call reset toàn driver, một call init trước debugfs diag, không `smp_wmb/smp_rmb` trong `nss_ring.c/nss_core.c`.
  - Finding 5 + tài liệu: mục 5.4 ghi rõ `snapshot_valid=1` chỉ bảo vệ epoch reset (không giao dịch hóa update traffic); hướng dẫn bỏ mẫu/delta khi `snapshot_valid!=1`, `snapshot_seq` khác/giảm, counter giảm bất thường hoặc quan hệ đảo (ví dụ `sos_polls_zero > sos_polls`, `refill_partial_sos > refill_calls_sos`, tổng posted/calls lệch), đọc lặp giới hạn đến hai mẫu liền kề ổn định/lúc idle. Cập nhật căn type 320 byte/5 cacheline và mục gỡ (xóa thêm barrier test/mutation).
- **RED/GREEN/mutation** (`recovery/nss-diag-171c9e20a4/`):
  - RED trên source/header cũ `1a7623c566`: `red-unit.log` fail static assert sizeof/align + thiếu `nss_diag_init`; `red-barrier.log` (probe chỉ thay init bằng memset zero theo contract cũ, xem `red-barrier-probe.diff`) compile được trên header cũ và fail 8 failure(s): thiếu `wmb` ở cả hai biên reset và thiếu `rmb` ở cả hai biên emit; `red-harness.log` fail compile thiếu `nss_diag_init`.
  - GREEN: `nss-diag-mock.log` — `NSS-DIAG UNIT OK`, `NSS-DIAG BARRIER OK` (init/write/read order, wmb sau lẻ và trước chẵn, rmb sau seq_before/trước seq_after, 34 clear/read), 4 `BARRIER MUTATION OK` rc=1, `NSS-REFILL HARNESS OK` (ring 128 usable 127, wrap/cap/zero/partial fail/full 127/budget/source/reset, `nss_isr`, `nss_rings_start`), `NSS-DIAG MUTATION OK` (swap SOS/N2H rc=1), `NSS-DIAG MOCK OK`. `verify-mocks.log`: `UPGRADE MOCK OK`, `NSS-WIFI MOCK OK`, `MX4DBG MOCK OK`, `RC-LOCAL RESTORE MOCK OK`, `NSS-DIAG ... OK`. `verify-defaults.log`: `OFFLINE DEFAULTS OK`.
  - Mutation barrier chi tiết `barrier-mutation.log`: bỏ `smp_wmb` thứ nhất/2 fail 2 failure(s); bỏ `smp_rmb` thứ nhất/2 fail 3 failure(s); cả 4 rc=1.
  - Disassembly ARM64 thật sau build (`disasm-arm64.log`, debug module build hash `4c761029fd3db85748699ac9e9a344122d26771eb0046de90132922d0f02e94f`, `aarch64-openwrt-linux-musl-objdump`): trong `nss_rings_start` (`nss_diag_reset` inline) có `dmb ishst` tại `0xf2f8` sau khi tăng seq lẻ và trước 34 `str xzr`, và `dmb ishst` tại `0xf388` sau 34 clear và trước khi tăng seq chẵn. Trong `nss_diag_show` (`nss_diag_emit` inline) có `dmb ishld` tại `0x2018` sau load `snapshot_seq` (`seq_before`) trước các load counter, và `dmb ishld` tại `0x2170` sau các load counter trước load `seq_after`. `disasm-arm64-rootfs.log` xác nhận module rootfs cuối cùng có đúng `dmb ishst` tại `0xf2f8`/`0xf388` và `dmb ishld` tại `0x2018`/`0x2170`.
- **Build/ảnh mới** (incremental WSL, không clean): WSL HEAD `171c9e20a4`; log build kết thúc `VERIFY OK` (ảnh và sha256 sinh đầy đủ); candidate riêng `E:\wifi-free-blan\firmware\candidates\mx4200v1-custom-debug-171c9e20a4\openwrt-mx4200v1-debug-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin` size `22446373`, SHA-256 `1fcb56875426ce581a09f17e5981490b32af855fc0301b735803be59d3513466`; metadata revision `r0+39734-171c9e20a4`, dist `OpenWrt-MX4200v1-Debug`, version `debug-1.0`, board `linksys_mx4200v1`, target `qualcommax/ipq807x`; `config.buildinfo` `eecc1559...`; `sysupgrade-metadata.json` `ce09d2ed...`. FIT kernel `5959424` ≤ `6291456`, headroom `332032`.
  - Bun `check-sysupgrade.ts --sha256 1fcb...`: PASS; fwtool metadata 293 JAMCRC `0x94f33b6f`; 4 FIT hash verified; squashfs xz bytes_used `16476614`; `FLASH_ELIGIBLE: NO`.
  - Bun `verify-squashfs-rootfs.ts`: PASS; 154 dirs, 1291 regular files (`55003375` byte, regular SHA-256 `e5512d48cb8b9ca05e86494fd570eb6e05ee045a3062b8efd2cba1171bb19c9c`), 278 symlinks (4122 target byte), 1 special node `dev/console`, 1725/1725 inodes, 58/58 fragments, 17 metadata + 243 data blocks; tree digest `aa1576b2ad75a6b691586138c2aa93ce7012a23d62d4f364b24795024acaad53`; `FLASH_ELIGIBLE: NO`.
  - Rootfs/module: `verify-artifacts.log` marker module `MX4DBG evt=NSS_`, `NSS_DIAG`, `snapshot_valid`, `refill_full_ring_sos`, rootfs OK, `VERIFY OK`; `inspect-rootfs.txt`: symlink `S97mx4dbg -> ../init.d/mx4dbg`, `etc/rc.local` stock không MX4DBG, `SSH_HOSTKEY`/sshd/ssh-keygen còn, APK DB có `kmod-nss-wifi-drv`/`logd`/`luci-mod-status`/`openssh-server`/`openssh-keygen`; module rootfs `lib/modules/7.3.9/nss-wifi-drv.ko` `224024` byte SHA-256 `546601bfce4c9a1254e7a12b7abfbac185dda5f3e7090bc65367733d8aad3072` (ELF ARM64 relocatable not stripped), khớp build root module, marker strings `MX4DBG evt=NSS_DIAG`, `diag_version`, `snapshot_valid`, `refill_full_ring_sos`, `refill_full_budget_sos`, `refill_partial_ring_sos`, `refill_fail_alloc_sos`, `refill_posted_sos`.
  - Ảnh cũ giữ nguyên hash: c010 `9f52c523...`, 61ff `e87beae1...`, 619 `39976e90...`, debug 92ac `1897aabb...`, custom 69df `b8628aab...` (`sha256-images.txt`). Không publish/flash.
- **Giới hạn**: không chạm router, không flash, không load module; thứ tự barrier chứng minh bằng stub event-order + disassembly ARM64 thật (không có phần cứng ARM64 yếu để tái hiện race runtime); harness thay spinlock/cấp phát/DMA bằng stub; `snapshot_valid` chỉ bảo vệ epoch reset, dưới traffic counter riêng lẻ vẫn có thể lệch thời điểm nên phải loại delta theo hướng dẫn; debugfs fail path mới kiểm source/static, chưa thử kernel không debugfs; không đọc runtime firmware ring do không chạm router; overhead v3 không thêm atomic/barrier vào IRQ/refill/poll, chỉ 2 `smp_wmb` ở reset (cold path) và 2 `smp_rmb` mỗi lần đọc diag.

### 9.7 Observer-only N2H checksum flag counters (c43acb4ed8 + abf4bce936)

- **Phạm vi/layout ABI đã kiểm lại**: local `struct n2h_descriptor` là 32 byte, `bit_flags` ở offset 14 và `buffer_type` ở offset 16; `nss_drv.h` thêm `static_assert(offsetof(...) == 14/16)` bên cạnh assert size 32 (kernel build biên dịch qua). Cờ N2H 12.5 giữ nguyên tên/giá trị upstream: `NSS_N2H_FLAG_IPV4_IP_CHECKSUM_VALID = 0x0001` (header IPv4), `NSS_N2H_FLAG_IP_TRANSPORT_CHECKSUM_VALID = 0x0002` (L4 transport). Observer phân 4 lớp theo `flags & 0x3`: 0 none, 1 header-only 0x1, 2 L4-only 0x2, 3 both; bit segment 0x4/0x8 và mọi bit lạ bị mask, không đọc/ghi thêm trường nào của descriptor.
- **Mapping ifnum/port với LAN1**: `nss_iface_bind()` gán `core->iface[dp->index] = dev` cho DSA user port; `nss_phys` log `<dev>: port <dp->index> routes in the firmware`; `nss_data_recv()` dùng `desc->interface_num` tra đúng `core->iface[]`. Snapshot runtime 171 (`runtime-offload-171c9e20a4`) có `lan1 ... portname p3` và log `lan1: port 3 routes in the firmware`, nên LAN1 tương ứng ifnum 3 **trên runtime này**. Driver không hardcode 3: observer đếm **mọi** N2H `buffer_type == 3` đã qua kiểm tra của `nss_data_recv()` và thực sự gọi `napi_gro_receive()` trên 4 data queue (ring 1..4 / cause DATA_QUEUE_0..3 → queue observer 0..3), sau khi `nss_wifili_rx_80211`/redirect/mesh không chiếm gói. Ring 0 (empty buffer queue) không tính. **Giới hạn phạm vi**: nếu port DSA/WAN khác cũng đẩy N2H exception tới GRO đồng thời thì bộ đếm gộp cả port đó (không có bộ lọc ifnum); muốn quy riêng LAN1 phải đo trong lab chỉ có traffic LAN1 hoặc đối chiếu delta `rx_packets` LAN1. Non-data (type ≠ 3), gói bị reject biên/iface, gói wifili-consumed không tăng counter.
- **Cài đặt tối thiểu/overhead**: header mới `nss_csum_obs.h`; mỗi core có 4 queue × 64 byte cacheline riêng (256 byte), mỗi queue chỉ do NAPI poll của queue đó ghi. Trong một lần `nss_poll_n2h()` chỉ tăng batch cục bộ 4×u64 trên stack tại đúng nhánh trước `napi_gro_receive()`; hết vòng descriptor mới flush **một lần** vào cacheline của queue (tối đa 4 phép cộng thường, bỏ qua phần tử 0), không atomic dùng chung theo gói, không barrier mới, không logging theo gói. Observer chỉ đọc metadata `desc->bit_flags`; **không** đọc payload, không in iface/MAC/IP/định danh, **không** ghi `skb->ip_summed`, **không** đổi GRO/checksum/path/DMA/IRQ. Debugfs mới `n2h_csum` mode `0400` read-only (cạnh `diag`), in schema cố định `csum_obs_version`, `q0..q3_total/none/hdr_only/l4_only/both`, `total`, `flags_none/hdr_only/l4_only/both`, `flags_l4_clear/set`, `flags_hdr_clear/set`. File `diag` cũ và `nss_diag.h` không đổi (`diag_version=2`, 47 dòng cũ giữ nguyên).
- **Vòng đời/reset**: `nss_csum_obs_init()` trong `nss_probe()` sau `nss_diag_init()`, trước khi tạo debugfs; `nss_csum_obs_reset()` duy nhất tại đầu `nss_rings_start()` ngay sau `nss_diag_reset()`, trước `request_irq`/`enable_irq` (cold path, chưa có NAPI/IRQ). Restart/halt kế tiếp vào `nss_rings_start()` sẽ xóa; đọc debugfs không reset. Không có snapshot seqlock cho observer: đọc đồng thời lúc reset/traffic có thể trộn epoch (chỉ số liệu chẩn đoán, không dùng làm giao dịch).
- **TDD RED/GREEN + harness logic thật**: `recovery/nss-checksum-observer-abf4bce936/red-green.log`.
  - RED trên code cha `9bb5eea1b3` (chưa có header): unit/harness/mock đều `fatal error: nss_csum_obs.h: No such file or directory`, `RED_UNIT_RC=1`, `RED_HARNESS_RC=1`, `RED_MOCK_RC=1`.
  - GREEN: `NSS-CSUM-OBS UNIT OK` — ABI size/offset/flag, phân lớp 0/1/2/3 + bit lạ/segment, batch aggregate 4 queue, schema cố định, init/reset, không định danh. `NSS-CSUM-OBS HARNESS OK` — trích nguyên `nss_data_recv()` + `nss_poll_n2h()` từ `nss_ring.c`, test loại mọi type khác 3 (0..15), reject iface/null/biên/len ngắn, wifili consumed không GRO/không đếm, flags 0/1/2/3 + 0x8000/0x8001/0x4002/0x4003/0x000c, ip_summed giữ nguyên `CHECKSUM_NONE` và `CHECKSUM_COMPLETE`, giữ 4 queue đúng cause, budget 2 rồi phần còn lại, ring0 empty-queue không đếm, reset giữa epoch, batch gộp đúng. `NSS-CSUM-OBS MOCK OK` thêm static check offset/flag/debugfs 0400/init-reset lifecycle/một flush sau vòng lặp/không atomic-printk-ip_summed trong observer, diag cũ còn v2. `verify-mocks.log` đầy đủ `UPGRADE/NSS-WIFI/MX4DBG/RC-LOCAL/NSS-DIAG/NSS-CSUM-OBS ... OK`; `verify-defaults.log`: `OFFLINE DEFAULTS OK`. Harness stub `nss_redir_recv`/`nss_mesh_recv` trả false, chỉ wifili-consumed được test true; chưa chạy kernel/module/router.
- **Build WSL incremental / ảnh riêng**: WSL Debian 13 tại commit test `abf4bce936fb787cb27fd633702cd984add9dd14` (driver `c43acb4ed891e3487e195d92170c103c99b362d0`), `bash scripts/mx4200v1-custom/build.sh` (không clean, `SOURCE_DATE_EPOCH=1797642806`), `exit=0`, `VERIFY OK`; candidate mới không đè ảnh cũ: `E:\wifi-free-blan\firmware\candidates\mx4200v1-custom-debug-abf4bce936\openwrt-mx4200v1-debug-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin`, size `22446373`, SHA-256 `a5473faab93d81ce1799dd2e6bd900c863de8c71257b54898a6cb9acb3eeecbb`; `config.buildinfo` `eecc1559...`; `sysupgrade-metadata.json` `3e2c6ed0...`; metadata `r0+39737-abf4bce936`, dist `OpenWrt-MX4200v1-Debug`, version `debug-1.0`, board `linksys_mx4200v1`, target `qualcommax/ipq807x`. FIT kernel `5959428` ≤ `6291456`, headroom `332028`. Bun `check-sysupgrade.ts --sha256 a547...`: PASS, fwtool metadata 293 JAMCRC `0x6cdfebf6`, 4 FIT hash verified, squashfs xz `bytes_used 16477054`; Bun `verify-squashfs-rootfs.ts`: PASS, 154 dirs, 1291 regular files (`55007234` byte, regular SHA-256 `eded6065dd34415c90178eb2dfb9cb3178bd6c469bb4b4ddb7126a2a38615bea`), 278 symlinks (4122 target byte), 1 special node `dev/console`, 1725/1725 inodes, 58/58 fragments, tree digest `9d2b4e33b339d12ac48c06d0ef85d7bf46d515536add9a7d5bef2e77daba14fb`; cả hai `FLASH_ELIGIBLE: NO`. Rootfs/module: `verify-artifacts.log` marker mới `csum_obs_version`, `flags_l4_set`, `MX4DBG evt=NSS_CSUM_OBS result=ok file=n2h_csum`, `VERIFY OK`; module rootfs extracted `227880` byte SHA-256 `9b429d69a7f08a1ccbcc4669cd2fc35063f43a6b9264556ba2a1fe22f0307476` (khớp build root module; debug build module `fe3c456c7b7be9b6dff6e317d94987ffab0dcde3eeaeb618c62ddbd369e69bf8`), symlink `S97mx4dbg -> ../init.d/mx4dbg`, `etc/rc.local` stock còn nguyên, APK DB còn `kmod-nss-wifi-drv`/`openssh-server`/`openssh-keygen`/`logd`/`luci-mod-status`.
  - Disassembly ARM64 thật (`disasm-arm64.log`, `disasm-arm64-rootfs.log`): `nss_poll_n2h` tại `0xe540` (size `0x7c0`); trong nhánh inlined `nss_data_recv`, `ec34: ldrh w0, [x21, #14]` đọc `bit_flags`, `ec38..ec48` chỉ cộng batch trên stack, rồi `ec58: bl gro_receive_skb`; flush tại `e770..e7b0` chỉ `ldr/add/str` thường vào cacheline queue, không `ldxr/stxr`/`ldadd`/`dmb` cho observer. Các `ldxr/stxr` còn lại trong `nss_poll_n2h` thuộc đường cũ (netstats/atomic64 tx/desync/buffers_queued), không phải bộ đếm observer. Symbol `nss_csum_obs_emit.constprop.0`, `nss_csum_obs_show`, `nss_csum_obs_fops` hiện diện.
- **Cờ KHÔNG chứng minh tính đúng**: `flags_l4_set`/`flags_both` chỉ cho biết firmware đã set bit `0x0002` trong descriptor của gói đến GRO. Observer **không** xác thực checksum gói, **không** chứng minh firmware kiểm tra đúng, **không** chứng minh bit không bị set trên gói checksum sai, cũng **không** đo lợi ích CPU/thông lượng. Path vẫn `skb->ip_summed = CHECKSUM_NONE` và mọi kiểm tra checksum phần mềm/GRO còn nguyên; vì vậy không có thay đổi hành vi gói. Trước khi nghĩ tới việc dùng bit để bỏ checksum (việc chưa làm): phải có thử nghiệm lab âm tính với TCP checksum sai/IPv4 header sai, IPv4+IPv6, fragment, tunnel, và xác nhận firmware clear bit đúng; nếu không đạt thì NO-GO.
- **Cách gỡ/rollback**: chỉ ảnh hưởng nhánh DEBUG `mx4200v1-custom-debug`, không chạm router/flash/load module/publish/production. Gỡ sạch bằng `git revert abf4bce936` rồi `git revert c43acb4ed8` (hoặc revert cả hai theo thứ tự test trước driver), sau đó build lại DEBUG; không cần hoàn tác cấu hình router hay module nào. Có thể quay về ảnh debug cũ `mx4200v1-custom-debug-171c9e20a4` (SHA-256 `1fcb5687...`) chỉ khi được phê duyệt flash riêng; ảnh hiện tại **không được tự triển khai**. Các ảnh cũ giữ nguyên: 171 `1fcb5687...`, 61ff `e87beae1...`, 92ac `1897aabb...`, c010 `9f52c523...`, 619 `39976e90...`, custom 69df `b8628aab...`.
- **Bằng chứng riêng**: `recovery/nss-checksum-observer-abf4bce936/` gồm `red-green.log`, `verify-mocks.log`, `verify-defaults.log`, `build.log`, `build-status.txt`, `module-sha256.txt`, `inspect-rootfs.txt`, `disasm-arm64.log`, `disasm-arm64-rootfs.log`, `verify-artifacts.log`, `check-sysupgrade.{log,json}`, `verify-squashfs-rootfs.{log,json}`, `sysupgrade-metadata.json`, `config.buildinfo`, `candidate-sha256.txt`, `source-lines.txt`, `collect-evidence.sh`. Giới hạn: không chạm router, không flash, không load module, chưa đo runtime firmware thật hay overhead thực tế; chưa tách LAN1 khỏi port N2H khác; chưa test redirect/mesh-consume trong harness; chưa test debugfs trên kernel thật.
