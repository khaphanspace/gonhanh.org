#include "autostart.h"
#include "utils.h"

#include <windows.h>
#include <sddl.h>
#include <taskschd.h>
#include <wrl/client.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace gonhanh {

namespace {

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"GoNhanh";

std::wstring ExePath() {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? std::wstring(path, n) : std::wstring();
}


class Bstr {
public:
    explicit Bstr(const std::wstring& s) : b_(SysAllocStringLen(s.data(), static_cast<UINT>(s.size()))) {}
    ~Bstr() { SysFreeString(b_); }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    operator BSTR() const { return b_; }

private:
    BSTR b_;
};

// VARIANT holding a string (VT_BSTR), or VT_EMPTY for an empty string
class VariantStr {
public:
    explicit VariantStr(const std::wstring& s = {}) {
        VariantInit(&v_);
        if (!s.empty()) {
            v_.vt = VT_BSTR;
            v_.bstrVal = SysAllocStringLen(s.data(), static_cast<UINT>(s.size()));
        }
    }
    ~VariantStr() { VariantClear(&v_); }
    VariantStr(const VariantStr&) = delete;
    VariantStr& operator=(const VariantStr&) = delete;
    operator VARIANT() const { return v_; }

private:
    VARIANT v_;
};

// This user's SID ("S-1-5-21-...") and account name ("PC\name")
bool CurrentUser(std::wstring* sid, std::wstring* account) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> buf(size);
    bool ok = size > 0 && GetTokenInformation(token, TokenUser, buf.data(), size, &size);
    CloseHandle(token);
    if (!ok) return false;
    PSID psid = reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid;

    wchar_t* sidText = nullptr;
    if (!ConvertSidToStringSidW(psid, &sidText)) return false;
    *sid = sidText;
    LocalFree(sidText);

    wchar_t name[256], domain[256];
    DWORD nameLen = 256, domainLen = 256;
    SID_NAME_USE use;
    if (LookupAccountSidW(nullptr, psid, name, &nameLen, domain, &domainLen, &use)) {
        *account = std::wstring(domain) + L"\\" + name;
    } else {
        *account = *sid;
    }
    return true;
}

void SetRunEntry(bool on, const std::wstring& exe) {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
        return;
    }
    if (on && !exe.empty()) {
        std::wstring quoted = L"\"" + exe + L"\"";
        wchar_t current[MAX_PATH + 3] = {};
        DWORD size = sizeof(current) - sizeof(wchar_t);  // keep a terminator
        DWORD type = 0;
        bool same = RegQueryValueExW(key, kRunValue, nullptr, &type, reinterpret_cast<LPBYTE>(current), &size) ==
                        ERROR_SUCCESS &&
                    type == REG_SZ && _wcsicmp(current, quoted.c_str()) == 0;
        if (!same) {
            RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(quoted.c_str()),
                           static_cast<DWORD>((quoted.length() + 1) * sizeof(wchar_t)));
        }
    } else {
        RegDeleteValueW(key, kRunValue);
    }
    RegCloseKey(key);
}

// What the startup task should look like
struct TaskSpec {
    std::wstring exe;
    bool atLogon = false;   // logon trigger (auto-start); without it the task only runs on demand
    bool elevated = false;  // TASK_RUNLEVEL_HIGHEST: administrator rights without a UAC prompt
};

// Marks a start by the task, so a start without rights doesn't run the task again (a standard
// user's "highest" run level is still not elevated)
constexpr wchar_t kFromTaskArg[] = L"--from-task";

std::wstring TaskName(const std::wstring& sid) {
    return L"GoNhanh autostart " + sid;  // Task names are machine-wide: one task per user
}

// Runs `fn(service, root)` with a Task Scheduler connection on this thread
template <typename Fn>
bool WithTaskScheduler(Fn fn) {
    HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = false;
    {
        ComPtr<ITaskService> service;
        ComPtr<ITaskFolder> root;
        if (SUCCEEDED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service))) &&
            SUCCEEDED(service->Connect(VariantStr(), VariantStr(), VariantStr(), VariantStr())) &&
            SUCCEEDED(service->GetFolder(Bstr(L"\\"), &root))) {
            ok = fn(service.Get(), root.Get());
        }
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return ok;
}

