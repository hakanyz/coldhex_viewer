#include "core/ElfImage.h"

#include <array>
#include <cstring>

namespace {

constexpr std::size_t HeaderSize = 52;
constexpr std::size_t SectionHeaderSize = 40;
constexpr std::size_t ProgramHeaderSize = 32;

constexpr std::uint8_t Class32 = 1;
constexpr std::uint8_t LittleEndian = 1;
constexpr std::uint16_t TypeExecutable = 2;
constexpr std::uint16_t MachineArm = 40;

constexpr std::uint32_t TypeSymbolTable = 2;
constexpr std::uint32_t TypeNoBits = 8;
constexpr std::size_t SymbolSize = 16;
constexpr std::uint8_t SymbolIsFunction = 2;
constexpr std::uint32_t SegmentTypeLoad = 1;

constexpr std::uint32_t FlagWrite = 0x1;
constexpr std::uint32_t FlagAlloc = 0x2;
constexpr std::uint32_t FlagExec = 0x4;

std::uint16_t get16(const std::uint8_t *data)
{
    return static_cast<std::uint16_t>(data[0] | (data[1] << 8));
}

std::uint32_t get32(const std::uint8_t *data)
{
    return get16(data) | (std::uint32_t{get16(data + 2)} << 16);
}

template<std::size_t Size>
bool readBytes(std::istream &stream, std::array<std::uint8_t, Size> &bytes)
{
    stream.read(reinterpret_cast<char *>(bytes.data()), Size);
    return stream.good();
}

} // namespace

ElfImage::Status ElfImage::read(std::istream &stream)
{
    m_sections.clear();
    m_regions.clear();
    m_codeSymbols.clear();

    std::array<std::uint8_t, HeaderSize> header{};
    if (!readBytes(stream, header) || std::memcmp(header.data(), "\x7f" "ELF", 4) != 0) {
        return Status::NotElf;
    }
    if (header[4] != Class32 || header[5] != LittleEndian
        || get16(&header[16]) != TypeExecutable || get16(&header[18]) != MachineArm) {
        return Status::Unsupported;
    }

    const std::uint32_t tableOffset = get32(&header[32]);
    const std::uint16_t entrySize = get16(&header[46]);
    const std::uint16_t entryCount = get16(&header[48]);
    if (entrySize != SectionHeaderSize) {
        return Status::Truncated;
    }

    // The table is at the end of the file, so a partly written file fails here.
    std::vector<Table> tables; // of all sections
    std::optional<std::pair<Table, std::uint32_t>> symbols; // and the section with their names
    stream.seekg(tableOffset);
    for (std::uint16_t i = 0; i < entryCount; ++i) {
        std::array<std::uint8_t, SectionHeaderSize> entry{};
        if (!readBytes(stream, entry)) {
            return Status::Truncated;
        }
        const std::uint32_t flags = get32(&entry[8]);
        const std::uint32_t size = get32(&entry[20]);
        tables.push_back({get32(&entry[16]), size});
        if (get32(&entry[4]) == TypeSymbolTable) {
            symbols = {tables.back(), get32(&entry[24])};
        }
        if ((flags & FlagAlloc) && size != 0) {
            m_sections.push_back({.address = get32(&entry[12]),
                                  .size = size,
                                  .writable = (flags & FlagWrite) != 0,
                                  .executable = (flags & FlagExec) != 0,
                                  .fileOffset = get32(&entry[16]),
                                  .hasContent = get32(&entry[4]) != TypeNoBits});
        }
    }
    const std::uint16_t segmentCount = get16(&header[44]);
    if (segmentCount != 0
        && (get16(&header[42]) != ProgramHeaderSize
            || !readLoadAddresses(stream, get32(&header[28]), segmentCount))) {
        return Status::Truncated;
    }
    if (!readContent(stream)) {
        return Status::Truncated;
    }
    if (symbols && symbols->second < tables.size()) {
        readSymbols(stream, symbols->first, tables[symbols->second]);
    }
    return Status::Ok;
}

