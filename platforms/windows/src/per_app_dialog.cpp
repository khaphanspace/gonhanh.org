#include "per_app_dialog.h"
#include "fluent_ui.h"
#include "ime_state.h"
#include "per_app.h"
#include "resource.h"
#include "settings.h"
#include "settings_window.h"
#include <windowsx.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <algorithm>

namespace gonhanh {

using namespace fluent;

namespace {

// Layout (logical pixels at 96 DPI), like the shortcuts window
constexpr int kClientW = 480;
constexpr int kClientH = 480;
constexpr int kPad = 24;
constexpr int kListTop = 84;
constexpr int kRowH = 48;
constexpr int kRadius = 6;

constexpr wchar_t kIcoDelete = 0xE74D;

constexpr int kIconSize = 24;

// "Code.exe" -> "Code"
std::wstring AppLabel(const std::wstring& exe) {
    if (exe.size() > 4 && _wcsicmp(exe.c_str() + exe.size() - 4, L".exe") == 0) return exe.substr(0, exe.size() - 4);
    return exe;
}

bool FileExists(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

// Full path of a remembered app's exe, for its icon. Only the exe name is remembered, so: the
// path noted when it was last in front, a running process with that name, the search path
// (System32: Taskmgr.exe, notepad.exe...), then the App Paths registration.
std::wstring FindExePath(const std::wstring& exe) {
    std::wstring path = PerAppMode::Instance().PathOf(exe);
    if (!path.empty() && FileExists(path)) return path;

    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry = { sizeof(entry) };
        for (BOOL ok = Process32FirstW(snapshot, &entry); ok; ok = Process32NextW(snapshot, &entry)) {
            if (_wcsicmp(entry.szExeFile, exe.c_str()) != 0) continue;
            if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID)) {
                wchar_t buf[MAX_PATH];
                DWORD size = MAX_PATH;
                bool found = QueryFullProcessImageNameW(process, 0, buf, &size) != 0;
                CloseHandle(process);
                if (found) {
                    path = buf;
                    break;
                }
            }
        }
        CloseHandle(snapshot);
        if (!path.empty() && FileExists(path)) return path;
    }

    wchar_t buf[MAX_PATH];
    if (SearchPathW(nullptr, exe.c_str(), nullptr, MAX_PATH, buf, nullptr) > 0) return buf;

    std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + exe;
    for (HKEY root : { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE }) {
        DWORD size = sizeof(buf);
        if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS) {
            std::wstring p = buf;
            if (p.size() > 1 && p.front() == L'"') p = p.substr(1, p.find(L'"', 1) - 1);
            if (FileExists(p)) return p;
        }
    }
    return {};
}

// The app's own icon at px, or the generic application icon
std::vector<uint32_t> AppIcon(const std::wstring& exe, int px) {
    HICON icon = nullptr;
    std::wstring path = FindExePath(exe);
    if (!path.empty()) {
        PrivateExtractIconsW(path.c_str(), 0, px, px, &icon, nullptr, 1, LR_DEFAULTCOLOR);
    }
    if (!icon) {
        SHSTOCKICONINFO info = { sizeof(info) };
        if (SUCCEEDED(SHGetStockIconInfo(SIID_APPLICATION, SHGSI_ICON | SHGSI_LARGEICON, &info))) icon = info.hIcon;
    }
    std::vector<uint32_t> pixels = IconPixels(icon, px);
    if (icon) DestroyIcon(icon);
    return pixels;
}

}  // namespace

// ===========================================================================
// Lifecycle
// ===========================================================================
PerAppDialog& PerAppDialog::Instance() {
    static PerAppDialog instance;
    return instance;
}

PerAppDialog::~PerAppDialog() {
    if (hwnd_) DestroyWindow(hwnd_);
}

int PerAppDialog::S(int logical) const {
    return MulDiv(logical, static_cast<int>(dpi_), 96);
}