// What the registered task does now. False if there is no (readable) task.
bool ReadTask(ITaskFolder* root, const std::wstring& name, TaskSpec* spec, bool* enabled) {
    ComPtr<IRegisteredTask> task;
    if (FAILED(root->GetTask(Bstr(name), &task))) return false;
    VARIANT_BOOL on = VARIANT_FALSE;
    task->get_Enabled(&on);
    *enabled = on != VARIANT_FALSE;

    ComPtr<ITaskDefinition> def;
    ComPtr<IActionCollection> actions;
    ComPtr<IAction> action;
    ComPtr<IExecAction> exec;
    if (FAILED(task->get_Definition(&def)) || FAILED(def->get_Actions(&actions)) ||
        FAILED(actions->get_Item(1, &action)) || FAILED(action.As(&exec))) {
        return false;
    }
    BSTR path = nullptr;
    BSTR args = nullptr;
    exec->get_Path(&path);
    exec->get_Arguments(&args);
    spec->exe = path ? path : L"";
    // A task from an earlier version starts the exe without --from-task: rewrite it
    if (!args || wcscmp(args, kFromTaskArg) != 0) spec->exe.clear();
    SysFreeString(path);
    SysFreeString(args);

    ComPtr<IPrincipal> principal;
    TASK_RUNLEVEL_TYPE level = TASK_RUNLEVEL_LUA;
    if (SUCCEEDED(def->get_Principal(&principal))) principal->get_RunLevel(&level);
    spec->elevated = level == TASK_RUNLEVEL_HIGHEST;

    ComPtr<ITriggerCollection> triggers;
    LONG count = 0;
    spec->atLogon = false;
    if (SUCCEEDED(def->get_Triggers(&triggers)) && SUCCEEDED(triggers->get_Count(&count))) {
        for (LONG i = 1; i <= count; i++) {
            ComPtr<ITrigger> trigger;
            TASK_TRIGGER_TYPE2 type;
            if (SUCCEEDED(triggers->get_Item(i, &trigger)) && SUCCEEDED(trigger->get_Type(&type)) &&
                type == TASK_TRIGGER_LOGON) {
                spec->atLogon = true;
            }
        }
    }
    return true;
}

