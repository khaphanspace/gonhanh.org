#pragma once

namespace gonhanh {

// "Gõ Nhanh" in the Start menu (%APPDATA%\Microsoft\Windows\Start Menu\Programs\Gõ Nhanh.lnk).
// The release is a zip, so nothing else puts the app there. On: creates the shortcut, or points
// it at this exe if GoNhanh moved (or it was the former WPF app's); off: deletes it. Test mode
// (GONHANH_TEST_INPUT=1) uses "Gõ Nhanh (test).lnk" so tests never touch the user's shortcut.
void SyncStartMenuShortcut(bool on);

}  // namespace gonhanh
