#include <QtTest>

#include <hidapi.h>
#include <libdwarf.h>
#include <libusb.h>

// Checks that the third-party libraries are linked, start, and have the
// version we pinned. No probe has to be connected.
class TestDependencies : public QObject
{
    Q_OBJECT

private slots:
    void libdwarfOpensFixture();
    void hidapiStarts();
    void libusbStarts();
};

void TestDependencies::libdwarfOpensFixture()
{
    QCOMPARE(dwarf_package_version(), "2.3.4");

    Dwarf_Debug debug = nullptr;
    Dwarf_Error error = nullptr;
    const int result = dwarf_init_path(COLDHEX_FIXTURE_DIR "/sample.elf", nullptr, 0,
                                       DW_GROUPNUMBER_ANY, nullptr, nullptr, &debug, &error);
    QCOMPARE(result, DW_DLV_OK);
    dwarf_finish(debug);
}

void TestDependencies::hidapiStarts()
{
    QCOMPARE(hid_version_str(), "0.15.0");
    QCOMPARE(hid_init(), 0);
    QCOMPARE(hid_exit(), 0);
}

void TestDependencies::libusbStarts()
{
    const libusb_version *version = libusb_get_version();
    QCOMPARE(int(version->major), 1);
    QCOMPARE(int(version->minor), 0);
    QCOMPARE(int(version->micro), 30);

    // libusb_init() is not called: it may fail on CI machines without USB.
}

QTEST_GUILESS_MAIN(TestDependencies)
#include "test_dependencies.moc"
