#ifndef COLDHEX_CORE_DISASSEMBLER_H
#define COLDHEX_CORE_DISASSEMBLER_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>

struct Instruction
{
    std::string mnemonic{};
    std::string operands{};
    std::optional<std::uint32_t> target{};  // of a jump or a call
    std::optional<std::uint32_t> literal{}; // the address of a constant that is loaded
};

// Turns the machine code of a Cortex-M into text.
class Disassembler
{
public:
    Disassembler();
    ~Disassembler();
    Disassembler(const Disassembler &) = delete;
    Disassembler &operator=(const Disassembler &) = delete;

    // The instruction number `index` of this code, which starts at `address`. The
    // ones before are needed because an IT instruction changes those after it.
    std::optional<Instruction> decode(std::span<const std::uint8_t> code, std::uint32_t address,
                                      std::size_t index = 0) const;

private:
    std::size_t m_handle = 0;
};

#endif // COLDHEX_CORE_DISASSEMBLER_H
