#include "core/PlatformTime.h"

#include <thread>

#ifdef _WIN32

#include <windows.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace {

class WaitableTimer
{
public:
    WaitableTimer()
        : m_handle(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_ALL_ACCESS))
    {
    }
    ~WaitableTimer()
    {
        if (m_handle) {
            CloseHandle(m_handle);
        }
    }
    WaitableTimer(const WaitableTimer &) = delete;
    WaitableTimer &operator=(const WaitableTimer &) = delete;

    bool wait(std::chrono::nanoseconds time)
    {
        LARGE_INTEGER due;
        due.QuadPart = -time.count() / 100; // negative: from now on, in 100 ns
        return m_handle && SetWaitableTimer(m_handle, &due, 0, nullptr, nullptr, FALSE)
            && WaitForSingleObject(m_handle, INFINITE) == WAIT_OBJECT_0;
    }

private:
    HANDLE m_handle;
};

} // namespace

void sleepPrecisely(std::chrono::nanoseconds time)
{
    thread_local WaitableTimer timer;
    // Windows before version 1803 does not have such timers.
    if (time.count() > 0 && !timer.wait(time)) {
        std::this_thread::sleep_for(time);
    }
}

#else

void sleepPrecisely(std::chrono::nanoseconds time)
{
    std::this_thread::sleep_for(time);
}

#endif
