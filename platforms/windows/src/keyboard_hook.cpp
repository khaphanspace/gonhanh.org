#include "keyboard_hook.h"
#include "rust_bridge.h"
#include "app_compat.h"
#include "resource.h"

namespace gonhanh {

static KeyboardHook* g_instance = nullptr;

// Every event we inject carries this tag, so the hook can tell our own output apart
// from keys injected by other software.
constexpr ULONG_PTR kSelfInjectTag = 0x474E4B48;  // "GNKH"

// Other software's injected keys are ignored, except in test mode (GONHANH_TEST_INPUT=1),
// which lets a script type into apps at any speed (platforms/windows/tools/typing-test.ps1).
static const bool g_acceptForeignInjected = [] {
    wchar_t value[4] = {};
    return GetEnvironmentVariableW(L"GONHANH_TEST_INPUT", value, 4) > 0 && value[0] == L'1';
}();

// Modifier and lock keys: they type nothing, so a replayed press is never dropped
static bool IsStateKey(DWORD vk) {
    switch (vk) {
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_MENU: case VK_LMENU: case VK_RMENU:
        case VK_LWIN: case VK_RWIN:
        case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
            return true;
        default:
            return false;
    }
}

// RAII guard for reentrancy protection
class ProcessingGuard {
    bool& flag_;
public:
    explicit ProcessingGuard(bool& flag) : flag_(flag) { flag_ = true; }
    ~ProcessingGuard() { flag_ = false; }
};

// ============================================================================
// TextInjector Implementation
// ============================================================================

namespace {

INPUT KeyInput(WORD vk, DWORD flags) {
    INPUT in = {};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.dwFlags = flags;
    return in;
}

INPUT UnicodeInput(WORD unit, DWORD flags) {
    INPUT in = {};
    in.type = INPUT_KEYBOARD;
    in.ki.wScan = unit;
    in.ki.dwFlags = KEYEVENTF_UNICODE | flags;
    return in;
}

bool NeedsPacing(const DetectionResult& d) {
    return d.method == InjectionMethod::Selection || d.method == InjectionMethod::EmptyCharPrefix ||
           d.timing.backspaceDelayUs || d.timing.waitDelayUs || d.timing.textDelayUs;
}

}  // namespace

TextInjector& TextInjector::Instance() {
    static TextInjector instance;
    return instance;
}

TextInjector::~TextInjector() {
    Shutdown();
}

void TextInjector::AppendBackspaces(std::vector<INPUT>& out, int count) {
    for (int i = 0; i < count; ++i) {
        out.push_back(KeyInput(VK_BACK, 0));
        out.push_back(KeyInput(VK_BACK, KEYEVENTF_KEYUP));
    }
}

void TextInjector::AppendSelectLeft(std::vector<INPUT>& out, int count) {
    // Shift+Left selects the characters to replace (address bars: Backspace may navigate back)
    out.push_back(KeyInput(VK_SHIFT, 0));
    for (int i = 0; i < count; ++i) {
        out.push_back(KeyInput(VK_LEFT, KEYEVENTF_EXTENDEDKEY));
        out.push_back(KeyInput(VK_LEFT, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP));
    }
    out.push_back(KeyInput(VK_SHIFT, KEYEVENTF_KEYUP));
}

void TextInjector::AppendText(std::vector<INPUT>& out, const uint32_t* chars, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        uint32_t cp = chars[i];
        if (cp <= 0xFFFF) {
            out.push_back(UnicodeInput(static_cast<WORD>(cp), 0));
            out.push_back(UnicodeInput(static_cast<WORD>(cp), KEYEVENTF_KEYUP));
        } else {
            // Supplementary plane: surrogate pair
            cp -= 0x10000;
            WORD high = static_cast<WORD>(0xD800 + (cp >> 10));
            WORD low = static_cast<WORD>(0xDC00 + (cp & 0x3FF));
            out.push_back(UnicodeInput(high, 0));
            out.push_back(UnicodeInput(high, KEYEVENTF_KEYUP));
            out.push_back(UnicodeInput(low, 0));
            out.push_back(UnicodeInput(low, KEYEVENTF_KEYUP));
        }
    }
}

