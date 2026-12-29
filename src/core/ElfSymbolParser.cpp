#include "core/ElfSymbolParser.h"

#include "core/ElfImage.h"
#include "core/PlatformFile.h"

#include <dwarf.h>
#include <libdwarf.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace {

// Real programs nest a few levels deep. The limit stops damaged files whose
// references form a loop.
constexpr int MaxDepth = 64;

constexpr TypeId VoidType = 0;

struct DwarfFailure : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

struct DieDeleter
{
    void operator()(Dwarf_Die die) const { dwarf_dealloc_die(die); }
};
using Die = std::unique_ptr<std::remove_pointer_t<Dwarf_Die>, DieDeleter>;

struct AttributeDeleter
{
    void operator()(Dwarf_Attribute attribute) const { dwarf_dealloc_attribute(attribute); }
};
using Attribute = std::unique_ptr<std::remove_pointer_t<Dwarf_Attribute>, AttributeDeleter>;

struct LineContextDeleter
{
    void operator()(Dwarf_Line_Context context) const { dwarf_srclines_dealloc_b(context); }
};
using LineContext = std::unique_ptr<std::remove_pointer_t<Dwarf_Line_Context>, LineContextDeleter>;

// Uses forward slashes and resolves "." and "..", so that one file has one name
// in every compilation unit. std::filesystem cannot do this: on Linux it does
// not understand the Windows paths a firmware may contain.
std::string normalizePath(std::string path)
{
    std::replace(path.begin(), path.end(), '\\', '/');

    // On Linux libdwarf does not see "C:/x" as absolute and puts the build
    // folder in front of it.
    const std::size_t drive = path.rfind(":/");
    if (drive != std::string::npos && drive > 0
        && std::isalpha(static_cast<unsigned char>(path[drive - 1]))) {
        path.erase(0, drive - 1);
    }

    const bool absolute = path.starts_with('/');
    std::vector<std::string> parts;
    for (std::size_t start = 0; start <= path.size();) {
        const std::size_t end = std::min(path.find('/', start), path.size());
        std::string part = path.substr(start, end - start);
        start = end + 1;
        if (part.empty() || part == ".") {
            continue;
        }
        if (part == ".." && !parts.empty() && parts.back() != "..") {
            parts.pop_back();
        } else {
            parts.push_back(std::move(part));
        }
    }

    std::string result;
    for (const std::string &part : parts) {
        if (absolute || !result.empty()) {
            result += '/';
        }
        result += part;
    }
    return result;
}

class DwarfReader
{
public:
    DwarfReader(int descriptor, const ElfImage &image);
    ~DwarfReader();

    DwarfReader(const DwarfReader &) = delete;
    DwarfReader &operator=(const DwarfReader &) = delete;

    // Returns null when the file has no debug information.
    std::shared_ptr<const ElfSymbols> read();

private:
    struct Scope
    {
        std::string prefix;   // "ns::Class::"
        std::string function; // set inside a function
    };

    // Turns libdwarf errors into exceptions; false means "no entry".
    bool check(int result, Dwarf_Error &error) const;

    // Access to debugging information entries (DIEs).
    Dwarf_Half tagOf(Dwarf_Die die) const;
    Dwarf_Off offsetOf(Dwarf_Die die) const;
    Die dieAt(Dwarf_Off offset) const;
    template<typename Function>
    void forEachChild(Dwarf_Die die, Function function) const;

    Attribute attribute(Dwarf_Die die, Dwarf_Half name) const;
    std::string text(Dwarf_Die die, Dwarf_Half name) const;
    std::optional<std::int64_t> number(Dwarf_Die die, Dwarf_Half name) const;
    std::optional<Dwarf_Off> reference(Dwarf_Die die, Dwarf_Half name) const;
    std::vector<std::uint8_t> expression(Dwarf_Die die, Dwarf_Half name) const;
    // The entry this one completes, for example the declaration of a definition.
    std::optional<Dwarf_Off> origin(Dwarf_Die die) const;
    std::string nameOf(Dwarf_Die die, int depth = 0) const;

    void walk(Dwarf_Die parent, const Scope &scope, int depth);
    void readStaticMembers(Dwarf_Die type, const std::string &prefix, int depth);
    void readVariable(Dwarf_Die die, const Scope &scope);
    void readFunction(Dwarf_Die die, const Scope &scope);
    void placeFunctions(); // of the current unit, after its lines

    TypeId typeAt(Dwarf_Off offset, int depth);
    TypeId typeOf(Dwarf_Die die, int depth);
    TypeInfo readType(Dwarf_Die die, int depth);
    TypeInfo readBaseType(Dwarf_Die die) const;
    TypeInfo readEnum(Dwarf_Die die) const;
    TypeInfo readArray(Dwarf_Die die, int depth);
    std::vector<Member> readMembers(Dwarf_Die die, int depth);
    std::optional<Member> readMember(Dwarf_Die die, int depth);
    std::string typeName(Dwarf_Die die, int depth) const;
    std::string referencedTypeName(Dwarf_Die die, int depth) const;
    std::vector<std::uint32_t> arrayDimensions(Dwarf_Die die) const;
    std::uint32_t byteSize(Dwarf_Die die) const;

