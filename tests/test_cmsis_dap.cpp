#include "FakeDap.h"
#include "core/CmsisDapProbe.h"
#include "core/CortexMRegisters.h"
#include "worker/PollingWorker.h"

#include <QSignalSpy>
#include <QtTest>

// The CMSIS-DAP and SWD code, talking to a simulated probe.
class TestCmsisDap : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void connects();
    void reportsWhyConnectingFails();
    void readsBlocks_data();
    void readsBlocks();
    void crossesIncrementLimit();
    void scatteredReadsShareAPacket();
    void badAddressAffectsItsBlockOnly_data();
    void badAddressAffectsItsBlockOnly();
    void readsRegistersWithTheirSize_data();
    void readsRegistersWithTheirSize();
    void writesEverySize();
    void readingNeverWrites();
    void rejectedWriteIsReported();
    void waitIsRetried();
    void busyTargetDoesNotBlockForever();
    void repeatsDamagedReads_data();
    void repeatsDamagedReads();
    void givesUpOnABrokenLine();
    void neverRepeatsWrites();
    void reconnectsAfterPowerLoss();
    void workerRecoversFromUnplugging();
    void workerReportsDamagedReads();

private:
    std::unique_ptr<CmsisDapProbe> makeProbe()
    {
        auto transport = std::make_unique<FakeDap>(m_settings, *m_memory);
        m_dap = transport.get();
        return std::make_unique<CmsisDapProbe>(std::move(transport), 4'000'000);
    }

    static constexpr std::uint32_t Ram = MockProbe::RamBase;

    FakeDap::Settings m_settings;
    std::unique_ptr<MockProbe> m_memory;
    FakeDap *m_dap = nullptr;
};

void TestCmsisDap::init()
{
    m_settings = {};
    m_memory = std::make_unique<MockProbe>();
    QCOMPARE(m_memory->connect(), ProbeStatus::Ok);
    // Every word holds its own address.
    for (std::uint32_t offset = 0; offset < 0x2000; offset += 4) {
        QCOMPARE(m_memory->writeMem32(Ram + offset, Ram + offset), ProbeStatus::Ok);
    }
}

void TestCmsisDap::connects()
{
    const auto probe = makeProbe();
    QVERIFY(!probe->isConnected());
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    QVERIFY(probe->isConnected());
    QCOMPARE(probe->idcode(), 0x2BA01477u);
    QCOMPARE(m_settings.clock, 4'000'000u);

    probe->disconnect();
    QVERIFY(!probe->isConnected());
    QVERIFY(m_settings.closed);
    std::array<std::uint32_t, 1> word{};
    QCOMPARE(probe->readMem32(Ram, word), ProbeStatus::NotConnected);
}

void TestCmsisDap::reportsWhyConnectingFails()
{
    const auto probe = makeProbe();
    m_settings.pluggedIn = false;
    QCOMPARE(probe->connect(), ProbeStatus::CannotOpen);
    m_settings.pluggedIn = true;
    m_settings.targetPowered = false;
    QCOMPARE(probe->connect(), ProbeStatus::NoTarget);
    QVERIFY(m_settings.closed);
    m_settings.targetPowered = true;
    m_settings.debugPowerWorks = false;
    QCOMPARE(probe->connect(), ProbeStatus::TargetError);
    m_settings.debugPowerWorks = true;
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
}

void TestCmsisDap::readsBlocks_data()
{
    QTest::addColumn<int>("packetSize");
    QTest::addColumn<bool>("padded");
    QTest::newRow("HID") << 64 << true;
    QTest::newRow("bulk") << 512 << false;
    QTest::newRow("odd size") << 100 << false;
}

void TestCmsisDap::readsBlocks()
{
    QFETCH(int, packetSize);
    QFETCH(bool, padded);
    m_settings.packetSize = std::size_t(packetSize);
    m_settings.padResponses = padded;
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);

    for (const std::size_t count : {1, 2, 14, 15, 16, 126, 127, 128, 300}) {
        std::vector<std::uint32_t> words(count);
        std::vector<std::uint32_t> expected(count);
        for (std::size_t i = 0; i < count; ++i) {
            expected[i] = Ram + 8 + std::uint32_t(i * 4);
        }
        QCOMPARE(probe->readMem32(Ram + 8, words), ProbeStatus::Ok);
        QCOMPARE(words, expected);
    }
    std::array<std::uint32_t, 1> word{};
    QCOMPARE(probe->readMem32(Ram + 2, word), ProbeStatus::Misaligned);
}

