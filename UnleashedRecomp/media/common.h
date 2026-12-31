// The converted and packed game files (docs/SWITCH-DEKO3D.md, "Smaller game files"): what their readers share. No header of the game or of
// the Switch here: tools/media/reader_test.cpp builds these files on a PC.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string_view>
#if !defined(__SWITCH__)
#include <condition_variable>
#endif

namespace media
{
    // One line in stderr.log.
    void LogLine(std::string_view line);

    uint32_t Crc32(const void* data, size_t size, uint32_t crc = 0); // zlib's

    int64_t NowNs();

    // A thread that runs as long as the game. On the Switch one of libnx's own (a std::thread started on one of the game's threads aborts), off
    // the core of the game's main thread to begin with; `priority` 0x1C to 0x3B, the lower first (the game's threads have 0x3B).
    bool StartThread(const char* name, void (*function)(), size_t stack, int32_t priority);

    // The players' lock and their waits, on the Switch libnx's own, as the threads that use them are. (std::condition_variable's waits with a limit
    // are as right there: 50 ms took 50.0 to 50.3 ms, measured in the emulator with MeasureWaits below.)
#if defined(__SWITCH__)
    class Mutex
    {
    public:
        void lock();
        void unlock();

    private:
        friend class Signal;
        uint32_t lock_ = 0;
    };
#else
    using Mutex = std::mutex;
#endif
    using Lock = std::unique_lock<Mutex>;

    class Signal
    {
    public:
        void Wake();    // one of the threads that wait
        void WakeAll();
        void Wait(Lock& lock);
        // Until woken or `ns` later; it can come back early (the caller looks again), but never without having let others run.
        void WaitFor(Lock& lock, int64_t ns);

    private:
#if defined(__SWITCH__)
        uint32_t signal_ = 0;
#else
        std::condition_variable signal_;
#endif
    };

    // SwitchMediaLog: how long the standard library's waits of 50 ms take, ten of them, and this port's own: on this thread, and on one like
    // the players' (two lines in stderr.log).
    void MeasureWaits();

    // Memory for the pieces of a file on their way: taken from the ones given back before (nothing of this size is made anew for every
    // read), given back at the end of its life.
    class Buffer
    {
    public:
        Buffer() = default;
        Buffer(Buffer&& other) noexcept;
        Buffer& operator=(Buffer&& other) noexcept;
        ~Buffer() { Release(); }

        // At least `size` bytes; what was in it is lost when it has to grow.
        uint8_t* Need(size_t size);
        uint8_t* data() const { return data_.get(); }
        size_t capacity() const { return capacity_; }
        void Release();

    private:
        std::unique_ptr<uint8_t[]> data_;
        size_t capacity_ = 0;
    };

    // What the reads of this thread cost, counted only while the file log is on (SwitchFileLog).
    struct Cost
    {
        int64_t cardNs = 0, unpackNs = 0;
        uint64_t cardBytes = 0, unpackedBytes = 0;
        uint32_t cardReads = 0;
    };
    extern std::atomic<bool> g_countCost;
    Cost& ThreadCost();

    // SwitchFileLog: `bytes` read or unpacked in `ns` by a thread of the game. A table in stderr.log after every burst of them.
    void CountFile(uint32_t thread, std::string_view what, uint64_t bytes, int64_t ns);

    inline uint32_t Le16(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8); }
    inline uint32_t Le32(const uint8_t* p) { return Le16(p) | (Le16(p + 2) << 16); }
    inline uint64_t Le64(const uint8_t* p) { return uint64_t(Le32(p)) | (uint64_t(Le32(p + 4)) << 32); }
}
