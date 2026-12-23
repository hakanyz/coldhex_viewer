#ifndef COLDHEX_CORE_PROBELIST_H
#define COLDHEX_CORE_PROBELIST_H

#include "core/IDapTransport.h"

#include <memory>
#include <string>

// A debug probe found on USB.
struct ProbeInfo
{
    enum class Kind {
        CmsisDapV1, // HID
        CmsisDapV2, // bulk endpoints, faster
    };

    Kind kind = Kind::CmsisDapV1;
    std::uint16_t vendorId = 0;
    std::uint16_t productId = 0;
    std::string product{};
    std::string serial{};
    std::string path{};     // v1: name of the HID device
    int interfaceNumber = 0; // v2

    bool operator==(const ProbeInfo &) const = default;
};

// Searches USB. A probe that offers both versions is listed once, as v2.
std::vector<ProbeInfo> listProbes();

std::unique_ptr<IDapTransport> createTransport(const ProbeInfo &probe);

#endif // COLDHEX_CORE_PROBELIST_H
