#include "core/MockProbe.h"

#include "core/CortexMRegisters.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace {

using namespace cortexm;

// FP_CTRL.NUM_CODE1, bits [7:4].
constexpr std::uint32_t FpCtrlNumCode = MockProbe::BreakpointCount << 4;

// Bits [29] and [1] of FP_COMPn are reserved.
constexpr std::uint32_t FpCompMask = 0xDFFFFFFD;

// Sections closer than this become one block, so that reading over the padding
// between them works as on a real chip.
constexpr std::uint32_t MaxPadding = 1024;

// Larger regions cannot be real memory of a microcontroller.
constexpr std::uint32_t MaxRegionSize = 64 * 1024 * 1024;

constexpr auto MoveInterval = std::chrono::milliseconds(100);
constexpr auto BreakpointDelay = std::chrono::milliseconds(300);

bool isFpComp(std::uint32_t address)
{
    return address >= fpb::Comp0Address
        && address < fpb::compAddress(MockProbe::BreakpointCount);
}

} // namespace

MockProbe::MockProbe()
    : MockProbe({MemoryRegion{.range = {RamBase, RamSize}}})
{
}

MockProbe::MockProbe(const std::vector<MemoryRegion> &regions,
                     std::vector<MovingValue> movingValues)
    : m_movingValues(std::move(movingValues))
{
    std::vector<const MemoryRegion *> sorted;
    for (const MemoryRegion &region : regions) {
        const std::uint64_t end = std::uint64_t{region.range.address} + region.range.size;
        if (region.range.size <= MaxRegionSize && end <= 0xFFFFF000) {
            sorted.push_back(&region);
        }
    }
    std::sort(sorted.begin(), sorted.end(), [](const MemoryRegion *a, const MemoryRegion *b) {
        return a->range.address < b->range.address;
    });

    for (const MemoryRegion *region : sorted) {
        const std::uint32_t start = region->range.address & ~3u;
        const std::uint32_t end = (region->range.address + region->range.size + 3) & ~3u;
        if (m_ram.empty() || start > m_ram.back().base + m_ram.back().bytes.size() + MaxPadding) {
            m_ram.push_back({.base = start});
        }
        Ram &ram = m_ram.back();
        ram.bytes.resize(std::max<std::size_t>(ram.bytes.size(), end - ram.base));
        std::copy(region->data.begin(), region->data.end(),
                  ram.bytes.begin() + (region->range.address - ram.base));
    }
    m_initialRam = m_ram;
}

ProbeStatus MockProbe::connect()
{
    if (m_linkBroken) {
        return ProbeStatus::LinkLost;
    }
    m_connected = true;
    return ProbeStatus::Ok;
}

void MockProbe::disconnect()
{
    m_connected = false;
}

bool MockProbe::isConnected() const
{
    return m_connected && !m_linkBroken;
}

void MockProbe::setLinkBroken(bool broken)
{
    m_linkBroken = broken;
    if (broken) {
        m_connected = false;
    }
}

void MockProbe::setPlaces(std::vector<std::uint32_t> addresses)
{
    m_places = std::move(addresses);
    m_nextPlace = 0;
}

void MockProbe::resetTarget()
{
    m_ram = m_initialRam;
    // The second word of the vector table; bit 0 only tells that it is Thumb code.
    m_programCounter = 0;
    if (m_ram.front().bytes.size() >= 8
        && readWord(m_ram.front().base + 4, m_programCounter) == ProbeStatus::Ok) {
        m_programCounter &= ~1u;
    }
    m_moveCount = 0;
    m_wasReset = true;
    // C_DEBUGEN and DEMCR survive, C_HALT does not.
    m_dhcsr &= dhcsr::CDebugEn;
    if (m_dhcsr && (m_demcr & demcr::VcCoreReset)) {
        m_dhcsr |= dhcsr::CHalt | dhcsr::SHalt;
    }
}

ProbeStatus MockProbe::readMem32(std::uint32_t address, std::span<std::uint32_t> words)
{
    if (const ProbeStatus status = checkAccess(address, 4); status != ProbeStatus::Ok) {
        return status;
    }
    reachBreakpoint();
    moveValues();
    for (std::uint32_t &word : words) {
        if (const ProbeStatus status = readWord(address, word); status != ProbeStatus::Ok) {
            return status;
        }
        address += 4;
    }
    return ProbeStatus::Ok;
}

