#include "core/CmsisDapProbe.h"

#include <algorithm>
#include <array>

namespace {

using Ack = DapLink::Ack;

constexpr std::uint8_t ReadDp = DapLink::Read;
constexpr std::uint8_t WriteDp = 0;
constexpr std::uint8_t ReadAp = DapLink::Ap | DapLink::Read;
constexpr std::uint8_t WriteAp = DapLink::Ap;

// Debug port registers
constexpr std::uint8_t DpIdcode = 0x0;
constexpr std::uint8_t DpCtrlStat = 0x4;
constexpr std::uint8_t DpSelect = 0x8;

// Memory access port registers, in bank 0
constexpr std::uint8_t ApCsw = 0x0;
constexpr std::uint8_t ApTar = 0x4;
constexpr std::uint8_t ApDrw = 0xC;

constexpr std::uint32_t PowerUpRequest = 0x50000000; // debug and system power
constexpr std::uint32_t PowerUpAck = 0xA0000000;
constexpr int PowerUpTries = 50;

// Privileged data access as a debugger, address increment after each access.
constexpr std::uint32_t CswBase = 0x23000010;
constexpr std::uint32_t CswWord = CswBase | 2;

constexpr std::uint32_t AbortClearErrors = 0x1E;
constexpr std::uint32_t AbortTransfer = 0x01;

// ADIv5 guarantees the address increment only inside a block of 1 KB.
constexpr std::uint32_t IncrementLimit = 1024;

constexpr int ConnectTries = 3;

} // namespace

CmsisDapProbe::CmsisDapProbe(std::unique_ptr<IDapTransport> transport, std::uint32_t clockHz)
    : m_link(std::move(transport))
    , m_clockHz(clockHz)
{
}

CmsisDapProbe::~CmsisDapProbe()
{
    disconnect();
}

ProbeStatus CmsisDapProbe::connect()
{
    disconnect();
    m_opened = true; // also a half-opened probe has to be closed
    if (!m_link.open() || !m_link.startSwd(m_clockHz)) {
        disconnect();
        return ProbeStatus::CannotOpen;
    }

    ProbeStatus status = ProbeStatus::NoTarget;
    for (int i = 0; i < ConnectTries && status != ProbeStatus::Ok; ++i) {
        status = openTarget();
    }
    if (status != ProbeStatus::Ok) {
        disconnect();
        return status;
    }
    m_connected = true;
    return ProbeStatus::Ok;
}

void CmsisDapProbe::disconnect()
{
    m_connected = false;
    if (m_opened) {
        m_opened = false;
        m_link.close();
    }
}