void TextInjector::Send(std::vector<INPUT>& inputs) {
    if (!inputs.empty()) {
        for (auto& in : inputs) in.ki.dwExtraInfo = kSelfInjectTag;
        SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
        inputs.clear();
    }
}

void TextInjector::WaitMicroseconds(uint32_t us) {
    if (us == 0) return;
    if (us >= 2000) {
        Sleep(us / 1000);
        return;
    }
    // Short waits: spin on the worker thread (Sleep has ~1-15 ms granularity)
    LARGE_INTEGER freq, start, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    const LONGLONG target = static_cast<LONGLONG>(us) * freq.QuadPart / 1000000;
    do {
        YieldProcessor();
        QueryPerformanceCounter(&now);
    } while (now.QuadPart - start.QuadPart < target);
}

void TextInjector::Inject(int backspaceCount, const uint32_t* chars, uint8_t charCount) {
    if (backspaceCount < 0) return;  // Engine sends up to 255 (u8), e.g. long shortcut triggers
    DetectionResult detection = AppCompat::Instance().GetInjectionMethod();

    if (!Busy() && !NeedsPacing(detection)) {
        // Fast path: one atomic burst, sent before the hook returns (no thread hop, no waits)
        std::vector<INPUT> inputs;
        inputs.reserve(static_cast<size_t>(backspaceCount) * 2 + static_cast<size_t>(charCount) * 4);
        AppendBackspaces(inputs, backspaceCount);
        AppendText(inputs, chars, charCount);
        Send(inputs);
        return;
    }

    Job job;
    job.kind = Job::Kind::Text;
    job.backspaces = backspaceCount;
    job.chars.assign(chars, chars + charCount);
    job.method = detection.method;
    job.timing = detection.timing;
    job.prefixOutsidePageOnly = detection.prefixOutsidePageOnly;
    job.generation = generation_.load(std::memory_order_acquire);
    Enqueue(std::move(job));
}

void TextInjector::CancelPendingText() {
    generation_.fetch_add(1, std::memory_order_acq_rel);
}

void TextInjector::ReplayKey(const KBDLLHOOKSTRUCT& key, bool keyUp) {
    Job job;
    job.kind = Job::Kind::Key;
    job.key = key;
    job.keyUp = keyUp;
    job.generation = generation_.load(std::memory_order_acquire);
    if (key.vkCode == VK_CAPITAL && !keyUp) {
        pendingCaps_.fetch_add(1, std::memory_order_acq_rel);
    }
    Enqueue(std::move(job));
}

void TextInjector::Enqueue(Job job) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return;
    if (!worker_.joinable()) {
        worker_ = std::thread(&TextInjector::WorkerLoop, this);
    }
    pending_.fetch_add(1, std::memory_order_acq_rel);
    queue_.push_back(std::move(job));
    cv_.notify_one();
}

void TextInjector::WorkerLoop() {
    // For AppCompat::FocusInWebPage (MSAA calls into the browser); lives as long as the thread
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_ && queue_.empty()) return;
            job = std::move(queue_.front());
            queue_.pop_front();
        }
        Run(job);
        if (job.kind == Job::Kind::Key && job.key.vkCode == VK_CAPITAL && !job.keyUp) {
            pendingCaps_.fetch_sub(1, std::memory_order_acq_rel);
        }
        pending_.fetch_sub(1, std::memory_order_acq_rel);
    }
}

