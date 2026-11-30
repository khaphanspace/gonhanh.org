#include "start_menu.h"
#include "autostart.h"
#include <windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <string>

using Microsoft::WRL::ComPtr;

namespace gonhanh {

namespace {

std::wstring ShortcutPath() {
    PWSTR programs = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &programs))) return {};
    std::wstring path = std::wstring(programs) + (IsTestMode() ? L"\\Gõ Nhanh (test).lnk" : L"\\Gõ Nhanh.lnk");
    CoTaskMemFree(programs);
    return path;
}

// Target of an existing shortcut, "" if none or unreadable
std::wstring ShortcutTarget(const std::wstring& lnk) {
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    wchar_t target[MAX_PATH] = {};
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) &&
        SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Load(lnk.c_str(), STGM_READ))) {
        link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH);
    }
    return target;
}

}  // namespace

void SyncStartMenuShortcut(bool on, bool force) {
    // Settings::Save calls this on every save (Ctrl+Space, app switches...), on the thread that
    // runs the keyboard hook: only act when the setting changed since the last sync
    static int lastSynced = -1;
    if (!force && lastSynced == static_cast<int>(on)) return;
    lastSynced = on;
    // Test mode (tools/*-test.ps1) runs throwaway copies, which must not show up in Start and
    // Search. It only removes the "(test)" shortcut that earlier test builds created.
    if (IsTestMode()) on = false;
    std::wstring lnk = ShortcutPath();
    if (lnk.empty()) return;
    if (!on) {
        DeleteFileW(lnk.c_str());
        return;
    }
    wchar_t exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;

    HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    {
        DWORD attr = GetFileAttributesW(lnk.c_str());
        bool exists = attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
        if (!exists || _wcsicmp(ShortcutTarget(lnk).c_str(), exe) != 0) {
            std::wstring dir(exe, n);
            dir.resize(dir.find_last_of(L'\\'));
            ComPtr<IShellLinkW> link;
            ComPtr<IPersistFile> file;
            if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) &&
                SUCCEEDED(link.As(&file))) {
                link->SetPath(exe);
                link->SetWorkingDirectory(dir.c_str());
                link->SetDescription(L"Bộ gõ tiếng Việt");
                link->SetIconLocation(exe, 0);
                file->Save(lnk.c_str(), TRUE);
            }
        }
    }
    if (SUCCEEDED(init)) CoUninitialize();
}

}  // namespace gonhanh
