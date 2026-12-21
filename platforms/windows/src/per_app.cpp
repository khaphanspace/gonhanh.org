#include "per_app.h"
#include "settings.h"
#include <algorithm>

namespace gonhanh {

static const wchar_t* APP_STATES_KEY = L"Software\\GoNhanh\\AppStates";
static const wchar_t* APP_PATHS_KEY = L"Software\\GoNhanh\\AppPaths";

PerAppMode::PerAppMode() {
    InitializeCriticalSection(&lock_);
}

PerAppMode::~PerAppMode() {
    DeleteCriticalSection(&lock_);
}

PerAppMode& PerAppMode::Instance() {
    static PerAppMode instance;
    return instance;
}

void PerAppMode::Load() {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, APP_STATES_KEY, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return;  // No saved states yet
    }

    // Enumerate all values (256 chars is practical max for app names)
    wchar_t valueName[256];
    DWORD valueNameSize;
    DWORD index = 0;

    while (true) {
        valueNameSize = sizeof(valueName) / sizeof(wchar_t);
        DWORD type;
        DWORD enabled = 0;
        DWORD dataSize = sizeof(DWORD);

        LONG result = RegEnumValueW(key, index, valueName, &valueNameSize,
                                     nullptr, &type, (LPBYTE)&enabled, &dataSize);

        if (result == ERROR_NO_MORE_ITEMS) break;
        if (result != ERROR_SUCCESS) break;

        // Validate: must be REG_DWORD and name must end with .exe
        if (type == REG_DWORD) {
            std::wstring name(valueName);
            // Security: Validate app name ends with .exe and contains no control characters
            if (name.length() >= 5 && name.length() < 256 &&
                _wcsicmp(name.substr(name.length() - 4).c_str(), L".exe") == 0) {
                // Check for control characters
                bool valid = true;
                for (wchar_t c : name) {
                    if (c < 32 || c == 127) {  // Control characters
                        valid = false;
                        break;
                    }
                }
                if (valid) {
                    appStates_[name] = (enabled != 0);
                }
            }
        }

        index++;
    }

    RegCloseKey(key);
}

void PerAppMode::Save() {
    // Create AppStates subkey
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, APP_STATES_KEY, 0, nullptr, 0,
                        KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return;
    }

    // Save each app state
    for (const auto& [appName, enabled] : appStates_) {
        DWORD value = enabled ? 1 : 0;
        RegSetValueExW(key, appName.c_str(), 0, REG_DWORD,
                      (const BYTE*)&value, sizeof(DWORD));
    }

    RegCloseKey(key);
}

bool PerAppMode::GetAppState(const std::wstring& appName) {
    EnterCriticalSection(&lock_);
    auto it = appStates_.find(appName);
    // An app not remembered yet: the chosen default (Settings → "App chưa nhớ"), else the
    // current state carries over
    const auto& settings = Settings::Instance();
    bool fallback = settings.perAppDefault == 1 ? true : settings.perAppDefault == 2 ? false : settings.enabled;
    bool result = (it != appStates_.end()) ? it->second : fallback;
    LeaveCriticalSection(&lock_);
    return result;
}

void PerAppMode::SetAppState(const std::wstring& appName, bool enabled) {
    EnterCriticalSection(&lock_);
    appStates_[appName] = enabled;
    auto it = paths_.find(appName);
    std::wstring path = it != paths_.end() ? it->second : std::wstring();
    LeaveCriticalSection(&lock_);
    Save();
    if (!path.empty()) SavePath(appName, path);  // Newly remembered app: keep its path for the icon
}

void PerAppMode::SetCurrentAppState(bool enabled) {
    EnterCriticalSection(&lock_);
    std::wstring app = currentApp_;
    LeaveCriticalSection(&lock_);
    if (!app.empty()) {
        SetAppState(app, enabled);
    }
}

void PerAppMode::TrackApp(const std::wstring& appName) {
    if (appName.empty()) return;
    EnterCriticalSection(&lock_);
    currentApp_ = appName;
    LeaveCriticalSection(&lock_);
}

