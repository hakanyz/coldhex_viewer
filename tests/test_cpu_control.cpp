#include "core/CortexMRegisters.h"
#include "core/CpuControl.h"
#include "core/MockProbe.h"

#include <QtTest>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

using namespace cortexm;

namespace {

// Passes everything on to the mock probe, but can lose or damage writes.
class TroubledProbe : public IProbe
{
public:
    MockProbe target;
    // Returns nothing to pass the write on.
    std::function<std::optional<ProbeStatus>(std::uint32_t address, std::uint32_t value)> onWrite;

    ProbeStatus connect() override { return target.connect(); }
    void disconnect() override { target.disconnect(); }
    bool isConnected() const override { return target.isConnected(); }
    ProbeStatus readMem32(std::uint32_t address, std::span<std::uint32_t> words) override
    {
        return target.readMem32(address, words);
    }
    ProbeStatus writeMem8(std::uint32_t address, std::uint8_t value) override
    {
        return target.writeMem8(address, value);
    }
    ProbeStatus writeMem16(std::uint32_t address, std::uint16_t value) override
    {
        return target.writeMem16(address, value);
    }
    ProbeStatus writeMem32(std::uint32_t address, std::uint32_t value) override
    {
        if (onWrite) {
            if (const auto status = onWrite(address, value)) {
                return *status;
            }
        }
        return target.writeMem32(address, value);
    }
};

} // namespace

// Starting, pausing and stopping the processor.
class TestCpuControl : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void pausesAndGoesOn();
    void stopsAtTheBeginning();
    void keepsForeignSettings();
    void leavesForeignHaltAlone();
    void releasesOnlyWhatItHolds();
    void noticesReset();
    void noticesWatchdogWhilePaused();
    void reportsMissingReaction_data();
    void reportsMissingReaction();
    void survivesLostAnswerOfReset();
    void cleansUpAfterInterruptedStop();
    void releasesAfterReconnect();
    void tellsWhereItStands();

private:
    std::uint32_t read(std::uint32_t address)
    {
        std::array<std::uint32_t, 1> value{};
        return m_probe->readMem32(address, value) == ProbeStatus::Ok ? value[0] : 0xDEADBEEF;
    }
    // Without the bit that is cleared by reading.
    bool isHalted() { return (read(dhcsr::Address) & dhcsr::SHalt) != 0; }
    bool isDebugEnabled() { return (read(dhcsr::Address) & dhcsr::CDebugEn) != 0; }

    std::unique_ptr<TroubledProbe> m_probe;
    std::unique_ptr<CpuControl> m_cpu;
};

void TestCpuControl::init()
{
    m_probe = std::make_unique<TroubledProbe>();
    m_cpu = std::make_unique<CpuControl>(*m_probe);
    QCOMPARE(m_probe->connect(), ProbeStatus::Ok);
}

void TestCpuControl::pausesAndGoesOn()
{
    QCOMPARE(m_cpu->read().state, CpuState::Running);
    QCOMPARE(m_probe->writeMem32(MockProbe::RamBase, 7), ProbeStatus::Ok);
    QVERIFY(m_cpu->pause().done);
    QCOMPARE(m_cpu->read().state, CpuState::Paused);
    QVERIFY(m_cpu->isHeld());
    QVERIFY(isHalted());

    QVERIFY(m_cpu->start().done);
    QCOMPARE(m_cpu->read().state, CpuState::Running);
    QVERIFY(!m_cpu->isHeld());
    QCOMPARE(read(MockProbe::RamBase), 7u); // no reset
    QVERIFY(!isDebugEnabled()); // no trace is left
}

void TestCpuControl::stopsAtTheBeginning()
{
    QCOMPARE(m_probe->writeMem32(MockProbe::RamBase, 7), ProbeStatus::Ok);
    QVERIFY(m_cpu->stop().done);
    const CpuControl::Reading reading = m_cpu->read();
    QCOMPARE(reading.state, CpuState::Stopped);
    QVERIFY(!reading.wasReset); // it was us
    QVERIFY(isHalted());
    QCOMPARE(read(MockProbe::RamBase), 0u);
    QCOMPARE(read(demcr::Address), 0u);

    QVERIFY(m_cpu->start().done);
    QCOMPARE(m_cpu->read().state, CpuState::Running);

    // Also from a pause, and twice.
    QVERIFY(m_cpu->pause().done);
    QVERIFY(m_cpu->stop().done);
    QVERIFY(m_cpu->stop().done);
    QCOMPARE(m_cpu->read().state, CpuState::Stopped);
    QVERIFY(m_cpu->start().done);
    QVERIFY(!isDebugEnabled());
}

void TestCpuControl::keepsForeignSettings()
{
    // Another debugger left these.
    constexpr std::uint32_t TraceEnable = 1u << 24;
    QCOMPARE(m_probe->writeMem32(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn), ProbeStatus::Ok);
    QCOMPARE(m_probe->writeMem32(demcr::Address, TraceEnable), ProbeStatus::Ok);
    QVERIFY(m_cpu->stop().done);
    QVERIFY(m_cpu->start().done);
    QVERIFY(isDebugEnabled());
    QCOMPARE(read(demcr::Address), TraceEnable);
}

