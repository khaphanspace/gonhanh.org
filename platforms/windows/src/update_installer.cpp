#include "update_installer.h"
#include "autostart.h"  // IsTestMode, IsProcessElevated
#include "resource.h"
#include <bcrypt.h>
#include <sddl.h>
#include <winhttp.h>
#include <algorithm>
#include <vector>

namespace gonhanh {

namespace {

constexpr size_t kMaxPackage = 64 * 1024 * 1024;  // The zip is ~1 MB; anything near this is wrong

std::wstring ExePath() {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? std::wstring(path, n) : std::wstring();
}

std::wstring DirOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

bool FileExists(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// The string value of "key" at or after `from`, within [from, to)
std::string JsonString(const std::string& json, const char* key, size_t from, size_t to) {
    std::string quoted = std::string("\"") + key + "\"";
    size_t k = json.find(quoted, from);
    if (k == std::string::npos || k >= to) return {};
    size_t colon = json.find(':', k + quoted.size());
    size_t open = colon == std::string::npos ? colon : json.find('"', colon);
    size_t close = open == std::string::npos ? open : json.find('"', open + 1);
    if (close == std::string::npos || close >= to) return {};
    return json.substr(open + 1, close - open - 1);
}

std::string Sha256Hex(const std::string& data) {
    unsigned char hash[32] = {};
    if (!BCRYPT_SUCCESS(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
                                   reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
                                   static_cast<ULONG>(data.size()), hash, sizeof(hash)))) {
        return {};
    }
    static const char* digits = "0123456789abcdef";
    std::string hex;
    for (unsigned char b : hash) {
        hex += digits[b >> 4];
        hex += digits[b & 15];
    }
    return hex;
}

// Deletes a folder we created. Never follows a junction or symbolic link (only the link itself
// goes): run elevated, following one planted by another program would delete what it points to.
void DeleteTree(const std::wstring& dir) {
    DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return;
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT) {
        RemoveDirectoryW(dir.c_str());
        return;
    }
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..") continue;
            std::wstring path = dir + L"\\" + name;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    RemoveDirectoryW(path.c_str());
                } else {
                    DeleteFileW(path.c_str());
                }
            } else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                DeleteTree(path);
            } else {
                SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(path.c_str());
            }
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
    RemoveDirectoryW(dir.c_str());
}

// Relative paths of every file under `root`
void ListFiles(const std::wstring& root, const std::wstring& rel, std::vector<std::wstring>* out) {
    WIN32_FIND_DATAW fd;
    std::wstring dir = rel.empty() ? root : root + L"\\" + rel;
    HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        std::wstring child = rel.empty() ? name : rel + L"\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            ListFiles(root, child, out);
        } else {
            out->push_back(child);
        }
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}

// The *.old files the last update renamed while they were in use: HKCU\Software\GoNhanh\
// UpdateLeftovers (REG_MULTI_SZ of full paths). Only these are ever deleted, never other *.old
// files that may sit in the folder.
constexpr wchar_t kSettingsKey[] = L"Software\\GoNhanh";
constexpr wchar_t kLeftoversValue[] = L"UpdateLeftovers";

void WriteLeftovers(const std::vector<std::wstring>& paths) {
    if (paths.empty()) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kSettingsKey, kLeftoversValue);
        return;
    }
    std::wstring multi;
    for (const auto& p : paths) multi += p + L'\0';
    multi += L'\0';
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, kLeftoversValue, REG_MULTI_SZ, multi.data(),
                    static_cast<DWORD>(multi.size() * sizeof(wchar_t)));
}

