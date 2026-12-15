#include "uninstall.h"
#include "autostart.h"
#include "cli_path.h"
#include "start_menu.h"
#include "update_installer.h"
#include <windows.h>
#include <vector>

namespace gonhanh {

namespace {

std::wstring ExePath() {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? std::wstring(path, n) : std::wstring();
}

// A path quoted for `cmd /c`. cmd expands %NAME% even inside quotes, so every % is moved out of
// the quotes and escaped: "D:\a%TEMP%b" becomes "D:\a"^%"TEMP"^%"b", which cmd reads back as the
// same path (the text between two % then holds quotes, which no variable name has).
std::wstring CmdQuote(const std::wstring& s) {
    std::wstring out = L"\"";
    for (wchar_t c : s) {
        if (c == L'%') {
            out += L"\"^%\"";
        } else {
            out += c;
        }
    }
    return out + L"\"";
}

// Set by UninstallGoNhanh; the files go in FinishUninstall, as this process leaves
std::vector<std::wstring> g_leftovers;
bool g_deleteFiles = false;

// A hidden cmd that waits for this process to be gone, then deletes GoNhanh's own files by name
// (the exe, its README, bin\gonhanh.exe, and the *.old files an update left), never by wildcard
void ScheduleFileDeletion(const std::vector<std::wstring>& updateLeftovers) {
    const std::wstring exe = ExePath();
    size_t slash = exe.find_last_of(L'\\');
    if (slash == std::wstring::npos) return;
    const std::wstring dir = exe.substr(0, slash);
    const std::wstring bin = dir + L"\\bin";
    const std::wstring readme = dir + L"\\README.txt";
    std::vector<std::wstring> files = { exe, exe + L".old", bin + L"\\gonhanh.exe", bin + L"\\gonhanh.exe.old" };
    if (IsGoNhanhReadme(readme)) files.push_back(readme);  // Not a README.txt of something else
    files.insert(files.end(), updateLeftovers.begin(), updateLeftovers.end());

    wchar_t system[MAX_PATH];
    GetSystemDirectoryW(system, MAX_PATH);
    // The exe can only go once this process has exited, moments after this: retry about once a
    // second for up to 10 minutes (a slow shutdown), then the rest
    const std::wstring ping = CmdQuote(std::wstring(system) + L"\\ping.exe");
    const std::wstring qexe = CmdQuote(exe);
    std::wstring script = L"for /l %Z in (1,1,600) do @if exist " + qexe + L" (del /f /q " + qexe +
                          L" 2>nul & if exist " + qexe + L" " + ping + L" -n 2 127.0.0.1 >nul)";
    script += L" & del /f /q";
    for (const auto& file : files) script += L" " + CmdQuote(file);
    script += L" 2>nul & rmdir " + CmdQuote(bin) + L" 2>nul & rmdir " + CmdQuote(dir) + L" 2>nul";  // If empty
    std::wstring commandLine = CmdQuote(std::wstring(system) + L"\\cmd.exe") + L" /d /s /v:off /c \"" + script + L"\"";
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
    // Only this copy's bin, and tell Explorer before this process exits (new terminals then get
    // the new PATH); other Gõ Nhanh copies on PATH are theirs to keep
    if (!IsTestMode()) RemoveThisCliFromPath();
    SyncStartMenuShortcut(false, true);  // In test mode only the "(test)" shortcut
    g_leftovers = UpdateLeftoverFiles();  // Before the settings key goes
    g_deleteFiles = true;
    if (removeSettings) RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\GoNhanh");
    return ok;
}

void FinishUninstall() {
    if (!g_deleteFiles) return;
    g_deleteFiles = false;
    ScheduleFileDeletion(g_leftovers);
}

}  // namespace gonhanh