void TextInjector::Run(const Job& job) {
    std::vector<INPUT> inputs;

    if (job.kind == Job::Kind::Key) {
        // A key pressed before focus moved was meant for the previous field or app: drop it
        // rather than type it (or send Enter) into the new one. Key-ups, modifiers and lock
        // keys still go through so no key stays stuck down and the lock state matches.
        if (!job.keyUp && !IsStateKey(job.key.vkCode) &&
            generation_.load(std::memory_order_acquire) != job.generation) {
            return;
        }
        INPUT in = {};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = static_cast<WORD>(job.key.vkCode);
        in.ki.wScan = static_cast<WORD>(job.key.scanCode);
        in.ki.dwFlags = (job.keyUp ? KEYEVENTF_KEYUP : 0) |
                        ((job.key.flags & LLKHF_EXTENDED) ? KEYEVENTF_EXTENDEDKEY : 0);
        inputs.push_back(in);
        Send(inputs);
        return;
    }

    // Text for a window that lost the foreground is dropped, also midway through a paced job:
    // SendInput goes to whatever window is in front now.
    auto cancelled = [&] { return generation_.load(std::memory_order_acquire) != job.generation; };
    if (cancelled()) return;

    const InjectionTiming& t = job.timing;
    int backspaces = job.backspaces;
    if (backspaces > 0 && job.method == InjectionMethod::EmptyCharPrefix &&
        (!job.prefixOutsidePageOnly || !AppCompat::FocusInWebPage())) {
        // FocusInWebPage calls into the browser and can take a while: focus may have moved meanwhile
        if (cancelled()) return;
        // Replaces a selected autocomplete suggestion (address bars); one more Backspace removes it
        const uint32_t emptyChar = 0x202F;
        AppendText(inputs, &emptyChar, 1);
        Send(inputs);
        WaitMicroseconds(t.backspaceDelayUs ? t.backspaceDelayUs : 1000);
        if (cancelled()) return;
        ++backspaces;
    }
    if (backspaces > 0) {
        if (job.method == InjectionMethod::Selection) {
            AppendSelectLeft(inputs, backspaces);
            Send(inputs);
        } else if (t.backspaceDelayUs == 0) {
            AppendBackspaces(inputs, backspaces);
            Send(inputs);
        } else {
            for (int i = 0; i < backspaces; ++i) {
                if (cancelled()) return;
                AppendBackspaces(inputs, 1);
                Send(inputs);
                if (i + 1 < backspaces) WaitMicroseconds(t.backspaceDelayUs);
            }
        }
        WaitMicroseconds(t.waitDelayUs);
        if (cancelled()) return;
    }

    if (t.textDelayUs == 0) {
        AppendText(inputs, job.chars.data(), job.chars.size());
        Send(inputs);
    } else {
        for (size_t i = 0; i < job.chars.size(); ++i) {
            if (cancelled()) return;
            AppendText(inputs, &job.chars[i], 1);
            Send(inputs);
            if (i + 1 < job.chars.size()) WaitMicroseconds(t.textDelayUs);
        }
    }
}

void TextInjector::Shutdown() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

// ============================================================================
// KeyboardHook Implementation
// ============================================================================

// VK→macOS keycode mapping verified against core/src/data/keys.rs
static uint16_t VkToMacKeycode(DWORD vk) {
    // Letters A-Z
    static const uint16_t letters[] = {
        0x00, 0x0B, 0x08, 0x02, 0x0E, 0x03, 0x05, 0x04, // A-H
        0x22, 0x26, 0x28, 0x25, 0x2E, 0x2D, 0x1F, 0x23, // I-P
        0x0C, 0x0F, 0x01, 0x11, 0x20, 0x09, 0x0D, 0x07, // Q-X
        0x10, 0x06                                       // Y-Z
    };
    if (vk >= 'A' && vk <= 'Z') {
        return letters[vk - 'A'];
    }

    // Numbers 0-9
    static const uint16_t numbers[] = {
        0x1D, 0x12, 0x13, 0x14, 0x15, 0x17, 0x16, 0x1A, 0x1C, 0x19
    };
    if (vk >= '0' && vk <= '9') {
        return numbers[vk - '0'];
    }

    // Special keys
    switch (vk) {
        case VK_SPACE: return 0x31;
        case VK_RETURN: return 0x24;
        case VK_BACK: return 0x33;
        case VK_ESCAPE: return 0x35;
        case VK_OEM_4: return 0x21;  // [ key
        case VK_OEM_6: return 0x1E;  // ] key
        default: return 0xFF;  // Unknown
    }
}

