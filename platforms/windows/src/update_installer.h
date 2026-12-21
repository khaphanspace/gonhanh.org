#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gonhanh {

// HTTPS (or, for tests, http://127.0.0.1) GET into `body`; at most `maxBytes`. `progress` gets
// (received, total) with total 0 when the server sends no length. True on HTTP 200.
bool HttpGet(const std::wstring& url, std::string* body, size_t maxBytes,
             const std::function<void(uint64_t, uint64_t)>& progress = nullptr);

// The GitHub "latest release" API URL. In test mode (GONHANH_TEST_INPUT=1) GONHANH_TEST_UPDATE_URL
// overrides it, so tests can serve a release from a local server.
std::wstring ReleasesApiUrl();

// The latest release JSON (at most 1 MB), fetched by a short-lived copy of GoNhanh.exe started
// with --fetch-release. WinHTTP and the TLS, DNS and certificate DLLs it loads cost ~1 MB that
// would stay in this process for good; the copy takes them with it when it exits.
bool FetchLatestRelease(std::string* json);
// The --fetch-release copy: writes the latest release JSON to stdout. Returns its exit code.
int RunFetchRelease();

// This build's CPU as in the package names: "x64" or "arm64"
const char* PackageArch();

// The Windows package of a release: GoNhanh-<version>-win-<x64|arm64>.zip
struct ReleaseAsset {
    std::wstring url;
    std::string sha256;  // Lowercase hex from the API's "digest", empty if GitHub sent none
    uint64_t size = 0;
};

// Finds the Windows zip in a GitHub release JSON: the ARM64 one on an ARM64 PC (even from an x64
// build running there under emulation), else this build's. False if the release has none.
bool FindWindowsAsset(const std::string& releaseJson, ReleaseAsset* asset);

// Downloads and installs a release next to the running exe, then starts it; the new instance
// closes this one (--replace=<pid>). Files in use are renamed to *.old first (Windows lets a
// running exe be renamed) and put back if anything fails; the next start deletes the *.old files.
class UpdateInstaller {
public:
    enum class State { Idle, Downloading, Installing, Failed, Done };

    static UpdateInstaller& Instance();
    // Starts in the background; posts WM_UPDATE_RESULT (wParam = success) to `notify` when done
    void Start(const ReleaseAsset& asset, HWND notify);
    State GetState() const { return state_.load(); }
    int Progress() const { return progress_.load(); }  // 0-100 while downloading
    std::wstring Error() const;
    // Exit or sign-out: waits (up to `timeoutMs`) while files are being swapped, so quitting
    // can't stop the update between renaming GoNhanh.exe and copying the new one (or rolling back)
    void WaitForSwap(unsigned long timeoutMs);

private:
    UpdateInstaller() = default;
    ~UpdateInstaller();
    void Run(ReleaseAsset asset, HWND notify);
    bool Fail(const std::wstring& message);

    std::atomic<State> state_{State::Idle};
    std::atomic<int> progress_{0};
    mutable std::mutex mutex_;
    std::wstring error_;
    std::thread worker_;
    std::timed_mutex swapLock_;  // Held by the worker from the swap until the new version starts
};

// The README.txt at `path` is GoNhanh's (starts with its title "Gõ Nhanh"): in a shared folder
// a README.txt of something else must be left alone
bool IsGoNhanhReadme(const std::wstring& path);

// The *.old files the last update renamed (they were in use), as recorded by the update. Entries
// that are not an update backup of a packaged file in this app's folder are dropped (the list is
// in HKCU, which non-elevated programs can write, and GoNhanh may run elevated).
// Only these are deleted: never other *.old files that happen to be in the folder.
std::vector<std::wstring> UpdateLeftoverFiles();
// Deletes them (those still in use stay listed for the next start)
void CleanupUpdateLeftovers();

}  // namespace gonhanh
