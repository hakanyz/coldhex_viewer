#include "FakeCpu.h"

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
    void controlsCpu();
    void holdsCpuWhenConnecting_data();
    void holdsCpuWhenConnecting();
    void tellsWhereCpuIsHeld();
    void reachesBreakpoints();
    void forgetsBreakpointsAfterLinkLoss();
    void removesBreakpointsBeforeLeaving();
    void steps();
    void pausesLongSteps();
    void readsRegisters();
    void startsCpuBeforeLeaving_data();
    void startsCpuBeforeLeaving();
    void showsHeldCpuAfterReconnect();
    void warnsIfCpuIsLeftHeld();
    void reportsResetOfTarget();
    void samplesFast_data();
    void samplesFast();
    void readsOnlyFastRangesOften();
    void reportsFailedConnection();
    void reportsWriteResult();
    void comparesProgram();
    void comparesProgramAfterReconnect();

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

    // A main function with three lines, the second one calls a function that never
    // returns.
    ProbeFactory cpuFactory()
    {
        return [this] {
            auto cpu = std::make_unique<FakeCpu>();
            m_cpu = cpu.get();
            cpu->setCode(0x08000100, {0xBF00, 0xF000, 0xF87D, 0xBF00});
            cpu->setCode(0x08000200, {0xE7FE});
            cpu->place(0x08000100);
            return cpu;
        };
    }
    std::shared_ptr<const ElfSymbols> cpuProgram() const
    {
        const std::vector<LineRow> rows{{0x08000100, {0, 1}, true},
                                        {0x08000102, {0, 2}, true},
                                        {0x08000106, {0, 3}, true},
                                        {.address = 0x08000108}};
        const MemoryRegion code{.range = {0x08000100, 8},
                                .data = {0x00, 0xBF, 0x00, 0xF0, 0x7D, 0xF8, 0x00, 0xBF}};
        return std::make_shared<const ElfSymbols>(
            std::vector<TypeInfo>{{.name = "void"}}, std::vector<Variable>{},
            std::vector<std::string>{"a.c"}, rows, std::vector<MemoryRegion>{code});
    }

    MockProbe *m_probe = nullptr;
    FakeCpu *m_cpu = nullptr;
};

