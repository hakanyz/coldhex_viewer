#include "core/CpuStepper.h"

#include "core/CortexMRegisters.h"

#include <algorithm>
#include <thread>

namespace {

using namespace cortexm;
using namespace std::chrono_literals;

// A loop within one line ends the step after this time. It could be endless.
constexpr auto LoopPatience = 500ms;
constexpr auto WaitStep = 1ms;

// Leaves the helpers below, for a target that cannot be accessed.
struct AccessFailure
{
    ProbeStatus status;
};

void require(ProbeStatus status)
{
    if (status != ProbeStatus::Ok) {
        throw AccessFailure{status};
    }
}

// Thumb instructions, by their first and second 16 bits.
std::uint32_t sizeOf(std::uint32_t first)
{
    return (first >> 11) >= 0x1D ? 4 : 2;
}

bool isCall(std::uint32_t first, std::uint32_t second)
{
    const bool isRegister = (first & 0xFF87) == 0x4780;                          // BLX
    const bool isDirect = (first & 0xF800) == 0xF000 && (second & 0xD000) == 0xD000; // BL
    return isRegister || isDirect;
}

bool isSupervisorCall(std::uint32_t first)
{
    return (first & 0xFF00) == 0xDF00;
}

bool isReturn(std::uint32_t first, std::uint32_t second)
{
    return first == 0x4770                                           // BX LR
        || (first & 0xFF00) == 0xBD00                                // POP {..., PC}
        || ((first & 0xFE50) == 0xE810 && (second & 0x8000))         // LDM {..., PC}
        || (first == 0xF85D && (second & 0xF000) == 0xF000);         // LDR PC, [SP], ...
}

// What LR holds in an interrupt instead of an address.
bool isExceptionReturn(std::uint32_t link)
{
    return link >= 0xFF000000;
}
constexpr std::uint32_t UsesProcessStack = 1u << 2;
// The return address in what the processor saved on the stack.
constexpr std::uint32_t SavedAddressOffset = 0x18;

} // namespace

CpuStepper::CpuStepper(IProbe &probe, CpuControl &cpu, std::shared_ptr<const ElfSymbols> symbols,
                       StepKind kind)
    : m_probe(probe)
    , m_cpu(cpu)
    , m_symbols(std::move(symbols))
    , m_kind(kind)
    , m_start(std::chrono::steady_clock::now())
{
}

CpuStepper::Progress CpuStepper::advance(std::chrono::milliseconds time)
{
    try {
        const Progress progress = work(std::chrono::steady_clock::now() + time);
        if (progress.state != State::Working) {
            require(cancel()); // tidies up
        }
        return progress;
    } catch (const AccessFailure &failure) {
        return {.status = failure.status, .state = State::Failed};
    }
}

ProbeStatus CpuStepper::cancel()
{
    const ProbeStatus status = m_cpu.clearTarget().status;
    return status == ProbeStatus::Ok ? m_cpu.finishSteps() : status;
}

CpuStepper::Progress CpuStepper::work(std::chrono::steady_clock::time_point end)
{
    if (m_phase == Phase::Step) {
        letInterruptsRun(); // the step takes long, maybe it waits for one
    }
    do {
        std::optional<State> result;
        bool wasReset = false;
        switch (m_phase) {
        case Phase::Begin:
            result = begin();
            break;
        case Phase::Step:
            result = stepInstruction();
            break;
        case Phase::Run:
            result = waitForTarget(end, wasReset);
            break;
        }
        if (result) {
            return {.state = *result, .wasReset = wasReset};
        }
    } while (std::chrono::steady_clock::now() < end);
    return {};
}

std::optional<CpuStepper::State> CpuStepper::begin()
{
    const CpuControl::Address place = m_cpu.programCounter();
    require(place.status);
    if (!place.value) {
        return State::Failed; // it runs
    }
    m_address = *place.value;
    if (m_kind == StepKind::Out) {
        return leaveFunction();
    }
    m_exception = exception();
    enterLine();
    m_phase = Phase::Step;
    letInterruptsRun();
    return std::nullopt;
}

