#pragma once
#include <string>

namespace gonhanh {

// Removes Gõ Nhanh from this PC. The release is a zip with no installer, so deleting the folder
// would leave the startup task, the PATH entry and the Start menu shortcut pointing nowhere.
//  - startup task + Run entry, `gonhanh` on PATH, Start menu shortcut
//  - with `removeSettings`, HKCU\Software\GoNhanh (settings, shortcuts table, remembered apps)
//  - GoNhanh's own files (GoNhanh.exe, its README.txt, bin\gonhanh.exe, *.old) once this
//    process has exited (see FinishUninstall), then the bin\ and app folders if that left them
//    empty; other files in the folder are never touched
// The caller then quits, calling FinishUninstall last. Returns false with `error` set if the startup task couldn't be removed
// (needs administrator rights); everything else is still done.
// Test mode (GONHANH_TEST_INPUT=1) leaves the user's task, PATH and shortcut alone.
bool UninstallGoNhanh(bool removeSettings, std::wstring* error);

// Right before the process exits, after any warning the user may leave open: starts the helper
// that deletes the files once this process is gone. Does nothing unless UninstallGoNhanh ran.
void FinishUninstall();

}  // namespace gonhanh
