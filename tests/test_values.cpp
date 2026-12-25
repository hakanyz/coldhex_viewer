#include "core/Memory.h"
#include "core/ValueFormat.h"

#include <QtTest>

// Converting between bytes and text, and planning memory reads.
class TestValues : public QObject
{
    Q_OBJECT

private slots:
    void formats_data();
    void formats();
    void parses_data();
    void parses();
    void rejects_data();
    void rejects();
    void bitFieldRoundTrip();
    void enumNames();
    void texts_data();
    void texts();
    void plansReads();
    void findsBlocks();
};

namespace {

using Bytes = std::vector<std::uint8_t>;

const TypeInfo U8{.kind = TypeKind::UnsignedInt, .name = "uint8_t", .size = 1};
const TypeInfo I8{.kind = TypeKind::SignedInt, .name = "int8_t", .size = 1};
const TypeInfo Char{
    .kind = TypeKind::UnsignedInt, .name = "char", .size = 1, .isCharacter = true};
const TypeInfo I16{.kind = TypeKind::SignedInt, .name = "int16_t", .size = 2};
const TypeInfo U32{.kind = TypeKind::UnsignedInt, .name = "uint32_t", .size = 4};
const TypeInfo I64{.kind = TypeKind::SignedInt, .name = "int64_t", .size = 8};
const TypeInfo F32{.kind = TypeKind::Float, .name = "float", .size = 4};
const TypeInfo F64{.kind = TypeKind::Float, .name = "double", .size = 8};
const TypeInfo Boolean{.kind = TypeKind::Bool, .name = "bool", .size = 1};
const TypeInfo Pointer{.kind = TypeKind::Pointer, .name = "void *", .size = 4};
const TypeInfo Mode{.kind = TypeKind::Enum,
                    .name = "Mode",
                    .size = 1,
                    .enumerators = {{"MODE_OFF", 0}, {"MODE_FAULT", -1}}};

} // namespace

Q_DECLARE_METATYPE(const TypeInfo *)

void TestValues::formats_data()
{
    QTest::addColumn<const TypeInfo *>("type");
    QTest::addColumn<Bytes>("bytes");
    QTest::addColumn<NumberFormat>("format");
    QTest::addColumn<QString>("text");

    QTest::newRow("u8") << &U8 << Bytes{200} << NumberFormat::Dec << "200";
    QTest::newRow("u8 hex") << &U8 << Bytes{0x0A} << NumberFormat::Hex << "0x0A";
    QTest::newRow("u8 bin") << &U8 << Bytes{5} << NumberFormat::Bin << "0b00000101";
    QTest::newRow("i8") << &I8 << Bytes{0xFF} << NumberFormat::Dec << "-1";
    QTest::newRow("i8 hex") << &I8 << Bytes{0xFF} << NumberFormat::Hex << "0xFF";
    QTest::newRow("i16") << &I16 << Bytes{0x00, 0x80} << NumberFormat::Dec << "-32768";
    QTest::newRow("u32 hex") << &U32 << Bytes{0xF1, 0xA3, 0, 0} << NumberFormat::Hex << "0x0000A3F1";
    QTest::newRow("i64") << &I64 << Bytes(8, 0xFF) << NumberFormat::Dec << "-1";
    QTest::newRow("float") << &F32 << Bytes{0, 0, 0xC0, 0x3F} << NumberFormat::Dec << "1.5";
    QTest::newRow("float hex") << &F32 << Bytes{0, 0, 0xC0, 0x3F} << NumberFormat::Hex << "0x3FC00000";
    QTest::newRow("double") << &F64 << Bytes{0, 0, 0, 0, 0, 0, 2, 0x40} << NumberFormat::Dec << "2.25";
    QTest::newRow("bool") << &Boolean << Bytes{1} << NumberFormat::Dec << "true";
    QTest::newRow("char") << &Char << Bytes{65} << NumberFormat::Dec << "65 'A'";
    QTest::newRow("char hex") << &Char << Bytes{65} << NumberFormat::Hex << "0x41 'A'";
    QTest::newRow("char end") << &Char << Bytes{0} << NumberFormat::Dec << "0 '\\0'";
    QTest::newRow("char quote") << &Char << Bytes{39} << NumberFormat::Dec << "39 '\\''";
    QTest::newRow("char byte") << &Char << Bytes{0xE7} << NumberFormat::Dec << "231 '\\xE7'";
    QTest::newRow("odd bool") << &Boolean << Bytes{7} << NumberFormat::Dec << "7";
    QTest::newRow("pointer") << &Pointer << Bytes{0x18, 0, 0, 0x20} << NumberFormat::Dec << "0x20000018";
}

