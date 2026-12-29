#include "core/CpuControl.h"

#include "core/CortexMRegisters.h"

#include <algorithm>
#include <chrono>
#include <thread>

namespace {

using namespace cortexm;
using namespace std::chrono_literals;

// Much longer than a processor needs, also with a slow clock.
constexpr auto Patience = 300ms;
constexpr auto WaitStep = 2ms;
constexpr auto ResetTime = 10ms;

} // namespace

CpuControl::CpuControl(IProbe &probe)
    : m_probe(probe)
{
}

ProbeStatus CpuControl::readWord(std::uint32_t address, std::uint32_t &value)
{
    return m_probe.readMem32(address, {&value, 1});
}

CpuControl::Reading CpuControl::read()
{
    std::uint32_t value = 0;
    if (const ProbeStatus status = readWord(dhcsr::Address, value); status != ProbeStatus::Ok) {
        return {.status = status};
    }
    Reading reading{.wasReset = (value & dhcsr::SResetSt) != 0};
    if (reading.wasReset) {
        m_atStart = false;
        if (!allBreakpoints().empty()) {
            reading.status = writeBreakpoints().status; // some chips forget them
        }
    }
    if (!(value & dhcsr::SHalt)) {
        reading.state = CpuState::Running;
        if (m_held) {
            // Something else started it, for example a watchdog reset.
            m_held = false;
            m_atStart = false;
            if (reading.status == ProbeStatus::Ok) {
                reading.status = restoreDebugEnable();
            }
        }
        if (reading.status == ProbeStatus::Ok) {
            reading.status = restoreVectorCatch();
        }
    } else {
        m_held = m_held || !allBreakpoints().empty(); // it reached one
        reading.state = m_atStart ? CpuState::Stopped : CpuState::Paused;
    }
    return reading;
}

CpuControl::Result CpuControl::waitForStatus(std::uint32_t mask, std::uint32_t expected)
{
    const auto end = std::chrono::steady_clock::now() + Patience;
    std::uint32_t seen = 0; // S_RESET_ST is cleared by reading it
    for (;;) {
        std::uint32_t value = 0;
        ProbeStatus status = readWord(dhcsr::Address, value);
        if (status == ProbeStatus::Ok) {
            seen |= value & dhcsr::SResetSt;
            if (((value | seen) & mask) == expected) {
                return {.done = true};
            }
        }
        // While the chip resets, accesses can fail.
        if (std::chrono::steady_clock::now() >= end) {
            return {.status = status};
        }
        if (IProbe::isConnectionError(status) && m_probe.connect() != ProbeStatus::Ok) {
            return {.status = status};
        }
        std::this_thread::sleep_for(WaitStep);
    }
}

CpuControl::Address CpuControl::programCounter()
{
    return readRegister(dcrsr::ProgramCounter);
}

CpuControl::AllRegisters CpuControl::readRegisters(bool withFloats)
{
    AllRegisters result;
    CpuRegisters values;
    bool isHalted = true;
    const auto read = [&](std::uint32_t number, std::uint32_t &value) {
        if (result.status == ProbeStatus::Ok && isHalted) {
            const Address place = readRegister(number);
            result.status = place.status;
            isHalted = place.value.has_value();
            value = place.value.value_or(0);
        }
    };
    for (std::uint32_t i = 0; i < values.general.size(); ++i) {
        read(i, values.general[i]);
    }
    read(dcrsr::ProgramStatus, values.status);
    read(dcrsr::MainStackPointer, values.mainStack);
    read(dcrsr::ProcessStackPointer, values.processStack);
    read(dcrsr::Special, values.special);
    std::uint32_t features = 0;
    if (withFloats && result.status == ProbeStatus::Ok && isHalted) {
        const ProbeStatus status = readWord(mvfr0::Address, features);
        result.status = IProbe::isConnectionError(status) ? status : ProbeStatus::Ok;
        features = status == ProbeStatus::Ok ? features : 0;
    }
    if (features != 0) {
        values.floats.resize(33);
        for (std::uint32_t i = 0; i < 32; ++i) {
            read(dcrsr::FirstFloat + i, values.floats[i]);
        }
        read(dcrsr::FloatStatus, values.floats[32]);
    }
    if (result.status == ProbeStatus::Ok && isHalted) {
        result.values = std::move(values);
    }
    return result;
}

