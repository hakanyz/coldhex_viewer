#include "core/ElfSymbols.h"

#include <algorithm>
#include <charconv>
#include <numeric>
#include <tuple>

namespace {

auto breakpointKey(const LineMapping &mapping)
{
    return std::make_tuple(mapping.location.file, mapping.location.line, mapping.address);
}

bool isSameName(std::string_view a, std::string_view b)
{
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [&](char x, char y) { return lower(x) == lower(y); });
}

} // namespace

ElfSymbols::ElfSymbols(std::vector<TypeInfo> types, std::vector<Variable> variables,
                       std::vector<std::string> sourceFiles, std::vector<LineRow> rows,
                       std::vector<MemoryRegion> regions, std::vector<Function> functions,
                       std::vector<FrameRow> frames, std::vector<CodeSymbol> codeSymbols)
    : m_types(std::move(types))
    , m_variables(std::move(variables))
    , m_sourceFiles(std::move(sourceFiles))
    , m_rows(std::move(rows))
    , m_regions(std::move(regions))
    , m_functions(std::move(functions))
    , m_frames(std::move(frames))
    , m_codeSymbols(std::move(codeSymbols))
{
    std::stable_sort(m_codeSymbols.begin(), m_codeSymbols.end(),
                     [](const CodeSymbol &a, const CodeSymbol &b) { return a.address < b.address; });

    // The end of a function goes before the start of the next one, see below.
    std::stable_sort(m_frames.begin(), m_frames.end(), [](const FrameRow &a, const FrameRow &b) {
        return std::make_tuple(a.address, a.isKnown) < std::make_tuple(b.address, b.isKnown);
    });

    std::stable_sort(m_variables.begin(), m_variables.end(),
                     [](const Variable &a, const Variable &b) { return a.node.name < b.node.name; });

    m_variablesByAddress.resize(m_variables.size());
    std::iota(m_variablesByAddress.begin(), m_variablesByAddress.end(), std::size_t{0});
    std::stable_sort(m_variablesByAddress.begin(), m_variablesByAddress.end(),
                     [this](std::size_t a, std::size_t b) {
                         return m_variables[a].node.address < m_variables[b].node.address;
                     });

    const auto functionKey = [](const Function &function) {
        return std::tie(function.location.file, function.location.line, function.name);
    };
    std::sort(m_functions.begin(), m_functions.end(),
              [&](const Function &a, const Function &b) { return functionKey(a) < functionKey(b); });
    // A function in a header is there once for each file that includes it.
    m_functions.erase(std::unique(m_functions.begin(), m_functions.end(),
                                  [&](const Function &a, const Function &b) {
                                      return functionKey(a) == functionKey(b);
                                  }),
                      m_functions.end());

    // The end of one function can share its address with the start of the next.
    // The end goes first, so that a lookup finds the start.
    std::stable_sort(m_rows.begin(), m_rows.end(), [](const LineRow &a, const LineRow &b) {
        return std::make_tuple(a.address, a.location.line != 0)
            < std::make_tuple(b.address, b.location.line != 0);
    });

    for (const LineRow &row : m_rows) {
        if (row.isStatement && row.location.line != 0) {
            m_breakpoints.push_back({row.location, row.address});
        }
    }
    std::sort(m_breakpoints.begin(), m_breakpoints.end(),
              [](const LineMapping &a, const LineMapping &b) {
                  return breakpointKey(a) < breakpointKey(b);
              });
}

const Variable *ElfSymbols::findVariable(std::string_view name) const
{
    const auto it = std::lower_bound(
        m_variables.begin(), m_variables.end(), name,
        [](const Variable &variable, std::string_view key) { return variable.node.name < key; });
    return it != m_variables.end() && it->node.name == name ? &*it : nullptr;
}

std::optional<VariableNode> ElfSymbols::findPath(std::string_view path) const
{
    std::size_t end = std::min(path.find_first_of(".["), path.size());
    const Variable *variable = findVariable(path.substr(0, end));
    if (!variable) {
        return findRegister(path);
    }
    std::optional<VariableNode> node = variable->node;
    while (node && end < path.size()) {
        const bool isIndex = path[end] == '[';
        path.remove_prefix(end + 1);
        end = std::min(path.find_first_of(isIndex ? "]" : ".["), path.size());
        const std::string_view part = path.substr(0, end);
        if (!isIndex) {
            node = findMember(*node, part);
            continue;
        }
        std::uint32_t index = 0;
        const auto [last, error] = std::from_chars(part.data(), part.data() + part.size(), index);
        if (end == path.size() || error != std::errc() || last != part.data() + part.size()
            || type(node->type).kind != TypeKind::Array || index >= childCount(*node)) {
            return std::nullopt;
        }
        node = child(*node, index);
        ++end; // the closing bracket
    }
    return node;
}

