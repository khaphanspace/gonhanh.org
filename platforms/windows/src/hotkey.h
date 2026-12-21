#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

// The Vietnamese/English toggle hotkey, packed in one DWORD (registry "ToggleHotkey"):
// bits 0-15 the virtual key, bits 16-19 the modifiers. A virtual key of 0 is a modifier-only
// hotkey such as Ctrl+Shift, which fires when those modifiers are pressed together and released
// with no other key in between.
namespace gonhanh::hotkey {

inline constexpr uint32_t kCtrl = 1u << 16;
inline constexpr uint32_t kAlt = 1u << 17;
inline constexpr uint32_t kShift = 1u << 18;
inline constexpr uint32_t kWin = 1u << 19;
inline constexpr uint32_t kModMask = kCtrl | kAlt | kShift | kWin;
inline constexpr uint32_t kDefault = VK_SPACE | kCtrl;

inline uint32_t Vk(uint32_t h) { return h & 0xFFFF; }
inline uint32_t Mods(uint32_t h) { return h & kModMask; }

inline int ModCount(uint32_t h) {
    uint32_t m = Mods(h);
    return ((m & kCtrl) != 0) + ((m & kAlt) != 0) + ((m & kShift) != 0) + ((m & kWin) != 0);
}

inline bool IsModifierVk(uint32_t vk) {
    switch (vk) {
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_MENU: case VK_LMENU: case VK_RMENU:
        case VK_LWIN: case VK_RWIN:
            return true;
        default:
            return false;
    }
}

// A key needs Ctrl, Alt or Win (Shift+letter is typing); a modifier-only hotkey needs two
// modifiers (a lone Ctrl or Shift tap happens all the time).
inline bool IsValid(uint32_t h) {
    if ((h & ~(kModMask | 0xFFFFu)) != 0) return false;
    uint32_t vk = Vk(h);
    if (vk == 0) return ModCount(h) >= 2;
    if (IsModifierVk(vk)) return false;
    return (Mods(h) & (kCtrl | kAlt | kWin)) != 0;
}

inline std::wstring KeyName(uint32_t vk) {
    switch (vk) {
        case VK_SPACE: return L"Space";
        case VK_TAB: return L"Tab";
        case VK_RETURN: return L"Enter";
        case VK_BACK: return L"Backspace";
        case VK_OEM_3: return L"`";
        default: break;
    }
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return L"F" + std::to_wstring(vk - VK_F1 + 1);
    UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    wchar_t name[64] = {};
    LONG lparam = static_cast<LONG>(scan << 16);
    switch (vk) {  // Keys that share a scan code with the numeric keypad
        case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
            lparam |= 1 << 24;
            break;
    }
    if (scan && GetKeyNameTextW(lparam, name, 64) > 0) return name;
    wchar_t hex[8] = {};
    swprintf_s(hex, L"0x%02X", vk);  // Virtual-key code, as Windows documents it
    return hex;
}

// {"Ctrl", "Shift", "Space"}: one entry per key cap, modifiers first
inline std::vector<std::wstring> Parts(uint32_t h) {
    std::vector<std::wstring> parts;
    if (h & kCtrl) parts.push_back(L"Ctrl");
    if (h & kAlt) parts.push_back(L"Alt");
    if (h & kShift) parts.push_back(L"Shift");
    if (h & kWin) parts.push_back(L"Win");
    if (Vk(h)) parts.push_back(KeyName(Vk(h)));
    return parts;
}

// Why a valid hotkey may still be a poor choice, "" if none. GoNhanh's keyboard hook takes the
// keys first, so whatever else used them stops working.
inline std::wstring ConflictWarning(uint32_t h) {
    const uint32_t vk = Vk(h);
    const uint32_t m = Mods(h);
    if (vk == 0) {
        // Windows switches input language / keyboard layout with Alt+Shift or Ctrl+Shift when more
        // than one is installed. HKCU\Keyboard Layout\Toggle: 1 = Alt+Shift, 2 = Ctrl+Shift, 3 = none.
        if ((m == (kAlt | kShift) || m == (kCtrl | kShift)) && GetKeyboardLayoutList(0, nullptr) > 1) {
            auto read = [](const wchar_t* name, int fallback) {
                wchar_t v[8] = {};
                DWORD size = sizeof(v);
                return RegGetValueW(HKEY_CURRENT_USER, L"Keyboard Layout\\Toggle", name, RRF_RT_REG_SZ, nullptr, v,
                                    &size) == ERROR_SUCCESS ? _wtoi(v) : fallback;
            };
            int language = read(L"Language Hotkey", read(L"Hotkey", 1));
            int layout = read(L"Layout Hotkey", 2);
            int mine = m == (kAlt | kShift) ? 1 : 2;
            if (language == mine || layout == mine) return L"Trùng phím đổi ngôn ngữ của Windows";
        }
        return {};
    }
    if (m == kWin && vk == VK_SPACE) return L"Trùng phím đổi ngôn ngữ của Windows";
    if (m & kWin) return L"Phím Win thường là phím tắt Windows";
    if (m == kAlt && (vk == VK_TAB || vk == VK_F4 || vk == VK_SPACE || vk == VK_ESCAPE)) {
        return L"Trùng phím tắt hệ thống của Windows";
    }
    if ((m == kCtrl || m == (kCtrl | kShift)) && vk == VK_ESCAPE) return L"Trùng phím tắt hệ thống của Windows";
    // A global hotkey another app registered (RegisterHotKey fails for a combination in use)
    UINT mods = MOD_NOREPEAT | ((m & kCtrl) ? MOD_CONTROL : 0) | ((m & kAlt) ? MOD_ALT : 0) |
                ((m & kShift) ? MOD_SHIFT : 0);
    constexpr int kProbeId = 0xBFFF;
    if (RegisterHotKey(nullptr, kProbeId, mods, vk)) {
        UnregisterHotKey(nullptr, kProbeId);
    } else if (GetLastError() == ERROR_HOTKEY_ALREADY_REGISTERED) {
        return L"Đang là phím tắt của app khác";
    }
    return {};
}

inline std::wstring ToString(uint32_t h) {
    std::wstring s;
    for (const auto& p : Parts(h)) s += (s.empty() ? L"" : L"+") + p;
    return s;
}

}  // namespace gonhanh::hotkey
