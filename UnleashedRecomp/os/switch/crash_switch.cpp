#include <filesystem>
#include <string>
#include <vector>

#include <os/switch_crash.h>
#include <os/process.h>
#include <os/switch_cpu_profiler.h>
#include <os/switch_stall_watch.h>

#include <switch.h>
#include <switch_build_id.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cxxabi.h>
#include <exception>
#include <stdexcept>
#include <string>
#include <thread>

// See os/switch_crash.h. Nothing here takes a lock or allocates once a report has started: the thread that
// crashed may hold the heap's, stdio's or the profiler's. The report is formatted into a static buffer and
// written with the file system service directly (fsdev's FsFileSystem, not a FILE).

namespace
{
    // On sdmc, next to the NRO (Init fills them in from os::process::GetExecutableRoot()).
    char g_crashDirectory[256] = "/switch/UnleashedRecomp";
    char g_crashPath[288] = "/switch/UnleashedRecomp/crash.log";
    bool g_writeCrashLog = false; // SwitchLog: no log file at all without it.
    constexpr size_t STACK_DUMP_BYTES = 0x200;
    constexpr uint32_t BACKTRACE_DEPTH = 24;
    constexpr uint32_t STACK_SCAN_WORDS = 2048; // 16 KB of stack searched for return addresses.
    constexpr uint32_t STACK_SCAN_MAX = 32;

    // One report per process: a second thread that faults meanwhile waits for the first to break.
    std::atomic<bool> g_reporting{ false };

    char g_report[24 * 1024];
    size_t g_reportLength = 0;

    __attribute__((format(printf, 1, 2)))
    void Append(const char* format, ...)
    {
        if (g_reportLength >= sizeof(g_report) - 1)
            return;

        va_list args;
        va_start(args, format);
        const int written = vsnprintf(g_report + g_reportLength, sizeof(g_report) - g_reportLength, format, args);
        va_end(args);

        if (written > 0)
            g_reportLength = std::min(sizeof(g_report) - 1, g_reportLength + size_t(written));
    }

    uint64_t ModuleBase()
    {
        return os::switch_cpu_profiler::ModuleBase();
    }

    bool InModule(uint64_t address)
    {
        const uint64_t base = ModuleBase();
        return base != 0 && address >= base && address - base < os::switch_cpu_profiler::ModuleSize();
    }

    // "+0x..." for an address inside the executable (what tools/switch-cpu-profile.py names), the address otherwise.
    void AppendAddress(uint64_t address)
    {
        if (InModule(address))
            Append(" +0x%07llx", (unsigned long long)(address - ModuleBase()));
        else
            Append(" 0x%llx", (unsigned long long)address);
    }

    bool Readable(uint64_t address, size_t size)
    {
        if (address < 0x1000 || address + size < address)
            return false;

        uint64_t at = address;
        const uint64_t end = address + size;
        while (at < end)
        {
            MemoryInfo info{};
            u32 pageInfo = 0;
            if (R_FAILED(svcQueryMemory(&info, &pageInfo, at)) || info.type == MemType_Unmapped || (info.perm & Perm_R) == 0)
                return false;

            const uint64_t blockEnd = info.addr + info.size;
            if (blockEnd <= at)
                return false;
            at = blockEnd;
        }

        return true;
    }

    void AppendHeader(const char* what)
    {
        const uint64_t uptimeMs = armTicksToNs(armGetSystemTick()) / 1'000'000ull;
        u64 now = 0;
        timeGetCurrentTime(TimeType_UserSystemClock, &now);

        char name[48] = "unregistered";
        os::switch_cpu_profiler::TryGetCurrentThreadName(name, sizeof(name));
        u64 threadId = 0;
        svcGetThreadId(&threadId, CUR_THREAD_HANDLE);

        Append("\n[crash] ===== %s =====\n", what);
        Append("[crash] build %s; posix time %llu; %llu.%03llu s after boot of the process clock; %llu frames presented; "
            "thread %s (id 0x%llx); module base 0x%llx\n", UNLEASHED_RECOMP_SWITCH_BUILD_ID, (unsigned long long)now,
            (unsigned long long)(uptimeMs / 1000), (unsigned long long)(uptimeMs % 1000),
            (unsigned long long)os::switch_stall_watch::FrameCount(), name, (unsigned long long)threadId,
            (unsigned long long)ModuleBase());
    }

    // Appends the report to crash.log, with SwitchLog only.
    void WriteReport()
    {
        if (!g_writeCrashLog)
            return;

        if (FsFileSystem* fs = fsdevGetDeviceFileSystem("sdmc"))
        {
            fsFsCreateDirectory(fs, "/switch");
            fsFsCreateDirectory(fs, g_crashDirectory); // Both fail when they exist, which is fine.
            fsFsCreateFile(fs, g_crashPath, 0, 0);

            FsFile file;
            if (R_SUCCEEDED(fsFsOpenFile(fs, g_crashPath, FsOpenMode_Write | FsOpenMode_Append, &file)))
            {
                s64 size = 0;
                fsFileGetSize(&file, &size);
                fsFileWrite(&file, size, g_report, g_reportLength, FsWriteOption_Flush);
                fsFileClose(&file);
            }
        }
    }

