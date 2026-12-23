#ifndef COLDHEX_CORE_HIDTRANSPORT_H
#define COLDHEX_CORE_HIDTRANSPORT_H

#include "core/ProbeList.h"

struct hid_device_;

// CMSIS-DAP v1: packets are HID reports.
class HidTransport final : public IDapTransport
{
public:
    static std::vector<ProbeInfo> listProbes();

    explicit HidTransport(std::string path);
    ~HidTransport() override;

    bool open() override;
    void close() override;
    void setPacketSize(std::size_t size) override { m_packetSize = size; }
    bool exchange(std::span<const std::uint8_t> request,
                  std::vector<std::uint8_t> &response) override;

private:
    std::string m_path;
    hid_device_ *m_device = nullptr;
    std::size_t m_packetSize = 64;
};

#endif // COLDHEX_CORE_HIDTRANSPORT_H
