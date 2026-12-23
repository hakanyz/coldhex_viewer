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
    void write(const ValueWrite &write);

signals:
    void probesFound(const std::vector<ProbeInfo> &probes);
    void stateChanged(PollingWorker::State state);
    void connectFailed(ProbeStatus status);
    // After connecting. `idcode` is 0 for a probe without debug port.
    void targetFound(quint32 idcode, quint32 cpuid);
    // `time` is in seconds since the worker was created.
    void snapshotReady(const Snapshot &snapshot, double time);
    void writeFailed(quint32 address, ProbeStatus status);

private:
    void poll();
    void setState(State state);
    // Fills blocks whose size is given in `ranges`, all in whole words.
    ProbeStatus readBlocks(Snapshot &blocks, const std::vector<MemoryRange> &ranges);
    ProbeStatus writeBytes(const ValueWrite &write);
    // Handles a lost link; returns true if that was the reason.
    bool handleLinkLoss(ProbeStatus status);

    std::unique_ptr<IProbe> m_probe;
    std::vector<MemoryRange> m_blocks;
    QTimer m_timer;
    QElapsedTimer m_clock;
    int m_interval = 50;
    bool m_paused = false;
    State m_state = State::Disconnected;
};

#endif // COLDHEX_WORKER_POLLINGWORKER_H
