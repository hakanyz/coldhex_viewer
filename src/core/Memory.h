#ifndef COLDHEX_CORE_MEMORY_H
#define COLDHEX_CORE_MEMORY_H

#include "core/IProbe.h"

#include <cstdint>
#include <vector>

struct MemoryRange
{
    std::uint32_t address = 0;
    std::uint32_t size = 0;

    bool operator==(const MemoryRange &) const = default;
};

// Memory the program uses, as described by the .elf file.
struct MemoryRegion
{
    MemoryRange range{};
    // Initial content; empty for memory that starts at zero.
    std::vector<std::uint8_t> data{};
};

// The result of reading one range from the target.
struct MemoryBlock
{
    std::uint32_t address = 0;
    ProbeStatus status = ProbeStatus::Ok;
    std::vector<std::uint8_t> bytes{}; // empty unless status is Ok
};

// Joins the ranges into as few word-aligned blocks as possible. A small gap is
// read along, because every separate block costs a round trip to the probe.
// The result is sorted by address and has no overlaps.
std::vector<MemoryRange> planReads(std::vector<MemoryRange> ranges);

// Finds a range inside sorted blocks; nullptr if none contains all of it.
const MemoryBlock *findBlock(const std::vector<MemoryBlock> &blocks, MemoryRange range,
                             std::uint32_t &offset);

#endif // COLDHEX_CORE_MEMORY_H