// Singleton getter
KeyboardHook& KeyboardHook::Instance() {
    static KeyboardHook instance;
    g_instance = &instance;
    return instance;
}

KeyboardHook::~KeyboardHook() {
    Uninstall();
}

bool KeyboardHook::Install() {
    if (hook_) return true;

    modifiers_ = 0;
    if (GetAsyncKeyState(VK_LSHIFT) & 0x8000) modifiers_ |= kLShift;
    if (GetAsyncKeyState(VK_RSHIFT) & 0x8000) modifiers_ |= kRShift;
    if (GetAsyncKeyState(VK_LCONTROL) & 0x8000) modifiers_ |= kLCtrl;
    if (GetAsyncKeyState(VK_RCONTROL) & 0x8000) modifiers_ |= kRCtrl;
    if (GetAsyncKeyState(VK_LMENU) & 0x8000) modifiers_ |= kLAlt;
    if (GetAsyncKeyState(VK_RMENU) & 0x8000) modifiers_ |= kRAlt;
    if (GetAsyncKeyState(VK_LWIN) & 0x8000) modifiers_ |= kLWin;
    if (GetAsyncKeyState(VK_RWIN) & 0x8000) modifiers_ |= kRWin;

    hook_ = SetWindowsHookEx(
        WH_KEYBOARD_LL,
        LowLevelKeyboardProc,
        GetModuleHandle(NULL),
        0
    );

    return hook_ != nullptr;
}

void KeyboardHook::SetHotkey(uint32_t hotkey) {
    hotkey_.store(hotkey, std::memory_order_relaxed);
    // The keyboard hook doesn't see the mouse: a modifier-only hotkey such as Ctrl+Shift would
    // fire after Ctrl+Shift+click (extend a selection). Watch mouse buttons only while one is set.
    const bool wantMouse = hotkey::Vk(hotkey) == 0;
    if (wantMouse && !mouseHook_) {
        mouseHook_ = SetWindowsHookEx(WH_MOUSE_LL, LowLevelMouseProc, GetModuleHandle(NULL), 0);
    } else if (!wantMouse && mouseHook_) {
        UnhookWindowsHookEx(mouseHook_);
        mouseHook_ = nullptr;
    }
}

LRESULT CALLBACK KeyboardHook::LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_instance) {
        switch (wParam) {
            case WM_LBUTTONDOWN:
            case WM_RBUTTONDOWN:
            case WM_MBUTTONDOWN:
            case WM_XBUTTONDOWN:
            case WM_MOUSEWHEEL:
            case WM_MOUSEHWHEEL:
                g_instance->tapClean_ = false;  // Same thread as the keyboard hook
                break;
        }
    }
    return CallNextHookEx(NULL, nCode, wParam, lParam);
}

void KeyboardHook::Uninstall() {
    if (mouseHook_) {
        UnhookWindowsHookEx(mouseHook_);
        mouseHook_ = nullptr;
    }
    if (hook_) {
        UnhookWindowsHookEx(hook_);
        hook_ = nullptr;
        // Flush queued input, stop the worker. Only when a hook was installed: ~KeyboardHook
        // calls Uninstall() again at static destruction, after the TextInjector (constructed
        // later, so destroyed earlier) is gone.
        TextInjector::Instance().Shutdown();
    }
}

uint8_t KeyboardHook::ModifierBit(DWORD vk) {
    switch (vk) {
        // Physical keys always come with a side; another tool may inject the generic code
        case VK_SHIFT:
        case VK_LSHIFT: return kLShift;
        case VK_RSHIFT: return kRShift;
        case VK_CONTROL:
        case VK_LCONTROL: return kLCtrl;
        case VK_RCONTROL: return kRCtrl;
        case VK_MENU:
        case VK_LMENU: return kLAlt;
        case VK_RMENU: return kRAlt;
        case VK_LWIN: return kLWin;
        case VK_RWIN: return kRWin;
        default: return 0;
    }
}