// A new, empty folder in %TEMP% for unpacking, "" on failure. Its name is random and it must not
// exist yet: a predictable path could be pre-created by another program (as a junction to a
// system folder, or with files to swap in). When GoNhanh runs elevated, only Administrators and
// SYSTEM may touch it, so a program without those rights can't replace the files being installed.
std::wstring CreateWorkspace() {
    wchar_t temp[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, temp);
    if (n == 0 || n >= MAX_PATH) return {};
    PSECURITY_DESCRIPTOR sd = nullptr;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, FALSE };
    if (IsProcessElevated() &&
        ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;FA;;;BA)(A;OICI;FA;;;SY)", SDDL_REVISION_1,
                                                             &sd, nullptr)) {
        sa.lpSecurityDescriptor = sd;
    }
    std::wstring result;
    for (int attempt = 0; attempt < 5 && result.empty(); ++attempt) {
        unsigned char random[8] = {};
        if (!BCRYPT_SUCCESS(BCryptGenRandom(nullptr, random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG))) break;
        static const wchar_t* digits = L"0123456789abcdef";
        std::wstring name = L"GoNhanh-update-";
        for (unsigned char b : random) {
            name += digits[b >> 4];
            name += digits[b & 15];
        }
        std::wstring path = std::wstring(temp) + name;
        // Fails if anything (folder, junction) already has the name: then try another
        if (CreateDirectoryW(path.c_str(), sa.lpSecurityDescriptor ? &sa : nullptr)) result = path;
    }
    if (sd) LocalFree(sd);
    return result;
}

bool RunAndWait(std::wstring commandLine, DWORD timeoutMs) {
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &si, &pi)) {
        return false;
    }
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

}  // namespace

// ===========================================================================
// HTTP
// ===========================================================================
bool HttpGet(const std::wstring& url, std::string* body, size_t maxBytes,
             const std::function<void(uint64_t, uint64_t)>& progress) {
    wchar_t host[256] = {}, path[2048] = {}, extra[2048] = {};
    URL_COMPONENTS uc = { sizeof(uc) };
    uc.lpszHostName = host;
    uc.dwHostNameLength = ARRAYSIZE(host);
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = ARRAYSIZE(path);
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = ARRAYSIZE(extra);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return false;
    const bool https = uc.nScheme == INTERNET_SCHEME_HTTPS;
    // Plain HTTP only to this machine (test servers); everything else must be HTTPS
    if (!https && _wcsicmp(host, L"127.0.0.1") != 0 && _wcsicmp(host, L"localhost") != 0) return false;

    bool ok = false;
    HINTERNET session = WinHttpOpen(L"GoNhanh-Windows", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET connect = session ? WinHttpConnect(session, host, uc.nPort, 0) : nullptr;
    std::wstring object = std::wstring(path) + extra;
    HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                     WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0)
                                : nullptr;
    if (request) {
        // GitHub needs a User-Agent; the API answers JSON, release downloads redirect to the file
        const wchar_t* headers = L"User-Agent: GoNhanh-Windows\r\nAccept: application/vnd.github+json, */*";
        WinHttpAddRequestHeaders(request, headers, static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD);
        DWORD status = 0, statusSize = sizeof(status);
        if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(request, nullptr) &&
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX) &&
            status == 200) {
            DWORD total = 0, totalSize = sizeof(total);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &total, &totalSize, WINHTTP_NO_HEADER_INDEX);
            body->clear();
            ok = true;
            for (;;) {
                DWORD available = 0;
                if (!WinHttpQueryDataAvailable(request, &available)) {
                    ok = false;
                    break;
                }
                if (available == 0) break;
                size_t old = body->size();
                if (old + available > maxBytes) {
                    ok = false;
                    break;
                }
                body->resize(old + available);
                DWORD read = 0;
                if (!WinHttpReadData(request, body->data() + old, available, &read)) {
                    ok = false;
                    break;
                }
                body->resize(old + read);
                if (progress) progress(body->size(), total);
            }
        }
    }
    if (request) WinHttpCloseHandle(request);
    if (connect) WinHttpCloseHandle(connect);
    if (session) WinHttpCloseHandle(session);
    return ok;
}

std::wstring ReleasesApiUrl() {
    if (IsTestMode()) {
        wchar_t url[512] = {};
        if (GetEnvironmentVariableW(L"GONHANH_TEST_UPDATE_URL", url, ARRAYSIZE(url)) > 0) return url;
    }
    return L"https://api.github.com/repos/khaphanspace/gonhanh.org/releases/latest";
}

constexpr size_t kReleaseJsonMax = 1024 * 1024;