ElfSymbols ElfSymbols::withRegisters(const std::vector<Peripheral> &peripherals) const
{
    ElfSymbols result = *this;
    const auto addType = [&result](TypeInfo type) {
        result.m_types.push_back(std::move(type));
        return static_cast<TypeId>(result.m_types.size() - 1);
    };
    // Most fields are plain numbers, so these types are shared.
    std::vector<TypeId> numbers(9, 0);
    for (const std::uint32_t size : {1, 2, 4, 8}) {
        numbers[size] = addType(
            {.kind = TypeKind::UnsignedInt, .name = "bits", .size = size});
    }

    result.m_registers.clear();
    for (const Peripheral &peripheral : peripherals) {
        for (const Register &reg : peripheral.registers) {
            TypeInfo type{.kind = TypeKind::UnsignedInt,
                          .name = "register",
                          .size = reg.size,
                          .isRegister = true,
                          .isWriteOnly = reg.isWriteOnly,
                          .hasReadEffect = reg.hasReadEffect};
            for (const RegisterField &field : reg.fields) {
                TypeId fieldType = numbers.at(reg.size);
                if (!field.values.empty()) {
                    fieldType = addType({.kind = TypeKind::Enum,
                                         .name = "bits",
                                         .size = reg.size,
                                         .enumerators = field.values});
                }
                type.members.push_back(
                    {.name = field.name,
                     .type = fieldType,
                     .offset = field.firstBit / 8,
                     .bitOffset = static_cast<std::uint8_t>(field.firstBit % 8),
                     .bitSize = static_cast<std::uint8_t>(field.bitCount)});
            }
            const TypeId id = addType(std::move(type));
            result.m_registers.push_back({.name = peripheral.name + '.' + reg.name,
                                          .address = reg.address,
                                          .type = id,
                                          .registerAddress = reg.address,
                                          .registerSize = reg.size,
                                          .registerType = id});
        }
    }
    std::stable_sort(result.m_registers.begin(), result.m_registers.end(),
                     [](const VariableNode &a, const VariableNode &b) { return a.name < b.name; });
    return result;
}

std::optional<VariableNode> ElfSymbols::findRegister(std::string_view path) const
{
    const auto named = [this](std::string_view name) -> const VariableNode * {
        const auto it = std::lower_bound(
            m_registers.begin(), m_registers.end(), name,
            [](const VariableNode &node, std::string_view key) { return node.name < key; });
        if (it != m_registers.end() && it->name == name) {
            return &*it;
        }
        const auto similar
            = std::find_if(m_registers.begin(), m_registers.end(),
                           [&](const VariableNode &node) { return isSameName(node.name, name); });
        return similar != m_registers.end() ? &*similar : nullptr;
    };
    if (const VariableNode *node = named(path)) {
        return *node;
    }
    const std::size_t dot = path.rfind('.');
    const VariableNode *node
        = dot != std::string_view::npos ? named(path.substr(0, dot)) : nullptr;
    if (!node) {
        return std::nullopt;
    }
    const std::vector<Member> &fields = type(node->type).members;
    for (std::uint32_t i = 0; i < fields.size(); ++i) {
        if (isSameName(fields[i].name, path.substr(dot + 1))) {
            return child(*node, i);
        }
    }
    return std::nullopt;
}

const VariableNode *ElfSymbols::firstRegisterOf(std::string_view peripheral) const
{
    const auto it = std::find_if(
        m_registers.begin(), m_registers.end(), [&](const VariableNode &node) {
            const std::string_view name = node.name;
            return isSameName(name.substr(0, name.find('.')), peripheral);
        });
    return it != m_registers.end() ? &*it : nullptr;
}

std::optional<VariableNode> ElfSymbols::findMember(const VariableNode &node,
                                                   std::string_view name) const
{
    const TypeInfo &info = type(node.type);
    if (info.kind != TypeKind::Struct && info.kind != TypeKind::Union) {
        return std::nullopt;
    }
    for (std::uint32_t i = 0; i < info.members.size(); ++i) {
        if (info.members[i].name == name) {
            return child(node, i);
        }
    }
    for (std::uint32_t i = 0; i < info.members.size(); ++i) {
        const Member &member = info.members[i];
        // A base class has the name of its type.
        if (member.name == "<anonymous>" || member.name == type(member.type).name) {
            if (const auto found = findMember(child(node, i), name)) {
                return found;
            }
        }
    }
    return std::nullopt;
}