CpuControl::Address CpuControl::readRegister(std::uint32_t number)
{
    std::uint32_t value = 0;
    if (const ProbeStatus status = readWord(dhcsr::Address, value);
        status != ProbeStatus::Ok || !(value & dhcsr::SHalt)) {
        return {.status = status};
    }
    if (const ProbeStatus status = m_probe.writeMem32(dcrsr::Address, number);
        status != ProbeStatus::Ok) {
        return {.status = status};
    }
    constexpr std::uint32_t Ready = dhcsr::SHalt | dhcsr::SRegRdy;
    if (const Result ready = waitForStatus(Ready, Ready); !ready.done) {
        return {.status = ready.status};
    }
    const ProbeStatus status = readWord(dcrsr::DataAddress, value);
    return status == ProbeStatus::Ok ? Address{.value = value} : Address{.status = status};
}

ProbeStatus CpuControl::restoreDebugEnable()
{
    if (m_held || !allBreakpoints().empty() || !m_debugBefore) {
        return ProbeStatus::Ok;
    }
    // Otherwise a BKPT instruction in the program would halt it later instead of
    // causing a fault as before.
    const ProbeStatus status = *m_debugBefore
        ? ProbeStatus::Ok
        : m_probe.writeMem32(dhcsr::Address, dhcsr::Key);
    if (status == ProbeStatus::Ok) {
        m_debugBefore.reset();
    }
    return status;
}

ProbeStatus CpuControl::restoreVectorCatch()
{
    if (!m_demcr) {
        return ProbeStatus::Ok;
    }
    // Otherwise every later reset of the program would halt it.
    const ProbeStatus status
        = m_probe.writeMem32(demcr::Address, *m_demcr & ~demcr::VcCoreReset);
    if (status == ProbeStatus::Ok) {
        m_demcr.reset();
    }
    return status;
}

CpuControl::Result CpuControl::pause()
{
    std::uint32_t before = 0;
    if (const ProbeStatus status = readWord(dhcsr::Address, before); status != ProbeStatus::Ok) {
        return {.status = status};
    }
    if (!m_debugBefore) {
        m_debugBefore = (before & dhcsr::CDebugEn) != 0;
    }
    const std::uint32_t halt = dhcsr::Key | dhcsr::CDebugEn | dhcsr::CHalt;
    if (const ProbeStatus status = m_probe.writeMem32(dhcsr::Address, halt);
        status != ProbeStatus::Ok) {
        return {.status = status};
    }
    // Even if the answer gets lost, the processor may stand still now.
    m_held = true;
    m_atStart = false;
    m_interruptsWait = false;
    const Result result = waitForStatus(dhcsr::SHalt, dhcsr::SHalt);
    if (!result.done && result.status == ProbeStatus::Ok) {
        // It must not halt later, when nobody expects it.
        (void)m_probe.writeMem32(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn);
        m_held = false;
        (void)restoreDebugEnable();
    }
    return result;
}

CpuControl::Result CpuControl::start()
{
    if (!m_debugBefore) {
        m_debugBefore = true; // halted by somebody else, who also enabled debugging
    }
    if (const ProbeStatus status = restoreVectorCatch(); status != ProbeStatus::Ok) {
        return {.status = status};
    }
    if (const ProbeStatus status = leaveBreakpoint(); status != ProbeStatus::Ok) {
        return {.status = status};
    }
    return resume();
}

CpuControl::Result CpuControl::resume()
{
    if (const ProbeStatus status = finishSteps(); status != ProbeStatus::Ok) {
        return {.status = status};
    }
    if (const ProbeStatus status
        = m_probe.writeMem32(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn);
        status != ProbeStatus::Ok) {
        return {.status = status};
    }
    // With breakpoints it can be halted again already, which is no failure.
    if (allBreakpoints().empty()) {
        if (const Result result = waitForStatus(dhcsr::SHalt, 0); !result.done) {
            return result;
        }
    }
    m_held = false;
    m_atStart = false;
    const ProbeStatus status = restoreDebugEnable();
    return {.status = status, .done = status == ProbeStatus::Ok};
}

