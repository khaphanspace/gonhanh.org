Gõ Nhanh - dòng lệnh gonhanh
============================

gonhanh.exe điều khiển Gõ Nhanh đang chạy từ terminal, script hoặc plugin Vim: bật/tắt tiếng
Việt, đổi kiểu gõ, mở/thoát app. Cùng cú pháp với bản macOS/Linux và theo quy ước im-select, nên
các plugin Vim tự chuyển bộ gõ khi đổi mode dùng được ngay.


Cài đặt
-------

1. Giữ thư mục bin này nằm cạnh GoNhanh.exe (gonhanh.exe tìm app ở thư mục bên trên).
2. Mở Gõ Nhanh → Cài đặt → bật "Dòng lệnh gonhanh".
   Gõ Nhanh thêm thư mục bin vào PATH của tài khoản (tắt mục này để gỡ ra).
3. Mở terminal MỚI rồi gõ:  gonhanh help

Nếu chuyển Gõ Nhanh sang thư mục khác, tắt rồi bật lại mục "Dòng lệnh gonhanh".


Các lệnh
--------

  gonhanh                 In trạng thái hiện tại: "vi" hoặc "en"
  gonhanh vi              Bật gõ tiếng Việt, không in gì (dùng cho Vim/script)
  gonhanh en              Tắt gõ tiếng Việt, không in gì (dùng cho Vim/script)
  gonhanh on / off        Bật / tắt và in dòng trạng thái
  gonhanh toggle          Đảo trạng thái bật/tắt
  gonhanh telex / vni     Đổi kiểu gõ và bật tiếng Việt
  gonhanh status          Ví dụ:  ● BẬT │ telex │ gonhanh
  gonhanh start           Mở Gõ Nhanh nếu chưa chạy (đợi đến khi sẵn sàng)
  gonhanh quit            Thoát Gõ Nhanh
  gonhanh uninstall       Gỡ Gõ Nhanh khỏi máy: tác vụ khởi động, PATH, lối tắt menu Start,
                          rồi xóa GoNhanh.exe và thư mục bin này (giữ lại cài đặt)
  gonhanh completion      In script gợi ý lệnh bằng phím Tab cho PowerShell
  gonhanh version         Xem phiên bản
  gonhanh help            Hiển thị trợ giúp

Mã thoát: 0 khi thành công, 1 kèm thông báo lỗi khi Gõ Nhanh chưa chạy hoặc lệnh sai.
Riêng "gonhanh en" vẫn thành công khi Gõ Nhanh chưa chạy (lúc đó gõ phím vốn đã là tiếng Anh),
nên Vim không báo lỗi mỗi lần nhấn Esc. Mỗi lệnh mất khoảng 10 ms.


Gợi ý lệnh bằng Tab (PowerShell)
--------------------------------

Thêm dòng sau vào $PROFILE (mở bằng: notepad $PROFILE), rồi mở terminal mới:

  gonhanh completion | Out-String | Invoke-Expression

Gõ "gonhanh " rồi bấm Tab để lần lượt hiện các lệnh.


Dùng với Vim
------------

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