std::wstring PerAppMode::CurrentApp() {
    EnterCriticalSection(&lock_);
    std::wstring app = currentApp_;
    LeaveCriticalSection(&lock_);
    return app;
}

std::vector<std::pair<std::wstring, bool>> PerAppMode::Apps() {
    EnterCriticalSection(&lock_);
    std::vector<std::pair<std::wstring, bool>> apps(appStates_.begin(), appStates_.end());
    LeaveCriticalSection(&lock_);
    std::sort(apps.begin(), apps.end(),
              [](const auto& a, const auto& b) { return _wcsicmp(a.first.c_str(), b.first.c_str()) < 0; });
    return apps;
}

size_t PerAppMode::Count() {
    EnterCriticalSection(&lock_);
    size_t n = appStates_.size();
    LeaveCriticalSection(&lock_);
    return n;
}

void PerAppMode::Forget(const std::wstring& appName) {
    EnterCriticalSection(&lock_);
    appStates_.erase(appName);
    LeaveCriticalSection(&lock_);
    // Save() only writes the apps still in the map: remove the value itself
    RegDeleteKeyValueW(HKEY_CURRENT_USER, APP_STATES_KEY, appName.c_str());
    RegDeleteKeyValueW(HKEY_CURRENT_USER, APP_PATHS_KEY, appName.c_str());
}

void PerAppMode::ForgetAll() {
    EnterCriticalSection(&lock_);
    appStates_.clear();
    LeaveCriticalSection(&lock_);
    RegDeleteKeyW(HKEY_CURRENT_USER, APP_STATES_KEY);
    RegDeleteKeyW(HKEY_CURRENT_USER, APP_PATHS_KEY);
}

void PerAppMode::SavePath(const std::wstring& appName, const std::wstring& path) {
    wchar_t stored[MAX_PATH] = {};
    DWORD size = sizeof(stored) - sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, APP_PATHS_KEY, appName.c_str(), RRF_RT_REG_SZ, nullptr, stored, &size) ==
            ERROR_SUCCESS &&
        _wcsicmp(stored, path.c_str()) == 0) {
        return;  // Already there: no write on every app switch
    }
    RegSetKeyValueW(HKEY_CURRENT_USER, APP_PATHS_KEY, appName.c_str(), REG_SZ, path.c_str(),
                    static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t)));
}

void PerAppMode::NotePath(const std::wstring& appName, const std::wstring& path) {
    if (appName.empty() || path.empty()) return;
    EnterCriticalSection(&lock_);
    std::wstring& known = paths_[appName];
    bool changed = known != path;
    known = path;
    bool remembered = appStates_.count(appName) != 0;
    LeaveCriticalSection(&lock_);
    if (changed && remembered) SavePath(appName, path);
}

std::wstring PerAppMode::PathOf(const std::wstring& appName) {
    EnterCriticalSection(&lock_);
    auto it = paths_.find(appName);
    std::wstring path = it != paths_.end() ? it->second : std::wstring();
    LeaveCriticalSection(&lock_);
    if (!path.empty()) return path;
    wchar_t stored[MAX_PATH] = {};
    DWORD size = sizeof(stored) - sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, APP_PATHS_KEY, appName.c_str(), RRF_RT_REG_SZ, nullptr, stored, &size) ==
        ERROR_SUCCESS) {
        return stored;
    }
    return {};
}

void PerAppMode::SwitchToApp(const std::wstring& appName) {
    if (appName.empty()) return;

    // Thread-safe state update
    EnterCriticalSection(&lock_);

    currentApp_ = appName;

    // Apply the app's saved state, also when it is already the current app: it may have been
    // tracked while per-app mode was off (TrackApp), so its own state was never applied
    bool appEnabled = GetAppState(appName);

    // Update global state (this affects keyboard hook behavior)
    auto& settings = Settings::Instance();
    if (settings.enabled != appEnabled) {
        settings.enabled = appEnabled;
        settings.ApplyToEngine();
    }

    LeaveCriticalSection(&lock_);
}

} // namespace gonhanh
