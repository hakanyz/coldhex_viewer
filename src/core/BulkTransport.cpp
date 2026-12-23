#include "core/BulkTransport.h"

#include <libusb.h>

#include <algorithm>
#include <array>
#include <functional>

namespace {

constexpr unsigned int Timeout = 1000; // milliseconds
constexpr unsigned int DrainTimeout = 5;
constexpr int MaxOldPackets = 16;

struct Candidate
{
    ProbeInfo info{};
    std::uint8_t endpointOut = 0;
    std::uint8_t endpointIn = 0;
    std::size_t endpointSize = 0;
};

std::string readString(libusb_device_handle *device, std::uint8_t index)
{
    std::array<unsigned char, 256> text{};
    const int length = index ? libusb_get_string_descriptor_ascii(device, index, text.data(),
                                                                  static_cast<int>(text.size()))
                             : 0;
    return length > 0 ? std::string(text.begin(), text.begin() + length) : std::string();
}

bool isDapInterface(const libusb_interface_descriptor &interface)
{
    // First OUT, then IN. A third endpoint is for trace data.
    return interface.bInterfaceClass == LIBUSB_CLASS_VENDOR_SPEC && interface.bNumEndpoints >= 2
        && interface.endpoint[1].wMaxPacketSize != 0
        && (interface.endpoint[0].bmAttributes & 3) == LIBUSB_TRANSFER_TYPE_BULK
        && (interface.endpoint[1].bmAttributes & 3) == LIBUSB_TRANSFER_TYPE_BULK
        && (interface.endpoint[0].bEndpointAddress & LIBUSB_ENDPOINT_IN) == 0
        && (interface.endpoint[1].bEndpointAddress & LIBUSB_ENDPOINT_IN) != 0;
}

// Calls `visit` for every CMSIS-DAP v2 interface, with the device open. The
// search ends when it returns true; the device then stays open.
void visitProbes(libusb_context *context,
                 const std::function<bool(libusb_device_handle *, const Candidate &)> &visit)
{
    libusb_device **devices = nullptr;
    const ssize_t count = libusb_get_device_list(context, &devices);
    bool done = false;
    for (ssize_t i = 0; i < count && !done; ++i) {
        libusb_device_descriptor descriptor{};
        libusb_config_descriptor *config = nullptr;
        if (libusb_get_device_descriptor(devices[i], &descriptor) != 0
            || libusb_get_active_config_descriptor(devices[i], &config) != 0) {
            continue;
        }
        for (int n = 0; n < config->bNumInterfaces && !done; ++n) {
            if (config->interface[n].num_altsetting < 1) {
                continue;
            }
            const libusb_interface_descriptor &interface = config->interface[n].altsetting[0];
            libusb_device_handle *device = nullptr;
            // Other devices are not opened, so nothing else is disturbed.
            if (!isDapInterface(interface) || libusb_open(devices[i], &device) != 0) {
                continue;
            }
            if (readString(device, interface.iInterface).find("CMSIS-DAP") != std::string::npos) {
                done = visit(device,
                             {.info = {.kind = ProbeInfo::Kind::CmsisDapV2,
                                       .vendorId = descriptor.idVendor,
                                       .productId = descriptor.idProduct,
                                       .product = readString(device, descriptor.iProduct),
                                       .serial = readString(device, descriptor.iSerialNumber),
                                       .interfaceNumber = interface.bInterfaceNumber},
                              .endpointOut = interface.endpoint[0].bEndpointAddress,
                              .endpointIn = interface.endpoint[1].bEndpointAddress,
                              .endpointSize = interface.endpoint[1].wMaxPacketSize});
            }
            if (!done) {
                libusb_close(device);
            }
        }
        libusb_free_config_descriptor(config);
    }
    if (devices) {
        libusb_free_device_list(devices, 1);
    }
}

} // namespace

std::vector<ProbeInfo> BulkTransport::listProbes()
{
    std::vector<ProbeInfo> probes;
    libusb_context *context = nullptr;
    if (libusb_init_context(&context, nullptr, 0) != 0) {
        return probes;
    }
    visitProbes(context, [&](libusb_device_handle *, const Candidate &candidate) {
        probes.push_back(candidate.info);
        return false;
    });
    libusb_exit(context);
    return probes;
}

BulkTransport::BulkTransport(ProbeInfo probe)
    : m_probe(std::move(probe))
{
}

BulkTransport::~BulkTransport()
{
    close();
}

bool BulkTransport::open()
{
    close();
    if (libusb_init_context(&m_context, nullptr, 0) != 0) {
        m_context = nullptr;
        return false;
    }
    visitProbes(m_context, [this](libusb_device_handle *device, const Candidate &candidate) {
        if (candidate.info != m_probe
            || libusb_claim_interface(device, candidate.info.interfaceNumber) != 0) {
            return false;
        }
        m_device = device;
        m_endpointOut = candidate.endpointOut;
        m_endpointIn = candidate.endpointIn;
        m_endpointSize = candidate.endpointSize;
        return true;
    });
    if (!m_device) {
        close();
        return false;
    }

    // Drop answers that an earlier program did not wait for.
    m_packetSize = m_endpointSize;
    std::vector<std::uint8_t> old(m_endpointSize);
    int size = 0;
    for (int i = 0; i < MaxOldPackets
         && libusb_bulk_transfer(m_device, m_endpointIn, old.data(), static_cast<int>(old.size()),
                                 &size, DrainTimeout) == 0;
         ++i) {
    }
    return true;
}

void BulkTransport::close()
{
    if (m_device) {
        libusb_release_interface(m_device, m_probe.interfaceNumber);
        libusb_close(m_device);
        m_device = nullptr;
    }
    if (m_context) {
        libusb_exit(m_context);
        m_context = nullptr;
    }
}

bool BulkTransport::exchange(std::span<const std::uint8_t> request,
                             std::vector<std::uint8_t> &response)
{
    if (!m_device) {
        return false;
    }
    int size = 0;
    // libusb does not change the data of an OUT transfer.
    if (libusb_bulk_transfer(m_device, m_endpointOut, const_cast<std::uint8_t *>(request.data()),
                             static_cast<int>(request.size()), &size, Timeout) != 0
        || size != static_cast<int>(request.size())) {
        return false;
    }

    // Whole endpoint packets, otherwise a long answer is an overflow error.
    const std::size_t packets
        = (std::max(m_packetSize, m_endpointSize) + m_endpointSize - 1) / m_endpointSize;
    response.resize(packets * m_endpointSize);
    const int result = libusb_bulk_transfer(m_device, m_endpointIn, response.data(),
                                            static_cast<int>(response.size()), &size, Timeout);
    response.resize(result == 0 ? static_cast<std::size_t>(size) : 0);
    return result == 0 && size > 0;
}