bool CmsisDapProbe::resetLine()
{
    constexpr std::array<std::uint8_t, 7> lineReset{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    constexpr std::array<std::uint8_t, 2> jtagToSwd{0x9E, 0xE7};
    constexpr std::array<std::uint8_t, 1> idle{0x00};
    return m_link.sendSequence(lineReset) && m_link.sendSequence(jtagToSwd)
        && m_link.sendSequence(lineReset) && m_link.sendSequence(idle);
}

ProbeStatus CmsisDapProbe::openTarget()
{
    if (!resetLine()) {
        return ProbeStatus::ProbeLost;
    }
    // The first access after a line reset must be a read of IDCODE.
    DapLink::Packet packet = m_link.newPacket();
    packet.add({ReadDp | DpIdcode});
    switch (m_link.transfer(packet, m_values)) {
    case Ack::Ok:
        break;
    case Ack::LinkLost:
        return ProbeStatus::ProbeLost;
    default:
        return ProbeStatus::NoTarget;
    }
    m_idcode = m_values.at(0);
    return powerUp();
}

ProbeStatus CmsisDapProbe::powerUp()
{
    // An earlier session may have left errors behind.
    if (!m_link.writeAbort(AbortClearErrors)) {
        return ProbeStatus::ProbeLost;
    }
    DapLink::Packet request = m_link.newPacket();
    request.add({WriteDp | DpSelect, 0});
    request.add({WriteDp | DpCtrlStat, PowerUpRequest});
    if (m_link.transfer(request, m_values) != Ack::Ok) {
        return ProbeStatus::TargetError;
    }

    DapLink::Packet poll = m_link.newPacket();
    poll.add({ReadDp | DpCtrlStat});
    bool powered = false;
    for (int i = 0; i < PowerUpTries && !powered; ++i) {
        if (m_link.transfer(poll, m_values) != Ack::Ok) {
            return ProbeStatus::TargetError;
        }
        powered = (m_values.at(0) & PowerUpAck) == PowerUpAck;
    }
    if (!powered) {
        return ProbeStatus::TargetError;
    }

    DapLink::Packet setup = m_link.newPacket();
    setup.add({WriteAp | ApCsw, CswWord});
    return m_link.transfer(setup, m_values) == Ack::Ok ? ProbeStatus::Ok
                                                       : ProbeStatus::TargetError;
}

ProbeStatus CmsisDapProbe::finish(Ack ack)
{
    ProbeStatus status = ProbeStatus::Ok;
    switch (ack) {
    case Ack::Ok:
        return status;
    case Ack::Wait:
    case Ack::Fault: {
        const std::uint32_t flags
            = ack == Ack::Wait ? AbortTransfer | AbortClearErrors : AbortClearErrors;
        status = m_link.writeAbort(flags) ? checkPort() : ProbeStatus::ProbeLost;
        if (status == ProbeStatus::LinkLost) {
            status = recover(); // this answer was damaged
        }
        if (status == ProbeStatus::Ok) {
            return ProbeStatus::BusFault;
        }
        break;
    }
    case Ack::NoAnswer:
        status = ProbeStatus::LinkLost;
        break;
    case Ack::LinkLost:
        status = ProbeStatus::ProbeLost;
        break;
    }
    m_connected = false;
    return status;
}

ProbeStatus CmsisDapProbe::checkPort()
{
    const auto statusOf = [](Ack ack) {
        return ack == Ack::LinkLost ? ProbeStatus::ProbeLost : ProbeStatus::LinkLost;
    };
    DapLink::Packet check = m_link.newPacket();
    check.add({ReadDp | DpCtrlStat});
    if (const Ack ack = m_link.transfer(check, m_values); ack != Ack::Ok) {
        return statusOf(ack);
    }
    // Without debug power every access fails: the target was switched off.
    if ((m_values.at(0) & PowerUpAck) != PowerUpAck) {
        return ProbeStatus::TargetReset;
    }
    // The interrupted packet may have changed CSW.
    DapLink::Packet setup = m_link.newPacket();
    setup.add({WriteDp | DpSelect, 0});
    setup.add({WriteAp | ApCsw, CswWord});
    if (const Ack ack = m_link.transfer(setup, m_values); ack != Ack::Ok) {
        return statusOf(ack);
    }
    return ProbeStatus::Ok;
}

ProbeStatus CmsisDapProbe::recover()
{
    if (!resetLine()) {
        return ProbeStatus::ProbeLost;
    }
    DapLink::Packet packet = m_link.newPacket();
    packet.add({ReadDp | DpIdcode});
    if (const Ack ack = m_link.transfer(packet, m_values); ack != Ack::Ok) {
        return ack == Ack::LinkLost ? ProbeStatus::ProbeLost : ProbeStatus::LinkLost;
    }
    if (m_values.at(0) != m_idcode) {
        return ProbeStatus::LinkLost;
    }
    if (!m_link.writeAbort(AbortClearErrors)) {
        return ProbeStatus::ProbeLost;
    }
    const ProbeStatus status = checkPort();
    if (status == ProbeStatus::Ok) {
        ++m_repeatedReads;
    }
    return status;
}

ProbeStatus CmsisDapProbe::transferReads(const DapLink::Packet &packet)
{
    Ack ack = m_link.transfer(packet, m_values);
    if (ack == Ack::NoAnswer) {
        if (const ProbeStatus status = recover(); status != ProbeStatus::Ok) {
            m_connected = false;
            return status;
        }
        ack = m_link.transfer(packet, m_values);
    }
    return finish(ack);
}

ProbeStatus CmsisDapProbe::readMem32(std::uint32_t address, std::span<std::uint32_t> words)
{
    BlockRead block{.address = address, .words = words};
    const ProbeStatus status = readBlocks({&block, 1});
    return status == ProbeStatus::Ok ? block.status : status;
}

ProbeStatus CmsisDapProbe::readBlocks(std::span<BlockRead> blocks)
{
    if (!m_connected) {
        return ProbeStatus::NotConnected;
    }
    for (BlockRead &block : blocks) {
        block.status = block.address % block.accessSize == 0 ? ProbeStatus::Ok
                                                             : ProbeStatus::Misaligned;
    }

    struct Position
    {
        std::size_t block = 0;
        std::size_t word = 0;
    };
    Position position;
    std::size_t singleUntil = 0; // up to here, only one block per packet

    while (position.block < blocks.size()) {
        const Position start = position;
        const bool single = start.block < singleUntil;
        DapLink::Packet packet = m_link.newPacket();
        struct Target
        {
            std::uint32_t *word;
            std::uint32_t shift = 0;
            std::uint32_t mask = 0xFFFFFFFF;
        };
        std::vector<Target> targets;

        while (position.block < blocks.size() && !(single && position.block != start.block)) {
            BlockRead &block = blocks[position.block];
            if (block.status != ProbeStatus::Ok || position.word == block.words.size()) {
                position = {position.block + 1, 0};
                continue;
            }
            if (block.accessSize != 4) {
                if (!packet.hasRoom(3, 1)) {
                    break;
                }
                // The value comes in the byte lanes that match the address.
                packet.add({WriteAp | ApCsw, CswBase | (block.accessSize / 2)});
                packet.add({WriteAp | ApTar, block.address});
                packet.add({ReadAp | ApDrw});
                packet.add({WriteAp | ApCsw, CswWord});
                targets.push_back({&block.words[0], 8 * (block.address % 4),
                                   (1u << (8 * block.accessSize)) - 1});
                position.word = block.words.size();
                continue;
            }
            const auto address
                = static_cast<std::uint32_t>(block.address + position.word * 4);
            const std::size_t count
                = std::min({packet.readsLeftAfterWrite(), block.words.size() - position.word,
                            std::size_t{(IncrementLimit - address % IncrementLimit) / 4}});
            if (count == 0) {
                break; // the packet is full
            }
            packet.add({WriteAp | ApTar, address});
            for (std::size_t i = 0; i < count; ++i) {
                packet.add({ReadAp | ApDrw});
                targets.push_back({&block.words[position.word + i]});
            }
            position.word += count;
        }
        if (targets.empty()) {
            continue;
        }

        const ProbeStatus status = transferReads(packet);
        if (isConnectionError(status)) {
            return status;
        }
        if (status == ProbeStatus::Ok) {
            for (std::size_t i = 0; i < targets.size(); ++i) {
                *targets[i].word = (m_values[i] >> targets[i].shift) & targets[i].mask;
            }
            continue;
        }

        // The debug port reports a failed access one or more transfers later,
        // so with several blocks in the packet the bad one is not known. Read
        // these blocks again, each in packets of its own.
        const std::size_t last = position.word == 0 ? position.block : position.block + 1;
        if (single || last - start.block <= 1) {
            blocks[start.block].status = ProbeStatus::BusFault;
            position = {start.block + 1, 0};
        } else {
            singleUntil = last;
            position = start;
        }
    }
    return ProbeStatus::Ok;
}

ProbeStatus CmsisDapProbe::writeMem8(std::uint32_t address, std::uint8_t value)
{
    return write(address, value, 1);
}

ProbeStatus CmsisDapProbe::writeMem16(std::uint32_t address, std::uint16_t value)
{
    return write(address, value, 2);
}

ProbeStatus CmsisDapProbe::writeMem32(std::uint32_t address, std::uint32_t value)
{
    return write(address, value, 4);
}

ProbeStatus CmsisDapProbe::write(std::uint32_t address, std::uint32_t value, std::uint32_t size)
{
    if (!m_connected) {
        return ProbeStatus::NotConnected;
    }
    if (address % size != 0) {
        return ProbeStatus::Misaligned;
    }
    // Small values go to the byte lanes that match the address.
    const std::uint32_t data = value << (8 * (address % 4));

    DapLink::Packet packet = m_link.newPacket();
    if (size != 4) {
        packet.add({WriteAp | ApCsw, CswBase | (size / 2)});
    }
    packet.add({WriteAp | ApTar, address});
    packet.add({WriteAp | ApDrw, data});
    if (size != 4) {
        packet.add({WriteAp | ApCsw, CswWord});
    }
    return finish(m_link.transfer(packet, m_values));
}
