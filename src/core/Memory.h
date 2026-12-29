#ifndef COLDHEX_CORE_MEMORY_H
#define COLDHEX_CORE_MEMORY_H

#include "core/IProbe.h"

#include <cstdint>
#include <optional>
#include <vector>

struct MemoryRange
{
    std::uint32_t address = 0;
    std::uint32_t size = 0;
    std::uint32_t accessSize = 4; // see BlockRead

    bool operator==(const MemoryRange &) const = default;
};

// Memory the program uses, as described by the .elf file.
struct MemoryRegion
{
    MemoryRange range{};
    // Initial content; empty for memory that starts at zero.
    std::vector<std::uint8_t> data{};
    // Where the content is programmed. Differs from `range` for variables: their
    // initial values are in Flash and copied to RAM at startup.
    std::optional<std::uint32_t> loadAddress{};
    bool isExecutable = false;
};

// The result of reading one range from the target.
struct MemoryBlock
{
    std::uint32_t address = 0;
    ProbeStatus status = ProbeStatus::Ok;
    std::vector<std::uint8_t> bytes{}; // empty unless status is Ok
};

// Joins the ranges into as few word-aligned blocks as possible. A small gap is
// read along, because every separate block costs a round trip to the probe. But
// never between registers, where reading can change something. The result is
// sorted by address; only single registers of 1 or 2 bytes may overlap others.
std::vector<MemoryRange> planReads(std::vector<MemoryRange> ranges);

// What a programmer writes to the internal Flash: only regions with content, each
// at its load address.
std::vector<MemoryRegion> flashContent(const std::vector<MemoryRegion> &regions);

// Finds a range inside sorted blocks; nullptr if none contains all of it.
const MemoryBlock *findBlock(const std::vector<MemoryBlock> &blocks, MemoryRange range,
                             std::uint32_t &offset);

#endif // COLDHEX_CORE_MEMORY_H