void PerAppDialog::Show(HWND owner) {
    if (!hwnd_) Create(owner);
    if (!hwnd_) return;

    // Center over the owner (Settings window) or the current monitor
    RECT wr;
    GetWindowRect(hwnd_, &wr);
    int w = wr.right - wr.left;
    int h = wr.bottom - wr.top;
    RECT anchor;
    if (owner && IsWindowVisible(owner)) {
        GetWindowRect(owner, &anchor);
    } else {
        POINT cursor;
        GetCursorPos(&cursor);
        MONITORINFO mi = { sizeof(mi) };
        GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &mi);
        anchor = mi.rcWork;
    }
    SetWindowPos(hwnd_, nullptr, (anchor.left + anchor.right - w) / 2, (anchor.top + anchor.bottom - h) / 2,
                 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    Reload();
    scrollPos_ = 0;
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    visible_ = true;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void PerAppDialog::Hide() {
    if (hwnd_) {
        ShowWindow(hwnd_, SW_HIDE);
        visible_ = false;
        if (!SettingsWindow::Instance().IsVisible()) {
            // Settings is closed too: destroy it (and this owned window), release resources
            SettingsWindow::Instance().DestroyIfHidden();
        }
    }
}

void PerAppDialog::Create(HWND owner) {
    if (!InitRenderer()) return;
    HINSTANCE hInst = GetModuleHandle(nullptr);

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"GoNhanhPerAppWindow";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_LOGO));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_LOGO));
    RegisterClassExW(&wc);

    dpi_ = owner ? GetDpiForWindow(owner) : GetDpiForSystem();
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT rc = { 0, 0, S(kClientW), S(kClientH) };
    AdjustWindowRectExForDpi(&rc, style, FALSE, 0, dpi_);

    hwnd_ = CreateWindowExW(0, L"GoNhanhPerAppWindow", L"Ứng dụng đã nhớ - Gõ Nhanh", style, CW_USEDEFAULT,
                            CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, owner, nullptr, hInst, this);
    if (!hwnd_) return;

    ConfigureWindowFrame(hwnd_, false);
    Layout();
    RegisterThemeWindow(hwnd_);  // Follow accent / light-dark changes live
}

void PerAppDialog::Reload() {
    apps_ = PerAppMode::Instance().Apps();
    currentApp_ = PerAppMode::Instance().CurrentApp();
    // Icons are looked up once per app (and again after a DPI change)
    int px = S(kIconSize);
    if (px != iconPx_) {
        icons_.clear();
        iconPx_ = px;
    }
    for (const auto& app : apps_) {
        if (!icons_.count(app.first)) icons_[app.first] = AppIcon(app.first, px);
    }
    ScrollTo(scrollPos_);
}

// ===========================================================================
// Layout
// ===========================================================================
void PerAppDialog::Layout() {
    if (!hwnd_) return;
    int width = ClientWidth(hwnd_);
    int height = ClientHeight(hwnd_);
    int left = S(kPad);
    int right = width - S(kPad);

    // Header button (right-aligned): [Quên tất cả]
    IDWriteTextFormat* btnFont = Font(Face::Text, S(13));
    int btnW = S(12) + S(16) + S(6) + MeasureStr(L"Quên tất cả", btnFont) + S(14);
    forgetAllRect_ = { right - btnW, S(22), right, S(22) + S(32) };

    listCard_ = { left, S(kListTop), right, height - S(kPad) };
    ScrollTo(scrollPos_);
}

int PerAppDialog::ListContentHeight() const {
    return static_cast<int>(apps_.size()) * S(kRowH);
}

