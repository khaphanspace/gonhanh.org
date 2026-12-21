#pragma once
#include <windows.h>
#include <string>
#include <cstdint>

namespace gonhanh {

// Injection method types (matches macOS InjectionMethod)
enum class InjectionMethod : uint8_t {
    Fast = 0,       // Default: minimal delays (200/800/500 µs)
    Slow = 1,       // For terminals, Electron apps (8000/25000/8000 µs)
    Selection = 2,  // Shift+Left select + type
    // Browsers (as on macOS): an address bar's inline autocomplete keeps the suggestion selected
    // after the caret, so the first Backspace only removes the suggestion and a letter is left
    // over ("Tungf" → "Tuùng"). Typing U+202F first replaces the suggestion; one more Backspace
    // then removes it along with the replaced letters. Outside web pages only: a full maxlength
    // field would reject the char and the extra Backspace would delete a real letter.
    EmptyCharPrefix = 3
};

// Timing configuration for injection
struct InjectionTiming {
    uint32_t backspaceDelayUs = 0;     // Delay after each backspace (0 = no pacing)
    uint32_t waitDelayUs = 0;          // Delay before sending text
    uint32_t textDelayUs = 0;          // Delay between text characters
};

// Detection result with method and timing
struct DetectionResult {
    InjectionMethod method = InjectionMethod::Fast;
    InjectionTiming timing;
    DWORD timestamp = 0;  // GetTickCount() for TTL
    // EmptyCharPrefix in an app that draws its UI and pages in one window (Firefox): the sender
    // asks FocusInWebPageWithin() before each prefix and leaves it out inside a page
    bool prefixOutsidePageOnly = false;

    DetectionResult() = default;
    DetectionResult(InjectionMethod m, uint32_t bs, uint32_t wait, uint32_t text)
        : method(m), timing{bs, wait, text}, timestamp(GetTickCount()) {}
};

class AppCompat {
public:
    static AppCompat& Instance();

    // Get current foreground app name
    std::wstring GetForegroundAppName();
    // Full exe path of that app (cached with the name); "" if unknown
    std::wstring GetForegroundAppPath();

    // Check if app has known compatibility issues
    bool IsProblematicApp(const std::wstring& appName);

    // Check if current context needs selection method (address bars)
    bool NeedsSelectionMethod();

    // Get injection method for current app with 200ms TTL cache
    DetectionResult GetInjectionMethod();

    // Clear detection cache (called on app switch)
    void ClearDetectionCache();

    // Whether the keyboard focus is inside a web page (an accessibility "document") rather than
    // the browser's own UI such as the address bar. Asks the foreground app over MSAA and may block
    // as long as it does: call it with COM initialized, through FocusInWebPageWithin. Unknown
    // counts as a page.
    static bool FocusInWebPage();
    // FocusInWebPage on a thread of its own, waiting at most `timeoutMs`: a browser that stops
    // responding must not hold up the injector's worker (and every key queued behind it). Too slow,
    // or an earlier query still stuck: counts as a page.
    static bool FocusInWebPageWithin(DWORD timeoutMs);

private:
    AppCompat() = default;
    ~AppCompat() = default;
    AppCompat(const AppCompat&) = delete;
    AppCompat& operator=(const AppCompat&) = delete;

    std::wstring cachedAppName_;
    std::wstring cachedAppPath_;
    DWORD cachedPid_ = 0;

    // Detection cache with TTL
    DetectionResult cachedDetection_;
    bool hasDetectionCache_ = false;
    static constexpr DWORD DETECTION_TTL_MS = 200;  // 200ms cache TTL

    // Detect injection method for app name
    DetectionResult DetectInjectionMethod(const std::wstring& appName);
};

} // namespace gonhanh