void TestCmsisDap::crossesIncrementLimit()
{
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    std::array<std::uint32_t, 4> words{};
    QCOMPARE(probe->readMem32(Ram + 0x3F8, words), ProbeStatus::Ok);
    QCOMPARE(words, (std::array<std::uint32_t, 4>{Ram + 0x3F8, Ram + 0x3FC, Ram + 0x400,
                                                  Ram + 0x404}));
}

void TestCmsisDap::scatteredReadsShareAPacket()
{
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    std::array<std::uint32_t, 50> words{};
    std::vector<BlockRead> blocks;
    for (std::size_t i = 0; i < words.size(); ++i) {
        blocks.push_back({.address = Ram + std::uint32_t(i * 0x40), .words = {&words[i], 1}});
    }
    m_settings.packets = 0;
    QCOMPARE(probe->readBlocks(blocks), ProbeStatus::Ok);
    QCOMPARE(m_settings.packets, 5); // not 50
    for (const BlockRead &block : blocks) {
        QCOMPARE(block.status, ProbeStatus::Ok);
        QCOMPARE(block.words[0], block.address);
    }
}

void TestCmsisDap::badAddressAffectsItsBlockOnly_data()
{
    QTest::addColumn<int>("bad");
    for (int i = 0; i < 25; ++i) {
        QTest::addRow("block %d", i) << i;
    }
}

void TestCmsisDap::badAddressAffectsItsBlockOnly()
{
    QFETCH(int, bad);
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);

    // Blocks of different length, so that they end anywhere in a packet.
    std::vector<std::vector<std::uint32_t>> words;
    std::vector<BlockRead> blocks;
    for (std::size_t i = 0; i < 25; ++i) {
        words.emplace_back(1 + i % 7);
    }
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::uint32_t address = Ram + std::uint32_t(i * 0x40);
        blocks.push_back({.address = int(i) == bad ? 0x60000000 : address, .words = words[i]});
    }
    // One more that fails halfway: the end of the RAM.
    std::array<std::uint32_t, 20> end{};
    blocks.push_back({.address = Ram + MockProbe::RamSize - 40, .words = end});

    QCOMPARE(probe->readBlocks(blocks), ProbeStatus::Ok);
    for (std::size_t i = 0; i < words.size(); ++i) {
        QCOMPARE(blocks[i].status, int(i) == bad ? ProbeStatus::BusFault : ProbeStatus::Ok);
        for (std::size_t word = 0; int(i) != bad && word < words[i].size(); ++word) {
            QCOMPARE(words[i][word], blocks[i].address + std::uint32_t(word * 4));
        }
    }
    QCOMPARE(blocks.back().status, ProbeStatus::BusFault);
    QVERIFY(probe->isConnected());
}

void TestCmsisDap::readsRegistersWithTheirSize_data()
{
    QTest::addColumn<int>("packetSize");
    QTest::addColumn<int>("disturbedAt"); // -1: never
    for (const int size : {64, 512}) {
        for (int at = -1; at < 60; at += 3) {
            QTest::addRow("%d bytes, %d", size, at) << size << at;
        }
    }
}

void TestCmsisDap::readsRegistersWithTheirSize()
{
    QFETCH(int, packetSize);
    QFETCH(int, disturbedAt);
    m_settings.packetSize = std::size_t(packetSize);
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    QCOMPARE(m_memory->writeMem32(Ram + 0x20, 0x44332211), ProbeStatus::Ok);

    struct Case
    {
        std::uint32_t address;
        std::uint32_t size;
        std::uint32_t value;
    };
    const std::vector<Case> cases{{Ram, 4, Ram},          {Ram + 0x20, 1, 0x11},
                                  {Ram + 0x21, 1, 0x22},  {Ram + 0x23, 1, 0x44},
                                  {0x60000000, 1, 0},     {Ram + 0x22, 2, 0x4433},
                                  {Ram + 0x20, 2, 0x2211}, {Ram + 0x40, 4, Ram + 0x40},
                                  {Ram + 0x21, 2, 0}};
    std::vector<std::uint32_t> words(cases.size());
    std::vector<BlockRead> blocks;
    for (std::size_t i = 0; i < cases.size(); ++i) {
        blocks.push_back({.address = cases[i].address, .words = {&words[i], 1},
                          .accessSize = cases[i].size});
    }
    m_settings.reads.clear();
    if (disturbedAt >= 0) {
        m_settings.skipAccesses = disturbedAt;
        m_settings.disturbed = 1;
    }
    QCOMPARE(probe->readBlocks(blocks), ProbeStatus::Ok);
    m_settings.disturbed = 0;
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const ProbeStatus expected = i == 4 ? ProbeStatus::BusFault
            : i == 8                        ? ProbeStatus::Misaligned
                                            : ProbeStatus::Ok;
        QCOMPARE(blocks[i].status, expected);
        if (expected == ProbeStatus::Ok) {
            QCOMPARE(words[i], cases[i].value);
        }
    }
    // Nothing beside the registers was touched, not even with a bad line.
    for (const auto &read : m_settings.reads) {
        QVERIFY(std::any_of(cases.begin(), cases.end(), [&](const Case &item) {
            return item.address == read.first && item.size == read.second;
        }));
    }
    std::array<std::uint32_t, 2> after{};
    QCOMPARE(probe->readMem32(Ram + 0x40, after), ProbeStatus::Ok);
    QCOMPARE(after[1], Ram + 0x44); // the size is back to 32 bits
}

