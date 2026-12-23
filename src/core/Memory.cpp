#include "core/Memory.h"

#include <algorithm>

namespace {

// Four words take less time to transfer than starting another block.
constexpr std::uint64_t MaxGap = 16;

} // namespace

std::vector<MemoryRange> planReads(std::vector<MemoryRange> ranges)
{
    std::sort(ranges.begin(), ranges.end(),
              [](const MemoryRange &a, const MemoryRange &b) { return a.address < b.address; });

    std::vector<MemoryRange> result;
    for (const MemoryRange &range : ranges) {
        if (range.size == 0) {
            continue;
        }
        const std::uint32_t start = range.address & ~3u;
        const std::uint64_t end = (std::uint64_t{range.address} + range.size + 3) & ~std::uint64_t{3};
        if (end > UINT32_MAX) {
            continue;
        }
        if (!result.empty()) {
            MemoryRange &last = result.back();
            const std::uint64_t lastEnd = std::uint64_t{last.address} + last.size;
            if (start <= lastEnd + MaxGap) {
                last.size = static_cast<std::uint32_t>(std::max(lastEnd, end) - last.address);
                continue;
            }
        }
        result.push_back({start, static_cast<std::uint32_t>(end - start)});
    }
    return result;
}

const MemoryBlock *findBlock(const std::vector<MemoryBlock> &blocks, MemoryRange range,
                             std::uint32_t &offset)
{
    auto it = std::upper_bound(
        blocks.begin(), blocks.end(), range.address,
        [](std::uint32_t address, const MemoryBlock &block) { return address < block.address; });
    if (it == blocks.begin()) {
        return nullptr;
    }
    --it;
    offset = range.address - it->address;
    if (it->status == ProbeStatus::Ok
        && std::uint64_t{offset} + range.size > it->bytes.size()) {
        return nullptr;
    }
    return &*it;
}
