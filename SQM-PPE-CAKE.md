# SQM/CAKE trên PPE cho MX4200v1 (offline notes)

Thay đổi đi kèm: `custom-rootfs/etc/uci-defaults/99-mx4200v1-custom`,
`scripts/mx4200v1-custom/verify-defaults.sh`, `scripts/mx4200v1-custom/verify-config.sh`.
Không thêm script/service; cấu hình qua UCI/LuCI, kiểm chứng bằng `tc`/`devlink`/`logread`/`iperf3`.

## Mặc định

- Queue stock `sqm.eth1` của feed được overlay đổi sang `script='ppe_cake.qos'`,
  `qdisc='cake'`, `enabled='0'`, `interface` là cổng WAN vật lý (`network.wan.device`,
  fallback `ifname`, bỏ VLAN/`pppoe-`). Queue user đã sửa không bị đổi.
- Cặp tốc độ ví dụ của feed bị đưa về `0/0`; tốc độ user đã nhập được giữ nguyên.
  `enabled='0'` hoặc `download/upload='0'` nghĩa là **chưa shape** chiều đó; không
  hardcode tốc độ, không bật shaper mặc định.
- `99-flow-offload` vẫn bật PPE hardware flow offload; overlay không sửa firewall,
  không bật thêm offload khác. Không chạy đồng thời `hw_ppe.qos` với `ppe_cake.qos`.
- `verify-config.sh` yêu cầu `CONFIG_PACKAGE_devlink=y` cho profile MX (ppe_cake
  dùng `devlink` cho `dl_shaper/ul_shaper/uplink/ct_dscp`); Makefile `sqm-scripts`
  chung không bị đổi để không ép mọi profile OpenWrt khác.

## Đo và đặt tốc độ

Đo riêng từng chiều khi SQM đang tắt, từ client LAN tới server/peer ngoài:

- Upload (LAN -> WAN, egress): `iperf3 -c <server> -t 20 -P 4`.
- Download (WAN -> LAN, ingress): `iperf3 -c <server> -R -t 20 -P 4`.

Chỉ dùng số đo thực tế: đặt tốc độ khởi đầu bằng **90–95% tốc độ ổn định đo được**
cho từng chiều (upload vào `upload`, download vào `download`, đơn vị kbit/s), rồi
chỉnh theo latency quan sát khi tải. Không chép số mẫu; nếu chưa đo được chiều nào
thì để `0` cho chiều đó.

### LuCI

Network -> SQM QoS -> queue `eth1`: Interface `wan` (cổng WAN vật lý, không phải
`wan.7`/`pppoe-wan`); qdisc `cake`; script `ppe_cake.qos`; nhập `download`/`upload`
đo được; bật Enable. `use_mq` để tắt cho đến khi thử riêng.

### UCI

```sh
uci set sqm.eth1.enabled='1'
uci set sqm.eth1.interface='wan'
uci set sqm.eth1.qdisc='cake'
uci set sqm.eth1.script='ppe_cake.qos'
uci set sqm.eth1.download='<download_kbit_s>'
uci set sqm.eth1.upload='<upload_kbit_s>'
uci commit sqm
/etc/init.d/sqm restart
```

- WAN Ethernet DHCP trần (runtime evidence `network.wan.device=wan`, `proto=dhcp`):
  đặt link layer Ethernet, overhead `44`, mpu `84` (hoặc UCI `sqm.eth1.linklayer='ethernet'`,
  `sqm.eth1.overhead='44'`, `sqm.eth1.tcMPU='84'`). PPPoE/VLAN dùng giá trị theo
  `ppe_cake.qos.help`.
- WAN chưa có uplink/địa chỉ: `ppe_cake.qos` báo `no uplink device on wan` và SQM
  chưa chạy; không phải lỗi boot. Có WAN rồi chạy `/etc/init.d/sqm restart`.
  Nếu first boot chưa có `network.wan.device`, overlay vẫn xong và giữ `interface=eth1`;
  sau khi tạo WAN đặt lại `sqm.eth1.interface='wan'`.

## Kiểm chứng khi có uplink

```sh
DL=$(devlink port show wan | sed -n '1s|/[0-9]*:.*||p')
devlink dev param show "$DL" name dl_shaper
devlink dev param show "$DL" name ul_shaper
devlink dev param show "$DL" name uplink
tc -s qdisc show dev ifb4wan
tc -s qdisc show dev ifb4wanul
tc -s qdisc show dev wan
tc -s filter show dev wan ingress
logread | grep -iE 'sqm|ppe_cake|uplink'
```

Kỳ vọng:

- `ifb4wan`: `cake`/`cake_mq`, `bandwidth` = download đã đặt, `nat dual-dsthost`;
  `ifb4wanul`: `bandwidth` = upload đã đặt, `nat dual-srchost ack-filter`, `diffserv4`.
  Đây là fairness host/flow + NAT; flow PPE offloaded vẫn qua shaper của driver.
- `dl_shaper`/`ul_shaper` trỏ `ifb4wan`/`ifb4wanul`; `uplink` trỏ L3 WAN
  (`wan`, `wan.7` hoặc `pppoe-wan`); `ct_dscp=true`. Fallback IFB nếu driver không
  có shaper.
- Nếu `qca-ppe-qos` đã giữ ingress qdisc trên `wan`, `ppe_cake.qos` cảnh báo và bỏ
  redirect egress của host; flow offloaded vẫn shape qua `ul_shaper`. Không tự xóa
  filter/qdisc của `qca-ppe-qos`.
- Chạy lại `iperf3` upload và `-R` download **riêng**, thêm traffic nền và đo RTT;
  đối chiếu `tc -s qdisc` (`sent/dropped/overlimits/backlog`). Không kết luận từ một chiều.

## An toàn / rollback

```sh
cp /etc/config/sqm /root/sqm.config.bak
cp /etc/config/firewall /root/firewall.config.bak
# tắt/rollback:
uci set sqm.eth1.enabled='0'
uci commit sqm
/etc/init.d/sqm stop
```

`sqm stop` gọi `ppe_cake.qos` dọn `dl_shaper/ul_shaper/uplink/ct_dscp`, filter/IFB
và state. Kiểm tra `tc -s qdisc show dev wan`, `devlink dev param show "$DL" name dl_shaper`
(phải rỗng), `ip link show ifb4wan`. Khôi phục: `cp /root/sqm.config.bak /etc/config/sqm`
rồi `/etc/init.d/sqm restart` (hoặc để `enabled='0'`). Đổi script phải `sqm stop` trước.
Không có cơ chế bỏ riêng overlay ngoài khôi phục `/etc/config/sqm`; queue user đã sửa
không bị ghi đè.

## Giới hạn offline

Chỉ mock UCI, kiểm tra tĩnh driver/source, syntax và rootfs artifact có sẵn; chưa chạy
router, chưa đo traffic/RTT, chưa chạy `tc`/`devlink` thật, chưa build ảnh mới.