bool RegisterTask(ITaskService* service, ITaskFolder* root, const std::wstring& name, const TaskSpec& spec,
                  const std::wstring& account) {
    ComPtr<ITaskDefinition> def;
    if (FAILED(service->NewTask(0, &def))) return false;

    ComPtr<IRegistrationInfo> info;
    if (SUCCEEDED(def->get_RegistrationInfo(&info))) {
        info->put_Author(Bstr(L"Gõ Nhanh"));
        info->put_Description(Bstr(L"Khởi động Gõ Nhanh khi đăng nhập / chạy với quyền quản trị "
                                   L"(bật/tắt trong Cài đặt của Gõ Nhanh)."));
    }

    // Runs as this user, in their session; "highest" gives an administrator their full rights
    // with no UAC prompt (registering such a task needs those rights, hence the one prompt)
    ComPtr<IPrincipal> principal;
    if (FAILED(def->get_Principal(&principal))) return false;
    principal->put_UserId(Bstr(account));
    principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
    principal->put_RunLevel(spec.elevated ? TASK_RUNLEVEL_HIGHEST : TASK_RUNLEVEL_LUA);

    // The defaults suit maintenance jobs, not an app that runs all day: they would skip the
    // start on battery, kill it after 72 hours and run it at low priority (7, which also lowers
    // its I/O and memory priority). 4 is normal; the app raises its own CPU priority.
    ComPtr<ITaskSettings> settings;
    if (FAILED(def->get_Settings(&settings))) return false;
    settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
    settings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
    settings->put_ExecutionTimeLimit(Bstr(L"PT0S"));
    settings->put_Priority(4);
    settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
    settings->put_StartWhenAvailable(VARIANT_FALSE);
    settings->put_AllowDemandStart(VARIANT_TRUE);
    settings->put_Enabled(VARIANT_TRUE);
    ComPtr<IIdleSettings> idle;
    if (SUCCEEDED(settings->get_IdleSettings(&idle))) idle->put_StopOnIdleEnd(VARIANT_FALSE);

    // When this user signs in, with no delay
    if (spec.atLogon) {
        ComPtr<ITriggerCollection> triggers;
        ComPtr<ITrigger> trigger;
        ComPtr<ILogonTrigger> logon;
        if (FAILED(def->get_Triggers(&triggers)) || FAILED(triggers->Create(TASK_TRIGGER_LOGON, &trigger)) ||
            FAILED(trigger.As(&logon))) {
            return false;
        }
        logon->put_UserId(Bstr(account));
    }

    ComPtr<IActionCollection> actions;
    ComPtr<IAction> action;
    ComPtr<IExecAction> exec;
    if (FAILED(def->get_Actions(&actions)) || FAILED(actions->Create(TASK_ACTION_EXEC, &action)) ||
        FAILED(action.As(&exec))) {
        return false;
    }
    exec->put_Path(Bstr(spec.exe));
    exec->put_Arguments(Bstr(kFromTaskArg));
    size_t slash = spec.exe.find_last_of(L'\\');
    if (slash != std::wstring::npos) exec->put_WorkingDirectory(Bstr(spec.exe.substr(0, slash)));

    ComPtr<IRegisteredTask> registered;
    return SUCCEEDED(root->RegisterTaskDefinition(Bstr(name), def.Get(), TASK_CREATE_OR_UPDATE,
                                                  VariantStr(account), VariantStr(),
                                                  TASK_LOGON_INTERACTIVE_TOKEN, VariantStr(), &registered));
}

// Brings the task in line with `autoStart` / `elevated`. Returns true when it starts this exe
// at sign-in (so no Run entry is needed).
bool ApplyTask(bool autoStart, bool elevated, const std::wstring& exe) {
    std::wstring sid, account;
    if (!CurrentUser(&sid, &account)) return false;
    const std::wstring name = TaskName(sid);
    TaskSpec want{ exe, autoStart, elevated };

    return WithTaskScheduler([&](ITaskService* service, ITaskFolder* root) {
        if (!autoStart && !elevated) {
            root->DeleteTask(Bstr(name), 0);
            return false;
        }
        TaskSpec have;
        bool enabled = false;
        bool exists = ReadTask(root, name, &have, &enabled);
        bool sameExe = exists && _wcsicmp(have.exe.c_str(), exe.c_str()) == 0;
        if (exists && enabled && sameExe && have.atLogon == autoStart && have.elevated == elevated) {
            return autoStart;
        }
        if (RegisterTask(service, root, name, want, account)) return autoStart;
        // Not allowed to write it (an elevated task can only be registered with administrator
        // rights): an existing task that already starts this exe at sign-in still does the job
        return autoStart && enabled && sameExe && have.atLogon;
    });
}

void Apply(bool autoStart, bool elevated) {
    std::wstring exe = ExePath();
    bool task = !exe.empty() && ApplyTask(autoStart, elevated, exe);
    // Run entry only when no task starts GoNhanh at sign-in (also removes a Run entry left by
    // earlier versions once the task exists)
    SetRunEntry(autoStart && !task, exe);
}

// The SetStartup worker's state, shared with RemoveStartup
struct StartupWorker {
    std::mutex lock;
    std::condition_variable idle;
    int requested = -1;  // -1 before the first call, else autoStart | elevated << 1
    int applied = -1;
    bool working = false;
    bool removed = false;  // Uninstalling: no more task or Run entry writes
};
StartupWorker g_worker;

}  // namespace

