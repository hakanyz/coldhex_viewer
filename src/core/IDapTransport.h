#ifndef COLDHEX_CORE_IDAPTRANSPORT_H
#define COLDHEX_CORE_IDAPTRANSPORT_H

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Carries CMSIS-DAP packets over USB: one request, then one response.
class IDapTransport
{
public:
    virtual ~IDapTransport() = default;

    IDapTransport(const IDapTransport &) = delete;
    IDapTransport &operator=(const IDapTransport &) = delete;

    [[nodiscard]] virtual bool open() = 0;
    virtual void close() = 0;

    // The size the probe reported. Until then small packets are used.
    virtual void setPacketSize(std::size_t size) = 0;

    // The response may be longer than what the probe wrote, padded with zeros.
    [[nodiscard]] virtual bool exchange(std::span<const std::uint8_t> request,
                                        std::vector<std::uint8_t> &response) = 0;

protected:
    IDapTransport() = default;
};

#endif // COLDHEX_CORE_IDAPTRANSPORT_H
