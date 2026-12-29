#include "worker/PollingWorker.h"

#include "core/CortexMRegisters.h"
#include "core/PlatformTime.h"

#include <algorithm>

namespace {

// All in milliseconds
constexpr int ReconnectInterval = 1000;
constexpr int IdleInterval = 50;     // only to notice a lost link
constexpr int CpuInterval = 200;     // for the state of the processor
constexpr int StepPiece = 40;        // then values are read again
constexpr int LongStep = 150;        // shown as running, so that it can be paused
constexpr int CompleteInterval = 50; // for everything beside the fast ranges
// Up to here, QTimer is not exact enough and only the fast ranges are read in
// every round.
constexpr int ShortInterval = 19;
constexpr int SendInterval = 16;
constexpr int RepeatReportInterval = 60'000;

// Samples in one signal. Only the mock probe is fast enough to reach this.
constexpr std::size_t MaxSamples = 80;

// Short enough not to disturb the fastest sampling rate.
constexpr std::uint32_t CheckPieceSize = 1024;

} // namespace

PollingWorker::PollingWorker(QObject *parent)
    : QObject(parent)
    , m_stepTimer(this)
    , m_timer(this)
    , m_checkTimer(this)
{
    m_clock.start();
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &PollingWorker::poll);
    connect(&m_stepTimer, &QTimer::timeout, this, &PollingWorker::continueStep);
    connect(&m_checkTimer, &QTimer::timeout, this, &PollingWorker::checkProgramPiece);
}

PollingWorker::~PollingWorker()
{
    closeProbe();
}

void PollingWorker::closeProbe()
{
    if (!m_probe) {
        return;
    }
    cancelStep();
    if (!m_cpu->release()) {
        emit cpuLeftHeld();
    }
    m_cpu.reset();
    m_probe->disconnect();
    m_probe.reset();
}

void PollingWorker::findProbes()
{
    emit probesFound(listProbes());
}

void PollingWorker::start(const ProbeFactory &createProbe, CpuState wanted)
{
    stop();
    m_probe = createProbe();
    if (const ProbeStatus status = m_probe->connect(); status != ProbeStatus::Ok) {
        m_probe.reset();
        emit connectFailed(status);
        return;
    }
    m_cpu.emplace(*m_probe);
    m_lastComplete.reset();
    m_reportedRepeats = 0;
    m_lastRepeatReport.reset();
    setState(State::Connected);

    Snapshot cpuid;
    if (readBlocks(cpuid, {{cortexm::cpuid::Address, 4}}) == ProbeStatus::Ok
        && cpuid[0].status == ProbeStatus::Ok) {
        const std::vector<std::uint8_t> &bytes = cpuid[0].bytes;
        emit targetFound(m_probe->idcode(), bytes[0] | (bytes[1] << 8) | (bytes[2] << 16)
                                                | (quint32{bytes[3]} << 24));
    }
    if (!readBreakpointCapacity() || !readCpuState(false)) {
        return;
    }
    if (wanted == CpuState::Paused && m_cpuState == CpuState::Running) {
        pauseCpu();
    } else if (wanted == CpuState::Stopped) {
        stopCpu();
    }
    if (m_state != State::Connected) {
        return;
    }
    updateTimer();
    startProgramCheck();
}

void PollingWorker::stop()
{
    m_timer.stop();
    m_checkTimer.stop();
    sendSamples();
    closeProbe();
    setCpuState(CpuState::Unknown);
    setState(State::Disconnected);
}

void PollingWorker::setInterval(int milliseconds)
{
    m_interval = milliseconds;
    updateTimer();
}

void PollingWorker::setPaused(bool paused)
{
    m_paused = paused;
    sendSamples();
    updateTimer();
}

void PollingWorker::setRanges(const std::vector<MemoryRange> &ranges,
                              const std::vector<MemoryRange> &fastRanges)
{
    m_blocks = planReads(ranges);
    m_fastBlocks = planReads(fastRanges);
    m_lastComplete.reset();
    updateTimer();
}

void PollingWorker::updateTimer()
{
    if (m_state != State::Connected) {
        return;
    }
    const int interval = isIdle() ? std::max(m_interval, IdleInterval)
        : m_interval > ShortInterval ? m_interval
                                     : 0; // see waitForRound()
    if (!m_timer.isActive() || m_timer.interval() != interval) {
        m_timer.start(interval);
    }
}

bool PollingWorker::waitForRound()
{
    if (m_interval > ShortInterval) {
        return true; // the timer did it
    }
    if (const qint64 left = m_nextRound - m_clock.nsecsElapsed(); left > 0) {
        if (m_checkTimer.isActive()) {
            return false; // use the time to compare the program
        }
        sleepPrecisely(std::chrono::nanoseconds(left));
    }
    // After a delay, go on from now instead of catching up.
    m_nextRound = std::max(m_nextRound + m_interval * qint64{1'000'000}, m_clock.nsecsElapsed());
    return true;
}

