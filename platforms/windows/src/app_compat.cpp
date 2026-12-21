#include "app_compat.h"
#include <psapi.h>
#include <oleacc.h>
#include <atomic>
#include <memory>
#include <thread>

namespace gonhanh {

AppCompat& AppCompat::Instance() {
    static AppCompat instance;
    return instance;
}

std::wstring AppCompat::GetForegroundAppName() {
    HWND hwnd = GetForegroundWindow();
    if (!hwnd) {
        // Clear cache on error
        cachedPid_ = 0;
        cachedAppName_.clear();
        return L"";
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);

    // Use cached result if same process
    if (pid == cachedPid_ && !cachedAppName_.empty()) {
        return cachedAppName_;
    }

    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        // Clear cache on error
        cachedPid_ = 0;
        cachedAppName_.clear();
        return L"";
    }

    wchar_t path[MAX_PATH] = {};
    DWORD size = MAX_PATH;
    if (QueryFullProcessImageNameW(process, 0, path, &size) == 0) {
        CloseHandle(process);
        // Clear cache on error
        cachedPid_ = 0;
        cachedAppName_.clear();
        return L"";
    }

    CloseHandle(process);

    // Extract filename from full path
    std::wstring fullPath(path);
    size_t pos = fullPath.find_last_of(L"\\");
    std::wstring appName = (pos != std::wstring::npos) ? fullPath.substr(pos + 1) : fullPath;

    // Cache result
    cachedPid_ = pid;
    cachedAppName_ = appName;
    cachedAppPath_ = fullPath;

    return appName;
}

std::wstring AppCompat::GetForegroundAppPath() {
    return GetForegroundAppName().empty() ? std::wstring() : cachedAppPath_;
}

bool AppCompat::IsProblematicApp(const std::wstring& appName) {
    // Known apps with compatibility issues
    static const wchar_t* problematicApps[] = {
        L"chrome.exe",
        L"msedge.exe",
        L"firefox.exe",
        L"brave.exe",
        L"opera.exe",
        L"devenv.exe",      // Visual Studio
        L"idea64.exe",      // IntelliJ IDEA
        L"pycharm64.exe",   // PyCharm
        L"code.exe",        // VS Code
        L"discord.exe",     // Discord (Electron)
        L"slack.exe",       // Slack (Electron)
        nullptr
    };

    for (int i = 0; problematicApps[i] != nullptr; ++i) {
        if (_wcsicmp(appName.c_str(), problematicApps[i]) == 0) {
            return true;
        }
    }

    return false;
}

bool AppCompat::NeedsSelectionMethod() {
    // Note: Selection method detection for address bars is complex on Windows
    // Unlike macOS with AXUIElement, Windows doesn't have easy accessibility APIs
    // For now, we always use backspace method (simpler, works in most cases)
    // Future: Implement UI Automation API to detect address bar focus
    return false;
}

DetectionResult AppCompat::GetInjectionMethod() {
    // Check if cache is valid (TTL not expired)
    if (hasDetectionCache_) {
        DWORD now = GetTickCount();
        DWORD elapsed = now - cachedDetection_.timestamp;
        if (elapsed < DETECTION_TTL_MS) {
            return cachedDetection_;
        }
    }

    // Cache miss or expired - detect and cache
    std::wstring appName = GetForegroundAppName();
    cachedDetection_ = DetectInjectionMethod(appName);
    hasDetectionCache_ = true;

    return cachedDetection_;
}

void AppCompat::ClearDetectionCache() {
    hasDetectionCache_ = false;
    cachedDetection_ = DetectionResult();
}

// The window class of the window with keyboard focus in the foreground app
static bool FocusedWindowClassIs(const wchar_t* className) {
    HWND foreground = GetForegroundWindow();
    DWORD thread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    GUITHREADINFO info = { sizeof(info) };
    if (!thread || !GetGUIThreadInfo(thread, &info) || !info.hwndFocus) return false;
    wchar_t name[64] = {};
    return GetClassNameW(info.hwndFocus, name, ARRAYSIZE(name)) > 0 && wcscmp(name, className) == 0;
}

// Firefox exposes its window UI under an "application" root and every web page (and frame) as a
// "document" (MSAA roles), so the focused element's ancestors tell an address bar from a page field
bool AppCompat::FocusInWebPage() {
    HWND foreground = GetForegroundWindow();
    DWORD thread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    GUITHREADINFO info = { sizeof(info) };
    if (!thread || !GetGUIThreadInfo(thread, &info) || !info.hwndFocus) return true;

    IAccessible* acc = nullptr;
    if (FAILED(AccessibleObjectFromWindow(info.hwndFocus, OBJID_CLIENT, IID_IAccessible,
                                          reinterpret_cast<void**>(&acc))) || !acc) {
        return true;
    }
    // Down to the focused element (each level may report a descendant that has the focus)
    for (int depth = 0; depth < 16; ++depth) {
        VARIANT focus;
        VariantInit(&focus);
        if (FAILED(acc->get_accFocus(&focus)) || focus.vt != VT_DISPATCH || !focus.pdispVal) {
            VariantClear(&focus);  // Itself, a simple child (same ancestors) or none
            break;
        }
        IAccessible* child = nullptr;
        HRESULT hr = focus.pdispVal->QueryInterface(IID_IAccessible, reinterpret_cast<void**>(&child));
        VariantClear(&focus);
        if (FAILED(hr) || !child) break;
        acc->Release();
        acc = child;
    }
    // Up to the root: a document on the way means a page
    bool page = true;  // Unknown (the walk failed or went on too long) counts as a page
    for (int depth = 0; depth < 64; ++depth) {
        VARIANT self;
        self.vt = VT_I4;
        self.lVal = CHILDID_SELF;
        VARIANT role;
        VariantInit(&role);
        const bool known = SUCCEEDED(acc->get_accRole(self, &role)) && role.vt == VT_I4;
        const LONG r = known ? role.lVal : 0;
        VariantClear(&role);
        if (r == ROLE_SYSTEM_DOCUMENT) break;
        if (r == ROLE_SYSTEM_APPLICATION) {  // The browser window's root
            page = false;
            break;
        }
        IDispatch* parent = nullptr;
        if (acc->get_accParent(&parent) != S_OK || !parent) {
            page = false;  // Reached the top with no document on the way
            break;
        }
        IAccessible* next = nullptr;
        parent->QueryInterface(IID_IAccessible, reinterpret_cast<void**>(&next));
        parent->Release();
        if (!next) break;
        acc->Release();
        acc = next;
    }
    acc->Release();
    return page;
}