void TestValues::formats()
{
    QFETCH(const TypeInfo *, type);
    QFETCH(Bytes, bytes);
    QFETCH(NumberFormat, format);
    QFETCH(QString, text);
    QCOMPARE(valueSize(*type, {}), std::uint32_t(bytes.size()));
    QCOMPARE(QString::fromStdString(formatValue(*type, {}, bytes, format)), text);
}

void TestValues::parses_data()
{
    QTest::addColumn<const TypeInfo *>("type");
    QTest::addColumn<QString>("text");
    QTest::addColumn<Bytes>("bytes");

    QTest::newRow("decimal") << &U8 << "255" << Bytes{255};
    QTest::newRow("spaces") << &U8 << "  7 " << Bytes{7};
    QTest::newRow("hex") << &U32 << "0x1f" << Bytes{0x1F, 0, 0, 0};
    QTest::newRow("binary") << &U8 << "0b101" << Bytes{5};
    QTest::newRow("negative") << &I16 << "-2" << Bytes{0xFE, 0xFF};
    QTest::newRow("smallest") << &I8 << "-128" << Bytes{0x80};
    QTest::newRow("bits of a signed type") << &I8 << "0xFF" << Bytes{0xFF};
    QTest::newRow("largest 64-bit") << &I64 << "9223372036854775807"
                                    << Bytes{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F};
    QTest::newRow("float") << &F32 << "1.5" << Bytes{0, 0, 0xC0, 0x3F};
    QTest::newRow("float exponent") << &F32 << "+15e-1" << Bytes{0, 0, 0xC0, 0x3F};
    QTest::newRow("double") << &F64 << "2.25" << Bytes{0, 0, 0, 0, 0, 0, 2, 0x40};
    QTest::newRow("true") << &Boolean << "true" << Bytes{1};
    QTest::newRow("zero") << &Boolean << "0" << Bytes{0};
    QTest::newRow("enum name") << &Mode << "MODE_FAULT" << Bytes{0xFF};
    QTest::newRow("enum number") << &Mode << "3" << Bytes{3};
    QTest::newRow("char quoted") << &Char << "'5'" << Bytes{'5'};
    QTest::newRow("char alone") << &Char << "B" << Bytes{'B'};
    QTest::newRow("char number") << &Char << "5" << Bytes{5};
    QTest::newRow("char space") << &Char << "' '" << Bytes{' '};
    QTest::newRow("char escape") << &Char << "'\\n'" << Bytes{'\n'};
    QTest::newRow("char end") << &Char << "'\\0'" << Bytes{0};
    QTest::newRow("char quote") << &Char << "'\\''" << Bytes{39};
}

void TestValues::parses()
{
    QFETCH(const TypeInfo *, type);
    QFETCH(QString, text);
    QFETCH(Bytes, bytes);
    const auto write = parseValue(*type, {.address = 0x20000000}, text.toStdString());
    QVERIFY(write);
    QCOMPARE(write->address, 0x20000000u);
    QCOMPARE(write->bytes, bytes);
    QCOMPARE(write->mask, Bytes(bytes.size(), 0xFF));
}

void TestValues::texts_data()
{
    QTest::addColumn<QByteArray>("bytes");
    QTest::addColumn<bool>("isCut");
    QTest::addColumn<QString>("text");
    QTest::newRow("ended") << QByteArray("abc\0xyz", 7) << false << "\"abc\"";
    QTest::newRow("ended before the cut") << QByteArray("abc\0xyz", 7) << true << "\"abc\"";
    QTest::newRow("empty") << QByteArray(4, '\0') << false << "\"\"";
    QTest::newRow("full") << QByteArray("abcd") << false << "\"abcd\"";
    QTest::newRow("cut") << QByteArray("abcd") << true << "\"abcd\"...";
    QTest::newRow("control") << QByteArray("a\r\n\x01\"\\") << false
                             << "\"a\\r\\n\\x01\\\"\\\\\"";
    QTest::newRow("UTF-8") << QByteArray("\xC3\xA7\xE2\x82\xAC") << false
                           << QString(QChar(0x22)) + QChar(0xE7) + QChar(0x20AC) + QChar(0x22);
    QTest::newRow("cut character") << QByteArray("ab\xE2\x82") << true << "\"ab\"...";
    QTest::newRow("other encoding") << QByteArray("a\xFD\xE7") << false << "\"a\\xFD\\xE7\"";
    QTest::newRow("too long form") << QByteArray("\xE0\x80\x80") << false
                                   << "\"\\xE0\\x80\\x80\"";
}