void TestCmsisDap::writesEverySize()
{
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    std::array<std::uint32_t, 2> words{};
    QCOMPARE(probe->writeMem32(Ram, 0), ProbeStatus::Ok);
    QCOMPARE(probe->writeMem32(Ram + 4, 0xFFFFFFFF), ProbeStatus::Ok);
    QCOMPARE(probe->writeMem8(Ram + 1, 0xAA), ProbeStatus::Ok);
    QCOMPARE(probe->writeMem8(Ram + 3, 0xBB), ProbeStatus::Ok);
    QCOMPARE(probe->writeMem16(Ram + 6, 0x1234), ProbeStatus::Ok);
    // Also checks that reading words works again after a small write.
    QCOMPARE(probe->readMem32(Ram, words), ProbeStatus::Ok);
    QCOMPARE(words, (std::array<std::uint32_t, 2>{0xBB00AA00, 0x1234FFFF}));
    QCOMPARE(probe->writeMem16(Ram + 1, 0), ProbeStatus::Misaligned);
}

void TestCmsisDap::readingNeverWrites()
{
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    std::vector<std::uint32_t> words(100);
    QCOMPARE(probe->readMem32(Ram, words), ProbeStatus::Ok);
    QCOMPARE(probe->readMem32(0x60000000, words), ProbeStatus::BusFault);
    probe->disconnect();
    QCOMPARE(m_settings.writes, 0);
}

void TestCmsisDap::rejectedWriteIsReported()
{
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    QCOMPARE(probe->writeMem32(0x60000000, 1), ProbeStatus::BusFault);
    QCOMPARE(probe->writeMem8(0x60000000, 1), ProbeStatus::BusFault);
    std::array<std::uint32_t, 1> word{};
    QCOMPARE(probe->readMem32(Ram, word), ProbeStatus::Ok);
    QCOMPARE(word[0], Ram);
}

void TestCmsisDap::waitIsRetried()
{
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    m_settings.waitAnswers = 20;
    std::array<std::uint32_t, 1> word{};
    QCOMPARE(probe->readMem32(Ram + 4, word), ProbeStatus::Ok);
    QCOMPARE(word[0], Ram + 4);
}

void TestCmsisDap::busyTargetDoesNotBlockForever()
{
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    m_settings.waitAnswers = 110; // more than the retries of one access
    std::array<std::uint32_t, 1> word{};
    QCOMPARE(probe->readMem32(Ram, word), ProbeStatus::BusFault);
    QCOMPARE(probe->readMem32(Ram, word), ProbeStatus::Ok);
}

void TestCmsisDap::repeatsDamagedReads_data()
{
    QTest::addColumn<int>("skip");
    for (int i = 0; i < 40; ++i) {
        QTest::addRow("access %d", i) << i;
    }
}

void TestCmsisDap::repeatsDamagedReads()
{
    QFETCH(int, skip);
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    m_settings.skipAccesses = skip;
    m_settings.disturbed = 1;
    // Several packets with several blocks, one of them bad.
    std::array<std::uint32_t, 30> words{};
    std::array<std::uint32_t, 1> single{};
    std::array<std::uint32_t, 1> bad{};
    std::vector<BlockRead> blocks{{.address = Ram, .words = words},
                                  {.address = 0x60000000, .words = bad},
                                  {.address = Ram + 0x400, .words = single}};
    QCOMPARE(probe->readBlocks(blocks), ProbeStatus::Ok);
    QCOMPARE(m_settings.disturbed, 0);
    QCOMPARE(probe->repeatedReads(), 1u);
    for (std::size_t i = 0; i < words.size(); ++i) {
        QCOMPARE(words[i], Ram + std::uint32_t(i * 4));
    }
    QCOMPARE(blocks[1].status, ProbeStatus::BusFault);
    QCOMPARE(blocks[2].status, ProbeStatus::Ok);
    QCOMPARE(single[0], Ram + 0x400);
    QCOMPARE(m_settings.writes, 0);
}