    void readLines(Dwarf_Die unit);
    void readFrames();
    std::uint32_t fileIndex(Dwarf_Line line);

    const ElfImage &m_image;
    Dwarf_Debug m_debug = nullptr;

    std::vector<TypeInfo> m_types;
    std::unordered_map<Dwarf_Off, TypeId> m_typeIds;

    std::vector<Variable> m_variables;
    std::set<std::pair<std::uint32_t, std::string>> m_knownVariables;
    std::unordered_map<Dwarf_Off, std::string> m_declaredNames;
    std::string m_unitFile;
    // From the file numbers, which are only valid inside one unit, to m_files.
    std::unordered_map<Dwarf_Unsigned, std::uint32_t> m_unitFiles;

    struct FoundFunction
    {
        std::string name;
        Dwarf_Unsigned file = 0; // number in the unit
        std::uint32_t line = 0;
    };
    std::vector<FoundFunction> m_unitFunctions;
    std::vector<Function> m_functions;

    std::vector<std::string> m_files;
    std::map<std::string, std::uint32_t> m_fileIndexes;
    std::vector<LineRow> m_rows;
    std::vector<FrameRow> m_frames;
};

DwarfReader::DwarfReader(int descriptor, const ElfImage &image)
    : m_image(image)
{
    Dwarf_Error error = nullptr;
    check(dwarf_init_b(descriptor, DW_GROUPNUMBER_ANY, nullptr, nullptr, &m_debug, &error), error);

    m_types.push_back({.name = "void"});
}

DwarfReader::~DwarfReader()
{
    if (m_debug) {
        dwarf_finish(m_debug);
    }
}

std::shared_ptr<const ElfSymbols> DwarfReader::read()
{
    if (!m_debug) {
        return nullptr;
    }

    bool hasUnits = false;
    for (;;) {
        Dwarf_Error error = nullptr;
        Dwarf_Die rawUnit = nullptr;
        Dwarf_Unsigned headerLength = 0;
        Dwarf_Unsigned typeOffset = 0;
        Dwarf_Unsigned nextUnit = 0;
        Dwarf_Off abbrevOffset = 0;
        Dwarf_Half version = 0;
        Dwarf_Half addressSize = 0;
        Dwarf_Half lengthSize = 0;
        Dwarf_Half extensionSize = 0;
        Dwarf_Half unitType = 0;
        Dwarf_Sig8 signature{};
        if (!check(dwarf_next_cu_header_e(m_debug, true, &rawUnit, &headerLength, &version,
                                          &abbrevOffset, &addressSize, &lengthSize, &extensionSize,
                                          &signature, &typeOffset, &nextUnit, &unitType, &error),
                   error)) {
            break;
        }
        const Die unit(rawUnit);
        hasUnits = true;

        const std::string directory = text(unit.get(), DW_AT_comp_dir);
        const std::string name = text(unit.get(), DW_AT_name);
        m_unitFile = normalizePath(name.starts_with('/') ? name : directory + '/' + name);

        walk(unit.get(), {}, 0);
        readLines(unit.get());
        placeFunctions();
    }
    if (!hasUnits) {
        return nullptr;
    }
    try {
        readFrames();
    } catch (const DwarfFailure &) {
        m_frames.clear(); // only needed to leave a function
    }
    return std::make_shared<const ElfSymbols>(std::move(m_types), std::move(m_variables),
                                              std::move(m_files), std::move(m_rows),
                                              m_image.regions(), std::move(m_functions),
                                              std::move(m_frames), m_image.codeSymbols());
}

void DwarfReader::readFunction(Dwarf_Die die, const Scope &scope)
{
    // Without code of its own, it is only interesting if it was inlined.
    Dwarf_Error error = nullptr;
    Dwarf_Addr address = 0;
    if (check(dwarf_lowpc(die, &address, &error), error)) {
        const ElfImage::Section *section = m_image.sectionAt(static_cast<std::uint32_t>(address));
        if (!section || !section->executable) {
            return; // discarded by the linker
        }
    } else if (number(die, DW_AT_inline).value_or(0) == 0) {
        return;
    }

    // The definition can be split: name and place are where they are first found.
    std::string name = scope.prefix + nameOf(die);
    if (const std::optional<Dwarf_Off> declaration = origin(die)) {
        if (const auto it = m_declaredNames.find(*declaration); it != m_declaredNames.end()) {
            name = it->second;
        }
    }
    // What is the same as in the declaration is only there.
    const auto numberOf = [&](Dwarf_Half attributeName) {
        std::optional<std::int64_t> value = number(die, attributeName);
        std::optional<Dwarf_Off> next = origin(die);
        for (int depth = 0; !value && next && depth < MaxDepth; ++depth) {
            const Die declaration = dieAt(*next);
            value = number(declaration.get(), attributeName);
            next = origin(declaration.get());
        }
        return value;
    };
    const std::int64_t file = numberOf(DW_AT_decl_file).value_or(-1);
    const std::int64_t line = numberOf(DW_AT_decl_line).value_or(0);
    if (!name.empty() && line > 0 && file >= 0) {
        m_unitFunctions.push_back({std::move(name), static_cast<Dwarf_Unsigned>(file),
                                   static_cast<std::uint32_t>(line)});
    }
}

