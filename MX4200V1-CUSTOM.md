# MX4200v1 custom build (OpenWrt ppe-nss)

Fork local của [JuliusBairaktaris/openwrt-ppe-nss](https://github.com/JuliusBairaktaris/openwrt-ppe-nss), nhánh riêng `mx4200v1-custom`. Chỉ build một ảnh sysupgrade cho `linksys_mx4200v1` (512 MB RAM, khe kernel 6 MiB), không factory/initramfs, không flash router.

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
- **NSS Wi-Fi**: `kmod-nss-wifi-drv`, `CONFIG_ATH11K_NSS_WIFI=y`, firmware NSS 12.5 + 11.4 (boot 12.5). Giữ nguyên stack ath11k/NSS gốc Julius; **không** ghép PR #24254 (tham chiếu dry-run độc lập ghi 951 lỗi `core.c`/`dp_rx.c` trên backports 7.2).
- **LuCI HTTPS**: `luci`, `luci-ssl-openssl`, `uhttpd` với HTTPS; overlay first-boot đặt `uhttpd.main.redirect_https='1'` một lần (có marker UCI).
- **SQM CAKE**: `sqm-scripts` (fork PPE-aware) + `luci-app-sqm`. Queue mặc định tắt; overlay first-boot đổi queue stock chưa sửa từ `piece_of_cake.qos` sang `ppe_cake.qos`, `qdisc='cake'`, vẫn `enabled='0'`. Không đè queue người dùng đã chỉnh.
- **zram v1**: `CONFIG_PACKAGE_zram-swap=m` + `zram-swap` trong device packages; `kmod-zram` được kéo theo.
- **adblock-fast nhẹ**: `adblock-fast` 1.2.4 + `luci-app-adblock-fast`; `enabled='0'`, toàn bộ danh sách mẫu `enabled='0'`, không bật list nào.
- **PBR**: `pbr` 1.2.4 + `luci-app-pbr`, phụ thuộc `ip-full`, `jshn`, `ucode`, `nftables-json`; `enabled='0'`, mọi include/policy/dns_policy mẫu `enabled='0'`.
- **Không thêm BCP38** (bỏ `luci-app-bcp38` khỏi base builder) và không áp dụng `999-QOL_config` của builder (không tự đặt firewall WAN DROP, NTP server, DHCP option 42, BCP38).
- **Không mật khẩu mặc định**: không có `/etc/shadow` riêng, không đặt mật khẩu; root giữ hành vi stock OpenWrt (chưa có mật khẩu cho tới khi người dùng đặt). Không nhúng secret, khóa, hay cấu hình router riêng.
- **Nhãn riêng**: `DISTRIB_ID='OpenWrt-MX4200v1-Custom'`, `DISTRIB_RELEASE='custom-1.0'`, tên ảnh `openwrt-mx4200v1-custom-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin`. Metadata sysupgrade giữ `supported_devices:["linksys,mx4200v1"]`, `compat_version:"1.0"`, target/board gốc.
- **Bỏ khỏi builder**: `CONFIG_ALL_KMODS`, `CONFIG_ALL_NONSHARED`, ImageBuilder, `ppe-update` (không có feed phát hành để tự update), `luci-app-bcp38`.

## Build và kiểm chứng

Yêu cầu môi trường Linux có `gawk`, GNU `wget`, các gói host OpenWrt thông thường (`build-essential`, `git`, `rsync`, `bzip2`, `libncurses-dev`, `python3`). Không cần root cho OpenWrt; không cài gì trên router.

```sh
# trong bản clone Linux của fork
bash scripts/mx4200v1-custom/build.sh
```

Luồng: `prepare.sh` (pinned feeds, `feeds update/install`, `make defconfig`, `verify-config.sh`, copy `custom-rootfs/` vào `files/`) rồi `make -j$(nproc)`, rồi `verify-artifacts.sh`:

- đúng một ảnh `*-squashfs-sysupgrade.bin`, đúng tên nhãn riêng;
- SHA-256 khớp `sha256sums` của OpenWrt;
- kernel FIT tách từ tar sysupgrade: magic `d00dfeed`, kích thước `<= 6291456` byte (ghi rõ headroom và so với mốc tham chiếu 6.149.008 byte);
- metadata trailer `fwtool`: bản 1.1, compat 1.0, `supported_devices=["linksys,mx4200v1"]`, nhãn custom;
- `config.buildinfo` giữ đúng nhóm 6m + các gói bắt buộc;
- rootfs squashfs: đủ service/firmware/LuCI menu, NSS 12.5 bật, PPE QoS bật, SQM CAKE disabled, adblock-fast/PBR disabled, không có hash mật khẩu root;
- `dist/` chứa ảnh, `SHA256SUMS`, `sysupgrade-metadata.json`, `config.buildinfo`, manifest, `profiles.json`, `build.log`, `verify-artifacts.log`.

GitHub Actions: `.github/workflows/custom-mx4200v1.yml`, chỉ `workflow_dispatch`, không secret, không release/publish, upload artifact `dist/` (giữ 14 ngày). Workflow chưa chạy trên GitHub vì fork chưa publish.

Reproducibility: nguồn và feed pinned, `SOURCE_DATE_EPOCH=1797642806` (thời điểm commit base), `KBUILD_BUILD_USER/HOST` cố định. Không tuyên bố rebuild bit-identical: OpenWrt sinh khóa ký APK mới mỗi lần nếu không cung cấp khóa, và không nhúng khóa/secret vào repo.

## Kiểm chứng local

**BUILD_EVIDENCE_PLACEHOLDER**

## Rủi ro và giới hạn

- Chưa flash hay chạy trên router thật; mọi kiểm chứng là tĩnh/build host. Cần test thực tế trước khi dùng thường xuyên.
- PBR + PPE hardware flow offload: build và cài đặt tương thích, nhưng chưa xác minh runtime khi bật PBR cùng flowtable offload; mặc định tắt để tránh xung đột. Bật PBR cần kiểm tra lại rule/nftset và offload.
- SQM mặc định tắt và dùng `ppe_cake.qos`; cần đặt đúng tốc độ upload/download trước khi bật. Nếu người dùng đã có queue SQM riêng thì overlay không sửa.
- Root SSH stock OpenWrt có thể đăng nhập bằng mật khẩu rỗng cho tới khi đặt mật khẩu/khóa; đây là hành vi stock, không phải mật khẩu do ảnh tự đặt. Đặt mật khẩu ngay sau khi flash.
- Không kèm cơ chế tự cập nhật `ppe-update`; cập nhật thủ công bằng ảnh sysupgrade mới. Metadata tương thích `linksys,mx4200v1` và giữ config khi sysupgrade, nhưng không có bảo đảm downgrade/rollback ngoài recovery hiện có.
- Không ghép PR #24254; mọi thay đổi driver ath11k/NSS về sau nằm ngoài phạm vi build này.
- Ảnh không ký firmware (`CONFIG_SIGN_FIRMWARE` không bật); chuỗi tin cậy dựa vào SHA-256 và nguồn pinned.
