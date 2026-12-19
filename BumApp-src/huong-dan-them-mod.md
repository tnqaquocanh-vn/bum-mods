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

Đường dẫn chỉ được nằm trong `plugins/`, `scripts/`, `profiles/`, `licenses/`.

## 3. Phát hành

1. Sửa mod thì tăng `version` trong `mods.json` và trong `plugin.rc` của mod đó. Sửa app thì tăng hai dòng `AssemblyVersion` và `AssemblyFileVersion` trong `App.cs`.
2. Chạy `build.ps1`. Script sẽ báo lỗi nếu file đổi mà quên tăng số bản.
3. Đẩy toàn bộ thư mục `release` lên kho GitHub. App của mọi người tự thấy bản mới.

## 4. Khi Vodka ra bản mới làm hỏng một mod

Thêm vào mod đó trong `mods.json` rồi phát hành:

```
"blocked": [{ "runner": "16 ký tự đầu SHA-256 của file Vodka mới", "reason": "Mod chưa hợp với bản Vodka này, đang chờ bản sửa." }]
```

App sẽ tạm tắt mod trên đúng bản Vodka đó. Khi có bản sửa, xóa mục `blocked` và tăng `version`, app tự bật lại. App không tự biết trước bản Vodka nào làm hỏng mod, nên cần thử rồi mới thêm vào danh sách.
