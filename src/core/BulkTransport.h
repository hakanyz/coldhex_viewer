#ifndef COLDHEX_CORE_BULKTRANSPORT_H
#define COLDHEX_CORE_BULKTRANSPORT_H

#include "core/ProbeList.h"

struct libusb_context;
struct libusb_device_handle;

// CMSIS-DAP v2: packets go through two bulk endpoints.
class BulkTransport final : public IDapTransport
{
public:
    static std::vector<ProbeInfo> listProbes();

    explicit BulkTransport(ProbeInfo probe);
    ~BulkTransport() override;

    bool open() override;
    void close() override;
    void setPacketSize(std::size_t size) override { m_packetSize = size; }
    bool exchange(std::span<const std::uint8_t> request,
                  std::vector<std::uint8_t> &response) override;

private:
    ProbeInfo m_probe;
    libusb_context *m_context = nullptr;
    libusb_device_handle *m_device = nullptr;
    std::uint8_t m_endpointOut = 0;
    std::uint8_t m_endpointIn = 0;
    std::size_t m_endpointSize = 64;
    std::size_t m_packetSize = 64;
};

#endif // COLDHEX_CORE_BULKTRANSPORT_H