bool AppCompat::FocusInWebPageWithin(DWORD timeoutMs) {
    // At most one query in flight: while one is stuck in a hung browser, don't pile up more
    static std::atomic<bool> running{ false };
    if (running.exchange(true)) return true;

    struct Query {
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        bool page = true;
        ~Query() { if (done) CloseHandle(done); }
    };
    auto query = std::make_shared<Query>();
    if (!query->done) {
        running = false;
        return true;
    }
    std::thread([query] {
        HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        query->page = FocusInWebPage();
        if (SUCCEEDED(init)) CoUninitialize();
        running = false;
        SetEvent(query->done);
    }).detach();
    // The thread keeps `query` alive if it outlasts this wait
    return WaitForSingleObject(query->done, timeoutMs) == WAIT_OBJECT_0 ? query->page : true;
}

DetectionResult AppCompat::DetectInjectionMethod(const std::wstring& appName) {
    // Convert to lowercase for case-insensitive comparison
    std::wstring lower = appName;
    for (auto& c : lower) {
        c = towlower(c);
    }

    // Terminals and editors with a terminal-style input path: they read keystrokes
    // per frame, so a single burst of backspaces + text drops or reorders characters
    // (diacritics lost, issue #362). Pace them (8000/25000/8000 µs).
    static const wchar_t* const kPacedApps[] = {
        // Console hosts and shells
        L"windowsterminal.exe", L"openconsole.exe", L"conhost.exe",
        L"cmd.exe", L"powershell.exe", L"pwsh.exe",
        // GPU-rendered terminals
        L"warp.exe", L"wezterm-gui.exe", L"alacritty.exe", L"rio.exe",
        // Other terminal emulators (mintty = Git Bash / MSYS2 / Cygwin)
        L"mintty.exe", L"conemu.exe", L"conemu64.exe",
        L"tabby.exe", L"hyper.exe", L"termius.exe",
        // VS Code-based editors (xterm.js / Monaco)
        L"code.exe", L"code - insiders.exe", L"cursor.exe", L"windsurf.exe",
    };
    for (const wchar_t* app : kPacedApps) {
        if (lower == app) {
            return DetectionResult(InjectionMethod::Slow, 8000, 25000, 8000);
        }
    }

    // Electron chat apps: medium slow
    if (lower == L"teams.exe" ||
        lower == L"slack.exe" ||
        lower == L"discord.exe" ||
        lower == L"telegram.exe") {
        return DetectionResult(InjectionMethod::Slow, 3000, 8000, 3000);
    }

    // Browsers: medium pacing for web apps that intercept input, as on macOS (3000/8000/3000 µs).
    // The address bar also gets an empty char first, which replaces its selected autocomplete
    // suggestion; one more Backspace then removes it.
    static const wchar_t* const kChromium[] = {
        L"chrome.exe", L"msedge.exe", L"brave.exe", L"opera.exe", L"vivaldi.exe", L"chromium.exe",
        L"thorium.exe", L"arc.exe", L"comet.exe",
    };
    static const wchar_t* const kFirefox[] = {
        L"firefox.exe", L"librewolf.exe", L"waterfox.exe", L"floorp.exe", L"zen.exe",
    };
    bool chromium = false, firefox = false;
    for (const wchar_t* app : kChromium) {
        if (lower == app) chromium = true;
    }
    for (const wchar_t* app : kFirefox) {
        if (lower == app) firefox = true;
    }
    // Cốc Cốc and Yandex name their exe "browser.exe", a name other apps use too: also check
    // the install folder (...\CocCoc\Browser\..., ...\Yandex\YandexBrowser\...)
    if (lower == L"browser.exe") {
        std::wstring path = cachedAppPath_;
        for (auto& c : path) c = towlower(c);
        chromium = path.find(L"\\coccoc\\") != std::wstring::npos || path.find(L"\\yandex\\") != std::wstring::npos;
    }
    if (chromium && FocusedWindowClassIs(L"Chrome_RenderWidgetHostHWND")) {
        // A web page (its own child window; the address bar and the rest of the browser's UI
        // live in the top-level one). No empty char here: a field that rejects it (maxlength
        // reached) would let the extra Backspace delete a real letter ("x á" -> "xá").
        return DetectionResult(InjectionMethod::Slow, 3000, 8000, 3000);
    }
    if (chromium || firefox) {
        DetectionResult result(InjectionMethod::EmptyCharPrefix, 3000, 8000, 3000);
        // Firefox draws its UI and pages in the same window: the sender asks which one has focus
        result.prefixOutsidePageOnly = firefox;
        return result;
    }

    // Default: one unpaced burst, sent straight from the hook (sub-millisecond)
    return DetectionResult(InjectionMethod::Fast, 0, 0, 0);
}

} // namespace gonhanh
