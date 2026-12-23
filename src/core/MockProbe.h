#ifndef COLDHEX_CORE_MOCKPROBE_H
#define COLDHEX_CORE_MOCKPROBE_H

#include "core/IProbe.h"

#include <array>
#include <cstddef>
#include <vector>

// Virtual Cortex-M4 target, used for tests and for running without hardware.
// It models RAM, DHCSR and the FPB registers. It does not execute code, so a
// breakpoint can be set but is never hit.
class MockProbe final : public IProbe
{
public:
    static constexpr std::uint32_t RamBase = 0x20000000;
    static constexpr std::uint32_t RamSize = 64 * 1024;
    static constexpr std::size_t BreakpointCount = 6;

    MockProbe();

    ProbeStatus connect() override;
    void disconnect() override;
    bool isConnected() const override;

    ProbeStatus readMem32(std::uint32_t address, std::span<std::uint32_t> words) override;
    ProbeStatus writeMem8(std::uint32_t address, std::uint8_t value) override;
    ProbeStatus writeMem16(std::uint32_t address, std::uint16_t value) override;
    ProbeStatus writeMem32(std::uint32_t address, std::uint32_t value) override;

    // Simulates an unplugged cable: every access and connect() fails with
    // LinkLost until the link is restored and connect() is called again.
    void setLinkBroken(bool broken);

private:
    ProbeStatus checkAccess(std::uint32_t address, std::uint32_t size) const;
    ProbeStatus writeRam(std::uint32_t address, std::uint32_t value, std::uint32_t size);
    ProbeStatus readWord(std::uint32_t address, std::uint32_t &value) const;
    void writeDhcsr(std::uint32_t value);

    std::vector<std::uint8_t> m_ram;
    std::uint32_t m_dhcsr = 0;
    bool m_fpbEnabled = false;
    std::array<std::uint32_t, BreakpointCount> m_fpComp{};
    bool m_connected = false;
    bool m_linkBroken = false;
};

#endif // COLDHEX_CORE_MOCKPROBE_H
