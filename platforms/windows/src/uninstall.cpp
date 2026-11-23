#include "uninstall.h"
#include "autostart.h"
#include "cli_path.h"
#include "start_menu.h"
#include <windows.h>

namespace gonhanh {

namespace {

std::wstring ExePath() {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? std::wstring(path, n) : std::wstring();
}

// The README.txt next to the exe is ours if it starts with the package's title ("Gõ Nhanh"): a
// README.txt of something else in a shared folder stays
bool IsOurReadme(const std::wstring& path) {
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

// A hidden cmd that waits for this process to be gone, then deletes the known files
void ScheduleFileDeletion() {
    const std::wstring exe = ExePath();
    size_t slash = exe.find_last_of(L'\\');
    if (slash == std::wstring::npos) return;
    const std::wstring dir = exe.substr(0, slash);
    const std::wstring bin = dir + L"\\bin";
    const std::wstring readme = dir + L"\\README.txt";
    auto q = [](const std::wstring& s) { return L"\"" + s + L"\""; };
    wchar_t system[MAX_PATH];
    GetSystemDirectoryW(system, MAX_PATH);
    std::wstring script =
        L"ping -n 4 127.0.0.1 >nul"                                   // ~3 s: this process exits meanwhile
        L" & del /f /q " + q(exe) + L" " + q(dir + L"\\*.old") +
        (IsOurReadme(readme) ? L" " + q(readme) : std::wstring()) +
        L" " + q(bin + L"\\gonhanh.exe") + L" " + q(bin + L"\\*.old") +
        L" & rmdir " + q(bin) + L" & rmdir " + q(dir);               // Only if empty
    std::wstring commandLine = q(std::wstring(system) + L"\\cmd.exe") + L" /d /c \"" + script + L"\"";
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    // Not from inside the app folder, or rmdir of it would fail
    if (CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, system, &si,
                       &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

}  // namespace

bool UninstallGoNhanh(bool removeSettings, std::wstring* error) {
    bool ok = RemoveStartup();
    if (!ok && error) {
        *error = L"Không gỡ được tác vụ khởi động \"GoNhanh autostart\" (cần quyền quản trị). "
                 L"Có thể xóa nó trong Task Scheduler.";
    }
    if (!IsTestMode()) SetCliOnPath(false);
    SyncStartMenuShortcut(false);  // In test mode only the "(test)" shortcut
    if (removeSettings) RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\GoNhanh");
    ScheduleFileDeletion();
    return ok;
}

}  // namespace gonhanh
