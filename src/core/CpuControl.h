#ifndef COLDHEX_CORE_CPUCONTROL_H
#define COLDHEX_CORE_CPUCONTROL_H

#include "core/IProbe.h"

#include <optional>

enum class CpuState {
    Unknown, // it cannot be read
    Running,
    Paused,  // starting goes on from here
    Stopped, // after a reset, before the first instruction
};

// Starts, pauses and stops the processor of the target. The state is always
// read from the target, never assumed.
//
// Peripherals are not affected by a pause: outputs keep their level and timers
// go on. Stopping resets the chip, and with it the peripherals.
class CpuControl
{
public:
    // The probe must live longer.
    explicit CpuControl(IProbe &probe);

    struct Result
    {
        // Not Ok if the target could not be accessed.
        ProbeStatus status = ProbeStatus::Ok;
        // Whether the target confirmed it.
        bool done = false;
    };

    Result start();
    Result pause();
    Result stop();

    struct Reading
    {
        ProbeStatus status = ProbeStatus::Ok;
        CpuState state = CpuState::Unknown;
        // The target was reset since the last reading, and not by stop().
        bool wasReset = false;
    };
    Reading read();

    struct Address
    {
        ProbeStatus status = ProbeStatus::Ok;
        std::optional<std::uint32_t> value{}; // empty if the processor runs
    };
    // The next instruction of a processor that stands still.
    Address programCounter();

    // Whether the processor stands still because of pause() or stop().
    bool isHeld() const { return m_held; }
    // To be called before leaving the target. Lets the processor run if it is
    // held; false if that failed. If somebody else halted it, it stays halted.
    bool release();

private:
    ProbeStatus readWord(std::uint32_t address, std::uint32_t &value);
    // Waits until the bits in `mask` are `expected`.
    Result waitForStatus(std::uint32_t mask, std::uint32_t expected);
    // Undo what pause() and stop() changed beside the state.
    ProbeStatus restoreDebugEnable();
    ProbeStatus restoreVectorCatch();

    IProbe &m_probe;
    bool m_held = false;
    bool m_atStart = false; // held by stop()
    bool m_debugWasEnabled = false;       // before pause()
    std::optional<std::uint32_t> m_demcr; // before stop(), until it is restored
};

#endif // COLDHEX_CORE_CPUCONTROL_H
