#ifndef COLDHEX_WORKER_POLLINGWORKER_H
#define COLDHEX_WORKER_POLLINGWORKER_H

#include "core/CpuControl.h"
#include "core/CpuStepper.h"
#include "core/Memory.h"
#include "core/ProbeList.h"
#include "core/ValueFormat.h"

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>

using ProbeFactory = std::function<std::unique_ptr<IProbe>()>;
using Snapshot = std::vector<MemoryBlock>; // sorted by address

// What one round of reading gave.
struct Sample
{
    Snapshot blocks{};
    double time = 0;        // in seconds since the worker was created
    bool isComplete = true; // otherwise only the fast ranges
};

// Owns the probe and is the only one to talk to it. Lives in its own thread:
// call the slots and receive the signals through queued connections.
class PollingWorker : public QObject
{
    Q_OBJECT

public:
    enum class State {
        Disconnected,
        Connected,
        Reconnecting, // the link was lost, connecting is retried
    };
    Q_ENUM(State)

    enum class ProgramCheck {
        Same,
        Different,
        Unreadable, // nothing differs, but not everything could be read
    };
    Q_ENUM(ProgramCheck)

    enum class Registers { None, WithoutFloats, All };
    Q_ENUM(Registers)

    explicit PollingWorker(QObject *parent = nullptr);
    ~PollingWorker() override;

public slots:
    // Searches USB and answers with probesFound().
    void findProbes();
    // Replaces the current probe, if there is one. The processor is not touched,
    // unless it shall be paused or stopped at once. After a lost connection, that
    // is not done again.
    void start(const ProbeFactory &createProbe, CpuState wanted = CpuState::Running);
    void stop();
    // 0 reads as fast as possible.
    void setInterval(int milliseconds);
    void setPaused(bool paused);
    // What to read. With a short interval, only the fast ranges are read in every
    // round, and everything only often enough for a table that people look at.
    void setRanges(const std::vector<MemoryRange> &ranges,
                   const std::vector<MemoryRange> &fastRanges = {});
    // `change` describes the write; it comes back with the result.
    void write(const ValueWrite &write, const QString &change = {});
    // Answered with cpuStateChanged() or cpuFailed(). A processor that is held by
    // these is started again before leaving the target.
    void startCpu();
    void pauseCpu();
    void stopCpu();
    // One step of a processor that is held. If it takes long, for example in a
    // called function, the state is Running meanwhile. Ends with cpuHeldAt(), or
    // with another call that affects the processor.
    void stepCpu(StepKind kind, const std::shared_ptr<const ElfSymbols> &symbols);
    // Which registers to read whenever the processor stands still. Reading them
    // takes time, so only what is looked at.
    void setRegisters(PollingWorker::Registers wanted);
    // Replaces all breakpoints. They are removed before leaving the target, and
    // also after a lost connection.
    void setBreakpoints(const std::vector<quint32> &addresses);
    // The expected Flash content, see flashContent(). It is compared with the
    // target now and after every connect. Nothing is compared if it is empty.
    void setProgram(const std::vector<MemoryRegion> &program);

signals:
    void probesFound(const std::vector<ProbeInfo> &probes);
    void stateChanged(PollingWorker::State state);
    // Just before the state changes to Reconnecting.
    void linkLost(ProbeStatus reason);
    // Damaged reads that worked the second time, since the last signal. Sent
    // at once, but not more than once a minute.
    void readsRepeated(int count);
    void connectFailed(ProbeStatus status);
    // After connecting. `idcode` is 0 for a probe without debug port.
    void targetFound(quint32 idcode, quint32 cpuid);
    // In the order of time. Several at once when sampling fast, so that the
    // receiver is not flooded.
    void samplesReady(const std::vector<Sample> &samples);
    void writeDone(const QString &change);
    void writeFailed(const QString &change, quint32 address, ProbeStatus status);
    // Read from the target, also when something else changed it.
    void cpuStateChanged(CpuState state);
    // After the state changed to Paused or Stopped: the next instruction.
    void cpuHeldAt(quint32 address);
    // After cpuHeldAt(), if they are wanted.
    void registersRead(const CpuRegisters &registers);
    // The target did not reach this state. `status` is Ok if it did not react.
    void cpuFailed(CpuState wanted, ProbeStatus status);
    // The step is over, but not where it should be. Then comes cpuHeldAt().
    void stepFailed(CpuStepper::State reason);
    // After every connect, before the state of the processor. 0 if the target has no
    // breakpoints.
    void breakpointCapacityFound(int count);
    // Then none is set. `status` is Ok if the target did not accept them.
    void breakpointsFailed(ProbeStatus status);
    // The target was reset, but not by stopCpu().
    void cpuWasReset();
    // The processor is still held after stop(), it could not be reached.
    void cpuLeftHeld();
    // `address` is the first place that differs or cannot be read.
    void programChecked(PollingWorker::ProgramCheck result, quint32 address);

private:
    void poll();
    bool isIdle() const { return m_paused || m_blocks.empty(); }
    // Sets the time between rounds for the current state.
    void updateTimer();
    // Whether the next round is due; waits for it if it is near.
    bool waitForRound();
    void sendSamples();
    void setState(State state);
    void startProgramCheck();
    // Compares one piece, so that polling goes on in between.
    void checkProgramPiece();
    void finishProgramCheck(ProgramCheck result, quint32 address);
    // Fills blocks whose size is given in `ranges`, all in whole words.
    ProbeStatus readBlocks(Snapshot &blocks, const std::vector<MemoryRange> &ranges);
    ProbeStatus writeBytes(const ValueWrite &write);
    // Handles a lost link; returns true if that was the reason.
    bool handleLinkLoss(ProbeStatus status);
    void reportRepeatedReads();
    // Returns false if the link is lost.
    bool readCpuState(bool reportReset);
    bool readBreakpointCapacity(); // the same
    void setCpuState(CpuState state);
    // Returns false if the link is lost.
    bool reportPlace(quint32 address);
    bool readRegisters(); // the same
    void continueStep();
    void cancelStep();
    void finishCpuAction(CpuState wanted, CpuControl::Result result);
    void closeProbe();

    std::unique_ptr<IProbe> m_probe;
    std::optional<CpuControl> m_cpu; // while there is a probe
    CpuState m_cpuState = CpuState::Unknown;
    Registers m_registers = Registers::None;
    std::optional<CpuStepper> m_stepper; // during a step
    QTimer m_stepTimer;
    qint64 m_stepStart = 0; // in milliseconds of m_clock
    qint64 m_nextCpuRead = 0; // in milliseconds of m_clock
    std::vector<MemoryRange> m_blocks;
    std::vector<MemoryRange> m_fastBlocks;
    std::vector<Sample> m_samples; // not sent yet
    std::optional<qint64> m_lastSent;     // both in milliseconds of m_clock
    std::optional<qint64> m_lastComplete;
    QTimer m_timer;
    std::vector<MemoryRegion> m_program;
    QTimer m_checkTimer; // runs while the program is compared
    std::size_t m_checkRegion = 0;
    std::uint32_t m_checkOffset = 0;
    std::optional<quint32> m_unreadable;
    QElapsedTimer m_clock;
    int m_interval = 50;
    qint64 m_nextRound = 0; // in nanoseconds of m_clock, for short intervals
    bool m_paused = false;
    State m_state = State::Disconnected;
    std::uint32_t m_reportedRepeats = 0;
    std::optional<qint64> m_lastRepeatReport; // in milliseconds of m_clock
};

#endif // COLDHEX_WORKER_POLLINGWORKER_H
