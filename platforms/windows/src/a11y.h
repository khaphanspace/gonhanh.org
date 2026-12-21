#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

// Keyboard focus and screen-reader support for the custom-painted windows (Settings, Bảng gõ
// tắt, Ứng dụng đã nhớ). Each window describes its interactive parts as a flat list of items;
// this module exposes them to UI Automation (Narrator, NVDA...) and gives a common keyboard model:
// Tab / Shift+Tab or the arrow keys move, Space / Enter activate.
namespace gonhanh::a11y {

enum class Role { Button, CheckBox, Link };

struct Item {
    std::wstring name;  // What a screen reader announces
    std::wstring help;  // Secondary text (the row's subtitle)
    Role role = Role::Button;
    bool checked = false;  // CheckBox only
    RECT rect = {};        // Client coordinates
};

class Source {
public:
    virtual ~Source() = default;
    virtual int ItemCount() = 0;
    virtual Item GetItem(int index) = 0;
    // Identity of the control at `index`, kept while items are added or removed around it (a
    // screen reader may hold on to an item), never 0. Includes the kind: a toggle and the delete
    // button of the same row differ.
    virtual uint64_t ItemKey(int index) = 0;
    virtual void InvokeItem(int index) = 0;  // Click / toggle
    virtual int FocusedItem() = 0;           // -1 when none
    virtual void FocusItem(int index) = 0;   // Move the keyboard focus (and show it)
};

// WM_GETOBJECT: hands UI Automation the provider for `hwnd` (created on first use)
LRESULT OnGetObject(HWND hwnd, WPARAM wParam, LPARAM lParam, Source* source);
// After the keyboard focus moved to `index`: screen readers announce it
void NotifyFocus(HWND hwnd, int index);
// After a CheckBox item changed (by keyboard, mouse or elsewhere)
void NotifyToggled(HWND hwnd, int index, bool checked);
// ItemKey helpers: a fixed control (kind + its number), or one tied to a name that keeps it when
// the list around it changes (a shortcut's trigger, an app)
uint64_t KeyOf(int kind, int index);
uint64_t KeyOf(int kind, const std::wstring& name);
// WM_DESTROY: drops the provider; later calls from screen readers fail cleanly
void Disconnect(HWND hwnd);

// Common keys. Returns true if handled: Tab/Shift+Tab and Up/Down/Left/Right move the focus
// (wrapping), Home/End jump, Space/Enter activate the focused item.
bool HandleKey(Source* source, WPARAM key);

}  // namespace gonhanh::a11y
