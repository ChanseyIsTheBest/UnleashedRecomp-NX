#include "common.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#ifdef __ARM_FEATURE_CRC32
#include <arm_acle.h>
#endif

#include <rex/filesystem.h>

#if defined(__SWITCH__)
#include <cerrno>
#include <malloc.h>
#include <switch.h>
#include <os/switch_cpu_profiler.h>
#endif

namespace media
{
    std::atomic<bool> g_countCost{ false };

    void LogLine(std::string_view line)
    {
        fprintf(stderr, "%.*s\n", int(line.size()), line.data());
        fflush(stderr);
    }

    int64_t NowNs()
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    // ---- the file log ---------------------------------------------------------------------------------------------------------------

    void CountFile(uint32_t thread, std::string_view what, uint64_t bytes, int64_t ns)
    {
        struct Entry
        {
            uint32_t thread;
            char what[24];
            uint32_t count;
            uint64_t bytes;
            int64_t ns, most;
        };
        static std::mutex mutex;
        static std::vector<Entry> entries;
        static int64_t first = 0, last = 0;

        const int64_t now = NowNs();
        std::string text;
        {
            std::lock_guard lock(mutex);
            // A burst is over after two seconds without a read; a long one gets a line every ten.
            if (!entries.empty() && (now - ns - last > 2'000'000'000 || now - first > 10'000'000'000))
            {
                std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.ns > b.ns; });
                char line[160];
                snprintf(line, sizeof(line), "[files] %.2f s, kind: thread, times, MB, ms (longest), MB/s", double(last - first) / 1e9);
                text = line;
                for (const Entry& e : entries)
                {
                    snprintf(line, sizeof(line), "\n[files]   %-16s thread %08X %6u x %9.3f MB %8.1f ms (%.1f) %7.1f MB/s", e.what, e.thread, e.count,
                        double(e.bytes) / 1e6, double(e.ns) / 1e6, double(e.most) / 1e6, double(e.bytes) * 1e3 / double(std::max<int64_t>(e.ns, 1)));
                    text += line;
                }
                entries.clear();
            }
            if (entries.empty())
                first = now - ns;
            last = now;
            const size_t length = std::min(what.size(), sizeof(Entry::what) - 1);
            Entry* entry = nullptr;
            for (Entry& e : entries)
            {
                if (e.thread == thread && what.substr(0, length) == e.what)
                    entry = &e;
            }
            if (!entry)
            {
                entry = &entries.emplace_back(Entry{ thread, {}, 0, 0, 0, 0 });
                memcpy(entry->what, what.data(), length);
            }
            ++entry->count;
            entry->bytes += bytes;
            entry->ns += ns;
            entry->most = std::max(entry->most, ns);
        }
        if (!text.empty())
            LogLine(text);
    }

    Cost& ThreadCost()
    {
        thread_local Cost cost;
        return cost;
    }

    uint32_t Crc32(const void* data, size_t size, uint32_t crc)
    {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        crc = ~crc;
#ifdef __ARM_FEATURE_CRC32
        for (; size >= 8; p += 8, size -= 8)
        {
            uint64_t word;
            memcpy(&word, p, 8);
            crc = __crc32d(crc, word);
        }
        for (; size; ++p, --size)
            crc = __crc32b(crc, *p);
#else
        static const auto table = []
            {
                std::array<uint32_t, 256> t{};
                for (uint32_t i = 0; i < 256; ++i)
                {
                    uint32_t c = i;
                    for (int k = 0; k < 8; ++k)
                        c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                    t[i] = c;
                }
                return t;
            }();
        for (; size; ++p, --size)
            crc = table[(crc ^ *p) & 0xFF] ^ (crc >> 8);
#endif
        return ~crc;
    }

    // ---- buffers --------------------------------------------------------------------------------------------------------------------

    namespace
    {
        struct Spare
        {
            std::unique_ptr<uint8_t[]> data;
            size_t capacity;
        };
        constexpr size_t kMostSpares = 12;
        constexpr size_t kLargestSpare = 8u << 20;
        constexpr size_t kAllSpares = 24u << 20;
        std::mutex g_spareMutex;
        std::vector<Spare> g_spares;
        size_t g_spareBytes = 0;
    }

    Buffer::Buffer(Buffer&& other) noexcept : data_(std::move(other.data_)), capacity_(other.capacity_)
    {
        other.capacity_ = 0;
    }

    Buffer& Buffer::operator=(Buffer&& other) noexcept
    {
        if (this != &other)
        {
            Release();
            data_ = std::move(other.data_);
            capacity_ = other.capacity_;
            other.capacity_ = 0;
        }
        return *this;
    }

    void Buffer::Release()
    {
        if (!data_)
            return;
        Spare spare{ std::move(data_), capacity_ };
        capacity_ = 0;
        if (spare.capacity > kLargestSpare)
            return;
        std::lock_guard lock(g_spareMutex);
        if (g_spareBytes + spare.capacity > kAllSpares)
            return;
        g_spareBytes += spare.capacity;
        if (g_spares.size() < kMostSpares)
        {
            g_spares.push_back(std::move(spare));
            return;
        }
        // Full: the smallest one goes.
        size_t least = 0;
        for (size_t i = 1; i < g_spares.size(); ++i)
        {
            if (g_spares[i].capacity < g_spares[least].capacity)
                least = i;
        }
        if (g_spares[least].capacity < spare.capacity)
            std::swap(g_spares[least], spare);
        g_spareBytes -= spare.capacity;
    }

    uint8_t* Buffer::Need(size_t size)
    {
        if (capacity_ >= size && data_)
            return data_.get();
        Release();
        {
            // The smallest spare that is large enough.
            std::lock_guard lock(g_spareMutex);
            size_t best = g_spares.size();
            for (size_t i = 0; i < g_spares.size(); ++i)
            {
                if (g_spares[i].capacity >= size && (best == g_spares.size() || g_spares[i].capacity < g_spares[best].capacity))
                    best = i;
            }
            if (best != g_spares.size())
            {
                data_ = std::move(g_spares[best].data);
                capacity_ = g_spares[best].capacity;
                g_spareBytes -= capacity_;
                g_spares.erase(g_spares.begin() + ptrdiff_t(best));
                return data_.get();
            }
        }
        const size_t rounded = (size + 0xFFFF) & ~size_t(0xFFFF);
        data_ = std::make_unique_for_overwrite<uint8_t[]>(rounded);
        capacity_ = rounded;
        return data_.get();
    }

    // ---- waits -------------------------------------------------------------------------------------------------------------------------