int RunFetchRelease() {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE) return 2;
    std::string json;
    if (!HttpGet(ReleasesApiUrl(), &json, kReleaseJsonMax)) return 1;
    for (size_t done = 0; done < json.size();) {
        DWORD written = 0;
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(json.size() - done, 64 * 1024));
        if (!WriteFile(out, json.data() + done, chunk, &written, nullptr) || written == 0) return 2;
        done += written;
    }
    return 0;
}

bool FetchLatestRelease(std::string* json) {
    json->clear();
    wchar_t exe[MAX_PATH];
    DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;

    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) return false;
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);

    // The copy inherits the pipe's write end and nothing else
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<char> attrBuffer(attrSize);
    auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuffer.data());
    bool attrsReady = InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) != FALSE;
    bool started = false;
    PROCESS_INFORMATION pi = {};
    if (attrsReady &&
        UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &writeEnd, sizeof(writeEnd), nullptr,
                                  nullptr)) {
        STARTUPINFOEXW si = {};
        si.StartupInfo.cb = sizeof(si);
        // No busy cursor while it runs: it never shows a window
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_FORCEOFFFEEDBACK;
        si.StartupInfo.hStdOutput = writeEnd;
        si.lpAttributeList = attrs;
        std::wstring commandLine = L"\"" + std::wstring(exe) + L"\" --fetch-release";
        started = CreateProcessW(exe, commandLine.data(), nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                                 &si.StartupInfo, &pi) != FALSE;
    }
    if (attrsReady) DeleteProcThreadAttributeList(attrs);
    CloseHandle(writeEnd);  // Reads end once the copy exits
    if (!started) {
        CloseHandle(readEnd);
        return false;
    }
    CloseHandle(pi.hThread);

    // WinHTTP has no limit on name resolution: don't wait for a stuck copy for ever
    HANDLE finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::thread watchdog([&] {
        if (WaitForSingleObject(finished, 60000) == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
    });
    bool tooBig = false;
    char buffer[16 * 1024];
    DWORD read = 0;
    while (ReadFile(readEnd, buffer, sizeof(buffer), &read, nullptr) && read > 0) {
        if (json->size() + read > kReleaseJsonMax) {
            tooBig = true;
            TerminateProcess(pi.hProcess, 1);
            break;
        }
        json->append(buffer, read);
    }
    CloseHandle(readEnd);
    WaitForSingleObject(pi.hProcess, 5000);
    SetEvent(finished);
    watchdog.join();
    CloseHandle(finished);

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    return !tooBig && exitCode == 0 && !json->empty();
}

const char* PackageArch() {
#if defined(_M_ARM64)
    return "arm64";
#else
    return "x64";
#endif
}

namespace {

// The package for this machine's CPU: arm64 on an ARM64 PC, also for an x64 build running there
// under emulation (the update moves it to the native build), else this build's own
std::vector<std::string> PreferredPackageArchs() {
    USHORT processMachine = 0, nativeMachine = 0;
    bool arm64Pc = IsWow64Process2(GetCurrentProcess(), &processMachine, &nativeMachine) &&
                   nativeMachine == IMAGE_FILE_MACHINE_ARM64;
    std::vector<std::string> archs;
    if (arm64Pc) archs.push_back("arm64");
    if (archs.empty() || archs[0] != PackageArch()) archs.push_back(PackageArch());
    return archs;
}

bool FindAssetWithSuffix(const std::string& json, const std::string& suffix, ReleaseAsset* asset) {
    const std::string urlKey = "\"browser_download_url\"";
    size_t searchFrom = json.find("\"assets\"");
    if (searchFrom == std::string::npos) return false;
    size_t objectStart = searchFrom;
    for (size_t k = json.find(urlKey, searchFrom); k != std::string::npos; k = json.find(urlKey, k + 1)) {
        std::string url = JsonString(json, "browser_download_url", k, json.size());
        if (url.size() > suffix.size() && url.compare(url.size() - suffix.size(), suffix.size(), suffix) == 0) {
            // This asset's other fields come before its URL (the last field of an asset)
            asset->url = ToWide(url);
            std::string digest = JsonString(json, "digest", objectStart, k);
            asset->sha256 = digest.rfind("sha256:", 0) == 0 ? digest.substr(7) : std::string();
            size_t sizeKey = json.find("\"size\"", objectStart);
            asset->size = 0;
            if (sizeKey != std::string::npos && sizeKey < k) {
                asset->size = _strtoui64(json.c_str() + json.find(':', sizeKey) + 1, nullptr, 10);
            }
            return true;
        }
        objectStart = k + urlKey.size();
    }
    return false;
}

}  // namespace

