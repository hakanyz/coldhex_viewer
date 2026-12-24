#include "core/HidTransport.h"

#include <hidapi.h>

#include <algorithm>

namespace {

constexpr int Timeout = 1000; // milliseconds
constexpr std::size_t LargestReport = 1024;

// Names and serial numbers of probes are plain ASCII in practice.
std::string narrow(const wchar_t *text)
{
    std::string result;
    for (; text && *text; ++text) {
        result += *text < 0x80 ? static_cast<char>(*text) : '?';
    }
    return result;
}

} // namespace

std::vector<ProbeInfo> HidTransport::listProbes()
{
    std::vector<ProbeInfo> probes;
    hid_device_info *devices = hid_enumerate(0, 0);
    for (const hid_device_info *device = devices; device; device = device->next) {
        // The CMSIS-DAP specification requires this text in the product name.
        std::string product = narrow(device->product_string);
        if (product.find("CMSIS-DAP") != std::string::npos) {
            probes.push_back({.kind = ProbeInfo::Kind::CmsisDapV1,
                              .vendorId = device->vendor_id,
                              .productId = device->product_id,
                              .product = std::move(product),
                              .serial = narrow(device->serial_number),
                              .path = device->path});
        }
    }
    hid_free_enumeration(devices);
    return probes;
}

HidTransport::HidTransport(std::string path)
    : m_path(std::move(path))
{
}

HidTransport::~HidTransport()
{
    close();
}

bool HidTransport::open()
{
    close();
    m_packetSize = 64;
    m_device = hid_open_path(m_path.c_str());
    if (!m_device) {
        return false;
    }
    // Drop an answer that an earlier program did not wait for.
    std::vector<std::uint8_t> old(LargestReport);
    while (hid_read_timeout(m_device, old.data(), old.size(), 0) > 0) {
    }
    return true;
}

void HidTransport::close()
{
    if (m_device) {
        hid_close(m_device);
        m_device = nullptr;
    }
}

bool HidTransport::exchange(std::span<const std::uint8_t> request,
                            std::vector<std::uint8_t> &response)
{
    if (!m_device || request.size() > m_packetSize) {
        return false;
    }
    // Report number 0, then a report of full length.
    std::vector<std::uint8_t> report(m_packetSize + 1, 0);
    std::copy(request.begin(), request.end(), report.begin() + 1);
    if (hid_write(m_device, report.data(), report.size()) < 0) {
        return false;
    }

    response.resize(LargestReport);
    const int size = hid_read_timeout(m_device, response.data(), response.size(), Timeout);
    response.resize(size > 0 ? static_cast<std::size_t>(size) : 0);
    return size > 0;
}