void CpuStepper::enterLine()
{
    m_line = m_symbols->locationOf(m_address);
    m_visited = {m_address};
}

std::optional<CpuStepper::State> CpuStepper::leaveFunction()
{
    const FrameRow *frame = m_symbols->frameOf(m_address);
    if (!frame) {
        return State::NoCaller;
    }
    const std::uint32_t base = registerValue(frame->baseRegister) + frame->baseOffset;
    std::uint32_t link = 0;
    if (frame->returnOffset) {
        if (const ProbeStatus status = m_probe.readMem32(base + *frame->returnOffset, {&link, 1});
            IProbe::isConnectionError(status)) {
            throw AccessFailure{status};
        } else if (status != ProbeStatus::Ok) {
            return State::NoCaller;
        }
    } else {
        link = registerValue(dcrsr::LinkRegister);
    }
    const std::optional<Target> target = returnTarget(link, base);
    if (!target) {
        return State::NoCaller;
    }
    return run(*target, AfterRun::Finish) ? std::nullopt : std::optional(State::NoBreakpoint);
}

std::optional<CpuStepper::Target> CpuStepper::returnTarget(std::uint32_t link, std::uint32_t stack)
{
    Target target{.address = link & ~1u, .stack = stack};
    if (isExceptionReturn(link)) {
        if (exception() == 0) {
            return std::nullopt; // LR is still as after the reset
        }
        const std::uint32_t saved
            = link & UsesProcessStack ? registerValue(dcrsr::ProcessStackPointer) : stack;
        std::uint32_t address = 0;
        const ProbeStatus status = m_probe.readMem32(saved + SavedAddressOffset, {&address, 1});
        if (IProbe::isConnectionError(status)) {
            throw AccessFailure{status};
        }
        if (status != ProbeStatus::Ok) {
            return std::nullopt;
        }
        // How much was saved depends on the use of floating point numbers.
        target.address = address & ~1u;
        target.stack.reset();
    }
    return codeAt(target.address) ? std::optional(target) : std::nullopt;
}

bool CpuStepper::run(const Target &target, AfterRun after)
{
    const CpuControl::Result result = m_cpu.runTo(target.address, m_address);
    require(result.status);
    if (!result.done) {
        return false;
    }
    m_target = target;
    m_afterRun = after;
    m_phase = Phase::Run;
    return true;
}

void CpuStepper::letInterruptsRun()
{
    // Without a free breakpoint they have to wait.
    (void)run({m_address, registerValue(dcrsr::StackPointer)}, AfterRun::GoOn);
}

std::optional<CpuStepper::State> CpuStepper::waitForTarget(
    std::chrono::steady_clock::time_point end, bool &wasReset)
{
    const CpuControl::Reading reading = m_cpu.read();
    require(reading.status);
    if (reading.wasReset) {
        wasReset = true;
        return State::Done;
    }
    if (reading.state == CpuState::Running) {
        if (std::chrono::steady_clock::now() + WaitStep < end) {
            std::this_thread::sleep_for(WaitStep);
        }
        return std::nullopt;
    }
    m_address = registerValue(dcrsr::ProgramCounter);
    if (m_address != m_target.address) {
        return State::Done; // a breakpoint of the user, or something else halted it
    }
    if (m_target.stack && registerValue(dcrsr::StackPointer) != *m_target.stack) {
        if (m_cpu.hasBreakpointAt(m_address)) {
            return State::Done;
        }
        const CpuControl::Result result = m_cpu.start();
        require(result.status);
        return result.done ? std::nullopt : std::optional(State::Failed);
    }
    require(m_cpu.clearTarget().status);
    m_phase = Phase::Step;
    switch (m_afterRun) {
    case AfterRun::GoOn:
        break;
    case AfterRun::Check:
        return check();
    case AfterRun::CheckReturn:
        return checkReturn();
    case AfterRun::Finish:
        return State::Done;
    }
    return std::nullopt;
}

