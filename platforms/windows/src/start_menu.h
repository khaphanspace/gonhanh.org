#pragma once

namespace gonhanh {

// "Gõ Nhanh" in the Start menu (%APPDATA%\Microsoft\Windows\Start Menu\Programs\Gõ Nhanh.lnk).
// The release is a zip, so nothing else puts the app there. On: creates the shortcut, or points
// it at this exe if GoNhanh moved (or it was the former WPF app's); off: deletes it. Test mode
// (GONHANH_TEST_INPUT=1) never creates one and only removes "Gõ Nhanh (test).lnk".
// Reading a shortcut loads shell COM objects, so a call with the same `on` as the last one does
// nothing unless `force` (startup and uninstall check it fully; Settings::Save only on a change).
void SyncStartMenuShortcut(bool on, bool force = false);

}  // namespace gonhanh