void DwarfReader::placeFunctions()
{
    for (FoundFunction &function : m_unitFunctions) {
        // Files without code are not shown, so they are not in the line table.
        if (const auto it = m_unitFiles.find(function.file); it != m_unitFiles.end()) {
            m_functions.push_back({std::move(function.name), {it->second, function.line}});
        }
    }
    m_unitFunctions.clear();
}

bool DwarfReader::check(int result, Dwarf_Error &error) const
{
    if (result == DW_DLV_ERROR) {
        const std::string message = dwarf_errmsg(error);
        dwarf_dealloc_error(m_debug, error);
        error = nullptr;
        throw DwarfFailure(message);
    }
    return result == DW_DLV_OK;
}

Dwarf_Half DwarfReader::tagOf(Dwarf_Die die) const
{
    Dwarf_Error error = nullptr;
    Dwarf_Half tag = 0;
    check(dwarf_tag(die, &tag, &error), error);
    return tag;
}

Dwarf_Off DwarfReader::offsetOf(Dwarf_Die die) const
{
    Dwarf_Error error = nullptr;
    Dwarf_Off offset = 0;
    check(dwarf_dieoffset(die, &offset, &error), error);
    return offset;
}

Die DwarfReader::dieAt(Dwarf_Off offset) const
{
    Dwarf_Error error = nullptr;
    Dwarf_Die die = nullptr;
    if (!check(dwarf_offdie_b(m_debug, offset, true, &die, &error), error)) {
        throw DwarfFailure("reference to a missing entry");
    }
    return Die(die);
}

template<typename Function>
void DwarfReader::forEachChild(Dwarf_Die die, Function function) const
{
    Dwarf_Error error = nullptr;
    Dwarf_Die next = nullptr;
    bool found = check(dwarf_child(die, &next, &error), error);
    while (found) {
        const Die child(next);
        function(child.get());
        next = nullptr;
        found = check(dwarf_siblingof_c(child.get(), &next, &error), error);
    }
}

Attribute DwarfReader::attribute(Dwarf_Die die, Dwarf_Half name) const
{
    Dwarf_Error error = nullptr;
    Dwarf_Attribute result = nullptr;
    check(dwarf_attr(die, name, &result, &error), error);
    return Attribute(result);
}

std::string DwarfReader::text(Dwarf_Die die, Dwarf_Half name) const
{
    Dwarf_Error error = nullptr;
    char *value = nullptr;
    return check(dwarf_die_text(die, name, &value, &error), error) ? value : std::string();
}

std::optional<std::int64_t> DwarfReader::number(Dwarf_Die die, Dwarf_Half name) const
{
    const Attribute value = attribute(die, name);
    if (!value) {
        return std::nullopt;
    }
    Dwarf_Error error = nullptr;
    Dwarf_Half form = 0;
    check(dwarf_whatform(value.get(), &form, &error), error);

    switch (form) {
    case DW_FORM_sdata:
    case DW_FORM_implicit_const: {
        Dwarf_Signed result = 0;
        check(dwarf_formsdata(value.get(), &result, &error), error);
        return result;
    }
    case DW_FORM_data1:
    case DW_FORM_data2:
    case DW_FORM_data4:
    case DW_FORM_data8:
    case DW_FORM_udata: {
        Dwarf_Unsigned result = 0;
        check(dwarf_formudata(value.get(), &result, &error), error);
        return static_cast<std::int64_t>(result);
    }
    default:
        return std::nullopt; // computed at run time, for example an array bound
    }
}

std::optional<Dwarf_Off> DwarfReader::reference(Dwarf_Die die, Dwarf_Half name) const
{
    const Attribute value = attribute(die, name);
    if (!value) {
        return std::nullopt;
    }
    Dwarf_Error error = nullptr;
    Dwarf_Off offset = 0;
    Dwarf_Bool isInfo = false;
    check(dwarf_global_formref_b(value.get(), &offset, &isInfo, &error), error);
    return offset;
}

