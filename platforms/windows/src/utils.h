#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace gonhanh {

// The arguments after the program path, split like argv. Switches are matched against whole
// arguments, never searched for in the command line: the path itself may contain "--uninstall".
std::vector<std::wstring> CommandLineArgs(const wchar_t* commandLine);
bool HasArg(const std::vector<std::wstring>& args, const wchar_t* name);
// The value of "--name=value" (pass "--name="), or nullptr if no argument starts with it
const wchar_t* ArgValue(const std::vector<std::wstring>& args, const wchar_t* prefix);

// Sound utilities
void PlayToggleSound();

// Return pages the process isn't actively using to the OS (they fault back in on demand).
// Called when the app goes idle in the tray: after startup and after closing its windows.
void TrimWorkingSet();

// Logging utilities
void LogError(const std::wstring& message);
void LogInfo(const std::wstring& message);

} // namespace gonhanh
