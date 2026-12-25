#ifndef COLDHEX_CORE_IPROBE_H
#define COLDHEX_CORE_IPROBE_H

#include <cstdint>
#include <span>

enum class ProbeStatus {
    Ok,
    NotConnected, // connect() was not called or did not succeed
    CannotOpen,   // the probe is gone, in use, or access is denied
    NoTarget,     // the probe works, but no chip answers
    TargetError,  // a chip answers, but its debug port does not start
    LinkLost,     // the target stopped answering
    ProbeLost,    // the probe itself stopped answering
    TargetReset,  // the debug port started again, so the target lost its power
    Misaligned,   // the address does not match the access size
    BusFault,     // the target rejected the address
};

struct BlockRead
{
    std::uint32_t address = 0;
    std::span<std::uint32_t> words{}; // unspecified unless status is Ok
    ProbeStatus status = ProbeStatus::Ok;
    // 4, or 1 or 2 for a single register of that size. Reading such a register
    // with 32 bits would also read its neighbours, which can change them. The
    // one word then holds the value.
    std::uint32_t accessSize = 4;
};

// Access to the memory of a Cortex-M target, implemented by real probes and by
// MockProbe. Debug registers are memory mapped and use the same functions.
//
// Not thread safe: a probe is used by one thread only (the polling worker).
class IProbe
{
public:
    virtual ~IProbe() = default;

    IProbe(const IProbe &) = delete;
    IProbe &operator=(const IProbe &) = delete;

    [[nodiscard]] virtual ProbeStatus connect() = 0;
    virtual void disconnect() = 0;
    [[nodiscard]] virtual bool isConnected() const = 0;

    // Identification of the debug port, 0 if there is none.
    virtual std::uint32_t idcode() const { return 0; }

    // How many reads were damaged on the way and had to be repeated so far.
    virtual std::uint32_t repeatedReads() const { return 0; }

    // Reads consecutive words. On error the content of `words` is unspecified.
    [[nodiscard]] virtual ProbeStatus readMem32(std::uint32_t address,
                                                std::span<std::uint32_t> words) = 0;

    // Reads many places at once, which saves round trips on a real probe. An
    // address the target rejects only affects its own block. Returns something
    // else than Ok only if the connection failed.
    [[nodiscard]] virtual ProbeStatus readBlocks(std::span<BlockRead> blocks)
    {
        for (BlockRead &block : blocks) {
            const std::uint32_t start = block.address & ~(4 - block.accessSize);
            block.status = readMem32(start, block.words);
            if (block.accessSize < 4 && block.status == ProbeStatus::Ok) {
                block.words[0] = (block.words[0] >> (8 * (block.address - start)))
                    & ((1u << (8 * block.accessSize)) - 1);
            }
            if (isConnectionError(block.status)) {
                return block.status;
            }
        }
        return ProbeStatus::Ok;
    }

    // The access size matters when writing: changing a uint8_t with a 32-bit
    // write could overwrite neighbours that the running core has just updated.
    [[nodiscard]] virtual ProbeStatus writeMem8(std::uint32_t address, std::uint8_t value) = 0;
    [[nodiscard]] virtual ProbeStatus writeMem16(std::uint32_t address, std::uint16_t value) = 0;
    [[nodiscard]] virtual ProbeStatus writeMem32(std::uint32_t address, std::uint32_t value) = 0;

    static bool isConnectionError(ProbeStatus status)
    {
        return status != ProbeStatus::Ok && status != ProbeStatus::Misaligned
            && status != ProbeStatus::BusFault;
    }

protected:
    IProbe() = default;
};

#endif // COLDHEX_CORE_IPROBE_H