std::vector<std::uint8_t> DwarfReader::expression(Dwarf_Die die, Dwarf_Half name) const
{
    const Attribute value = attribute(die, name);
    if (!value) {
        return {};
    }
    Dwarf_Error error = nullptr;
    Dwarf_Half form = 0;
    check(dwarf_whatform(value.get(), &form, &error), error);

    const std::uint8_t *data = nullptr;
    std::size_t size = 0;
    if (form == DW_FORM_exprloc) {
        Dwarf_Unsigned length = 0;
        Dwarf_Ptr pointer = nullptr;
        check(dwarf_formexprloc(value.get(), &length, &pointer, &error), error);
        data = static_cast<const std::uint8_t *>(pointer);
        size = length;
        return {data, data + size};
    }
    if (form == DW_FORM_block1 || form == DW_FORM_block2 || form == DW_FORM_block4
        || form == DW_FORM_block) {
        // DWARF 2 and 3
        Dwarf_Block *block = nullptr;
        check(dwarf_formblock(value.get(), &block, &error), error);
        data = static_cast<const std::uint8_t *>(block->bl_data);
        std::vector<std::uint8_t> bytes(data, data + block->bl_len);
        dwarf_dealloc(m_debug, block, DW_DLA_BLOCK);
        return bytes;
    }
    return {}; // a location list: the variable moves, it is not static
}

std::optional<Dwarf_Off> DwarfReader::origin(Dwarf_Die die) const
{
    const std::optional<Dwarf_Off> declaration = reference(die, DW_AT_specification);
    return declaration ? declaration : reference(die, DW_AT_abstract_origin);
}

std::string DwarfReader::nameOf(Dwarf_Die die, int depth) const
{
    std::string name = text(die, DW_AT_name);
    if (name.empty() && depth < MaxDepth) {
        if (const std::optional<Dwarf_Off> offset = origin(die)) {
            return nameOf(dieAt(*offset).get(), depth + 1);
        }
    }
    return name;
}

void DwarfReader::walk(Dwarf_Die parent, const Scope &scope, int depth)
{
    if (depth > MaxDepth) {
        throw DwarfFailure("entries are nested too deeply");
    }
    forEachChild(parent, [&](Dwarf_Die child) {
        switch (tagOf(child)) {
        case DW_TAG_variable:
            readVariable(child, scope);
            break;
        case DW_TAG_namespace: {
            const std::string name = nameOf(child);
            walk(child, {name.empty() ? scope.prefix : scope.prefix + name + "::", {}}, depth + 1);
            break;
        }
        case DW_TAG_class_type:
        case DW_TAG_structure_type:
        case DW_TAG_union_type:
            readStaticMembers(child, scope.prefix, depth + 1);
            break;
        case DW_TAG_subprogram:
            readFunction(child, scope);
            walk(child, {{}, nameOf(child)}, depth + 1);
            break;
        case DW_TAG_lexical_block:
        case DW_TAG_inlined_subroutine:
            walk(child, scope, depth + 1);
            break;
        default:
            break;
        }
    });
}

// Static members are declared in the class and defined outside of it. Only the
// declaration tells the class name.
void DwarfReader::readStaticMembers(Dwarf_Die type, const std::string &prefix, int depth)
{
    if (depth > MaxDepth) {
        throw DwarfFailure("types are nested too deeply");
    }
    const std::string inner = prefix + text(type, DW_AT_name) + "::";
    forEachChild(type, [&](Dwarf_Die child) {
        switch (tagOf(child)) {
        case DW_TAG_member:
        case DW_TAG_variable:
            if (attribute(child, DW_AT_external)) {
                m_declaredNames.emplace(offsetOf(child), inner + text(child, DW_AT_name));
            }
            break;
        case DW_TAG_subprogram:
            m_declaredNames.emplace(offsetOf(child), inner + text(child, DW_AT_name));
            break;
        case DW_TAG_class_type:
        case DW_TAG_structure_type:
        case DW_TAG_union_type:
            readStaticMembers(child, inner, depth + 1);
            break;
        default:
            break;
        }
    });
}

void DwarfReader::readVariable(Dwarf_Die die, const Scope &scope)
{
    std::string name = scope.prefix + nameOf(die);
    const std::optional<Dwarf_Off> declaration = origin(die);
    if (declaration) {
        if (const auto it = m_declaredNames.find(*declaration); it != m_declaredNames.end()) {
            name = it->second;
        }
    }

    const std::vector<std::uint8_t> location = expression(die, DW_AT_location);
    if (location.empty()) {
        m_declaredNames.emplace(offsetOf(die), name);
        return;
    }
    // Only variables with a fixed address can be watched.
    if (location.size() != 5 || location[0] != DW_OP_addr) {
        return;
    }
    const std::uint32_t address = location[1] | (location[2] << 8) | (location[3] << 16)
        | (std::uint32_t{location[4]} << 24);

    const ElfImage::Section *section = m_image.sectionAt(address);
    if (!section || name.empty() || !m_knownVariables.emplace(address, name).second) {
        return;
    }

    TypeId type = typeOf(die, 0);
    if (type == VoidType && declaration) {
        type = typeOf(dieAt(*declaration).get(), 0);
    }
    m_variables.push_back({.node = {.name = std::move(name), .address = address, .type = type},
                           .function = scope.function,
                           .file = m_unitFile,
                           .writable = section->writable});
}

