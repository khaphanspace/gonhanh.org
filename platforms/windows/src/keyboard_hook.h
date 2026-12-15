#pragma once
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "app_compat.h"
#include "hotkey.h"

namespace gonhanh {

// Sends the engine's output (backspaces + Unicode text) to the focused app.
//
// The low-level keyboard hook must return quickly: Windows silently removes hooks that keep
// exceeding LowLevelHooksTimeout, and every microsecond spent there is typing latency.
//  - Apps that accept a burst of input (the default) get everything in ONE SendInput call,
//    synchronously from the hook, with no delays.
//  - Apps that need paced input (terminals, VS Code/Electron) are served by a worker thread.
//    While that work is pending, the hook swallows later key events and queues them here to be
//    replayed after it, so the app still sees keys in the order the user typed them.
class TextInjector {
public:
    static TextInjector& Instance();

    // From the hook thread, after the engine produced output for a key
    void Inject(int backspaceCount, const uint32_t* chars, uint8_t charCount);

    // True while queued work hasn't been sent yet (hook must then queue keys via ReplayKey)
    bool Busy() const { return pending_.load(std::memory_order_acquire) > 0; }

    // Queue an original key event to be re-sent after the pending work (hook thread only)
    void ReplayKey(const KBDLLHOOKSTRUCT& key, bool keyUp);

    // Swallowed-but-not-yet-replayed Caps Lock presses (to keep the Caps state the engine sees right)
    int PendingCapsToggles() const { return pendingCaps_.load(std::memory_order_acquire); }

    // Focus moved: drop queued and in-progress text output, and key presses queued before now
    // (key-ups, modifiers and lock keys are still replayed so nothing stays stuck down).
    void CancelPendingText();

    void Shutdown();

private:
    TextInjector() = default;
    ~TextInjector();
    TextInjector(const TextInjector&) = delete;
    TextInjector& operator=(const TextInjector&) = delete;

    struct Job {
        enum class Kind { Text, Key } kind = Kind::Text;
        // Text
        int backspaces = 0;
        std::vector<uint32_t> chars;
        InjectionMethod method = InjectionMethod::Fast;
        InjectionTiming timing;
        bool prefixOutsidePageOnly = false;  // DetectionResult's
        uint32_t generation = 0;  // Dropped when it no longer matches generation_
        // Key replay
        KBDLLHOOKSTRUCT key = {};
        bool keyUp = false;
    };

    void Enqueue(Job job);
    void WorkerLoop();
    void Run(const Job& job);

    // Input builders
    static void AppendBackspaces(std::vector<INPUT>& out, int count);
    static void AppendSelectLeft(std::vector<INPUT>& out, int count);
    static void AppendText(std::vector<INPUT>& out, const uint32_t* chars, size_t count);
    static void Send(std::vector<INPUT>& inputs);
    static void WaitMicroseconds(uint32_t us);

    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    std::thread worker_;
    bool stopping_ = false;
    std::atomic<int> pending_{0};
    std::atomic<int> pendingCaps_{0};
    std::atomic<uint32_t> generation_{0};
};

class KeyboardHook {
public:
    static KeyboardHook& Instance();
    bool Install();
    void Uninstall();
    void Toggle();
    bool IsEnabled() const { return enabled_; }
    void SetEnabled(bool enabled);
    // Window that receives WM_TOGGLE_IME when the toggle hotkey is pressed
    void SetNotifyWindow(HWND hwnd) { notifyHwnd_ = hwnd; }
    // Toggle hotkey (hotkey.h encoding), set from the UI thread (the one that installed the hook)
    void SetHotkey(uint32_t hotkey);
    // Settings records a new hotkey: the next key combination is swallowed and posted to `hwnd`
    // as WM_HOTKEY_RECORDED (wParam = combination, 0 = cancelled with Esc)
    void StartRecording(HWND hwnd);
    void StopRecording() { recordHwnd_.store(nullptr, std::memory_order_release); }

private:
    KeyboardHook() = default;
    ~KeyboardHook();
    KeyboardHook(const KeyboardHook&) = delete;
    KeyboardHook& operator=(const KeyboardHook&) = delete;

    static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);
    // Only while a modifier-only hotkey is set: a click or wheel turn between pressing and
    // releasing its modifiers (Ctrl+Shift+click) is not a toggle
    static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam);
    void TrackModifiers(const KBDLLHOOKSTRUCT& kb, bool keyDown);
    static uint8_t ModifierBit(DWORD vk);  // kLShift..kRWin, 0 for other keys
    uint32_t CurrentMods() const;  // hotkey::kCtrl | kAlt | kShift | kWin
    void RecordKey(HWND target, DWORD vk, bool keyDown, bool isModifier, uint32_t mods);
    void PostToggle();

    HHOOK hook_ = nullptr;
    HHOOK mouseHook_ = nullptr;
    HWND notifyHwnd_ = nullptr;
    std::atomic<uint32_t> hotkey_{hotkey::kDefault};
    std::atomic<HWND> recordHwnd_{nullptr};
    uint32_t recordPeak_ = 0;  // Modifiers held together while recording
    // Modifier keys (bits as in modifiers_) already down when recording began: their key-down
    // reached the app, so their key-up must too, or Windows keeps them pressed
    uint8_t recordHeld_ = 0;
    // Modifier-only hotkey: modifiers pressed together since all were up, and whether any
    // other key was pressed meanwhile
    uint32_t tapPeak_ = 0;
    bool tapClean_ = false;
    bool enabled_ = true;
    bool processing_ = false;

    // Modifier state tracked from the hook's own event stream (bit per physical key).
    // GetKeyState/GetAsyncKeyState lag behind events that the hook swallows and replays later.
    enum : uint8_t {
        kLShift = 1, kRShift = 2, kLCtrl = 4, kRCtrl = 8,
        kLAlt = 16, kRAlt = 32, kLWin = 64, kRWin = 128,
    };
    uint8_t modifiers_ = 0;
    bool ShiftDown() const { return (modifiers_ & (kLShift | kRShift)) != 0; }
    bool CtrlDown() const { return (modifiers_ & (kLCtrl | kRCtrl)) != 0; }
    // Ctrl, Alt or Win held: a shortcut for the app or Windows, never Vietnamese input
    bool ShortcutModifierDown() const {
        return (modifiers_ & (kLCtrl | kRCtrl | kLAlt | kRAlt | kLWin | kRWin)) != 0;
    }

    // Word tracking for restore functionality
    std::wstring lastWord_;
    std::wstring currentWord_;
    bool afterSpace_ = false;
};

} // namespace gonhanh
