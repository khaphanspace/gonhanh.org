#pragma once

namespace gonhanh {

// Gõ Nhanh's startup task in Task Scheduler ("GoNhanh autostart <SID>").
//
// autoStart: the task has a logon trigger. Explorer starts the HKCU\...\Run entries one after
// another, each waiting for the previous one, well after sign-in (about 80 s with a handful of
// apps), so an input method registered there comes up last. A logon task starts at sign-in, in
// parallel. If the task can't be registered, falls back to Run.
//
// elevated: the task runs with the highest run level, so Gõ Nhanh has administrator rights and
// can type into elevated apps (Windows blocks input from a normal process into them). Only an
// elevated process may register such a task; once it exists, starting it needs no UAC prompt.
//
// Neither: the task and the Run entry are removed.
//
// Returns at once: a background thread does the work. The task is only rewritten when it
// differs, and a state already requested in this process is not applied again.
void SetStartup(bool autoStart, bool elevated);

// Exit or sign-out: waits (up to `timeoutMs`) until the worker has written the last requested
// state, so autostart turned off right before quitting still removes the task
void FinishStartupChanges(unsigned long timeoutMs);

// Uninstall: deletes the startup task and the Run entry now (not on the worker). False if the
// task couldn't be deleted (an elevated task needs administrator rights).
bool RemoveStartup();

// This process has administrator rights (elevated token)
bool IsProcessElevated();

// Exit code of an elevated copy (--elevate=<pid>) that UAC started as another account (a standard
// user entering an administrator's password): it would use that account's settings and startup
// task, so it leaves the running instance alone and exits with this code
inline constexpr unsigned long kExitElevatedOtherAccount = 4;

// GONHANH_TEST_INPUT=1 (test scripts): the startup task and Run entry are left alone and a
// normal start doesn't hand over to the elevated task
bool IsTestMode();

// The process was started by the startup task (its command line carries the task's marker)
bool IsStartedByTask(const wchar_t* commandLine);

// Starts the startup task if it runs this exe elevated. Lets a normal start (Start menu, `gonhanh
// start`) hand over to an elevated instance without a UAC prompt. True if the task was started.
bool RunElevatedTask();

}  // namespace gonhanh
