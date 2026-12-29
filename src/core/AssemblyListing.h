#ifndef COLDHEX_CORE_ASSEMBLYLISTING_H
#define COLDHEX_CORE_ASSEMBLYLISTING_H

#include "core/Disassembler.h"
#include "core/ElfSymbols.h"

#include <memory>
#include <vector>

// The machine code of a program with its functions and source lines. Only the
// places are found at once, texts are made when they are needed.
class AssemblyListing
{
public:
    struct Row
    {
        enum class Kind : std::uint8_t {
            Function, // its name
            Line,     // the source line of the instructions that follow
            Instruction,
            Data, // constants between the functions
        };
        std::uint32_t address = 0;
        std::uint32_t size = 0; // 0 for Function and Line
        Kind kind = Kind::Instruction;
    };

    explicit AssemblyListing(std::shared_ptr<const ElfSymbols> symbols);

    const std::vector<Row> &rows() const { return m_rows; }
    // The instruction or data that contains the address; -1 for none.
    int rowOf(std::uint32_t address) const;

    struct Text
    {
        std::string mnemonic{};
        std::string operands{};
        std::string comment{}; // what an address or a constant stands for
    };
    Text textOf(int row) const; // of an instruction or data

    const ElfSymbols &symbols() const { return *m_symbols; }

private:
    void addRegion(const MemoryRegion &region);
    std::vector<std::uint8_t> contentOf(std::uint32_t address, std::uint32_t size) const;
    // A function or variable, empty if it is not known.
    std::string nameOf(std::uint32_t address) const;

    std::shared_ptr<const ElfSymbols> m_symbols;
    Disassembler m_disassembler;
    std::vector<Row> m_rows; // by address
};

#endif // COLDHEX_CORE_ASSEMBLYLISTING_H