void KeyboardHook::TrackModifiers(const KBDLLHOOKSTRUCT& kb, bool keyDown) {
    const uint8_t bit = ModifierBit(kb.vkCode);
    if (!bit) return;
    if (keyDown) {
        modifiers_ |= bit;
    } else {
        modifiers_ &= static_cast<uint8_t>(~bit);
    }
}

uint32_t KeyboardHook::CurrentMods() const {
    uint32_t mods = 0;
    if (modifiers_ & (kLCtrl | kRCtrl)) mods |= hotkey::kCtrl;
    if (modifiers_ & (kLAlt | kRAlt)) mods |= hotkey::kAlt;
    if (modifiers_ & (kLShift | kRShift)) mods |= hotkey::kShift;
    if (modifiers_ & (kLWin | kRWin)) mods |= hotkey::kWin;
    return mods;
}

void KeyboardHook::StartRecording(HWND hwnd) {
    recordPeak_ = 0;
    recordHeld_ = modifiers_;  // Same thread as the hook (the UI thread installed it)
    recordHwnd_.store(hwnd, std::memory_order_release);
}

// While recording, every key event is swallowed (also Win, so the Start menu doesn't open).
// Esc cancels, Backspace restores the default; a modifier-only combination is taken when all
// its keys are released.
void KeyboardHook::RecordKey(HWND target, DWORD vk, bool keyDown, bool isModifier, uint32_t mods) {
    uint32_t combo = 0;
    if (keyDown) {
        if (isModifier) {
            // The largest set held at one time, not the union of everything pressed: holding
            // Ctrl while tapping Shift, then Alt, must not record Ctrl+Alt+Shift
            if (hotkey::ModCount(mods) > hotkey::ModCount(recordPeak_)) recordPeak_ = mods;
            return;
        }
        if (vk == VK_ESCAPE && mods == 0) {
            combo = 0;
        } else if (vk == VK_BACK && mods == 0) {
            combo = hotkey::kDefault;
        } else {
            combo = (vk & 0xFFFF) | mods;
        }
    } else {
        if (!isModifier || mods != 0) return;  // Wait until every modifier is up
        uint32_t peak = recordPeak_;
        recordPeak_ = 0;
        if (hotkey::ModCount(peak) < 2) return;  // A lone modifier: keep waiting
        combo = peak;
    }
    recordHwnd_.store(nullptr, std::memory_order_release);
    PostMessageW(target, WM_HOTKEY_RECORDED, combo, 0);
}

void KeyboardHook::PostToggle() {
    // Let the main loop do the switch (saves settings, updates tray/UI); keep the hook fast
    if (notifyHwnd_) {
        PostMessageW(notifyHwnd_, WM_TOGGLE_IME, 0, 0);
    } else {
        Toggle();
    }
}

void KeyboardHook::Toggle() {
    enabled_ = !enabled_;
}

void KeyboardHook::SetEnabled(bool enabled) {
    enabled_ = enabled;
}

