// The renut ultimate base's StartLongLivedThread (its banjo_renut_tuning.cpp; port 680, prototype-nx, 2026-12-07) for its frame generation:
// a thread that pthread_create cannot make is tried again a few times (a failure seen once, transient). Never a std::thread: it would end the
// program where none can be made.
#include "lsfg_port.h"

#include <pthread.h>
#include <switch.h>

bool banjo::renut_gpu::StartLongLivedThread(void (*function)(), size_t stackBytes, bool optional)
{
    int error = 0;
    for (int attempt = 0; attempt < 5; ++attempt)
    {
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, stackBytes);
        pthread_t thread;
        error = pthread_create(&thread, &attributes, [](void* argument) -> void*
        {
            reinterpret_cast<void (*)()>(argument)();
            return nullptr;
        }, reinterpret_cast<void*>(function));
        pthread_attr_destroy(&attributes);
        if (error == 0)
            return true;
        svcSleepThread(20'000'000);
    }
    REXLOG_WARN("[lsfg] a{} thread with a stack of {} KB could not be made ({})", optional ? "n optional" : "", stackBytes >> 10, error);
    return false;
}
