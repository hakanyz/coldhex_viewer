#ifndef COLDHEX_CORE_CMSISDAPPROBE_H
#define COLDHEX_CORE_CMSISDAPPROBE_H

#include "core/DapLink.h"
#include "core/IProbe.h"

// A target behind a CMSIS-DAP probe. Implements the parts of the ARM Debug
// Interface (ADIv5) needed to use memory while the core keeps running.
class CmsisDapProbe final : public IProbe
{
public:
    CmsisDapProbe(std::unique_ptr<IDapTransport> transport, std::uint32_t clockHz);
    ~CmsisDapProbe() override;

    ProbeStatus connect() override;
    void disconnect() override;
    bool isConnected() const override { return m_connected; }
    std::uint32_t idcode() const override { return m_idcode; }
    std::uint32_t repeatedReads() const override { return m_repeatedReads; }

    ProbeStatus readMem32(std::uint32_t address, std::span<std::uint32_t> words) override;
    ProbeStatus readBlocks(std::span<BlockRead> blocks) override;
    ProbeStatus writeMem8(std::uint32_t address, std::uint8_t value) override;
    ProbeStatus writeMem16(std::uint32_t address, std::uint16_t value) override;
    ProbeStatus writeMem32(std::uint32_t address, std::uint32_t value) override;

private:
    ProbeStatus openTarget();
    bool resetLine();
    ProbeStatus powerUp();
    // Turns the result of a memory access into a status. After a rejected
    // access it makes the debug port usable again; if that is not possible,
    // the probe is not connected any more.
    ProbeStatus finish(DapLink::Ack ack);
    // Transfers a packet of reads, once more if an answer was damaged.
    ProbeStatus transferReads(const DapLink::Packet &packet);
    // Makes the debug port listen again after a damaged answer. Fails if the
    // target was restarted meanwhile, because that must not go unnoticed.
    ProbeStatus recover();
    // Whether the debug port still has power; selects the memory access again.
    ProbeStatus checkPort();
    ProbeStatus write(std::uint32_t address, std::uint32_t value, std::uint32_t size);

    DapLink m_link;
    std::uint32_t m_clockHz;
    std::uint32_t m_idcode = 0;
    std::uint32_t m_repeatedReads = 0;
    bool m_opened = false;
    bool m_connected = false;
    std::vector<std::uint32_t> m_values; // reused for every packet
};

#endif // COLDHEX_CORE_CMSISDAPPROBE_H
