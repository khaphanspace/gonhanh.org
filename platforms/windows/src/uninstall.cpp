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

// A hidden cmd that waits for this process to be gone, then deletes the known files
void ScheduleFileDeletion() {
    const std::wstring exe = ExePath();
    size_t slash = exe.find_last_of(L'\\');
    if (slash == std::wstring::npos) return;
    const std::wstring dir = exe.substr(0, slash);
    const std::wstring bin = dir + L"\\bin";
    auto q = [](const std::wstring& s) { return L"\"" + s + L"\""; };
    wchar_t system[MAX_PATH];
    GetSystemDirectoryW(system, MAX_PATH);
    std::wstring script =
        L"ping -n 4 127.0.0.1 >nul"                                   // ~3 s: this process exits meanwhile
        L" & del /f /q " + q(exe) + L" " + q(dir + L"\\*.old") +
        L" " + q(bin + L"\\gonhanh.exe") + L" " + q(bin + L"\\README.txt") + L" " + q(bin + L"\\*.old") +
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
    if (!IsTestMode()) {
        SetCliOnPath(false);
        SyncStartMenuShortcut(false);
    } else {
        SyncStartMenuShortcut(false);  // The test shortcut ("Gõ Nhanh (test).lnk")
    }
    if (removeSettings) RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\GoNhanh");
    ScheduleFileDeletion();
    return ok;
}

}  // namespace gonhanh
