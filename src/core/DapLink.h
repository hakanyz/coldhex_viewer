#ifndef COLDHEX_CORE_DAPLINK_H
#define COLDHEX_CORE_DAPLINK_H

#include "core/IDapTransport.h"

#include <memory>
#include <optional>

// The CMSIS-DAP commands needed to talk SWD.
class DapLink
{
public:
    enum class Ack {
        Ok,
        Wait,     // the target stayed busy during all retries
        Fault,    // an earlier access failed; the error flag must be cleared
        NoAnswer, // no target, or a disturbed line
        LinkLost, // the probe itself does not answer
    };

    // One access to a register of the debug port (DP) or access port (AP).
    struct Transfer
    {
        std::uint8_t request = 0;
        std::uint32_t data = 0; // writes only
    };
    static constexpr std::uint8_t Ap = 1u << 0; // otherwise DP
    static constexpr std::uint8_t Read = 1u << 1; // otherwise write
    // Combine with the register address: 0x0, 0x4, 0x8 or 0xC.

    // Collects transfers as long as they fit into one USB packet.
    class Packet
    {
    public:
        explicit Packet(std::size_t packetSize)
            : m_packetSize(packetSize)
        {
        }
        bool add(Transfer transfer);
        // Whether these transfers still fit.
        bool hasRoom(std::size_t writes, std::size_t reads) const;
        // Number of reads that still fit after one more write.
        std::size_t readsLeftAfterWrite() const;
        std::span<const Transfer> transfers() const { return m_transfers; }

    private:
        std::size_t m_packetSize;
        std::size_t m_requestSize = 3;
        std::size_t m_responseSize = 3;
        std::vector<Transfer> m_transfers;
    };

    explicit DapLink(std::unique_ptr<IDapTransport> transport);

    // Opens the probe and asks for its limits.
    [[nodiscard]] bool open();
    // Switches the probe to SWD. False if it does not support it.
    [[nodiscard]] bool startSwd(std::uint32_t clockHz);
    void close();

    Packet newPacket() const { return Packet(m_packetSize); }

    // Sends bits on SWDIO, least significant bit first.
    [[nodiscard]] bool sendSequence(std::span<const std::uint8_t> bytes);

    // On Ok, `values` holds the result of every read, in order.
    Ack transfer(const Packet &packet, std::vector<std::uint32_t> &values);

    // Works also while the debug port rejects everything else.
    [[nodiscard]] bool writeAbort(std::uint32_t flags);

private:
    // Returns the response without the command byte.
    std::optional<std::vector<std::uint8_t>> command(std::vector<std::uint8_t> request);
    bool simpleCommand(std::vector<std::uint8_t> request);

    std::unique_ptr<IDapTransport> m_transport;
    std::size_t m_packetSize = 64;
};

#endif // COLDHEX_CORE_DAPLINK_H
