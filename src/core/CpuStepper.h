#ifndef COLDHEX_CORE_CPUSTEPPER_H
#define COLDHEX_CORE_CPUSTEPPER_H

#include "core/CpuControl.h"
#include "core/ElfSymbols.h"

#include <chrono>
#include <memory>
#include <optional>
#include <set>

enum class StepKind {
    Over, // to the next line, called functions are executed as a whole
    Into, // stops in a called function, if it has source code
    Out,  // back to the caller
};

// One step in the source code of a processor that stands still. It is made of
// single instructions; called functions run at full speed to a breakpoint.
//
// Interrupts wait during single instructions. They are executed at the start and
// now and then, so that waiting for one in a loop comes to an end.
class CpuStepper
{
public:
    enum class State {
        Working,      // call advance() again
        Done,
        NoBreakpoint, // all are in use, or none can be set there
        NoCaller,     // it is not known
        Failed,       // the target does not react
    };
    struct Progress
    {
        ProbeStatus status = ProbeStatus::Ok; // otherwise the step is over
        State state = State::Working;
        bool wasReset = false; // and the step is over
    };

    // The probe and `cpu` must live longer.
    CpuStepper(IProbe &probe, CpuControl &cpu, std::shared_ptr<const ElfSymbols> symbols,
               StepKind kind);

    // Works for about this time. If it is over, the processor stands still.
    Progress advance(std::chrono::milliseconds time);
    // Ends the step before it is over, and leaves the processor as it is.
    ProbeStatus cancel();

private:
    enum class Phase { Begin, Step, Run };
    // Where run() ends. Another call of the same function, or another task, can
    // come by with another stack.
    struct Target
    {
        std::uint32_t address = 0;
        std::optional<std::uint32_t> stack{};
    };
    enum class AfterRun {
        GoOn,  // nothing happened
        Check, // the step may be over here
        CheckReturn,
        Finish,
    };

    Progress work(std::chrono::steady_clock::time_point end);
    std::optional<State> begin();
    std::optional<State> stepInstruction();
    std::optional<State> waitForTarget(std::chrono::steady_clock::time_point end, bool &wasReset);
    // After something was executed: whether the step is over.
    std::optional<State> check();
    std::optional<State> checkReturn(); // to a caller, or from an interrupt
    std::optional<State> leaveFunction();
    // False if there is no breakpoint for it.
    bool run(const Target &target, AfterRun after);
    void letInterruptsRun();

    std::optional<Target> returnTarget(std::uint32_t link, std::uint32_t stack);
    std::uint32_t registerValue(std::uint32_t number);
    std::uint32_t exception(); // the active one, 0 for none
    std::optional<std::uint32_t> codeAt(std::uint32_t address) const; // 16 bits
    void enterLine();

    IProbe &m_probe;
    CpuControl &m_cpu;
    std::shared_ptr<const ElfSymbols> m_symbols;
    const StepKind m_kind;
    Phase m_phase = Phase::Begin;
    std::chrono::steady_clock::time_point m_start;
    std::uint32_t m_address = 0; // of the next instruction
    std::uint32_t m_exception = 0;
    std::optional<SourceLocation> m_line; // to be left
    std::set<std::uint32_t> m_visited;    // in this line
    Target m_target;
    AfterRun m_afterRun = AfterRun::GoOn;
};

#endif // COLDHEX_CORE_CPUSTEPPER_H
