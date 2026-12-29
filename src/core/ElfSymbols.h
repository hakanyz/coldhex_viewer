#ifndef COLDHEX_CORE_ELFSYMBOLS_H
#define COLDHEX_CORE_ELFSYMBOLS_H

#include "core/Memory.h"
#include "core/Registers.h"
#include "core/Types.h"

#include <optional>
#include <string_view>

// One row of the line table. Line 0 means "no source line from here on".
struct LineRow
{
    std::uint32_t address = 0;
    SourceLocation location{};
    bool isStatement = false; // a recommended breakpoint position
};

// From this address on: how the caller of a function is found.
struct FrameRow
{
    std::uint32_t address = 0;
    bool isKnown = false;         // otherwise nothing is known from here on
    bool startsFunction = false;
    std::uint32_t baseRegister = 0; // plus `baseOffset` is the stack pointer of the caller
    std::int32_t baseOffset = 0;
    // Where the return address is, from there. Empty if it is still in LR.
    std::optional<std::int32_t> returnOffset{};
};

// Everything read from one .elf file. It never changes after it was created, so
// threads can share it. When the file is rebuilt, parse it again and replace
// the whole object.
class ElfSymbols
{
public:
    // `types` must hold the "void" type at index 0. `rows` must keep the order
    // of the line table for rows that share an address.
    ElfSymbols(std::vector<TypeInfo> types, std::vector<Variable> variables,
               std::vector<std::string> sourceFiles, std::vector<LineRow> rows,
               std::vector<MemoryRegion> regions, std::vector<Function> functions = {},
               std::vector<FrameRow> frames = {}, std::vector<CodeSymbol> codeSymbols = {});

    // The same program with the registers of its chip, as "PERIPHERAL.REGISTER".
    ElfSymbols withRegisters(const std::vector<Peripheral> &peripherals) const;
    // The first register if this is the name of a peripheral, otherwise nullptr.
    const VariableNode *firstRegisterOf(std::string_view peripheral) const;
    // All registers with their full names, sorted.
    const std::vector<VariableNode> &registers() const { return m_registers; }

    // Sorted by name.
    const std::vector<Variable> &variables() const { return m_variables; }
    // The first variable with this name, or nullptr.
    const Variable *findVariable(std::string_view name) const;

    // Follows a path such as "ns::object.member[2]". Members of anonymous
    // structs and of base classes are found without naming these. Also finds
    // "PERIPHERAL.REGISTER.FIELD", where capital letters do not matter; a
    // variable with the same name goes first.
    std::optional<VariableNode> findPath(std::string_view path) const;

    const TypeInfo &type(TypeId id) const { return m_types.at(id); }

    std::uint32_t childCount(const VariableNode &node) const;
    // `index` must be smaller than childCount().
    VariableNode child(const VariableNode &node, std::uint32_t index) const;

    // The memory the program occupies: code, constants and variables.
    const std::vector<MemoryRegion> &memoryRegions() const { return m_regions; }

    // Files that produced code, with forward slashes.
    const std::vector<std::string> &sourceFiles() const { return m_sourceFiles; }

    // The functions in these files, sorted by file and line.
    const std::vector<Function> &functions() const { return m_functions; }

    // The source line an instruction belongs to.
    std::optional<SourceLocation> locationOf(std::uint32_t address) const;

    // Whether the code of a line starts here. The compiler can mix the
    // instructions of several lines.
    bool isLineStart(std::uint32_t address) const;

    // nullptr if nothing is known, as for many libraries.
    const FrameRow *frameOf(std::uint32_t address) const;
    // Only for functions with such information.
    bool isFunctionStart(std::uint32_t address) const;

    // Sorted by address.
    const std::vector<CodeSymbol> &codeSymbols() const { return m_codeSymbols; }
    // The function that contains the address, or nullptr.
    const CodeSymbol *functionAt(std::uint32_t address) const;
    // The variable that contains the address, or nullptr.
    const Variable *variableAt(std::uint32_t address) const;
    // The 16-bit word there, if the program has content at this address.
    std::optional<std::uint32_t> contentAt(std::uint32_t address) const;

    // All places for breakpoints, sorted by file, line and address.
    const std::vector<LineMapping> &breakpointPlaces() const { return m_breakpoints; }

    // Where to put a breakpoint for a line. If the line has no code, the next
    // line of the file that has code is used; the result tells which one. If a
    // line has code in several places, the lowest address is returned.
    std::optional<LineMapping> breakpointFor(SourceLocation location) const;

private:
    std::optional<VariableNode> findRegister(std::string_view path) const;
    std::optional<VariableNode> findMember(const VariableNode &node, std::string_view name) const;

    std::vector<TypeInfo> m_types;
    std::vector<Variable> m_variables;
    std::vector<VariableNode> m_registers; // full names, sorted
    std::vector<std::string> m_sourceFiles;
    std::vector<LineRow> m_rows;             // by address
    std::vector<LineMapping> m_breakpoints;  // by file, line, address
    std::vector<MemoryRegion> m_regions;
    std::vector<Function> m_functions;
    std::vector<FrameRow> m_frames; // by address
    std::vector<CodeSymbol> m_codeSymbols;
    std::vector<std::size_t> m_variablesByAddress;
};

#endif // COLDHEX_CORE_ELFSYMBOLS_H
