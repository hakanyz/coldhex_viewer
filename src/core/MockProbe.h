#ifndef COLDHEX_CORE_MOCKPROBE_H
#define COLDHEX_CORE_MOCKPROBE_H

#include "core/IProbe.h"
#include "core/Memory.h"
#include "core/Types.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <vector>

// Virtual Cortex-M4 target, used for tests and for running without hardware.
// It models RAM, resets, DHCSR and the FPB registers. It does not execute code, so a
// breakpoint is simply reached after some time, and steps ignore all jumps.
class MockProbe final : public IProbe
{
public:
    static constexpr std::uint32_t RamBase = 0x20000000;
    static constexpr std::uint32_t RamSize = 64 * 1024;
    static constexpr std::size_t BreakpointCount = 6;

    // A 32-bit variable that keeps changing, so that a live view has something
    // to show. A value written by the user is the new starting point.
    struct MovingValue
    {
        std::uint32_t address = 0;
        TypeKind kind = TypeKind::UnsignedInt; // or SignedInt, Float
    };

    // 64 KB of RAM, filled with zeros.
    MockProbe();
    // The memory of a program, with its initial content.
    explicit MockProbe(const std::vector<MemoryRegion> &regions,
                       std::vector<MovingValue> movingValues = {});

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

    // Where the program can be when it is halted, one after the other. It is not
    // executed, so somebody has to tell.
    void setPlaces(std::vector<std::uint32_t> addresses);

    // Whether there ever was a breakpoint without halting debug. Reaching it would
    // crash the program of a real target.
    bool wasInDanger() const { return m_wasInDanger; }

    // A reset that nobody asked for, as by a watchdog. The memory gets its
    // initial content.
    void resetTarget();

private:
    using Clock = std::chrono::steady_clock;

    struct Ram
    {
        std::uint32_t base = 0;
        std::vector<std::uint8_t> bytes{};
    };

    ProbeStatus checkAccess(std::uint32_t address, std::uint32_t size) const;
    std::uint8_t *ramAt(std::uint32_t address, std::uint32_t size);
    ProbeStatus writeRam(std::uint32_t address, std::uint32_t value, std::uint32_t size);
    ProbeStatus readWord(std::uint32_t address, std::uint32_t &value);
    void writeDhcsr(std::uint32_t value);
    void moveValues();
    std::vector<std::uint32_t> breakpoints() const; // the active ones
    void updateBreakpoints(); // after a change
    void reachBreakpoint();

    std::vector<Ram> m_ram; // sorted by address
    std::vector<Ram> m_initialRam;
    std::vector<MovingValue> m_movingValues;
    Clock::time_point m_lastMove = Clock::now();
    std::uint32_t m_moveCount = 0;
    std::uint32_t m_dhcsr = 0;
    std::uint32_t m_demcr = 0;
    bool m_wasReset = false; // S_RESET_ST
    std::uint32_t m_programCounter = 0;
    std::uint32_t m_registerData = 0; // DCRDR
    std::vector<std::uint32_t> m_places;
    std::size_t m_nextPlace = 0;
    Clock::time_point m_breakpointTime{}; // when the next one is reached
    std::size_t m_nextBreakpoint = 0;
    bool m_wasInDanger = false;
    bool m_fpbEnabled = false;
    std::array<std::uint32_t, BreakpointCount> m_fpComp{};
    bool m_connected = false;
    bool m_linkBroken = false;
};

#endif // COLDHEX_CORE_MOCKPROBE_H
