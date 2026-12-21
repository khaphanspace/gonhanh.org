#pragma once

#include <string>
#include <atomic>
#include <mutex>
#include <thread>
#include "update_installer.h"

namespace gonhanh {

// Version from CMakeLists (set at build time via resource.h)
const wchar_t* GetAppVersion();

enum class UpdateStatus {
    Idle,
    Checking,
    UpToDate,
    Available,
    Error
};

class UpdateChecker {
public:
    static UpdateChecker& Instance();

    // Start async version check (runs in background thread)
    void CheckAsync();

    // Get current status
    UpdateStatus GetStatus() const;

    // Get latest version from GitHub (only valid when status == Available)
    std::wstring GetLatestVersion() const;

    // Get status text for display
    std::wstring GetStatusText() const;

    // The latest release's Windows package (valid when status == Available); false if the
    // release has none, then only the releases page can be offered
    bool GetAsset(ReleaseAsset* asset) const;

private:
    UpdateChecker() = default;
    ~UpdateChecker();
    UpdateChecker(const UpdateChecker&) = delete;
    UpdateChecker& operator=(const UpdateChecker&) = delete;

    void QueryGitHubReleases();
    bool CompareVersions(const std::wstring& current, const std::wstring& latest);

    std::atomic<UpdateStatus> status_{UpdateStatus::Idle};
    std::wstring latestVersion_;
    ReleaseAsset asset_;
    bool hasAsset_ = false;
    mutable std::mutex mutex_;
    std::thread workerThread_;
};

} // namespace gonhanh
