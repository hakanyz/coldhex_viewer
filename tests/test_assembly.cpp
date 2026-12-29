#include "core/AssemblyListing.h"
#include "core/Disassembler.h"
#include "core/ElfSymbolParser.h"
#include "ui/AssemblyModel.h"
#include "ui/CpuRegisterModel.h"

#include <QAbstractItemModelTester>
#include <QtTest>

using Kind = AssemblyListing::Row::Kind;

// The machine code as text, and the registers of the processor.
class TestAssembly : public QObject
{
    Q_OBJECT

private slots:
    void decodesInstructions_data();
    void decodesInstructions();
    void decodesConditions();
    void listsPrograms_data();
    void listsPrograms();
    void showsConstants();
    void modelShowsSource();
    void registersHaveMeanings();

private:
    static std::vector<std::uint8_t> bytes(const std::vector<std::uint16_t> &halves)
    {
        std::vector<std::uint8_t> result;
        for (const std::uint16_t half : halves) {
            result.push_back(half & 0xFF);
            result.push_back(half >> 8);
        }
        return result;
    }
    // A function with a constant behind it, called by another one.
    static std::shared_ptr<const ElfSymbols> program()
    {
        // 100: movs r0, #1 / 102: ldr r1, [pc, #0] / 104: it eq / 106: moveq r0, #2 /
        // 108: bx lr / 10A: nop / 10C: .word 0x20000004 / 110: bl 100
        const std::vector<std::uint16_t> code{0x2001, 0x4902, 0xBF08, 0x2002, 0x4770, 0xBF00,
                                              0x0004, 0x2000, 0xF7FF, 0xFFF6};
        const MemoryRegion vectors{.range = {0x08000000, 0x100},
                                   .data = [] {
                                       std::vector<std::uint8_t> data(0x100);
                                       data[1] = 0x10; // the stack begins at 0x20001000
                                       data[3] = 0x20;
                                       data[4 * 15] = 0x01; // SysTick: 0x08000101
                                       data[4 * 15 + 1] = 0x01;
                                       data[4 * 15 + 3] = 0x08;
                                       return data;
                                   }()};
        const MemoryRegion flash{
            .range = {0x08000100, 20}, .data = bytes(code), .isExecutable = true};
        using Mark = CodeSymbol::Kind;
        return std::make_shared<const ElfSymbols>(
            std::vector<TypeInfo>{{.name = "void"},
                                  {.kind = TypeKind::UnsignedInt, .name = "int", .size = 4}},
            std::vector<Variable>{
                {.node = {.name = "count", .address = 0x20000004, .type = 1}}},
            std::vector<std::string>{"src/a.c"},
            std::vector<LineRow>{{0x08000100, {0, 1}, true},
                                 {0x08000104, {0, 2}, true},
                                 {.address = 0x0800010C}},
            std::vector<MemoryRegion>{vectors, flash}, std::vector<Function>{},
            std::vector<FrameRow>{},
            std::vector<CodeSymbol>{{0x08000100, Mark::Code},
                                    {0x08000100, Mark::Function, "tick", 12},
                                    {0x0800010C, Mark::Data},
                                    {0x08000110, Mark::Code},
                                    {0x08000110, Mark::Function, "main", 4}});
    }
};

void TestAssembly::decodesInstructions_data()
{
    QTest::addColumn<std::vector<std::uint16_t>>("code");
    QTest::addColumn<QString>("text");
    const auto row = [](const char *text, const std::vector<std::uint16_t> &code) {
        QTest::newRow(text) << code << QString(text);
    };
    // As the GNU assembler encodes them.
    row("movs r0, #1", {0x2001});
    row("bx lr", {0x4770});
    row("push {r4, lr}", {0xB510});
    row("add lr, r12", {0x44E6});
    row("mls lr, r12, lr, r3", {0xFB0C, 0x3E1E});
    row("strb r2, [r4, #0xc]", {0x7322});
    row("vmul.f32 s15, s15, s14", {0xEE67, 0x7A87});
    row("bl #0x8001004", {0xF000, 0xFD53});
    row("push.w {r3, r4, r5, r6, r7, r8, r9, lr}", {0xE92D, 0x43F8});
}

void TestAssembly::decodesInstructions()
{
    QFETCH(const std::vector<std::uint16_t>, code);
    QFETCH(const QString, text);
    const Disassembler disassembler;
    const std::optional<Instruction> instruction
        = disassembler.decode(bytes(code), 0x0800055A);
    QVERIFY(instruction);
    QCOMPARE(QString::fromStdString(instruction->mnemonic + ' ' + instruction->operands), text);
    QCOMPARE(instruction->target.value_or(0), text.startsWith("bl ") ? 0x08001004u : 0u);
    QVERIFY(!disassembler.decode({}, 0));
}

void TestAssembly::decodesConditions()
{
    const Disassembler disassembler;
    // it eq / moveq r0, #2 / movs r0, #2
    const std::vector<std::uint8_t> code = bytes({0xBF08, 0x2002, 0x2002});
    QCOMPARE(disassembler.decode(code, 0x100, 1)->mnemonic, std::string("moveq"));
    QCOMPARE(disassembler.decode(code, 0x100, 2)->mnemonic, std::string("movs"));
}

void TestAssembly::listsPrograms_data()
{
    QTest::addColumn<QString>("name");
    for (const char *name : {"sample.elf", "sample_dwarf4.elf", "sample_cpp.elf"}) {
        QTest::newRow(name) << QString(name);
    }
}