TypeId DwarfReader::typeOf(Dwarf_Die die, int depth)
{
    const std::optional<Dwarf_Off> offset = reference(die, DW_AT_type);
    return offset ? typeAt(*offset, depth) : VoidType;
}

TypeId DwarfReader::typeAt(Dwarf_Off offset, int depth)
{
    if (const auto it = m_typeIds.find(offset); it != m_typeIds.end()) {
        return it->second;
    }
    if (depth > MaxDepth) {
        throw DwarfFailure("types are nested too deeply");
    }
    TypeInfo info = readType(dieAt(offset).get(), depth + 1);
    const TypeId id = static_cast<TypeId>(m_types.size());
    m_types.push_back(std::move(info));
    m_typeIds.emplace(offset, id);
    return id;
}

TypeInfo DwarfReader::readType(Dwarf_Die die, int depth)
{
    switch (tagOf(die)) {
    case DW_TAG_const_type:
    case DW_TAG_volatile_type:
    case DW_TAG_restrict_type:
    case DW_TAG_atomic_type:
        return m_types[typeOf(die, depth)];
    case DW_TAG_typedef: {
        TypeInfo info = m_types[typeOf(die, depth)];
        info.name = text(die, DW_AT_name);
        return info;
    }
    case DW_TAG_base_type:
        return readBaseType(die);
    case DW_TAG_enumeration_type:
        return readEnum(die);
    case DW_TAG_array_type:
        return readArray(die, depth);
    case DW_TAG_structure_type:
    case DW_TAG_class_type:
        return {.kind = TypeKind::Struct,
                .name = typeName(die, depth),
                .size = byteSize(die),
                .members = readMembers(die, depth)};
    case DW_TAG_union_type:
        return {.kind = TypeKind::Union,
                .name = typeName(die, depth),
                .size = byteSize(die),
                .members = readMembers(die, depth)};
    case DW_TAG_pointer_type:
    case DW_TAG_reference_type:
    case DW_TAG_rvalue_reference_type:
        // The target type is not read, only named: it may refer back to this one.
        return {.kind = TypeKind::Pointer, .name = typeName(die, depth), .size = 4};
    default:
        return {.name = typeName(die, depth), .size = byteSize(die)};
    }
}

TypeInfo DwarfReader::readBaseType(Dwarf_Die die) const
{
    TypeInfo info{.name = text(die, DW_AT_name), .size = byteSize(die)};
    // The encoding is the same for uint8_t, which is "unsigned char".
    info.isCharacter = info.name == "char" && info.size == 1;
    switch (number(die, DW_AT_encoding).value_or(0)) {
    case DW_ATE_boolean:
        info.kind = TypeKind::Bool;
        break;
    case DW_ATE_signed:
    case DW_ATE_signed_char:
        info.kind = TypeKind::SignedInt;
        break;
    case DW_ATE_unsigned:
    case DW_ATE_unsigned_char:
    case DW_ATE_UTF:
        info.kind = TypeKind::UnsignedInt;
        break;
    case DW_ATE_float:
        info.kind = TypeKind::Float;
        break;
    default:
        break;
    }
    return info;
}

TypeInfo DwarfReader::readEnum(Dwarf_Die die) const
{
    TypeInfo info{.kind = TypeKind::Enum, .name = typeName(die, 0), .size = byteSize(die)};
    forEachChild(die, [&](Dwarf_Die child) {
        if (tagOf(child) == DW_TAG_enumerator) {
            info.enumerators.push_back(
                {text(child, DW_AT_name), number(child, DW_AT_const_value).value_or(0)});
        }
    });
    return info;
}

TypeInfo DwarfReader::readArray(Dwarf_Die die, int depth)
{
    const TypeId element = typeOf(die, depth);
    const std::string elementName = m_types[element].name;
    const std::vector<std::uint32_t> dimensions = arrayDimensions(die);

    // "int a[2][3]" is an array of 2 rows, and a row is an array of 3 ints.
    // Built from the inside out; the outermost array is the result.
    TypeInfo result;
    TypeId inner = element;
    std::string suffix;
    for (std::size_t i = dimensions.size(); i-- > 0;) {
        const std::uint32_t count = dimensions[i];
        suffix = '[' + (count ? std::to_string(count) : std::string()) + ']' + suffix;

        const std::uint64_t size = std::uint64_t{count} * m_types[inner].size;
        if (size > UINT32_MAX) {
            throw DwarfFailure("array is larger than the address space");
        }
        result = {.kind = TypeKind::Array,
                  .name = elementName + suffix,
                  .size = static_cast<std::uint32_t>(size),
                  .elementType = inner,
                  .elementCount = count};
        if (i > 0) {
            inner = static_cast<TypeId>(m_types.size());
            m_types.push_back(result);
        }
    }
    return result;
}

