#include "core/AssemblyListing.h"

#include <algorithm>
#include <cstdio>

namespace {

// Larger blocks of constants, such as a picture, are one row.
constexpr std::uint32_t MaxShownData = 64;
constexpr int MaxInstructionsAfterIt = 4;

std::uint32_t sizeOfInstruction(std::uint32_t first)
{
    return (first >> 11) >= 0x1D ? 4 : 2;
}

bool isIt(std::uint32_t first)
{
    return (first & 0xFF00) == 0xBF00 && (first & 0xF) != 0;
}

// How many instructions depend on it; the lowest bit that is set tells.
int countAfterIt(std::uint32_t first)
{
    int count = MaxInstructionsAfterIt;
    for (std::uint32_t mask = first & 0xF; !(mask & 1); mask >>= 1) {
        --count;
    }
    return count;
}

std::string hex(std::uint32_t value, int digits)
{
    char text[16];
    std::snprintf(text, sizeof text, "0x%0*X", digits, static_cast<unsigned>(value));
    return text;
}

} // namespace

AssemblyListing::AssemblyListing(std::shared_ptr<const ElfSymbols> symbols)
    : m_symbols(std::move(symbols))
{
    std::vector<const MemoryRegion *> regions;
    for (const MemoryRegion &region : m_symbols->memoryRegions()) {
        if (region.isExecutable && !region.data.empty()) {
            regions.push_back(&region);
        }
    }
    std::sort(regions.begin(), regions.end(), [](const MemoryRegion *a, const MemoryRegion *b) {
        return a->range.address < b->range.address;
    });
    for (const MemoryRegion *region : regions) {
        addRegion(*region);
    }
}

void AssemblyListing::addRegion(const MemoryRegion &region)
{
    using Kind = CodeSymbol::Kind;
    const std::vector<CodeSymbol> &marks = m_symbols->codeSymbols();
    auto mark = std::lower_bound(
        marks.begin(), marks.end(), region.range.address,
        [](const CodeSymbol &symbol, std::uint32_t address) { return symbol.address < address; });
    const std::uint32_t end = region.range.address + static_cast<std::uint32_t>(region.data.size());
    const auto halfAt = [&](std::uint32_t address) -> std::uint32_t {
        const std::uint32_t offset = address - region.range.address;
        return region.data[offset]
            | (offset + 1 < region.data.size() ? std::uint32_t{region.data[offset + 1]} << 8 : 0);
    };

    bool isData = false;
    std::optional<SourceLocation> line;
    for (std::uint32_t address = region.range.address; address < end;) {
        bool isFunction = false;
        for (; mark != marks.end() && mark->address <= address; ++mark) {
            if (mark->kind == Kind::Function) {
                isFunction = true;
            } else {
                isData = mark->kind == Kind::Data;
            }
        }
        // A change between code and data comes before the end of the piece.
        const auto change = std::find_if(mark, marks.end(), [](const CodeSymbol &symbol) {
            return symbol.kind != Kind::Function;
        });
        const std::uint32_t pieceEnd
            = change != marks.end() ? std::min(change->address, end) : end;
        if (isFunction && !isData) {
            m_rows.push_back({.address = address, .kind = Row::Kind::Function});
            line.reset();
        }
        if (isData) {
            std::uint32_t size = pieceEnd - address;
            if (size <= MaxShownData) {
                size = address % 4 == 0 && size >= 4 ? 4 : address % 2 == 0 && size >= 2 ? 2 : 1;
            }
            m_rows.push_back({.address = address, .size = size, .kind = Row::Kind::Data});
            address += size;
            continue;
        }
        const std::optional<SourceLocation> location = m_symbols->locationOf(address);
        if (location && location != line) {
            m_rows.push_back({.address = address, .kind = Row::Kind::Line});
        }
        line = location;
        const std::uint32_t size
            = std::min(sizeOfInstruction(halfAt(address)), std::max(pieceEnd - address, 1u));
        m_rows.push_back({.address = address, .size = size});
        address += size;
    }
}

