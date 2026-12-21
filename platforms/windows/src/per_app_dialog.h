#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "a11y.h"

namespace gonhanh {

// "Ứng dụng đã nhớ" window (opened from Settings): the apps per-app mode remembers, each with a
// Vietnamese on/off toggle and a forget button, plus "Quên tất cả". Same look as the shortcuts
// window; changes apply immediately.
class PerAppDialog : public a11y::Source {
public:
    static PerAppDialog& Instance();
    void Show(HWND owner = nullptr);
    void Hide();
    bool IsVisible() const { return visible_; }

private:
    PerAppDialog() = default;
    ~PerAppDialog() override;
    PerAppDialog(const PerAppDialog&) = delete;
    PerAppDialog& operator=(const PerAppDialog&) = delete;

    enum class Hit { None, ForgetAll, Toggle, Row, Forget, Scrollbar };
    struct HitResult {
        Hit kind = Hit::None;
        int index = -1;
        bool operator==(const HitResult& o) const { return kind == o.kind && index == o.index; }
        bool operator!=(const HitResult& o) const { return !(*this == o); }
    };

    void Create(HWND owner);
    void Layout();
    void Reload();  // Re-read the remembered apps
    int S(int logical) const;

    void Paint(HDC hdc);
    HitResult HitTest(POINT pt) const;
    void Activate(const HitResult& hit);
    void ToggleApp(int index);
    void ForgetApp(int index);
    void ForgetAll();

    // a11y::Source: "Quên tất cả", then per app its toggle and its forget button
    int ItemCount() override;
    a11y::Item GetItem(int index) override;
    uint64_t ItemKey(int index) override;
    void InvokeItem(int index) override;
    int FocusedItem() override;
    void FocusItem(int index) override;
    std::vector<HitResult> FocusTargets() const;
    RECT TargetRect(const HitResult& target) const;

    int ListContentHeight() const;
    void ScrollTo(int pos);
    bool ScrollbarGeometry(RECT& track, RECT& thumb) const;

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    HWND hwnd_ = nullptr;
    bool visible_ = false;
    UINT dpi_ = 96;
    int scrollPos_ = 0;

    std::vector<std::pair<std::wstring, bool>> apps_;  // exe name, Vietnamese on
    std::wstring currentApp_;
    std::unordered_map<std::wstring, std::vector<uint32_t>> icons_;  // exe name -> pixels
    int iconPx_ = 0;

    RECT forgetAllRect_ = {};
    RECT listCard_ = {};

    HitResult focus_;
    bool showFocus_ = false;
    HitResult hover_, pressed_;
    bool trackingMouse_ = false;
    bool draggingThumb_ = false;
    int dragStartY_ = 0;
    int dragStartScroll_ = 0;
};

}  // namespace gonhanh