void TestAssembly::listsPrograms()
{
    QFETCH(const QString, name);
    const ElfParseResult result
        = ElfSymbolParser::parse((QString(COLDHEX_FIXTURE_DIR "/") + name).toStdString());
    QVERIFY(result.symbols);
    const AssemblyListing listing(result.symbols);
    int functions = 0;
    int lines = 0;
    std::uint32_t next = 0;
    for (int i = 0; i < static_cast<int>(listing.rows().size()); ++i) {
        const AssemblyListing::Row &row = listing.rows()[static_cast<std::size_t>(i)];
        functions += row.kind == Kind::Function;
        lines += row.kind == Kind::Line;
        if (row.size == 0) {
            continue;
        }
        QVERIFY(row.address >= next); // each place once
        next = row.address + row.size;
        QCOMPARE(listing.rowOf(row.address), i);
        QVERIFY2(listing.textOf(i).mnemonic != "?", qPrintable(QString::number(row.address, 16)));
    }
    QVERIFY(functions > 0);
    QVERIFY(lines > functions);
    QCOMPARE(listing.rowOf(0x10), -1);
}

void TestAssembly::showsConstants()
{
    const AssemblyListing listing(program());
    const std::vector<Kind> expected{
        Kind::Function,    Kind::Line,        Kind::Instruction, Kind::Instruction,
        Kind::Line,        Kind::Instruction, Kind::Instruction, Kind::Instruction,
        Kind::Instruction, Kind::Data,        Kind::Function,    Kind::Instruction};
    std::vector<Kind> kinds;
    for (const AssemblyListing::Row &row : listing.rows()) {
        kinds.push_back(row.kind);
    }
    QVERIFY(kinds == expected);
    QCOMPARE(listing.textOf(3).comment, std::string("count")); // what is loaded
    QCOMPARE(listing.textOf(6).mnemonic, std::string("moveq"));
    QCOMPARE(listing.textOf(9).mnemonic, std::string(".word"));
    QCOMPARE(listing.textOf(9).operands, std::string("0x20000004"));
    QCOMPARE(listing.textOf(9).comment, std::string("count"));
    QCOMPARE(listing.textOf(11).comment, std::string("tick")); // what is called
    QCOMPARE(listing.rowOf(0x0800010E), 9); // inside of it
}

void TestAssembly::modelShowsSource()
{
    int reads = 0;
    AssemblyModel model([&](const QString &path) {
        ++reads;
        return path == "src/a.c" ? QStringList{"  int a = 1;", "return a;"} : QStringList();
    });
    const QAbstractItemModelTester tester(&model);
    QCOMPARE(model.rowCount(), 0);
    QVERIFY(!model.indexOf(0x08000100).isValid());
    model.setSymbols(program());
    QCOMPARE(model.rowCount(), 12);
    QCOMPARE(model.index(0).data().toString(), "tick:");
    QCOMPARE(model.index(1).data().toString(), "   1  int a = 1;");
    QCOMPARE(model.index(4).data().toString(), "   2  return a;");
    QCOMPARE(reads, 1);
    QCOMPARE(model.index(2).data().toString(), "08000100  movs      r0, #1");
    QVERIFY(model.index(1).data(Qt::ToolTipRole).toString().contains("src/a.c"));
    model.setBreakpoints({{0x08000104, true}, {0x08000100, false}});
    QCOMPARE(model.indexOf(0x08000104).data(AssemblyModel::BreakpointRole), QVariant(true));
    QCOMPARE(model.indexOf(0x08000100).data(AssemblyModel::BreakpointRole), QVariant(false));
    QVERIFY(!model.indexOf(0x08000108).data(AssemblyModel::BreakpointRole).isValid());

    AssemblyModel lost([](const QString &) { return QStringList(); });
    lost.setSymbols(program());
    QCOMPARE(lost.index(1).data().toString(), "   1  a.c"); // at least where it is
}

void TestAssembly::registersHaveMeanings()
{
    CpuRegisterModel model;
    const QAbstractItemModelTester tester(&model);
    const auto text = [&](int row, int column) { return model.index(row, column).data().toString(); };
    const auto isMarked = [&](int row) {
        return model.index(row, CpuRegisterModel::ValueColumn).data(Qt::BackgroundRole).isValid();
    };
    model.setSymbols(program());
    QCOMPARE(text(0, 0), "PC");
    QCOMPARE(text(0, 1), "");

    CpuRegisters registers;
    registers.general[15] = 0x08000104;
    registers.general[14] = 0xFFFFFFF9;
    registers.general[13] = 0x20000FC0;
    registers.general[0] = 0x20000004;
    registers.general[1] = 0xFFFFFFFE;
    registers.status = 0x2100000F;
    model.setRegisters(registers);
    QCOMPARE(text(0, 1), "08000104");
    QCOMPARE(text(0, 2), "tick");
    QCOMPARE(text(1, 2), "end of interrupt");
    QCOMPARE(text(2, 2), "64 bytes used");
    QCOMPARE(text(3, 2), "count");
    QCOMPARE(text(4, 2), "-2");
    QCOMPARE(text(16, 2), "C, tick"); // the handler in the vector table
    QVERIFY(!isMarked(0)); // nothing to compare with

    registers.general[15] = 0x08000106;
    registers.floats.assign(33, 0);
    registers.floats[1] = 0x3FC00000;
    model.setRegisters(registers);
    QVERIFY(isMarked(0));
    QVERIFY(!isMarked(1));
    const QModelIndex group = model.floatGroup();
    QCOMPARE(model.index(1, 2, group).data().toString(), "1.5");
    QCOMPARE(model.index(0, 1, model.index(18, 0)).data().toString(), "00000000");
    model.setCurrent(false); // the program runs
    QVERIFY(!isMarked(0));
    QCOMPARE(text(0, 1), "08000106");
    model.clear();
    QCOMPARE(text(0, 1), "");
    QCOMPARE(text(0, 2), "");
}

QTEST_MAIN(TestAssembly)
#include "test_assembly.moc"