void PerAppDialog::ScrollTo(int pos) {
    if (!hwnd_) return;
    int viewH = listCard_.bottom - listCard_.top;
    int maxScroll = (std::max)(0, ListContentHeight() - viewH);
    pos = std::clamp(pos, 0, maxScroll);
    if (pos != scrollPos_) {
        scrollPos_ = pos;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

bool PerAppDialog::ScrollbarGeometry(RECT& track, RECT& thumb) const {
    int viewH = listCard_.bottom - listCard_.top;
    int contentH = ListContentHeight();
    if (contentH <= viewH) return false;
    track = { listCard_.right - S(12), listCard_.top + S(4), listCard_.right, listCard_.bottom - S(4) };
    int trackH = track.bottom - track.top;
    int thumbH = (std::max)(S(32), MulDiv(trackH, viewH, contentH));
    int thumbTop = track.top + MulDiv(trackH - thumbH, scrollPos_, contentH - viewH);
    thumb = { track.left, thumbTop, track.right, thumbTop + thumbH };
    return true;
}

// ===========================================================================
// Painting
// ===========================================================================
void PerAppDialog::Paint(HDC hdc) {
    RenderBuffered(hwnd_, hdc, Pal().base, [this] {
        const Palette& pal = Pal();
        float scale = dpi_ / 96.0f;
        int left = S(kPad);
        int right = ClientWidth(hwnd_) - S(kPad);

        // Header: title, then what the list means (or that per-app mode is off)
        DrawStr(L"Ứng dụng đã nhớ", { left, S(18), forgetAllRect_.left - S(8), S(48) },
                Font(Face::Display, S(20), DWRITE_FONT_WEIGHT_SEMI_BOLD), pal.text);
        bool perAppOn = Settings::Instance().perApp;
        std::wstring subtitle = perAppOn ? std::to_wstring(apps_.size()) +
                                               L" ứng dụng · bật = gõ tiếng Việt khi chuyển sang app đó"
                                         : L"“Nhớ trạng thái theo app” đang tắt: danh sách chưa được dùng";
        DrawStr(subtitle.c_str(), { left, S(50), right, S(70) }, Font(Face::Text, S(12)),
                perAppOn ? pal.textSecondary : pal.danger);

        // [Quên tất cả]
        bool hasApps = !apps_.empty();
        bool btnHover = hasApps && hover_.kind == Hit::ForgetAll;
        bool btnPressed = btnHover && pressed_ == hover_;
        FillRound(forgetAllRect_, static_cast<float>(S(4)),
                  btnPressed ? pal.controlFill : btnHover ? pal.controlFillHover : pal.controlFill, pal.controlStroke);
        ARGB btnColor = hasApps ? pal.text : pal.textTertiary;
        RECT iconRect = { forgetAllRect_.left + S(12), forgetAllRect_.top, forgetAllRect_.left + S(28),
                          forgetAllRect_.bottom };
        DrawGlyph(kIcoDelete, iconRect, Font(Face::Icon, S(14)), btnColor);
        DrawStr(L"Quên tất cả", { iconRect.right + S(6), forgetAllRect_.top, forgetAllRect_.right - S(8),
                                  forgetAllRect_.bottom },
                Font(Face::Text, S(13)), btnColor);

        // List card
        float radius = static_cast<float>(S(kRadius));
        FillRound(listCard_, radius, pal.card, pal.cardStroke);
        if (apps_.empty()) {
            int midY = (listCard_.top + listCard_.bottom) / 2;
            DrawStr(L"Chưa nhớ ứng dụng nào", { listCard_.left, midY - S(22), listCard_.right, midY },
                    Font(Face::Text, S(14), DWRITE_FONT_WEIGHT_SEMI_BOLD), pal.textSecondary, kCenter);
            DrawStr(L"Bật/tắt tiếng Việt khi đang dùng một app, Gõ Nhanh sẽ nhớ cho app đó",
                    { listCard_.left + S(16), midY + S(2), listCard_.right - S(16), midY + S(22) },
                    Font(Face::Text, S(12)), pal.textTertiary, kCenter);
            return;
        }

        PushClipRound(listCard_, radius);
        IDWriteTextFormat* nameFont = Font(Face::Text, S(14), DWRITE_FONT_WEIGHT_SEMI_BOLD);
        IDWriteTextFormat* noteFont = Font(Face::Text, S(12));
        int rowH = S(kRowH);
        for (int i = scrollPos_ / rowH; i < static_cast<int>(apps_.size()); i++) {
            RECT row = { listCard_.left, listCard_.top + i * rowH - scrollPos_, listCard_.right,
                         listCard_.top + (i + 1) * rowH - scrollPos_ };
            if (row.top >= listCard_.bottom) break;
            const auto& [app, enabled] = apps_[i];
            bool rowHovered = hover_.index == i &&
                              (hover_.kind == Hit::Row || hover_.kind == Hit::Toggle || hover_.kind == Hit::Forget);
            if (rowHovered) FillRectF(row, Lerp(pal.card, pal.cardHover, 0.6f));
            if (i > 0) FillRectF({ row.left + S(16), row.top, row.right - S(16), row.top + 1 }, pal.divider);
            int midY = (row.top + row.bottom) / 2;

            bool toggleHover = hover_.kind == Hit::Toggle && hover_.index == i;
            DrawToggle(row.left + S(16), midY - S(10), scale, enabled ? 1.0f : 0.0f, toggleHover,
                       toggleHover && pressed_ == hover_);

            int iconX = row.left + S(72);
            auto icon = icons_.find(app);
            if (icon != icons_.end()) DrawPixels(icon->second, iconPx_, iconX, midY - iconPx_ / 2);
            int tx = iconX + S(kIconSize) + S(10);
            std::wstring label = AppLabel(app);
            int nameW = (std::min)(MeasureStr(label.c_str(), nameFont), static_cast<int>(row.right - S(140) - tx));
            DrawStr(label.c_str(), { tx, row.top, tx + nameW + S(2), row.bottom }, nameFont,
                    enabled ? pal.text : pal.textSecondary);
            std::wstring note = enabled ? L"Tiếng Việt" : L"Tiếng Anh";
            if (_wcsicmp(app.c_str(), currentApp_.c_str()) == 0) note += L" · đang dùng";
            DrawStr(note.c_str(), { tx + nameW + S(10), row.top, row.right - S(60), row.bottom }, noteFont,
                    pal.textTertiary);

            RECT del = { row.right - S(16) - S(32), midY - S(16), row.right - S(16), midY + S(16) };
            bool delHover = hover_.kind == Hit::Forget && hover_.index == i;
            if (delHover) FillRound(del, static_cast<float>(S(4)), pal.controlFillHover);
            bool rowFocused = showFocus_ && focus_.index == i && focus_.kind != Hit::ForgetAll;
            if (rowHovered || rowFocused) {
                DrawGlyph(kIcoDelete, del, Font(Face::Icon, S(14)), delHover ? pal.danger : pal.textSecondary);
            }
        }
        PopClip();

        if (showFocus_ && GetFocus() == hwnd_ && focus_.kind != Hit::None) {
            DrawFocusRing(TargetRect(focus_), static_cast<float>(S(4)), scale);
        }

        RECT track, thumb;
        if (ScrollbarGeometry(track, thumb)) {
            bool active = draggingThumb_ || hover_.kind == Hit::Scrollbar;
            int w = active ? S(6) : S(3);
            RECT bar = { track.right - S(4) - w, thumb.top, track.right - S(4), thumb.bottom };
            FillRound(bar, w / 2.0f, active ? pal.textSecondary : pal.textTertiary);
        }
    });
}

// ===========================================================================
// Interaction
// ===========================================================================
PerAppDialog::HitResult PerAppDialog::HitTest(POINT pt) const {
    if (PtInRect(&forgetAllRect_, pt)) return apps_.empty() ? HitResult{} : HitResult{ Hit::ForgetAll, 0 };
    if (!PtInRect(&listCard_, pt)) return {};
    RECT track, thumb;
    if (ScrollbarGeometry(track, thumb) && pt.x >= track.left) return { Hit::Scrollbar, 0 };

    int index = (pt.y - listCard_.top + scrollPos_) / S(kRowH);
    if (index < 0 || index >= static_cast<int>(apps_.size())) return {};
    int midY = listCard_.top + index * S(kRowH) - scrollPos_ + S(kRowH) / 2;
    RECT del = { listCard_.right - S(16) - S(32), midY - S(16), listCard_.right - S(16), midY + S(16) };
    if (PtInRect(&del, pt)) return { Hit::Forget, index };
    if (pt.x < listCard_.left + S(64)) return { Hit::Toggle, index };
    return { Hit::Row, index };  // Clicking the name also switches the app
}

void PerAppDialog::Activate(const HitResult& hit) {
    switch (hit.kind) {
        case Hit::ForgetAll: ForgetAll(); break;
        case Hit::Toggle:
        case Hit::Row: ToggleApp(hit.index); break;
        case Hit::Forget: ForgetApp(hit.index); break;
        default: break;
    }
}

void PerAppDialog::ToggleApp(int index) {
    if (index < 0 || index >= static_cast<int>(apps_.size())) return;
    const std::wstring app = apps_[index].first;
    bool enabled = apps_[index].second;
    auto& perApp = PerAppMode::Instance();
    if (Settings::Instance().perApp && _wcsicmp(app.c_str(), perApp.CurrentApp().c_str()) == 0) {
        SetVietnameseEnabled(!enabled);  // The app in use: switch now (also saves it for the app)
    } else {
        perApp.SetAppState(app, !enabled);  // Applies next time that app comes to the front
    }
    Reload();
    SettingsWindow::Instance().Refresh();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void PerAppDialog::ForgetApp(int index) {
    if (index < 0 || index >= static_cast<int>(apps_.size())) return;
    PerAppMode::Instance().Forget(apps_[index].first);
    Reload();
    hover_ = {};
    SettingsWindow::Instance().Refresh();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void PerAppDialog::ForgetAll() {
    std::wstring text = L"Quên trạng thái đã nhớ của " + std::to_wstring(apps_.size()) +
                        L" ứng dụng? Các app sẽ theo trạng thái hiện tại cho đến khi bạn bật/tắt lại trong "
                        L"từng app.";
    if (MessageBoxW(hwnd_, text.c_str(), L"Gõ Nhanh", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    PerAppMode::Instance().ForgetAll();
    Reload();
    hover_ = {};
    SettingsWindow::Instance().Refresh();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// ===========================================================================
// Keyboard focus and screen readers (a11y::Source)
// ===========================================================================
std::vector<PerAppDialog::HitResult> PerAppDialog::FocusTargets() const {
    std::vector<HitResult> targets;
    if (!apps_.empty()) targets.push_back({ Hit::ForgetAll, 0 });
    for (int i = 0; i < static_cast<int>(apps_.size()); i++) {
        targets.push_back({ Hit::Toggle, i });
        targets.push_back({ Hit::Forget, i });
    }
    return targets;
}

RECT PerAppDialog::TargetRect(const HitResult& t) const {
    if (t.kind == Hit::ForgetAll) return forgetAllRect_;
    int top = listCard_.top + t.index * S(kRowH) - scrollPos_;
    int midY = top + S(kRowH) / 2;
    RECT del = { listCard_.right - S(16) - S(32), midY - S(16), listCard_.right - S(16), midY + S(16) };
    if (t.kind == Hit::Forget) return del;
    return { listCard_.left + S(4), top + S(4), del.left - S(4), top + S(kRowH) - S(4) };
}

int PerAppDialog::ItemCount() {
    return static_cast<int>(FocusTargets().size());
}

a11y::Item PerAppDialog::GetItem(int index) {
    a11y::Item item;
    auto targets = FocusTargets();
    if (index < 0 || index >= static_cast<int>(targets.size())) return item;
    const HitResult& t = targets[index];
    item.rect = TargetRect(t);
    if (t.kind == Hit::ForgetAll) {
        item.name = L"Quên tất cả ứng dụng";
    } else {
        const auto& [app, enabled] = apps_[t.index];
        if (t.kind == Hit::Toggle) {
            item.role = a11y::Role::CheckBox;
            item.checked = enabled;
            item.name = AppLabel(app) + L", gõ tiếng Việt";
            if (_wcsicmp(app.c_str(), currentApp_.c_str()) == 0) item.help = L"Đang dùng";
        } else {
            item.name = L"Quên " + AppLabel(app);
        }
    }
    return item;
}

uint64_t PerAppDialog::ItemKey(int index) {
    auto targets = FocusTargets();
    if (index < 0 || index >= static_cast<int>(targets.size())) return 0;
    const HitResult& t = targets[index];
    const int kind = static_cast<int>(t.kind);
    // A row's controls follow its app when another app is forgotten
    if (t.kind == Hit::ForgetAll) return a11y::KeyOf(kind, 0);
    return a11y::KeyOf(kind, apps_[t.index].first);
}

int PerAppDialog::FocusedItem() {
    auto targets = FocusTargets();
    for (size_t i = 0; i < targets.size(); i++) {
        if (targets[i] == focus_) return static_cast<int>(i);
    }
    return -1;
}

void PerAppDialog::FocusItem(int index) {
    auto targets = FocusTargets();
    if (index < 0 || index >= static_cast<int>(targets.size())) return;
    focus_ = targets[index];
    showFocus_ = true;
    if (focus_.kind != Hit::ForgetAll) {  // Keep the row in view
        int top = focus_.index * S(kRowH);
        int viewH = listCard_.bottom - listCard_.top;
        if (top < scrollPos_) ScrollTo(top);
        else if (top + S(kRowH) > scrollPos_ + viewH) ScrollTo(top + S(kRowH) - viewH);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    a11y::NotifyFocus(hwnd_, index);
}

void PerAppDialog::InvokeItem(int index) {
    auto targets = FocusTargets();
    if (index < 0 || index >= static_cast<int>(targets.size())) return;
    HitResult t = targets[index];
    Activate(t);
    // The list may have changed (an app forgotten): keep the focus at the same place if it can
    auto after = FocusTargets();
    if (after.empty()) {
        focus_ = {};
    } else if (t.kind == Hit::Toggle) {
        focus_ = t;
        a11y::NotifyToggled(hwnd_, index, apps_[t.index].second);
    } else {
        FocusItem((std::min)(index, static_cast<int>(after.size()) - 1));
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

LRESULT CALLBACK PerAppDialog::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    PerAppDialog* d = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        d = static_cast<PerAppDialog*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(d));
        d->hwnd_ = hwnd;
    } else {
        d = reinterpret_cast<PerAppDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!d) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            d->Paint(hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_ACTIVATE:
            // Apps may have been remembered or switched meanwhile (hotkey, tray, CLI)
            if (LOWORD(wParam) != WA_INACTIVE) {
                OwnWindowActivated();  // Text still being sent to the previous app stops here
                d->Reload();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;

        case WM_MOUSEMOVE: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            if (!d->trackingMouse_) {
                TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                d->trackingMouse_ = true;
            }
            if (d->draggingThumb_) {
                RECT track, thumb;
                if (d->ScrollbarGeometry(track, thumb)) {
                    int trackRange = (track.bottom - track.top) - (thumb.bottom - thumb.top);
                    int scrollRange = d->ListContentHeight() - (d->listCard_.bottom - d->listCard_.top);
                    if (trackRange > 0) {
                        d->ScrollTo(d->dragStartScroll_ + MulDiv(pt.y - d->dragStartY_, scrollRange, trackRange));
                    }
                }
                return 0;
            }
            HitResult hit = d->HitTest(pt);
            if (hit != d->hover_) {
                d->hover_ = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            d->trackingMouse_ = false;
            if (d->hover_.kind != Hit::None && !d->draggingThumb_) {
                d->hover_ = {};
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            HitResult hit = d->HitTest(pt);
            if (hit.kind == Hit::Scrollbar) {
                d->draggingThumb_ = true;
                d->dragStartY_ = pt.y;
                d->dragStartScroll_ = d->scrollPos_;
            }
            d->pressed_ = hit;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            HitResult pressed = d->pressed_;
            bool wasDragging = d->draggingThumb_;
            d->pressed_ = {};
            d->draggingThumb_ = false;
            ReleaseCapture();
            HitResult hit = d->HitTest(pt);
            d->hover_ = hit;
            if (!wasDragging && pressed.kind != Hit::None && hit == pressed) {
                d->focus_ = hit.kind == Hit::Row ? HitResult{ Hit::Toggle, hit.index } : hit;
                d->showFocus_ = false;  // The ring is for keyboard use
                d->Activate(hit);
                // Screen readers follow a clicked switch too
                const int index = d->focus_.kind == Hit::Toggle && GetFocus() == hwnd ? d->FocusedItem() : -1;
                if (index >= 0) {
                    a11y::NotifyFocus(hwnd, index);
                    a11y::NotifyToggled(hwnd, index, d->apps_[d->focus_.index].second);
                }
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_SETCURSOR:
            if (reinterpret_cast<HWND>(wParam) == hwnd && LOWORD(lParam) == HTCLIENT) {
                Hit k = d->hover_.kind;
                SetCursor(LoadCursor(nullptr, k != Hit::None && k != Hit::Scrollbar ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            d->ScrollTo(d->scrollPos_ - MulDiv(delta, d->S(kRowH) * 2, WHEEL_DELTA));
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            d->hover_ = d->HitTest(pt);
            return 0;
        }

        case WM_KEYDOWN: {
            // Delete forgets the focused app; Tab / arrows / Space / Enter: a11y::HandleKey
            int focused = d->FocusedItem();
            if (wParam == VK_DELETE && focused >= 0 && d->focus_.kind == Hit::Toggle) {
                d->InvokeItem(focused + 1);  // Its "Quên" button follows it
                return 0;
            }
            if (a11y::HandleKey(d, wParam)) return 0;
            if (wParam == VK_ESCAPE) d->Hide();
            return 0;
        }

        case WM_GETOBJECT:
            return a11y::OnGetObject(hwnd, wParam, lParam, d);

        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            InvalidateRect(hwnd, nullptr, FALSE);  // Focus ring
            break;

        case WM_SETTINGCHANGE:
            if (!lParam || wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") != 0) break;
            [[fallthrough]];
        case WM_DWMCOLORIZATIONCOLORCHANGED:
        case WM_FLUENT_THEME_CHANGED:
            InvalidatePalette();
            ConfigureWindowFrame(hwnd, false);
            InvalidateRect(hwnd, nullptr, FALSE);
            if (msg == WM_SETTINGCHANGE) break;
            return 0;

        case WM_DPICHANGED: {
            d->dpi_ = HIWORD(wParam);
            ClearDpiCaches();
            const RECT* r = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            d->Layout();
            d->Reload();  // Icons at the new size
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_CLOSE:
            d->Hide();
            return 0;

        case WM_DESTROY:
            // Destroyed with its owner (Settings); Show() recreates it
            a11y::Disconnect(hwnd);
            UnregisterThemeWindow(hwnd);
            d->hwnd_ = nullptr;
            d->visible_ = false;
            d->hover_ = {};
            d->pressed_ = {};
            d->trackingMouse_ = false;
            d->draggingThumb_ = false;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace gonhanh