std::vector<std::uint32_t> DwarfReader::arrayDimensions(Dwarf_Die die) const
{
    std::vector<std::uint32_t> dimensions;
    forEachChild(die, [&](Dwarf_Die child) {
        if (tagOf(child) != DW_TAG_subrange_type) {
            return;
        }
        std::int64_t count = 0; // stays 0 when unknown, as in "int a[]"
        if (const auto elements = number(child, DW_AT_count)) {
            count = *elements;
        } else if (const auto last = number(child, DW_AT_upper_bound)) {
            // Some compilers write the bound of an empty array as -1.
            count = *last == UINT32_MAX ? 0 : *last + 1;
        }
        if (count < 0 || count > UINT32_MAX) {
            throw DwarfFailure("invalid array size");
        }
        dimensions.push_back(static_cast<std::uint32_t>(count));
    });
    if (dimensions.empty()) {
        dimensions.push_back(0);
    }
    return dimensions;
}

std::vector<Member> DwarfReader::readMembers(Dwarf_Die die, int depth)
{
    std::vector<Member> members;
    forEachChild(die, [&](Dwarf_Die child) {
        const Dwarf_Half tag = tagOf(child);
        if (tag == DW_TAG_member || tag == DW_TAG_inheritance) {
            if (std::optional<Member> member = readMember(child, depth)) {
                members.push_back(std::move(*member));
            }
        }
    });
    return members;
}

std::optional<Member> DwarfReader::readMember(Dwarf_Die die, int depth)
{
    const bool isBase = tagOf(die) == DW_TAG_inheritance;
    if (!isBase && attribute(die, DW_AT_external)) {
        return std::nullopt; // a static member is not part of the object
    }

    std::int64_t offset = 0; // absent in unions
    if (attribute(die, DW_AT_data_member_location)) {
        if (const auto value = number(die, DW_AT_data_member_location)) {
            offset = *value;
        } else {
            // DWARF 2 writes the offset as "DW_OP_plus_uconst <LEB128>".
            const std::vector<std::uint8_t> code = expression(die, DW_AT_data_member_location);
            if (code.size() < 2 || code.size() > 6 || code[0] != DW_OP_plus_uconst) {
                return std::nullopt; // a virtual base class, found at run time
            }
            for (std::size_t i = 1; i < code.size(); ++i) {
                offset |= std::int64_t{code[i] & 0x7F} << (7 * (i - 1));
            }
        }
    }

    Member member;
    member.type = typeOf(die, depth);
    member.name = isBase ? m_types[member.type].name : text(die, DW_AT_name);
    if (member.name.empty()) {
        member.name = "<anonymous>";
    }

    const std::int64_t bitSize = number(die, DW_AT_bit_size).value_or(0);
    if (bitSize > 0) {
        std::int64_t firstBit = offset * 8;
        if (const auto position = number(die, DW_AT_data_bit_offset)) {
            firstBit += *position;
        } else if (const auto fromTop = number(die, DW_AT_bit_offset)) {
            // Up to DWARF 4 the position counts down from the most significant
            // bit of the storage unit.
            const std::int64_t storage
                = number(die, DW_AT_byte_size).value_or(m_types[member.type].size);
            firstBit += storage * 8 - *fromTop - bitSize;
        }
        if (firstBit < 0 || bitSize > 64) {
            throw DwarfFailure("invalid bit field");
        }
        offset = firstBit / 8;
        member.bitOffset = static_cast<std::uint8_t>(firstBit % 8);
        member.bitSize = static_cast<std::uint8_t>(bitSize);
    }
    if (offset < 0 || offset > UINT32_MAX) {
        throw DwarfFailure("invalid member offset");
    }
    member.offset = static_cast<std::uint32_t>(offset);
    return member;
}

std::string DwarfReader::referencedTypeName(Dwarf_Die die, int depth) const
{
    const std::optional<Dwarf_Off> offset = reference(die, DW_AT_type);
    return offset ? typeName(dieAt(*offset).get(), depth + 1) : "void";
}