void TestWorker::readsPeriodically()
{
    PollingWorker worker;
    QSignalSpy states(&worker, &PollingWorker::stateChanged);
    QSignalSpy snapshots(&worker, &PollingWorker::samplesReady);
    worker.setInterval(5);
    worker.setRanges({{MockProbe::RamBase, 4}});
    worker.start(factory());
    QCOMPARE(states.takeFirst().at(0).value<State>(), State::Connected);

    QCOMPARE(m_probe->writeMem32(MockProbe::RamBase, 0x11223344), ProbeStatus::Ok);
    QTRY_VERIFY(snapshots.size() >= 3);
    const auto snapshot = snapshots.last().at(0).value<std::vector<Sample>>().back().blocks;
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
    QSignalSpy snapshots(worker, &PollingWorker::samplesReady);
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
    QSignalSpy snapshots(&worker, &PollingWorker::samplesReady);
    QSignalSpy failures(&worker, &PollingWorker::writeFailed);
    worker.setInterval(5);
    worker.setRanges({{0x10000000, 4}, {MockProbe::RamBase, 4}});
    worker.start(factory());
    QTRY_VERIFY(!snapshots.isEmpty());
    const auto snapshot = snapshots.last().at(0).value<std::vector<Sample>>().back().blocks;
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
    QSignalSpy snapshots(&worker, &PollingWorker::samplesReady);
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

void TestWorker::controlsCpu()
{
    PollingWorker worker;
    QSignalSpy states(&worker, &PollingWorker::cpuStateChanged);
    QSignalSpy failures(&worker, &PollingWorker::cpuFailed);
    QSignalSpy resets(&worker, &PollingWorker::cpuWasReset);
    worker.pauseCpu(); // not connected: nothing happens
    worker.setInterval(5);
    worker.start(factory());
    worker.pauseCpu();
    worker.startCpu();
    worker.stopCpu();
    worker.startCpu();
    QTest::qWait(500); // reading the state again changes nothing
    worker.stop();
    std::vector<CpuState> seen;
    for (const QList<QVariant> &state : states) {
        seen.push_back(state.at(0).value<CpuState>());
    }
    QCOMPARE(seen, (std::vector<CpuState>{CpuState::Running, CpuState::Paused, CpuState::Running,
                                          CpuState::Stopped, CpuState::Running,
                                          CpuState::Unknown}));
    QCOMPARE(failures.size(), 0);
    QCOMPARE(resets.size(), 0);
}

void TestWorker::holdsCpuWhenConnecting_data()
{
    QTest::addColumn<CpuState>("wanted");
    QTest::newRow("run") << CpuState::Running;
    QTest::newRow("pause") << CpuState::Paused;
    QTest::newRow("stop") << CpuState::Stopped;
}

void TestWorker::holdsCpuWhenConnecting()
{
    QFETCH(const CpuState, wanted);
    PollingWorker worker;
    QSignalSpy states(&worker, &PollingWorker::cpuStateChanged);
    worker.setInterval(5);
    worker.start(factory(), wanted);
    QCOMPARE(states.last().at(0).value<CpuState>(), wanted);

    // Not again after a lost connection: the user has started it meanwhile.
    worker.startCpu();
    m_probe->setLinkBroken(true);
    QTRY_COMPARE(states.last().at(0).value<CpuState>(), CpuState::Unknown);
    m_probe->setLinkBroken(false);
    QTRY_COMPARE(states.last().at(0).value<CpuState>(), CpuState::Running);
    QTest::qWait(300);
    QCOMPARE(states.last().at(0).value<CpuState>(), CpuState::Running);
}

void TestWorker::tellsWhereCpuIsHeld()
{
    PollingWorker worker;
    QSignalSpy places(&worker, &PollingWorker::cpuHeldAt);
    worker.setInterval(5);
    worker.start([this] {
        auto probe = std::make_unique<MockProbe>();
        m_probe = probe.get();
        probe->setPlaces({0x08000100, 0x08000200});
        return probe;
    });
    worker.pauseCpu();
    worker.startCpu();
    worker.pauseCpu();
    QTest::qWait(500); // once per pause, not with every reading of the state
    QCOMPARE(places.size(), 2);
    QCOMPARE(places[0].at(0).toUInt(), 0x08000100u);
    QCOMPARE(places[1].at(0).toUInt(), 0x08000200u);
}

namespace {

// Outlives the probe of the worker, to look at the target afterwards.
class SharedProbe : public IProbe
{
public:
    explicit SharedProbe(std::shared_ptr<MockProbe> target) : m_target(std::move(target)) {}

    ProbeStatus connect() override { return m_target->connect(); }
    void disconnect() override { m_target->disconnect(); }
    bool isConnected() const override { return m_target->isConnected(); }
    ProbeStatus readMem32(std::uint32_t address, std::span<std::uint32_t> words) override
    {
        return m_target->readMem32(address, words);
    }
    ProbeStatus writeMem8(std::uint32_t address, std::uint8_t value) override
    {
        return m_target->writeMem8(address, value);
    }
    ProbeStatus writeMem16(std::uint32_t address, std::uint16_t value) override
    {
        return m_target->writeMem16(address, value);
    }
    ProbeStatus writeMem32(std::uint32_t address, std::uint32_t value) override
    {
        return m_target->writeMem32(address, value);
    }

private:
    std::shared_ptr<MockProbe> m_target;
};

bool isHalted(MockProbe &target)
{
    std::array<std::uint32_t, 1> value{};
    return target.connect() == ProbeStatus::Ok
        && target.readMem32(cortexm::dhcsr::Address, value) == ProbeStatus::Ok
        && (value[0] & cortexm::dhcsr::SHalt);
}

} // namespace

void TestWorker::reachesBreakpoints()
{
    PollingWorker worker;
    QSignalSpy places(&worker, &PollingWorker::cpuHeldAt);
    QSignalSpy capacity(&worker, &PollingWorker::breakpointCapacityFound);
    QSignalSpy failures(&worker, &PollingWorker::breakpointsFailed);
    worker.setInterval(5);
    worker.setBreakpoints({0x08000100}); // not connected: nothing happens
    bool wasKnown = false; // when the processor is shown as running
    connect(&worker, &PollingWorker::cpuStateChanged, this,
            [&] { wasKnown = wasKnown || !capacity.isEmpty(); });
    worker.start(factory());
    QVERIFY(wasKnown);
    QCOMPARE(capacity.size(), 1);
    QCOMPARE(capacity[0].at(0).toInt(), 6);
    worker.setBreakpoints({0x08000100});
    for (int i = 1; i <= 3; ++i) {
        QTRY_COMPARE(places.size(), i); // each time again, also at the same place
        QCOMPARE(places.last().at(0).toUInt(), 0x08000100u);
        worker.startCpu();
    }
    worker.setBreakpoints(std::vector<quint32>(7, 0x08000100));
    QCOMPARE(failures.size(), 1);
}

void TestWorker::forgetsBreakpointsAfterLinkLoss()
{
    PollingWorker worker;
    QSignalSpy capacity(&worker, &PollingWorker::breakpointCapacityFound);
    QSignalSpy states(&worker, &PollingWorker::stateChanged);
    worker.setInterval(5);
    worker.start(factory());
    worker.setBreakpoints({0x08000100});
    m_probe->setLinkBroken(true);
    QTRY_COMPARE(states.last().at(0).value<State>(), State::Reconnecting);
    m_probe->setLinkBroken(false);
    QTRY_COMPARE(states.last().at(0).value<State>(), State::Connected);
    QCOMPARE(capacity.size(), 2); // told again
    QCOMPARE(word(cortexm::fpb::Comp0Address), 0u);
    QVERIFY(!m_probe->wasInDanger());
}

void TestWorker::removesBreakpointsBeforeLeaving()
{
    const auto target = std::make_shared<MockProbe>();
    auto worker = std::make_unique<PollingWorker>();
    worker->start([&] { return std::make_unique<SharedProbe>(target); });
    worker->setBreakpoints({0x08000100});
    worker.reset(); // the program is closed
    QVERIFY(!isHalted(*target));
    std::array<std::uint32_t, 1> value{1};
    QCOMPARE(target->readMem32(cortexm::fpb::Comp0Address, value), ProbeStatus::Ok);
    QCOMPARE(value[0], 0u);
    QVERIFY(!target->wasInDanger());
}

void TestWorker::steps()
{
    PollingWorker worker;
    QSignalSpy states(&worker, &PollingWorker::cpuStateChanged);
    QSignalSpy places(&worker, &PollingWorker::cpuHeldAt);
    QSignalSpy problems(&worker, &PollingWorker::stepFailed);
    const auto program = cpuProgram();
    worker.stepCpu(StepKind::Over, program); // not connected: nothing happens
    worker.setInterval(5);
    worker.start(cpuFactory());
    QCOMPARE(places.size(), 1);
    worker.stepCpu(StepKind::Over, program);
    worker.stepCpu(StepKind::Over, program); // too fast, only one is done
    QTRY_COMPARE(places.size(), 2);
    QCOMPARE(places[1].at(0).toUInt(), 0x08000102u);
    QTest::qWait(300);
    QCOMPARE(places.size(), 2);
    QCOMPARE(states.size(), 1); // always paused, nothing flickers
    QCOMPARE(problems.size(), 0);

    worker.stepCpu(StepKind::Out, program);
    QTRY_COMPARE(problems.size(), 1);
    QCOMPARE(problems[0].at(0).value<CpuStepper::State>(), CpuStepper::State::NoCaller);
    QTRY_COMPARE(places.size(), 3);

    // Running, there is nothing to step.
    worker.startCpu();
    worker.stepCpu(StepKind::Over, program);
    QTest::qWait(100);
    QCOMPARE(states.last().at(0).value<CpuState>(), CpuState::Running);
}

void TestWorker::pausesLongSteps()
{
    PollingWorker worker;
    QSignalSpy states(&worker, &PollingWorker::cpuStateChanged);
    QSignalSpy places(&worker, &PollingWorker::cpuHeldAt);
    const auto program = cpuProgram();
    const auto state = [&] { return states.last().at(0).value<CpuState>(); };
    worker.setInterval(5);
    worker.start(cpuFactory());
    m_cpu->place(0x08000102);
    worker.stepCpu(StepKind::Over, program);
    QTRY_COMPARE(state(), CpuState::Running);
    QCOMPARE(m_cpu->breakpointsInUse(), 1);
    worker.pauseCpu();
    QCOMPARE(state(), CpuState::Paused);
    QCOMPARE(places.last().at(0).toUInt(), 0x08000200u);
    QCOMPARE(m_cpu->breakpointsInUse(), 0);

    // Resume lets it run on, without a breakpoint.
    m_cpu->place(0x08000102);
    worker.stepCpu(StepKind::Over, program);
    QTRY_COMPARE(state(), CpuState::Running);
    worker.startCpu();
    QCOMPARE(m_cpu->breakpointsInUse(), 0);
    QTest::qWait(300);
    QCOMPARE(state(), CpuState::Running);

    // A lost link ends the step, too.
    worker.pauseCpu();
    m_cpu->place(0x08000102);
    worker.stepCpu(StepKind::Over, program);
    QTRY_COMPARE(state(), CpuState::Running);
    m_cpu->isBroken = true;
    QTRY_COMPARE(state(), CpuState::Unknown);
    m_cpu->isBroken = false;
    QTRY_COMPARE_WITH_TIMEOUT(state(), CpuState::Running, 3000);
    QCOMPARE(m_cpu->breakpointsInUse(), 0);
}

void TestWorker::readsRegisters()
{
    PollingWorker worker;
    QSignalSpy registers(&worker, &PollingWorker::registersRead);
    const auto program = cpuProgram();
    worker.setInterval(5);
    worker.start(cpuFactory());
    QCOMPARE(registers.size(), 0); // nobody looks at them
    worker.setRegisters(PollingWorker::Registers::WithoutFloats);
    QCOMPARE(registers.size(), 1); // at once, it stands still
    QCOMPARE(registers[0].at(0).value<CpuRegisters>().general[15], 0x08000100u);
    worker.stepCpu(StepKind::OverInstruction, program);
    QTRY_COMPARE(registers.size(), 2);
    QCOMPARE(registers[1].at(0).value<CpuRegisters>().general[15], 0x08000102u);
    m_cpu->hasFloats = true;
    worker.setRegisters(PollingWorker::Registers::All);
    QCOMPARE(registers.size(), 3);
    QCOMPARE(registers[2].at(0).value<CpuRegisters>().floats.size(), 33u);
    worker.setRegisters(PollingWorker::Registers::None);
    worker.stepCpu(StepKind::IntoInstruction, program);
    QTest::qWait(300);
    QCOMPARE(registers.size(), 3);
}

void TestWorker::startsCpuBeforeLeaving_data()
{
    QTest::addColumn<bool>("stopped");
    QTest::addColumn<bool>("destroyed");
    QTest::newRow("paused, disconnect") << false << false;
    QTest::newRow("stopped, disconnect") << true << false;
    QTest::newRow("paused, program closed") << false << true;
    QTest::newRow("stopped, program closed") << true << true;
}

void TestWorker::startsCpuBeforeLeaving()
{
    QFETCH(const bool, stopped);
    QFETCH(const bool, destroyed);
    const auto target = std::make_shared<MockProbe>();
    auto worker = std::make_unique<PollingWorker>();
    worker->start([&] { return std::make_unique<SharedProbe>(target); });
    stopped ? worker->stopCpu() : worker->pauseCpu();
    QVERIFY(isHalted(*target));
    if (destroyed) {
        worker.reset();
    } else {
        worker->stop();
    }
    QVERIFY(!isHalted(*target));
}

void TestWorker::showsHeldCpuAfterReconnect()
{
    PollingWorker worker;
    QSignalSpy states(&worker, &PollingWorker::cpuStateChanged);
    worker.setInterval(5);
    worker.start(factory());
    worker.stopCpu();
    states.clear();
    m_probe->setLinkBroken(true);
    QTRY_COMPARE(states.size(), 1);
    QCOMPARE(states.takeFirst().at(0).value<CpuState>(), CpuState::Unknown);
    m_probe->setLinkBroken(false);
    QTRY_COMPARE(states.size(), 1);
    QCOMPARE(states.takeFirst().at(0).value<CpuState>(), CpuState::Stopped);
    worker.startCpu();
    QCOMPARE(states.takeFirst().at(0).value<CpuState>(), CpuState::Running);
}

void TestWorker::warnsIfCpuIsLeftHeld()
{
    PollingWorker worker;
    QSignalSpy left(&worker, &PollingWorker::cpuLeftHeld);
    worker.start(factory());
    worker.pauseCpu();
    m_probe->setLinkBroken(true);
    worker.stop();
    QCOMPARE(left.size(), 1);
    worker.start(factory());
    worker.stop();
    QCOMPARE(left.size(), 1);
}

void TestWorker::reportsResetOfTarget()
{
    PollingWorker worker;
    QSignalSpy resets(&worker, &PollingWorker::cpuWasReset);
    worker.setInterval(5);
    worker.start([this] {
        auto probe = std::make_unique<MockProbe>();
        m_probe = probe.get();
        probe->resetTarget(); // before connecting: of no interest
        return probe;
    });
    QTest::qWait(300);
    QCOMPARE(resets.size(), 0);
    m_probe->resetTarget();
    QTRY_COMPARE(resets.size(), 1);
}

void TestWorker::pauseStopsSnapshots()
{
    PollingWorker worker;
    QSignalSpy snapshots(&worker, &PollingWorker::samplesReady);
    worker.setInterval(5);
    worker.setRanges({{MockProbe::RamBase, 4}});
    worker.setPaused(true);
    worker.start(factory());
    QTest::qWait(50);
    QCOMPARE(snapshots.size(), 0);
    worker.setPaused(false);
    QTRY_VERIFY(!snapshots.isEmpty());
}

void TestWorker::samplesFast_data()
{
    QTest::addColumn<int>("interval");
    QTest::addColumn<int>("expected"); // in half a second, with much reserve
    QTest::newRow("50 Hz") << 20 << 10;
    QTest::newRow("100 Hz") << 10 << 30;
    QTest::newRow("200 Hz") << 5 << 60;
    QTest::newRow("1000 Hz") << 1 << 150;
    QTest::newRow("fastest") << 0 << 500;
}

void TestWorker::samplesFast()
{
    QFETCH(int, interval);
    QFETCH(int, expected);
    PollingWorker worker;
    int signalCount = 0;
    std::vector<double> times;
    connect(&worker, &PollingWorker::samplesReady, this, [&](const std::vector<Sample> &samples) {
        ++signalCount;
        QVERIFY(samples.size() <= 80);
        for (const Sample &sample : samples) {
            times.push_back(sample.time);
        }
    });
    worker.setInterval(interval);
    worker.setRanges({{MockProbe::RamBase, 4}});
    worker.start(factory());
    QTest::qWait(500);
    worker.stop(); // sends the rest
    QVERIFY(static_cast<int>(times.size()) >= expected);
    // Few signals, whatever the rate is, and no sample is lost or out of order.
    QVERIFY(signalCount <= 40);
    QVERIFY(std::is_sorted(times.begin(), times.end()));
}

void TestWorker::readsOnlyFastRangesOften()
{
    PollingWorker worker;
    std::vector<Sample> samples;
    connect(&worker, &PollingWorker::samplesReady, this, [&](const std::vector<Sample> &more) {
        samples.insert(samples.end(), more.begin(), more.end());
    });
    const MemoryRange fast{MockProbe::RamBase + 0x100, 4};
    worker.setInterval(1);
    worker.setRanges({{MockProbe::RamBase, 4}, fast}, {fast});
    worker.start(factory());
    QTest::qWait(400);
    worker.stop();
    int complete = 0;
    for (const Sample &sample : samples) {
        std::uint32_t offset = 0;
        QVERIFY(findBlock(sample.blocks, fast, offset));
        QCOMPARE(sample.blocks.size(), sample.isComplete ? 2u : 1u);
        complete += sample.isComplete;
    }
    QVERIFY(samples.front().isComplete);
    QVERIFY(complete >= 3 && complete <= 9);
    QVERIFY(static_cast<int>(samples.size()) > 5 * complete);

    // A slow rate reads everything each time.
    samples.clear();
    worker.setInterval(30);
    worker.start(factory());
    QTest::qWait(200);
    worker.stop();
    QVERIFY(!samples.empty());
    QVERIFY(std::all_of(samples.begin(), samples.end(),
                        [](const Sample &sample) { return sample.isComplete; }));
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

void TestWorker::reportsWriteResult()
{
    PollingWorker worker;
    QSignalSpy done(&worker, &PollingWorker::writeDone);
    QSignalSpy failures(&worker, &PollingWorker::writeFailed);
    worker.write({MockProbe::RamBase, {1}, {0xFF}}, "a: 0 -> 1");
    QCOMPARE(failures.size(), 1);
    QCOMPARE(failures[0].at(0).toString(), "a: 0 -> 1");
    QCOMPARE(failures[0].at(2).value<ProbeStatus>(), ProbeStatus::NotConnected);

    worker.start(factory());
    worker.write({MockProbe::RamBase, {1}, {0xFF}}, "b: 0 -> 1");
    QCOMPARE(done.size(), 1);
    QCOMPARE(done[0].at(0).toString(), "b: 0 -> 1");

    worker.write({0x10000000, {1}, {0xFF}}, "c: 0 -> 1");
    QCOMPARE(done.size(), 1);
    QCOMPARE(failures.size(), 2);
    QCOMPARE(failures[1].at(1).toUInt(), 0x10000000u);
    QCOMPARE(failures[1].at(2).value<ProbeStatus>(), ProbeStatus::BusFault);
}

void TestWorker::comparesProgram()
{
    using Check = PollingWorker::ProgramCheck;
    // Starts and ends inside a word, and takes several pieces.
    std::vector<std::uint8_t> code(5001);
    for (std::size_t i = 0; i < code.size(); ++i) {
        code[i] = static_cast<std::uint8_t>(i * 7);
    }
    const MemoryRegion program{.range = {0x08000002, 5001}, .data = code};

    PollingWorker worker;
    QSignalSpy checks(&worker, &PollingWorker::programChecked);
    QSignalSpy snapshots(&worker, &PollingWorker::samplesReady);
    worker.setInterval(5);
    worker.setRanges({{0x08000000, 4}});
    worker.setProgram({program});
    worker.start([&] { return std::make_unique<MockProbe>(std::vector{program}); });
    QTRY_COMPARE(checks.size(), 1);
    QCOMPARE(checks[0].at(0).value<Check>(), Check::Same);
    QTRY_VERIFY(!snapshots.isEmpty());

    // Another program, while connected. The last byte counts too.
    MemoryRegion other = program;
    other.data.back() ^= 1;
    worker.setProgram({other});
    QTRY_COMPARE(checks.size(), 2);
    QCOMPARE(checks[1].at(0).value<Check>(), Check::Different);
    QCOMPARE(checks[1].at(1).toUInt(), 0x08000002u + 5000);

    // A part that cannot be read does not hide a difference behind it.
    const MemoryRegion missing{.range = {0x00100000, 4}, .data = {1, 2, 3, 4}};
    worker.setProgram({missing, program});
    QTRY_COMPARE(checks.size(), 3);
    QCOMPARE(checks[2].at(0).value<Check>(), Check::Unreadable);
    QCOMPARE(checks[2].at(1).toUInt(), 0x00100000u);
    worker.setProgram({missing, other});
    QTRY_COMPARE(checks.size(), 4);
    QCOMPARE(checks[3].at(0).value<Check>(), Check::Different);

    worker.setProgram({});
    QTest::qWait(50);
    QCOMPARE(checks.size(), 4);
}

void TestWorker::comparesProgramAfterReconnect()
{
    PollingWorker worker;
    QSignalSpy checks(&worker, &PollingWorker::programChecked);
    worker.setInterval(5);
    worker.setProgram({{.range = {MockProbe::RamBase, 4}, .data = {0, 0, 0, 0}}});
    worker.start(factory());
    QTRY_COMPARE(checks.size(), 1);

    m_probe->setLinkBroken(true);
    QTest::qWait(50);
    m_probe->setLinkBroken(false);
    QTRY_COMPARE(checks.size(), 2);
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
