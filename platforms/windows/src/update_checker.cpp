#include "update_checker.h"
#include "resource.h"
#include "update_installer.h"
#include <windows.h>
#include <winhttp.h>
#include <thread>
#include <sstream>
#include <vector>
#include <tuple>

#pragma comment(lib, "winhttp.lib")

namespace gonhanh {

// Convert narrow string to wide string
static std::wstring ToWide(const std::string& str) {
    if (str.empty()) return L"";
    int size = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
    std::wstring result(size - 1, 0);
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, &result[0], size);
    return result;
}

// Get app version from resource.h
const wchar_t* GetAppVersion() {
    static std::wstring version = ToWide(APP_VERSION_STRING);
    return version.c_str();
}

UpdateChecker& UpdateChecker::Instance() {
    static UpdateChecker instance;
    return instance;
}

UpdateChecker::~UpdateChecker() {
    // Wait for background thread to finish before destroying
    if (workerThread_.joinable()) {
        workerThread_.join();
    }
}

void UpdateChecker::CheckAsync() {
    // Already checking
    if (status_.load() == UpdateStatus::Checking) {
        return;
    }

    // Join previous thread if still lingering
    if (workerThread_.joinable()) {
        workerThread_.join();
    }

    status_.store(UpdateStatus::Checking);

    // Run in background thread (joinable, cleaned up in destructor)
    workerThread_ = std::thread([this]() {
        QueryGitHubReleases();
    });
}

UpdateStatus UpdateChecker::GetStatus() const {
    return status_.load();
}

bool UpdateChecker::GetAsset(ReleaseAsset* asset) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (hasAsset_) *asset = asset_;
    return hasAsset_;
}

std::wstring UpdateChecker::GetLatestVersion() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return latestVersion_;
}

std::wstring UpdateChecker::GetStatusText() const {
    switch (status_.load()) {
        case UpdateStatus::Idle:
            return L"";
        case UpdateStatus::Checking:
            return L"...";
        case UpdateStatus::UpToDate:
            return L"\u2713 M\x1EDBi nh\x1EA5t";  // "✓ Mới nhất"
        case UpdateStatus::Available: {
            std::lock_guard<std::mutex> lock(mutex_);
            return L"C\x00F3 b\x1EA3n c\x1EADp nh\x1EADt";  // "Có bản cập nhật"
        }
        case UpdateStatus::Error:
            return L"";
        default:
            return L"";
    }
}

void UpdateChecker::QueryGitHubReleases() {
    // Latest release (JSON, capped at 1 MB), fetched by a short-lived copy of GoNhanh.exe
    std::string response;
    if (!FetchLatestRelease(&response)) {
        status_.store(UpdateStatus::Error);
        return;
    }
    ReleaseAsset asset;
    bool hasAsset = FindWindowsAsset(response, &asset);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        asset_ = asset;
        hasAsset_ = hasAsset;
    }

    // Parse "tag_name" from JSON response
    // Simple parsing - look for "tag_name": "v1.0.xxx"
    std::string tagKey = "\"tag_name\"";
    size_t pos = response.find(tagKey);
    if (pos == std::string::npos) {
        status_.store(UpdateStatus::Error);
        return;
    }

    // Find the value after ":"
    pos = response.find(':', pos);
    if (pos == std::string::npos) {
        status_.store(UpdateStatus::Error);
        return;
    }

    // Find opening quote
    pos = response.find('"', pos);
    if (pos == std::string::npos) {
        status_.store(UpdateStatus::Error);
        return;
    }

    // Find closing quote
    size_t endPos = response.find('"', pos + 1);
    if (endPos == std::string::npos) {
        status_.store(UpdateStatus::Error);
        return;
    }

    std::string tagName = response.substr(pos + 1, endPos - pos - 1);

    // Remove 'v' prefix if present
    if (!tagName.empty() && tagName[0] == 'v') {
        tagName = tagName.substr(1);
    }

    std::wstring latestVer = ToWide(tagName);
    std::wstring currentVer = GetAppVersion();

    {
        std::lock_guard<std::mutex> lock(mutex_);
        latestVersion_ = latestVer;
    }

    // Compare versions
    if (CompareVersions(currentVer, latestVer)) {
        status_.store(UpdateStatus::UpToDate);
    } else {
        status_.store(UpdateStatus::Available);
    }
}

// Returns true if current >= latest (up to date)
bool UpdateChecker::CompareVersions(const std::wstring& current, const std::wstring& latest) {
    auto parseVersion = [](const std::wstring& ver) -> std::tuple<int, int, int> {
        int major = 0, minor = 0, patch = 0;
        std::wistringstream ss(ver);
        wchar_t dot;
        ss >> major >> dot >> minor >> dot >> patch;
        return {major, minor, patch};
    };

    auto [curMajor, curMinor, curPatch] = parseVersion(current);
    auto [latMajor, latMinor, latPatch] = parseVersion(latest);

    if (curMajor != latMajor) return curMajor >= latMajor;
    if (curMinor != latMinor) return curMinor >= latMinor;
    return curPatch >= latPatch;
}

} // namespace gonhanh
