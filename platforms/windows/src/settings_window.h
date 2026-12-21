#pragma once
#include <windows.h>
#include <cstdint>
#include <vector>
#include "a11y.h"

namespace gonhanh {

// Settings window: fully custom-painted (DirectWrite), Windows 11 (Fluent) styled with a Mica
// backdrop where available. Laid out like the macOS app: a sidebar (logo, version, update status,
// then Cài đặt / Nâng cao / Giới thiệu at the bottom) and a scrollable page of grouped cards.
// "Nâng cao" is listed only while "Hiển thị cài đặt nâng cao" is on.
// Keyboard and screen readers: implements a11y::Source over the pages, rows and links.
class SettingsWindow : public a11y::Source {
public:
    static SettingsWindow& Instance();
    void Show();
    void Hide();
    bool IsVisible() const { return visible_; }
    // Settings changed elsewhere (tray, hotkey): animate toggles to the new state and repaint
    void Refresh();
    // Destroy the (hidden) window and release rendering resources; Show() recreates it
    void DestroyIfHidden();

private:
    SettingsWindow() = default;
    ~SettingsWindow() override;
    SettingsWindow(const SettingsWindow&) = delete;
    SettingsWindow& operator=(const SettingsWindow&) = delete;

    // Nav: sidebar page (index = Page). About page: Link = Ủng hộ / Báo lỗi / GitHub tiles,
    // Badge = Unikorn / J2TEAM, AuthorLink / CommunityLink in the credits line.
    enum class Hit {
        None, Row, Segment, Scrollbar, Nav, Link, Badge, AuthorLink, CommunityLink, UpdateBadge
    };
    struct HitResult {
        Hit kind = Hit::None;
        int index = -1;
        bool operator==(const HitResult& o) const { return kind == o.kind && index == o.index; }
        bool operator!=(const HitResult& o) const { return !(*this == o); }
    };

    void Create();
    void ApplyWindowTheme();
    void Layout();
    int S(int logical) const;  // Scale logical px to device px
    void SetPage(int page);

    // Painting (into a 32-bit buffer so Mica shows through transparent areas)
    void Paint(HDC hdc);
    void PaintSidebar();
    void PaintSettings();
    void PaintAbout();

    // Interaction
    HitResult HitTest(POINT pt) const;
    void Activate(const HitResult& hit);
    void ToggleRow(int row);
    void SetMethod(int method);
    void SetRunElevated(bool on);
    void OnUpdateBadge();
    void ChoosePerAppDefault(int row);
    void ConfirmUninstall();
    void OnElevateResult(bool started, DWORD error);
    void StopHotkeyRecording();
    void OnHotkeyRecorded(uint32_t combo);
    void StartUpdateCheck();
    void ScrollTo(int pos);
    bool ScrollbarGeometry(RECT& track, RECT& thumb) const;
    bool SyncToggleAnim(bool snap);  // returns true while any toggle is still moving

    // a11y::Source
    int ItemCount() override;
    a11y::Item GetItem(int index) override;
    uint64_t ItemKey(int index) override;
    void InvokeItem(int index) override;
    int FocusedItem() override;
    void FocusItem(int index) override;
    std::vector<HitResult> FocusTargets() const;  // Interactive parts in Tab order
    RECT TargetRect(const HitResult& target) const;  // Client coordinates

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    HWND hwnd_ = nullptr;
    bool visible_ = false;
    bool mica_ = false;  // Mica backdrop active (Windows 11 22H2+)
    UINT dpi_ = 96;

    int page_ = 0;  // Cài đặt, Nâng cao, Giới thiệu (kPage* in settings_window.cpp)

    // Page layout (content coordinates, i.e. before scrolling); rows of other pages stay empty
    std::vector<RECT> rowRects_;
    RECT segmentRects_[2] = {};
    int contentHeight_ = 0;
    int scrollPos_ = 0;

    // Toggle animation progress per row (0 = off, 1 = on)
    std::vector<float> toggleAnim_;
    // Telex/VNI selector pill position (0 = Telex, 1 = VNI)
    float methodAnim_ = 0.0f;

    // Hit rects in client coordinates (set while painting)
    RECT navRects_[3] = {};   // Sidebar pages (Nâng cao empty while hidden)
    RECT linkRects_[3] = {};  // About: Ủng hộ, Báo lỗi, GitHub
    RECT badgeRects_[2] = {}; // About: Unikorn, J2TEAM
    RECT authorLinkRect_ = {};
    RECT communityLinkRect_ = {};
    RECT updateBadgeRect_ = {};

    // Keyboard focus: the focused part, drawn with a focus ring after keyboard use only
    HitResult focus_;
    bool showFocus_ = false;

    // Mouse state
    HitResult hover_;
    HitResult pressed_;
    bool trackingMouse_ = false;
    bool draggingThumb_ = false;
    int dragStartY_ = 0;
    int dragStartScroll_ = 0;
};

} // namespace gonhanh
