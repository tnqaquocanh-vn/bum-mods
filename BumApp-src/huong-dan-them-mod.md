# Thêm mod mới và phát hành bản cập nhật

Mọi mod nằm trong app Bum Mods, mọi cài đặt trong game nằm ở bảng F3.

## 1. Đưa cài đặt của mod vào bảng F3

**Mod viết bằng script (không cần lập trình bảng).** Tạo file `plugins/BumMenu/<tên>.menu`, lưu dạng UTF-8:

```
title = Thời tiết
ini = scripts/thoitiet.ini

section = TRỜI
row = rain | Mưa | bool
hint = Bật hoặc tắt mưa
row = speed | Tốc độ | num | 0 | 3 | 0.5 | x
section = KIỂU
row = mode | Kiểu | choice | sun:Nắng | fog:Sương mù
```

Bảng F3 tự hiện trang này và ghi giá trị vào file `ini`. Script chỉ cần đọc lại file đó. `ini` phải nằm trong thư mục game.

**Mod viết bằng C++.** Dùng `BumHub-src/bum_menu.h`, xem `ConnectHub()` trong `CleanView-src/plugin.cpp` làm mẫu. Không gọi bảng F3 khi đang giữ khóa của chính mod.

## 2. Đưa mod vào app

Thêm một mục vào `packages` trong `mods.json`:

- `id`, `name`, `tagline`, `category`, `version`
- `features`: các nhóm tính năng, mỗi nhóm có `title` và `items`
- `changes`: có gì mới ở bản này
- `art`: tranh 800x450, để trong thư mục `art`
- `needs`: `["vise", "hub"]`
- `files`: `path` là nơi đặt trong thư mục game, `from` là file trên máy này
- `data`: file của người chơi, app chỉ xóa khi họ tự chọn

- `keep: true` ở một file: người chơi chỉnh được file đó, app không ghi đè khi họ đã sửa
- `mark` ở file đầu tiên: dòng chữ chỉ có trong file của mình, dùng khi tên file có thể trùng với mod khác (như `dxgi.dll`)
- `made`: file mod tự sinh ra lúc chạy, app xóa khi gỡ

Đường dẫn chỉ được nằm trong `plugins/`, `scripts/`, `profiles/`, `licenses/`, `reshade-presets/`, `reshade-shaders/`. Vài file của ReShade được đặt cạnh game, danh sách ở hàm `Check` trong `Core.cs`.

## 3. Phát hành

1. Sửa mod thì tăng `version` trong `mods.json` và trong `plugin.rc` của mod đó. Sửa app thì tăng hai dòng `AssemblyVersion` và `AssemblyFileVersion` trong `App.cs`.
2. Chạy `build.ps1`. Script sẽ báo lỗi nếu file đổi mà quên tăng số bản.
3. Đẩy toàn bộ thư mục `BumApp-src/release` lên kho GitHub. App từ bản 1.1 đọc danh mục ở đó và tự thấy bản mới.

Không xóa `catalog.json` và `files/` ở gốc kho: app 1.0 chỉ đọc chỗ đó để lên bản mới. Không xóa `.gitattributes`: thiếu nó git sẽ đổi ký tự xuống dòng, file không còn khớp SHA-256 và app từ chối cài.

## VISE

App tự lấy bản VISE mới nhất từ trang phát hành của letilav0 cho những nơi do app cài VISE. Nếu một bản VISE làm hỏng mod, thêm số bản vào `viseSkip` trong `mods.json` (ví dụ `"viseSkip": ["0.9.1"]`) rồi phát hành, app sẽ bỏ qua bản đó.

## 4. Khi Vodka ra bản mới làm hỏng một mod

Thêm vào mod đó trong `mods.json` rồi phát hành:

```
"blocked": [{ "runner": "16 ký tự đầu SHA-256 của file Vodka mới", "reason": "Mod chưa hợp với bản Vodka này, đang chờ bản sửa." }]
```

App sẽ tạm tắt mod trên đúng bản Vodka đó. Khi có bản sửa, xóa mục `blocked` và tăng `version`, app tự bật lại. App không tự biết trước bản Vodka nào làm hỏng mod, nên cần thử rồi mới thêm vào danh sách.
