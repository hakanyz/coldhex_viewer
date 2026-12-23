#ifndef COLDHEX_CORE_IPROBE_H
#define COLDHEX_CORE_IPROBE_H

#include <cstdint>
#include <span>

enum class ProbeStatus {
    Ok,
    NotConnected, // connect() was not called or did not succeed
    LinkLost,     // the probe or the target stopped answering
    Misaligned,   // the address does not match the access size
    BusFault,     // the target rejected the address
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

    // Reads consecutive words. On error the content of `words` is unspecified.
    [[nodiscard]] virtual ProbeStatus readMem32(std::uint32_t address,
                                                std::span<std::uint32_t> words) = 0;

    // The access size matters when writing: changing a uint8_t with a 32-bit
    // write could overwrite neighbours that the running core has just updated.
    [[nodiscard]] virtual ProbeStatus writeMem8(std::uint32_t address, std::uint8_t value) = 0;
    [[nodiscard]] virtual ProbeStatus writeMem16(std::uint32_t address, std::uint16_t value) = 0;
    [[nodiscard]] virtual ProbeStatus writeMem32(std::uint32_t address, std::uint32_t value) = 0;

protected:
    IProbe() = default;
};

#endif // COLDHEX_CORE_IPROBE_H