void TestCmsisDap::givesUpOnABrokenLine()
{
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    std::array<std::uint32_t, 1> word{};
    m_settings.disturbed = 1000;
    QCOMPARE(probe->readMem32(Ram, word), ProbeStatus::LinkLost);
    QVERIFY(!probe->isConnected());
    QVERIFY(m_settings.disturbed > 990); // without trying for long

    m_settings.disturbed = 0;
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    m_settings.targetPowered = false;
    QCOMPARE(probe->readMem32(Ram, word), ProbeStatus::LinkLost);
    m_settings.targetPowered = true;
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    m_settings.pluggedIn = false;
    QCOMPARE(probe->readMem32(Ram, word), ProbeStatus::ProbeLost);
}

void TestCmsisDap::neverRepeatsWrites()
{
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    m_settings.disturbed = 1;
    QCOMPARE(probe->writeMem32(Ram, 1), ProbeStatus::LinkLost);
    QCOMPARE(m_settings.writes, 0);
    QCOMPARE(probe->repeatedReads(), 0u);
}

void TestCmsisDap::reconnectsAfterPowerLoss()
{
    const auto probe = makeProbe();
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    FakeDap::powerCycle(*m_dap);
    std::array<std::uint32_t, 1> word{};
    QCOMPARE(probe->readMem32(Ram, word), ProbeStatus::TargetReset);
    QCOMPARE(probe->repeatedReads(), 0u);
    QVERIFY(!probe->isConnected());
    QCOMPARE(probe->connect(), ProbeStatus::Ok);
    QCOMPARE(probe->readMem32(Ram, word), ProbeStatus::Ok);
}

void TestCmsisDap::workerRecoversFromUnplugging()
{
    PollingWorker worker;
    QSignalSpy states(&worker, &PollingWorker::stateChanged);
    QSignalSpy targets(&worker, &PollingWorker::targetFound);
    QSignalSpy snapshots(&worker, &PollingWorker::samplesReady);
    worker.setInterval(5);
    worker.setRanges({{Ram + 0x10, 4}, {Ram + 0x200, 1}});
    worker.start([this] { return makeProbe(); });

    QCOMPARE(targets.size(), 1);
    QCOMPARE(targets[0].at(0).toUInt(), 0x2BA01477u);
    QCOMPARE(targets[0].at(1).toUInt(), cortexm::cpuid::CortexM4);
    QTRY_VERIFY(!snapshots.isEmpty());
    const auto snapshot = snapshots.last().at(0).value<std::vector<Sample>>().back().blocks;
    QCOMPARE(snapshot.size(), 2u);
    QCOMPARE(snapshot[1].bytes, (std::vector<std::uint8_t>{0x00, 0x02, 0x00, 0x20}));

    m_settings.pluggedIn = false;
    QTRY_COMPARE(states.last().at(0).value<PollingWorker::State>(),
                 PollingWorker::State::Reconnecting);
    m_settings.pluggedIn = true;
    snapshots.clear();
    QTRY_VERIFY(!snapshots.isEmpty());
}

void TestCmsisDap::workerReportsDamagedReads()
{
    PollingWorker worker;
    QSignalSpy states(&worker, &PollingWorker::stateChanged);
    QSignalSpy repeats(&worker, &PollingWorker::readsRepeated);
    QSignalSpy losses(&worker, &PollingWorker::linkLost);
    worker.setInterval(5);
    worker.setRanges({{Ram, 4}});
    worker.start([this] { return makeProbe(); });
    QCOMPARE(repeats.size(), 0);

    // The connection stays, and one message is enough for a while.
    m_settings.disturbed = 1;
    QTRY_COMPARE(repeats.size(), 1);
    QCOMPARE(repeats[0].at(0).toInt(), 1);
    m_settings.disturbed = 1;
    QTRY_COMPARE(m_settings.disturbed, 0);
    QTest::qWait(50);
    QCOMPARE(repeats.size(), 1);
    QCOMPARE(states.size(), 1);

    FakeDap::powerCycle(*m_dap);
    QTRY_COMPARE(losses.size(), 1);
    QCOMPARE(losses[0].at(0).value<ProbeStatus>(), ProbeStatus::TargetReset);
    QTRY_COMPARE(states.size(), 3); // reconnecting, connected
    m_settings.pluggedIn = false;
    QTRY_COMPARE(losses.size(), 2);
    QCOMPARE(losses[1].at(0).value<ProbeStatus>(), ProbeStatus::ProbeLost);
}

QTEST_GUILESS_MAIN(TestCmsisDap)
#include "test_cmsis_dap.moc"