void TestCpuControl::leavesForeignHaltAlone()
{
    QCOMPARE(m_probe->writeMem32(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn | dhcsr::CHalt),
             ProbeStatus::Ok);
    QCOMPARE(m_cpu->read().state, CpuState::Paused);
    QVERIFY(m_cpu->release());
    QVERIFY(isHalted());
    // But the user can start it.
    QVERIFY(m_cpu->start().done);
    QVERIFY(!isHalted());
}

void TestCpuControl::releasesOnlyWhatItHolds()
{
    QVERIFY(m_cpu->release()); // nothing to do
    QVERIFY(m_cpu->pause().done);
    QVERIFY(m_cpu->release());
    QVERIFY(!isHalted());
    QVERIFY(m_cpu->stop().done);
    QVERIFY(m_cpu->release());
    QVERIFY(!isHalted());
}

void TestCpuControl::noticesReset()
{
    m_probe->target.resetTarget();
    QVERIFY(m_cpu->read().wasReset);
    QVERIFY(!m_cpu->read().wasReset);
}

void TestCpuControl::noticesWatchdogWhilePaused()
{
    QVERIFY(m_cpu->pause().done);
    m_probe->target.resetTarget();
    const CpuControl::Reading reading = m_cpu->read();
    QVERIFY(reading.wasReset);
    QCOMPARE(reading.state, CpuState::Running);
    QVERIFY(!m_cpu->isHeld());
    QVERIFY(!isDebugEnabled());
}

void TestCpuControl::reportsMissingReaction_data()
{
    QTest::addColumn<std::uint32_t>("ignored"); // writes to this register
    QTest::newRow("halt") << dhcsr::Address;
    QTest::newRow("reset") << aircr::Address;
    QTest::newRow("stop after reset") << demcr::Address;
}

void TestCpuControl::reportsMissingReaction()
{
    QFETCH(const std::uint32_t, ignored);
    m_probe->onWrite = [&](std::uint32_t address, std::uint32_t) {
        return address == ignored ? std::optional(ProbeStatus::Ok) : std::nullopt;
    };
    const CpuControl::Result result = m_cpu->stop();
    QVERIFY(!result.done);
    QCOMPARE(result.status, ProbeStatus::Ok);
    m_probe->onWrite = {};
    // What is shown is what the target says.
    QCOMPARE(m_cpu->read().state == CpuState::Paused, isHalted());
    QVERIFY(m_cpu->release());
    QVERIFY(!isHalted());
    QCOMPARE(read(demcr::Address), 0u);
}

void TestCpuControl::survivesLostAnswerOfReset()
{
    m_probe->onWrite = [&](std::uint32_t address,
                           std::uint32_t value) -> std::optional<ProbeStatus> {
        if (address != aircr::Address) {
            return std::nullopt;
        }
        const ProbeStatus status = m_probe->target.writeMem32(address, value);
        m_probe->target.disconnect();
        return status == ProbeStatus::Ok ? ProbeStatus::LinkLost : status;
    };
    QVERIFY(m_cpu->stop().done);
    QCOMPARE(m_cpu->read().state, CpuState::Stopped);
}

void TestCpuControl::cleansUpAfterInterruptedStop()
{
    m_probe->onWrite = [&](std::uint32_t address, std::uint32_t) -> std::optional<ProbeStatus> {
        if (address != aircr::Address) {
            return std::nullopt;
        }
        m_probe->target.setLinkBroken(true); // the cable is pulled
        return ProbeStatus::LinkLost;
    };
    const CpuControl::Result result = m_cpu->stop();
    QVERIFY(!result.done);
    QVERIFY(IProbe::isConnectionError(result.status));
    QVERIFY(!m_cpu->release()); // cannot be reached

    m_probe->target.setLinkBroken(false);
    m_probe->onWrite = {};
    QCOMPARE(m_probe->connect(), ProbeStatus::Ok);
    QCOMPARE(m_cpu->read().state, CpuState::Paused);
    QVERIFY(m_cpu->start().done);
    // The next reset of the program does not halt it.
    QCOMPARE(read(demcr::Address), 0u);
}

void TestCpuControl::releasesAfterReconnect()
{
    QVERIFY(m_cpu->pause().done);
    m_probe->disconnect();
    QVERIFY(m_cpu->release()); // connects for this
    QCOMPARE(m_probe->connect(), ProbeStatus::Ok);
    QVERIFY(!isHalted());
}

void TestCpuControl::tellsWhereItStands()
{
    m_probe->target.setPlaces({0x08000100, 0x08000200});
    QVERIFY(!m_cpu->programCounter().value); // it runs
    QVERIFY(m_cpu->pause().done);
    QCOMPARE(m_cpu->programCounter().value, 0x08000100u);
    QCOMPARE(m_cpu->programCounter().value, 0x08000100u);
    QVERIFY(m_cpu->start().done);
    QVERIFY(m_cpu->pause().done);
    QCOMPARE(m_cpu->programCounter().value, 0x08000200u);
    // The reset vector, here from empty memory.
    QVERIFY(m_cpu->stop().done);
    QCOMPARE(m_cpu->programCounter().value, 0u);
    m_probe->target.setLinkBroken(true);
    QVERIFY(IProbe::isConnectionError(m_cpu->programCounter().status));
}

QTEST_GUILESS_MAIN(TestCpuControl)
#include "test_cpu_control.moc"