ProbeStatus MockProbe::writeMem8(std::uint32_t address, std::uint8_t value)
{
    return writeRam(address, value, 1);
}

ProbeStatus MockProbe::writeMem16(std::uint32_t address, std::uint16_t value)
{
    return writeRam(address, value, 2);
}

ProbeStatus MockProbe::writeMem32(std::uint32_t address, std::uint32_t value)
{
    if (const ProbeStatus status = checkAccess(address, 4); status != ProbeStatus::Ok) {
        return status;
    }
    if (address == dhcsr::Address) {
        writeDhcsr(value);
        updateBreakpoints();
        return ProbeStatus::Ok;
    }
    if (address == dcrsr::Address) {
        if ((m_dhcsr & dhcsr::SHalt) && value == dcrsr::ProgramCounter) {
            m_registerData = m_programCounter;
        } else {
            m_registerData = 0;
        }
        return ProbeStatus::Ok;
    }
    if (address == demcr::Address) {
        m_demcr = value;
        return ProbeStatus::Ok;
    }
    if (address == aircr::Address) {
        if ((value & aircr::KeyMask) == aircr::Key && (value & aircr::SysResetReq)) {
            resetTarget();
        }
        return ProbeStatus::Ok;
    }
    if (address == fpb::CtrlAddress) {
        if (value & fpb::CtrlKey) {
            m_fpbEnabled = (value & fpb::CtrlEnable) != 0;
        }
        updateBreakpoints();
        return ProbeStatus::Ok;
    }
    if (isFpComp(address)) {
        m_fpComp[(address - fpb::Comp0Address) / 4] = value & FpCompMask;
        updateBreakpoints();
        return ProbeStatus::Ok;
    }
    return writeRam(address, value, 4);
}

ProbeStatus MockProbe::checkAccess(std::uint32_t address, std::uint32_t size) const
{
    if (m_linkBroken) {
        return ProbeStatus::LinkLost;
    }
    if (!m_connected) {
        return ProbeStatus::NotConnected;
    }
    return address % size == 0 ? ProbeStatus::Ok : ProbeStatus::Misaligned;
}

std::uint8_t *MockProbe::ramAt(std::uint32_t address, std::uint32_t size)
{
    for (Ram &ram : m_ram) {
        // 64-bit math, so an address near the top of the map cannot wrap around.
        if (address >= ram.base
            && std::uint64_t{address} + size <= std::uint64_t{ram.base} + ram.bytes.size()) {
            return &ram.bytes[address - ram.base];
        }
    }
    return nullptr;
}