// Task Scheduler calls can take seconds (3 s seen deleting a task). The caller is the UI thread,
// which also runs the keyboard hook: blocking it stalls typing and can get the hook removed by
// Windows. So a worker applies the latest requested state.
void SetStartup(bool autoStart, bool elevated) {
    // Test mode (tools/*-test.ps1) runs a throwaway GoNhanh, possibly with other settings: it
    // must not rewrite the user's startup task or Run entry
    if (IsTestMode()) return;
    const int state = (autoStart ? 1 : 0) | (elevated ? 2 : 0);
    {
        std::lock_guard<std::mutex> guard(g_worker.lock);
        if (g_worker.removed || g_worker.requested == state) return;
        g_worker.requested = state;
        if (g_worker.working) return;  // the running worker picks up the new state
        g_worker.working = true;
    }
    std::thread([] {
        for (;;) {
            int want;
            {
                std::lock_guard<std::mutex> guard(g_worker.lock);
                want = g_worker.requested;
                if (want == g_worker.applied || g_worker.removed) {
                    g_worker.working = false;
                    break;
                }
            }
            Apply((want & 1) != 0, (want & 2) != 0);
            std::lock_guard<std::mutex> guard(g_worker.lock);
            g_worker.applied = want;
        }
        g_worker.idle.notify_all();
        // At startup this runs after main's trim: give back what Task Scheduler's COM used
        TrimWorkingSet();
    }).detach();
}

void FinishStartupChanges(unsigned long timeoutMs) {
    std::unique_lock<std::mutex> guard(g_worker.lock);
    g_worker.idle.wait_for(guard, std::chrono::milliseconds(timeoutMs), [] { return !g_worker.working; });
}

bool RemoveStartup() {
    // A worker still applying the startup state (uninstall right after launch) would write the
    // task or Run entry back after they are removed: stop further writes and let it finish first
    {
        std::unique_lock<std::mutex> guard(g_worker.lock);
        g_worker.removed = true;
        g_worker.idle.wait_for(guard, std::chrono::seconds(15), [] { return !g_worker.working; });
    }
    // Test mode never touches the user's startup state (the Run value is shared with the real
    // copy, and test mode never writes one): report success as if there was none
    if (IsTestMode()) return true;
    std::wstring exe = ExePath();
    SetRunEntry(false, exe);
    std::wstring sid, account;
    if (!CurrentUser(&sid, &account)) return false;
    const std::wstring name = TaskName(sid);
    return WithTaskScheduler([&](ITaskService*, ITaskFolder* root) {
        HRESULT hr = root->DeleteTask(Bstr(name), 0);
        return SUCCEEDED(hr) || hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    });
}

bool IsProcessElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation = {};
    DWORD size = sizeof(elevation);
    bool elevated = GetTokenInformation(token, TokenElevation, &elevation, size, &size) && elevation.TokenIsElevated;
    CloseHandle(token);
    return elevated;
}

bool IsTestMode() {
    wchar_t value[4] = {};
    return GetEnvironmentVariableW(L"GONHANH_TEST_INPUT", value, 4) > 0 && value[0] == L'1';
}

bool IsStartedByTask(const wchar_t* commandLine) {
    return HasArg(CommandLineArgs(commandLine), kFromTaskArg);  // A whole argument, not part of the path
}

bool RunElevatedTask() {
    std::wstring sid, account;
    if (!CurrentUser(&sid, &account)) return false;
    const std::wstring exe = ExePath();
    const std::wstring name = TaskName(sid);
    return WithTaskScheduler([&](ITaskService*, ITaskFolder* root) {
        TaskSpec have;
        bool enabled = false;
        if (!ReadTask(root, name, &have, &enabled) || !enabled || !have.elevated ||
            _wcsicmp(have.exe.c_str(), exe.c_str()) != 0) {
            return false;
        }
        ComPtr<IRegisteredTask> task;
        ComPtr<IRunningTask> running;
        return SUCCEEDED(root->GetTask(Bstr(name), &task)) && SUCCEEDED(task->Run(VariantStr(), &running));
    });
}

}  // namespace gonhanh
