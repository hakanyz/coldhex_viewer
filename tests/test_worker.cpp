#include "core/CortexMRegisters.h"
#include "core/MockProbe.h"
#include "worker/ElfLoader.h"
#include "worker/PollingWorker.h"

#include <QSignalSpy>
#include <QThread>
#include <QtTest>

using State = PollingWorker::State;

// Reading the target in the background, and following changes of the .elf file.
class TestWorker : public QObject
{
    Q_OBJECT

private slots:
    void readsPeriodically();
    void runsInItsOwnThread();
    void writesValuesOfEverySize();
    void bitFieldWriteKeepsOtherBits();
    void oneBadAddressDoesNotStopTheRest();
    void reconnectsAfterLinkLoss();
    void noticesLinkLossWithoutReads();
    void pauseStopsSnapshots();
    void reportsFailedConnection();

    void loaderReportsErrors();
    void loaderFollowsRebuild();

private:
    // The worker owns the probe; the test keeps a pointer to look inside.
    ProbeFactory factory()
    {
        return [this] {
            auto probe = std::make_unique<MockProbe>();
            m_probe = probe.get();
            return probe;
        };
    }
    std::uint32_t word(std::uint32_t address)
    {
        std::array<std::uint32_t, 1> value{};
        return m_probe->readMem32(address, value) == ProbeStatus::Ok ? value[0] : 0xDEADBEEF;
    }

    MockProbe *m_probe = nullptr;
};

void TestWorker::readsPeriodically()
{
    PollingWorker worker;
    QSignalSpy states(&worker, &PollingWorker::stateChanged);
    QSignalSpy snapshots(&worker, &PollingWorker::snapshotReady);
    worker.setInterval(5);
    worker.setRanges({{MockProbe::RamBase, 4}});
    worker.start(factory());
    QCOMPARE(states.takeFirst().at(0).value<State>(), State::Connected);

    QCOMPARE(m_probe->writeMem32(MockProbe::RamBase, 0x11223344), ProbeStatus::Ok);
    QTRY_VERIFY(snapshots.size() >= 3);
    const auto snapshot = snapshots.last().at(0).value<Snapshot>();
    QCOMPARE(snapshot.size(), 1u);
    QCOMPARE(snapshot[0].bytes, (std::vector<std::uint8_t>{0x44, 0x33, 0x22, 0x11}));

    worker.stop();
    QCOMPARE(states.takeFirst().at(0).value<State>(), State::Disconnected);
}

void TestWorker::runsInItsOwnThread()
{
    QThread thread;
    auto *worker = new PollingWorker;
    worker->moveToThread(&thread);
    connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
    QSignalSpy snapshots(worker, &PollingWorker::snapshotReady);
    thread.start();

    QMetaObject::invokeMethod(worker, [&] {
        worker->setInterval(5);
        worker->setRanges({{MockProbe::RamBase, 4}});
        worker->start(factory());
    });
    QTRY_VERIFY(snapshots.size() >= 2);
    thread.quit();
    QVERIFY(thread.wait(5000));
}

void TestWorker::writesValuesOfEverySize()
{
    PollingWorker worker;
    worker.start(factory());
    const std::uint32_t base = MockProbe::RamBase;
    const auto write = [&](std::uint32_t address, const std::vector<std::uint8_t> &bytes) {
        worker.write({address, bytes, std::vector<std::uint8_t>(bytes.size(), 0xFF)});
    };
    write(base + 1, {0xAA});
    QCOMPARE(word(base), 0x0000AA00u);
    write(base + 4, {1, 2, 3, 4, 5, 6, 7, 8});
    QCOMPARE(word(base + 4), 0x04030201u);
    QCOMPARE(word(base + 8), 0x08070605u);
    // A packed struct can hold a word at an odd address.
    write(base + 13, {1, 2, 3, 4});
    QCOMPARE(word(base + 12), 0x03020100u);
    QCOMPARE(word(base + 16), 0x00000004u);
}

void TestWorker::bitFieldWriteKeepsOtherBits()
{
    PollingWorker worker;
    worker.start(factory());
    QCOMPARE(m_probe->writeMem32(MockProbe::RamBase, 0xFFFFFFFF), ProbeStatus::Ok);
    worker.write({MockProbe::RamBase + 1, {0x40, 0x05}, {0xC0, 0x07}});
    QCOMPARE(word(MockProbe::RamBase), 0xFFFD7FFFu);
}