std::optional<CpuStepper::State> CpuStepper::stepInstruction()
{
    const std::uint32_t before = m_address;
    const std::uint32_t first = codeAt(before).value_or(0);
    const std::uint32_t second = codeAt(before + 2).value_or(0);
    const std::uint32_t next = before + sizeOf(first);
    const bool calls = isCall(first, second);
    if ((calls && m_kind == StepKind::Over) || isSupervisorCall(first)) {
        return run({next, registerValue(dcrsr::StackPointer)}, AfterRun::Check)
            ? std::nullopt
            : std::optional(State::NoBreakpoint);
    }

    const std::uint32_t stack = calls ? registerValue(dcrsr::StackPointer) : 0;
    const CpuControl::Address place = m_cpu.step(before);
    require(place.status);
    if (!place.value) {
        return State::Failed;
    }
    m_address = *place.value;
    if (m_address == next) {
        return check();
    }
    if (calls) {
        if (m_symbols->locationOf(m_address) || m_cpu.hasBreakpointAt(m_address)) {
            return State::Done;
        }
        return run({next, stack}, AfterRun::Check) ? std::nullopt
                                                   : std::optional(State::NoBreakpoint);
    }
    if (isReturn(first, second)) {
        return checkReturn();
    }
    // A jump to another function instead of a call at the end of this one.
    const bool isHidden = m_line && !m_symbols->locationOf(m_address);
    if (isHidden || (m_symbols->isFunctionStart(m_address) && !m_visited.contains(m_address))) {
        if (m_cpu.hasBreakpointAt(m_address) || (m_kind == StepKind::Into && !isHidden)) {
            return State::Done;
        }
        const std::optional<Target> target = returnTarget(registerValue(dcrsr::LinkRegister),
                                                          registerValue(dcrsr::StackPointer));
        if (!target) {
            return State::Done;
        }
        return run(*target, AfterRun::CheckReturn) ? std::nullopt
                                                   : std::optional(State::NoBreakpoint);
    }
    return check();
}

std::optional<CpuStepper::State> CpuStepper::checkReturn()
{
    if (exception() != m_exception || !m_symbols->locationOf(m_address)
        || m_symbols->isLineStart(m_address)) {
        return State::Done;
    }
    // In the middle of the line with the call: complete it.
    enterLine();
    return m_cpu.hasBreakpointAt(m_address) ? std::optional(State::Done) : std::nullopt;
}

std::optional<CpuStepper::State> CpuStepper::check()
{
    if (m_cpu.hasBreakpointAt(m_address)) {
        return State::Done;
    }
    const std::optional<SourceLocation> line = m_symbols->locationOf(m_address);
    if (line && line != m_line && m_symbols->isLineStart(m_address)) {
        return State::Done;
    }
    const bool isLoop = !m_visited.insert(m_address).second;
    if (isLoop && std::chrono::steady_clock::now() - m_start > LoopPatience) {
        return State::Done;
    }
    return std::nullopt;
}

std::uint32_t CpuStepper::registerValue(std::uint32_t number)
{
    const CpuControl::Address result = m_cpu.readRegister(number);
    require(result.status);
    return result.value.value_or(0);
}

std::uint32_t CpuStepper::exception()
{
    return registerValue(dcrsr::ProgramStatus) & 0x1FF;
}

std::optional<std::uint32_t> CpuStepper::codeAt(std::uint32_t address) const
{
    for (const MemoryRegion &region : m_symbols->memoryRegions()) {
        const std::uint32_t offset = address - region.range.address;
        if (address >= region.range.address && offset + 1 < region.data.size()) {
            return region.data[offset] | (std::uint32_t{region.data[offset + 1]} << 8);
        }
    }
    return std::nullopt;
}