void PollingWorker::sendSamples()
{
    if (!m_samples.empty()) {
        emit samplesReady(m_samples);
        m_samples.clear();
    }
    m_lastSent = m_clock.elapsed();
}

void PollingWorker::poll()
{
    if (m_state == State::Reconnecting) {
        if (m_probe->connect() != ProbeStatus::Ok) {
            return;
        }
        setState(State::Connected);
        // Nobody expects old breakpoints now.
        if (!readBreakpointCapacity() || !readCpuState(false)
            || handleLinkLoss(m_cpu->clearTarget().status)
            || handleLinkLoss(m_cpu->setBreakpoints({}).status)) {
            return;
        }
        updateTimer();
        startProgramCheck(); // it may have been programmed meanwhile
    } else if (!m_stepper && m_clock.elapsed() >= m_nextCpuRead && !readCpuState(true)) {
        return;
    }

    // Without anything to read, still touch the target, so that a lost link is
    // noticed.
    if (isIdle()) {
        Snapshot unused;
        handleLinkLoss(readBlocks(unused, {{cortexm::cpuid::Address, 4}}));
        return;
    }
    if (!waitForRound()) {
        return;
    }
    if (m_samples.size() < MaxSamples) {
        Sample sample;
        const qint64 now = m_clock.elapsed();
        sample.isComplete = m_fastBlocks.empty() || m_interval > ShortInterval
            || !m_lastComplete || now - *m_lastComplete >= CompleteInterval;
        if (sample.isComplete) {
            m_lastComplete = now;
        }
        const qint64 before = m_clock.nsecsElapsed();
        const ProbeStatus status
            = readBlocks(sample.blocks, sample.isComplete ? m_blocks : m_fastBlocks);
        // The values are from some moment between request and answer.
        sample.time = static_cast<double>(before + m_clock.nsecsElapsed()) / 2e9;
        if (handleLinkLoss(status)) {
            return;
        }
        m_samples.push_back(std::move(sample));
    } else {
        sleepPrecisely(std::chrono::milliseconds(1));
    }
    if (!m_lastSent || m_clock.elapsed() - *m_lastSent >= SendInterval) {
        sendSamples();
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

bool PollingWorker::readBreakpointCapacity()
{
    const CpuControl::Capacity capacity = m_cpu->breakpointCapacity();
    if (handleLinkLoss(capacity.status)) {
        return false;
    }
    emit breakpointCapacityFound(capacity.count);
    return true;
}

bool PollingWorker::readCpuState(bool reportReset)
{
    m_nextCpuRead = m_clock.elapsed() + CpuInterval;
    const CpuControl::Reading reading = m_cpu->read();
    if (handleLinkLoss(reading.status)) {
        return false;
    }
    if (reading.wasReset && reportReset) {
        emit cpuWasReset();
    }
    if (reading.state == m_cpuState) {
        return true;
    }
    setCpuState(reading.state);
    if (reading.state == CpuState::Paused || reading.state == CpuState::Stopped) {
        const CpuControl::Address place = m_cpu->programCounter();
        if (handleLinkLoss(place.status)) {
            return false;
        }
        if (place.value) {
            return reportPlace(*place.value);
        }
    }
    return true;
}

bool PollingWorker::reportPlace(quint32 address)
{
    emit cpuHeldAt(address);
    return readRegisters();
}

bool PollingWorker::readRegisters()
{
    if (m_registers == Registers::None) {
        return true;
    }
    const CpuControl::AllRegisters registers
        = m_cpu->readRegisters(m_registers == Registers::All);
    if (handleLinkLoss(registers.status)) {
        return false;
    }
    if (registers.values) {
        emit registersRead(*registers.values);
    }
    return true;
}

void PollingWorker::setRegisters(Registers wanted)
{
    const bool isMore = wanted > m_registers;
    m_registers = wanted;
    if (isMore && m_state == State::Connected && !m_stepper
        && (m_cpuState == CpuState::Paused || m_cpuState == CpuState::Stopped)) {
        readRegisters();
    }
}

void PollingWorker::setCpuState(CpuState state)
{
    if (state != m_cpuState) {
        m_cpuState = state;
        emit cpuStateChanged(state);
    }
}

void PollingWorker::startCpu()
{
    if (m_state == State::Connected) {
        cancelStep();
        finishCpuAction(CpuState::Running, m_cpu->start());
    }
}

void PollingWorker::pauseCpu()
{
    if (m_state == State::Connected) {
        const CpuControl::Result result = m_cpu->pause();
        if (m_stepper) {
            cancelStep();
            setCpuState(CpuState::Running); // so that the new place is reported
        }
        finishCpuAction(CpuState::Paused, result);
    }
}

void PollingWorker::stepCpu(StepKind kind, const std::shared_ptr<const ElfSymbols> &symbols)
{
    if (m_state != State::Connected || m_stepper
        || (m_cpuState != CpuState::Paused && m_cpuState != CpuState::Stopped)) {
        return;
    }
    m_stepper.emplace(*m_probe, *m_cpu, symbols, kind);
    m_stepStart = m_clock.elapsed();
    m_stepTimer.start(0);
}

void PollingWorker::continueStep()
{
    const CpuStepper::Progress progress
        = m_stepper->advance(std::chrono::milliseconds(StepPiece));
    if (handleLinkLoss(progress.status)) {
        return;
    }
    if (progress.state == CpuStepper::State::Working) {
        if (m_clock.elapsed() - m_stepStart > LongStep) {
            setCpuState(CpuState::Running);
        }
        return;
    }
    cancelStep();
    if (progress.wasReset) {
        emit cpuWasReset();
    }
    if (progress.state != CpuStepper::State::Done) {
        emit stepFailed(progress.state);
    }
    const CpuControl::Address place = m_cpu->programCounter();
    if (handleLinkLoss(place.status)) {
        return;
    }
    if (place.value) {
        setCpuState(CpuState::Paused);
        reportPlace(*place.value);
    } else {
        readCpuState(false); // it runs after a reset
    }
}

void PollingWorker::cancelStep()
{
    m_stepTimer.stop();
    if (m_stepper) {
        (void)m_stepper->cancel(); // a lost link is noticed soon
        m_stepper.reset();
    }
}

void PollingWorker::stopCpu()
{
    if (m_state == State::Connected) {
        cancelStep();
        finishCpuAction(CpuState::Stopped, m_cpu->stop());
    }
}

void PollingWorker::setBreakpoints(const std::vector<quint32> &addresses)
{
    if (m_state != State::Connected) {
        return;
    }
    const CpuControl::Result result = m_cpu->setBreakpoints(addresses);
    if (!result.done) {
        emit breakpointsFailed(result.status);
    }
    if (!handleLinkLoss(result.status) && !m_stepper) {
        readCpuState(true);
    }
}

void PollingWorker::finishCpuAction(CpuState wanted, CpuControl::Result result)
{
    if (!result.done) {
        emit cpuFailed(wanted, result.status);
    }
    if (!handleLinkLoss(result.status)) {
        if (wanted == CpuState::Running && result.done) {
            // Also if it is at a breakpoint again already, which is a new place.
            setCpuState(CpuState::Running);
        }
        readCpuState(false);
    }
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
    m_stepTimer.stop();
    m_stepper.reset();
    sendSamples();
    m_probe->disconnect();
    emit linkLost(status);
    setCpuState(CpuState::Unknown);
    setState(State::Reconnecting);
    m_timer.start(ReconnectInterval);
    return true;
}

void PollingWorker::reportRepeatedReads()
{
    const std::uint32_t repeats = m_probe->repeatedReads();
    if (repeats == m_reportedRepeats
        || (m_lastRepeatReport
            && m_clock.elapsed() - *m_lastRepeatReport < RepeatReportInterval)) {
        return;
    }
    emit readsRepeated(static_cast<int>(repeats - m_reportedRepeats));
    m_reportedRepeats = repeats;
    m_lastRepeatReport = m_clock.elapsed();
}

ProbeStatus PollingWorker::readBlocks(Snapshot &blocks, const std::vector<MemoryRange> &ranges)
{
    std::size_t wordCount = 0;
    const auto wordsOf = [](const MemoryRange &range) { return (range.size + 3) / 4; };
    for (const MemoryRange &range : ranges) {
        wordCount += wordsOf(range);
    }
    std::vector<std::uint32_t> words(wordCount);
    std::vector<BlockRead> reads;
    std::span<std::uint32_t> rest(words);
    for (const MemoryRange &range : ranges) {
        reads.push_back({.address = range.address,
                         .words = rest.first(wordsOf(range)),
                         .accessSize = range.accessSize});
        rest = rest.subspan(wordsOf(range));
    }

    const ProbeStatus result = m_probe->readBlocks(reads);
    reportRepeatedReads();
    if (result != ProbeStatus::Ok) {
        return result;
    }
    for (const BlockRead &read : reads) {
        MemoryBlock block{.address = read.address, .status = read.status};
        if (read.status == ProbeStatus::Ok) {
            block.bytes.reserve(read.words.size() * 4);
            for (const std::uint32_t word : read.words) {
                for (int shift = 0; shift < 8 * static_cast<int>(read.accessSize); shift += 8) {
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
