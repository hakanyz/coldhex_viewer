#include "core/Disassembler.h"

#include <capstone/capstone.h>

#include <algorithm>
#include <cctype>
#include <string_view>

namespace {

// Capstone uses old names for some registers.
std::string withNumbers(std::string_view operands)
{
    std::string result;
    for (std::size_t i = 0; i < operands.size();) {
        std::size_t end = i;
        while (end < operands.size() && std::isalnum(static_cast<unsigned char>(operands[end]))) {
            ++end;
        }
        const std::string_view word = operands.substr(i, end - i);
        result += word == "sb" ? "r9"
            : word == "sl"     ? "r10"
            : word == "fp"     ? "r11"
            : word == "ip"     ? "r12"
                               : word;
        if (end < operands.size()) {
            result += operands[end++];
        }
        i = end;
    }
    return result;
}

} // namespace

Disassembler::Disassembler()
{
    if (cs_open(CS_ARCH_ARM, static_cast<cs_mode>(CS_MODE_THUMB | CS_MODE_MCLASS), &m_handle)
        != CS_ERR_OK) {
        m_handle = 0;
        return;
    }
    cs_option(m_handle, CS_OPT_DETAIL, CS_OPT_ON);
}

Disassembler::~Disassembler()
{
    if (m_handle != 0) {
        cs_close(&m_handle);
    }
}

std::optional<Instruction> Disassembler::decode(std::span<const std::uint8_t> code,
                                                std::uint32_t address, std::size_t index) const
{
    if (m_handle == 0) {
        return std::nullopt;
    }
    cs_insn *found = nullptr;
    const std::size_t count
        = cs_disasm(m_handle, code.data(), code.size(), address, index + 1, &found);
    std::optional<Instruction> result;
    if (count == index + 1) {
        const cs_insn &instruction = found[index];
        result = Instruction{.mnemonic = instruction.mnemonic, .operands = withNumbers(instruction.op_str)};
        const auto hasGroup = [&](std::uint8_t group) {
            const auto *end = instruction.detail->groups + instruction.detail->groups_count;
            return std::find<const std::uint8_t *>(instruction.detail->groups, end, group) != end;
        };
        const cs_arm &arm = instruction.detail->arm;
        const bool jumps = hasGroup(CS_GRP_JUMP) || hasGroup(CS_GRP_CALL)
            || hasGroup(CS_GRP_BRANCH_RELATIVE);
        for (std::uint8_t i = 0; i < arm.op_count; ++i) {
            const cs_arm_op &operand = arm.operands[i];
            if (jumps && operand.type == ARM_OP_IMM) {
                result->target = static_cast<std::uint32_t>(operand.imm);
            } else if (operand.type == ARM_OP_MEM && operand.mem.base == ARM_REG_PC
                       && operand.mem.index == ARM_REG_INVALID) {
                // Relative to the next word after the instruction.
                const std::int32_t offset
                    = operand.subtracted ? -operand.mem.disp : operand.mem.disp;
                result->literal
                    = ((static_cast<std::uint32_t>(instruction.address) + 4) & ~3u) + offset;
            }
        }
    }
    if (count > 0) {
        cs_free(found, count);
    }
    return result;
}