bool FindWindowsAsset(const std::string& json, ReleaseAsset* asset) {
    for (const std::string& arch : PreferredPackageArchs()) {
        if (FindAssetWithSuffix(json, "-win-" + arch + ".zip", asset)) return true;
    }
    return false;
}

// ===========================================================================
// Installer
// ===========================================================================
UpdateInstaller& UpdateInstaller::Instance() {
    static UpdateInstaller instance;
    return instance;
}

UpdateInstaller::~UpdateInstaller() {
    if (worker_.joinable()) worker_.detach();  // Process exit: nothing to wait for
}

void UpdateInstaller::WaitForSwap(unsigned long timeoutMs) {
    if (swapLock_.try_lock_for(std::chrono::milliseconds(timeoutMs))) swapLock_.unlock();
}

std::wstring UpdateInstaller::Error() const {
    std::lock_guard<std::mutex> guard(mutex_);
    return error_;
}

bool UpdateInstaller::Fail(const std::wstring& message) {
    {
        std::lock_guard<std::mutex> guard(mutex_);
        error_ = message;
    }
    state_.store(State::Failed);
    return false;
}

void UpdateInstaller::Start(const ReleaseAsset& asset, HWND notify) {
    State s = state_.load();
    if (s == State::Downloading || s == State::Installing || s == State::Done) return;
    if (worker_.joinable()) worker_.join();
    progress_.store(0);
    state_.store(State::Downloading);
    worker_ = std::thread([this, asset, notify] { Run(asset, notify); });
}

