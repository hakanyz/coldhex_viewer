#ifndef COLDHEX_CORE_TYPES_H
#define COLDHEX_CORE_TYPES_H

#include <cstdint>
#include <string>
#include <vector>

// Index into ElfSymbols::type().
using TypeId = std::uint32_t;

enum class TypeKind {
    Unknown, // shown as raw bytes, for example a pointer to a class member
    Bool,
    SignedInt,
    UnsignedInt,
    Float,
    Enum,
    Pointer,
    Struct, // also C++ classes
    Union,
    Array,
};

struct Member
{
    std::string name{};
    TypeId type = 0;
    std::uint32_t offset = 0;
    // Bit fields only: bitSize is not zero, and the field starts at bit
    // `bitOffset` (0-7, from the least significant bit) of the byte at `offset`.
    std::uint8_t bitOffset = 0;
    std::uint8_t bitSize = 0;
};

struct Enumerator
{
    std::string name{};
    std::int64_t value = 0;
};

struct TypeInfo
{
    TypeKind kind = TypeKind::Unknown;
    std::string name{};
    std::uint32_t size = 0;
    bool isCharacter = false; // "char", but not uint8_t or int8_t
    // A register of the chip: a number whose fields are its `members`.
    bool isRegister = false;
    bool isWriteOnly = false;   // see Register
    bool hasReadEffect = false; // see Register
    std::vector<Member> members{};         // Struct, Union, and registers
    std::vector<Enumerator> enumerators{}; // Enum
    TypeId elementType = 0;                // Array
    std::uint32_t elementCount = 0;        // Array
};

// One row of the watch tree: a variable, a struct member or an array element.
// Children are created on demand by ElfSymbols::child(), because expanding
// everything at once would produce millions of rows for a large buffer.
struct VariableNode
{
    std::string name{};
    std::uint32_t address = 0;
    TypeId type = 0;
    std::uint8_t bitOffset = 0; // see Member
    std::uint8_t bitSize = 0;
    // Set for a register and its fields, which are read with this size only.
    std::uint32_t registerAddress = 0;
    std::uint32_t registerSize = 0;
    TypeId registerType = 0;
};

struct Variable
{
    VariableNode node{};
    std::string function{}; // set for a static variable inside a function
    std::string file{};     // source file of the compilation unit
    bool writable = false;  // false for constants in Flash
};

struct SourceLocation
{
    std::uint32_t file = 0; // index into ElfSymbols::sourceFiles()
    std::uint32_t line = 0;

    bool operator==(const SourceLocation &) const = default;
};

struct Function
{
    std::string name{}; // with its namespace and class
    SourceLocation location{};
};

// From the symbol table of the program.
struct CodeSymbol
{
    enum class Kind {
        Code, // instructions start here
        Data, // constants between the functions start here
        Function,
    };
    std::uint32_t address = 0;
    Kind kind = Kind::Function;
    std::string name{}; // of a function
    std::uint32_t size = 0; // the same; 0 if it is not known
};

struct LineMapping
{
    SourceLocation location{};
    std::uint32_t address = 0;
};

#endif // COLDHEX_CORE_TYPES_H