CpuControl::Result CpuControl::stop()
{
    // Halted first, so that the program does not run on until the reset.
    if (const Result paused = pause(); !paused.done) {
        return paused;
    }
    std::uint32_t old = 0;
    if (const ProbeStatus status = readWord(demcr::Address, old); status != ProbeStatus::Ok) {
        return {.status = status};
    }
    m_demcr = old;
    if (const ProbeStatus status
        = m_probe.writeMem32(demcr::Address, old | demcr::VcCoreReset);
        status != ProbeStatus::Ok) {
        return {.status = status};
    }
    // The answer to this write can get lost in the reset, so only the state
    // afterwards counts.
    const ProbeStatus requested
        = m_probe.writeMem32(aircr::Address, aircr::Key | aircr::SysResetReq);
    std::this_thread::sleep_for(ResetTime);
    if (IProbe::isConnectionError(requested) && m_probe.connect() != ProbeStatus::Ok) {
        return {.status = requested};
    }

    constexpr std::uint32_t HaltedAfterReset = dhcsr::SHalt | dhcsr::SResetSt;
    const Result result = waitForStatus(HaltedAfterReset, HaltedAfterReset);
    m_atStart = result.done;
    if (IProbe::isConnectionError(result.status)) {
        return result;
    }
    ProbeStatus status = restoreVectorCatch();
    if (status == ProbeStatus::Ok && !allBreakpoints().empty()) {
        status = writeBreakpoints().status; // some chips forget them
    }
    return {.status = result.done ? status : result.status, .done = result.done};
}

CpuControl::Capacity CpuControl::breakpointCapacity()
{
    std::uint32_t ctrl = 0;
    const ProbeStatus status = readWord(fpb::CtrlAddress, ctrl);
    return {.status = status,
            .count = status == ProbeStatus::Ok ? static_cast<int>(fpb::breakpointCount(ctrl)) : 0};
}

CpuControl::Result CpuControl::setBreakpoints(std::span<const std::uint32_t> addresses)
{
    if (addresses.empty()) {
        if (!m_target) {
            return clearBreakpoints();
        }
        m_breakpoints.clear();
        return writeBreakpoints();
    }
    std::uint32_t value = 0;
    if (const ProbeStatus status = readWord(dhcsr::Address, value); status != ProbeStatus::Ok) {
        return {.status = status};
    }
    if (!m_debugBefore) {
        m_debugBefore = (value & dhcsr::CDebugEn) != 0;
    }
    if (!(value & dhcsr::CDebugEn)) {
        if (const ProbeStatus status
            = m_probe.writeMem32(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn);
            status != ProbeStatus::Ok) {
            return {.status = status};
        }
    }
    m_breakpoints.assign(addresses.begin(), addresses.end());
    Result result = writeBreakpoints();
    if (!result.done && result.status == ProbeStatus::Ok && m_target) {
        m_target.reset(); // the user goes first
        result = writeBreakpoints();
    }
    if (!result.done && !IProbe::isConnectionError(result.status)) {
        (void)clearBreakpoints();
    }
    return result;
}

CpuControl::Result CpuControl::writeBreakpoints()
{
    std::uint32_t ctrl = 0;
    if (const ProbeStatus status = readWord(fpb::CtrlAddress, ctrl); status != ProbeStatus::Ok) {
        return {.status = status};
    }
    const bool secondVersion = fpb::isSecondVersion(ctrl);
    std::vector<std::uint32_t> values(fpb::breakpointCount(ctrl), 0);
    const std::vector<std::uint32_t> addresses = allBreakpoints();
    if (addresses.size() > values.size()) {
        return {};
    }
    for (std::size_t i = 0; i < addresses.size(); ++i) {
        if (!secondVersion && addresses[i] >= fpb::FirstVersionEnd) {
            return {};
        }
        values[i] = fpb::compValue(addresses[i], secondVersion);
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
        const std::uint32_t address = fpb::compAddress(static_cast<std::uint32_t>(i));
        if (const ProbeStatus status = m_probe.writeMem32(address, values[i]);
            status != ProbeStatus::Ok) {
            return {.status = status};
        }
    }
    if (const ProbeStatus status
        = m_probe.writeMem32(fpb::CtrlAddress, fpb::CtrlKey | fpb::CtrlEnable);
        status != ProbeStatus::Ok) {
        return {.status = status};
    }
    std::vector<std::uint32_t> stored(values.size());
    const ProbeStatus status = m_probe.readMem32(fpb::Comp0Address, stored);
    return {.status = status, .done = status == ProbeStatus::Ok && stored == values};
}

std::vector<std::uint32_t> CpuControl::allBreakpoints() const
{
    std::vector<std::uint32_t> result = m_breakpoints;
    if (m_target && !hasBreakpointAt(*m_target)) {
        result.push_back(*m_target);
    }
    return result;
}

bool CpuControl::hasBreakpointAt(std::uint32_t address) const
{
    return std::find(m_breakpoints.begin(), m_breakpoints.end(), address) != m_breakpoints.end();
}

CpuControl::Result CpuControl::runTo(std::uint32_t address, std::uint32_t from)
{
    if (!m_debugBefore) {
        m_debugBefore = true; // see start()
    }
    m_target = address;
    if (const Result result = writeBreakpoints(); !result.done) {
        m_target.reset();
        return result;
    }
    if (address != from) {
        if (const ProbeStatus status = leaveBreakpoint(); status != ProbeStatus::Ok) {
            return {.status = status};
        }
    }
    return resume();
}

