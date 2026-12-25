#ifndef COLDHEX_TESTS_FAKEDAP_H
#define COLDHEX_TESTS_FAKEDAP_H

#include "core/IDapTransport.h"
#include "core/MockProbe.h"

// A CMSIS-DAP probe with a target, on the level of USB packets. It follows the
// behavior of Arm's reference firmware (DAP.c): reads of the access port give
// the result of the previous read, so a bad address shows up one transfer late.
class FakeDap final : public IDapTransport
{
public:
    // Shared with the test, which outlives the probe that owns the transport.
    struct Settings
    {
        std::size_t packetSize = 64;
        bool pluggedIn = true;
        bool targetPowered = true;
        bool debugPowerWorks = true;
        bool padResponses = true; // like HID reports
        int waitAnswers = 0;      // the next accesses to the AP are answered WAIT
        int skipAccesses = 0;     // to the AP, before the disturbed ones
        int disturbed = 0;        // the next accesses to the AP get no valid answer

        // What the probe saw
        int packets = 0;
        int writes = 0; // accesses that changed target memory
        std::vector<std::pair<std::uint32_t, std::uint32_t>> reads{}; // address and size
        std::uint32_t clock = 0;
        bool closed = false;
    };

    FakeDap(Settings &settings, MockProbe &memory);

    bool open() override;
    void close() override;
    void setPacketSize(std::size_t size) override { m_hostPacketSize = size; }
    bool exchange(std::span<const std::uint8_t> request,
                  std::vector<std::uint8_t> &response) override;

    // The target loses its power for a moment.
    static void powerCycle(FakeDap &dap) { dap.resetTarget(); }

private:
    using Bytes = std::vector<std::uint8_t>;

    void resetTarget();
    void sequence(std::span<const std::uint8_t> request);
    void transfer(std::span<const std::uint8_t> request, Bytes &response);
    std::uint8_t retrying(std::uint8_t request, std::uint32_t &data);
    std::uint8_t swd(std::uint8_t request, std::uint32_t &data);
    void accessMemory(bool read, std::uint32_t &data);

    Settings &m_settings;
    MockProbe &m_memory;
    std::size_t m_hostPacketSize = 64;
    int m_retries = 0;

    // Target side
    Bytes m_bits;
    bool m_selected = false; // got the switch to SWD
    bool m_idRead = false;   // the first access after a reset must read IDCODE
    bool m_powered = false;
    bool m_error = false;
    std::uint32_t m_csw = 0;
    std::uint32_t m_tar = 0;
    std::uint32_t m_readBuffer = 0;
};

#endif // COLDHEX_TESTS_FAKEDAP_H
