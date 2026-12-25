#include "core/ValueFormat.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>

namespace {

std::uint64_t lowBits(std::uint32_t count)
{
    return count >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << count) - 1;
}

std::uint32_t bitCount(const TypeInfo &type, const VariableNode &node)
{
    return node.bitSize != 0 ? node.bitSize : type.size * 8;
}

bool isSigned(const TypeInfo &type)
{
    if (type.kind == TypeKind::Enum) {
        return std::any_of(type.enumerators.begin(), type.enumerators.end(),
                           [](const Enumerator &enumerator) { return enumerator.value < 0; });
    }
    return type.kind == TypeKind::SignedInt;
}

std::int64_t signExtend(std::uint64_t value, std::uint32_t bits)
{
    const std::uint64_t sign = std::uint64_t{1} << (bits - 1);
    return static_cast<std::int64_t>((value ^ sign) - sign);
}

// A bit field of up to 64 bits can touch nine bytes.
std::uint64_t extractBits(std::span<const std::uint8_t> bytes, std::uint32_t shift,
                          std::uint32_t bits)
{
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const int position = static_cast<int>(i * 8) - static_cast<int>(shift);
        if (position >= 64) {
            break;
        }
        value |= position >= 0 ? std::uint64_t{bytes[i]} << position
                               : std::uint64_t{bytes[i]} >> -position;
    }
    return value & lowBits(bits);
}

std::string withBase(std::uint64_t value, std::uint32_t bits, NumberFormat format)
{
    const bool hex = format == NumberFormat::Hex;
    const std::uint32_t digitBits = hex ? 4 : 1;
    std::string result = hex ? "0x" : "0b";
    for (std::uint32_t digit = (bits + digitBits - 1) / digitBits; digit-- > 0;) {
        result += "0123456789ABCDEF"[(value >> (digit * digitBits)) & lowBits(digitBits)];
    }
    return result;
}

template<typename Float>
std::string shortest(Float value)
{
    std::array<char, 64> buffer{};
    const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value).ptr;
    return {buffer.data(), end};
}

template<typename Float, typename Bits>
std::optional<std::uint64_t> parseFloat(std::string_view text)
{
    if (text.starts_with('+')) {
        text.remove_prefix(1);
    }
    Float value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return std::bit_cast<Bits>(value);
}

std::optional<std::uint64_t> parseInteger(std::string_view text, std::uint32_t bits,
                                          bool allowNegative)
{
    const bool negative = text.starts_with('-');
    if (negative || text.starts_with('+')) {
        text.remove_prefix(1);
    }
    int base = 10;
    if (text.starts_with("0x") || text.starts_with("0X")) {
        base = 16;
    } else if (text.starts_with("0b") || text.starts_with("0B")) {
        base = 2;
    }
    if (base != 10) {
        text.remove_prefix(2);
    }

    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (error != std::errc() || end != text.data() + text.size()) {
        return std::nullopt;
    }

    // Hex and binary describe the bits, so 0xFF is valid for an int8_t.
    std::uint64_t limit = lowBits(bits);
    if (negative) {
        limit = allowNegative ? std::uint64_t{1} << (bits - 1) : 0;
    } else if (allowNegative && base == 10) {
        limit = lowBits(bits - 1);
    }
    if (value > limit) {
        return std::nullopt;
    }
    return negative ? (~value + 1) & lowBits(bits) : value;
}