#if defined(__SWITCH__)
    static_assert(sizeof(::Mutex) == 4 && sizeof(CondVar) == 4);

    void Mutex::lock() { mutexLock(reinterpret_cast<::Mutex*>(&lock_)); }
    void Mutex::unlock() { mutexUnlock(reinterpret_cast<::Mutex*>(&lock_)); }

    void Signal::Wake() { condvarWakeOne(reinterpret_cast<CondVar*>(&signal_)); }
    void Signal::WakeAll() { condvarWakeAll(reinterpret_cast<CondVar*>(&signal_)); }
    void Signal::Wait(Lock& lock)
    {
        condvarWait(reinterpret_cast<CondVar*>(&signal_), reinterpret_cast<::Mutex*>(&lock.mutex()->lock_));
    }

    void Signal::WaitFor(Lock& lock, int64_t ns)
    {
        const int64_t start = NowNs();
        const Result result = condvarWaitTimeout(reinterpret_cast<CondVar*>(&signal_), reinterpret_cast<::Mutex*>(&lock.mutex()->lock_), u64(std::max<int64_t>(ns, 0)));
        const int64_t waited = NowNs() - start;
        if (R_SUCCEEDED(result) || waited >= ns / 2)
            return;
        // Neither woken nor the time over: never go round without letting the others run.
        static std::atomic<bool> told{ false };
        if (!told.exchange(true))
        {
            char line[96];
            LogLine({ line, size_t(snprintf(line, sizeof(line), "[media] a wait of %lld us came back after %lld us (0x%X)", (long long)(ns / 1000),
                (long long)(waited / 1000), result)) });
        }
        lock.unlock();
        svcSleepThread(std::clamp<int64_t>(ns - waited, 1, 1'000'000));
        lock.lock();
    }
#else
    void Signal::Wake() { signal_.notify_one(); }
    void Signal::WakeAll() { signal_.notify_all(); }
    void Signal::Wait(Lock& lock) { signal_.wait(lock); }
    void Signal::WaitFor(Lock& lock, int64_t ns) { signal_.wait_for(lock, std::chrono::nanoseconds(ns)); }
#endif

    static void MeasureWaitsHere(const char* who)
    {
        constexpr int64_t kNs = 50'000'000;
        struct Times
        {
            int64_t least = INT64_MAX, most = 0;
            int timeouts = 0;
            void Add(int64_t ns)
            {
                least = std::min(least, ns);
                most = std::max(most, ns);
            }
        } standard, own;
        std::mutex mutex;
        std::condition_variable signal;
        Mutex ownMutex;
        Signal ownSignal;
        for (int i = 0; i < 10; ++i)
        {
            {
                std::unique_lock lock(mutex);
                const int64_t start = NowNs();
                standard.timeouts += signal.wait_for(lock, std::chrono::nanoseconds(kNs)) == std::cv_status::timeout;
                standard.Add(NowNs() - start);
            }
            {
                Lock lock(ownMutex);
                const int64_t start = NowNs();
                ownSignal.WaitFor(lock, kNs);
                own.Add(NowNs() - start);
            }
        }
        char line[256];
        LogLine({ line, size_t(snprintf(line, sizeof(line), "[media] ten waits of 50 ms on %s: std::condition_variable %.3f to %.3f ms (%d of 10 say the time was "
            "over), this port's own %.3f to %.3f ms", who, standard.least / 1e6, standard.most / 1e6, standard.timeouts, own.least / 1e6, own.most / 1e6)) });
    }

    void MeasureWaits()
    {
        StartThread("wait test", [] { MeasureWaitsHere("a thread like the players'"); }, 0x10000, 0x2C);
        MeasureWaitsHere("the main thread");
    }

    // ---- threads -----------------------------------------------------------------------------------------------------------------------

