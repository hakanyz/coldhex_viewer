#include "core/DapLink.h"

#include <algorithm>

namespace {

enum Command : std::uint8_t {
    Info = 0x00,
    HostStatus = 0x01,
    Connect = 0x02,
    Disconnect = 0x03,
    TransferConfigure = 0x04,
    TransferRegisters = 0x05,
    WriteAbort = 0x08,
    SwjClock = 0x11,
    SwjSequence = 0x12,
    SwdConfigure = 0x13,
};

constexpr std::uint8_t InfoPacketSize = 0xFF;
constexpr std::uint8_t PortSwd = 1;
constexpr std::uint8_t LedConnect = 0;

constexpr std::size_t SmallestPacket = 64;
constexpr std::size_t LargestPacket = 1024;
constexpr std::size_t MaxTransfers = 255; // the count is one byte

constexpr std::uint8_t IdleCycles = 2;
constexpr std::uint16_t WaitRetries = 100;

void append32(std::vector<std::uint8_t> &bytes, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

} // namespace

bool DapLink::Packet::add(Transfer transfer)
{
    const bool isRead = (transfer.request & Read) != 0;
    const std::size_t request = m_requestSize + (isRead ? 1 : 5);
    const std::size_t response = m_responseSize + (isRead ? 4 : 0);
    if (request > m_packetSize || response > m_packetSize || m_transfers.size() >= MaxTransfers) {
        return false;
    }
    m_requestSize = request;
    m_responseSize = response;
    m_transfers.push_back(transfer);
    return true;
}

bool DapLink::Packet::hasRoom(std::size_t writes, std::size_t reads) const
{
    return m_requestSize + 5 * writes + reads <= m_packetSize
        && m_responseSize + 4 * reads <= m_packetSize
        && m_transfers.size() + writes + reads <= MaxTransfers;
}

std::size_t DapLink::Packet::readsLeftAfterWrite() const
{
    if (m_requestSize + 5 >= m_packetSize || m_transfers.size() + 1 >= MaxTransfers) {
        return 0;
    }
    return std::min({m_packetSize - m_requestSize - 5, (m_packetSize - m_responseSize) / 4,
                     MaxTransfers - m_transfers.size() - 1});
}

DapLink::DapLink(std::unique_ptr<IDapTransport> transport)
    : m_transport(std::move(transport))
{
}

bool DapLink::open()
{
    if (!m_transport->open()) {
        return false;
    }
    m_packetSize = SmallestPacket;
    const auto info = command({Info, InfoPacketSize});
    if (!info) {
        return false;
    }
    if (info->size() >= 3 && info->at(0) == 2) {
        const std::size_t size = info->at(1) | (info->at(2) << 8);
        m_packetSize = std::clamp(size, SmallestPacket, LargestPacket);
    }
    m_transport->setPacketSize(m_packetSize);
    return true;
}

bool DapLink::startSwd(std::uint32_t clockHz)
{
    const auto port = command({Connect, PortSwd});
    if (!port || port->empty() || port->front() != PortSwd) {
        return false;
    }
    std::vector<std::uint8_t> clock{SwjClock};
    append32(clock, clockHz);
    if (!simpleCommand(std::move(clock)) || !simpleCommand({SwdConfigure, 0})
        || !simpleCommand({TransferConfigure, IdleCycles, WaitRetries & 0xFF, WaitRetries >> 8,
                           0, 0})) {
        return false;
    }
    (void)command({HostStatus, LedConnect, 1}); // probes without a LED may refuse
    return true;
}

void DapLink::close()
{
    (void)command({HostStatus, LedConnect, 0});
    (void)command({Disconnect});
    m_transport->close();
}

bool DapLink::sendSequence(std::span<const std::uint8_t> bytes)
{
    std::vector<std::uint8_t> request{SwjSequence, static_cast<std::uint8_t>(bytes.size() * 8)};
    request.insert(request.end(), bytes.begin(), bytes.end());
    return simpleCommand(std::move(request));
}

DapLink::Ack DapLink::transfer(const Packet &packet, std::vector<std::uint32_t> &values)
{
    std::vector<std::uint8_t> request{TransferRegisters, 0,
                                      static_cast<std::uint8_t>(packet.transfers().size())};
    std::size_t reads = 0;
    for (const Transfer &transfer : packet.transfers()) {
        request.push_back(transfer.request);
        if (transfer.request & Read) {
            ++reads;
        } else {
            append32(request, transfer.data);
        }
    }

    const auto response = command(std::move(request));
    if (!response || response->size() < 2) {
        return Ack::LinkLost;
    }
    switch (response->at(1)) {
    case 1:
        break;
    case 2:
        return Ack::Wait;
    case 4:
        return Ack::Fault;
    default:
        return Ack::NoAnswer;
    }
    if (response->at(0) != packet.transfers().size() || response->size() < 2 + reads * 4) {
        return Ack::LinkLost;
    }
    values.clear();
    for (std::size_t i = 0; i < reads; ++i) {
        const std::uint8_t *data = &(*response)[2 + i * 4];
        values.push_back(data[0] | (data[1] << 8) | (data[2] << 16)
                         | (std::uint32_t{data[3]} << 24));
    }
    return Ack::Ok;
}

bool DapLink::writeAbort(std::uint32_t flags)
{
    std::vector<std::uint8_t> request{WriteAbort, 0};
    append32(request, flags);
    return simpleCommand(std::move(request));
}

std::optional<std::vector<std::uint8_t>> DapLink::command(std::vector<std::uint8_t> request)
{
    std::vector<std::uint8_t> response;
    if (!m_transport->exchange(request, response) || response.empty()
        || response.front() != request.front()) {
        return std::nullopt;
    }
    response.erase(response.begin());
    return response;
}

bool DapLink::simpleCommand(std::vector<std::uint8_t> request)
{
    const auto response = command(std::move(request));
    return response && !response->empty() && response->front() == 0;
}