// The name as written in C, without const and volatile.
std::string DwarfReader::typeName(Dwarf_Die die, int depth) const
{
    if (depth > MaxDepth) {
        throw DwarfFailure("types are nested too deeply");
    }
    const std::string name = text(die, DW_AT_name);
    if (!name.empty()) {
        return name;
    }

    const auto withSymbol = [&](const char *symbol) {
        const std::string target = referencedTypeName(die, depth);
        return target + (target.ends_with('*') ? "" : " ") + symbol;
    };
    switch (tagOf(die)) {
    case DW_TAG_const_type:
    case DW_TAG_volatile_type:
    case DW_TAG_restrict_type:
    case DW_TAG_atomic_type:
        return referencedTypeName(die, depth);
    case DW_TAG_pointer_type:
        return withSymbol("*");
    case DW_TAG_reference_type:
        return withSymbol("&");
    case DW_TAG_rvalue_reference_type:
        return withSymbol("&&");
    case DW_TAG_array_type: {
        std::string result = referencedTypeName(die, depth);
        for (const std::uint32_t count : arrayDimensions(die)) {
            result += '[' + (count ? std::to_string(count) : std::string()) + ']';
        }
        return result;
    }
    case DW_TAG_subroutine_type:
        return "function";
    case DW_TAG_structure_type:
        return "<anonymous struct>";
    case DW_TAG_class_type:
        return "<anonymous class>";
    case DW_TAG_union_type:
        return "<anonymous union>";
    case DW_TAG_enumeration_type:
        return "<anonymous enum>";
    default:
        return "<unknown>";
    }
}

std::uint32_t DwarfReader::byteSize(Dwarf_Die die) const
{
    const std::int64_t size = number(die, DW_AT_byte_size).value_or(0);
    if (size < 0 || size > UINT32_MAX) {
        throw DwarfFailure("invalid type size");
    }
    return static_cast<std::uint32_t>(size);
}

void DwarfReader::readLines(Dwarf_Die unit)
{
    m_unitFiles.clear();
    Dwarf_Error error = nullptr;
    Dwarf_Unsigned version = 0;
    Dwarf_Small tableCount = 0;
    Dwarf_Line_Context rawContext = nullptr;
    if (!check(dwarf_srclines_b(unit, &version, &tableCount, &rawContext, &error), error)) {
        return;
    }
    const LineContext context(rawContext);

    Dwarf_Line *lines = nullptr;
    Dwarf_Signed count = 0;
    if (!check(dwarf_srclines_from_linecontext(context.get(), &lines, &count, &error), error)) {
        return;
    }

    bool startsSequence = true;
    bool skipSequence = false;
    for (Dwarf_Signed i = 0; i < count; ++i) {
        Dwarf_Addr address = 0;
        Dwarf_Bool endsSequence = false;
        check(dwarf_lineaddr(lines[i], &address, &error), error);
        check(dwarf_lineendsequence(lines[i], &endsSequence, &error), error);

        if (startsSequence) {
            const ElfImage::Section *section
                = m_image.sectionAt(static_cast<std::uint32_t>(address));
            skipSequence = !section || !section->executable; // discarded by the linker
        }
        startsSequence = endsSequence;
        if (skipSequence) {
            continue;
        }

        LineRow row{.address = static_cast<std::uint32_t>(address)};
        if (!endsSequence) {
            Dwarf_Unsigned lineNumber = 0;
            Dwarf_Unsigned fileNumber = 0;
            Dwarf_Bool isStatement = false;
            check(dwarf_lineno(lines[i], &lineNumber, &error), error);
            check(dwarf_line_srcfileno(lines[i], &fileNumber, &error), error);
            check(dwarf_linebeginstatement(lines[i], &isStatement, &error), error);

            auto file = m_unitFiles.find(fileNumber);
            if (file == m_unitFiles.end()) {
                file = m_unitFiles.emplace(fileNumber, fileIndex(lines[i])).first;
            }
            row.location = {file->second, static_cast<std::uint32_t>(lineNumber)};
            row.isStatement = isStatement;
        }
        m_rows.push_back(row);
    }
}