    [[noreturn]] void Break()
    {
        svcBreak(BreakReason_Panic, 0, 0);
        for (;;)
            svcSleepThread(1'000'000'000ull);
    }

    const char* ExceptionName(u32 desc)
    {
        switch (desc)
        {
        case ThreadExceptionDesc_InstructionAbort: return "instruction abort";
        case ThreadExceptionDesc_MisalignedPC: return "misaligned pc";
        case ThreadExceptionDesc_MisalignedSP: return "misaligned sp";
        case ThreadExceptionDesc_SError: return "SError";
        case ThreadExceptionDesc_BadSVC: return "bad svc";
        case ThreadExceptionDesc_Trap: return "trap (undefined instruction, illegal state)";
        case ThreadExceptionDesc_Other: return "data abort or other (see esr)";
        default: return "unknown";
        }
    }

    // The frame-pointer chain from `fp`, the return addresses on the stack from `sp` and its first bytes.
    void AppendStack(uint64_t fp, uint64_t sp)
    {
        // Frame-pointer chain: [fp] is the caller's fp, [fp + 8] the return address.
        Append("[crash] frames");
        for (uint32_t depth = 0; depth < BACKTRACE_DEPTH && fp != 0 && Readable(fp, 16); depth++)
        {
            const uint64_t next = reinterpret_cast<const uint64_t*>(fp)[0];
            const uint64_t ret = reinterpret_cast<const uint64_t*>(fp)[1];
            if (ret == 0)
                break;
            AppendAddress(ret);
            if (next <= fp)
                break;
            fp = next;
        }
        Append("\n");

        // Return addresses on the stack (the frame-pointer chain misses leaf and frame-less code, and recompiled
        // functions often keep no frame pointer at all).
        Append("[crash] stack");
        uint32_t found = 0;
        for (uint32_t i = 0; i < STACK_SCAN_WORDS && found < STACK_SCAN_MAX; i++)
        {
            const uint64_t at = sp + uint64_t(i) * 8;
            if ((at & 0xFFF) == 0 || i == 0)
            {
                if (!Readable(at, 8))
                    break;
            }
            const uint64_t word = *reinterpret_cast<const uint64_t*>(at);
            if (InModule(word) && (word & 3) == 0)
            {
                AppendAddress(word);
                found++;
            }
        }
        Append("\n");

        if (Readable(sp, STACK_DUMP_BYTES))
        {
            for (size_t offset = 0; offset < STACK_DUMP_BYTES; offset += 0x20)
            {
                const uint64_t* q = reinterpret_cast<const uint64_t*>(sp + offset);
                Append("[crash]   sp+%03zx: %016llx %016llx %016llx %016llx\n", offset, (unsigned long long)q[0],
                    (unsigned long long)q[1], (unsigned long long)q[2], (unsigned long long)q[3]);
            }
        }
        else
        {
            Append("[crash]   stack unreadable\n");
        }
    }

    // An end that is not a CPU exception: abort (std::terminate, an exception nobody catches), libnx's and deko3d's
    // diagAbortWithResult, the game's KeBugCheck. Horizon only says "an error occurred" for them.
    [[noreturn]] void ReportAbort(const char* what, uint32_t result, uint64_t caller, uint64_t fp, uint64_t sp)
    {
        if (g_reporting.exchange(true))
        {
            for (;;)
                svcSleepThread(1'000'000'000ull);
        }

        g_reportLength = 0;
        AppendHeader("ABORT");
        Append("[crash] %s, result 0x%x (%04u-%04u); called from", what, result, 2000 + R_MODULE(result), R_DESCRIPTION(result));
        AppendAddress(caller);
        Append("\n");
        AppendStack(fp, sp);
        Append("[crash] ============== END ==============\n");
        WriteReport();
        svcBreak(BreakReason_Panic, result != 0 ? uintptr_t(&result) : 0, result != 0 ? sizeof(result) : 0);
        Break();
    }

}

// libnx turns user-mode exception handling on when these are defined. The handler runs on the thread that faulted,
// on this stack.
extern "C"
{
    alignas(16) __attribute__((used)) u8 __nx_exception_stack[0x8000];
    __attribute__((used)) u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

    __attribute__((used)) void __libnx_exception_handler(ThreadExceptionDump* context)
    {
        if (g_reporting.exchange(true))
        {
            for (;;)
                svcSleepThread(1'000'000'000ull);
        }

        // The fault first: if anything below fails, this line is still worth reading.
        AppendHeader("CPU EXCEPTION");
        Append("[crash] %s (0x%x); pc", ExceptionName(context->error_desc), context->error_desc);
        AppendAddress(context->pc.x);
        Append("; lr");
        AppendAddress(context->lr.x);
        Append("; far 0x%llx; esr 0x%08x; pstate 0x%08x\n", (unsigned long long)context->far.x, context->esr, context->pstate);

        for (uint32_t i = 0; i < 28; i += 4)
        {
            Append("[crash] x%-2u %016llx  x%-2u %016llx  x%-2u %016llx  x%-2u %016llx\n",
                i, (unsigned long long)context->cpu_gprs[i].x, i + 1, (unsigned long long)context->cpu_gprs[i + 1].x,
                i + 2, (unsigned long long)context->cpu_gprs[i + 2].x, i + 3, (unsigned long long)context->cpu_gprs[i + 3].x);
        }
        Append("[crash] x28 %016llx  fp  %016llx  sp  %016llx\n", (unsigned long long)context->cpu_gprs[28].x,
            (unsigned long long)context->fp.x, (unsigned long long)context->sp.x);

        AppendStack(context->fp.x, context->sp.x);

        Append("[crash] ============== END ==============\n");

        // Not stderr: the thread that faulted may hold its lock.
        WriteReport();
        Break();
    }
}

namespace
{
    // An exception that nobody catches (Horizon's library says nothing about it): its type and its text. The frames of the
    // throw are still on the stack: without a handler nothing is unwound.
    [[noreturn]] void OnTerminate()
    {
        static char s_text[384] = "std::terminate";
        if (const std::type_info* type = abi::__cxa_current_exception_type())
        {
            snprintf(s_text, sizeof(s_text), "an exception that nobody catches (%s)", type->name());
            try
            {
                throw;
            }
            catch (const std::exception& e)
            {
                snprintf(s_text, sizeof(s_text), "an exception that nobody catches (%s: %s)", type->name(), e.what());
            }
            catch (...)
            {
            }
        }
        os::switch_crash::Abort(s_text);
    }
}

// Both are weak or alone in their object file in the console's libraries, so these take their place.
extern "C"
{
    __attribute__((used, noinline)) void diagAbortWithResult(Result result)
    {
        ReportAbort("diagAbortWithResult", result, uint64_t(__builtin_return_address(0)), uint64_t(__builtin_frame_address(0)),
            uint64_t(__builtin_frame_address(0)));
    }

    __attribute__((used, noinline, noreturn)) void abort(void)
    {
        ReportAbort("abort", 0, uint64_t(__builtin_return_address(0)), uint64_t(__builtin_frame_address(0)),
            uint64_t(__builtin_frame_address(0)));
    }
}

void os::switch_crash::Abort(const char* what)
{
    ReportAbort(what, 0, uint64_t(__builtin_return_address(0)), uint64_t(__builtin_frame_address(0)), uint64_t(__builtin_frame_address(0)));
}

void os::switch_crash::Init(bool writeLog, int32_t test)
{
    g_writeCrashLog = writeLog;
    std::set_terminate(OnTerminate);

    // The NRO's folder without the device: "sdmc:/switch/SonicUnleashed" -> "/switch/SonicUnleashed". Formatted now,
    // since nothing may allocate once a report has started.
    const std::string root = os::process::GetExecutableRoot().string();
    if (root.rfind("sdmc:/", 0) == 0)
    {
        const std::string directory = root.substr(5);
        snprintf(g_crashDirectory, sizeof(g_crashDirectory), "%s", directory.c_str());
        snprintf(g_crashPath, sizeof(g_crashPath), "%s/crash.log", directory == "/" ? "" : directory.c_str());
    }

    if (writeLog && test != 0)
    {
        // (Never detached and never destroyed: detach() throws on Horizon.)
        new std::thread([test]
            {
                svcSleepThread(30'000'000'000ll);
                fprintf(stderr, "[crash] SwitchCrashTest %d: the game ends now\n", test);
                if (test == 1)
                    abort();
                if (test == 2)
                    diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_ShouldNotHappen));
                if (test == 3)
                    throw std::runtime_error("SwitchCrashTest");
                *reinterpret_cast<volatile uint32_t*>(uintptr_t(test - 4)) = 0;
            });
    }
}

void os::switch_crash::OnRendererMessage(const char* message)
{
    // The report is one "GPU FAULT" line and the indented ones right after it (plume_deko3d_commands.cpp, reportChannel).
    static std::atomic<bool> s_inReport{ false };
    const bool first = strncmp(message, "GPU FAULT", 9) == 0;
    if (!first && !(message[0] == ' ' && s_inReport.load(std::memory_order_relaxed)))
    {
        s_inReport.store(false, std::memory_order_relaxed);
        return;
    }

    s_inReport.store(true, std::memory_order_relaxed);
    if (g_reporting.exchange(true))
        return; // A crash is being reported in the same buffer.

    g_reportLength = 0;
    if (first)
        AppendHeader("GPU LOST");
    Append("[crash] %s\n", message);
    WriteReport();
    g_reportLength = 0;
    g_reporting.store(false);
}
