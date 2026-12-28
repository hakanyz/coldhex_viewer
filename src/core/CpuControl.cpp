#include "core/CpuControl.h"

#include "core/CortexMRegisters.h"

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
    }
    if (!(value & dhcsr::SHalt)) {
        reading.state = CpuState::Running;
        if (m_held) {
            // Something else started it, for example a watchdog reset.
            m_held = false;
            m_atStart = false;
            reading.status = restoreDebugEnable();
        }
        if (reading.status == ProbeStatus::Ok) {
            reading.status = restoreVectorCatch();
        }
    } else {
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
    std::uint32_t value = 0;
    if (const ProbeStatus status = readWord(dhcsr::Address, value);
        status != ProbeStatus::Ok || !(value & dhcsr::SHalt)) {
        return {.status = status};
    }
    if (const ProbeStatus status
        = m_probe.writeMem32(dcrsr::Address, dcrsr::ProgramCounter);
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
    // Otherwise a BKPT instruction in the program would halt it later instead of
    // causing a fault as before.
    return m_debugWasEnabled ? ProbeStatus::Ok : m_probe.writeMem32(dhcsr::Address, dhcsr::Key);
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
    if (!m_held) {
        m_debugWasEnabled = (before & dhcsr::CDebugEn) != 0;
    }
    const std::uint32_t halt = dhcsr::Key | dhcsr::CDebugEn | dhcsr::CHalt;
    if (const ProbeStatus status = m_probe.writeMem32(dhcsr::Address, halt);
        status != ProbeStatus::Ok) {
        return {.status = status};
    }
    // Even if the answer gets lost, the processor may stand still now.
    m_held = true;
    m_atStart = false;
    const Result result = waitForStatus(dhcsr::SHalt, dhcsr::SHalt);
    if (!result.done && result.status == ProbeStatus::Ok) {
        // It must not halt later, when nobody expects it.
        (void)m_probe.writeMem32(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn);
        (void)restoreDebugEnable();
        m_held = false;
    }
    return result;
}

CpuControl::Result CpuControl::start()
{
    if (!m_held) {
        // Halted by somebody else, who also enabled debugging.
        m_debugWasEnabled = true;
    }
    if (const ProbeStatus status = restoreVectorCatch(); status != ProbeStatus::Ok) {
        return {.status = status};
    }
    if (const ProbeStatus status
        = m_probe.writeMem32(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn);
        status != ProbeStatus::Ok) {
        return {.status = status};
    }
    const Result result = waitForStatus(dhcsr::SHalt, 0);
    if (!result.done) {
        return result;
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
    const ProbeStatus status = restoreVectorCatch();
    return {.status = result.done ? status : result.status, .done = result.done};
}

bool CpuControl::release()
{
    if (!m_held) {
        return true;
    }
    if (!m_probe.isConnected() && m_probe.connect() != ProbeStatus::Ok) {
        return false;
    }
    return start().done;
}
