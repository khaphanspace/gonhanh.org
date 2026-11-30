Gõ Nhanh - bộ gõ tiếng Việt cho Windows
=======================================

Windows 10 (19041+) và Windows 11, x64 hoặc ARM64 (tên gói ghi -win-x64 hay -win-arm64).
Không cần cài thêm gì, hoạt động hoàn toàn offline.

  GoNhanh.exe        Bộ gõ: chạy file này là dùng được
  bin\gonhanh.exe    Dòng lệnh cho terminal, script, Vim (không bắt buộc, xem bên dưới)
  README.txt         Hướng dẫn này


Bắt đầu
-------

1. Để thư mục này ở một chỗ cố định (ví dụ trong Documents), rồi chạy GoNhanh.exe.
   File chưa được ký số nên lần đầu Windows SmartScreen có thể cảnh báo:
   chọn "More info" → "Run anyway".
2. Icon ⚡ hiện ở khay hệ thống, góc phải taskbar (bấm mũi tên ^ nếu không thấy).
   Gõ Nhanh cũng thêm "Gõ Nhanh" vào menu Start, tìm được bằng Search (gõ "go nhanh").
3. Click icon hoặc nhấn Ctrl + Space để chuyển tiếng Việt ↔ tiếng Anh
   (icon có màu = tiếng Việt, xám = tiếng Anh). Click phải icon để mở menu và Cài đặt.

Nên bật trong Cài đặt:
  - "Khởi động cùng hệ thống": có bộ gõ ngay khi đăng nhập, trước các ứng dụng khác.
  - "Chạy với quyền quản trị" (trang Nâng cao, hiện khi bật "Hiển thị cài đặt nâng cao"):
    để gõ được trong cửa sổ chạy quyền Administrator (Terminal, Task Manager...).
    Windows chỉ hỏi UAC một lần.


Gõ tiếng Việt
-------------

  Telex   as af ar ax aj → á à ả ã ạ   aa aw → â ă   ee oo → ê ô   ow uw → ơ ư   dd → đ
  VNI     a1 a2 a3 a4 a5 → á à ả ã ạ   a6 a8 → â ă   e6 o6 → ê ô   o7 u7 → ơ ư   d9 → đ

Cài đặt còn có: bảng gõ tắt, tự khôi phục từ tiếng Anh, nhớ tiếng Việt/Anh theo từng ứng
dụng, đổi phím chuyển, âm thanh. Dùng được bằng bàn phím và trình đọc màn hình.


Cập nhật, gỡ cài đặt
--------------------

Cập nhật: Cài đặt → trang Nâng cao → bật "Tự kiểm tra bản mới". Khi có bản mới, bấm
"Có bản mới": Gõ Nhanh tải về, kiểm tra rồi thay bản cũ ngay trong thư mục này.

Gỡ: Cài đặt → trang Nâng cao → "Gỡ Gõ Nhanh khỏi máy" (hoặc lệnh: gonhanh uninstall).
Gõ Nhanh gỡ tác vụ khởi động, PATH, lối tắt menu Start rồi xóa các tệp của nó trong thư mục
này. Cài đặt và bảng gõ tắt được giữ lại, trừ khi chọn xóa cả cài đặt.


Dòng lệnh gonhanh
-----------------

bin\gonhanh.exe điều khiển Gõ Nhanh đang chạy từ terminal, script hoặc plugin Vim. Cùng cú
pháp với bản macOS/Linux và theo quy ước im-select, nên các plugin Vim tự chuyển bộ gõ khi
đổi mode dùng được ngay.

Cài: giữ thư mục bin cạnh GoNhanh.exe, mở Cài đặt → trang Nâng cao → bật "Dòng lệnh
gonhanh" (Gõ Nhanh thêm thư mục bin vào PATH của tài khoản), rồi mở terminal MỚI và gõ:
gonhanh help. Nếu chuyển Gõ Nhanh sang thư mục khác, tắt rồi bật lại mục này.

  gonhanh                 In trạng thái hiện tại: "vi" hoặc "en"
  gonhanh vi              Bật gõ tiếng Việt, không in gì (dùng cho Vim/script)
  gonhanh en              Tắt gõ tiếng Việt, không in gì (dùng cho Vim/script)
  gonhanh on / off        Bật / tắt và in dòng trạng thái
  gonhanh toggle          Đảo trạng thái bật/tắt
  gonhanh telex / vni     Đổi kiểu gõ và bật tiếng Việt
  gonhanh status          Ví dụ:  ● BẬT │ telex │ gonhanh
  gonhanh start           Mở Gõ Nhanh nếu chưa chạy (đợi đến khi sẵn sàng)
  gonhanh quit            Thoát Gõ Nhanh
  gonhanh uninstall       Gỡ Gõ Nhanh khỏi máy (giữ lại cài đặt)
  gonhanh completion      In script gợi ý lệnh bằng phím Tab cho PowerShell
  gonhanh version         Xem phiên bản
  gonhanh help            Hiển thị trợ giúp

Mã thoát: 0 khi thành công, 1 kèm thông báo lỗi khi Gõ Nhanh chưa chạy hoặc lệnh sai.
Riêng "gonhanh en" vẫn thành công khi Gõ Nhanh chưa chạy (lúc đó gõ phím vốn đã là tiếng Anh),
nên Vim không báo lỗi mỗi lần nhấn Esc. Mỗi lệnh mất khoảng 10 ms.

Gợi ý lệnh bằng Tab (PowerShell): thêm dòng sau vào $PROFILE (mở bằng: notepad $PROFILE),
rồi mở terminal mới. Gõ "gonhanh " rồi bấm Tab để lần lượt hiện các lệnh.

  gonhanh completion | Out-String | Invoke-Expression

Neovim (im-select.nvim):

  require("im_select").setup({
    default_command = "gonhanh",
    default_im_select = "en",
  })

VS Code (VSCodeVim, settings.json):

  "vim.autoSwitchInputMethod.enable": true,
  "vim.autoSwitchInputMethod.defaultIM": "en",
  "vim.autoSwitchInputMethod.obtainIMCmd": "gonhanh",
  "vim.autoSwitchInputMethod.switchIMCmd": "gonhanh {im}"

Obsidian (Vim Motions → Input method switching):
  IM binary path        đường dẫn đầy đủ tới bin\gonhanh.exe
  Obtain IM arguments   để trống
  Switch IM arguments   {im}
  Normal mode IM        en


Thêm thông tin: https://github.com/khaphanspace/gonhanh.org/blob/main/docs/install-windows.md
Mã nguồn (BSD-3-Clause): https://github.com/khaphanspace/gonhanh.org
