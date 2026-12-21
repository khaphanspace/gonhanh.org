#include "settings_window.h"
#include "resource.h"
#include "settings.h"
#include "shortcuts_dialog.h"
#include "system_tray.h"
#include "update_checker.h"
#include "update_installer.h"
#include "ime_state.h"
#include "cli_path.h"
#include "autostart.h"
#include "per_app.h"
#include "per_app_dialog.h"
#include "hotkey.h"
#include "keyboard_hook.h"
#include "uninstall.h"
#include <commctrl.h>
#include <shellapi.h>
#include <windowsx.h>
#include "fluent_ui.h"
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <thread>
#include <vector>


namespace gonhanh {

namespace {

using namespace fluent;

// ---------------------------------------------------------------------------
// Layout constants (logical pixels at 96 DPI)
// ---------------------------------------------------------------------------
constexpr int kClientW = 780;
// Fixed height like the macOS window (pages scroll), never taller than the screen. The sidebar
// needs ~180 for the header and ~150 for the page list; the About page ~400.
constexpr int kClientH = 620;
constexpr int kMinClientH = 440;
constexpr int kSidebarW = 248;
constexpr int kPagePadX = 24;
constexpr int kPagePadTop = 4;      // The (invisible) title bar already spaces the top
constexpr int kPagePadBottom = 20;
constexpr int kGroupGap = 12;
constexpr int kRowH = 42;
constexpr int kRowSubH = 52;
constexpr int kCardRadius = 6;
constexpr int kRowPadX = 18;
constexpr int kScrollHitW = 14;

constexpr UINT_PTR kTimerUpdate = 1;
constexpr UINT_PTR kTimerAnim = 2;
constexpr UINT_PTR kTimerRecord = 3;  // Gives up recording a hotkey after a while
constexpr float kAnimStep = 16.0f / 140.0f;  // ~140 ms toggle slide at 60 fps


// Segoe Fluent Icons (Windows 11) / Segoe MDL2 Assets (Windows 10) glyphs
constexpr wchar_t kIcoChevron = 0xE76C;
constexpr wchar_t kIcoChevronDown = 0xE70D;
constexpr wchar_t kIcoChevronUp = 0xE70E;
constexpr wchar_t kIcoHeartFill = 0xEB52;
constexpr wchar_t kIcoBug = 0xEBE8;
constexpr wchar_t kIcoSettings = 0xE713;   // Gear: Cài đặt
constexpr wchar_t kIcoRepair = 0xE90F;     // Wrench + screwdriver: Nâng cao
constexpr wchar_t kIcoBolt = 0xE945;       // Lightning bolt: Giới thiệu, J2TEAM
constexpr wchar_t kIcoStarFill = 0xE735;   // Unikorn

// GitHub mark (Octicons "mark-github", 16x16 viewBox, MIT License, github.com/primer/octicons)
const char* kGitHubMark =
    "M8 0c4.42 0 8 3.58 8 8a8.013 8.013 0 0 1-5.45 7.59c-.4.08-.55-.17-.55-.38 0-.27.01-1.13.01-2.2 "
    "0-.75-.25-1.23-.54-1.48 1.78-.2 3.65-.88 3.65-3.95 0-.88-.31-1.59-.82-2.15.08-.2.36-1.02-.08-2.12 "
    "0 0-.67-.22-2.2.82-.64-.18-1.32-.27-2-.27-.68 0-1.36.09-2 .27-1.53-1.03-2.2-.82-2.2-.82-.44 1.1-.16 "
    "1.92-.08 2.12-.51.56-.82 1.28-.82 2.15 0 3.06 1.86 3.75 3.64 3.95-.23.2-.44.55-.51 1.07-.46.21-1.61.55"
    "-2.33-.66-.15-.24-.6-.83-1.23-.82-.67.01-.27.38.01.53.34.19.73.9.82 1.13.16.45.68 1.31 2.69.94 0 .67"
    ".01 1.3.01 1.49 0 .21-.15.45-.55.38A7.995 7.995 0 0 1 0 8c0-4.42 3.58-8 8-8Z";

const wchar_t* kUrlSponsor = L"https://github.com/sponsors/khaphanspace";
const wchar_t* kUrlIssues = L"https://github.com/khaphanspace/gonhanh.org/issues";
const wchar_t* kUrlRepo = L"https://github.com/khaphanspace/gonhanh.org";
const wchar_t* kUrlReleases = L"https://github.com/khaphanspace/gonhanh.org/releases";
const wchar_t* kUrlAuthor = L"https://www.linkedin.com/in/khaphanspace";
const wchar_t* kUrlContributors = L"https://github.com/khaphanspace/gonhanh.org/blob/main/CONTRIBUTORS.md";
const wchar_t* kUrlUnikorn = L"https://unikorn.vn/p/gonhanh?ref=gonhanh";
const wchar_t* kUrlJ2Team = L"https://launch.j2team.dev/products/go-nhanh?ref=gonhanh";

// ---------------------------------------------------------------------------
// Page model: same pages, groups, order and wording as the macOS app (MainSettingsView.swift);
// Windows-only options (administrator, Start menu, PATH, uninstall...) live on "Nâng cao"
// ---------------------------------------------------------------------------
// CliPath: a toggle backed by the user's PATH instead of a Settings field
// ShowAdvanced: a toggle for the "Nâng cao" page (a window preference, not a Settings field)
// EscRestore: a toggle shown with its key (Esc)
enum class RowKind {
    Toggle, Method, Hotkey, EscRestore, Shortcuts, ShowAdvanced, CliPath, Elevated, PerAppList, PerAppDefault, Uninstall
};

struct RowDef {
    RowKind kind;
    const wchar_t* title;
    const wchar_t* subtitle;     // Static subtitle, may be nullptr
    bool Settings::* field;      // Toggle rows only
    bool inverted;               // Toggle shows !field
    bool telexOnly;              // Telex sub-option: drawn indented ("↳"), hidden with VNI
};

struct GroupDef {
    int page;
    int first;
    int count;
};

enum { kPageSettings = 0, kPageAdvanced = 1, kPageAbout = 2 };

const RowDef kRows[] = {
    // Cài đặt · Bộ gõ
    { RowKind::Toggle,     L"Bộ gõ tiếng Việt",          nullptr, &Settings::enabled, false, false },
    { RowKind::Method,     L"Kiểu gõ",                   nullptr, nullptr, false, false },
    { RowKind::Toggle,     L"Gõ W thành Ư",              nullptr, &Settings::skipWShortcut, true, true },
    { RowKind::Toggle,     L"Gõ [ ] thành Ơ Ư",          nullptr, &Settings::bracketShortcut, false, true },
    { RowKind::Toggle,     L"Tự khôi phục tiếng Anh",    nullptr, &Settings::autoRestore, false, true },
    // Cài đặt · Phím tắt
    { RowKind::Hotkey,     L"Bật/tắt bộ gõ",             nullptr, nullptr, false, false },
    { RowKind::EscRestore, L"Hoàn tác dấu vừa gõ",       L"Trả lại phím vừa gõ, vd. việt → vieetj", &Settings::escRestore, false, false },
    // Cài đặt · Quy tắc gõ
    { RowKind::Toggle,     L"Đặt dấu kiểu mới",          L"oà thay vì òa, uý thay vì úy", &Settings::modernTone, false, false },
    { RowKind::Toggle,     L"Cho phép phụ âm ngoại",     L"z, w, j, f làm phụ âm đầu", &Settings::allowForeignConsonants, false, false },
    { RowKind::Toggle,     L"Tự viết hoa đầu câu",       nullptr, &Settings::autoCapitalize, false, false },
    // Cài đặt · Mở rộng
    { RowKind::Shortcuts,  L"Bảng gõ tắt",               nullptr, nullptr, false, false },
    { RowKind::Toggle,     L"Nhớ trạng thái theo app",   L"Tự bật/tắt khi chuyển ứng dụng", &Settings::perApp, false, false },
    { RowKind::Toggle,     L"Âm thanh khi bật/tắt",      nullptr, &Settings::sound, false, false },
    // Cài đặt · Hệ thống
    { RowKind::Toggle,     L"Khởi động cùng hệ thống",   nullptr, &Settings::autoStart, false, false },
    { RowKind::ShowAdvanced, L"Hiển thị cài đặt nâng cao", nullptr, nullptr, false, false },
    // Nâng cao · Theo ứng dụng
    { RowKind::PerAppDefault, L"App chưa nhớ",           nullptr, nullptr, false, false },
    { RowKind::PerAppList, L"Ứng dụng đã nhớ",           nullptr, nullptr, false, false },
    // Nâng cao · Windows
    { RowKind::Elevated,   L"Chạy với quyền quản trị",   nullptr, nullptr, false, false },
    { RowKind::Toggle,     L"Hiện trong menu Start",     nullptr, &Settings::startMenu, false, false },
    { RowKind::CliPath,    L"Dòng lệnh gonhanh",         nullptr, nullptr, false, false },
    { RowKind::Toggle,     L"Tự kiểm tra bản mới",       L"Kết nối GitHub khi mở Cài đặt", &Settings::checkUpdates, false, false },
    // Nâng cao · Gỡ cài đặt
    { RowKind::Uninstall,  L"Gỡ Gõ Nhanh khỏi máy",      nullptr, nullptr, false, false },
};
constexpr int kRowCount = static_cast<int>(sizeof(kRows) / sizeof(kRows[0]));

const GroupDef kGroups[] = {
    { kPageSettings, 0, 5 },    // Bộ gõ
    { kPageSettings, 5, 2 },    // Phím tắt
    { kPageSettings, 7, 3 },    // Quy tắc gõ
    { kPageSettings, 10, 3 },   // Mở rộng
    { kPageSettings, 13, 2 },   // Hệ thống
    { kPageAdvanced, 15, 2 },   // Theo ứng dụng
    { kPageAdvanced, 17, 4 },   // Windows
    { kPageAdvanced, 21, 1 },   // Gỡ cài đặt
};

// "Hiển thị cài đặt nâng cao": lists the "Nâng cao" page. Kept in HKCU\Software\GoNhanh\ShowAdvanced
// (a window preference, not a typing setting, so not part of Settings)
bool g_showAdvanced = false;

void LoadShowAdvanced() {
    DWORD value = 0, size = sizeof(value);
    g_showAdvanced = RegGetValueW(HKEY_CURRENT_USER, L"Software\\GoNhanh", L"ShowAdvanced", RRF_RT_REG_DWORD,
                                  nullptr, &value, &size) == ERROR_SUCCESS && value != 0;
}

void SaveShowAdvanced() {
    DWORD value = g_showAdvanced ? 1 : 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\GoNhanh", L"ShowAdvanced", REG_DWORD, &value, sizeof(value));
}

// A row is laid out on its page unless it is a Telex sub-option while VNI is selected
bool RowVisible(int row) {
    return !kRows[row].telexOnly || Settings::Instance().method == 0;
}

// "Chạy với quyền quản trị": this process's rights don't change while it runs
bool ProcessElevated() {
    static const bool elevated = IsProcessElevated();
    return elevated;
}
bool g_elevating = false;     // UAC accepted, the elevated copy is taking over
std::wstring g_elevateError;  // UAC cancelled or refused
// WM_ELEVATE_RESULT error: UAC started the copy as another account. Customer bit (29) set, so
// never a Win32 error code.
constexpr DWORD kElevatedOtherAccount = 0x20000001;

std::wstring ElevatedSubtitle() {
    const bool on = Settings::Instance().runElevated;
    if (!g_elevateError.empty()) return g_elevateError;
    if (g_elevating) return L"Đang chuyển sang quyền quản trị…";
    if (on && ProcessElevated()) return L"Đang có quyền, gõ được trong app Admin";
    if (on) return L"Chưa có quyền: bấm để cấp lại";
    if (ProcessElevated()) return L"Còn quyền đến khi mở lại Gõ Nhanh";
    return L"Gõ được trong app chạy quyền Admin";
}
// Toggle hotkey row: recording a new combination (the hook swallows keys meanwhile), and the
// reason the last one was refused
bool g_hotkeyRecording = false;
std::wstring g_hotkeyError;
std::wstring g_hotkeyWarning;  // The current hotkey clashes with Windows or another app (hotkey::ConflictWarning)

// `gonhanh` on PATH: read from the registry when the window is shown or activated, not every frame
struct CliRow {
    CliPathState state = CliPathState::Missing;
    bool available = false;  // bin\ with the CLI exists next to GoNhanh.exe
    bool on = false;         // a Gõ Nhanh CLI folder is in the user's PATH
};
CliRow g_cliPath;

void ReadCliPathState() {
    g_cliPath.state = GetCliPathState();
    g_cliPath.available = g_cliPath.state != CliPathState::Missing;
    g_cliPath.on = g_cliPath.state == CliPathState::On || g_cliPath.state == CliPathState::OtherCopy;
}

bool RowIsToggle(const RowDef& row) {
    return row.kind == RowKind::Toggle || row.kind == RowKind::CliPath || row.kind == RowKind::Elevated ||
           row.kind == RowKind::EscRestore || row.kind == RowKind::ShowAdvanced;
}

bool RowHasSubtitle(const RowDef& row) {
    return row.subtitle != nullptr || row.kind == RowKind::Shortcuts || row.kind == RowKind::CliPath ||
           row.kind == RowKind::Elevated || row.kind == RowKind::Hotkey || row.kind == RowKind::PerAppList ||
           row.kind == RowKind::PerAppDefault || row.kind == RowKind::Uninstall;
}

bool RowClickable(const RowDef& row) {
    if (row.kind == RowKind::CliPath) return g_cliPath.available;
    if (row.kind == RowKind::Method) return false;  // Its Telex / VNI segments are
    return true;
}

bool ToggleValue(int row) {
    const RowDef& def = kRows[row];
    if (def.kind == RowKind::CliPath) return g_cliPath.on;
    if (def.kind == RowKind::Elevated) return Settings::Instance().runElevated;
    if (def.kind == RowKind::ShowAdvanced) return g_showAdvanced;
    bool value = Settings::Instance().*(def.field);
    return def.inverted ? !value : value;
}

}  // namespace

// ===========================================================================
// Window lifecycle
// ===========================================================================
SettingsWindow& SettingsWindow::Instance() {
    static SettingsWindow instance;
    return instance;
}

SettingsWindow::~SettingsWindow() {
    if (hwnd_) DestroyWindow(hwnd_);
}

int SettingsWindow::S(int logical) const {
    return MulDiv(logical, static_cast<int>(dpi_), 96);
}

void SettingsWindow::Show() {
    if (!hwnd_) Create();
    if (!hwnd_) return;

    scrollPos_ = 0;
    hover_ = {};
    if (page_ == kPageAdvanced && !g_showAdvanced) page_ = kPageSettings;
    ReadCliPathState();
    g_hotkeyWarning = hotkey::ConflictWarning(Settings::Instance().toggleHotkey);
    SyncToggleAnim(true);
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);

    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    visible_ = true;

