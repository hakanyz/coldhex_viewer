#ifndef COLDHEX_WORKER_POLLINGWORKER_H
#define COLDHEX_WORKER_POLLINGWORKER_H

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

    explicit PollingWorker(QObject *parent = nullptr);
    ~PollingWorker() override;

public slots:
    // Searches USB and answers with probesFound().
    void findProbes();
    // Replaces the current probe, if there is one.
    void start(const ProbeFactory &createProbe);
    void stop();
    void setInterval(int milliseconds);
    void setPaused(bool paused);
    // What to read in every round.
    void setRanges(const std::vector<MemoryRange> &ranges);
    // `change` describes the write; it comes back with the result.
    void write(const ValueWrite &write, const QString &change = {});
    // The expected Flash content, see flashContent(). It is compared with the
    // target now and after every connect. Nothing is compared if it is empty.
    void setProgram(const std::vector<MemoryRegion> &program);

signals:
    void probesFound(const std::vector<ProbeInfo> &probes);
    void stateChanged(PollingWorker::State state);
    void connectFailed(ProbeStatus status);
    // After connecting. `idcode` is 0 for a probe without debug port.
    void targetFound(quint32 idcode, quint32 cpuid);
    // `time` is in seconds since the worker was created.
    void snapshotReady(const Snapshot &snapshot, double time);
    void writeDone(const QString &change);
    void writeFailed(const QString &change, quint32 address, ProbeStatus status);
    // `address` is the first place that differs or cannot be read.
    void programChecked(PollingWorker::ProgramCheck result, quint32 address);

private:
    void poll();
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

    std::unique_ptr<IProbe> m_probe;
    std::vector<MemoryRange> m_blocks;
    QTimer m_timer;
    std::vector<MemoryRegion> m_program;
    QTimer m_checkTimer; // runs while the program is compared
    std::size_t m_checkRegion = 0;
    std::uint32_t m_checkOffset = 0;
    std::optional<quint32> m_unreadable;
    QElapsedTimer m_clock;
    int m_interval = 50;
    bool m_paused = false;
    State m_state = State::Disconnected;
};

#endif // COLDHEX_WORKER_POLLINGWORKER_H
