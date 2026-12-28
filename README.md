# TailRemote Qt — Native Linux Client (Moonlight-Inspired)

Ứng dụng client C++20 / Qt6 native dành cho **[TailRemote](https://github.com/LewisOrton/tailremote)**, lấy cảm hứng từ kiến trúc điều khiển của **Moonlight-Qt** và **Sunshine** để khắc phục triệt để các giới hạn của trình duyệt web mà vẫn giữ nguyên độ ổn định của giao thức P2P `TailRTC`.

## Điểm vượt trội so với dùng trình duyệt

1. **Chiếm trọn phím tắt hệ thống (Wayland `keyboard-shortcuts-inhibit-v1` & X11 `XGrabKeyboard`)**
   - Chuyển tiếp trực tiếp `Alt+Tab`, `Super/Win/Cmd`, `Ctrl+W`, `Ctrl+T`, `Ctrl+N`, `Ctrl+Tab`, `Alt+F4`, `F1..F12`, `Esc` sang máy từ xa mà không bị trình duyệt đóng tab hay Wayland (KDE KWin / Hyprland / GNOME) chặn mất.
   - Đọc trực tiếp mã phím phần cứng Linux (`evdev` / XKB `nativeScanCode`) và tự động nhả toàn bộ phím đang giữ khi chuyển cửa sổ hoặc tắt Grab, chống kẹt phím `Ctrl`/`Alt`/`Super` 100%.
2. **Hệ thống tổ hợp phím điều khiển kiểu Moonlight (`Ctrl + Alt + Shift + <Phím>`)**
   - `Ctrl+Alt+Shift+Z` : Bật / Tắt chế độ chiếm phím tắt (Grab ON / OFF)
   - `Ctrl+Alt+Shift+Q` : Ngắt kết nối về màn hình danh sách máy chủ (Host Hub)
   - `Ctrl+Alt+Shift+X` : Bật / Tắt Toàn màn hình (Fullscreen)
   - `Ctrl+Alt+Shift+S` : Bật / Tắt bảng thông số hiệu năng thời gian thực (Performance Stats HUD)
   - `Ctrl+Alt+Shift+D` : Chuyển nhanh giữa các màn hình từ xa (Multi-Monitor)
   - `Ctrl+Alt+Shift+M` : Tắt / Bật âm thanh từ xa
   - `Ctrl+Alt+Shift+V` : Gõ trực tiếp nội dung Clipboard cục bộ sang máy từ xa (hữu ích cho màn hình khóa / terminal)
   - `Ctrl+Alt+Shift+F` : Tải ngay file vừa copy trên máy từ xa về `~/Downloads`
   - `Ctrl+Alt+Shift+C` : Đảo phím `Ctrl` ↔ `Super/Cmd`
   - `Ctrl+Alt+Shift+L` : Khóa con trỏ chuột bên trong khung cửa sổ (`pointer-constraints-v1`)
   - `Ctrl+Alt+Shift+R` : Yêu cầu khung hình IDR Keyframe tức thì
   - `Ctrl+Alt+Shift+B` : Hiện / Ẩn thanh công cụ nổi phía trên
   - `Ctrl+Alt+Shift+E` : Mở cửa sổ Nhật ký lỗi & Copy báo cáo gửi Feedback
   - `Ctrl+Alt+Shift+Del` : Gửi `Ctrl+Alt+Del` (SAS) tới máy chủ Windows
3. **Chuột 5 nút & Giao thức 2 kênh SCTP độ trễ cực thấp**
   - Hỗ trợ đầy đủ nút phụ chuột (`Back` / `Forward` bên hông chuột) mà không bị trình duyệt lùi trang.
   - Kênh `mouse` (`ordered: false, maxRetransmits: 0`) cho chuyển động chuột mượt không nghẽn + kênh `input` tin cậy cho thao tác kéo-thả, click và phím.
4. **Đồng bộ Clipboard & Kéo-Thả File Native**
   - Đồng bộ clipboard văn bản hai chiều trực tiếp với `QClipboard` của hệ điều hành — không popup xin quyền, hoạt động cả trên LAN `http://` lẫn Tailscale `https://`.
   - Kéo-thả file từ trình quản lý file vào cửa sổ để tải thẳng lên `Downloads`, `Desktop` hoặc `Clipboard` của máy từ xa.
5. **Giữ trọn độ ổn định P2P WebRTC & Giải mã phần cứng**
   - Tự động tắt mDNS ICE obfuscation để kết nối trực tiếp IP Tailscale (`100.x.y.z`) và LAN tức thì.
   - Nâng mức SDP H.264 (Level 5.2) & HEVC/H.265 (Level 153+) hỗ trợ tới 4K 120/144 FPS, âm thanh Opus Stereo và tự động đặt Jitter Buffer `0 ms` khi RTT < 3.5 ms.
   - Lưu cookie phiên `tr_auth` bền vững tại `~/.config/tailremote-qt/` để không phải nhập lại mã PIN mỗi lần mở app.
6. **Hệ thống Ghi Log & Gửi Feedback 1 chạm (`DiagnosticLogger`)**
   - Mọi lỗi kết nối mạng, TLS, WebRTC/ICE, giải mã video, Wayland Grab hay crash đều được tự động lưu tức thì tại:
     `~/.local/share/tailremote-qt/logs/tailremote-qt-latest.log` (giữ tự động 10 phiên gần nhất).
   - Tự động ẩn toàn bộ mã PIN, token, cookie và mật khẩu (`<REDACTED>`) trước khi ghi.
   - Bấm **`📋 Copy Log Lỗi`** ngay trên màn hình báo lỗi hoặc bấm **`📋 Xem Log / Báo Lỗi`** (`Ctrl+Alt+Shift+E`) để copy báo cáo Markdown hoàn chỉnh và dán gửi feedback ngay lập tức.

## Biên dịch & Đóng gói Đa Nền Tảng (Release v1.0)

Dự án hỗ trợ đóng gói tự động qua GitHub Actions (`.github/workflows/release.yml`) khi đẩy tag `v1.0` (hoặc `v*`) cho 5 nền tảng:

- **Windows 11 x64 (`win11-x64`)**: `TailRemote-Qt-v*-windows-x64.zip` (MSVC + Qt6 WebEngine + `WH_KEYBOARD_LL` & `ClipCursor`)
- **Windows 11 ARM64 (`win11-arm64`)**: `TailRemote-Qt-v*-windows-arm64.zip` (MSYS2 `CLANGARM64` native ARM64 + Qt6 WebEngine)
- **Linux x64 (`linux-x64`)**: `.AppImage` (portable), `.deb` (Ubuntu/Debian), `.tar.gz` (Arch/CachyOS/distro-native Qt6)
- **Linux ARM64 (`linux-arm64`)**: `.AppImage` (portable), `.deb` (Ubuntu/Armbian/RPi ARM64), `.tar.gz`
- **Android 8.0+ (`android`)**: `TailRemote-Qt-v*-android.apk` — Ứng dụng Android native (Trackpad mượt 2 ngón cuộn/chuột phải, Direct Touch, bắt chuột ngoài Pointer Capture API 26+, bàn phím rời evdev scanCode, gõ Tiếng Việt qua IME, đồng bộ Clipboard/File & Log lỗi)

### Biên dịch bản Android APK

Yêu cầu JDK 17 + Android SDK (API 35) + Gradle 8.9:

```bash
gradle --project-dir android testDebugUnitTest
gradle --project-dir android assembleRelease
```

> Lưu ý ký APK trên GitHub Actions: Nếu chưa cấu hình các GitHub Secrets (`ANDROID_KEYSTORE_BASE64`, `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS`, `ANDROID_KEY_PASSWORD`), workflow sẽ tự động ký `app-release.apk` bằng debug keystore tạm thời để bạn cài trực tiếp ngay lên điện thoại; khi cập nhật bản CI sau mà không có keystore cố định, hãy gỡ bản cũ trước hoặc thêm keystore secret vào GitHub Repo.

### Biên dịch thủ công trên Linux

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure
./build/tailremote-qt
```

Đóng gói `.tar.gz` / `.deb` / `.AppImage`:

```bash
BUILD_APPIMAGE=1 ./packaging/linux/package-linux.sh build dist
```

Hoặc kết nối thẳng từ dòng lệnh (giống `moonlight`):

```bash
./build/tailremote-qt https://my-host.ts.net:7443 --fullscreen --fps 120 --bitrate 50
```

## Cài đặt vào Menu ứng dụng Desktop

```bash
chmod +x install-local.sh
./install-local.sh
```
