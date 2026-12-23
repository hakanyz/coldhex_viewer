#ifndef COLDHEX_CORE_ELFIMAGE_H
#define COLDHEX_CORE_ELFIMAGE_H

#include <cstdint>
#include <istream>
#include <optional>
#include <vector>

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
    };

    Status read(std::istream &stream);

    // The section that holds an address. The linker does not remove debug info
    // of discarded functions and variables, it moves them to address 0; there
    // is no section for address 0, even when Flash starts there.
    const Section *sectionAt(std::uint32_t address) const;

private:
    std::vector<Section> m_sections;
};

#endif // COLDHEX_CORE_ELFIMAGE_H
