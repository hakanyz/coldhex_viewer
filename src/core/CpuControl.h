#ifndef COLDHEX_CORE_CPUCONTROL_H
#define COLDHEX_CORE_CPUCONTROL_H

#include "core/IProbe.h"

#include <array>
#include <optional>
#include <span>
#include <vector>

enum class CpuState {
    Unknown, // it cannot be read
    Running,
    Paused,  // starting goes on from here
    Stopped, // after a reset, before the first instruction
};

struct CpuRegisters
{
    std::array<std::uint32_t, 16> general{}; // SP, LR and PC are 13 to 15
    std::uint32_t status = 0;                // xPSR
    std::uint32_t mainStack = 0;
    std::uint32_t processStack = 0;
    std::uint32_t special = 0; // see dcrsr::Special
    // S0 to S31, then FPSCR. Empty if they were not read, or do not exist.
    std::vector<std::uint32_t> floats{};
};

// Starts, pauses and stops the processor of the target. The state is always
// read from the target, never assumed.
//
// Breakpoints halt the processor before the instruction is executed. They need
// halting debug: without it, reaching one is a fault that crashes the program. So
// it is enabled before the first one is set, and all are removed before leaving.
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
    // Another register, with its number for DCRSR.
    Address readRegister(std::uint32_t number);
    struct AllRegisters
    {
        ProbeStatus status = ProbeStatus::Ok;
        std::optional<CpuRegisters> values{}; // empty if the processor runs
    };
    AllRegisters readRegisters(bool withFloats);

    // Executes the instruction at `from`, where the processor stands, and returns
    // the next one. Interrupts have to wait until finishSteps(), otherwise the
    // step would most likely end in one of them.
    Address step(std::uint32_t from);
    ProbeStatus finishSteps();
    // Goes on from `from` with one more breakpoint, until clearTarget(). If it is
    // the same place, only pending interrupts are executed. Not done, and not
    // started, if there is no breakpoint left or it cannot be there.
    Result runTo(std::uint32_t address, std::uint32_t from);
    Result clearTarget();
    // Whether the user set one there.
    bool hasBreakpointAt(std::uint32_t address) const;

    // How many breakpoints the target can have at once.
    struct Capacity
    {
        ProbeStatus status = ProbeStatus::Ok;
        int count = 0;
    };
    Capacity breakpointCapacity();
    // Replaces all breakpoints. Not done if there are too many, or if the target
    // cannot have one at such an address; then none is left.
    Result setBreakpoints(std::span<const std::uint32_t> addresses);

    // Whether the processor stands still because of pause(), stop() or a
    // breakpoint.
    bool isHeld() const { return m_held; }
    // To be called before leaving the target. Removes the breakpoints and lets the
    // processor run if it is held; false if that failed. If somebody else halted
    // it, it stays halted.
    bool release();

private:
    ProbeStatus readWord(std::uint32_t address, std::uint32_t &value);
    // Waits until the bits in `mask` are `expected`.
    Result waitForStatus(std::uint32_t mask, std::uint32_t expected);
    Result writeBreakpoints();
    // Those of the user and of runTo().
    Result clearBreakpoints();
    std::vector<std::uint32_t> allBreakpoints() const;
    Result resume();
    // Executes the instruction at a breakpoint, which would halt again at once.
    ProbeStatus leaveBreakpoint();
    // Undo what was changed beside the state. The first one waits until halting
    // debug is not needed any more.
    ProbeStatus restoreDebugEnable();
    ProbeStatus restoreVectorCatch();

    IProbe &m_probe;
    bool m_held = false;
    bool m_atStart = false; // held by stop()
    bool m_interruptsWait = false; // see step()
    std::vector<std::uint32_t> m_breakpoints;
    std::optional<std::uint32_t> m_target; // see runTo()
    std::optional<bool> m_debugBefore;    // before we enabled halting debug
    std::optional<std::uint32_t> m_demcr; // before stop(), until it is restored
};

#endif // COLDHEX_CORE_CPUCONTROL_H