// The number of bytes of the UTF-8 character at the start, 0 if there is none.
std::size_t utf8Length(std::span<const std::uint8_t> bytes)
{
    const std::uint8_t first = bytes[0];
    const std::size_t length = first < 0x80 ? 1
        : first >= 0xC2 && first < 0xE0     ? 2
        : first >= 0xE0 && first < 0xF0     ? 3
        : first >= 0xF0 && first < 0xF5     ? 4
                                            : 0;
    if (length == 0 || bytes.size() < length) {
        return 0;
    }
    for (std::size_t i = 1; i < length; ++i) {
        if ((bytes[i] & 0xC0) != 0x80) {
            return 0;
        }
    }
    // Too long forms, surrogates, and numbers above 0x10FFFF
    const std::uint8_t second = length > 1 ? bytes[1] : 0;
    const bool isWrong = (first == 0xE0 && second < 0xA0) || (first == 0xED && second >= 0xA0)
        || (first == 0xF0 && second < 0x90) || (first == 0xF4 && second >= 0x90);
    return isWrong ? 0 : length;
}

struct Escape
{
    char letter;
    std::uint8_t value;
};
constexpr Escape Escapes[] = {{'0', 0}, {'n', '\n'}, {'r', '\r'}, {'t', '\t'}, {'\\', '\\'}};

// One byte as it is written in C between these quotes.
std::string escaped(std::uint8_t byte, char quote)
{
    for (const Escape &escape : Escapes) {
        if (escape.value == byte) {
            return {'\\', escape.letter};
        }
    }
    if (byte == static_cast<std::uint8_t>(quote)) {
        return {'\\', quote};
    }
    if (byte >= 0x20 && byte < 0x7F) {
        return {static_cast<char>(byte)};
    }
    return {'\\', 'x', "0123456789ABCDEF"[byte >> 4], "0123456789ABCDEF"[byte & 0xF]};
}

std::optional<std::uint64_t> parseCharacter(std::string_view text)
{
    if (text.size() == 1 && (text[0] < '0' || text[0] > '9')) {
        return static_cast<std::uint8_t>(text[0]);
    }
    if (text.size() < 3 || text.front() != '\'' || text.back() != '\'') {
        return std::nullopt;
    }
    text = text.substr(1, text.size() - 2);
    if (text.size() == 1) {
        return static_cast<std::uint8_t>(text[0]);
    }
    if (text.size() == 2 && text[0] == '\\') {
        if (text[1] == '\'') {
            return '\'';
        }
        for (const Escape &escape : Escapes) {
            if (escape.letter == text[1]) {
                return escape.value;
            }
        }
    }
    return std::nullopt;
}

std::string_view trimmed(std::string_view text)
{
    const std::size_t first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

} // namespace

bool isReadable(const TypeInfo &type)
{
    return type.kind != TypeKind::Struct && type.kind != TypeKind::Union
        && type.kind != TypeKind::Array && type.size >= 1 && type.size <= 8;
}

bool isEditable(const TypeInfo &type)
{
    if (type.kind == TypeKind::Unknown || !isReadable(type)) {
        return false;
    }
    return type.kind != TypeKind::Float || type.size == 4 || type.size == 8;
}

std::uint32_t valueSize(const TypeInfo &type, const VariableNode &node)
{
    return node.bitSize != 0 ? (node.bitOffset + node.bitSize + 7u) / 8 : type.size;
}

std::string formatValue(const TypeInfo &type, const VariableNode &node,
                        std::span<const std::uint8_t> bytes, NumberFormat format)
{
    const std::uint32_t bits = bitCount(type, node);
    const std::uint64_t raw = extractBits(bytes, node.bitOffset, bits);

    if (type.kind == TypeKind::Pointer || type.kind == TypeKind::Unknown) {
        return withBase(raw, bits, format == NumberFormat::Bin ? format : NumberFormat::Hex);
    }

    std::string number;
    if (format != NumberFormat::Dec) {
        number = withBase(raw, bits, format);
    } else if (type.kind == TypeKind::Float) {
        if (type.size == 4) {
            return shortest(std::bit_cast<float>(static_cast<std::uint32_t>(raw)));
        }
        return type.size == 8 ? shortest(std::bit_cast<double>(raw))
                              : withBase(raw, bits, NumberFormat::Hex);
    } else {
        number = isSigned(type) ? std::to_string(signExtend(raw, bits)) : std::to_string(raw);
    }

    if (type.kind == TypeKind::Bool && raw <= 1 && format == NumberFormat::Dec) {
        return raw ? "true" : "false";
    }
    if (type.kind == TypeKind::Enum) {
        for (const Enumerator &enumerator : type.enumerators) {
            if ((static_cast<std::uint64_t>(enumerator.value) & lowBits(bits)) == raw) {
                return enumerator.name + " (" + number + ')';
            }
        }
    }
    if (type.isCharacter && node.bitSize == 0) {
        return number + " '" + escaped(static_cast<std::uint8_t>(raw), '\'') + '\'';
    }
    return number;
}

