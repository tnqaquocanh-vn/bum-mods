# Bum Mods — Mod cho GTA VI trên máy tính

**Bum Mods** là ứng dụng cài và cập nhật mod cho game GTA VI chạy qua lớp tương thích **Vodka/Larp** trên Windows. Bạn chỉ cần mở app, bấm một nút, mọi thứ còn lại app tự lo.

## App gồm những gì

- **Ứng dụng BumMods.exe** — tìm tự động thư mục game trên máy, cài mod, cập nhật mod khi có bản mới, tự cài lại khi bạn tắt game.
- **Bảng chỉnh F3 chung** — vào game bấm **F3** để mở một bảng điều khiển duy nhất chứa cài đặt của mọi mod. Chỉnh bằng phím mũi tên + Enter, hoặc bấm trực tiếp bằng chuột.
- **Mod Đồng hồ xe (VehicleHud)** — đồng hồ hiện đại cạnh bản đồ nhỏ: tốc độ, vòng tua, số, xăng, độ bền xe; ODO riêng cho từng xe theo biển số; đổi km/dặm mà số đã đi vẫn giữ.
- **Mod Đồ họa trong (CleanView)** — hình sáng, rõ, màu tươi: bỏ viền tối, dải tối trên dưới, lớp ám vàng; chỉnh mức từng thứ trong bảng F3.
- **Mod Bộ màu chân thật** — màu như phim: cảnh có chiều sâu, cây cỏ tự nhiên, trời trong. Có hai kiểu (Như phim, Tươi sáng), chỉnh độ sáng, tương phản, đậm nhạt, lạnh ấm ngay trong bảng F3. F12 bật tắt, Shift+F12 đổi kiểu.
- **Tự cập nhật VISE** — app theo dõi trang phát hành của VISE và tự cài bản mới, có nút quay lại bản cũ. VISE do launcher khác cài thì app không đụng tới.

## Cách dùng cho người chơi

1. Tải **BumMods.exe** từ trang [Releases](../../releases) về máy.
2. Mở app. App tự tìm thư mục game (nơi có `vodka.exe` hoặc `larp.exe`). Không tìm thấy thì bấm **CHỌN THƯ MỤC GAME** và chỉ thư mục bạn hay mở game.
3. Bấm **CÀI TẤT CẢ**. App tự tải và đặt đúng chỗ mọi file, kèm VISE (giấy phép MIT).
4. Vào game, bấm **F3** để chỉnh mọi mod trong một bảng chung.

App tự kiểm tra bản mới mỗi lần mở và tự cài khi game đang tắt. Muốn gỡ: bấm vào thẻ mod, chọn **Gỡ mod**; muốn trả game về như cũ: **Thiết lập → Khôi phục về như cũ**.

## Yêu cầu

- Windows 10/11 x64.
- Bản game GTA VI đã chạy được qua **Vodka/Larp** trên máy bạn (app không kèm và không thay thế phần chạy game).
- Không cần cài gì khác: VISE loader đi kèm catalog, mọi file đều được kiểm tra SHA-256 trước khi ghi vào thư mục game.

## Với người phát triển mod

Xem [BumApp-src/huong-dan-them-mod.md](BumApp-src/huong-dan-them-mod.md) — hướng dẫn thêm mod mới vào app (khai báo trong `mods.json`, cài đặt vào bảng F3 qua file `.menu` hoặc `BumHub-src/bum_menu.h`) và quy trình phát hành bản cập nhật.

### Build từ mã nguồn

- **App (C#/WPF):** trong `BumApp-src`, chạy `build.ps1` (cần Visual Studio 2022 BuildTools có Roslyn csc và Node.js).
- **Ba plugin (C++20):** chạy `build.cmd` trong `BumHub-src`, `VehicleHud-src`, `CleanView-src` (cần MSVC BuildTools vcvars64).
- **Kiểm thử:** mỗi `build.cmd test` dựng bộ kiểm thử không cần game thật:
  - `VehicleHud-src/build/test_host.exe VehicleHud.asi <game exe> .`
  - `CleanView-src/build/test_host.exe CleanView.asi . <vodka/larp runner exe>`
  - `BumHub-src/build/test_hub.exe . <VehicleHud.asi> <CleanView.asi>`
  - `VehicleHud-src/build/test_preview.exe .` (xem trước giao diện đồng hồ)
- VISE 0.7.1 chính chủ lấy bằng `node get_vise.js` trong `VehicleHud-src` (tự đối chiếu SHA-256 với GitHub).

### Bố cục kho

```
BumApp-src/     ứng dụng Windows (App.cs, Core.cs, Window.xaml, mods.json)
BumHub-src/     plugin bảng F3 chung + bộ kiểm thử tích hợp
VehicleHud-src/ plugin đồng hồ xe + ODO + bộ kiểm thử
ReShade-src/    bộ màu: shader, hai kiểu màu, bộ nạp ReShade và phần nối với bảng F3
CleanView-src/  plugin chỉnh màu/đồ họa + bộ kiểm thử
BumApp-src/release/  catalog.json và các file người chơi tải về (kênh cập nhật của app từ bản 1.1)
catalog.json, files/  chỉ để đưa app 1.0 lên bản mới, không cần sửa và không được xóa
```

## Giấy phép

- Mã nguồn trong kho này: **GPL-3.0** (xem [LICENSE](LICENSE)), bám theo giấy phép của Larp mà các plugin này chạy trên.
- **ReShade 6.9.1** của crosire theo giấy phép BSD-3-Clause, dùng nguyên bản; giấy phép ở [ReShade-src/LICENSE-ReShade.txt](ReShade-src/LICENSE-ReShade.txt).
- **VISE** của letilav0 theo giấy phép MIT; mãlicense kèm trong `licenses/` khi cài.
- Kho này **không chứa bất kỳ file gốc của game** — game, asset, save, cache đều do bạn tự cung cấp qua bản Vodka/Larp của bạn.
