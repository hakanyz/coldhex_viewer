#include "core/CortexMRegisters.h"
#include "core/MockProbe.h"

#include <QtTest>

#include <array>
#include <memory>

using namespace cortexm;

class TestMockProbe : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void requiresConnection();
    void ramStartsAtZero();
    void writesAreLittleEndian();
    void smallWritesKeepNeighbours();
    void readsConsecutiveWords();
    void rejectsMisalignedAccess();
    void rejectsAddressesOutsideRam();
    void linkLossNeedsReconnect();

    void dhcsrIgnoresWriteWithoutKey();
    void haltNeedsDebugEnable();
    void haltAndResume();
    void stepReturnsToHalt();
    void disablingDebugResumes();

    void fpbReportsComparators();
    void fpbCtrlNeedsKey();
    void fpbStoresComparators();

    void usesProgramMemory();
    void movingValuesChange();

private:
    std::uint32_t read(std::uint32_t address);
    void write(std::uint32_t address, std::uint32_t value);

    std::unique_ptr<MockProbe> m_probe;
};

void TestMockProbe::init()
{
    m_probe = std::make_unique<MockProbe>();
    QCOMPARE(m_probe->connect(), ProbeStatus::Ok);
}

std::uint32_t TestMockProbe::read(std::uint32_t address)
{
    std::array<std::uint32_t, 1> word{};
    [&] { QCOMPARE(m_probe->readMem32(address, word), ProbeStatus::Ok); }();
    return word[0];
}

void TestMockProbe::write(std::uint32_t address, std::uint32_t value)
{
    QCOMPARE(m_probe->writeMem32(address, value), ProbeStatus::Ok);
}

void TestMockProbe::requiresConnection()
{
    m_probe->disconnect();
    QVERIFY(!m_probe->isConnected());

    std::array<std::uint32_t, 1> word{};
    QCOMPARE(m_probe->readMem32(MockProbe::RamBase, word), ProbeStatus::NotConnected);
    QCOMPARE(m_probe->writeMem32(MockProbe::RamBase, 1), ProbeStatus::NotConnected);
}

void TestMockProbe::ramStartsAtZero()
{
    QCOMPARE(read(MockProbe::RamBase), 0u);
    QCOMPARE(read(MockProbe::RamBase + MockProbe::RamSize - 4), 0u);
}

void TestMockProbe::writesAreLittleEndian()
{
    const std::uint32_t address = MockProbe::RamBase + 0x100;
    QCOMPARE(m_probe->writeMem8(address, 0x11), ProbeStatus::Ok);
    QCOMPARE(m_probe->writeMem8(address + 1, 0x22), ProbeStatus::Ok);
    QCOMPARE(m_probe->writeMem16(address + 2, 0x4433), ProbeStatus::Ok);
    QCOMPARE(read(address), 0x44332211u);
}

void TestMockProbe::smallWritesKeepNeighbours()
{
    const std::uint32_t address = MockProbe::RamBase + 0x200;
    write(address, 0xAABBCCDD);
    QCOMPARE(m_probe->writeMem8(address + 1, 0x00), ProbeStatus::Ok);
    QCOMPARE(read(address), 0xAABB00DDu);
    QCOMPARE(m_probe->writeMem16(address + 2, 0x1234), ProbeStatus::Ok);
    QCOMPARE(read(address), 0x123400DDu);
}

void TestMockProbe::readsConsecutiveWords()
{
    const std::uint32_t address = MockProbe::RamBase + 0x300;
    write(address, 1);
    write(address + 4, 2);
    write(address + 8, 3);

    std::array<std::uint32_t, 3> words{};
    QCOMPARE(m_probe->readMem32(address, words), ProbeStatus::Ok);
    QCOMPARE(words, (std::array<std::uint32_t, 3>{1, 2, 3}));
}

void TestMockProbe::rejectsMisalignedAccess()
{
    std::array<std::uint32_t, 1> word{};
    QCOMPARE(m_probe->readMem32(MockProbe::RamBase + 2, word), ProbeStatus::Misaligned);
    QCOMPARE(m_probe->writeMem32(MockProbe::RamBase + 1, 0), ProbeStatus::Misaligned);
    QCOMPARE(m_probe->writeMem16(MockProbe::RamBase + 1, 0), ProbeStatus::Misaligned);
}

void TestMockProbe::rejectsAddressesOutsideRam()
{
    const std::uint32_t end = MockProbe::RamBase + MockProbe::RamSize;

    std::array<std::uint32_t, 2> words{};
    QCOMPARE(m_probe->readMem32(MockProbe::RamBase - 4, words), ProbeStatus::BusFault);
    QCOMPARE(m_probe->readMem32(end - 4, words), ProbeStatus::BusFault);
    QCOMPARE(m_probe->writeMem8(end, 0), ProbeStatus::BusFault);
    QCOMPARE(m_probe->writeMem32(0xFFFFFFFC, 0), ProbeStatus::BusFault);
}