// Hook callback
LRESULT CALLBACK KeyboardHook::LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION) {
        return CallNextHookEx(NULL, nCode, wParam, lParam);
    }

    auto* kb = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);

    if (!g_instance) return CallNextHookEx(NULL, nCode, wParam, lParam);
    const bool keyDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);

    // Ignore injected events: always our own output and replays (prevents loops), and other
    // software's unless test mode is on. A modifier another tool injects (CapsLock remapped to
    // Ctrl by PowerToys or AutoHotkey) still changes what the next physical key means, so the
    // tracked state follows it: remapped Ctrl+S after "a" must stay Save, not become "á".
    if (kb->flags & LLKHF_INJECTED) {
        const bool ours = kb->dwExtraInfo == kSelfInjectTag;
        if (ours || !g_acceptForeignInjected) {
            if (!ours) {
                g_instance->TrackModifiers(*kb, keyDown);  // Ours were tracked when typed
                // Paced output still being sent: the modifier must wait behind it like a
                // physical one, or the remaining Backspaces go out as Ctrl+Backspace (whole words)
                TextInjector& injector = TextInjector::Instance();
                if (hotkey::IsModifierVk(kb->vkCode) && injector.Busy()) {
                    injector.ReplayKey(*kb, !keyDown);
                    return 1;
                }
            }
            return CallNextHookEx(NULL, nCode, wParam, lParam);
        }
    }
    const uint32_t modsBefore = g_instance->CurrentMods();
    g_instance->TrackModifiers(*kb, keyDown);
    const uint32_t mods = g_instance->CurrentMods();
    const bool isModifier = hotkey::IsModifierVk(kb->vkCode);

    // Settings is recording a new toggle hotkey: the keys go to it, not to the app
    if (HWND target = g_instance->recordHwnd_.load(std::memory_order_acquire)) {
        g_instance->RecordKey(target, kb->vkCode, keyDown, isModifier, mods);
        // A modifier already held when recording began (Shift+Enter on the hotkey row): the app
        // got its key-down, so let its key-up through or Windows keeps it pressed afterwards
        const uint8_t bit = ModifierBit(kb->vkCode);
        if (!keyDown && bit && (g_instance->recordHeld_ & bit)) {
            g_instance->recordHeld_ &= static_cast<uint8_t>(~bit);
            return CallNextHookEx(NULL, nCode, wParam, lParam);
        }
        if (keyDown && bit) g_instance->recordHeld_ &= static_cast<uint8_t>(~bit);  // Pressed again: swallowed
        return 1;
    }

    // Modifier-only hotkey (e.g. Ctrl+Shift): fires when one of its keys is released while they
    // are all held together, with no other key or modifier pressed since all modifiers were up.
    // The keys themselves pass through.
    const uint32_t hk = g_instance->hotkey_.load(std::memory_order_relaxed);
    if (hotkey::Vk(hk) == 0) {
        const uint32_t chord = hotkey::Mods(hk);
        if (isModifier && keyDown) {
            if (modsBefore == 0) g_instance->tapClean_ = true;
            if (mods & ~chord) g_instance->tapClean_ = false;  // A modifier outside the chord
        } else if (keyDown) {
            g_instance->tapClean_ = false;
        } else if (isModifier && g_instance->tapClean_ && modsBefore == chord) {
            g_instance->tapClean_ = false;
            g_instance->PostToggle();
        }
    }

    // Every key the engine doesn't transform goes through here. While paced output for a slow
    // app is still being sent, later keys must not overtake it: queue them for replay instead.
    TextInjector& injector = TextInjector::Instance();
    auto passThrough = [&]() -> LRESULT {
        if (injector.Busy()) {
            injector.ReplayKey(*kb, !keyDown);
            return 1;
        }
        return CallNextHookEx(NULL, nCode, wParam, lParam);
    };

    // Only key down events are processed by the engine
    if (!keyDown) {
        return passThrough();
    }

    // Toggle hotkey with a key (default Ctrl+Space), checked BEFORE the enabled check. The
    // modifiers must match exactly, so Ctrl+Shift+Space stays the app's.
    if (hotkey::Vk(hk) != 0 && kb->vkCode == hotkey::Vk(hk) && mods == hotkey::Mods(hk)) {
        g_instance->PostToggle();
        return 1;  // Suppress key
    }

    // Pass through if disabled
    if (!g_instance->enabled_) {
        return passThrough();
    }

    // Reentrancy guard
    if (g_instance->processing_) {
        return passThrough();
    }

    // Word tracking for restore functionality
    bool isWordBoundary = (kb->vkCode == VK_SPACE ||
                           kb->vkCode == VK_RETURN ||
                           kb->vkCode == VK_TAB ||
                           (kb->vkCode >= VK_OEM_1 && kb->vkCode <= VK_OEM_3) ||  // ;=,-./`
                           (kb->vkCode >= VK_OEM_4 && kb->vkCode <= VK_OEM_7));   // [\]'

    if (isWordBoundary && !g_instance->currentWord_.empty()) {
        // Save completed word and mark as after space
        g_instance->lastWord_ = g_instance->currentWord_;
        g_instance->currentWord_.clear();
        g_instance->afterSpace_ = true;
    } else if (kb->vkCode == VK_BACK) {
        // Handle backspace - check if we should restore word
        if (g_instance->afterSpace_ && g_instance->currentWord_.empty() && !g_instance->lastWord_.empty()) {
            // Backspace right after completing a word - restore it
            std::string utf8Word = Utf16ToUtf8(g_instance->lastWord_);
            if (!utf8Word.empty()) {
                ime_restore_word(utf8Word.c_str());
            }
            g_instance->afterSpace_ = false;
        } else if (!g_instance->currentWord_.empty()) {
            // Remove last character from current word
            g_instance->currentWord_.pop_back();
        }
        g_instance->afterSpace_ = false;
    } else if (kb->vkCode >= 'A' && kb->vkCode <= 'Z') {
        // Track letter for current word
        g_instance->afterSpace_ = false;
        // Note: actual character will be tracked after engine processes it
    } else {
        g_instance->afterSpace_ = false;
    }

    // Convert VK to macOS keycode
    uint16_t keycode = VkToMacKeycode(kb->vkCode);
    if (keycode == 0xFF) {
        return passThrough();  // Unknown key
    }

    // Modifier states. Caps Lock presses still waiting in the replay queue haven't toggled
    // the system state yet, so account for them.
    bool caps = ((GetKeyState(VK_CAPITAL) & 0x0001) != 0) != ((injector.PendingCapsToggles() & 1) != 0);
    // Ctrl, Alt (Alt+S, menus) and Win (Win+S) combinations bypass the engine, which then
    // clears its word: "a" then Alt+S must not become "á" and swallow the app's shortcut
    bool ctrl = g_instance->ShortcutModifierDown() || (kb->flags & LLKHF_ALTDOWN) != 0;
    bool shift = g_instance->ShiftDown();
    // For letters the engine's `caps` means "uppercase", as on macOS and Linux: Shift XOR Caps Lock
    // (Shift+A with Caps Lock on types "a"). Caps Lock alone missed Shift, so Shift+A, R gave
    // "ả" instead of "Ả".
    if (kb->vkCode >= 'A' && kb->vkCode <= 'Z') caps = caps != shift;

    // Call Rust engine with RAII reentrancy guard
    ProcessingGuard guard(g_instance->processing_);
    ImeResultGuard result(ime_key_ext(keycode, caps, ctrl, shift));

    if (!result) {
        return passThrough();
    }

    // Check if engine wants to transform
    if (result->action == 0) {  // Pass through
        return passThrough();
    }

    // Log transform for debugging