CpuControl::Result CpuControl::clearTarget()
{
    if (!m_target) {
        return {.done = true};
    }
    if (m_breakpoints.empty()) {
        return clearBreakpoints();
    }
    m_target.reset();
    return writeBreakpoints();
}

CpuControl::Result CpuControl::clearBreakpoints()
{
    if (allBreakpoints().empty()) {
        return {.done = true};
    }
    std::uint32_t value = 0;
    ProbeStatus status = m_probe.writeMem32(fpb::CtrlAddress, fpb::CtrlKey);
    if (status == ProbeStatus::Ok) {
        status = readWord(fpb::CtrlAddress, value);
    }
    for (std::uint32_t i = 0; status == ProbeStatus::Ok && i < fpb::breakpointCount(value); ++i) {
        status = m_probe.writeMem32(fpb::compAddress(i), 0);
    }
    if (status == ProbeStatus::Ok) {
        status = readWord(dhcsr::Address, value);
    }
    if (status != ProbeStatus::Ok) {
        return {.status = status};
    }
    m_held = m_held || (value & dhcsr::SHalt) != 0; // it reached one just before
    m_breakpoints.clear();
    m_target.reset();
    status = restoreDebugEnable();
    return {.status = status, .done = status == ProbeStatus::Ok};
}

ProbeStatus CpuControl::leaveBreakpoint()
{
    const std::vector<std::uint32_t> all = allBreakpoints();
    if (all.empty()) {
        return ProbeStatus::Ok;
    }
    const Address place = programCounter();
    if (place.status != ProbeStatus::Ok || !place.value
        || std::find(all.begin(), all.end(), *place.value) == all.end()) {
        return place.status;
    }
    const ProbeStatus status = step(*place.value).status;
    return status == ProbeStatus::Ok ? finishSteps() : status;
}

CpuControl::Address CpuControl::step(std::uint32_t from)
{
    // C_MASKINTS may only change while halted.
    constexpr std::uint32_t Halted = dhcsr::Key | dhcsr::CDebugEn | dhcsr::CHalt;
    if (!m_debugBefore) {
        m_debugBefore = true; // see start()
    }
    ProbeStatus status = ProbeStatus::Ok;
    const std::vector<std::uint32_t> all = allBreakpoints();
    const bool isAtBreakpoint = std::find(all.begin(), all.end(), from) != all.end();
    if (isAtBreakpoint) {
        status = m_probe.writeMem32(fpb::CtrlAddress, fpb::CtrlKey);
    }
    if (status == ProbeStatus::Ok && !m_interruptsWait) {
        status = m_probe.writeMem32(dhcsr::Address, Halted | dhcsr::CMaskInts);
        m_interruptsWait = true;
    }
    if (status == ProbeStatus::Ok) {
        status = m_probe.writeMem32(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn | dhcsr::CStep
                                        | dhcsr::CMaskInts);
        m_held = true;
        m_atStart = false;
    }
    if (status == ProbeStatus::Ok) {
        const Result stepped = waitForStatus(dhcsr::SHalt, dhcsr::SHalt);
        status = stepped.status;
        if (status == ProbeStatus::Ok && !stepped.done) {
            // An instruction that waits for something.
            status = m_probe.writeMem32(dhcsr::Address, Halted | dhcsr::CMaskInts);
            if (status == ProbeStatus::Ok) {
                status = waitForStatus(dhcsr::SHalt, dhcsr::SHalt).status;
            }
        }
    }
    if (status == ProbeStatus::Ok && isAtBreakpoint) {
        status = m_probe.writeMem32(fpb::CtrlAddress, fpb::CtrlKey | fpb::CtrlEnable);
    }
    return status == ProbeStatus::Ok ? programCounter() : Address{.status = status};
}

ProbeStatus CpuControl::finishSteps()
{
    if (!m_interruptsWait) {
        return ProbeStatus::Ok;
    }
    const ProbeStatus status = m_probe.writeMem32(
        dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn | dhcsr::CHalt);
    if (status == ProbeStatus::Ok) {
        m_interruptsWait = false;
    }
    return status;
}

bool CpuControl::release()
{
    if (!m_held && allBreakpoints().empty()) {
        return true;
    }
    if (!m_probe.isConnected() && m_probe.connect() != ProbeStatus::Ok) {
        return false;
    }
    return clearBreakpoints().done && (!m_held || start().done);
}
