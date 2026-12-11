#pragma once
#include <string>

namespace gonhanh {

// Removes Gõ Nhanh from this PC. The release is a zip with no installer, so deleting the folder
// would leave the startup task, the PATH entry and the Start menu shortcut pointing nowhere.
//  - startup task + Run entry, `gonhanh` on PATH, Start menu shortcut
//  - with `removeSettings`, HKCU\Software\GoNhanh (settings, shortcuts table, remembered apps)
//  - GoNhanh's own files (GoNhanh.exe, its README.txt, bin\gonhanh.exe, *.old) a few seconds
//    after this process exits, then the bin\ and app folders if that left them empty; other
//    files in the folder are never touched
// The caller then quits. Returns false with `error` set if the startup task couldn't be removed
// (needs administrator rights); everything else is still done.
// Test mode (GONHANH_TEST_INPUT=1) leaves the user's task, PATH and shortcut alone.
bool UninstallGoNhanh(bool removeSettings, std::wstring* error);

}  // namespace gonhanh
