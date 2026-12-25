#ifndef COLDHEX_CORE_PLATFORMTIME_H
#define COLDHEX_CORE_PLATFORMTIME_H

#include <chrono>

// Sleeps to about a millisecond or better. The usual functions and timers can
// take 15 ms on Windows, however short the time is.
void sleepPrecisely(std::chrono::nanoseconds time);

#endif // COLDHEX_CORE_PLATFORMTIME_H
