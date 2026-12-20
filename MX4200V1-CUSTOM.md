# MX4200v1 custom build (OpenWrt ppe-nss)

Fork local của [JuliusBairaktaris/openwrt-ppe-nss](https://github.com/JuliusBairaktaris/openwrt-ppe-nss), nhánh riêng `mx4200v1-custom`. `dist/` chỉ xuất một ảnh sysupgrade cho `linksys_mx4200v1` (512 MB RAM, khe kernel 6 MiB); không xuất factory/initramfs, không flash router. OpenWrt target vẫn sinh thêm `*-squashfs-factory.bin` trong `bin/`, nhưng verifier chỉ chấp nhận và xuất đúng một ảnh `*-squashfs-sysupgrade.bin`.

## Nguồn pinned

| Thành phần | Nguồn | Commit / tag |
|---|---|---|
| OpenWrt base | `JuliusBairaktaris/openwrt-ppe-nss` nhánh `ppe-nss` | `eae922e512a38f052f4a1cacdefc2f812c72fc4f` |
| Builder tham chiếu | `JuliusBairaktaris/Qualcommax_NSS_Builder` | tag `ppe-nss-20261219T055642Z-50451511596` = `5173e03eaeda2d3f13f2993325d79b0761121fbf` |
| NSS packages | `JuliusBairaktaris/nss-packages` | `1f60d7e9409930bbd298eae1831c5b76d21eb1d2` |
| LuCI fork (có `luci-app-qca-ppe-qos`) | `JuliusBairaktaris/luci` | `f097decc5cf848c81b28db5ffd3f1470847d0004` |
| packages feed | `git.openwrt.org/feed/packages` | `e44b2171cf789ca2ae85cb9df3ddfaaee8851eb8` |
| routing feed | `git.openwrt.org/feed/routing` | `ea8633da9c461a9bdc62a0323439d31180762e03` |
| sqm-scripts fork | `JuliusBairaktaris/sqm-scripts` qua Makefile trong cây nguồn | `5e594b9d10ee88de8153337acc5d6973b22db849` |

`feeds.conf.default` trong fork chứa 4 feed pinned bằng `^commit`; `scripts/mx4200v1-custom/prepare.sh` kiểm tra HEAD của từng feed đúng commit trước khi build. Không chạy script builder từ repo ngoài; mọi bước nằm trong fork này.

## Thành phần và mặc định

- **Nhóm kernel**: theo đúng `ipq807x-6m-kernel`: `CONFIG_KERNEL_CC_STACKPROTECTOR_REGULAR=y`, STRONG tắt, `CONFIG_KERNEL_RUST` tắt, `zram-swap` + device package `zram-swap` (zram v1, package gốc trong cây).
- **PPE wired**: giữ target qualcommax/ipq807x, `kmod-nft-offload` và `/etc/uci-defaults/99-flow-offload` của target bật `flow_offloading` + `flow_offloading_hw`.
- **PPE QoS**: `qca-ppe-qos`, `luci-app-qca-ppe-qos`, `tc-tiny`, đầy đủ kmod sched/act, `dcb`, `devlink`, `ethtool-full`, `CONFIG_KERNEL_DCB=y`. Cấu hình gói mặc định bật classifier và chỉ bật rule DNS mẫu.
- **NSS Wi-Fi**: `kmod-nss-wifi-drv`, `CONFIG_ATH11K_NSS_WIFI=y`, firmware NSS 12.5 + 11.4 (boot 12.5). Giữ nguyên stack ath11k/NSS gốc Julius; **không** ghép PR #24254 (tham chiếu dry-run độc lập ghi 951 lỗi `core.c`/`dp_rx.c` trên backports 7.2). Rootfs không nhúng `/etc/config/wireless`; WiFi mở mặc định chỉ được sinh khi cài sạch/factory reset bởi overlay `custom-rootfs` (xem mục **WiFi mở mặc định**).
- **Timeout bring-up NSS**: `nss-wifi.init` giữ timer 60×1 s + 3 s và cửa sổ marker 120 s như cũ. Nếu hết hạn chờ radio chưa sẵn sàng, không ghi `$dir/boot`, giữ `/etc/nss-wifi.pending` và log lý do; không ép reset hay đổi đường dữ liệu khi đang chạy. Marker phải tạo và `sync` thành công trước khi load `nss-wifi-drv`/boot core; nếu không tạo được marker thì log và đi đường host, không load core.
- **LuCI HTTPS**: `luci`, `luci-ssl-openssl`, `uhttpd` với HTTPS. Rootfs stock có `list listen_https 0.0.0.0:443` / `[::]:443`, `cert /etc/uhttpd.crt`, `key /etc/uhttpd.key`, `redirect_https 0`; overlay first-boot đặt `uhttpd.main.redirect_https='1'` một lần (marker UCI) và chỉ đánh marker sau khi commit UCI thành công. Ảnh có `openssl-util` + `libustream-openssl20201210`; `/etc/init.d/uhttpd` tự sinh cert self-signed lần đầu qua `/usr/bin/openssl`, ảnh không nhúng cert/key.
- **SQM CAKE**: `sqm-scripts` (fork PPE-aware) + `luci-app-sqm`. Config feed thực tế có đúng queue tên `eth1`, `enabled='0'`, `interface='eth1'`, `qdisc='cake'`, `script='piece_of_cake.qos'`. Overlay first-boot chỉ đổi `sqm.eth1` khi vẫn là queue stock chưa sửa: sang `ppe_cake.qos`, `qdisc='cake'`, giữ `enabled='0'`, cập nhật `interface` theo `network.wan.device` (bỏ phần VLAN). Verifier bắt buộc đúng section tên `eth1`, không chấp nhận queue đầu tiên bất kỳ; offline tests kiểm tra cả trường hợp user đã sửa queue.
- **zram v1**: `CONFIG_PACKAGE_zram-swap=m` + `zram-swap` trong device packages; `kmod-zram` được kéo theo. Ảnh thực tế có `/etc/init.d/zram` và `/lib/modules/7.3.9/zram.ko`; xác minh bằng APK database trong rootfs.
- **adblock-fast nhẹ**: `adblock-fast` 1.2.4 + `luci-app-adblock-fast`; `enabled='0'`, toàn bộ danh sách mẫu `enabled='0'`, không bật list nào.
- **PBR**: `pbr` 1.2.4 + `luci-app-pbr`, phụ thuộc `ip-full`, `jshn`, `ucode`, `nftables-json`; `enabled='0'`, mọi include/policy/dns_policy mẫu `enabled='0'`. SQM/PBR/adblock-fast đều để tắt cho tới khi biết uplink/đo tốc độ.
- **Không thêm BCP38** (bỏ `luci-app-bcp38` khỏi base builder) và không áp dụng `999-QOL_config` của builder (không tự đặt firewall WAN DROP, NTP server, DHCP option 42, BCP38).
- **Không mật khẩu nhúng sẵn / luồng quản trị LAN**: ảnh không có `/etc/shadow` riêng và không đặt mật khẩu root. Rootfs giữ đúng stock `/etc/shadow`: `root:::0:99999:7:::` (field mật khẩu rỗng). `/etc/config/rpcd` có `login root` với `password '$p$root'`; rpcd đọc shadow rỗng nên **LuCI cho phép đăng nhập `root` với mật khẩu trống trên LAN ở lần boot đầu** cho tới khi quản trị viên đặt mật khẩu — đây là hành vi khởi tạo stock OpenWrt, không phải mật khẩu do ảnh đặt. Firewall stock: zone `lan` input ACCEPT, zone `wan` input REJECT; board network đặt LAN `lan1 lan2 lan3`, WAN `wan`; mặc định LAN `192.168.1.1`. Quy trình: cắm LAN, vào `https://192.168.1.1` (HTTP tự chuyển HTTPS sau overlay, cert self-signed), đăng nhập `root` mật khẩu trống rồi **đặt mật khẩu mạnh ngay lập tức**, không nối WAN/uplink trước khi đặt mật khẩu.
- **OpenSSH mặc định**: ảnh chỉ cài `openssh-server`/`openssh-keygen` (không cài dropbear). `/etc/ssh/sshd_config` trong ảnh chỉ có active directive `Include /etc/ssh/sshd_config.d/*.conf`; không có drop-in bật root/password rỗng. Theo mặc định upstream OpenSSH: `PermitRootLogin prohibit-password`, `PermitEmptyPasswords no` — **không đăng nhập root SSH bằng mật khẩu rỗng**. Không có khóa SSH được nhúng sẵn. (Nhánh failsafe preinit stock `sshd.failsafe` chỉ chạy sshd tạm với root/empty khi vào failsafe, không phải boot thường.)
- **Nhãn riêng**: `DISTRIB_ID='OpenWrt-MX4200v1-Custom'`, `DISTRIB_RELEASE='custom-1.0'`, tên ảnh `openwrt-mx4200v1-custom-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin`. Metadata sysupgrade giữ `supported_devices:["linksys,mx4200v1"]`, `compat_version:"1.0"`, target/board gốc; `/etc/openwrt_version` là `%C` (fallback revision), verifier so với `DISTRIB_REVISION` và metadata revision, không so nhầm với `custom-1.0`.
- **Bỏ khỏi builder**: `CONFIG_ALL_KMODS`, `CONFIG_ALL_NONSHARED`, ImageBuilder, `ppe-update` (không có feed phát hành để tự update), `luci-app-bcp38`.

## WiFi mở mặc định (chỉ cài sạch / factory reset MX4200v1)

- **Phạm vi**: chỉ board `linksys,mx4200v1`, chỉ lần boot sạch (không có `/sysupgrade.tgz`, không có `/tmp/sysupgrade.tar`, và `/etc/config/network`, `system`, `wireless` đều chưa tồn tại trước `config_generate`). Hook preinit `81_mx4200v1_openwifi` chạy sau `80_mount_root` và trước `82_config_generate` tạo marker `/tmp/mx4200v1_openwifi_fresh` (fail-closed). Sysupgrade giữ config không tạo marker nên không thêm/bật/sửa WiFi hoặc guest, kể cả khi backup thiếu `wireless` hoặc wireless còn mặc định; reboot sau đó cũng không đảo lựa chọn người dùng.
- **Phát WiFi**: cả **3 radio** cùng phát AP mở SSID `Linksys-MX4200`, `country='VN'`, trên network `mxguest` (không có STA/mesh/uplink):
  - 2.4 GHz: kênh 1, `HE20`.
  - 5 GHz thấp: kênh 36 (non-DFS), `HE80`.
  - 5 GHz cao: kênh 149 (non-DFS, ưu tiên trong 149/153/157/161), `HE80`.
  - Theo wireless-regdb 2026.09.03: VN cho 2400-2483.5 @40, 5150-5250 @80 (36-48, không DFS), 5725-5850 @80 (149-161, không DFS); không dùng 160 MHz, không ép no-IR/DFS/công suất. `HE80`/`HE20` để hostapd tự quảng bá khả năng HE/MU-MIMO native của phần cứng, không nhúng cờ phần cứng không hỗ trợ.
  - Chọn radio động theo `band` + `channel` UCI (2g kênh 1-13; 5g kênh 36/40/44/48 là low; 5g còn lại là high), không theo số radio/phy/MAC; thứ tự radio đổi vẫn đúng. Thiếu bất kỳ vai trò nào => chờ; trùng/không rõ => fail closed.
- **Guest tách biệt**: bridge `br-mxguest`, interface `mxguest` `192.168.77.1/24` (fail closed nếu trùng subnet/tên), DHCPv4 + DNS qua dnsmasq; DHCPv6/RA/NDP tắt. Zone fw4 `mxguest` gắn cả `list network 'mxguest'` và `list device 'br-mxguest'` (chỉ guest, không có port LAN), `input='REJECT'`, `output='ACCEPT'`, `forward='REJECT'`; chỉ mở DNS 53 TCP/UDP và DHCP 67 UDP (IPv4). Forward `mxguest -> wan` chỉ `family='ipv4'`; rule chặn mạng riêng/upstream (`0/8, 10/8, 100.64/10, 127/8, 169.254/16, 172.16/12, 192.0.0/24, 192.0.2/24, 192.168/16, 198.18/15, 198.51.100/24, 203.0.113/24, 224/4, 240/4`) dùng `proto='all'`; rule chặn IPv6 forward `proto='all'`. Cả 3 iface guest đều `isolate='1'` + `bridge_isolate='1'` (áp cả hostapd AP isolation lẫn bridge port isolation); không mở LAN/LuCI/SSH cho guest.
- **Thứ tự và fail-closed**: UCI defaults S10 (`98-mx4200v1-openwifi`) chỉ chuẩn bị network/dhcp/firewall guest (không đụng wireless), trước S19 dnsmasq/firewall. Wireless chỉ được ghi/commit một lần bởi init S21 + hotplug `ieee80211/90-mx4200v1-openwifi` sau khi đủ 3 radio, guest UCI đã kiểm, fw4 đang active với chain `input_mxguest`/`forward_mxguest` có rule bảo vệ, và netifd sẵn sàng; lỗi/thiếu/trùng/iface lạ đang bật => không commit wireless. Không sửa `nss-wifi.init`, không khởi động lại NSS.
- **Internet cần WAN**: mặc định stock không có default route; guest nhận IP/DNS ngay nhưng chỉ ra Internet khi WAN/uplink được cấu hình. Mọi traffic khác tới router/LAN bị REJECT.
- **Cách tắt WiFi mở** (sau khi đã boot sạch, hoặc trước khi dùng):
  `uci set wireless.mxguest_2g.disabled='1'; uci set wireless.mxguest_5g_low.disabled='1'; uci set wireless.mxguest_5g_high.disabled='1'; uci commit wireless; wifi reload`
  (hoặc xóa 3 section `mxguest_*` / tắt radio trong UCI). Không cần sửa script; reboot không tự bật lại.
- **Bằng chứng offline**: `tests/openwifi-mock.sh` phủ cài mới, thứ tự radio biến đổi, radio đến muộn (thiếu low/high), restore dù không có wireless, marker/custom/disabled/reboot, xung đột subnet/section, thiếu prerequisite, commit lỗi, open LAN, fw4 chưa active, cách ly IPv4/IPv6; `verify-rootfs.py` gate file/symlink `S21mx4200v1-openwifi` và nội dung chính.
- **Giới hạn chưa kiểm runtime**: chưa flash/chạy router thật. Cần xác minh trên máy thật: hostapd sinh `bridge=br-mxguest`, `ap_isolate=1`, `/sys/class/net/<guest-bss>/brport/isolated=1`, `br-mxguest` không có port LAN; `iw reg get`/self-managed PHY nhận VN; kênh 149/HE80 và HE/MU-MIMO; fw4 sau network reload có `accept_to_wan`/`reject_to_wan` đúng thiết bị WAN; NSS offload + host fallback không lọt guest/LAN; client cùng BSS và khác BSS cách ly; IPv6 không lọt.

## An toàn nâng cấp Linksys (chỉ từ lần nâng cấp sau khi custom đã chạy)

`target/linux/qualcommax/ipq807x/base-files/lib/upgrade/platform.sh`:

- `linksys_mx_pre_upgrade` đọc `fw_printenv -n boot_part`, kiểm tra exit code; chỉ chấp nhận đúng `1` hoặc `2`, mọi lỗi đọc/giá trị khác (rỗng, 0, 3, chữ, 01, nhiều token) đều return 1 trước khi ghi env.
- Danh sách cập nhật U-Boot env tạo bằng `mktemp "${TMPDIR:-/tmp}/fw_env_upgrade.XXXXXX"` với `umask 077`; lỗi tạo/ghi danh sách hoặc lỗi `fw_setenv` đều return 1 và xóa file tạm; không tái sử dụng `/tmp/fw_env_upgrade` cũ. `RAMFS_COPY_BIN` có thêm `mktemp`.
- Caller `platform_do_upgrade` dùng `linksys_mx_pre_upgrade "$1" || return 1` trước `remove_oem_ubi_volume` và `nand_do_upgrade` cho `linksys,mx4200v1`, `mx4200v2`, `mx4300`, `mx5300`, `mx8500`. Khi pre-upgrade lỗi, không xóa volume OEM và không ghi flash.
- **Phạm vi**: logic này chỉ có tác dụng khi ảnh custom đã chạy và người dùng nâng cấp lần sau (sysupgrade thực thi `platform.sh` của hệ đang chạy). Lần flash đầu từ firmware official/stock dùng `platform.sh` gốc của bản đang chạy, nên các guard này **không bảo vệ lần flash đầu từ official**.

## Build và kiểm chứng

Yêu cầu môi trường Linux có `gawk`, GNU `wget`, các gói host OpenWrt thông thường (`build-essential`, `git`, `rsync`, `bzip2`, `libncurses-dev`, `python3`). Không cần root cho OpenWrt; không cài gì trên router.

```sh
# trong bản clone Linux của fork
bash scripts/mx4200v1-custom/build.sh
```

Luồng: `prepare.sh` (pinned feeds, `feeds update/install`, `make defconfig`, `verify-config.sh`, copy `custom-rootfs/` vào `files/` mà không xóa file khác trong `files/`) rồi `make -j$(nproc)`, rồi `verify-artifacts.sh`:

- đúng một ảnh `*-squashfs-sysupgrade.bin` trong target output, đúng tên nhãn riêng;
- SHA-256 khớp `sha256sums` của OpenWrt;
- kernel FIT tách từ tar sysupgrade: magic `d00dfeed`, kích thước `<= 6291456` byte (ghi rõ headroom và so với mốc tham chiếu 6.149.008 byte);
- metadata trailer `fwtool`: bản 1.1, compat 1.0, `supported_devices=["linksys,mx4200v1"]`, nhãn custom, revision khớp `/etc/openwrt_version`/`DISTRIB_REVISION` trong rootfs;
- symbol kiểm trên `.config` đầy đủ; `config.buildinfo` (diffconfig) được giữ làm bằng chứng, không dùng làm nguồn symbol;
- rootfs squashfs: đủ service/firmware/LuCI menu, NSS 12.5 bật, PPE QoS bật, SQM/CAKE disabled, adblock-fast/PBR disabled, shadow root rỗng stock, OpenSSH không bật root/password rỗng, rpcd `$p$root`, listener HTTPS là list/option thật (không chấp nhận dòng comment), cert/key paths đúng, `keep-apk-conffiles.sh` hợp lệ và có hook `append sysupgrade_init_conffiles keep_apk_conffiles`;
- gói thật kiểm trên `/lib/apk/db/installed` trong rootfs (gồm cả `zram-swap`, `kmod-zram`, `ipq-wifi-linksys_mx4200`, `kmod-hci-uart`, `kmod-leds-pca963x`, `openssh-server`, `openssl-util`, `libustream-openssl20201210`, LuCI/NSS/PPE/PBR/adblock/SQM). Lưu ý: manifest trong `bin/` do OpenWrt sinh từ rootfs nền nên thiếu các per-device extra package; verifier giữ manifest làm bằng chứng nhưng kiểm gói thật từ APK database của rootfs;
- `cmp` xác nhận `/etc/init.d/nss-wifi` và `/lib/upgrade/platform.sh` trong rootfs trùng byte với nguồn được đóng gói;
- offline tests chạy trong verifier: `verify-defaults.sh` (overlay chỉ sửa `sqm.eth1`, không đánh marker khi commit lỗi, giữ queue user đã sửa, parser UCI bỏ comment/list đúng), `tests/upgrade-mock.sh` (2 slot, giữ slot, lỗi đọc/giá trị/`fw_setenv`/tạo danh sách/`mktemp`, file tạm cũ, caller dừng trước `remove_oem_ubi_volume`/`nand_do_upgrade`), `tests/nss-wifi-mock.sh` (timeout giữ marker không boot core, ready boot sau marker, lỗi tạo marker không load nss-wifi-drv), `tests/openwifi-mock.sh` (3 BSS guest cách ly, radio đến muộn/thứ tự đổi, restore/reboot no-op, fail-closed);
- `verify-artifacts.sh` và `verify-rootfs.py` chỉ publish `dist/` sau khi mọi kiểm tra pass; nếu fail giữ nguyên `dist/` cũ và ghi log lỗi ra `dist.failed.log`;
- `dist/` chứa ảnh, `SHA256SUMS`, `sysupgrade-metadata.json`, `config.buildinfo`, manifest, `profiles.json`, `sha256sums`, `build.log`, `verify-artifacts.log`.

Ghi chú môi trường build WSL: script `build.sh` lọc PATH bỏ entry có khoảng trắng/tương đối (tránh `rules.mk` tách sai) và dùng wrapper `scripts/mx4200v1-custom/curl-wsl.sh` gọi `curl.exe -6` trên Windows khi có, fallback curl thường; mirror GNU đặt `https://ftp.fau.de/gnu` rồi `https://ftp.gnu.org/gnu`; mọi lượt tải có timeout hữu hạn và OpenWrt vẫn xác minh hash từng gói. `binutils-2.46.1.tar.xz` lấy từ cache sau khi xác minh SHA-256 `e127a709cba24c76de8936cb7083dd768f28cd37eb010492e2f19b71eb1294e4`. Không vô hiệu xác minh hash.

GitHub Actions: `.github/workflows/custom-mx4200v1.yml`, chỉ `workflow_dispatch`, không secret, không release/publish, upload artifact `dist/` (giữ 14 ngày). Workflow chưa chạy trên GitHub vì fork chưa publish.

Reproducibility: nguồn và feed pinned, `SOURCE_DATE_EPOCH=1797642806` (thời điểm commit base), `KBUILD_BUILD_USER/HOST` cố định. Không tuyên bố rebuild bit-identical: OpenWrt sinh khóa ký APK mới mỗi lần nếu không cung cấp khóa, và không nhúng khóa/secret vào repo.

## Kiểm chứng local

- **Môi trường**: WSL Debian 13 (trixie), user thường `taan`, 16 jobs, `SOURCE_DATE_EPOCH=1797642806`. Build incremental từ cây đã có cache, không clean, không build trùng. Build lần đầu dừng ở `package/install` do PATH WSL có entry khoảng trắng; đã xử lý bằng sanitize PATH trong `build.sh` (commit `388d90112c`) rồi build tiếp incremental đến `VERIFY OK`.
- **Commit code tạo ảnh**: `69df23a30b` (`mx4200v1-custom`, trên nền fork `68d3fa791b`). Ảnh và metadata ghi revision `r0+39714-69df23a30b`. Commit tài liệu sau đó chỉ sửa `MX4200V1-CUSTOM.md`; ảnh cuối khớp code commit `69df23a30b`.
- **Ảnh xuất riêng trên Windows** (không ghi đè ảnh gốc):
  - `E:\wifi-free-blan\firmware\candidates\mx4200v1-custom-69df23a30b\openwrt-mx4200v1-custom-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin`
  - kích thước: `22436135` byte; SHA-256: `b8628aab594c53e2d6ae1753cf717b2a770cece76fede908b5be64a6cc1afecd`.
  - `sha256sum -c SHA256SUMS` trong thư mục xuất: OK (ảnh, `config.buildinfo` `c765c9111227822065eff665743afdccb9b3be997e617de5c5eeb06bdbb5fb96`, `sysupgrade-metadata.json` `74adbb9bb92615f1bf197b55ec97cac357271d50e50b434a07d05510e8cbb22f`). Ảnh gốc `E:\wifi-free-blan\firmware\openwrt-25.12.6-qualcommax-ipq807x-linksys_mx4200v1-squashfs-factory.bin` `14944256` byte không bị ghi đè (SHA-256 `1a9d39480c0e2ee5dacfea791564d29d2d96787530b9119f8e2c6b59061cf575`).
- **Kết quả `verify-artifacts.sh`**:
  - `image name OK: openwrt-mx4200v1-custom-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin`
  - `sha256 OK: b8628aab594c53e2d6ae1753cf717b2a770cece76fede908b5be64a6cc1afecd`
  - `FIT kernel OK: 5957480 bytes; limit 6291456; headroom 333976; reference 6149008; delta -191528`, magic `d00dfeed`.
  - metadata: `metadata_version 1.1`, `compat_version 1.0`, `supported_devices ["linksys,mx4200v1"]`, `dist OpenWrt-MX4200v1-Custom`, `version custom-1.0`, `target qualcommax/ipq807x`, `board linksys_mx4200v1`, `revision r0+39714-69df23a30b`.
  - `full .config symbols OK; config.buildinfo kept as evidence`.
  - `rootfs apk database` có đủ gói bắt buộc; `rootfs verification OK: NSS 12.5, PPE QoS, CAKE+SQM overlay, LuCI HTTPS overlay`; `rootfs auth defaults OK: stock empty root shadow (LAN LuCI first-boot setup), OpenSSH root password/empty-password login disabled`; `rootfs optional services default off: adblock-fast=0, pbr=0, sqm=0`.
  - `UCI comment/list parser OK`; `OFFLINE DEFAULTS OK`; `UPGRADE MOCK OK: slots, preserve-slot, invalid/read/write/mktemp errors, stale file, caller stop`; `NSS-WIFI MOCK OK: timeout keeps marker and skips core boot; ready boots after marker; marker failure stays safe`.
  - `VERIFY OK`; `dist/verify-artifacts.log` và `dist/build.log` lưu toàn bộ log.
- **Kiểm tra rootfs thực tế**: `/etc/shadow` root field rỗng (`root:::0:99999:7:::`); `/etc/config/rpcd` root login `$p$root`; `/etc/ssh/sshd_config` chỉ active `Include` (không drop-in bật root/password rỗng); `libustream-openssl20201210`, `openssl-util`, `openssh-server`, `openssh-keygen` có trong APK database; `/lib/upgrade/keep-apk-conffiles.sh` tồn tại, `sh -n` OK, đăng ký `append sysupgrade_init_conffiles keep_apk_conffiles` (sourced bởi `include /lib/upgrade` trong `sysupgrade`); `/etc/config/sqm` stock đúng queue `eth1`, `enabled 0`, `qdisc cake`, `script piece_of_cake.qos`; `/etc/config/uhttpd` listener HTTPS thật, `redirect_https 0` trước overlay; không có `/etc/config/wireless`.

## Rủi ro và giới hạn

- Chưa flash hay chạy trên router thật; mọi kiểm chứng là tĩnh/build host/offline mock. Cần test thực tế trước khi dùng thường xuyên.
- **Lần flash đầu từ official/stock không được bảo vệ bởi logic upgrade mới** trong `platform.sh`; logic `linksys_mx_pre_upgrade` (kiểm `boot_part`, lỗi env/`fw_setenv`, dừng trước `remove_oem_ubi_volume`/`nand_do_upgrade`) chỉ dùng từ lần nâng cấp sau khi ảnh custom đã chạy.
- **Quản trị lần đầu qua LAN**: ảnh stock để shadow root rỗng nên LuCI/rpcd chấp nhận `root` + mật khẩu trống trên LAN cho tới khi đặt mật khẩu; firewall stock chặn input từ WAN nhưng không nối WAN/uplink trước khi đặt mật khẩu mạnh. OpenSSH mặc định không cho đăng nhập root bằng mật khẩu rỗng (`PermitRootLogin prohibit-password`, `PermitEmptyPasswords no`), không có khóa SSH nhúng sẵn. Failsafe boot stock có sshd tạm cho phép root/empty cục bộ.
- LuCI HTTPS dùng cert self-signed sinh lần đầu; trình duyệt sẽ cảnh báo cho tới khi thay cert hoặc tin cậy cert. HTTP được chuyển sang HTTPS sau overlay first-boot.
- PBR + PPE hardware flow offload: build và cài đặt tương thích, nhưng chưa xác minh runtime khi bật PBR cùng flowtable offload; mặc định tắt để tránh xung đột. Bật PBR cần kiểm tra lại rule/nftset và offload.
- SQM mặc định tắt và dùng `ppe_cake.qos`; cần đặt đúng tốc độ upload/download trước khi bật. Nếu người dùng đã có queue SQM riêng thì overlay không sửa. Giữ SQM/PBR/adblock-fast tắt cho tới khi biết uplink/đo được tốc độ.
- Không kèm cơ chế tự cập nhật `ppe-update`; cập nhật thủ công bằng ảnh sysupgrade mới. Metadata tương thích `linksys,mx4200v1` và giữ config khi sysupgrade, nhưng không có bảo đảm downgrade/rollback ngoài recovery hiện có.
- Không ghép PR #24254; mọi thay đổi driver ath11k/NSS về sau nằm ngoài phạm vi build này.
- Ảnh không ký firmware (`CONFIG_SIGN_FIRMWARE` không bật); chuỗi tin cậy dựa vào SHA-256 và nguồn pinned.
- `bin/*.manifest` của OpenWrt thiếu per-device extra package (như `zram-swap`, `kmod-zram`, `ipq-wifi-linksys_mx4200`); bằng chứng gói thật là APK database trong rootfs, đã được verifier kiểm.
