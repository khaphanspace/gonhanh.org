#include "system_tray.h"
#include "resource.h"
#include "settings.h"
#include "ime_state.h"
#include "hotkey.h"
#include "per_app.h"
#include "settings_window.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace gonhanh {

// Win32 popup menus are always light unless the process opts in to dark mode.
// uxtheme exports these by ordinal only (Windows 10 1903+); they are what Explorer,
// Notepad and other inbox apps use. Missing on older systems -> menus stay light.
static void PrepareMenuTheme(HWND owner) {
    using AllowDarkModeForWindowFn = BOOL(WINAPI*)(HWND, BOOL);
    using SetPreferredAppModeFn = int(WINAPI*)(int);
    using FlushMenuThemesFn = void(WINAPI*)();
    static AllowDarkModeForWindowFn allowDarkModeForWindow = nullptr;
    static SetPreferredAppModeFn setPreferredAppMode = nullptr;
    static FlushMenuThemesFn flushMenuThemes = nullptr;
    static bool initialized = false;

    if (!initialized) {
        initialized = true;
        if (HMODULE uxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
            allowDarkModeForWindow = reinterpret_cast<AllowDarkModeForWindowFn>(
                GetProcAddress(uxtheme, MAKEINTRESOURCEA(133)));
            setPreferredAppMode = reinterpret_cast<SetPreferredAppModeFn>(
                GetProcAddress(uxtheme, MAKEINTRESOURCEA(135)));
            flushMenuThemes = reinterpret_cast<FlushMenuThemesFn>(
                GetProcAddress(uxtheme, MAKEINTRESOURCEA(136)));
        }
        if (setPreferredAppMode) {
            setPreferredAppMode(1);  // AllowDark: follow the system "app mode" (light/dark)
        }
        if (allowDarkModeForWindow && owner) {
            allowDarkModeForWindow(owner, TRUE);
        }
    }
    // Re-read the current system theme so a light/dark switch applies to the next menu
    if (flushMenuThemes) {
        flushMenuThemes();
    }
}

// Build a grayscale, semi-transparent copy of an icon for the "English" (off) state
static HICON MakeDimmedIcon(HICON source) {
    ICONINFO info = {};
    if (!GetIconInfo(source, &info)) return nullptr;

    HICON result = nullptr;
    BITMAP bm = {};
    if (info.hbmColor && GetObjectW(info.hbmColor, sizeof(bm), &bm)) {
        int w = bm.bmWidth;
        int h = bm.bmHeight;
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;

        std::vector<uint32_t> pixels(static_cast<size_t>(w) * h);
        HDC screen = GetDC(nullptr);
        if (GetDIBits(screen, info.hbmColor, 0, h, pixels.data(), &bi, DIB_RGB_COLORS)) {
            bool hasAlpha = false;
            for (uint32_t p : pixels) {
                if (p >> 24) { hasAlpha = true; break; }
            }
            for (uint32_t& p : pixels) {
                uint32_t a = hasAlpha ? (p >> 24) : 255;
                uint32_t r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
                uint32_t gray = (r * 30 + g * 59 + b * 11) / 100;
                gray = 96 + gray * 128 / 255;  // Flatten contrast toward mid-gray
                a = a * 70 / 100;              // Slightly faded
                p = (a << 24) | (gray << 16) | (gray << 8) | gray;
            }
            void* bits = nullptr;
            HBITMAP color = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (color && bits) {
                memcpy(bits, pixels.data(), pixels.size() * sizeof(uint32_t));
                ICONINFO dimmed = info;
                dimmed.hbmColor = color;
                result = CreateIconIndirect(&dimmed);
            }
            if (color) DeleteObject(color);
        }
        ReleaseDC(nullptr, screen);
    }
    if (info.hbmColor) DeleteObject(info.hbmColor);
    if (info.hbmMask) DeleteObject(info.hbmMask);
    return result;
}

SystemTray& SystemTray::Instance() {
    static SystemTray instance;
    return instance;
}

SystemTray::~SystemTray() {
    Destroy();
}

