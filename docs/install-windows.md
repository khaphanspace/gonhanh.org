# Gõ Nhanh trên Windows

**Trạng thái:** Beta · Windows 10 (19041+) và Windows 11 · x64 và ARM64

## Cài đặt

1. Tải tại [Releases](https://github.com/khaphanspace/gonhanh.org/releases): `GoNhanh-<phiên bản>-win-x64.zip` cho máy thường (Intel, AMD), `GoNhanh-<phiên bản>-win-arm64.zip` cho máy chip ARM như Snapdragon (Surface Pro, Copilot+ PC). Không rõ máy dùng chip gì: mở **Settings → System → About**, xem dòng *System type* (`x64-based` hoặc `ARM-based`).
2. Giải nén và chạy `GoNhanh.exe` (~2 MB, không cần cài thêm runtime nào). `README.txt` bên cạnh là hướng dẫn ngắn; thư mục `bin` chứa công cụ [dòng lệnh](#dòng-lệnh-vim-script), không bắt buộc.
3. Icon ⚡ xuất hiện ở khay hệ thống (góc phải taskbar). Bấm mũi tên **^** nếu không thấy, có thể kéo icon ra taskbar để luôn hiển thị.

> File chưa được ký số nên lần đầu Windows SmartScreen có thể cảnh báo: chọn **More info → Run anyway**.

Lần đầu chạy, Gõ Nhanh thêm lối tắt **Gõ Nhanh** vào menu Start (trỏ tới `GoNhanh.exe` ở thư mục hiện tại) để mở lại hoặc ghim lên taskbar. Không muốn có lối tắt: Cài đặt → trang **Nâng cao** → tắt **Hiện trong menu Start**.

Muốn Gõ Nhanh tự chạy khi mở máy: mở Cài đặt → bật **Khởi động cùng hệ thống**. Gõ Nhanh tạo một tác vụ trong Task Scheduler (tên `GoNhanh autostart …`) chạy ngay khi đăng nhập, nên có bộ gõ trước các ứng dụng khởi động khác thay vì phải đợi chúng lần lượt chạy xong. Nếu chuyển Gõ Nhanh sang thư mục khác, chỉ cần mở bản mới một lần là tác vụ được cập nhật.

Windows không cho chương trình chạy quyền thường gửi phím vào cửa sổ chạy quyền quản trị (Terminal/PowerShell "Run as administrator", Task Manager…), nên ở đó Gõ Nhanh không gõ được tiếng Việt. Muốn gõ được: Cài đặt → trang **Nâng cao** → bật **Chạy với quyền quản trị** và đồng ý hộp thoại UAC (chỉ hỏi một lần). Gõ Nhanh đặt tác vụ khởi động ở mức quyền cao nhất; từ đó mọi lần mở (đăng nhập, menu Start, `gonhanh start`) đều chạy với quyền quản trị mà không hỏi lại. Tắt mục này thì lần mở sau Gõ Nhanh chạy lại quyền thường.

### Gỡ cài đặt

Cài đặt → trang **Nâng cao** → **Gỡ Gõ Nhanh khỏi máy** (cuối trang), hoặc chạy `gonhanh uninstall`. Gõ Nhanh thoát, gỡ tác vụ khởi động, thư mục `bin` khỏi `PATH` và lối tắt menu Start, rồi xóa `GoNhanh.exe`, `README.txt` của nó và thư mục `bin`; các tệp khác trong thư mục được giữ nguyên. Cài đặt, bảng gõ tắt và danh sách app đã nhớ được giữ lại để cài lại sau này; muốn xóa luôn thì đánh dấu ô **Xóa cả cài đặt…** trong hộp thoại xác nhận. Tác vụ chạy quyền quản trị chỉ gỡ được khi Gõ Nhanh đang chạy quyền quản trị; nếu không, Gõ Nhanh báo lại để bạn xóa `GoNhanh autostart …` trong Task Scheduler.

## Sử dụng

| Thao tác | Kết quả |
|----------|---------|
| Click icon ⚡ ở khay | Chuyển tiếng Việt ↔ tiếng Anh (icon có màu = tiếng Việt, xám = tiếng Anh) |
| `Ctrl` + `Space` | Chuyển tiếng Việt ↔ tiếng Anh. Đổi được trong Cài đặt: bấm dòng **Bật/tắt bộ gõ** rồi nhấn tổ hợp mới, ví dụ `Alt` + `Z`, hoặc chỉ `Ctrl` + `Shift` (nhấn cùng lúc rồi thả). `Esc` để hủy, `Backspace` để về `Ctrl` + `Space` |
| Click phải icon | Menu: bật tiếng Việt, kiểu gõ Telex/VNI, Cài đặt, Thoát |
| Rê chuột lên icon | Xem chế độ hiện tại, ví dụ "Tiếng Việt (Telex)" |

Cửa sổ Cài đặt giống bản macOS: cột trái có logo, phiên bản (kèm **Mới nhất** / **Có bản mới** khi bật tự kiểm tra) và ba trang:

- **Cài đặt**: bật/tắt bộ gõ, kiểu gõ Telex/VNI (với Telex thêm gõ W thành Ư, gõ `[ ]` thành Ơ Ư, tự khôi phục tiếng Anh); phím bật/tắt bộ gõ và **Hoàn tác dấu vừa gõ** (bấm `Esc` ngay sau khi gõ để trả lại phím đã gõ, ví dụ `việt` → `vieetj`); đặt dấu kiểu mới, phụ âm ngoại, tự viết hoa đầu câu; **Bảng gõ tắt** (thêm, sửa, bật/tắt, nhập/xuất file), nhớ trạng thái theo app, âm thanh; khởi động cùng hệ thống và **Hiển thị cài đặt nâng cao**.
- **Nâng cao** (hiện khi bật **Hiển thị cài đặt nâng cao**): **App chưa nhớ** (khi chuyển sang app chưa bật/tắt lần nào thì giữ trạng thái hiện tại, luôn bật tiếng Việt hoặc luôn dùng tiếng Anh), **Ứng dụng đã nhớ** (danh sách app đã nhớ, bật/tắt tiếng Việt cho từng app hoặc quên một app/tất cả), chạy với quyền quản trị, hiện trong menu Start, dòng lệnh `gonhanh`, tự kiểm tra bản mới và gỡ cài đặt.
- **Giới thiệu**: phiên bản, liên kết Ủng hộ, Báo lỗi, GitHub.

Có thể dùng hoàn toàn bằng bàn phím (`Tab`, mũi tên, `Space`/`Enter`, `Esc`) và trình đọc màn hình (Narrator, NVDA).

### Quyền riêng tư

Gõ Nhanh hoạt động hoàn toàn offline: không quảng cáo, không thu thập dữ liệu. Ứng dụng chỉ kết nối GitHub để kiểm tra bản mới nếu bạn tự bật **Tự kiểm tra bản mới** trong Cài đặt (mặc định tắt). Khi có bản mới, cột trái Cài đặt hiện **Có bản mới**: bấm vào, đồng ý, Gõ Nhanh tải gói Windows của bản phát hành từ GitHub (kiểm tra mã SHA-256 nếu GitHub cung cấp), thay bản đang dùng ngay trong thư mục hiện tại rồi tự khởi động lại; lỗi ở bước nào thì bản cũ được giữ nguyên.

## Dòng lệnh (Vim, script)

`bin\gonhanh.exe` điều khiển Gõ Nhanh đang chạy, cùng cú pháp với bản macOS/Linux và theo quy ước `im-select`, nên dùng được cho các plugin Vim tự chuyển bộ gõ khi đổi mode. Hướng dẫn kèm theo nằm trong `README.txt` cạnh `GoNhanh.exe`. Không có tên ngắn `gn`: tên đó trùng với công cụ build `gn` của Google (Chromium) mà nhiều lập trình viên đã có trong `PATH`.

Để gõ `gonhanh` ở mọi nơi: mở Cài đặt → bật **Dòng lệnh gonhanh**. Gõ Nhanh thêm thư mục `bin` vào `PATH` của tài khoản (tắt để gỡ ra), sau đó mở terminal mới là dùng được. Nếu chuyển Gõ Nhanh sang thư mục khác, tắt rồi bật lại mục này.

| Lệnh | Kết quả |
|------|---------|
| `gonhanh` | In trạng thái hiện tại: `vi` hoặc `en` |
| `gonhanh vi` / `gonhanh en` | Bật / tắt tiếng Việt, không in gì (dùng cho Vim/script) |
| `gonhanh on` / `off` / `toggle` | Bật / tắt / đảo trạng thái, in dòng trạng thái |
| `gonhanh telex` / `vni` | Đổi kiểu gõ và bật tiếng Việt |
| `gonhanh status` | Ví dụ `● BẬT │ telex │ gonhanh` |
| `gonhanh start` / `quit` | Mở Gõ Nhanh (đợi đến khi sẵn sàng, nên dùng được `gonhanh start; gonhanh vi`) / thoát Gõ Nhanh |
| `gonhanh uninstall` | Gỡ Gõ Nhanh khỏi máy, giữ lại cài đặt (xem [Gỡ cài đặt](#gỡ-cài-đặt)) |
| `gonhanh completion` | In script gợi ý lệnh khi bấm `Tab` trong PowerShell |
| `gonhanh version` / `help` | Phiên bản / trợ giúp |

**Gợi ý lệnh bằng Tab (PowerShell):** thêm dòng sau vào `$PROFILE` (mở bằng `notepad $PROFILE`), rồi mở terminal mới. Gõ `gonhanh ` rồi bấm `Tab` để lần lượt hiện các lệnh (`gonhanh t` + `Tab` → `toggle`, `telex`):

```powershell
gonhanh completion | Out-String | Invoke-Expression
```

Lệnh trả mã thoát `0` khi thành công, `1` kèm thông báo lỗi nếu Gõ Nhanh chưa chạy hoặc lệnh sai. Riêng `gonhanh en` vẫn thành công khi Gõ Nhanh chưa chạy (lúc đó gõ phím vốn đã là tiếng Anh), nên Vim không báo lỗi mỗi lần nhấn `Esc`. Mỗi lệnh mất khoảng 10 ms. Lệnh `vi`/`en` không làm gì (không phát âm thanh) nếu trạng thái đã đúng. Dòng lệnh vẫn dùng được khi Gõ Nhanh chạy với quyền Administrator.

**Neovim** ([im-select.nvim](https://github.com/keaising/im-select.nvim)):

```lua
require("im_select").setup({
  default_command = "gonhanh",
  default_im_select = "en",
})
```

**VS Code** (VSCodeVim, `settings.json`):

```json
"vim.autoSwitchInputMethod.enable": true,
"vim.autoSwitchInputMethod.defaultIM": "en",
"vim.autoSwitchInputMethod.obtainIMCmd": "gonhanh",
"vim.autoSwitchInputMethod.switchIMCmd": "gonhanh {im}"
```

**Obsidian** (Vim Motions → Input method switching): IM binary path là đường dẫn tới `bin\gonhanh.exe`, *Obtain IM arguments* để trống, *Switch IM arguments* là `{im}`, *Normal mode IM* là `en`.

## Quy tắc gõ

### Telex

| Gõ | Kết quả | Mô tả |
|----|---------|-------|
| `as`, `af`, `ar`, `ax`, `aj` | á, à, ả, ã, ạ | Dấu thanh |
| `aa`, `aw` | â, ă | Dấu mũ / trăng |
| `ee`, `oo` | ê, ô | Dấu mũ |
| `ow`, `uw` | ơ, ư | Dấu móc |
| `dd` | đ | Gạch ngang |

### VNI

| Gõ | Kết quả | Mô tả |
|----|---------|-------|
| `a1`-`a5` | á, à, ả, ã, ạ | Dấu thanh (1 sắc, 2 huyền, 3 hỏi, 4 ngã, 5 nặng) |
| `a6`, `a8` | â, ă | Dấu mũ (6) / trăng (8) |
| `o6`, `e6` | ô, ê | Dấu mũ |
| `o7`, `u7` | ơ, ư | Dấu móc (7) |
| `d9` | đ | Gạch ngang (9) |

## Hiệu năng

| Chỉ số | Kết quả đo |
|--------|-----------|
| Thời gian engine xử lý một phím | ~1–2 µs trung bình |
| Bộ nhớ khi chạy nền | ~0,2 MB (cột Memory trong Task Manager) |
| Kích thước | ~2 MB, một file exe |

## Xử lý sự cố

- **Không gõ được trong một ứng dụng:** ứng dụng đó có thể đang chạy với quyền Administrator; Windows chặn ứng dụng thường gửi phím vào ứng dụng quyền cao hơn.
- **Gõ ra chữ không dấu:** kiểm tra kiểu gõ (rê chuột lên icon); gõ Telex khi đang chọn VNI sẽ không ra dấu.
- **Trò chơi toàn màn hình:** một số game chặn keyboard hook; chuyển sang tiếng Anh khi chơi.

## Build từ mã nguồn

Xem [platforms/windows/README.md](../platforms/windows/README.md). Tóm tắt:

```powershell
powershell -ExecutionPolicy Bypass -File scripts/setup/windows.ps1   # kiểm tra Rust, CMake, VS Build Tools
powershell -ExecutionPolicy Bypass -File scripts/build-windows.ps1   # → platforms/windows/publish/GoNhanh.exe
```