ProbeStatus MockProbe::writeRam(std::uint32_t address, std::uint32_t value, std::uint32_t size)
{
    if (const ProbeStatus status = checkAccess(address, size); status != ProbeStatus::Ok) {
        return status;
    }
    std::uint8_t *bytes = ramAt(address, size);
    if (!bytes) {
        return ProbeStatus::BusFault;
    }
    for (std::uint32_t i = 0; i < size; ++i) {
        bytes[i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
    return ProbeStatus::Ok;
}

ProbeStatus MockProbe::readWord(std::uint32_t address, std::uint32_t &value)
{
    if (address == dhcsr::Address) {
        // Core register transfers complete at once, so S_REGRDY is always set.
        value = m_dhcsr | dhcsr::SRegRdy | (m_wasReset ? dhcsr::SResetSt : 0);
        m_wasReset = false;
        return ProbeStatus::Ok;
    }
    if (address == dcrsr::DataAddress) {
        value = m_registerData;
        return ProbeStatus::Ok;
    }
    if (address == demcr::Address) {
        value = m_demcr;
        return ProbeStatus::Ok;
    }
    if (address == cpuid::Address) {
        value = cpuid::CortexM4;
        return ProbeStatus::Ok;
    }
    if (address == fpb::CtrlAddress) {
        value = FpCtrlNumCode | (m_fpbEnabled ? fpb::CtrlEnable : 0);
        return ProbeStatus::Ok;
    }
    if (isFpComp(address)) {
        value = m_fpComp[(address - fpb::Comp0Address) / 4];
        return ProbeStatus::Ok;
    }
    const std::uint8_t *bytes = ramAt(address, 4);
    if (!bytes) {
        return ProbeStatus::BusFault;
    }
    value = 0;
    for (std::uint32_t i = 0; i < 4; ++i) {
        value |= std::uint32_t{bytes[i]} << (8 * i);
    }
    return ProbeStatus::Ok;
}

void MockProbe::writeDhcsr(std::uint32_t value)
{
    if ((value & dhcsr::KeyMask) != dhcsr::Key) {
        return;
    }
    if (!(value & dhcsr::CDebugEn)) {
        // With halting debug disabled the core runs.
        m_dhcsr = 0;
        return;
    }

    const bool wasHalted = (m_dhcsr & dhcsr::SHalt) != 0;
    m_dhcsr = value & (dhcsr::CDebugEn | dhcsr::CHalt | dhcsr::CStep | dhcsr::CMaskInts);

    // Stepping runs one instruction and halts again. No code is executed here,
    // so the core is already back in the halted state.
    const bool stepped = wasHalted && (value & dhcsr::CStep);
    if (stepped && !(value & dhcsr::CHalt)) {
        // Some instructions have 32 bits.
        const std::uint8_t *code = ramAt(m_programCounter, 2);
        m_programCounter += code && (code[1] >> 3) >= 0x1D ? 4 : 2;
    }
    const std::vector<std::uint32_t> places = breakpoints();
    if (wasHalted && !(value & dhcsr::CHalt)
        && std::find(places.begin(), places.end(), m_programCounter) != places.end()) {
        // It is still at a breakpoint, so it halts again at once.
        m_dhcsr |= dhcsr::CHalt | dhcsr::SHalt;
        return;
    }
    if ((value & dhcsr::CHalt) || stepped) {
        m_dhcsr |= dhcsr::CHalt | dhcsr::SHalt;
        if (!wasHalted && !m_places.empty()) {
            m_programCounter = m_places[m_nextPlace++ % m_places.size()];
        }
    }
}

std::vector<std::uint32_t> MockProbe::breakpoints() const
{
    std::vector<std::uint32_t> result;
    for (const std::uint32_t value : m_fpComp) {
        if (m_fpbEnabled && (value & fpb::CompEnable)) {
            result.push_back((value & 0x1FFFFFFC) | (value & 0x80000000 ? 2 : 0));
        }
    }
    return result;
}

void MockProbe::updateBreakpoints()
{
    m_breakpointTime = Clock::now() + BreakpointDelay;
    m_wasInDanger = m_wasInDanger
        || (!breakpoints().empty() && !(m_dhcsr & dhcsr::CDebugEn));
}

void MockProbe::reachBreakpoint()
{
    if ((m_dhcsr & dhcsr::SHalt) || !(m_dhcsr & dhcsr::CDebugEn)
        || Clock::now() < m_breakpointTime) {
        return;
    }
    if (const std::vector<std::uint32_t> places = breakpoints(); !places.empty()) {
        m_programCounter = places[m_nextBreakpoint++ % places.size()];
        m_dhcsr |= dhcsr::CHalt | dhcsr::SHalt;
    }
}

void MockProbe::moveValues()
{
    if (m_movingValues.empty()) {
        return;
    }
    if (m_dhcsr & dhcsr::SHalt) {
        m_lastMove = Clock::now(); // go on from here
        return;
    }
    for (const Clock::time_point now = Clock::now(); now - m_lastMove >= MoveInterval;) {
        // After a long pause go on from now instead of catching up.
        m_lastMove = now - m_lastMove > 10 * MoveInterval ? now : m_lastMove + MoveInterval;
        ++m_moveCount;

        for (const MovingValue &moving : m_movingValues) {
            std::uint32_t value = 0;
            if (readWord(moving.address, value) != ProbeStatus::Ok) {
                continue;
            }
            if (moving.kind == TypeKind::Float) {
                const float step = std::cos(static_cast<float>(m_moveCount) * 0.1f) * 0.1f;
                value = std::bit_cast<std::uint32_t>(std::bit_cast<float>(value) + step);
            } else {
                ++value;
            }
            writeRam(moving.address, value, 4);
        }
    }
}
