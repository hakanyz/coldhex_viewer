#include "core/MockProbe.h"

#include "core/CortexMRegisters.h"

namespace {

using namespace cortexm;

// FP_CTRL.NUM_CODE1, bits [7:4].
constexpr std::uint32_t FpCtrlNumCode = MockProbe::BreakpointCount << 4;

// Bits [29] and [1] of FP_COMPn are reserved.
constexpr std::uint32_t FpCompMask = 0xDFFFFFFD;

bool inRam(std::uint32_t address, std::uint32_t size)
{
    // 64-bit math, so an address near the top of the map cannot wrap around.
    const std::uint64_t end = std::uint64_t{address} + size;
    return address >= MockProbe::RamBase
        && end <= std::uint64_t{MockProbe::RamBase} + MockProbe::RamSize;
}

bool isFpComp(std::uint32_t address)
{
    return address >= fpb::Comp0Address
        && address < fpb::compAddress(MockProbe::BreakpointCount);
}

} // namespace

MockProbe::MockProbe()
    : m_ram(RamSize, 0)
{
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

ProbeStatus MockProbe::readMem32(std::uint32_t address, std::span<std::uint32_t> words)
{
    if (const ProbeStatus status = checkAccess(address, 4); status != ProbeStatus::Ok) {
        return status;
    }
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
        return ProbeStatus::Ok;
    }
    if (address == fpb::CtrlAddress) {
        if (value & fpb::CtrlKey) {
            m_fpbEnabled = (value & fpb::CtrlEnable) != 0;
        }
        return ProbeStatus::Ok;
    }
    if (isFpComp(address)) {
        m_fpComp[(address - fpb::Comp0Address) / 4] = value & FpCompMask;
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

ProbeStatus MockProbe::writeRam(std::uint32_t address, std::uint32_t value, std::uint32_t size)
{
    if (const ProbeStatus status = checkAccess(address, size); status != ProbeStatus::Ok) {
        return status;
    }
    if (!inRam(address, size)) {
        return ProbeStatus::BusFault;
    }
    for (std::uint32_t i = 0; i < size; ++i) {
        m_ram[address - RamBase + i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
    return ProbeStatus::Ok;
}

ProbeStatus MockProbe::readWord(std::uint32_t address, std::uint32_t &value) const
{
    if (address == dhcsr::Address) {
        // Core register transfers complete at once, so S_REGRDY is always set.
        value = m_dhcsr | dhcsr::SRegRdy;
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
    if (!inRam(address, 4)) {
        return ProbeStatus::BusFault;
    }
    value = 0;
    for (std::uint32_t i = 0; i < 4; ++i) {
        value |= std::uint32_t{m_ram[address - RamBase + i]} << (8 * i);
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
    if ((value & dhcsr::CHalt) || stepped) {
        m_dhcsr |= dhcsr::CHalt | dhcsr::SHalt;
    }
}