std::string formatText(std::span<const std::uint8_t> bytes, bool isCut)
{
    std::string result = "\"";
    while (!bytes.empty() && bytes[0] != 0) {
        std::size_t length = utf8Length(bytes);
        if (length == 0 && isCut && bytes.size() < 4 && bytes[0] >= 0xC2) {
            bytes = {}; // the rest of this character was cut off
            break;
        }
        if (length > 1) {
            result.append(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(length));
        } else {
            result += escaped(bytes[0], '"');
            length = 1;
        }
        bytes = bytes.subspan(length);
    }
    result += '"';
    return bytes.empty() && isCut ? result + "..." : result;
}

bool isNumeric(const TypeInfo &type)
{
    return isEditable(type) && type.kind != TypeKind::Pointer;
}

std::optional<double> numericValue(const TypeInfo &type, const VariableNode &node,
                                   std::span<const std::uint8_t> bytes)
{
    if (!isNumeric(type) || bytes.size() < valueSize(type, node)) {
        return std::nullopt;
    }
    const std::uint32_t bits = bitCount(type, node);
    const std::uint64_t raw = extractBits(bytes, node.bitOffset, bits);
    if (type.kind == TypeKind::Float) {
        return type.size == 4 ? std::bit_cast<float>(static_cast<std::uint32_t>(raw))
                              : std::bit_cast<double>(raw);
    }
    return isSigned(type) ? static_cast<double>(signExtend(raw, bits)) : static_cast<double>(raw);
}

std::optional<ValueWrite> parseValue(const TypeInfo &type, const VariableNode &node,
                                     std::string_view text)
{
    text = trimmed(text);
    if (text.empty() || !isEditable(type)) {
        return std::nullopt;
    }

    const std::uint32_t bits = bitCount(type, node);
    std::optional<std::uint64_t> value;
    if (type.kind == TypeKind::Float) {
        value = type.size == 4 ? parseFloat<float, std::uint32_t>(text)
                               : parseFloat<double, std::uint64_t>(text);
    } else if (type.kind == TypeKind::Bool && (text == "true" || text == "false")) {
        value = text == "true" ? 1 : 0;
    } else {
        if (type.kind == TypeKind::Enum) {
            for (const Enumerator &enumerator : type.enumerators) {
                if (enumerator.name == text) {
                    value = static_cast<std::uint64_t>(enumerator.value) & lowBits(bits);
                }
            }
        }
        if (type.isCharacter && node.bitSize == 0) {
            value = parseCharacter(text);
        }
        if (!value) {
            value = parseInteger(text, type.kind == TypeKind::Bool ? 1 : bits, isSigned(type));
        }
    }
    if (!value) {
        return std::nullopt;
    }

    ValueWrite write{.address = node.address};
    for (std::uint32_t i = 0; i < valueSize(type, node); ++i) {
        const int position = static_cast<int>(i * 8) - node.bitOffset;
        const auto byteOf = [position](std::uint64_t source) {
            return static_cast<std::uint8_t>(position >= 64    ? 0
                                                 : position >= 0 ? source >> position
                                                                 : source << -position);
        };
        write.bytes.push_back(byteOf(*value));
        write.mask.push_back(byteOf(lowBits(bits)));
    }
    return write;
}