bool ElfImage::readLoadAddresses(std::istream &stream, std::uint32_t tableOffset,
                                 std::uint16_t entryCount)
{
    stream.seekg(tableOffset);
    for (std::uint16_t i = 0; i < entryCount; ++i) {
        std::array<std::uint8_t, ProgramHeaderSize> entry{};
        if (!readBytes(stream, entry)) {
            return false;
        }
        if (get32(&entry[0]) != SegmentTypeLoad) {
            continue;
        }
        const std::uint32_t fileOffset = get32(&entry[4]);
        const std::uint32_t physicalAddress = get32(&entry[12]);
        const std::uint32_t fileSize = get32(&entry[16]);
        for (Section &section : m_sections) {
            if (section.hasContent && section.fileOffset >= fileOffset
                && std::uint64_t{section.fileOffset} + section.size
                    <= std::uint64_t{fileOffset} + fileSize) {
                section.loadAddress = physicalAddress + (section.fileOffset - fileOffset);
            }
        }
    }
    return true;
}

bool ElfImage::readContent(std::istream &stream)
{
    stream.seekg(0, std::ios::end);
    const auto fileSize = static_cast<std::uint64_t>(stream.tellg());

    for (const Section &section : m_sections) {
        MemoryRegion region{.range = {section.address, section.size},
                            .loadAddress = section.loadAddress,
                            .isExecutable = section.executable};
        if (section.hasContent) {
            // Checked first: a damaged size must not allocate gigabytes.
            if (std::uint64_t{section.fileOffset} + section.size > fileSize) {
                return false;
            }
            region.data.resize(section.size);
            stream.seekg(section.fileOffset);
            stream.read(reinterpret_cast<char *>(region.data.data()), section.size);
            if (!stream) {
                return false;
            }
        }
        m_regions.push_back(std::move(region));
    }
    return true;
}

void ElfImage::readSymbols(std::istream &stream, Table symbols, Table names)
{
    stream.clear();
    stream.seekg(0, std::ios::end);
    const auto fileSize = static_cast<std::uint64_t>(stream.tellg());
    const auto load = [&](Table table) {
        std::vector<char> bytes;
        if (std::uint64_t{table.offset} + table.size <= fileSize) {
            bytes.resize(table.size);
            stream.seekg(table.offset);
            stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        return bytes;
    };
    const std::vector<char> entries = load(symbols);
    std::vector<char> texts = load(names);
    texts.push_back(0); // the last one always ends
    for (std::size_t i = 0; i + SymbolSize <= entries.size(); i += SymbolSize) {
        const auto *entry = reinterpret_cast<const std::uint8_t *>(&entries[i]);
        const std::uint32_t nameOffset = get32(entry);
        // Bit 0 tells that a function is Thumb code.
        const std::uint32_t address = get32(entry + 4) & ~1u;
        const Section *section = sectionAt(address);
        if (nameOffset >= texts.size() || !section || !section->executable) {
            continue;
        }
        const std::string_view name = &texts[nameOffset];
        // The compiler marks what is code and data, for example "$d" or "$d.12".
        if (name.starts_with("$t")) {
            m_codeSymbols.push_back({address, CodeSymbol::Kind::Code});
        } else if (name.starts_with("$d")) {
            m_codeSymbols.push_back({address, CodeSymbol::Kind::Data});
        } else if ((entry[12] & 0xF) == SymbolIsFunction && !name.empty()) {
            m_codeSymbols.push_back({address, CodeSymbol::Kind::Function, std::string(name),
                                     get32(entry + 8)});
        }
    }
}

const ElfImage::Section *ElfImage::sectionAt(std::uint32_t address) const
{
    if (address == 0) {
        return nullptr;
    }
    for (const Section &section : m_sections) {
        if (address >= section.address && address - section.address < section.size) {
            return &section;
        }
    }
    return nullptr;
}