    // Update check is opt-in: without it the app never touches the network
    if (Settings::Instance().checkUpdates) {
        StartUpdateCheck();
    }
}

void SettingsWindow::StartUpdateCheck() {
    // Runs in the background; poll so the sidebar badge refreshes when it completes
    UpdateChecker::Instance().CheckAsync();
    SetTimer(hwnd_, kTimerUpdate, 500, nullptr);
}

void SettingsWindow::Hide() {
    StopHotkeyRecording();
    if (hwnd_) {
        KillTimer(hwnd_, kTimerUpdate);
        KillTimer(hwnd_, kTimerAnim);
        ShowWindow(hwnd_, SW_HIDE);
        visible_ = false;
        if (!ShortcutsDialog::Instance().IsVisible() && !PerAppDialog::Instance().IsVisible()) {
            DestroyIfHidden();
        }
    }
}

void SettingsWindow::DestroyIfHidden() {
    // Destroying (not just hiding) also frees the per-window DWM, theme and text-input state:
    // after closing, the app is back to its idle footprint. Show() recreates the window.
    // The Shortcuts and per-app windows are owned by this one and go with it, so wait until
    // both are closed: closing one must not take the other (and its unsaved fields) with it.
    if (visible_ || ShortcutsDialog::Instance().IsVisible() || PerAppDialog::Instance().IsVisible()) return;
    // Waiting for the UAC answer: it is posted to this window (OnElevateResult destroys it after)
    if (g_elevating) return;
    if (hwnd_) {
        DestroyWindow(hwnd_);
    }
    ReleaseRenderResources();
}