void DwarfReader::readFrames()
{
    constexpr Dwarf_Half LinkRegister = 14;
    Dwarf_Error error = nullptr;
    Dwarf_Cie *cies = nullptr;
    Dwarf_Fde *fdes = nullptr;
    Dwarf_Signed cieCount = 0;
    Dwarf_Signed fdeCount = 0;
    if (!check(dwarf_get_fde_list(m_debug, &cies, &cieCount, &fdes, &fdeCount, &error), error)) {
        return;
    }
    const auto release = [&](void *) {
        dwarf_dealloc_fde_cie_list(m_debug, cies, cieCount, fdes, fdeCount);
    };
    const std::unique_ptr<void, decltype(release)> list(fdes, release);

    struct Rule
    {
        bool isOffset = false;
        Dwarf_Unsigned hasOffset = 0;
        Dwarf_Unsigned reg = 0;
        Dwarf_Signed offset = 0;
        Dwarf_Addr row = 0;
        Dwarf_Bool hasMore = false;
        Dwarf_Addr next = 0;
    };
    for (Dwarf_Signed i = 0; i < fdeCount; ++i) {
        Dwarf_Addr begin = 0;
        Dwarf_Unsigned size = 0;
        Dwarf_Unsigned byteCount = 0;
        Dwarf_Small *bytes = nullptr;
        Dwarf_Off offset = 0;
        Dwarf_Signed cie = 0;
        check(dwarf_get_fde_range(fdes[i], &begin, &size, &bytes, &byteCount, &offset, &cie,
                                  &offset, &error),
              error);
        const ElfImage::Section *section = m_image.sectionAt(static_cast<std::uint32_t>(begin));
        if (!section || !section->executable || size == 0) {
            continue; // discarded by the linker
        }
        const auto ruleOf = [&](Dwarf_Half column, Dwarf_Addr address) {
            Rule rule;
            Dwarf_Small type = 0;
            Dwarf_Block block{};
            const int result = column == DW_FRAME_CFA_COL3
                ? dwarf_get_fde_info_for_cfa_reg3_c(fdes[i], address, &type, &rule.hasOffset,
                                                    &rule.reg, &rule.offset, &block, &rule.row,
                                                    &rule.hasMore, &rule.next, &error)
                : dwarf_get_fde_info_for_reg3_c(fdes[i], column, address, &type, &rule.hasOffset,
                                                &rule.reg, &rule.offset, &block, &rule.row,
                                                &rule.hasMore, &rule.next, &error);
            check(result, error);
            rule.isOffset = type == DW_EXPR_OFFSET;
            return rule;
        };
        const Dwarf_Addr end = begin + size;
        for (Dwarf_Addr address = begin; address < end;) {
            const Rule base = ruleOf(DW_FRAME_CFA_COL3, address);
            const Rule link = ruleOf(LinkRegister, address);
            FrameRow row{.address = static_cast<std::uint32_t>(address),
                         .startsFunction = address == begin,
                         .baseRegister = static_cast<std::uint32_t>(base.reg),
                         .baseOffset = static_cast<std::int32_t>(base.offset)};
            // Saved relative to the base, or not saved yet. Anything else, such
            // as an expression, is only in hand written code.
            if (link.isOffset && link.hasOffset) {
                row.returnOffset = static_cast<std::int32_t>(link.offset);
            }
            const bool isInRegister = link.isOffset && !link.hasOffset
                && (link.reg == LinkRegister || link.reg == DW_FRAME_SAME_VAL
                    || link.reg == DW_FRAME_UNDEFINED_VAL);
            row.isKnown = base.isOffset && base.reg < 16 && (row.returnOffset || isInRegister);
            m_frames.push_back(row);
            // The next row of the table, whichever of both changes.
            if (!base.hasMore || base.next <= address) {
                break;
            }
            address = base.next;
        }
        m_frames.push_back({.address = static_cast<std::uint32_t>(end)});
    }
}

std::uint32_t DwarfReader::fileIndex(Dwarf_Line line)
{
    Dwarf_Error error = nullptr;
    char *rawPath = nullptr;
    std::string path;
    if (check(dwarf_linesrc(line, &rawPath, &error), error)) {
        path = normalizePath(rawPath);
        dwarf_dealloc(m_debug, rawPath, DW_DLA_STRING);
    }
    const auto [it, added]
        = m_fileIndexes.emplace(path, static_cast<std::uint32_t>(m_files.size()));
    if (added) {
        m_files.push_back(path);
    }
    return it->second;
}

ElfParseResult failure(ElfError error, std::string detail = {})
{
    return {.symbols = nullptr, .error = error, .detail = std::move(detail)};
}

} // namespace

ElfParseResult ElfSymbolParser::parse(const std::filesystem::path &path)
{
    ElfImage image;
    {
        std::ifstream stream(path, std::ios::binary);
        if (!stream) {
            return failure(ElfError::CannotOpen);
        }
        switch (image.read(stream)) {
        case ElfImage::Status::Ok:
            break;
        case ElfImage::Status::NotElf:
            return failure(ElfError::NotElf);
        case ElfImage::Status::Unsupported:
            return failure(ElfError::Unsupported);
        case ElfImage::Status::Truncated:
            return failure(ElfError::Corrupt, "section table is incomplete");
        }
    }

    const PlatformFile file(path);
    if (!file.isOpen()) {
        return failure(ElfError::CannotOpen);
    }
    try {
        DwarfReader reader(file.descriptor(), image);
        std::shared_ptr<const ElfSymbols> symbols = reader.read();
        return symbols ? ElfParseResult{.symbols = std::move(symbols)}
                       : failure(ElfError::NoDebugInfo);
    } catch (const DwarfFailure &error) {
        return failure(ElfError::Corrupt, error.what());
    }
}
