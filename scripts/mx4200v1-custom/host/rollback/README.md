# MX4200v1 offline rollback tools

Công cụ Bun thuần, chỉ đọc ảnh cục bộ. Không giải nén, không flash, không ghi thiết bị, không gọi mạng/router/WSL. Mọi đường dẫn ảnh truyền qua đối số; không có đường dẫn mặc định và không tự tải ảnh.

## Lệnh

Chạy từ gốc repo:

```powershell
bun scripts/mx4200v1-custom/host/rollback/check-sysupgrade.ts <image.bin> --sha256 <64-hex> [--json]
bun scripts/mx4200v1-custom/host/rollback/check-official-rollback.ts <image.bin> [--json]
```

- `check-sysupgrade.ts`: PASS (exit 0) chỉ khi đủ 9 mục `sha256`, `fwtool`, `metadata`, `tar_layout`, `tar_control`, `fit_limit`, `fit_structure`, `fit_hash`, `squashfs_root`. Thiếu/sai `--sha256` hoặc không đọc được ảnh: exit 2. Kiểm tra fail hoặc SHA lệch: exit 1. Output luôn có `flash_eligible: false` và `FLASH_ELIGIBLE: NO`.
- `check-official-rollback.ts`: chỉ PASS (exit 0) khi đúng tên `openwrt-25.12.6-qualcommax-ipq807x-linksys_mx4200v1-squashfs-sysupgrade.bin`, đúng `13517074` byte, SHA-256 `75d82a48df6cb9472aab5597834dd6c3f87643fe1932ef0eaa6d88fc59115678`, và `check-sysupgrade.ts` PASS toàn bộ với hash chính thức cố định. Thiếu/sai đối số: exit 2. Mọi trường hợp khác, gồm factory, factory đổi tên thành sysupgrade, file thiếu/hỏng/sai hash/kích thước, đều fail closed: exit 1, `OFFICIAL_ROLLBACK_GUARD: FAIL`, `flash_eligible: false`.

## Test

Cần ảnh local truyền tường minh; test không có ảnh mặc định, không tự tải và không skip khi thiếu dữ liệu (thiếu đối số hoặc không đọc được ảnh: exit 2). Fixture tạo trong thư mục tạm và được xóa sau khi chạy.

```powershell
bun scripts/mx4200v1-custom/host/rollback/test-check-sysupgrade.ts --candidate <candidate-sysupgrade.bin> --candidate-sha256 <64-hex> --official <official-25.12.6-sysupgrade.bin> --official-sha256 75d82a48df6cb9472aab5597834dd6c3f87643fe1932ef0eaa6d88fc59115678
bun scripts/mx4200v1-custom/host/rollback/test-check-official-rollback.ts --official <official-25.12.6-sysupgrade.bin> --factory <official-25.12.6-factory.bin>
```

- Test sysupgrade: 14 kiểm tra (2 ảnh dương tính, đủ mã check, đầu ra không cho flash, sai SHA, thiếu `--sha256`, metadata v2, compat 2.0, CONTROL sai board, ảnh cắt nửa, FIT quá 6 MiB, hỏng squashfs magic, hỏng payload FIT, ảnh gốc không đổi).
- Test guard: 8 kiểm tra (official PASS, thiếu đối số exit 2, file thiếu, factory bị từ chối theo tên, factory đổi tên bị từ chối theo kích thước/SHA, file cùng kích thước bị sửa bị từ chối theo SHA, output người đọc ghi FAIL/NO, ảnh gốc không đổi).

## Phạm vi kiểm tra

- `sha256`: khớp đúng hash truyền vào.
- `fwtool`: footer `FWx0`, version 1, kích thước metadata, layout 16 byte, JSON hợp lệ, JAMCRC32 toàn bộ byte trước footer.
- `metadata`: `metadata_version=1.1`, `compat_version=1.0`, chỉ `linksys,mx4200v1`, board `linksys_mx4200v1`, target `qualcommax/ipq807x`, `dist`/`version`/`revision` khác rỗng.
- `tar_layout`, `tar_control`: ustar chặt, đúng `sysupgrade-linksys_mx4200v1/{,CONTROL,kernel,root}`, padding 0, `CONTROL` đúng `BOARD=linksys_mx4200v1\n`.
- `fit_limit`, `fit_structure`, `fit_hash`: kernel FIT 1..6291456 byte (6 MiB), FDT hợp lệ, xác minh hash ảnh FIT và phải có ít nhất một hash đúng.
- `squashfs_root`: SquashFS 4.0, block size/compression hợp lệ, `bytes_used` trong root, bảng metadata/inode/table nằm trong biên, tail padding 0.

## Giới hạn

- Chỉ là precheck offline, không phải bằng chứng sẵn sàng flash và không phải phê duyệt flash. Vẫn cần xác minh phần cứng, slot đang chạy, backup, đường khôi phục, tương thích cấu hình và phê duyệt tường minh.
- Hash truyền vào (hoặc hash official cố định của guard) là neo tin cậy; không xác minh chữ ký/ucert.
- Không giải nén rootfs, không kiểm tra nội dung từng file hay hành vi runtime; chỉ kiểm tra container, superblock và biên bảng SquashFS.
- Không có script flash/ghi thiết bị, không truy cập router, ADB, mạng hay WSL.
- Guard official chỉ dành cho đúng ảnh sysupgrade OpenWrt 25.12.6 MX4200v1 nêu trên.
