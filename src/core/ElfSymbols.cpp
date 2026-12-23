#include "core/ElfSymbols.h"

#include <algorithm>
#include <tuple>

namespace {

auto breakpointKey(const LineMapping &mapping)
{
    return std::make_tuple(mapping.location.file, mapping.location.line, mapping.address);
}

} // namespace

ElfSymbols::ElfSymbols(std::vector<TypeInfo> types, std::vector<Variable> variables,
                       std::vector<std::string> sourceFiles, std::vector<LineRow> rows,
                       std::vector<MemoryRegion> regions)
    : m_types(std::move(types))
    , m_variables(std::move(variables))
    , m_sourceFiles(std::move(sourceFiles))
    , m_rows(std::move(rows))
    , m_regions(std::move(regions))
{
    std::stable_sort(m_variables.begin(), m_variables.end(),
                     [](const Variable &a, const Variable &b) { return a.node.name < b.node.name; });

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
            .bitSize = member.bitSize};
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
