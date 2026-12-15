#pragma once
#include <windows.h>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gonhanh {

class PerAppMode {
public:
    static PerAppMode& Instance();

    // Load per-app states from Registry
    void Load();

    // Save per-app states to Registry
    void Save();

    // Get IME enabled state for current app
    bool GetAppState(const std::wstring& appName);

    // Set IME enabled state for current app
    void SetAppState(const std::wstring& appName, bool enabled);

    // Remember the given state for the app currently in the foreground
    void SetCurrentAppState(bool enabled);

    // Switch to app's saved state
    void SwitchToApp(const std::wstring& appName);

    // Remember which app is in the foreground without changing the state: at startup, and on
    // app switches while per-app mode is off, so a later toggle is saved for the right app
    void TrackApp(const std::wstring& appName);

    // The app last in the foreground (the taskbar and tray don't count), "" if none yet
    std::wstring CurrentApp();

    // Remembered apps and their state (true = Vietnamese), sorted by name
    std::vector<std::pair<std::wstring, bool>> Apps();
    size_t Count();

    // Forget an app (it then follows the current state again) / every app
    void Forget(const std::wstring& appName);
    void ForgetAll();

    // Full exe path of an app, for its icon in the remembered-apps window. Noted on every app
    // switch; kept in HKCU\Software\GoNhanh\AppPaths for remembered apps only.
    void NotePath(const std::wstring& appName, const std::wstring& path);
    std::wstring PathOf(const std::wstring& appName);

private:
    PerAppMode();
    ~PerAppMode();
    PerAppMode(const PerAppMode&) = delete;
    PerAppMode& operator=(const PerAppMode&) = delete;

    void SavePath(const std::wstring& appName, const std::wstring& path);

    std::unordered_map<std::wstring, bool> appStates_;
    std::unordered_map<std::wstring, std::wstring> paths_;  // Seen this session (any app)
    std::wstring currentApp_;
    CRITICAL_SECTION lock_;  // Thread-safety for state changes
};

} // namespace gonhanh
