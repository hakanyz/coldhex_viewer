#ifndef COLDHEX_TESTS_FAKECPU_H
#define COLDHEX_TESTS_FAKECPU_H

#include "core/IProbe.h"

#include <array>
#include <cstdint>
#include <map>
#include <vector>

// A Cortex-M that executes a few Thumb instructions, to test steps. It runs only
// while somebody accesses it.
class FakeCpu : public IProbe
{
public:
    static constexpr std::uint32_t StackTop = 0x20001000;

    void setCode(std::uint32_t address, const std::vector<std::uint16_t> &code);
    // Stands still here, with an empty stack.
    void place(std::uint32_t address);

    // Its interrupt waits to be executed.
    std::uint32_t handler = 0;
    int pendingInterrupts = 0;
    // An instruction of the test: sets the zero flag if `isReady`.
    static constexpr std::uint16_t CheckReady = 0xDE01;
    static constexpr std::uint16_t SetReady = 0xDE02;
    static constexpr std::uint16_t CallSupervisor = 0xDF00;
    bool isReady = false;
    int breakpointCount = 6;
    bool hasFloats = false; // S0 is 0, S1 is 1, ...
    bool isBroken = false; // the link

    std::uint32_t pc() const { return m_registers[15]; }
    std::uint32_t &r0() { return m_registers[0]; }
    std::uint32_t sp() const { return m_registers[13]; }
    std::uint32_t exception() const { return m_exception; }
    bool isHalted() const { return m_isHalted; }
    bool doInterruptsWait() const { return m_interruptsWait; }
    int breakpointsInUse() const;
    std::map<std::uint32_t, int> executed; // how often, by address

    ProbeStatus connect() override { return isBroken ? ProbeStatus::LinkLost : ProbeStatus::Ok; }
    void disconnect() override {}
    bool isConnected() const override { return !isBroken; }
    ProbeStatus readMem32(std::uint32_t address, std::span<std::uint32_t> words) override;
    ProbeStatus writeMem8(std::uint32_t, std::uint8_t) override { return ProbeStatus::BusFault; }
    ProbeStatus writeMem16(std::uint32_t, std::uint16_t) override { return ProbeStatus::BusFault; }
    ProbeStatus writeMem32(std::uint32_t address, std::uint32_t value) override;

private:
    void enterException(std::uint32_t number, std::uint32_t handlerAddress);
    void jump(std::uint32_t address); // also returns from an interrupt
    void execute();
    void run();
    void push(std::uint32_t value);
    std::uint32_t pop();

    std::map<std::uint32_t, std::uint16_t> m_code;
    std::map<std::uint32_t, std::uint32_t> m_memory;
    std::array<std::uint32_t, 16> m_registers{};
    std::uint32_t m_exception = 0;
    bool m_isZero = false;
    bool m_isHalted = true;
    bool m_interruptsWait = false;
    bool m_areBreakpointsOn = false;
    std::array<std::uint32_t, 6> m_comparators{};
    std::uint32_t m_registerData = 0;
    std::uint32_t m_demcr = 0;
};

#endif // COLDHEX_TESTS_FAKECPU_H
