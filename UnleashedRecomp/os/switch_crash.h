#pragma once

#if defined(__SWITCH__)

// [Switch] Crash reports. A CPU exception (the libnx user exception handler, after nx_crash_handler.c of the
// battd_nx port) appends a report to crash.log next to the NRO when [Switch] SwitchLog is on (off by default since
// 1.0.0: no log files), and then breaks so that Atmosphère writes its own crash report. A lost GPU appends what the
// deko3d back end read from the channel; deko3d itself aborts at the next submission.
//
// A CPU report has the faulting pc, lr, far and esr, the registers, the frame-pointer chain, the return addresses
// found on the stack and a dump of it; offsets into the executable are "+0x..." on "[crash]" lines, which
// tools/switch-cpu-profile.py names.
namespace os::switch_crash
{
    // Ends the program with a report that names `what` and where it was called. abort() and libnx's diagAbortWithResult
    // (deko3d's way out) make the same report.
    [[noreturn]] void Abort(const char* what);

    // `writeLog` (SwitchLog): reports go to crash.log; without it nothing is written.
    // `test` (SwitchCrashTest): with the log, a deliberate end 30 s later.
    void Init(bool writeLog, int32_t test = 0);

    // Every line of the back end's log, from any thread: its report of a lost GPU goes to crash.log as well.
    void OnRendererMessage(const char* message);
}

#endif