bool SystemTray::Create(HWND hwnd) {
    if (created_) return true;

    hwnd_ = hwnd;

    // Initialize NOTIFYICONDATAW with stable GUID
    // Using GUID prevents duplicate tray entries when exe path changes between builds
    nid_.cbSize = sizeof(NOTIFYICONDATAW);
    nid_.hWnd = hwnd;
    nid_.uID = 1;
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_GUID;
    nid_.uCallbackMessage = WM_TRAYICON;
    // {7A1B3C4D-5E6F-4A8B-9C0D-1E2F3A4B5C6D} - stable GUID for GoNhanh tray icon
    nid_.guidItem = { 0x7A1B3C4D, 0x5E6F, 0x4A8B, { 0x9C, 0x0D, 0x1E, 0x2F, 0x3A, 0x4B, 0x5C, 0x6D } };

    // Load small icon for system tray
    int size = GetSystemMetrics(SM_CXSMICON);
    iconOn_ = (HICON)LoadImageW(GetModuleHandle(NULL), MAKEINTRESOURCEW(IDI_TRAY_ICON),
                                IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
    iconOff_ = iconOn_ ? MakeDimmedIcon(iconOn_) : nullptr;
    nid_.hIcon = Settings::Instance().enabled || !iconOff_ ? iconOn_ : iconOff_;

    // Set tooltip
    wcscpy_s(nid_.szTip, L"G\x00F5 Nhanh - B\x1ED9 g\x00F5 ti\x1EBFng Vi\x1EC7t");

    return Add();
}

bool SystemTray::Add() {
    for (int attempt = 0; attempt < 2; ++attempt) {
        // MODIFY: the icon is already there (TaskbarCreated also follows a DPI change)
        if (Shell_NotifyIconW(NIM_ADD, &nid_) || Shell_NotifyIconW(NIM_MODIFY, &nid_)) {
            created_ = true;
            UpdateIcon();
            return true;
        }
        // No taskbar yet (started at sign-in before Explorer): keep the GUID, the caller retries
        // when the taskbar appears
        if (!FindWindowW(L"Shell_TrayWnd", nullptr) || !(nid_.uFlags & NIF_GUID)) break;
        // Some systems reject NIF_GUID (e.g. the GUID is registered to another exe path): retry without it
        nid_.uFlags &= ~NIF_GUID;
        nid_.guidItem = {};
    }
    return false;
}

bool SystemTray::Readd() {
    if (!hwnd_) return false;
    created_ = false;
    return Add();
}

void SystemTray::Destroy() {
    if (created_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        created_ = false;
    }
    if (iconOff_) { DestroyIcon(iconOff_); iconOff_ = nullptr; }
    if (iconOn_) { DestroyIcon(iconOn_); iconOn_ = nullptr; }
}

void SystemTray::UpdateIcon() {
    if (!created_) return;

    // Icon + tooltip reflect Vietnamese (color) vs English (dimmed)
    auto& settings = Settings::Instance();
    std::wstring tooltip = L"Gõ Nhanh - ";
    if (settings.enabled) {
        tooltip += L"Tiếng Việt (";
        tooltip += (settings.method == 0) ? L"Telex" : L"VNI";
        tooltip += L")";
    } else {
        tooltip += L"Tiếng Anh";
    }
    tooltip += L"\nNhấn để chuyển · " + hotkey::ToString(settings.toggleHotkey);

    nid_.hIcon = settings.enabled || !iconOff_ ? iconOn_ : iconOff_;
    nid_.uFlags |= NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    wcscpy_s(nid_.szTip, tooltip.c_str());
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void SystemTray::ShowMenu() {
    if (!hwnd_) return;

    auto& settings = Settings::Instance();
    PrepareMenuTheme(hwnd_);

    // Create popup menu
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    // Enable/Disable toggle (Unicode escapes for Vietnamese), with the hotkey right-aligned
    std::wstring enableLabel = L"B\x1EADt ti\x1EBFng Vi\x1EC7t\t" + hotkey::ToString(settings.toggleHotkey);
    AppendMenuW(menu, MF_STRING | (settings.enabled ? MF_CHECKED : 0), IDM_ENABLE, enableLabel.c_str());

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    // Method submenu
    HMENU methodMenu = CreatePopupMenu();
    AppendMenuW(methodMenu, MF_STRING | (settings.method == 0 ? MF_CHECKED : 0),
                IDM_TELEX, L"Telex");
    AppendMenuW(methodMenu, MF_STRING | (settings.method == 1 ? MF_CHECKED : 0),
                IDM_VNI, L"VNI");
    AppendMenuW(menu, MF_STRING | MF_POPUP, (UINT_PTR)methodMenu, L"Ki\x1EC3u g\x00F5");

    // Per-app memory: what each app remembers, to change or forget
    if (settings.perApp) {
        HMENU appsMenu = CreatePopupMenu();
        AppendPerAppItems(appsMenu);
        AppendMenuW(menu, MF_STRING | MF_POPUP, (UINT_PTR)appsMenu, L"Theo \x1EE9ng d\x1EE5ng");
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    // Settings (app info and links live in its sidebar), Exit
    AppendMenuW(menu, MF_STRING, IDM_SETTINGS, L"C\x00E0i \x0111\x1EB7t...");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Tho\x00E1t");

    // Get cursor position
    POINT pt;
    GetCursorPos(&pt);

    // Required for proper menu behavior
    SetForegroundWindow(hwnd_);

    // Show menu; per-app items are handled here, the rest goes to the main window as before
    UINT cmd = TrackPopupMenu(menu, TPM_BOTTOMALIGN | TPM_LEFTALIGN | TPM_RETURNCMD, pt.x, pt.y, 0, hwnd_, NULL);
    DestroyMenu(menu);
    if (cmd && !HandlePerAppCommand(cmd, hwnd_)) {
        PostMessageW(hwnd_, WM_COMMAND, cmd, 0);
    }
}

namespace {
constexpr UINT kIdAppFirst = 2000;   // + index in menuApps_: switch that app's state
constexpr UINT kIdAppLast = 2899;
constexpr UINT kIdForgetCurrent = 2998;
constexpr UINT kIdForgetAll = 2999;

// "Code.exe" -> "Code"
std::wstring AppLabel(const std::wstring& exe) {
    if (exe.size() > 4 && _wcsicmp(exe.c_str() + exe.size() - 4, L".exe") == 0) return exe.substr(0, exe.size() - 4);
    return exe;
}
}  // namespace

void SystemTray::AppendPerAppItems(HMENU menu) {
    auto& perApp = PerAppMode::Instance();
    menuApps_.clear();
    auto apps = perApp.Apps();
    if (apps.empty()) {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                    L"Ch\x01B0\x61 nh\x1EDB \x1EE9ng d\x1EE5ng n\x00E0o (b\x1EADt/t\x1EAFt trong app \x0111\x1EC3 nh\x1EDB)");
        return;
    }
    // Checked = Vietnamese in that app; clicking switches it
    for (const auto& [app, enabled] : apps) {
        if (menuApps_.size() > kIdAppLast - kIdAppFirst) break;
        AppendMenuW(menu, MF_STRING | (enabled ? MF_CHECKED : 0), kIdAppFirst + static_cast<UINT>(menuApps_.size()),
                    AppLabel(app).c_str());
        menuApps_.push_back(app);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    std::wstring current = perApp.CurrentApp();
    bool currentKnown = std::any_of(apps.begin(), apps.end(), [&](const auto& a) { return a.first == current; });
    if (currentKnown) {
        std::wstring label = L"Qu\x00EAn " + AppLabel(current);
        AppendMenuW(menu, MF_STRING, kIdForgetCurrent, label.c_str());
    }
    AppendMenuW(menu, MF_STRING, kIdForgetAll, L"Qu\x00EAn t\x1EA5t c\x1EA3");
}

bool SystemTray::HandlePerAppCommand(UINT cmd, HWND owner) {
    auto& perApp = PerAppMode::Instance();
    if (cmd >= kIdAppFirst && cmd <= kIdAppLast) {
        size_t i = cmd - kIdAppFirst;
        if (i >= menuApps_.size()) return true;
        const std::wstring& app = menuApps_[i];
        bool enabled = perApp.GetAppState(app);
        if (Settings::Instance().perApp && app == perApp.CurrentApp()) {
            SetVietnameseEnabled(!enabled);  // The app in use: switch now (also saves it for the app)
        } else {
            perApp.SetAppState(app, !enabled);  // Applies next time that app comes to the front
            SettingsWindow::Instance().Refresh();
        }
        return true;
    }
    if (cmd == kIdForgetCurrent) {
        perApp.Forget(perApp.CurrentApp());
        SettingsWindow::Instance().Refresh();
        return true;
    }
    if (cmd == kIdForgetAll) {
        std::wstring text = L"Qu\x00EAn tr\x1EA1ng th\x00E1i \x0111\x00E3 nh\x1EDB c\x1EE7\x61 " +
                            std::to_wstring(perApp.Count()) +
                            L" \x1EE9ng d\x1EE5ng? C\x00E1\x63 app s\x1EBD theo tr\x1EA1ng th\x00E1i hi\x1EC7n t\x1EA1i "
                            L"cho \x0111\x1EBFn khi b\x1EA1n b\x1EADt/t\x1EAFt l\x1EA1i trong t\x1EEBng app.";
        if (MessageBoxW(owner, text.c_str(), L"G\x00F5 Nhanh", MB_YESNO | MB_ICONQUESTION) == IDYES) {
            perApp.ForgetAll();
            SettingsWindow::Instance().Refresh();
        }
        return true;
    }
    return false;
}

void SystemTray::ShowPerAppMenu(HWND owner, POINT pt) {
    PrepareMenuTheme(owner);
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendPerAppItems(menu);
    UINT cmd = TrackPopupMenu(menu, TPM_TOPALIGN | TPM_RIGHTALIGN | TPM_RETURNCMD, pt.x, pt.y, 0, owner, nullptr);
    DestroyMenu(menu);
    if (cmd) HandlePerAppCommand(cmd, owner);
}

void SystemTray::HandleMessage(WPARAM wParam, LPARAM lParam) {
    if (wParam != 1) return;  // Check tray icon ID

    switch (lParam) {
        case WM_RBUTTONUP:
            ShowMenu();
            break;

        case WM_LBUTTONUP:
            // Single click switches Vietnamese <-> English
            ToggleVietnamese();
            break;
    }
}

} // namespace gonhanh