std::uint32_t ElfSymbols::childCount(const VariableNode &node) const
{
    const TypeInfo &info = type(node.type);
    return info.kind == TypeKind::Array ? info.elementCount
                                        : static_cast<std::uint32_t>(info.members.size());
}

VariableNode ElfSymbols::child(const VariableNode &node, std::uint32_t index) const
{
    const TypeInfo &info = type(node.type);
    if (info.kind == TypeKind::Array) {
        return {.name = '[' + std::to_string(index) + ']',
                .address = node.address + index * type(info.elementType).size,
                .type = info.elementType};
    }
    const Member &member = info.members.at(index);
    return {.name = member.name,
            .address = node.address + member.offset,
            .type = member.type,
            .bitOffset = member.bitOffset,
            .bitSize = member.bitSize,
            .registerAddress = node.registerAddress,
            .registerSize = node.registerSize,
            .registerType = node.registerType};
}

std::optional<SourceLocation> ElfSymbols::locationOf(std::uint32_t address) const
{
    const auto next = std::upper_bound(
        m_rows.begin(), m_rows.end(), address,
        [](std::uint32_t key, const LineRow &row) { return key < row.address; });
    if (next == m_rows.begin()) {
        return std::nullopt;
    }
    const SourceLocation &location = std::prev(next)->location;
    return location.line != 0 ? std::optional(location) : std::nullopt;
}

bool ElfSymbols::isLineStart(std::uint32_t address) const
{
    const auto [first, last] = std::equal_range(
        m_rows.begin(), m_rows.end(), LineRow{.address = address},
        [](const LineRow &a, const LineRow &b) { return a.address < b.address; });
    return std::any_of(first, last,
                       [](const LineRow &row) { return row.isStatement && row.location.line != 0; });
}

const FrameRow *ElfSymbols::frameOf(std::uint32_t address) const
{
    const auto next = std::upper_bound(
        m_frames.begin(), m_frames.end(), address,
        [](std::uint32_t key, const FrameRow &row) { return key < row.address; });
    if (next == m_frames.begin()) {
        return nullptr;
    }
    const FrameRow &row = *std::prev(next);
    return row.isKnown ? &row : nullptr;
}

bool ElfSymbols::isFunctionStart(std::uint32_t address) const
{
    const FrameRow *row = frameOf(address);
    return row && row->startsFunction && row->address == address;
}

const CodeSymbol *ElfSymbols::functionAt(std::uint32_t address) const
{
    auto it = std::upper_bound(
        m_codeSymbols.begin(), m_codeSymbols.end(), address,
        [](std::uint32_t key, const CodeSymbol &symbol) { return key < symbol.address; });
    const auto region = std::find_if(m_regions.begin(), m_regions.end(), [&](const auto &candidate) {
        return candidate.isExecutable && address >= candidate.range.address
            && address - candidate.range.address < candidate.range.size;
    });
    while (region != m_regions.end() && it != m_codeSymbols.begin()) {
        --it;
        if (it->address < region->range.address) {
            break;
        }
        if (it->kind == CodeSymbol::Kind::Function) {
            return it->size == 0 || address - it->address < it->size ? &*it : nullptr;
        }
    }
    return nullptr;
}

const Variable *ElfSymbols::variableAt(std::uint32_t address) const
{
    const auto next = std::upper_bound(m_variablesByAddress.begin(), m_variablesByAddress.end(),
                                       address, [this](std::uint32_t key, std::size_t index) {
                                           return key < m_variables[index].node.address;
                                       });
    if (next == m_variablesByAddress.begin()) {
        return nullptr;
    }
    const Variable &variable = m_variables[*std::prev(next)];
    const std::uint32_t size = std::max(type(variable.node.type).size, 1u);
    return address - variable.node.address < size ? &variable : nullptr;
}

std::optional<std::uint32_t> ElfSymbols::contentAt(std::uint32_t address) const
{
    for (const MemoryRegion &region : m_regions) {
        const std::uint32_t offset = address - region.range.address;
        if (address >= region.range.address && std::uint64_t{offset} + 1 < region.data.size()) {
            return region.data[offset] | (std::uint32_t{region.data[offset + 1]} << 8);
        }
    }
    return std::nullopt;
}

std::optional<LineMapping> ElfSymbols::breakpointFor(SourceLocation location) const
{
    const LineMapping wanted{location, 0};
    const auto it = std::lower_bound(m_breakpoints.begin(), m_breakpoints.end(), wanted,
                                     [](const LineMapping &a, const LineMapping &b) {
                                         return breakpointKey(a) < breakpointKey(b);
                                     });
    if (it == m_breakpoints.end() || it->location.file != location.file) {
        return std::nullopt;
    }
    return *it;
}
