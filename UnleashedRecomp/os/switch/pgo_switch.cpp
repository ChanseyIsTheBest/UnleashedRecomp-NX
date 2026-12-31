// The recorder of the instrumented build (UNLEASHED_RECOMP_SWITCH_PGO=generate, docs/SWITCH-DEKO3D.md "Training"). Empty otherwise.
//
// The renut ultimate base's (app/src/banjo_pgo.cpp, GPL-3.0, from sa2-nx), in place of the .gcda files that this port wrote before: those
// were hundreds of small files, 27 to 125 seconds a time. The build registers every object's counts in a section
// (-fprofile-info-section=gcov_info) and this file writes them all into one file, pgo-deko3d/session_<N>.stream beside the NRO (N = this
// session): every 2 minutes and when the game is left by its own menu. Each time the whole session, since the counts only grow, first into
// a .tmp file: a write cut short (the game closed from the HOME menu, the console switched off) leaves the one before.
// tools/pgo_merge.py makes a profile of the sessions, and the next build with UNLEASHED_RECOMP_SWITCH_PGO=use reads it.

#if defined(UNLEASHED_RECOMP_PGO_GENERATE) && defined(__SWITCH__)

#include "../switch_pgo.h"

#include <switch.h>

extern "C" // (GCC's gcov.h has no guard for C++)
{
#include <gcov.h>
}
#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include <os/process.h>

// One pointer for every instrumented object, in the section that the linker brackets with these two symbols.
extern "C" const struct gcov_info* const __start_gcov_info[];
extern "C" const struct gcov_info* const __stop_gcov_info[];

namespace
{
    constexpr u64 PERIOD_NS = 120ull * 1000 * 1000 * 1000;

    Mutex g_dumpMutex;
    std::string g_folder;
    std::string g_file;
    int g_dumps;
    Thread g_thread;

    struct Stream
    {
        FILE* file;
        u64 bytes;
        bool ok;
    };

    void Write(const void* data, unsigned length, void* arg)
    {
        auto* stream = static_cast<Stream*>(arg);
        if (stream->ok && length != 0 && fwrite(data, 1, length, stream->file) != length)
            stream->ok = false;
        stream->bytes += length;
    }

    void Filename(const char* name, void* arg)
    {
        __gcov_filename_to_gcfn(name, Write, arg);
    }

    // libgcov asks for memory for value profiles only, and those are off (-fno-profile-values).
    void* Allocate(unsigned length, void*)
    {
        return malloc(length != 0 ? length : 1);
    }

    bool Exists(const std::string& path)
    {
        struct stat st;
        return stat(path.c_str(), &st) == 0;
    }

    // The first number that no session has: a session never goes over another one's file.
    bool ChooseFile()
    {
        g_folder = (os::process::GetExecutableRoot() / "pgo-deko3d").string();
        mkdir(g_folder.c_str(), 0777);
        for (int n = 1; n < 1000; n++)
        {
            const std::string candidate = g_folder + "/session_" + std::to_string(n) + ".stream";
            if (!Exists(candidate) && !Exists(candidate + ".tmp"))
            {
                g_file = candidate;
                return true;
            }
        }
        return false;
    }

    void Loop(void*)
    {
        // On any core with time to spare: on the core it starts on, the game's main thread is busy all the time in a town or a stage, and
        // one write took 48 seconds there.
        u64 cores = 0;
        if (R_SUCCEEDED(svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) && cores != 0)
            svcSetThreadCoreMask(CUR_THREAD_HANDLE, -1, u32(cores));

        while (true)
        {
            svcSleepThread(PERIOD_NS);
            os::switch_pgo::DumpNow();
        }
    }

    __attribute__((constructor)) void StartRecorder()
    {
        // The lowest priority of a game's threads; it works once every 2 minutes. (libnx's thread, not std::thread.)
        if (R_SUCCEEDED(threadCreate(&g_thread, Loop, nullptr, nullptr, 0x10000, 0x3B, -2)))
            threadStart(&g_thread);
    }
}

void os::switch_pgo::DumpNow()
{
    mutexLock(&g_dumpMutex);
    if (!g_file.empty() || ChooseFile())
    {
        const u64 start = armGetSystemTick();
        const std::string temporary = g_file + ".tmp";
        Stream stream{ fopen(temporary.c_str(), "wb"), 0, true };
        if (stream.file != nullptr)
        {
            static char buffer[1 << 20]; // one write to the card a megabyte, not one a record
            setvbuf(stream.file, buffer, _IOFBF, sizeof(buffer));

            const gcov_info* const* info = __start_gcov_info;
            const gcov_info* const* const end = __stop_gcov_info;
            __asm__("" : "+r"(info)); // (GCC's manual: the compiler must not reason about the linker's symbols)
            int objects = 0;
            for (; info != end && stream.ok; ++info)
            {
                if (*info != nullptr)
                {
                    __gcov_info_to_gcda(*info, Filename, Write, Allocate, &stream);
                    objects++;
                }
            }

            const bool closed = fclose(stream.file) == 0;
            const bool whole = stream.ok && closed;
            if (whole)
            {
                remove(g_file.c_str()); // (the card's file system does not replace a file by a rename)
                rename(temporary.c_str(), g_file.c_str());
            }

            if (FILE* log = fopen((g_folder + "/dumps.txt").c_str(), "a"))
            {
                fprintf(log, "%s, write %d: %s, %d objects, %.1f MB, %.0f ms\n", g_file.c_str() + g_folder.size() + 1, ++g_dumps,
                    whole ? "whole" : "NOT WRITTEN, the one before stays", objects, double(stream.bytes) / 1048576.0,
                    double(armTicksToNs(armGetSystemTick() - start)) / 1e6);
                fclose(log);
            }
        }
    }
    mutexUnlock(&g_dumpMutex);
}

#endif
