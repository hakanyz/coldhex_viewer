#ifndef COLDHEX_CORE_ELFIMAGE_H
#define COLDHEX_CORE_ELFIMAGE_H

#include "core/Memory.h"
#include "core/Types.h"

#include <istream>

// The parts of the ELF file the target sees: the sections loaded to memory.
class ElfImage
{
public:
    enum class Status { Ok, NotElf, Unsupported, Truncated };

    struct Section
    {
        std::uint32_t address = 0;
        std::uint32_t size = 0;
        bool writable = false;
        bool executable = false;
        std::uint32_t fileOffset = 0;
        bool hasContent = false; // false: starts at zero, not stored in the file
        std::optional<std::uint32_t> loadAddress{}; // see MemoryRegion
    };

    Status read(std::istream &stream);

    // The section that holds an address. The linker does not remove debug info
    // of discarded functions and variables, it moves them to address 0; there
    // is no section for address 0, even when Flash starts there.
    const Section *sectionAt(std::uint32_t address) const;

    // All sections with their initial content.
    const std::vector<MemoryRegion> &regions() const { return m_regions; }

    // Empty if the file has no symbol table, or a damaged one.
    const std::vector<CodeSymbol> &codeSymbols() const { return m_codeSymbols; }

private:
    // Fills Section::loadAddress from the program headers.
    bool readLoadAddresses(std::istream &stream, std::uint32_t tableOffset,
                           std::uint16_t entryCount);
    bool readContent(std::istream &stream);
    struct Table
    {
        std::uint32_t offset = 0;
        std::uint32_t size = 0;
    };
    void readSymbols(std::istream &stream, Table symbols, Table names);

    std::vector<Section> m_sections;
    std::vector<MemoryRegion> m_regions;
    std::vector<CodeSymbol> m_codeSymbols;
};

#endif // COLDHEX_CORE_ELFIMAGE_H
