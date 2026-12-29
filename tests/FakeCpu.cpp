#include "FakeCpu.h"

#include "core/CortexMRegisters.h"

#include <algorithm>
#include <bit>

using namespace cortexm;

namespace {

constexpr std::uint32_t InterruptNumber = 44;
constexpr std::uint32_t SupervisorNumber = 11;
constexpr std::uint32_t ReturnToThread = 0xFFFFFFF9;

std::int32_t signExtended(std::uint32_t value, int bits)
{
    return static_cast<std::int32_t>(value << (32 - bits)) >> (32 - bits);
}

} // namespace

void FakeCpu::setCode(std::uint32_t address, const std::vector<std::uint16_t> &code)
{
    for (const std::uint16_t half : code) {
        m_code[address] = half;
        address += 2;
    }
}

void FakeCpu::place(std::uint32_t address)
{
    m_registers[13] = StackTop;
    m_registers[14] = 0xFFFFFFFF;
    m_registers[15] = address;
    m_exception = 0;
    m_isHalted = true;
    executed.clear();
}

int FakeCpu::breakpointsInUse() const
{
    return static_cast<int>(std::count_if(m_comparators.begin(), m_comparators.end(),
                                          [](std::uint32_t value) { return value & 1; }));
}

void FakeCpu::push(std::uint32_t value)
{
    m_registers[13] -= 4;
    m_memory[m_registers[13]] = value;
}

std::uint32_t FakeCpu::pop()
{
    const std::uint32_t value = m_memory[m_registers[13]];
    m_registers[13] += 4;
    return value;
}

void FakeCpu::enterException(std::uint32_t number, std::uint32_t handlerAddress)
{
    push(m_isZero);
    push(m_registers[15]);
    push(m_registers[14]);
    for (int i = 0; i < 4; ++i) {
        push(0);
    }
    push(m_registers[0]);
    m_registers[14] = ReturnToThread;
    m_registers[15] = handlerAddress;
    m_exception = number;
}

void FakeCpu::jump(std::uint32_t address)
{
    if (address != ReturnToThread) {
        m_registers[15] = address & ~1u;
        return;
    }
    m_registers[0] = pop();
    for (int i = 0; i < 4; ++i) {
        pop();
    }
    m_registers[14] = pop();
    m_registers[15] = pop();
    m_isZero = pop() != 0;
    m_exception = 0;
}

void FakeCpu::execute()
{
    std::uint32_t &pc = m_registers[15];
    if (pendingInterrupts > 0 && !m_interruptsWait && m_exception == 0) {
        --pendingInterrupts;
        enterException(InterruptNumber, handler);
        return;
    }
    const std::uint32_t at = pc;
    ++executed[at];
    const std::uint32_t first = m_code[at];
    const std::uint32_t second = m_code[at + 2];
    pc += (first >> 11) >= 0x1D ? 4 : 2;
    if (first == CheckReady) {
        m_isZero = isReady;
    } else if (first == SetReady) {
        isReady = true;
    } else if (first == CallSupervisor) {
        enterException(SupervisorNumber, handler);
    } else if ((first & 0xFF00) == 0x3800) { // SUBS R0, #n
        m_registers[0] -= first & 0xFF;
        m_isZero = m_registers[0] == 0;
    } else if ((first & 0xFE00) == 0xD000) { // BEQ, BNE
        if (m_isZero == ((first & 0x100) == 0)) {
            pc = at + 4 + 2 * signExtended(first & 0xFF, 8);
        }
    } else if ((first & 0xF800) == 0xE000) { // B
        pc = at + 4 + 2 * signExtended(first & 0x7FF, 11);
    } else if (first == 0x4770) { // BX LR
        jump(m_registers[14]);
    } else if (first == 0xB500) { // PUSH {LR}
        push(m_registers[14]);
    } else if (first == 0xBD00) { // POP {PC}
        jump(pop());
    } else if ((first & 0xF800) == 0xF000) { // BL, B.W, both forwards and near
        if (second & 0x4000) {
            m_registers[14] = pc | 1;
        }
        const std::uint32_t offset = ((first & 0x3FF) << 12) | ((second & 0x7FF) << 1);
        pc = at + 4 + signExtended(offset, 22);
    }
}

void FakeCpu::run()
{
    const auto isAtBreakpoint = [this] {
        return m_areBreakpointsOn
            && std::any_of(m_comparators.begin(), m_comparators.end(), [this](std::uint32_t value) {
                   return (value & 1)
                       && ((value & 0x1FFFFFFC) | (value & 0x80000000 ? 2 : 0)) == pc();
               });
    };
    for (int i = 0; i < 50 && !m_isHalted; ++i) {
        const bool isInterruptNext = pendingInterrupts > 0 && !m_interruptsWait && m_exception == 0;
        if (!isInterruptNext && isAtBreakpoint()) {
            m_isHalted = true;
        } else {
            execute();
        }
    }
}

ProbeStatus FakeCpu::readMem32(std::uint32_t address, std::span<std::uint32_t> words)
{
    if (isBroken) {
        return ProbeStatus::LinkLost;
    }
    run();
    for (std::uint32_t &word : words) {
        if (address == dhcsr::Address) {
            word = dhcsr::SRegRdy | dhcsr::CDebugEn | (m_isHalted ? dhcsr::SHalt : 0);
        } else if (address == dcrsr::DataAddress) {
            word = m_registerData;
        } else if (address == mvfr0::Address) {
            word = hasFloats ? 0x10110021 : 0;
        } else if (address == demcr::Address) {
            word = m_demcr;
        } else if (address == fpb::CtrlAddress) {
            word = static_cast<std::uint32_t>(breakpointCount) << 4 | m_areBreakpointsOn;
        } else if (address >= fpb::Comp0Address && address < fpb::compAddress(6)) {
            word = m_comparators[(address - fpb::Comp0Address) / 4];
        } else if (address < 0x100) {
            word = handler | 1; // the vector table can be read here, too
        } else if (address >= 0x20000000 && address < StackTop) {
            word = m_memory[address];
        } else {
            return ProbeStatus::BusFault;
        }
        address += 4;
    }
    return ProbeStatus::Ok;
}

ProbeStatus FakeCpu::writeMem32(std::uint32_t address, std::uint32_t value)
{
    if (isBroken) {
        return ProbeStatus::LinkLost;
    }
    if (address == dhcsr::Address) {
        if (m_isHalted) {
            m_interruptsWait = (value & dhcsr::CMaskInts) != 0;
        }
        if (value & dhcsr::CHalt) {
            m_isHalted = true;
        } else if (value & dhcsr::CStep) {
            execute();
        } else {
            m_isHalted = false;
        }
    } else if (address == dcrsr::Address) {
        m_registerData = value < 16 ? m_registers[value]
            : value == dcrsr::ProgramStatus    ? m_exception
            : value == dcrsr::MainStackPointer ? m_registers[13]
            : value >= dcrsr::FirstFloat
            ? std::bit_cast<std::uint32_t>(static_cast<float>(value - dcrsr::FirstFloat))
            : 0;
    } else if (address == demcr::Address) {
        m_demcr = value;
    } else if (address == fpb::CtrlAddress) {
        m_areBreakpointsOn = (value & fpb::CtrlEnable) != 0;
    } else if (address >= fpb::Comp0Address && address < fpb::compAddress(6)) {
        m_comparators[(address - fpb::Comp0Address) / 4] = value;
    } else {
        return ProbeStatus::BusFault;
    }
    return ProbeStatus::Ok;
}
