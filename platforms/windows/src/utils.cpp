#include "utils.h"
#include <shellapi.h>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <malloc.h>

namespace gonhanh {

std::vector<std::wstring> CommandLineArgs(const wchar_t* commandLine) {
    std::vector<std::wstring> args;
    if (!commandLine) return args;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(commandLine, &argc);
    if (!argv) return args;
    for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);  // argv[0] is the program path
    LocalFree(argv);
    return args;
}

bool HasArg(const std::vector<std::wstring>& args, const wchar_t* name) {
    for (const auto& arg : args) {
        if (arg == name) return true;
    }
    return false;
}

const wchar_t* ArgValue(const std::vector<std::wstring>& args, const wchar_t* prefix) {
    const size_t n = wcslen(prefix);
    for (const auto& arg : args) {
        if (arg.compare(0, n, prefix) == 0) return arg.c_str() + n;
    }
    return nullptr;
}

void PlayToggleSound() {
    // Play system beep sound (simple, no external dependencies)
    // MB_OK = 0x00000000 (default beep sound)
    MessageBeep(MB_OK);
}

void TrimWorkingSet() {
    // Release the CRT/Rust heaps' free pages too, then empty the working set
    _heapmin();
    SetProcessWorkingSetSizeEx(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1), 0);
}

static std::wstring GetTimestamp() {
    auto now = std::time(nullptr);
    struct tm tm;
    localtime_s(&tm, &now);  // Thread-safe version

    std::wostringstream wss;
    wss << std::put_time(&tm, L"%Y-%m-%d %H:%M:%S");
    return wss.str();
}

void LogError(const std::wstring& message) {
    std::wstring log = L"[ERROR] [" + GetTimestamp() + L"] " + message + L"\n";
    OutputDebugStringW(log.c_str());
}

void LogInfo(const std::wstring& message) {
    std::wstring log = L"[INFO] [" + GetTimestamp() + L"] " + message + L"\n";
    OutputDebugStringW(log.c_str());
}

} // namespace gonhanh
