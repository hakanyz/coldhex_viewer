#ifndef COLDHEX_CORE_VALUEFORMAT_H
#define COLDHEX_CORE_VALUEFORMAT_H

#include "core/Types.h"

#include <optional>
#include <span>
#include <string_view>

enum class NumberFormat { Dec, Hex, Bin };

// A change to target memory. Bits that are 0 in `mask` must keep their value;
// this happens for bit fields only.
struct ValueWrite
{
    std::uint32_t address = 0;
    std::vector<std::uint8_t> bytes{};
    std::vector<std::uint8_t> mask{};
};

// Whether the value fits in one cell of the watch tree.
bool isReadable(const TypeInfo &type);
// Whether parseValue() supports the type.
bool isEditable(const TypeInfo &type);

// Number of bytes to read, starting at node.address.
std::uint32_t valueSize(const TypeInfo &type, const VariableNode &node);

// `bytes` must hold valueSize() bytes.
std::string formatValue(const TypeInfo &type, const VariableNode &node,
                        std::span<const std::uint8_t> bytes, NumberFormat format);

// A text in quotes, up to its end mark. `isCut` tells that the bytes are only the
// beginning. Characters that cannot be shown are written like in C.
std::string formatText(std::span<const std::uint8_t> bytes, bool isCut);

// The value as a number for a graph. Nothing for pointers and unknown types.
std::optional<double> numericValue(const TypeInfo &type, const VariableNode &node,
                                   std::span<const std::uint8_t> bytes);
bool isNumeric(const TypeInfo &type);

// Accepts decimal, 0x and 0b numbers, enumerator names, and true/false. For a
// character also 'A', or A without quotes if it is not a digit.
// Returns nothing if the text is not a value of this type or does not fit.
std::optional<ValueWrite> parseValue(const TypeInfo &type, const VariableNode &node,
                                     std::string_view text);

#endif // COLDHEX_CORE_VALUEFORMAT_H