void SettingsWindow::Create() {
    if (!InitRenderer()) return;
    HINSTANCE hInst = GetModuleHandle(nullptr);
    LoadShowAdvanced();
    if (page_ == kPageAdvanced && !g_showAdvanced) page_ = kPageSettings;

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"GoNhanhSettingsWindow";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;  // Fully custom painted
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_LOGO));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_LOGO));
    RegisterClassExW(&wc);

    // Size for the monitor under the cursor
    POINT cursor;
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(monitor, &mi);
    dpi_ = GetDpiForSystem();

    // Close button only: without WS_MINIMIZEBOX Windows also drops the (disabled) maximize button
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    const DWORD exStyle = WS_EX_APPWINDOW;
    // A fixed height like the macOS window (pages scroll), but never taller than the screen
    const RECT& work = mi.rcWork;
    auto clientHeight = [&] {
        RECT frame = { 0, 0, 0, 0 };
        AdjustWindowRectExForDpi(&frame, style, FALSE, exStyle, dpi_);
        int available = (work.bottom - work.top) - (frame.bottom - frame.top) - S(24);
        // The minimum only while it fits: a small screen at high scaling (1280×720 at 150%) has
        // less room, and a window taller than the work area puts its title bar or pages off-screen
        return (std::min)(available, (std::max)(S(kMinClientH), (std::min)(S(kClientH), available)));
    };
    RECT rc = { 0, 0, S(kClientW), clientHeight() };
    AdjustWindowRectExForDpi(&rc, style, FALSE, exStyle, dpi_);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    int x = work.left + (work.right - work.left - width) / 2;
    int y = work.top + (work.bottom - work.top - height) / 2;

    hwnd_ = CreateWindowExW(exStyle, L"GoNhanhSettingsWindow", L"Gõ Nhanh - Cài đặt", style,
                            x, y, width, height, nullptr, nullptr, hInst, this);
    if (!hwnd_) return;

    // The window may land on a monitor with a different DPI than the system DPI
    UINT actualDpi = GetDpiForWindow(hwnd_);
    if (actualDpi != dpi_) {
        dpi_ = actualDpi;
        rc = { 0, 0, S(kClientW), clientHeight() };
        AdjustWindowRectExForDpi(&rc, style, FALSE, exStyle, dpi_);
        SetWindowPos(hwnd_, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    toggleAnim_.assign(kRowCount, 0.0f);
    RegisterThemeWindow(hwnd_);  // Follow accent / light-dark changes live
    ApplyWindowTheme();
    Layout();
}

// Sidebar page switch: the new page starts at its top
void SettingsWindow::SetPage(int page) {
    if (page == kPageAdvanced && !g_showAdvanced) page = kPageSettings;
    if (page == page_) return;
    StopHotkeyRecording();
    page_ = page;
    scrollPos_ = 0;
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::ApplyWindowTheme() {
    // Mica behind title bar + client (Windows 11 22H2+), clean title bar
    mica_ = ConfigureWindowFrame(hwnd_, true);
}

// ===========================================================================
// Layout
// ===========================================================================
void SettingsWindow::Layout() {
    if (!hwnd_) return;
    int left = S(kSidebarW) + S(kPagePadX);
    int right = ClientWidth(hwnd_) - S(kPagePadX);

    rowRects_.assign(kRowCount, RECT{});
    segmentRects_[0] = segmentRects_[1] = RECT{};

    // No page title or group headings: groups are just cards separated by a gap (like macOS).
    // Rows of other pages (and hidden Telex options) keep empty rects: not painted, not hit.
    int y = S(kPagePadTop);
    bool any = false;
    for (const auto& group : kGroups) {
        if (group.page != page_) continue;
        bool groupHasRows = false;
        for (int i = group.first; i < group.first + group.count; i++) {
            if (!RowVisible(i)) continue;
            int h = RowHasSubtitle(kRows[i]) ? S(kRowSubH) : S(kRowH);
            rowRects_[i] = { left, y, right, y + h };
            y += h;
            groupHasRows = true;
        }
        if (groupHasRows) {
            y += S(kGroupGap);
            any = true;
        }
    }
    contentHeight_ = any ? y - S(kGroupGap) + S(kPagePadBottom) : 0;  // About: no scrolling

    // Telex | VNI segmented control, right-aligned in the "Kiểu gõ" row
    for (int i = 0; i < kRowCount; i++) {
        if (kRows[i].kind != RowKind::Method || IsRectEmpty(&rowRects_[i])) continue;
        const RECT& row = rowRects_[i];
        int segW = S(72);
        int segH = S(28);
        int segRight = row.right - S(kRowPadX) - S(3);
        int segTop = row.top + (row.bottom - row.top - segH) / 2;
        segmentRects_[0] = { segRight - segW * 2, segTop, segRight - segW, segTop + segH };
        segmentRects_[1] = { segRight - segW, segTop, segRight, segTop + segH };
    }

    ScrollTo(scrollPos_);  // Re-clamp
}

void SettingsWindow::ScrollTo(int pos) {
    if (!hwnd_) return;
    int maxScroll = (std::max)(0, contentHeight_ - ClientHeight(hwnd_));
    pos = std::clamp(pos, 0, maxScroll);
    if (pos != scrollPos_) {
        scrollPos_ = pos;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

bool SettingsWindow::ScrollbarGeometry(RECT& track, RECT& thumb) const {
    int viewH = ClientHeight(hwnd_);
    if (contentHeight_ <= viewH) return false;

    int clientW = ClientWidth(hwnd_);
    track = { clientW - S(kScrollHitW), S(4), clientW, viewH - S(4) };
    int trackH = track.bottom - track.top;
    int thumbH = (std::max)(S(40), MulDiv(trackH, viewH, contentHeight_));
    int maxScroll = contentHeight_ - viewH;
    int thumbTop = track.top + MulDiv(trackH - thumbH, scrollPos_, maxScroll);
    thumb = { track.left, thumbTop, track.right, thumbTop + thumbH };
    return true;
}

bool SettingsWindow::SyncToggleAnim(bool snap) {
    bool moving = false;
    for (int i = 0; i < kRowCount; i++) {
        if (!RowIsToggle(kRows[i])) continue;
        float target = ToggleValue(i) ? 1.0f : 0.0f;
        float& p = toggleAnim_[i];
        if (snap) {
            p = target;
        } else if (p < target) {
            p = (std::min)(target, p + kAnimStep);
        } else if (p > target) {
            p = (std::max)(target, p - kAnimStep);
        }
        if (p != target) moving = true;
    }

    // Telex/VNI selector pill
    float methodTarget = Settings::Instance().method == 1 ? 1.0f : 0.0f;
    if (snap) {
        methodAnim_ = methodTarget;
    } else if (methodAnim_ < methodTarget) {
        methodAnim_ = (std::min)(methodTarget, methodAnim_ + kAnimStep);
    } else if (methodAnim_ > methodTarget) {
        methodAnim_ = (std::max)(methodTarget, methodAnim_ - kAnimStep);
    }
    if (methodAnim_ != methodTarget) moving = true;
    return moving;
}

// ===========================================================================
// Painting
// ===========================================================================
void SettingsWindow::Paint(HDC hdc) {
    // Transparent clear lets Mica show through; solid base when Mica is unavailable
    RenderBuffered(hwnd_, hdc, mica_ ? 0 : Pal().base, [this] {
        PaintSidebar();
        if (page_ == kPageAbout) {
            PaintAbout();
        } else {
            PaintSettings();
        }
    });
}

void SettingsWindow::PaintSidebar() {
    const Palette& pal = Pal();
    int sidebarW = S(kSidebarW);

    // Like macOS: logo, name, version + update status at the top; the pages at the bottom
    int centerX = sidebarW / 2;
    int logo = S(80);
    int y = S(kPagePadTop + 12);
    DrawLogo({ centerX - logo / 2, y, centerX - logo / 2 + logo, y + logo });
    y += logo + S(14);

    DrawStr(L"Gõ Nhanh", { 0, y, sidebarW, y + S(30) },
            Font(Face::Display, S(22), DWRITE_FONT_WEIGHT_BOLD), pal.text, kCenter);
    y += S(30) + S(8);

    std::wstring version = L"v";
    version += GetAppVersion();
    IDWriteTextFormat* smallFont = Font(Face::Text, S(12));
    int lineH = S(18);

    UpdateStatus status = UpdateChecker::Instance().GetStatus();
    // An update being installed replaces the "new version" badge with its progress
    auto& installer = UpdateInstaller::Instance();
    const UpdateInstaller::State install = installer.GetState();
    std::wstring installText;
    if (install == UpdateInstaller::State::Downloading) {
        installText = L"Đang tải " + std::to_wstring(installer.Progress()) + L"%";
    } else if (install == UpdateInstaller::State::Installing || install == UpdateInstaller::State::Done) {
        installText = L"Đang cài…";
    } else if (install == UpdateInstaller::State::Failed) {
        installText = L"Cập nhật lỗi";
    }
    bool upToDate = status == UpdateStatus::UpToDate && installText.empty();
    bool available = status == UpdateStatus::Available;
    // Clickable: install the new version, or explain a failed install
    bool badgeLink = available && (install == UpdateInstaller::State::Idle || install == UpdateInstaller::State::Failed);
    const wchar_t* badge = !installText.empty() ? installText.c_str()
                           : available          ? L"Có bản mới"
                           : upToDate           ? L"Mới nhất"
                                                : nullptr;

    // Measure the whole line so it can be centered
    int versionW = MeasureStr(version.c_str(), smallFont);
    int checkW = upToDate ? S(12) : 0;
    int badgeW = badge ? MeasureStr(badge, smallFont) : 0;
    int gap = S(6);
    int totalW = versionW + (badge ? gap + (checkW ? checkW + S(4) : 0) + badgeW : 0);
    int x = centerX - totalW / 2;

    DrawStr(version.c_str(), { x, y, x + versionW, y + lineH }, smallFont, pal.textTertiary);
    x += versionW + gap;

    updateBadgeRect_ = {};
    if (upToDate) {
        // Green filled check circle
        DrawGlyph(0xEC61, { x, y, x + checkW, y + lineH }, Font(Face::Icon, S(12)), pal.success);
        x += checkW + S(4);
    }
    if (badge) {
        RECT badgeRect = { x, y, x + badgeW, y + lineH };
        ARGB badgeColor = install == UpdateInstaller::State::Failed ? pal.danger
                          : !installText.empty()                     ? pal.textSecondary
                          : available                                ? pal.accent
                                                                     : pal.textTertiary;
        DrawStr(badge, badgeRect, smallFont, badgeColor);
        if (badgeLink) {
            updateBadgeRect_ = badgeRect;
            if (hover_.kind == Hit::UpdateBadge) {
                FillRectF({ badgeRect.left, badgeRect.bottom - S(2), badgeRect.right, badgeRect.bottom - S(1) },
                          pal.accent);
            }
        }
    }

    // Pages, from the bottom: Cài đặt, Nâng cao (while shown), Giới thiệu
    struct NavItem { int page; wchar_t glyph; const wchar_t* label; };
    const NavItem items[] = {
        { kPageSettings, kIcoSettings, L"Cài đặt" },
        { kPageAdvanced, kIcoRepair, L"Nâng cao" },
        { kPageAbout, kIcoBolt, L"Giới thiệu" },
    };
    const int itemH = S(40);
    const int itemGap = S(4);
    const int padX = S(16);
    int shown = 0;
    for (const auto& item : items) shown += (item.page != kPageAdvanced || g_showAdvanced) ? 1 : 0;
    int itemY = ClientHeight(hwnd_) - S(20) - shown * itemH - (shown - 1) * itemGap;
    IDWriteTextFormat* navFont = Font(Face::Text, S(14));
    IDWriteTextFormat* navIconFont = Font(Face::Icon, S(16));
    for (const auto& item : items) {
        navRects_[item.page] = {};
        if (item.page == kPageAdvanced && !g_showAdvanced) continue;
        RECT r = { padX, itemY, sidebarW - padX, itemY + itemH };
        navRects_[item.page] = r;
        bool selected = page_ == item.page;
        bool hovered = hover_.kind == Hit::Nav && hover_.index == item.page;
        bool pressed = hovered && pressed_ == hover_;
        ARGB fill = pressed ? pal.navPressed : selected ? pal.navSelected : hovered ? pal.navHover : 0;
        if (fill) FillRound(r, static_cast<float>(S(6)), fill);
        if (selected) {
            // Windows 11 navigation: a short accent pill on the selected page
            int pillH = S(16);
            RECT pill = { r.left, (r.top + r.bottom - pillH) / 2, r.left + S(3), (r.top + r.bottom + pillH) / 2 };
            FillRound(pill, S(3) / 2.0f, pal.accent);
        }
        DrawGlyph(item.glyph, { r.left + S(14), r.top, r.left + S(34), r.bottom }, navIconFont,
                  selected ? pal.text : pal.textSecondary);
        DrawStr(item.label, { r.left + S(46), r.top, r.right - S(8), r.bottom }, navFont,
                selected ? pal.text : pal.textSecondary);
        itemY += itemH + itemGap;
    }
}

// Giới thiệu, like the macOS About page: logo, name, tagline, version; Ủng hộ / Báo lỗi / GitHub
// tiles; Unikorn / J2TEAM badges; credits at the bottom
void SettingsWindow::PaintAbout() {
    const Palette& pal = Pal();
    float scale = dpi_ / 96.0f;
    int left = S(kSidebarW);
    int right = ClientWidth(hwnd_);
    int centerX = (left + right) / 2;
    int viewH = ClientHeight(hwnd_);

    // The block above the credits, centered vertically
    const int logo = S(80);
    const int tileW = S(92), tileH = S(70), tileGap = S(12);
    const int badgeH = S(32);
    int blockH = logo + S(14) + S(30) + S(8) + S(20) + S(6) + S(18) + S(28) + tileH + S(20) + badgeH;
    int y = (std::max)(S(16), (viewH - S(40) - blockH) / 2);

    DrawLogo({ centerX - logo / 2, y, centerX + logo / 2, y + logo });
    y += logo + S(14);
    DrawStr(L"Gõ Nhanh", { left, y, right, y + S(30) }, Font(Face::Display, S(22), DWRITE_FONT_WEIGHT_BOLD),
            pal.text, kCenter);
    y += S(30) + S(8);
    DrawStr(L"Bộ gõ tiếng Việt nhanh và nhẹ", { left, y, right, y + S(20) }, Font(Face::Text, S(14)),
            pal.textSecondary, kCenter);
    y += S(20) + S(6);
    std::wstring version = L"Phiên bản v";
    version += GetAppVersion();
    DrawStr(version.c_str(), { left, y, right, y + S(18) }, Font(Face::Text, S(12)), pal.textTertiary, kCenter);
    y += S(18) + S(28);

    // Ủng hộ, Báo lỗi, GitHub
    struct LinkTile { wchar_t glyph; const char* svg; const wchar_t* label; ARGB iconColor; };
    const LinkTile tiles[] = {
        { kIcoHeartFill, nullptr, L"Ủng hộ", pal.heart },
        { kIcoBug, nullptr, L"Báo lỗi", pal.text },
        { 0, kGitHubMark, L"GitHub", pal.text },
    };
    int tileX = centerX - (tileW * 3 + tileGap * 2) / 2;
    for (int i = 0; i < 3; i++) {
        RECT tile = { tileX, y, tileX + tileW, y + tileH };
        linkRects_[i] = tile;
        bool hovered = hover_.kind == Hit::Link && hover_.index == i;
        bool pressed = hovered && pressed_ == hover_;
        FillRound(tile, static_cast<float>(S(8)), pressed ? pal.cardPressed : hovered ? pal.cardHover : pal.card,
                  pal.cardStroke);
        RECT icon = { tile.left, tile.top + S(12), tile.right, tile.top + S(36) };
        if (tiles[i].svg) {
            RECT mark = { (tile.left + tile.right) / 2 - S(11), icon.top + S(1), (tile.left + tile.right) / 2 + S(11),
                          icon.top + S(23) };
            FillSvgPath(tiles[i].svg, 16.0f, mark, tiles[i].iconColor);
        } else {
            DrawGlyph(tiles[i].glyph, icon, Font(Face::Icon, S(22)), tiles[i].iconColor);
        }
        DrawStr(tiles[i].label, { tile.left, tile.top + S(40), tile.right, tile.bottom - S(8) },
                Font(Face::Text, S(13)), pal.text, kCenter);
        tileX += tileW + tileGap;
    }
    y += tileH + S(20);

    // Launch platform badges: icon, name, upvote mark
    struct BadgeDef { wchar_t glyph; const wchar_t* label; };
    const BadgeDef badges[] = { { kIcoStarFill, L"Unikorn" }, { kIcoBolt, L"J2TEAM" } };
    IDWriteTextFormat* badgeFont = Font(Face::Text, S(13), DWRITE_FONT_WEIGHT_SEMI_BOLD);
    IDWriteTextFormat* caretFont = Font(Face::Text, S(9));
    const int badgeGap = S(10);
    int badgeW[2];
    int badgesW = badgeGap;
    for (int i = 0; i < 2; i++) {
        badgeW[i] = S(12) + S(16) + S(8) + MeasureStr(badges[i].label, badgeFont) + S(8) + S(8) + S(12);
        badgesW += badgeW[i];
    }
    int badgeX = centerX - badgesW / 2;
    for (int i = 0; i < 2; i++) {
        RECT badge = { badgeX, y, badgeX + badgeW[i], y + badgeH };
        badgeRects_[i] = badge;
        bool hovered = hover_.kind == Hit::Badge && hover_.index == i;
        bool pressed = hovered && pressed_ == hover_;
        FillRound(badge, static_cast<float>(S(6)), pressed ? pal.cardPressed : hovered ? pal.cardHover : pal.card,
                  pal.cardStroke);
        int x = badge.left + S(12);
        DrawGlyph(badges[i].glyph, { x, badge.top, x + S(16), badge.bottom }, Font(Face::Icon, S(14)),
                  pal.textSecondary);
        x += S(16) + S(8);
        int lw = MeasureStr(badges[i].label, badgeFont);
        DrawStr(badges[i].label, { x, badge.top, x + lw, badge.bottom }, badgeFont, pal.textSecondary);
        x += lw + S(8);
        DrawStr(L"▲", { x, badge.top, x + S(8), badge.bottom }, caretFont, pal.textTertiary);
        badgeX += badgeW[i] + badgeGap;
    }

    // Credits: "Phát triển bởi [Kha Phan] và [Cộng đồng] với tất cả ♥"
    IDWriteTextFormat* creditFont = Font(Face::Text, S(13));
    struct Seg { const wchar_t* text; Hit link; };
    const Seg credits[] = {
        { L"Phát triển bởi ", Hit::None }, { L"Kha Phan", Hit::AuthorLink }, { L" và ", Hit::None },
        { L"Cộng đồng", Hit::CommunityLink }, { L" với tất cả ", Hit::None },
    };
    const int creditH = S(20);
    const int heartW = S(16);
    int creditY = viewH - S(24) - creditH;
    int total = heartW;
    for (const auto& seg : credits) total += MeasureStr(seg.text, creditFont);
    int x = centerX - total / 2;
    for (const auto& seg : credits) {
        int w = MeasureStr(seg.text, creditFont);
        RECT r = { x, creditY, x + w, creditY + creditH };
        bool isLink = seg.link != Hit::None;
        DrawStr(seg.text, r, creditFont, isLink ? pal.accent : pal.textTertiary);
        if (isLink) {
            (seg.link == Hit::AuthorLink ? authorLinkRect_ : communityLinkRect_) = r;
            if (hover_.kind == seg.link) FillRectF({ r.left, r.bottom - S(2), r.right, r.bottom - S(1) }, pal.accent);
        }
        x += w;
    }
    DrawGlyph(kIcoHeartFill, { x, creditY, x + heartW, creditY + creditH }, Font(Face::Icon, S(13)), pal.heart);

    if (showFocus_ && GetFocus() == hwnd_ && focus_.kind != Hit::None) {
        RECT r = TargetRect(focus_);
        if (!IsRectEmpty(&r)) DrawFocusRing(r, static_cast<float>(S(6)), scale);
    }
}

// A row's second line (also its help text for screen readers); `warn`: show it as a warning
// "App chưa nhớ" choices (Settings::perAppDefault)
static std::wstring PerAppDefaultLabel(int value) {
    switch (value) {
        case 1: return L"Tiếng Việt";
        case 2: return L"Tiếng Anh";
        default: return L"Theo trạng thái hiện tại";
    }
}

static std::wstring RowSubtitle(const RowDef& def, bool* warn) {
    *warn = false;
    switch (def.kind) {
        case RowKind::Shortcuts: {
            auto [enabled, total] = Settings::Instance().GetShortcutsCount();
            return std::to_wstring(enabled) + L"/" + std::to_wstring(total) + L" đang bật";
        }
        case RowKind::CliPath:
            switch (g_cliPath.state) {
                case CliPathState::Missing: return L"Không thấy bin\\gonhanh.exe cạnh app";
                case CliPathState::Off: return L"Dùng gonhanh vi, gonhanh en trong terminal";
                case CliPathState::On: return L"Đã thêm vào PATH, mở terminal mới";
                case CliPathState::OtherCopy: return L"PATH đang trỏ tới bản Gõ Nhanh khác";
            }
            return {};
        case RowKind::PerAppList: {
            size_t n = PerAppMode::Instance().Count();
            return n == 0 ? L"Chưa có: bật/tắt trong một app để nó nhớ"
                          : std::to_wstring(n) + L" ứng dụng · bấm để xem, đổi hoặc quên";
        }
        case RowKind::Elevated: return ElevatedSubtitle();
        case RowKind::Hotkey:
            *warn = !g_hotkeyRecording && (!g_hotkeyError.empty() || !g_hotkeyWarning.empty());
            return g_hotkeyRecording         ? L"Esc để hủy · Backspace về Ctrl+Space"
                   : !g_hotkeyError.empty()   ? g_hotkeyError
                   : !g_hotkeyWarning.empty() ? L"⚠ " + g_hotkeyWarning
                                              : L"Nhấn để thay đổi";
        case RowKind::PerAppDefault: return L"Khi chuyển sang app chưa bật/tắt lần nào";
        case RowKind::Uninstall: return L"Gỡ khởi động, PATH, lối tắt rồi xóa tệp của Gõ Nhanh";
        default: return def.subtitle ? def.subtitle : L"";
    }
}

void SettingsWindow::PaintSettings() {
    const Palette& pal = Pal();
    float scale = dpi_ / 96.0f;
    int left = S(kSidebarW) + S(kPagePadX);
    int right = ClientWidth(hwnd_) - S(kPagePadX);
    int viewH = ClientHeight(hwnd_);
    int off = -scrollPos_;

    IDWriteTextFormat* titleFont = Font(Face::Text, S(14));
    IDWriteTextFormat* subFont = Font(Face::Text, S(12));
    IDWriteTextFormat* smallIconFont = Font(Face::Icon, S(12));

    for (size_t gi = 0; gi < std::size(kGroups); gi++) {
        const GroupDef& group = kGroups[gi];
        if (group.page != page_) continue;
        int first = -1, last = -1;
        for (int i = group.first; i < group.first + group.count; i++) {
            if (IsRectEmpty(&rowRects_[i])) continue;
            if (first < 0) first = i;
            last = i;
        }
        if (first < 0) continue;
        RECT card = { left, rowRects_[first].top + off, right, rowRects_[last].bottom + off };
        if (card.bottom < 0 || card.top > viewH) continue;

        // Each row is filled separately (hovered rows use the hover fill) inside the card's
        // rounded shape, then the card stroke is drawn on top.
        float radius = static_cast<float>(S(kCardRadius));
        PushClipRound(card, radius);

        for (int i = first; i <= last; i++) {
            const RowDef& def = kRows[i];
            if (IsRectEmpty(&rowRects_[i])) continue;
            RECT row = rowRects_[i];
            OffsetRect(&row, 0, off);

            bool rowHovered = hover_.kind == Hit::Row && hover_.index == i;
            bool rowPressed = rowHovered && pressed_ == hover_;
            ARGB fill = pal.card;
            if (rowHovered && RowClickable(def)) fill = rowPressed ? pal.cardPressed : pal.cardHover;
            FillRectF(row, fill);

            // Divider between rows, inset to the text column
            if (i != first) {
                FillRectF({ row.left + S(kRowPadX), row.top, row.right - S(kRowPadX), row.top + 1 }, pal.divider);
            }

            // Title + optional subtitle; Telex sub-options are indented under "Kiểu gõ" with "↳"
            int textLeft = row.left + S(kRowPadX);
            if (def.telexOnly) {
                DrawStr(L"↳", { textLeft, row.top, textLeft + S(18), row.bottom }, titleFont, pal.textTertiary);
                textLeft += S(24);
            }
            // Room for the right-hand control; rows that end in a chevron only need a little
            bool chevronOnly = def.kind == RowKind::Shortcuts || def.kind == RowKind::PerAppList ||
                               def.kind == RowKind::Uninstall;
            int textRight = row.right - S(chevronOnly ? 48 : 200);
            ARGB titleColor = def.kind == RowKind::Uninstall ? pal.danger : pal.text;
            bool subtitleWarn = false;  // Shown in the warning color
            std::wstring subtitle = RowSubtitle(def, &subtitleWarn);
            int midY = (row.top + row.bottom) / 2;
            if (subtitle.empty()) {
                DrawStr(def.title, { textLeft, row.top, textRight, row.bottom }, titleFont, titleColor);
            } else {
                DrawStr(def.title, { textLeft, midY - S(21), textRight, midY + S(1) }, titleFont, titleColor,
                        kLeft, kBottom);
                DrawStr(subtitle.c_str(), { textLeft, midY + S(1), textRight, midY + S(20) }, subFont,
                        subtitleWarn ? pal.danger : pal.textSecondary, kLeft, kTop);
            }

            // Right-hand control
            int controlRight = row.right - S(kRowPadX);
            switch (def.kind) {
                case RowKind::Toggle:
                case RowKind::CliPath:
                case RowKind::Elevated:
                case RowKind::ShowAdvanced:
                    if (RowClickable(def)) {
                        DrawToggle(controlRight - S(40), midY - S(10), scale, toggleAnim_[i], rowHovered, rowPressed);
                    }
                    break;
                case RowKind::EscRestore: {
                    // The key (fixed: Esc) as a keycap left of the switch, like macOS
                    DrawToggle(controlRight - S(40), midY - S(10), scale, toggleAnim_[i], rowHovered, rowPressed);
                    IDWriteTextFormat* keyFont = Font(Face::Text, S(12), DWRITE_FONT_WEIGHT_SEMI_BOLD);
                    int kw = MeasureStr(L"Esc", keyFont) + S(20);
                    int kr = controlRight - S(40) - S(12);
                    RECT cap = { kr - kw, midY - S(13), kr, midY + S(13) };
                    FillRound(cap, static_cast<float>(S(4)), pal.controlFill, pal.controlStroke);
                    DrawStr(L"Esc", cap, keyFont, Settings::Instance().escRestore ? pal.textSecondary : pal.textTertiary,
                            kCenter);
                    break;
                }
                case RowKind::Method: {
                    RECT segs[2] = { segmentRects_[0], segmentRects_[1] };
                    OffsetRect(&segs[0], 0, off);
                    OffsetRect(&segs[1], 0, off);
                    RECT container = { segs[0].left - S(3), segs[0].top - S(3), segs[1].right + S(3), segs[1].bottom + S(3) };
                    FillRound(container, static_cast<float>(S(6)), pal.toggleOffFill, pal.controlStroke);

                    // Selection pill: inset inside its segment and slides between them
                    float t = methodAnim_ * methodAnim_ * (3.0f - 2.0f * methodAnim_);  // Smoothstep
                    float insetX = static_cast<float>(S(4));
                    float insetY = static_cast<float>(S(2));
                    float pillL = segs[0].left + (segs[1].left - segs[0].left) * t + insetX;
                    float pillW = static_cast<float>(segs[0].right - segs[0].left) - insetX * 2.0f;
                    if (hover_.kind == Hit::Segment && hover_.index != Settings::Instance().method) {
                        RECT h = segs[hover_.index];
                        InflateRect(&h, -S(4), -S(2));
                        FillRound(h, static_cast<float>(S(4)), pal.controlFillHover);
                    }
                    RectF pill = { pillL, segs[0].top + insetY, pillL + pillW, segs[0].bottom - insetY };
                    FillRound(pill, static_cast<float>(S(4)), pal.controlSelected, pal.controlStroke);

                    const wchar_t* labels[] = { L"Telex", L"VNI" };
                    int method = Settings::Instance().method;
                    for (int s = 0; s < 2; s++) {
                        bool selected = method == s;
                        float closeness = s == 0 ? 1.0f - t : t;  // 1 when the pill sits on this segment
                        DrawStr(labels[s], segs[s],
                                Font(Face::Text, S(13), selected ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL),
                                Lerp(pal.textSecondary, pal.text, closeness), kCenter);
                    }
                    break;
                }
                case RowKind::Hotkey: {
                    IDWriteTextFormat* keyFont = Font(Face::Text, S(12), DWRITE_FONT_WEIGHT_SEMI_BOLD);
                    if (g_hotkeyRecording) {
                        const wchar_t* prompt = L"Nhấn tổ hợp phím…";
                        int pw = MeasureStr(prompt, keyFont) + S(24);
                        RECT box = { controlRight - pw, midY - S(13), controlRight, midY + S(13) };
                        FillRound(box, static_cast<float>(S(4)), pal.controlFill, pal.accent);
                        DrawStr(prompt, box, keyFont, pal.text, kCenter);
                        break;
                    }
                    std::vector<std::wstring> keys = hotkey::Parts(Settings::Instance().toggleHotkey);
                    int kx = controlRight;
                    for (auto it = keys.rbegin(); it != keys.rend(); ++it) {  // Laid out right-to-left
                        int kw = MeasureStr(it->c_str(), keyFont) + S(20);
                        RECT cap = { kx - kw, midY - S(13), kx, midY + S(13) };
                        FillRound(cap, static_cast<float>(S(4)), pal.controlFill, pal.controlStroke);
                        DrawStr(it->c_str(), cap, keyFont, pal.textSecondary, kCenter);
                        kx -= kw + S(6);
                    }
                    break;
                }
                case RowKind::PerAppDefault: {
                    // The current choice, then a chevron: a menu opens below
                    std::wstring value = PerAppDefaultLabel(Settings::Instance().perAppDefault);
                    IDWriteTextFormat* valueFont = Font(Face::Text, S(13));
                    int vw = MeasureStr(value.c_str(), valueFont);
                    DrawStr(value.c_str(), { controlRight - S(24) - vw, row.top, controlRight - S(24), row.bottom },
                            valueFont, pal.textSecondary);
                    DrawGlyph(kIcoChevronDown, { controlRight - S(16), row.top, controlRight, row.bottom }, smallIconFont,
                              pal.textSecondary);
                    break;
                }
                case RowKind::Uninstall:
                case RowKind::PerAppList:
                case RowKind::Shortcuts:
                    DrawGlyph(kIcoChevron, { controlRight - S(16), row.top, controlRight, row.bottom },
                              smallIconFont, pal.textSecondary);
                    break;
                default:
                    break;
            }
        }

        PopClip();
        // Card outline on top of the row fills
        FillRound(card, radius, 0, pal.cardStroke);
    }

    // Keyboard focus ring (only after keyboard use, like Windows), over everything else
    if (showFocus_ && GetFocus() == hwnd_ && focus_.kind != Hit::None) {
        RECT r = TargetRect(focus_);
        if (!IsRectEmpty(&r)) DrawFocusRing(r, static_cast<float>(S(4)), scale);
    }

    // Overlay scrollbar (thin, widens on hover / drag)
    RECT track, thumb;
    if (ScrollbarGeometry(track, thumb)) {
        bool active = draggingThumb_ || hover_.kind == Hit::Scrollbar;
        int w = active ? S(6) : S(3);
        RECT bar = { track.right - S(4) - w, thumb.top, track.right - S(4), thumb.bottom };
        FillRound(bar, w / 2.0f, active ? pal.textSecondary : pal.textTertiary);
    }
}

// ===========================================================================
// Interaction
// ===========================================================================
SettingsWindow::HitResult SettingsWindow::HitTest(POINT pt) const {
    HitResult r;

    // Sidebar: update badge, pages
    if (pt.x < S(kSidebarW)) {
        if (PtInRect(&updateBadgeRect_, pt)) return { Hit::UpdateBadge, 0 };
        for (int i = 0; i < 3; i++) {
            if (PtInRect(&navRects_[i], pt)) return { Hit::Nav, i };
        }
        return r;
    }

    // Giới thiệu: tiles, badges, credits (no rows, no scrolling)
    if (page_ == kPageAbout) {
        for (int i = 0; i < 3; i++) {
            if (PtInRect(&linkRects_[i], pt)) return { Hit::Link, i };
        }
        for (int i = 0; i < 2; i++) {
            if (PtInRect(&badgeRects_[i], pt)) return { Hit::Badge, i };
        }
        if (PtInRect(&authorLinkRect_, pt)) return { Hit::AuthorLink, 0 };
        if (PtInRect(&communityLinkRect_, pt)) return { Hit::CommunityLink, 0 };
        return r;
    }

    RECT track, thumb;
    if (ScrollbarGeometry(track, thumb) && pt.x >= track.left) return { Hit::Scrollbar, 0 };

    POINT content = { pt.x, pt.y + scrollPos_ };
    for (int s = 0; s < 2; s++) {
        RECT seg = segmentRects_[s];
        InflateRect(&seg, S(2), S(3));
        if (PtInRect(&seg, content)) return { Hit::Segment, s };
    }
    for (int i = 0; i < kRowCount; i++) {
        if (PtInRect(&rowRects_[i], content)) {
            if (RowClickable(kRows[i])) return { Hit::Row, i };
            return r;
        }
    }
    return r;
}

void SettingsWindow::Activate(const HitResult& hit) {
    switch (hit.kind) {
        case Hit::Segment: SetMethod(hit.index); break;
        case Hit::Nav: SetPage(hit.index); break;
        case Hit::Row:
            if (kRows[hit.index].kind == RowKind::Toggle || kRows[hit.index].kind == RowKind::EscRestore) {
                ToggleRow(hit.index);
            } else if (kRows[hit.index].kind == RowKind::ShowAdvanced) {
                // Lists or removes "Nâng cao" in the sidebar (this row is on "Cài đặt")
                g_showAdvanced = !g_showAdvanced;
                SaveShowAdvanced();
                Refresh();
            } else if (kRows[hit.index].kind == RowKind::CliPath) {
                // Pointing at another copy counts as on: the click removes it; the next one adds this copy
                SetCliOnPath(!g_cliPath.on);
                ReadCliPathState();  // Shows the real result, also if the registry write failed
                Refresh();
            } else if (kRows[hit.index].kind == RowKind::Shortcuts) {
                ShortcutsDialog::Instance().Show(hwnd_);
            } else if (kRows[hit.index].kind == RowKind::PerAppList) {
                PerAppDialog::Instance().Show(hwnd_);
            } else if (kRows[hit.index].kind == RowKind::PerAppDefault) {
                ChoosePerAppDefault(hit.index);
            } else if (kRows[hit.index].kind == RowKind::Uninstall) {
                ConfirmUninstall();
            } else if (kRows[hit.index].kind == RowKind::Elevated) {
                // On but without rights (e.g. the task lost its run level): a click asks UAC again
                // instead of turning it off
                const bool on = Settings::Instance().runElevated;
                if (!g_elevating) SetRunElevated(on && !ProcessElevated() ? true : !on);
            } else if (kRows[hit.index].kind == RowKind::Hotkey) {
                if (g_hotkeyRecording) {
                    StopHotkeyRecording();
                } else {
                    g_hotkeyRecording = true;
                    g_hotkeyError.clear();
                    KeyboardHook::Instance().StartRecording(hwnd_);
                    SetTimer(hwnd_, kTimerRecord, 15000, nullptr);
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            break;
        case Hit::Link: {
            const wchar_t* urls[] = { kUrlSponsor, kUrlIssues, kUrlRepo };
            ShellExecuteW(nullptr, L"open", urls[hit.index], nullptr, nullptr, SW_SHOW);
            break;
        }
        case Hit::Badge:
            ShellExecuteW(nullptr, L"open", hit.index == 0 ? kUrlUnikorn : kUrlJ2Team, nullptr, nullptr, SW_SHOW);
            break;
        case Hit::AuthorLink: ShellExecuteW(nullptr, L"open", kUrlAuthor, nullptr, nullptr, SW_SHOW); break;
        case Hit::CommunityLink: ShellExecuteW(nullptr, L"open", kUrlContributors, nullptr, nullptr, SW_SHOW); break;
        case Hit::UpdateBadge: OnUpdateBadge(); break;
        default: break;
    }
}

// ===========================================================================
// Keyboard focus and screen readers (a11y::Source)
// ===========================================================================
// Tab order: the page's parts, then the sidebar (update badge, pages), like reading top to bottom
std::vector<SettingsWindow::HitResult> SettingsWindow::FocusTargets() const {
    std::vector<HitResult> targets;
    if (page_ == kPageAbout) {
        for (int i = 0; i < 3; i++) targets.push_back({ Hit::Link, i });
        for (int i = 0; i < 2; i++) targets.push_back({ Hit::Badge, i });
        targets.push_back({ Hit::AuthorLink, 0 });
        targets.push_back({ Hit::CommunityLink, 0 });
    }
    for (const auto& group : kGroups) {
        if (group.page != page_) continue;
        for (int i = group.first; i < group.first + group.count; i++) {
            if (IsRectEmpty(&rowRects_[i])) continue;
            if (kRows[i].kind == RowKind::Method) {
                targets.push_back({ Hit::Segment, 0 });
                targets.push_back({ Hit::Segment, 1 });
            } else if (RowClickable(kRows[i])) {
                targets.push_back({ Hit::Row, i });
            }
        }
    }
    if (!IsRectEmpty(&updateBadgeRect_)) targets.push_back({ Hit::UpdateBadge, 0 });
    for (int i = 0; i < 3; i++) {
        if (i == kPageAdvanced && !g_showAdvanced) continue;
        targets.push_back({ Hit::Nav, i });
    }
    return targets;
}

RECT SettingsWindow::TargetRect(const HitResult& t) const {
    RECT r = {};
    switch (t.kind) {
        case Hit::Row: r = rowRects_[t.index]; OffsetRect(&r, 0, -scrollPos_); break;
        case Hit::Segment: r = segmentRects_[t.index]; OffsetRect(&r, 0, -scrollPos_); break;
        case Hit::Nav: r = navRects_[t.index]; break;
        case Hit::Link: r = linkRects_[t.index]; break;
        case Hit::Badge: r = badgeRects_[t.index]; break;
        case Hit::AuthorLink: r = authorLinkRect_; break;
        case Hit::CommunityLink: r = communityLinkRect_; break;
        case Hit::UpdateBadge: r = updateBadgeRect_; break;
        default: break;
    }
    return r;
}

int SettingsWindow::ItemCount() {
    return static_cast<int>(FocusTargets().size());
}

a11y::Item SettingsWindow::GetItem(int index) {
    a11y::Item item;
    auto targets = FocusTargets();
    if (index < 0 || index >= static_cast<int>(targets.size())) return item;
    const HitResult& t = targets[index];
    item.rect = TargetRect(t);
    switch (t.kind) {
        case Hit::Row: {
            const RowDef& def = kRows[t.index];
            bool warn = false;
            item.name = def.title;
            if (def.kind == RowKind::Hotkey) {
                item.name += L": " + hotkey::ToString(Settings::Instance().toggleHotkey);
            }
            if (def.kind == RowKind::PerAppDefault) {
                item.name += L": " + PerAppDefaultLabel(Settings::Instance().perAppDefault);
            }
            item.help = RowSubtitle(def, &warn);
            if (RowIsToggle(def)) {
                item.role = a11y::Role::CheckBox;
                item.checked = ToggleValue(t.index);
            }
            break;
        }
        case Hit::Segment:
            item.name = std::wstring(L"Kiểu gõ ") + (t.index == 0 ? L"Telex" : L"VNI");
            if (Settings::Instance().method == t.index) item.name += L", đang chọn";
            break;
        case Hit::UpdateBadge:
            item.name = L"Có bản mới " + UpdateChecker::Instance().GetLatestVersion();
            break;
        case Hit::Nav: {
            const wchar_t* names[] = { L"Cài đặt", L"Nâng cao", L"Giới thiệu" };
            item.name = names[t.index];
            if (page_ == t.index) item.name += L", đang mở";
            break;
        }
        case Hit::Link: {
            const wchar_t* names[] = { L"Ủng hộ", L"Báo lỗi", L"GitHub" };
            item.name = names[t.index];
            item.role = a11y::Role::Link;
            break;
        }
        case Hit::Badge:
            item.name = t.index == 0 ? L"Gõ Nhanh trên Unikorn" : L"Gõ Nhanh trên J2TEAM Launch";
            item.role = a11y::Role::Link;
            break;
        case Hit::AuthorLink: item.name = L"Kha Phan"; item.role = a11y::Role::Link; break;
        case Hit::CommunityLink: item.name = L"Cộng đồng đóng góp"; item.role = a11y::Role::Link; break;
        default: break;
    }
    return item;
}

uint64_t SettingsWindow::ItemKey(int index) {
    auto targets = FocusTargets();
    if (index < 0 || index >= static_cast<int>(targets.size())) return 0;
    return a11y::KeyOf(static_cast<int>(targets[index].kind), targets[index].index);
}

int SettingsWindow::FocusedItem() {
    auto targets = FocusTargets();
    for (size_t i = 0; i < targets.size(); i++) {
        if (targets[i] == focus_) return static_cast<int>(i);
    }
    return -1;
}

void SettingsWindow::FocusItem(int index) {
    auto targets = FocusTargets();
    if (index < 0 || index >= static_cast<int>(targets.size())) return;
    focus_ = targets[index];
    showFocus_ = true;
    // Keep a focused row in view
    if (focus_.kind == Hit::Row || focus_.kind == Hit::Segment) {
        RECT r = focus_.kind == Hit::Row ? rowRects_[focus_.index] : segmentRects_[focus_.index];
        int viewH = ClientHeight(hwnd_);
        if (r.top - S(8) < scrollPos_) ScrollTo(r.top - S(8));
        else if (r.bottom + S(8) > scrollPos_ + viewH) ScrollTo(r.bottom + S(8) - viewH);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    a11y::NotifyFocus(hwnd_, index);
}

void SettingsWindow::InvokeItem(int index) {
    auto targets = FocusTargets();
    if (index < 0 || index >= static_cast<int>(targets.size())) return;
    HitResult t = targets[index];
    focus_ = t;
    Activate(t);
    if (t.kind == Hit::Row && RowIsToggle(kRows[t.index])) {
        a11y::NotifyToggled(hwnd_, index, ToggleValue(t.index));
    } else if (t.kind == Hit::Segment) {
        a11y::NotifyFocus(hwnd_, index);  // Announce the new choice
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::ToggleRow(int row) {
    const RowDef& def = kRows[row];
    auto& settings = Settings::Instance();
    if (def.field == &Settings::enabled) {
        ToggleVietnamese();  // Keeps hook, tray icon and per-app memory in sync
        return;              // (calls Refresh())
    }
    settings.*(def.field) = !(settings.*(def.field));
    settings.Save();
    settings.ApplyToEngine();
    if (def.field == &Settings::checkUpdates && settings.checkUpdates) {
        StartUpdateCheck();
    }
    Refresh();
}

// Turning it on needs administrator rights once: an elevated copy (UAC prompt) registers the
// startup task with the highest run level and replaces this instance. From then on GoNhanh
// starts elevated through that task, with no prompt. Turning it off rewrites the task as normal;
// a running elevated instance keeps its rights until it is restarted.
void SettingsWindow::SetRunElevated(bool on) {
    auto& settings = Settings::Instance();
    g_elevateError.clear();
    settings.runElevated = on;
    settings.Save();
    if (on && !ProcessElevated()) {
        g_elevating = true;
        wchar_t exe[MAX_PATH];
        DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring path(exe, (n > 0 && n < MAX_PATH) ? n : 0);
        std::wstring args = L"--elevate=" + std::to_wstring(GetCurrentProcessId());
        HWND hwnd = hwnd_;
        // On a worker: ShellExecuteEx waits for the UAC answer, and this thread runs the
        // keyboard hook (with UAC off the secure desktop, the user could still be typing)
        std::thread([hwnd, path, args] {
            HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            SHELLEXECUTEINFOW sei = { sizeof(sei) };
            sei.fMask = SEE_MASK_NOASYNC | SEE_MASK_NOCLOSEPROCESS;
            sei.hwnd = hwnd;
            sei.lpVerb = L"runas";
            sei.lpFile = path.c_str();
            sei.lpParameters = args.c_str();
            sei.nShow = SW_SHOWNORMAL;
            BOOL ok = !path.empty() && ShellExecuteExW(&sei);
            DWORD error = ok ? 0 : GetLastError();
            if (ok && sei.hProcess) {
                // Taking over closes this instance within moments; a copy started as another
                // account exits at once instead (kExitElevatedOtherAccount)
                DWORD code = 0;
                if (WaitForSingleObject(sei.hProcess, 15000) == WAIT_OBJECT_0 &&
                    GetExitCodeProcess(sei.hProcess, &code) && code == kExitElevatedOtherAccount) {
                    ok = FALSE;
                    error = kElevatedOtherAccount;
                }
                CloseHandle(sei.hProcess);
            }
            if (SUCCEEDED(init)) CoUninitialize();
            PostMessageW(hwnd, WM_ELEVATE_RESULT, ok, error);
        }).detach();
    }
    Refresh();
}

void SettingsWindow::OnElevateResult(bool started, DWORD error) {
    if (started) return;  // The elevated copy closes this instance in a moment
    g_elevating = false;
    auto& settings = Settings::Instance();
    settings.runElevated = false;
    settings.Save();
    g_elevateError = error == ERROR_CANCELLED          ? L"Đã hủy hộp thoại UAC"
                     : error == kElevatedOtherAccount ? L"Cần quyền quản trị của chính tài khoản này"
                                                      : L"Không lấy được quyền quản trị";
    Refresh();
    DestroyIfHidden();  // Settings was closed while UAC was open
}

void SettingsWindow::StopHotkeyRecording() {
    if (!g_hotkeyRecording) return;
    g_hotkeyRecording = false;
    KeyboardHook::Instance().StopRecording();
    if (hwnd_) {
        KillTimer(hwnd_, kTimerRecord);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void SettingsWindow::OnHotkeyRecorded(uint32_t combo) {
    g_hotkeyRecording = false;  // The hook already stopped recording
    KillTimer(hwnd_, kTimerRecord);
    if (combo != 0) {  // 0: cancelled with Esc
        if (hotkey::IsValid(combo)) {
            auto& settings = Settings::Instance();
            settings.toggleHotkey = combo;
            settings.Save();
            KeyboardHook::Instance().SetHotkey(combo);
            SystemTray::Instance().UpdateIcon();  // Tooltip shows the hotkey
            g_hotkeyError.clear();
            g_hotkeyWarning = hotkey::ConflictWarning(combo);
        } else {
            g_hotkeyError = hotkey::ToString(combo) + L": cần thêm Ctrl, Alt hoặc Win";
        }
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// "Có bản mới": download and install it (asks first). After a failed install: say why and offer
// the releases page. A release without a Windows package also goes to the releases page.
// "App chưa nhớ": a menu of the three choices, under the row's right edge
void SettingsWindow::ChoosePerAppDefault(int row) {
    auto& settings = Settings::Instance();
    RECT r = rowRects_[row];
    POINT pt = { r.right - S(kRowPadX), r.bottom - scrollPos_ };
    ClientToScreen(hwnd_, &pt);
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    for (int v = 0; v < 3; v++) {
        AppendMenuW(menu, MF_STRING | (settings.perAppDefault == v ? MF_CHECKED : 0), 100 + v,
                    PerAppDefaultLabel(v).c_str());
    }
    PrepareMenuTheme(hwnd_);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (cmd >= 100 && cmd <= 102) {
        settings.perAppDefault = static_cast<uint8_t>(cmd - 100);
        settings.Save();
        Refresh();
    }
}

// "Gỡ Gõ Nhanh khỏi máy": confirm (optionally removing the settings too), then uninstall and quit
void SettingsWindow::ConfirmUninstall() {
    TASKDIALOG_BUTTON buttons[] = { { 1001, L"Gỡ cài đặt" } };
    TASKDIALOGCONFIG config = { sizeof(config) };
    config.hwndParent = hwnd_;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    config.pszWindowTitle = L"Gõ Nhanh";
    config.pszMainIcon = TD_WARNING_ICON;
    config.pszMainInstruction = L"Gỡ Gõ Nhanh khỏi máy?";
    config.pszContent = L"Gõ Nhanh sẽ thoát, gỡ khởi động cùng Windows, dòng lệnh gonhanh trong PATH và lối tắt "
                        L"menu Start, rồi xóa GoNhanh.exe và thư mục bin của nó. Các tệp khác trong thư mục được "
                        L"giữ nguyên.";
    config.pButtons = buttons;
    config.cButtons = 1;
    config.nDefaultButton = IDCANCEL;
    config.pszVerificationText = L"Xóa cả cài đặt, bảng gõ tắt và danh sách app đã nhớ";
    int button = 0;
    BOOL removeSettings = FALSE;
    if (FAILED(TaskDialogIndirect(&config, &button, nullptr, &removeSettings)) || button != 1001) return;
    std::wstring error;
    if (!UninstallGoNhanh(removeSettings != FALSE, &error)) {
        MessageBoxW(hwnd_, error.c_str(), L"Gõ Nhanh", MB_OK | MB_ICONWARNING);
    }
    PostQuitMessage(0);
}

void SettingsWindow::OnUpdateBadge() {
    auto& installer = UpdateInstaller::Instance();
    if (installer.GetState() == UpdateInstaller::State::Failed) {
        std::wstring text = L"Không cập nhật được: " + installer.Error() +
                            L".\n\nBản đang dùng vẫn giữ nguyên. Mở trang tải về để cập nhật thủ công?";
        if (MessageBoxW(hwnd_, text.c_str(), L"Gõ Nhanh", MB_YESNO | MB_ICONWARNING) == IDYES) {
            ShellExecuteW(nullptr, L"open", kUrlReleases, nullptr, nullptr, SW_SHOW);
        }
        return;
    }
    ReleaseAsset asset;
    if (!UpdateChecker::Instance().GetAsset(&asset)) {
        ShellExecuteW(nullptr, L"open", kUrlReleases, nullptr, nullptr, SW_SHOW);
        return;
    }
    std::wstring text = L"Cập nhật Gõ Nhanh lên phiên bản " + UpdateChecker::Instance().GetLatestVersion() +
                        L"?\n\nGõ Nhanh sẽ tải bản mới từ GitHub, thay bản đang dùng rồi tự khởi động lại.";
    if (MessageBoxW(hwnd_, text.c_str(), L"Gõ Nhanh", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    installer.Start(asset, hwnd_);
    SetTimer(hwnd_, kTimerUpdate, 200, nullptr);  // Progress in the badge
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::Refresh() {
    if (!hwnd_ || !visible_) return;
    Layout();  // Telex options come and go with the input method (also changed from the tray)
    SetTimer(hwnd_, kTimerAnim, 16, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::SetMethod(int method) {
    auto& settings = Settings::Instance();
    if (settings.method == method) return;
    settings.method = static_cast<uint8_t>(method);
    settings.Save();
    settings.ApplyToEngine();
    SystemTray::Instance().UpdateIcon();
    Refresh();
}

LRESULT CALLBACK SettingsWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsWindow* w = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        w = static_cast<SettingsWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(w));
    } else {
        w = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!w) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            w->Paint(hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            if (!w->trackingMouse_) {
                TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                w->trackingMouse_ = true;
            }
            if (w->draggingThumb_) {
                RECT track, thumb;
                if (w->ScrollbarGeometry(track, thumb)) {
                    int trackRange = (track.bottom - track.top) - (thumb.bottom - thumb.top);
                    int scrollRange = w->contentHeight_ - ClientHeight(hwnd);
                    if (trackRange > 0) {
                        w->ScrollTo(w->dragStartScroll_ + MulDiv(pt.y - w->dragStartY_, scrollRange, trackRange));
                    }
                }
                return 0;
            }
            HitResult hit = w->HitTest(pt);
            if (hit != w->hover_) {
                w->hover_ = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            w->trackingMouse_ = false;
            if (w->hover_.kind != Hit::None && !w->draggingThumb_) {
                w->hover_ = {};
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            HitResult hit = w->HitTest(pt);
            if (hit.kind == Hit::Scrollbar) {
                RECT track, thumb;
                w->ScrollbarGeometry(track, thumb);
                if (pt.y < thumb.top || pt.y >= thumb.bottom) {
                    // Jump so the thumb centers on the click, then drag from there
                    int trackRange = (track.bottom - track.top) - (thumb.bottom - thumb.top);
                    int scrollRange = w->contentHeight_ - ClientHeight(hwnd);
                    int thumbTop = pt.y - (thumb.bottom - thumb.top) / 2 - track.top;
                    if (trackRange > 0) w->ScrollTo(MulDiv(thumbTop, scrollRange, trackRange));
                }
                w->draggingThumb_ = true;
                w->dragStartY_ = pt.y;
                w->dragStartScroll_ = w->scrollPos_;
            }
            w->pressed_ = hit;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            HitResult pressed = w->pressed_;
            bool wasDragging = w->draggingThumb_;
            w->pressed_ = {};
            w->draggingThumb_ = false;
            ReleaseCapture();
            HitResult hit = w->HitTest(pt);
            w->hover_ = hit;
            if (!wasDragging && pressed.kind != Hit::None && hit == pressed) {
                // Tab continues from what was clicked; the ring stays hidden for mouse use
                if (hit.kind != Hit::Scrollbar) w->focus_ = hit;
                w->showFocus_ = false;
                w->Activate(hit);
                // Screen readers follow clicks too: the focus is here now, and a switch may have flipped
                const int index = GetFocus() == hwnd ? w->FocusedItem() : -1;
                if (index >= 0) {
                    a11y::NotifyFocus(hwnd, index);
                    if (w->focus_.kind == Hit::Row && RowIsToggle(kRows[w->focus_.index])) {
                        a11y::NotifyToggled(hwnd, index, ToggleValue(w->focus_.index));
                    }
                }
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_GETOBJECT:
            return a11y::OnGetObject(hwnd, wParam, lParam, w);

        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            InvalidateRect(hwnd, nullptr, FALSE);  // Focus ring
            break;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                Hit k = w->hover_.kind;
                bool hand = k != Hit::None && k != Hit::Scrollbar;
                SetCursor(LoadCursor(nullptr, hand ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            w->ScrollTo(w->scrollPos_ - MulDiv(delta, w->S(72), WHEEL_DELTA));
            // Refresh hover under the (now moved) content
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            w->hover_ = w->HitTest(pt);
            return 0;
        }

        case WM_KEYDOWN: {
            // Tab / arrows move the focus, Space / Enter activate (a11y::HandleKey)
            if (a11y::HandleKey(w, wParam)) return 0;
            int page = ClientHeight(hwnd) - w->S(80);
            switch (wParam) {
                case VK_PRIOR: w->ScrollTo(w->scrollPos_ - page); break;
                case VK_NEXT: w->ScrollTo(w->scrollPos_ + page); break;
            }
            if (wParam == VK_ESCAPE) w->Hide();
            return 0;
        }

        case WM_UPDATE_RESULT:
            // Success: the new version is starting and closes this instance. Failure: explain.
            InvalidateRect(hwnd, nullptr, FALSE);
            if (!wParam) w->OnUpdateBadge();
            return 0;

        case WM_ELEVATE_RESULT:
            w->OnElevateResult(wParam != 0, static_cast<DWORD>(lParam));
            return 0;

        case WM_HOTKEY_RECORDED:
            w->OnHotkeyRecorded(static_cast<uint32_t>(wParam));
            return 0;

        case WM_ACTIVATE:
            // Never keep swallowing keys once the user is elsewhere
            if (LOWORD(wParam) == WA_INACTIVE) w->StopHotkeyRecording();
            if (LOWORD(wParam) != WA_INACTIVE) {
                OwnWindowActivated();  // Text still being sent to the previous app stops here
                // Settings may have changed elsewhere (Ctrl+Space, tray menu, shortcuts dialog, PATH)
                ReadCliPathState();
                w->SyncToggleAnim(true);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;

        case WM_TIMER:
            if (wParam == kTimerRecord) {
                w->StopHotkeyRecording();
            } else if (wParam == kTimerAnim) {
                if (!w->SyncToggleAnim(false)) KillTimer(hwnd, kTimerAnim);
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (wParam == kTimerUpdate) {
                // Polls the update check, then the install progress
                UpdateStatus status = UpdateChecker::Instance().GetStatus();
                UpdateInstaller::State install = UpdateInstaller::Instance().GetState();
                bool installing = install == UpdateInstaller::State::Downloading ||
                                  install == UpdateInstaller::State::Installing;
                InvalidateRect(hwnd, nullptr, FALSE);
                if (!installing && status != UpdateStatus::Checking && status != UpdateStatus::Idle) {
                    KillTimer(hwnd, kTimerUpdate);
                }
            }
            return 0;

        case WM_SETTINGCHANGE:
            if (lParam && wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0) {
                InvalidatePalette();
                w->ApplyWindowTheme();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;

        case WM_DWMCOLORIZATIONCOLORCHANGED:
        case WM_FLUENT_THEME_CHANGED:  // Accent / light-dark change from UISettings
            InvalidatePalette();
            w->ApplyWindowTheme();
            InvalidateRect(hwnd, nullptr, FALSE);
            break;

        case WM_DPICHANGED: {
            w->dpi_ = HIWORD(wParam);
            ClearDpiCaches();
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            w->Layout();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_CLOSE:
            w->Hide();
            return 0;

        case WM_DESTROY:
            a11y::Disconnect(hwnd);
            KillTimer(hwnd, kTimerUpdate);
            KillTimer(hwnd, kTimerAnim);
            UnregisterThemeWindow(hwnd);
            w->hwnd_ = nullptr;
            w->visible_ = false;
            w->hover_ = {};
            w->pressed_ = {};
            w->trackingMouse_ = false;
            w->draggingThumb_ = false;
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace gonhanh
