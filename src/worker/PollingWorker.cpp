#include "worker/PollingWorker.h"

#include "core/CortexMRegisters.h"

#include <algorithm>

namespace {

constexpr int ReconnectInterval = 1000;

// Short enough not to disturb the fastest sampling rate.
constexpr std::uint32_t CheckPieceSize = 1024;

} // namespace

PollingWorker::PollingWorker(QObject *parent)
    : QObject(parent)
    , m_timer(this)
    , m_checkTimer(this)
{
    m_clock.start();
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &PollingWorker::poll);
    connect(&m_checkTimer, &QTimer::timeout, this, &PollingWorker::checkProgramPiece);
}

PollingWorker::~PollingWorker()
{
    if (m_probe) {
        m_probe->disconnect();
    }
}

void PollingWorker::findProbes()
{
    emit probesFound(listProbes());
}

void PollingWorker::start(const ProbeFactory &createProbe)
{
    stop();
    m_probe = createProbe();
    if (const ProbeStatus status = m_probe->connect(); status != ProbeStatus::Ok) {
        m_probe.reset();
        emit connectFailed(status);
        return;
    }
    setState(State::Connected);

    Snapshot cpuid;
    if (readBlocks(cpuid, {{cortexm::cpuid::Address, 4}}) == ProbeStatus::Ok
        && cpuid[0].status == ProbeStatus::Ok) {
        const std::vector<std::uint8_t> &bytes = cpuid[0].bytes;
        emit targetFound(m_probe->idcode(), bytes[0] | (bytes[1] << 8) | (bytes[2] << 16)
                                                | (quint32{bytes[3]} << 24));
    }
    m_timer.start(m_interval);
    startProgramCheck();
}

void PollingWorker::stop()
{
    m_timer.stop();
    m_checkTimer.stop();
    if (m_probe) {
        m_probe->disconnect();
        m_probe.reset();
    }
    setState(State::Disconnected);
}

void PollingWorker::setInterval(int milliseconds)
{
    m_interval = milliseconds;
    if (m_state == State::Connected) {
        m_timer.start(m_interval);
    }
}

void PollingWorker::setPaused(bool paused)
{
    m_paused = paused;
}

void PollingWorker::setRanges(const std::vector<MemoryRange> &ranges)
{
    m_blocks = planReads(ranges);
}

void PollingWorker::poll()
{
    if (m_state == State::Reconnecting) {
        if (m_probe->connect() != ProbeStatus::Ok) {
            return;
        }
        setState(State::Connected);
        m_timer.start(m_interval);
        startProgramCheck(); // it may have been programmed meanwhile
    }

    // Without anything to read, still touch the target, so that a lost link is
    // noticed.
    const bool idle = m_paused || m_blocks.empty();
    Snapshot snapshot;
    const qint64 before = m_clock.nsecsElapsed();
    const ProbeStatus status
        = readBlocks(snapshot, idle ? std::vector<MemoryRange>{{cortexm::dhcsr::Address, 4}}
                                    : m_blocks);
    // The values are from some moment between request and answer.
    const double time = static_cast<double>(before + m_clock.nsecsElapsed()) / 2e9;
    if (!handleLinkLoss(status) && !idle) {
        emit snapshotReady(snapshot, time);
    }
}

void PollingWorker::write(const ValueWrite &write, const QString &change)
{
    if (m_state != State::Connected) {
        emit writeFailed(change, write.address, ProbeStatus::NotConnected);
        return;
    }
    const ProbeStatus status = writeBytes(write);
    if (status != ProbeStatus::Ok) {
        emit writeFailed(change, write.address, status);
        handleLinkLoss(status);
        return;
    }
    emit writeDone(change);
}

void PollingWorker::setProgram(const std::vector<MemoryRegion> &program)
{
    m_program = program;
    m_checkTimer.stop();
    if (m_state == State::Connected) {
        startProgramCheck();
    }
}

void PollingWorker::startProgramCheck()
{
    m_checkRegion = 0;
    m_checkOffset = 0;
    m_unreadable.reset();
    if (!m_program.empty()) {
        m_checkTimer.start(0);
    }
}