void TestMockProbe::linkLossNeedsReconnect()
{
    write(MockProbe::RamBase, 42);

    m_probe->setLinkBroken(true);
    QVERIFY(!m_probe->isConnected());
    std::array<std::uint32_t, 1> word{};
    QCOMPARE(m_probe->readMem32(MockProbe::RamBase, word), ProbeStatus::LinkLost);
    QCOMPARE(m_probe->connect(), ProbeStatus::LinkLost);

    m_probe->setLinkBroken(false);
    QCOMPARE(m_probe->readMem32(MockProbe::RamBase, word), ProbeStatus::NotConnected);
    QCOMPARE(m_probe->connect(), ProbeStatus::Ok);
    QCOMPARE(read(MockProbe::RamBase), 42u);
}

void TestMockProbe::dhcsrIgnoresWriteWithoutKey()
{
    write(dhcsr::Address, dhcsr::CDebugEn | dhcsr::CHalt);
    QCOMPARE(read(dhcsr::Address), dhcsr::SRegRdy);
}

void TestMockProbe::haltNeedsDebugEnable()
{
    write(dhcsr::Address, dhcsr::Key | dhcsr::CHalt);
    QVERIFY(!(read(dhcsr::Address) & dhcsr::SHalt));
}

void TestMockProbe::haltAndResume()
{
    write(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn | dhcsr::CHalt);
    QCOMPARE(read(dhcsr::Address),
             dhcsr::CDebugEn | dhcsr::CHalt | dhcsr::SHalt | dhcsr::SRegRdy);

    write(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn);
    QCOMPARE(read(dhcsr::Address), dhcsr::CDebugEn | dhcsr::SRegRdy);
}

void TestMockProbe::stepReturnsToHalt()
{
    write(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn | dhcsr::CHalt);
    write(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn | dhcsr::CStep);
    QVERIFY(read(dhcsr::Address) & dhcsr::SHalt);
}

void TestMockProbe::disablingDebugResumes()
{
    write(dhcsr::Address, dhcsr::Key | dhcsr::CDebugEn | dhcsr::CHalt);
    write(dhcsr::Address, dhcsr::Key);
    QCOMPARE(read(dhcsr::Address), dhcsr::SRegRdy);
}

void TestMockProbe::fpbReportsComparators()
{
    const std::uint32_t ctrl = read(fpb::CtrlAddress);
    QCOMPARE((ctrl >> 4) & 0xF, std::uint32_t{MockProbe::BreakpointCount});
    QVERIFY(!(ctrl & fpb::CtrlEnable));
}

void TestMockProbe::fpbCtrlNeedsKey()
{
    write(fpb::CtrlAddress, fpb::CtrlEnable);
    QVERIFY(!(read(fpb::CtrlAddress) & fpb::CtrlEnable));

    write(fpb::CtrlAddress, fpb::CtrlKey | fpb::CtrlEnable);
    QVERIFY(read(fpb::CtrlAddress) & fpb::CtrlEnable);
    // The key itself always reads as zero.
    QVERIFY(!(read(fpb::CtrlAddress) & fpb::CtrlKey));
}

void TestMockProbe::fpbStoresComparators()
{
    const std::uint32_t comparator = 0x48000100 | fpb::CompEnable;
    write(fpb::compAddress(0), comparator);
    write(fpb::compAddress(MockProbe::BreakpointCount - 1), comparator + 4);

    QCOMPARE(read(fpb::compAddress(0)), comparator);
    QCOMPARE(read(fpb::compAddress(1)), 0u);
    QCOMPARE(read(fpb::compAddress(MockProbe::BreakpointCount - 1)), comparator + 4);

    std::array<std::uint32_t, 1> word{};
    QCOMPARE(m_probe->readMem32(fpb::compAddress(MockProbe::BreakpointCount), word),
             ProbeStatus::BusFault);
}

void TestMockProbe::usesProgramMemory()
{
    // Two sections with padding between them, and a distant one.
    MockProbe probe({{.range = {0x08000000, 3}, .data = {1, 2, 3}},
                     {.range = {0x08000008, 4}, .data = {4, 5, 6, 7}},
                     {.range = {0xD0000000, 4}}});
    QCOMPARE(probe.connect(), ProbeStatus::Ok);
    std::array<std::uint32_t, 3> words{};
    QCOMPARE(probe.readMem32(0x08000000, words), ProbeStatus::Ok);
    QCOMPARE(words, (std::array<std::uint32_t, 3>{0x00030201, 0, 0x07060504}));
    QCOMPARE(probe.writeMem32(0xD0000000, 1), ProbeStatus::Ok);
    QCOMPARE(probe.writeMem32(MockProbe::RamBase, 1), ProbeStatus::BusFault);
}

void TestMockProbe::movingValuesChange()
{
    MockProbe probe({{.range = {MockProbe::RamBase, 8}}}, {{MockProbe::RamBase}});
    QCOMPARE(probe.connect(), ProbeStatus::Ok);
    QCOMPARE(probe.writeMem32(MockProbe::RamBase, 1000), ProbeStatus::Ok);
    std::array<std::uint32_t, 2> words{};
    QTRY_VERIFY(probe.readMem32(MockProbe::RamBase, words) == ProbeStatus::Ok && words[0] > 1000);
    QVERIFY(words[0] < 1100);
    QCOMPARE(words[1], 0u);
}

QTEST_GUILESS_MAIN(TestMockProbe)
#include "test_mock_probe.moc"
