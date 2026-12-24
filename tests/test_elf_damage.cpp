#include "core/ElfSymbolParser.h"

#include <QtTest>

#include <random>

// Damaged input must give a result or an error, never a crash or an endless loop.
// CTest runs every row as a test of its own, so that they run in parallel.
class TestElfDamage : public QObject
{
    Q_OBJECT

private slots:
    void survivesDamagedFiles_data();
    void survivesDamagedFiles();
};

void TestElfDamage::survivesDamagedFiles_data()
{
    QTest::addColumn<QString>("name");
    for (const char *name : {"sample", "sample_dwarf4", "sample_cpp"}) {
        QTest::newRow(name) << name;
    }
}

void TestElfDamage::survivesDamagedFiles()
{
    QFETCH(QString, name);
    QFile original(QStringLiteral(COLDHEX_FIXTURE_DIR "/%1.elf").arg(name));
    QVERIFY(original.open(QIODevice::ReadOnly));
    const QByteArray bytes = original.readAll();

    // The first page holds the ELF header, which test_elf_parser covers.
    constexpr qsizetype FirstPosition = 0x1000;
    QVERIFY(bytes.size() > FirstPosition);

    std::mt19937 random(1); // fixed seed, so a failure can be repeated
    for (int round = 0; round < 300; ++round) {
        QByteArray damaged = bytes;
        for (int i = 0; i < 8; ++i) {
            const auto offset = qsizetype(random() % quint32(bytes.size() - FirstPosition));
            damaged[FirstPosition + offset] = char(random());
        }

        QTemporaryFile file;
        QVERIFY(file.open());
        QCOMPARE(file.write(damaged), damaged.size());
        file.close();

        const ElfParseResult result = ElfSymbolParser::parse(file.fileName().toStdU16String());
        QCOMPARE(result.symbols != nullptr, result.error == ElfError::None);
    }
}

QTEST_GUILESS_MAIN(TestElfDamage)
#include "test_elf_damage.moc"