void PollingWorker::checkProgramPiece()
{
    if (m_checkRegion == m_program.size()) {
        finishProgramCheck(m_unreadable ? ProgramCheck::Unreadable : ProgramCheck::Same,
                           m_unreadable.value_or(0));
        return;
    }
    const MemoryRegion &region = m_program[m_checkRegion];
    const std::uint32_t address = region.range.address + m_checkOffset;
    const std::uint32_t size
        = std::min(CheckPieceSize - address % CheckPieceSize,
                   static_cast<std::uint32_t>(region.data.size()) - m_checkOffset);
    const MemoryRange range = planReads({{address, size}}).at(0);
    Snapshot blocks;
    if (handleLinkLoss(readBlocks(blocks, {range}))) {
        return; // starts again after reconnecting
    }
    if (blocks[0].status != ProbeStatus::Ok) {
        // The rest of the region would most likely fail too.
        m_unreadable = m_unreadable.value_or(address);
        ++m_checkRegion;
        m_checkOffset = 0;
        return;
    }

    const auto expected = region.data.begin() + m_checkOffset;
    const auto actual = blocks[0].bytes.begin() + (address - range.address);
    const auto difference = std::mismatch(expected, expected + size, actual).first;
    if (difference != expected + size) {
        finishProgramCheck(ProgramCheck::Different,
                           address + static_cast<quint32>(difference - expected));
        return;
    }
    m_checkOffset += size;
    if (m_checkOffset == region.data.size()) {
        ++m_checkRegion;
        m_checkOffset = 0;
    }
}

void PollingWorker::finishProgramCheck(ProgramCheck result, quint32 address)
{
    m_checkTimer.stop();
    emit programChecked(result, address);
}

void PollingWorker::setState(State state)
{
    if (state != m_state) {
        m_state = state;
        emit stateChanged(state);
    }
}

bool PollingWorker::handleLinkLoss(ProbeStatus status)
{
    if (!IProbe::isConnectionError(status)) {
        return false;
    }
    m_checkTimer.stop();
    m_probe->disconnect();
    setState(State::Reconnecting);
    m_timer.start(ReconnectInterval);
    return true;
}

ProbeStatus PollingWorker::readBlocks(Snapshot &blocks, const std::vector<MemoryRange> &ranges)
{
    std::size_t wordCount = 0;
    for (const MemoryRange &range : ranges) {
        wordCount += range.size / 4;
    }
    std::vector<std::uint32_t> words(wordCount);
    std::vector<BlockRead> reads;
    std::span<std::uint32_t> rest(words);
    for (const MemoryRange &range : ranges) {
        reads.push_back({.address = range.address, .words = rest.first(range.size / 4)});
        rest = rest.subspan(range.size / 4);
    }

    const ProbeStatus result = m_probe->readBlocks(reads);
    if (result != ProbeStatus::Ok) {
        return result;
    }
    for (const BlockRead &read : reads) {
        MemoryBlock block{.address = read.address, .status = read.status};
        if (read.status == ProbeStatus::Ok) {
            block.bytes.reserve(read.words.size() * 4);
            for (const std::uint32_t word : read.words) {
                for (int shift = 0; shift < 32; shift += 8) {
                    block.bytes.push_back(static_cast<std::uint8_t>(word >> shift));
                }
            }
        }
        blocks.push_back(std::move(block));
    }
    return ProbeStatus::Ok;
}

ProbeStatus PollingWorker::writeBytes(const ValueWrite &write)
{
    std::vector<std::uint8_t> bytes = write.bytes;
    const auto size = static_cast<std::uint32_t>(bytes.size());

    // Bit fields: read the other bits of the bytes just before writing. If the
    // core changes one of them in between, that change is lost.
    if (std::any_of(write.mask.begin(), write.mask.end(),
                    [](std::uint8_t mask) { return mask != 0xFF; })) {
        const MemoryRange range = planReads({{write.address, size}}).at(0);
        Snapshot blocks;
        if (const ProbeStatus status = readBlocks(blocks, {range}); status != ProbeStatus::Ok) {
            return status;
        }
        const MemoryBlock &block = blocks[0];
        if (block.status != ProbeStatus::Ok) {
            return block.status;
        }
        for (std::uint32_t i = 0; i < size; ++i) {
            const std::uint8_t old = block.bytes[write.address - range.address + i];
            bytes[i] = static_cast<std::uint8_t>((bytes[i] & write.mask[i])
                                                 | (old & ~write.mask[i]));
        }
    }

    // The largest aligned access that fits, so that the core never sees half of
    // a changed 16 or 32-bit value.
    for (std::uint32_t i = 0; i < size;) {
        const std::uint32_t address = write.address + i;
        const std::uint32_t left = size - i;
        ProbeStatus status = ProbeStatus::Ok;
        if (address % 4 == 0 && left >= 4) {
            status = m_probe->writeMem32(address, bytes[i] | (bytes[i + 1] << 8)
                                             | (bytes[i + 2] << 16)
                                             | (std::uint32_t{bytes[i + 3]} << 24));
            i += 4;
        } else if (address % 2 == 0 && left >= 2) {
            status = m_probe->writeMem16(address,
                                         static_cast<std::uint16_t>(bytes[i] | (bytes[i + 1] << 8)));
            i += 2;
        } else {
            status = m_probe->writeMem8(address, bytes[i]);
            i += 1;
        }
        if (status != ProbeStatus::Ok) {
            return status;
        }
    }
    return ProbeStatus::Ok;
}