void TestWorker::oneBadAddressDoesNotStopTheRest()
{
    PollingWorker worker;
    QSignalSpy snapshots(&worker, &PollingWorker::snapshotReady);
    QSignalSpy failures(&worker, &PollingWorker::writeFailed);
    worker.setInterval(5);
    worker.setRanges({{0x10000000, 4}, {MockProbe::RamBase, 4}});
    worker.start(factory());
    QTRY_VERIFY(!snapshots.isEmpty());
    const auto snapshot = snapshots.last().at(0).value<Snapshot>();
    QCOMPARE(snapshot.size(), 2u);
    QCOMPARE(snapshot[0].status, ProbeStatus::BusFault);
    QCOMPARE(snapshot[1].status, ProbeStatus::Ok);

    worker.write({0x10000000, {1}, {0xFF}});
    QCOMPARE(failures.size(), 1);
    QVERIFY(m_probe->isConnected());
}

void TestWorker::reconnectsAfterLinkLoss()
{
    PollingWorker worker;
    QSignalSpy states(&worker, &PollingWorker::stateChanged);
    QSignalSpy snapshots(&worker, &PollingWorker::snapshotReady);
    worker.setInterval(5);
    worker.setRanges({{MockProbe::RamBase, 4}});
    worker.start(factory());

    m_probe->setLinkBroken(true);
    QTRY_COMPARE(states.size(), 2);
    QCOMPARE(states.last().at(0).value<State>(), State::Reconnecting);

    m_probe->setLinkBroken(false);
    snapshots.clear();
    QTRY_COMPARE(states.last().at(0).value<State>(), State::Connected);
    QTRY_VERIFY(!snapshots.isEmpty());
}

void TestWorker::noticesLinkLossWithoutReads()
{
    PollingWorker worker;
    QSignalSpy states(&worker, &PollingWorker::stateChanged);
    worker.setInterval(5);
    worker.start(factory());
    m_probe->setLinkBroken(true);
    QTRY_COMPARE(states.last().at(0).value<State>(), State::Reconnecting);
}

void TestWorker::pauseStopsSnapshots()
{
    PollingWorker worker;
    QSignalSpy snapshots(&worker, &PollingWorker::snapshotReady);
    worker.setInterval(5);
    worker.setRanges({{MockProbe::RamBase, 4}});
    worker.setPaused(true);
    worker.start(factory());
    QTest::qWait(50);
    QCOMPARE(snapshots.size(), 0);
    worker.setPaused(false);
    QTRY_VERIFY(!snapshots.isEmpty());
}

void TestWorker::reportsFailedConnection()
{
    PollingWorker worker;
    QSignalSpy failures(&worker, &PollingWorker::connectFailed);
    QSignalSpy states(&worker, &PollingWorker::stateChanged);
    worker.start([] {
        auto probe = std::make_unique<MockProbe>();
        probe->setLinkBroken(true);
        return probe;
    });
    QCOMPARE(failures.size(), 1);
    QCOMPARE(states.size(), 0);
}

void TestWorker::loaderReportsErrors()
{
    ElfLoader loader;
    QSignalSpy failures(&loader, &ElfLoader::failed);
    loader.open(QStringLiteral(COLDHEX_FIXTURE_DIR "/sample.c"));
    QTRY_COMPARE(failures.size(), 1);
    QCOMPARE(failures[0].at(0).value<ElfError>(), ElfError::NotElf);
}

void TestWorker::loaderFollowsRebuild()
{
    using Symbols = std::shared_ptr<const ElfSymbols>;
    const auto bytesOf = [](const char *name) {
        QFile file(QStringLiteral(COLDHEX_FIXTURE_DIR "/%1").arg(QLatin1String(name)));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    const auto writeFile = [](const QString &path, const QByteArray &bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };

    QTemporaryDir directory;
    const QString path = directory.filePath("firmware.elf");
    QVERIFY(writeFile(path, bytesOf("sample.elf")));

    ElfLoader loader;
    QSignalSpy loads(&loader, &ElfLoader::loaded);
    QSignalSpy failures(&loader, &ElfLoader::failed);
    loader.open(path);
    QTRY_COMPARE(loads.size(), 1);
    QCOMPARE(loads[0].at(1).toBool(), false);
    QVERIFY(loads[0].at(0).value<Symbols>()->findVariable("g_u8"));

    // Like a linker: delete, write a part, pause, write everything.
    const QByteArray next = bytesOf("sample_cpp.elf");
    QVERIFY(QFile::remove(path));
    QTest::qWait(50);
    QVERIFY(writeFile(path, next.left(next.size() / 2)));
    QTest::qWait(600);
    QVERIFY(writeFile(path, next));

    QTRY_COMPARE_WITH_TIMEOUT(loads.size(), 2, 10000);
    QCOMPARE(loads[1].at(1).toBool(), true);
    QVERIFY(loads[1].at(0).value<Symbols>()->findVariable("app::g_motor"));
    QCOMPARE(failures.size(), 0); // the half-written file is not an error yet
}

QTEST_GUILESS_MAIN(TestWorker)
#include "test_worker.moc"