void UpdateInstaller::Run(ReleaseAsset asset, HWND notify) {
    auto finish = [&](bool ok) { PostMessageW(notify, WM_UPDATE_RESULT, ok ? 1 : 0, 0); };

    // 1. Download (and check it is the file the release lists)
    std::string zip;
    bool downloaded = HttpGet(asset.url, &zip, kMaxPackage, [this](uint64_t got, uint64_t total) {
        if (total) progress_.store(static_cast<int>(got * 100 / total));
    });
    if (!downloaded) return finish(Fail(L"không tải được bản mới"));
    if (asset.size && zip.size() != asset.size) return finish(Fail(L"tệp tải về không đủ dung lượng"));
    if (!asset.sha256.empty() && Sha256Hex(zip) != asset.sha256) {
        return finish(Fail(L"tệp tải về không khớp mã kiểm tra SHA-256"));
    }
    state_.store(State::Installing);

    // 2. Unpack into a fresh temporary folder with Windows' own tar (Windows 10 1803+)
    std::wstring work = CreateWorkspace();
    if (work.empty()) return finish(Fail(L"không tạo được thư mục tạm"));
    std::wstring zipPath = work + L"\\package.zip";
    std::wstring unpacked = work + L"\\files";
    CreateDirectoryW(unpacked.c_str(), nullptr);
    HANDLE file = CreateFileW(zipPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD written = 0;
    bool saved = file != INVALID_HANDLE_VALUE &&
                 WriteFile(file, zip.data(), static_cast<DWORD>(zip.size()), &written, nullptr) &&
                 written == zip.size();
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    wchar_t system[MAX_PATH];
    GetSystemDirectoryW(system, MAX_PATH);
    std::wstring tar = L"\"" + std::wstring(system) + L"\\tar.exe\" -xf \"" + zipPath + L"\" -C \"" + unpacked + L"\"";
    if (!saved || !RunAndWait(tar, 60000)) {
        DeleteTree(work);
        return finish(Fail(L"không giải nén được bản mới"));
    }
    // The package is GoNhanh.exe + bin\ at its root (or inside one top folder)
    std::wstring root = unpacked;
    if (!FileExists(root + L"\\GoNhanh.exe")) {
        WIN32_FIND_DATAW fd;
        HANDLE find = FindFirstFileW((unpacked + L"\\*").c_str(), &fd);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                std::wstring name = fd.cFileName;
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && name != L"." && name != L".." &&
                    FileExists(unpacked + L"\\" + name + L"\\GoNhanh.exe")) {
                    root = unpacked + L"\\" + name;
                }
            } while (FindNextFileW(find, &fd));
            FindClose(find);
        }
    }
    if (!FileExists(root + L"\\GoNhanh.exe")) {
        DeleteTree(work);
        return finish(Fail(L"gói cập nhật không có GoNhanh.exe"));
    }

    // 3. Swap the files: rename what is there to *.old (also the running exe), copy the new ones
    std::lock_guard<std::timed_mutex> swapping(swapLock_);  // Quitting waits for this (WaitForSwap)
    const std::wstring self = ExePath();
    const std::wstring appDir = DirOf(self);
    std::vector<std::wstring> files;
    ListFiles(root, L"", &files);
    struct Swap { std::wstring target, backup; };
    std::vector<Swap> done;
    auto rollback = [&] {
        for (auto it = done.rbegin(); it != done.rend(); ++it) {
            DeleteFileW(it->target.c_str());
            if (!it->backup.empty()) MoveFileExW(it->backup.c_str(), it->target.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    };
    // *.old files an earlier update made and couldn't delete yet: the only ones this may replace
    const std::vector<std::wstring> ourLeftovers = UpdateLeftoverFiles();
    auto isOurLeftover = [&](const std::wstring& path) {
        for (const auto& p : ourLeftovers) {
            if (_wcsicmp(p.c_str(), path.c_str()) == 0) return true;
        }
        return false;
    };
    bool swapped = !self.empty();
    for (const auto& rel : files) {
        if (!swapped) break;
        // The app may be named gonhanh.exe (dev build): replace this exe, whatever its name
        std::wstring target = _wcsicmp(rel.c_str(), L"GoNhanh.exe") == 0 ? self : appDir + L"\\" + rel;
        CreateDirectoryW(DirOf(target).c_str(), nullptr);
        Swap swap{ target, L"" };
        if (FileExists(target)) {
            // In a shared folder a README.txt may be someone else's: keep it, skip the package's
            if (_wcsicmp(rel.c_str(), L"README.txt") == 0 && !IsGoNhanhReadme(target)) continue;
            // Back up under a name no other file uses: never delete or overwrite a file this
            // update doesn't own (a user's README.txt.old in Downloads)
            swap.backup = target + L".old";
            if (FileExists(swap.backup) && isOurLeftover(swap.backup)) DeleteFileW(swap.backup.c_str());
            for (int n = 1; FileExists(swap.backup) && n < 100; ++n) {
                swap.backup = target + L"." + std::to_wstring(n) + L".old";
            }
            if (FileExists(swap.backup) || !MoveFileExW(target.c_str(), swap.backup.c_str(), 0)) {
                swapped = false;
                break;
            }
        }
        done.push_back(swap);
        if (!CopyFileW((root + L"\\" + rel).c_str(), target.c_str(), FALSE)) swapped = false;
    }
    DeleteTree(work);
    if (!swapped) {
        rollback();
        return finish(Fail(L"không ghi được vào thư mục của Gõ Nhanh"));
    }
    // The new version deletes exactly these when it starts (CleanupUpdateLeftovers)
    std::vector<std::wstring> backups;
    for (const auto& swap : done) {
        if (!swap.backup.empty()) backups.push_back(swap.backup);
    }
    WriteLeftovers(backups);

    // 4. Start the new version; it closes this instance (see --replace in WinMain)
    std::wstring commandLine = L"\"" + self + L"\" --replace=" + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(self.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, appDir.c_str(), &si,
                        &pi)) {
        rollback();
        WriteLeftovers({});
        return finish(Fail(L"không khởi động được bản mới"));
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    state_.store(State::Done);
    finish(true);
}

bool IsGoNhanhReadme(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    char head[16] = {};
    DWORD read = 0;
    ReadFile(file, head, sizeof(head), &read, nullptr);
    CloseHandle(file);
    const char title[] = "G\xC3\xB5 Nhanh";  // UTF-8
    const char* text = head;
    if (read >= 3 && memcmp(head, "\xEF\xBB\xBF", 3) == 0) {  // BOM, if an editor added one
        text += 3;
        read -= 3;
    }
    return read >= sizeof(title) - 1 && memcmp(text, title, sizeof(title) - 1) == 0;
}

namespace {

// HKCU is writable by every program the user runs, including ones without administrator rights,
// while GoNhanh may run elevated: a listed path is acted on only if it is the backup an update
// makes of a packaged file, in this app's folder. That is <app>\<exe name>.old, <app>\README.txt.old
// or <app>\bin\gonhanh.exe.old, with an optional number before ".old" (README.txt.2.old).
bool IsUpdateBackupPath(const std::wstring& path) {
    wchar_t full[MAX_PATH];
    DWORD n = GetFullPathNameW(path.c_str(), MAX_PATH, full, nullptr);  // Resolves "..", "."
    if (n == 0 || n >= MAX_PATH) return false;
    const std::wstring file(full, n);
    const std::wstring dir = DirOf(file);
    const std::wstring name = file.substr(dir.size() + 1);
    const std::wstring exe = ExePath();
    const std::wstring appDir = DirOf(exe);
    if (appDir.empty() || dir.empty()) return false;

    std::vector<std::wstring> bases;
    if (_wcsicmp(dir.c_str(), appDir.c_str()) == 0) {
        bases = { exe.substr(appDir.size() + 1), L"README.txt" };
    } else if (_wcsicmp(dir.c_str(), (appDir + L"\\bin").c_str()) == 0) {
        bases = { L"gonhanh.exe" };
    } else {
        return false;
    }
    const std::wstring suffix = L".old";
    if (name.size() <= suffix.size() || _wcsicmp(name.c_str() + name.size() - suffix.size(), suffix.c_str()) != 0) {
        return false;
    }
    const std::wstring stem = name.substr(0, name.size() - suffix.size());  // README.txt or README.txt.2
    for (const auto& base : bases) {
        if (_wcsicmp(stem.c_str(), base.c_str()) == 0) return true;
        if (stem.size() > base.size() + 1 && _wcsnicmp(stem.c_str(), base.c_str(), base.size()) == 0 &&
            stem[base.size()] == L'.') {
            std::wstring number = stem.substr(base.size() + 1);
            if (number.size() <= 3 &&
                std::all_of(number.begin(), number.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; })) {
                return true;
            }
        }
    }
    return false;
}

}  // namespace

std::vector<std::wstring> UpdateLeftoverFiles() {
    std::vector<std::wstring> paths;
    DWORD bytes = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, kLeftoversValue, RRF_RT_REG_MULTI_SZ, nullptr, nullptr,
                     &bytes) != ERROR_SUCCESS ||
        bytes == 0) {
        return paths;
    }
    std::wstring buf(bytes / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, kLeftoversValue, RRF_RT_REG_MULTI_SZ, nullptr, buf.data(),
                     &bytes) != ERROR_SUCCESS) {
        return paths;
    }
    for (const wchar_t* p = buf.c_str(); *p; p += wcslen(p) + 1) {
        if (IsUpdateBackupPath(p)) paths.emplace_back(p);  // Anything else is ignored, never deleted
    }
    return paths;
}

void CleanupUpdateLeftovers() {
    std::vector<std::wstring> paths = UpdateLeftoverFiles();
    if (paths.empty()) return;
    std::vector<std::wstring> stillThere;  // Still in use (e.g. the previous version not gone yet)
    for (const auto& path : paths) {
        if (!DeleteFileW(path.c_str())) {
            DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) stillThere.push_back(path);
        }
    }
    WriteLeftovers(stillThere);
}

}  // namespace gonhanh