#ifdef _DEBUG
    wchar_t logBuf[256];
    swprintf_s(logBuf, L"[HOOK] VK=0x%02X keycode=%d backspace=%d count=%d chars=",
               kb->vkCode, keycode, result->backspace, result->count);
    std::wstring logMsg(logBuf);
    for (uint8_t i = 0; i < result->count; ++i) {
        wchar_t charBuf[16];
        swprintf_s(charBuf, L"U+%04X ", result->chars[i]);
        logMsg += charBuf;
    }
    OutputDebugStringW(logMsg.c_str());
#endif

    // Use TextInjector for app-aware text injection
    TextInjector::Instance().Inject(result->backspace, result->chars, result->count);

    // Update word tracking with output characters
    if (result->count > 0) {
        std::wstring output = Utf32ToUtf16(result->chars, result->count);
        // If there were backspaces, adjust currentWord_ accordingly
        if (result->backspace > 0 && !g_instance->currentWord_.empty()) {
            size_t removeCount = (std::min)(static_cast<size_t>(result->backspace),
                                            g_instance->currentWord_.size());
            g_instance->currentWord_.erase(g_instance->currentWord_.size() - removeCount);
        }
        g_instance->currentWord_ += output;
    }

    return 1;  // Suppress original keystroke
}

} // namespace gonhanh