void TestValues::texts()
{
    QFETCH(QByteArray, bytes);
    QFETCH(bool, isCut);
    QFETCH(QString, text);
    const auto *data = reinterpret_cast<const std::uint8_t *>(bytes.constData());
    QCOMPARE(QString::fromStdString(formatText({data, std::size_t(bytes.size())}, isCut)), text);
}

void TestValues::rejects_data()
{
    QTest::addColumn<const TypeInfo *>("type");
    QTest::addColumn<QString>("text");

    QTest::newRow("empty") << &U8 << "";
    QTest::newRow("word") << &U8 << "abc";
    QTest::newRow("letter for a number") << &U8 << "A";
    QTest::newRow("two characters") << &Char << "'ab'";
    QTest::newRow("no character") << &Char << "''";
    QTest::newRow("unknown escape") << &Char << "'\\q'";
    QTest::newRow("too large") << &U8 << "256";
    QTest::newRow("too large hex") << &U8 << "0x100";
    QTest::newRow("negative unsigned") << &U8 << "-1";
    QTest::newRow("too large signed") << &I8 << "128";
    QTest::newRow("too small signed") << &I8 << "-129";
    QTest::newRow("more than 64 bits") << &I64 << "99999999999999999999";
    QTest::newRow("trailing text") << &U8 << "12x";
    QTest::newRow("prefix only") << &U8 << "0x";
    QTest::newRow("two signs") << &I8 << "--1";
    QTest::newRow("fraction for integer") << &U8 << "1.5";
    QTest::newRow("decimal comma") << &F32 << "1,5";
    QTest::newRow("bool 2") << &Boolean << "2";
    QTest::newRow("unknown enum name") << &Mode << "MODE_ON";
}

void TestValues::rejects()
{
    QFETCH(const TypeInfo *, type);
    QFETCH(QString, text);
    QVERIFY(!parseValue(*type, {}, text.toStdString()));
}

void TestValues::bitFieldRoundTrip()
{
    // Bits 6 to 10: the last two of one byte and the first three of the next.
    const VariableNode node{.address = 0x20000001, .type = 0, .bitOffset = 6, .bitSize = 5};
    QCOMPARE(valueSize(U32, node), 2u);
    QCOMPARE(formatValue(U32, node, Bytes{0x7F, 0xFD}, NumberFormat::Dec), "21");

    const auto write = parseValue(U32, node, "21");
    QVERIFY(write);
    QCOMPARE(write->bytes, (Bytes{0x40, 0x05}));
    QCOMPARE(write->mask, (Bytes{0xC0, 0x07}));
    QVERIFY(!parseValue(U32, node, "32"));
}

void TestValues::enumNames()
{
    QCOMPARE(formatValue(Mode, {}, Bytes{0}, NumberFormat::Dec), "MODE_OFF (0)");
    QCOMPARE(formatValue(Mode, {}, Bytes{0xFF}, NumberFormat::Dec), "MODE_FAULT (-1)");
    QCOMPARE(formatValue(Mode, {}, Bytes{0xFF}, NumberFormat::Hex), "MODE_FAULT (0xFF)");
    QCOMPARE(formatValue(Mode, {}, Bytes{4}, NumberFormat::Dec), "4");
}

void TestValues::plansReads()
{
    QCOMPARE(planReads({}).size(), 0u);
    // Widened to whole words.
    QCOMPARE(planReads({{0x20000003, 2}}), (std::vector<MemoryRange>{{0x20000000, 8}}));
    // Close ranges become one block, in any order; distant ones do not.
    QCOMPARE(planReads({{0x20000100, 4}, {0x20000010, 4}, {0x20000000, 1}}),
             (std::vector<MemoryRange>{{0x20000000, 20}, {0x20000100, 4}}));
    // A range inside another one does not shorten it.
    QCOMPARE(planReads({{0x20000000, 32}, {0x20000004, 4}}),
             (std::vector<MemoryRange>{{0x20000000, 32}}));
}

void TestValues::findsBlocks()
{
    const std::vector<MemoryBlock> blocks{
        {.address = 0x20000000, .bytes = Bytes(8)},
        {.address = 0x30000000, .status = ProbeStatus::BusFault},
    };
    std::uint32_t offset = 0;
    QCOMPARE(findBlock(blocks, {0x20000006, 2}, offset), &blocks[0]);
    QCOMPARE(offset, 6u);
    QVERIFY(!findBlock(blocks, {0x20000006, 4}, offset));
    QVERIFY(!findBlock(blocks, {0x1FFFFFFC, 4}, offset));
    // Also a failed block is an answer.
    QCOMPARE(findBlock(blocks, {0x30000000, 4}, offset), &blocks[1]);
}

QTEST_GUILESS_MAIN(TestValues)
#include "test_values.moc"