#if defined(__SWITCH__)
    namespace
    {
        struct ThreadStart
        {
            Thread thread;
            const char* name;
            void (*function)();
        };
        void RunThread(void* argument) // (the wait test is the one thread that ends; its few bytes stay)
        {
            const auto* const start = static_cast<const ThreadStart*>(argument);
            os::switch_cpu_profiler::RegisterCurrentThread(start->name);
            start->function();
        }
    }

    bool StartThread(const char* name, void (*function)(), size_t stack, int32_t priority)
    {
        auto* const start = new ThreadStart{ {}, name, function }; // (it never ends)
        if (R_FAILED(threadCreate(&start->thread, RunThread, start, nullptr, stack, std::clamp<int32_t>(priority, 0x1C, 0x3B), -2)))
        {
            delete start;
            return false;
        }
        u64 cores = 0;
        if (R_SUCCEEDED(svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) && (cores & (1u << 2)) != 0)
            svcSetThreadCoreMask(start->thread.handle, 2, u32(cores));
        if (R_FAILED(threadStart(&start->thread)))
        {
            threadClose(&start->thread);
            delete start;
            return false;
        }
        return true;
    }
#else
    bool StartThread(const char*, void (*function)(), size_t, int32_t)
    {
        std::thread(function).detach();
        return true;
    }
#endif

    // ---- a file as it is ---------------------------------------------------------------------------------------------------------------

    namespace
    {
        class PlainFile final : public rex::filesystem::FileHandle
        {
        public:
            PlainFile(std::filesystem::path path, int fd, uint64_t size) : FileHandle(std::move(path)), fd_(fd), size_(size) {}

            ~PlainFile() override
            {
#ifdef _WIN32
                _close(fd_);
#else
                close(fd_);
#endif
            }

            bool Read(size_t offset, void* buffer, size_t length, size_t* outRead) override
            {
                *outRead = 0;
                const bool count = g_countCost.load(std::memory_order_relaxed);
                const int64_t start = count ? NowNs() : 0;
                size_t done = 0;
                {
                    std::lock_guard lock(mutex_); // (the place in the file and the read are two calls)
#ifdef _WIN32
                    if (_lseeki64(fd_, int64_t(offset), SEEK_SET) < 0)
                        return false;
#else
                    if (lseek(fd_, off_t(offset), SEEK_SET) < 0)
                        return false;
#endif
                    while (done < length)
                    {
#ifdef _WIN32
                        const auto got = _read(fd_, static_cast<uint8_t*>(buffer) + done, unsigned(std::min<size_t>(length - done, 1u << 30)));
#else
                        const auto got = read(fd_, static_cast<uint8_t*>(buffer) + done, length - done);
#endif
                        if (got < 0)
                            return false;
                        if (got == 0)
                            break;
                        done += size_t(got);
                    }
                }
                *outRead = done;
                if (count)
                {
                    Cost& cost = ThreadCost();
                    cost.cardNs += NowNs() - start;
                    cost.cardBytes += done;
                    ++cost.cardReads;
                }
                return true;
            }

            bool Write(size_t, const void*, size_t, size_t* outWritten) override
            {
                *outWritten = 0;
                return false;
            }
            bool SetLength(size_t) override { return false; }
            void Flush() override {}
            uint64_t Size() override { return size_; }

        private:
            const int fd_;
            const uint64_t size_;
            std::mutex mutex_;
        };
    }
}

namespace rex::filesystem
{
    std::unique_ptr<FileHandle> FileHandle::OpenExisting(const std::filesystem::path& path, FileAccess)
    {
#ifdef _WIN32
        const int fd = _wopen(path.c_str(), _O_RDONLY | _O_BINARY);
        if (fd < 0)
            return nullptr;
        const int64_t size = _lseeki64(fd, 0, SEEK_END);
#else
        const int fd = open(path.c_str(), O_RDONLY);
        if (fd < 0)
            return nullptr;
        struct stat info{};
        const int64_t size = fstat(fd, &info) == 0 ? int64_t(info.st_size) : int64_t(lseek(fd, 0, SEEK_END));
#endif
        if (size < 0)
        {
#ifdef _WIN32
            _close(fd);
#else
            close(fd);
#endif
            return nullptr;
        }
        return std::make_unique<media::PlainFile>(path, fd, uint64_t(size));
    }
}

#if defined(__SWITCH__)
// devkitA64's C library has memalign but not this; ZXC asks for it (after the renut ultimate base's sdk/src/ui/switch_vulkan_stubs.c).
extern "C" int posix_memalign(void** result, size_t alignment, size_t size)
{
    if (alignment < sizeof(void*) || (alignment & (alignment - 1)) != 0)
        return EINVAL;
    void* const memory = memalign(alignment, size);
    if (!memory)
        return ENOMEM;
    *result = memory;
    return 0;
}
#endif