int AssemblyListing::rowOf(std::uint32_t address) const
{
    const auto next = std::upper_bound(
        m_rows.begin(), m_rows.end(), address,
        [](std::uint32_t key, const Row &row) { return key < row.address; });
    if (next == m_rows.begin()) {
        return -1;
    }
    // The last one with this address is what has a size.
    const auto row = std::prev(next);
    return address - row->address < row->size ? static_cast<int>(row - m_rows.begin()) : -1;
}

std::vector<std::uint8_t> AssemblyListing::contentOf(std::uint32_t address,
                                                     std::uint32_t size) const
{
    for (const MemoryRegion &region : m_symbols->memoryRegions()) {
        const std::uint32_t offset = address - region.range.address;
        if (address >= region.range.address
            && std::uint64_t{offset} + size <= region.data.size()) {
            const auto begin = region.data.begin() + offset;
            return {begin, begin + size};
        }
    }
    return {};
}

std::string AssemblyListing::nameOf(std::uint32_t address) const
{
    if (const CodeSymbol *function = m_symbols->functionAt(address);
        function && function->address == (address & ~1u)) {
        return function->name;
    }
    if (const Variable *variable = m_symbols->variableAt(address)) {
        const std::uint32_t offset = address - variable->node.address;
        return variable->node.name + (offset > 0 ? " + " + std::to_string(offset) : "");
    }
    return {};
}

AssemblyListing::Text AssemblyListing::textOf(int row) const
{
    const Row &wanted = m_rows.at(static_cast<std::size_t>(row));
    const auto numberOf = [](const std::vector<std::uint8_t> &bytes) {
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < bytes.size() && i < 4; ++i) {
            value |= std::uint32_t{bytes[i]} << (8 * i);
        }
        return value;
    };
    if (wanted.kind == Row::Kind::Data) {
        if (wanted.size > 4) {
            return {.mnemonic = "data", .operands = std::to_string(wanted.size) + " bytes"};
        }
        const std::uint32_t value = numberOf(contentOf(wanted.address, wanted.size));
        return {.mnemonic = wanted.size == 4 ? ".word" : wanted.size == 2 ? ".short" : ".byte",
                .operands = hex(value, static_cast<int>(2 * wanted.size)),
                .comment = wanted.size == 4 ? nameOf(value) : std::string()};
    }
    if (wanted.kind != Row::Kind::Instruction) {
        return {};
    }

    // An IT instruction shortly before it makes it conditional.
    int start = row;
    std::size_t index = 0;
    int distance = 0;
    for (int i = row - 1; i >= 0 && distance < MaxInstructionsAfterIt; --i) {
        const Row &before = m_rows[static_cast<std::size_t>(i)];
        if (before.kind == Row::Kind::Data) {
            break;
        }
        if (before.kind != Row::Kind::Instruction) {
            continue;
        }
        ++distance;
        const std::uint32_t first = m_symbols->contentAt(before.address).value_or(0);
        if (before.size == 2 && isIt(first)) {
            if (countAfterIt(first) >= distance) {
                start = i;
                index = static_cast<std::size_t>(distance);
            }
            break;
        }
    }
    const std::uint32_t begin = m_rows[static_cast<std::size_t>(start)].address;
    const std::vector<std::uint8_t> code
        = contentOf(begin, wanted.address + wanted.size - begin);
    const std::optional<Instruction> instruction = m_disassembler.decode(code, begin, index);
    if (!instruction) {
        return {.mnemonic = "?", .operands = hex(numberOf(contentOf(wanted.address, wanted.size)),
                                                static_cast<int>(2 * wanted.size))};
    }
    Text text{.mnemonic = instruction->mnemonic, .operands = instruction->operands};
    if (instruction->target) {
        text.comment = nameOf(*instruction->target);
    } else if (instruction->literal) {
        if (const std::vector<std::uint8_t> bytes = contentOf(*instruction->literal, 4);
            !bytes.empty()) {
            const std::uint32_t value = numberOf(bytes);
            const std::string name = nameOf(value);
            text.comment = name.empty() ? hex(value, 8) : name;
        }
    }
    return text;
}
