#ifndef COLDHEX_CORE_CORTEXMREGISTERS_H
#define COLDHEX_CORE_CORTEXMREGISTERS_H

#include <cstdint>

// Debug registers defined by the ARMv7-M architecture. The addresses are the
// same on every Cortex-M3/M4/M7, whoever makes the chip.
namespace cortexm {

// Tells which core the target has.
namespace cpuid {
inline constexpr std::uint32_t Address = 0xE000ED00;
inline constexpr std::uint32_t CortexM4 = 0x410FC241;

constexpr std::uint32_t partNumber(std::uint32_t value)
{
    return (value >> 4) & 0xFFF;
}
} // namespace cpuid

// Debug Halting Control and Status Register.
namespace dhcsr {
inline constexpr std::uint32_t Address = 0xE000EDF0;

// A write is ignored unless its upper half-word holds this key.
inline constexpr std::uint32_t Key = 0xA05F0000;
inline constexpr std::uint32_t KeyMask = 0xFFFF0000;

inline constexpr std::uint32_t CDebugEn = 1u << 0;
inline constexpr std::uint32_t CHalt = 1u << 1;
inline constexpr std::uint32_t CStep = 1u << 2;
inline constexpr std::uint32_t CMaskInts = 1u << 3;

inline constexpr std::uint32_t SRegRdy = 1u << 16;
inline constexpr std::uint32_t SHalt = 1u << 17;
// The core was reset since the last read of this register.
inline constexpr std::uint32_t SResetSt = 1u << 25;
} // namespace dhcsr

// Debug Core Register Selector and Data Register: access to the registers of a
// halted processor.
namespace dcrsr {
inline constexpr std::uint32_t Address = 0xE000EDF4;
inline constexpr std::uint32_t DataAddress = 0xE000EDF8;

inline constexpr std::uint32_t StackPointer = 13; // the one in use
inline constexpr std::uint32_t LinkRegister = 14;
// Where the program goes on.
inline constexpr std::uint32_t ProgramCounter = 15;
inline constexpr std::uint32_t ProgramStatus = 16;
inline constexpr std::uint32_t MainStackPointer = 17;
inline constexpr std::uint32_t ProcessStackPointer = 18;
// Four small registers: CONTROL, FAULTMASK, BASEPRI and PRIMASK, from the top.
inline constexpr std::uint32_t Special = 20;
inline constexpr std::uint32_t FloatStatus = 33;
inline constexpr std::uint32_t FirstFloat = 64; // S0
} // namespace dcrsr

// Media and VFP Feature Register 0: zero without a floating point unit.
namespace mvfr0 {
inline constexpr std::uint32_t Address = 0xE000EF40;
} // namespace mvfr0

// Debug Exception and Monitor Control Register.
namespace demcr {
inline constexpr std::uint32_t Address = 0xE000EDFC;

// Halts before the first instruction after a reset.
inline constexpr std::uint32_t VcCoreReset = 1u << 0;
} // namespace demcr

// Application Interrupt and Reset Control Register.
namespace aircr {
inline constexpr std::uint32_t Address = 0xE000ED0C;

inline constexpr std::uint32_t Key = 0x05FA0000;
inline constexpr std::uint32_t KeyMask = 0xFFFF0000;
// Resets the processor and the peripherals, but not the debug registers.
inline constexpr std::uint32_t SysResetReq = 1u << 2;
} // namespace aircr

// Flash Patch and Breakpoint unit.
namespace fpb {
inline constexpr std::uint32_t CtrlAddress = 0xE0002000;
inline constexpr std::uint32_t Comp0Address = 0xE0002008;

inline constexpr std::uint32_t CtrlEnable = 1u << 0;
// Must be set in a write to FP_CTRL, otherwise the write is ignored.
inline constexpr std::uint32_t CtrlKey = 1u << 1;

inline constexpr std::uint32_t CompEnable = 1u << 0;

constexpr std::uint32_t compAddress(std::uint32_t index)
{
    return Comp0Address + index * 4;
}

// How many breakpoints there are, from FP_CTRL.
constexpr std::uint32_t breakpointCount(std::uint32_t ctrl)
{
    return ((ctrl >> 8) & 0x70) | ((ctrl >> 4) & 0xF);
}

// Cortex-M0, M3 and M4 have the first version, which only reaches the Flash.
constexpr bool isSecondVersion(std::uint32_t ctrl)
{
    return (ctrl >> 28) != 0;
}
inline constexpr std::uint32_t FirstVersionEnd = 0x20000000;

// The value of FP_COMPn for a breakpoint at this instruction.
constexpr std::uint32_t compValue(std::uint32_t address, bool secondVersion)
{
    if (secondVersion) {
        return (address & ~1u) | CompEnable;
    }
    // The upper two bits tell which half of the word.
    return (address & 0x1FFFFFFC) | (address & 2 ? 0x80000000 : 0x40000000) | CompEnable;
}
} // namespace fpb

} // namespace cortexm

#endif // COLDHEX_CORE_CORTEXMREGISTERS_H
