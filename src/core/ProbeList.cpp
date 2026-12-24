#include "core/ProbeList.h"

#include "core/BulkTransport.h"
#include "core/HidTransport.h"

#include <algorithm>

std::vector<ProbeInfo> listProbes()
{
    std::vector<ProbeInfo> probes = BulkTransport::listProbes();
    const std::size_t bulkCount = probes.size();
    for (ProbeInfo &hid : HidTransport::listProbes()) {
        const auto end = probes.begin() + static_cast<std::ptrdiff_t>(bulkCount);
        const bool known = std::any_of(probes.begin(), end, [&](const ProbeInfo &bulk) {
            return bulk.vendorId == hid.vendorId && bulk.productId == hid.productId
                && bulk.serial == hid.serial;
        });
        if (!known) {
            probes.push_back(std::move(hid));
        }
    }
    return probes;
}

std::unique_ptr<IDapTransport> createTransport(const ProbeInfo &probe)
{
    if (probe.kind == ProbeInfo::Kind::CmsisDapV2) {
        return std::make_unique<BulkTransport>(probe);
    }
    return std::make_unique<HidTransport>(probe.path);
}
