#include "core/ElfSymbolParser.h"
#include "core/MockProbe.h"
#include "ui/ExpressionEdit.h"
#include "ui/MainWindow.h"
#include "ui/PlotView.h"
#include "ui/WatchTreeModel.h"
#include "ui/WatchView.h"
#include "worker/ChipDatabase.h"
#include "worker/SvdReader.h"

#include <QCompleter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

// The registers of a chip: reading their descriptions and watching them.
class TestRegisters : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void readsDescriptions();
    void survivesDamagedDescriptions();
    void findsChips();
    void refusesDamagedDatabases();

    void neverReadsBetweenRegisters();
    void findsRegisterPaths();
    void watchesRegisters();
    void asksBeforeChangingReads();
    void completesNames();
    void windowRemembersChip();
    void windowWithoutChips();

private:
    static QString projectInfo(const MainWindow &window)
    {
        for (const QLabel *label : window.findChildren<QLabel *>("dim")) {
            if (label->text().contains("variables")) {
                return label->text();
            }
        }
        return {};
    }
    static bool hasRegisterTab(const MainWindow &window)
    {
        const auto *tabs = window.findChild<QTabWidget *>();
        for (int i = 0; i < tabs->count(); ++i) {
            if (tabs->tabText(i) == QLatin1String("Registers")) {
                return true;
            }
        }
        return false;
    }
    static QByteArray file(const char *name)
    {
        QFile input(QStringLiteral(COLDHEX_FIXTURE_DIR "/") + QLatin1String(name));
        return input.open(QIODevice::ReadOnly) ? input.readAll() : QByteArray();
    }
    // In the format of tools/build_chip_database.py.
    static QByteArray database(const QByteArray &svd)
    {
        const QByteArray part = qCompress(svd);
        const QJsonObject index{
            {"files", QJsonArray{QJsonArray{0, part.size()}}},
            {"chips", QJsonArray{QJsonArray{"AB12x3", "Vendor A", 0},
                                 QJsonArray{"SAMPLE", "Vendor S", 0},
                                 QJsonArray{"wrong", "Vendor W", 7}}}};
        const QByteArray text = qCompress(QJsonDocument(index).toJson());
        QByteArray size(4, '\0');
        qToLittleEndian<quint32>(static_cast<quint32>(text.size()), size.data());
        return "ColdHexChips1\n" + size + text + part;
    }
    static QString write(const QTemporaryDir &folder, const QByteArray &content)
    {
        const QString path = folder.filePath("chips.db");
        QFile output(path);
        return output.open(QIODevice::WriteOnly) && output.write(content) == content.size()
            ? folder.path()
            : QString();
    }
    const Peripheral *peripheral(const char *name) const
    {
        for (const Peripheral &item : m_peripherals) {
            if (item.name == name) {
                return &item;
            }
        }
        return nullptr;
    }
    static QString names(const Peripheral &item)
    {
        QStringList result;
        for (const Register &reg : item.registers) {
            result.append(QStringLiteral("%1@%2/%3").arg(QString::fromStdString(reg.name))
                              .arg(reg.address - item.address, 0, 16).arg(reg.size));
        }
        return result.join(' ');
    }

    std::vector<Peripheral> m_peripherals;
    std::shared_ptr<const ElfSymbols> m_symbols; // with the registers
};

void TestRegisters::initTestCase()
{
    m_peripherals = readSvd(file("sample.svd"));
    const auto program = ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample.elf").symbols;
    QVERIFY(program);
    m_symbols = std::make_shared<const ElfSymbols>(program->withRegisters(m_peripherals));
}

void TestRegisters::readsDescriptions()
{
    QCOMPARE(m_peripherals.size(), 4u); // LOST and LOOP have no registers
    const Peripheral &port = *peripheral("PORTA");
    QCOMPARE(port.description, "General purpose pins");
    QCOMPARE(names(port), "MODE@0/4 IN@10/4 SET@18/4 IN2@20/4");
    QCOMPARE(names(*peripheral("PORTB")), names(port));
    QCOMPARE(peripheral("PORTB")->registers[1].address, 0x40020410u);

    const auto &mode = port.registers[0].fields;
    QCOMPARE(mode.size(), 5u);
    QCOMPARE(mode[3].name, "M3");
    QCOMPARE(mode[3].firstBit, 6u);
    QCOMPARE(mode[3].bitCount, 2u);
    QCOMPARE(mode[3].values.size(), 3u);
    QCOMPARE(mode[3].values[1].value, 1);
    QCOMPARE(mode[4].firstBit, 30u);
    QCOMPARE(mode[4].values.size(), 3u); // from another field

    const auto &in = port.registers[1].fields;
    QCOMPARE(in.size(), 3u); // in the order of the bits, without the impossible one
    QCOMPARE(in[0].name, "P0");
    QCOMPARE(in[1].firstBit, 5u);
    QCOMPARE(in[2].bitCount, 8u);
    QVERIFY(port.registers[2].isWriteOnly);
    QCOMPARE(port.registers[3].fields.size(), 3u);

    const Peripheral &serial = *peripheral("SERIAL");
    QCOMPARE(names(serial), "STATUS@4/1 DATA@5/1 BAUD@6/2"); // ODD cannot be read
    QVERIFY(!serial.registers[0].hasReadEffect);
    QVERIFY(serial.registers[1].hasReadEffect);
    QCOMPARE(names(*peripheral("DMA")),
             "CH[0].BUFA@108/4 CH[0].BUFB@10c/4 CH[1].BUFA@128/4 CH[1].BUFB@12c/4");
}

void TestRegisters::survivesDamagedDescriptions()
{
    const QByteArray original = file("sample.svd");
    QCOMPARE(readSvd("\n \r\n" + original).size(), 4u); // some vendors do this
    QVERIFY(readSvd({}).empty());
    QVERIFY(readSvd("<html><body>404</body></html>").empty());
    QVERIFY(readSvd(QByteArray(100'000, '<')).empty());
    QVERIFY(readSvd(QByteArray("<device>").repeated(50'000)).empty());
    for (qsizetype length = 0; length < original.size(); length += 37) {
        (void)readSvd(original.left(length));
        QByteArray changed = original;
        changed[length] = changed[length] == '0' ? '9' : '0';
        (void)readSvd(changed);
    }
    // A billion registers would fill the memory.
    QByteArray huge = original;
    huge.replace("<dim>2</dim>", "<dim>4000</dim>");
    std::size_t count = 0;
    for (const Peripheral &item : readSvd(huge)) {
        count += item.registers.size();
    }
    QVERIFY(count <= 200'000);
}

void TestRegisters::findsChips()
{
    QTemporaryDir folder;
    ChipDatabase chips;
    QVERIFY(chips.open(folder.filePath("none"))); // nothing there is not an error
    QVERIFY(chips.chips().empty());
    QVERIFY(chips.open(write(folder, database(file("sample.svd")))));
    QCOMPARE(chips.chips().size(), 2u); // "wrong" has no description
    QVERIFY(!chips.find("SAMPL"));
    QVERIFY(!chips.find(""));
    const auto *chip = chips.find(" ab12X3 ");
    QVERIFY(chip);
    QCOMPARE(chip->name, "AB12x3");
    QCOMPARE(chip->vendor, "Vendor A");
    QCOMPARE(chips.registersOf(*chip).size(), 4u);

    // SVD files beside it, one with the name of a chip that is known already.
    const auto put = [&](const char *name, const QByteArray &text) {
        QFile output(folder.filePath(name));
        return output.open(QIODevice::WriteOnly) && output.write(text) == text.size();
    };
    QVERIFY(put("My Chip.v2.svd", file("sample.svd")));
    QVERIFY(put("sample.svd", "broken"));
    QVERIFY(chips.open(folder.path()));
    QCOMPARE(chips.chips().size(), 3u);
    QCOMPARE(chips.registersOf(*chips.find("my chip.V2")).size(), 4u);
    QVERIFY(chips.registersOf(*chips.find("SAMPLE")).empty());
    // They work also with a damaged database, or without one.
    QVERIFY(!chips.open(write(folder, "broken")));
    QCOMPARE(chips.chips().size(), 2u);
    QVERIFY(QFile::remove(folder.filePath("chips.db")));
    QVERIFY(chips.open(folder.path()));
    QCOMPARE(chips.chips().size(), 2u);
}

void TestRegisters::refusesDamagedDatabases()
{
    QTemporaryDir folder;
    const QByteArray original = database(file("sample.svd"));
    for (qsizetype length = 0; length < original.size(); length += 53) {
        ChipDatabase chips;
        QVERIFY(!chips.open(write(folder, original.left(length))));
        QVERIFY(chips.chips().empty());
        QByteArray changed = original;
        changed[length] = static_cast<char>(changed[length] ^ 0x55);
        if (chips.open(write(folder, changed))) {
            for (const auto &chip : chips.chips()) {
                (void)chips.registersOf(chip);
            }
        }
    }
}

void TestRegisters::neverReadsBetweenRegisters()
{
    using Ranges = std::vector<MemoryRange>;
    // In RAM the small gap is read along, between registers it is not.
    QCOMPARE(planReads({{0x20000000, 4}, {0x20000008, 4}}), (Ranges{{0x20000000, 12}}));
    QCOMPARE(planReads({{0x40011000, 4}, {0x40011008, 4}}),
             (Ranges{{0x40011000, 4}, {0x40011008, 4}}));
    QCOMPARE(planReads({{0x40011000, 4}, {0x40011004, 4}}), (Ranges{{0x40011000, 8}}));
    QCOMPARE(planReads({{0xE000E010, 4}, {0xE000E018, 4}}).size(), 2u);
    // Small registers keep their size, and are read once.
    QCOMPARE(planReads({{0x40011006, 2, 2}, {0x40011004, 1, 1}, {0x40011004, 1, 1},
                        {0x40011000, 4}}),
             (Ranges{{0x40011000, 4}, {0x40011004, 1, 1}, {0x40011006, 2, 2}}));

    // The same address with two sizes, as in a union of registers.
    const std::vector<MemoryBlock> blocks{{0x40000000, ProbeStatus::Ok, {1, 2, 3, 4}},
                                          {0x40000000, ProbeStatus::Ok, {1}},
                                          {0x40000002, ProbeStatus::Ok, {3}}};
    std::uint32_t offset = 0;
    QVERIFY(findBlock(blocks, {0x40000003, 1}, offset));
    QCOMPARE(offset, 3u);
    QVERIFY(!findBlock(blocks, {0x40000004, 1}, offset));
}

void TestRegisters::findsRegisterPaths()
{
    const auto reg = m_symbols->findPath("PORTB.IN");
    QVERIFY(reg);
    QCOMPARE(reg->address, 0x40020410u);
    QCOMPARE(reg->registerSize, 4u);
    const auto field = m_symbols->findPath("PORTB.IN.HIGH");
    QVERIFY(field);
    QCOMPARE(field->address, 0x40020411u);
    QCOMPARE(field->registerAddress, 0x40020410u);
    QVERIFY(m_symbols->findPath("DMA.CH[1].BUFB"));
    QCOMPARE(m_symbols->findPath("portb.in.high")->address, 0x40020411u);
    QVERIFY(!m_symbols->findPath("G_U8")); // the case matters for variables
    QCOMPARE(m_symbols->firstRegisterOf("porta")->name, "PORTA.IN");
    QVERIFY(!m_symbols->firstRegisterOf("PORT"));
    QVERIFY(!m_symbols->firstRegisterOf(""));
    for (const char *wrong : {"PORTB", "PORTB.", "PORTB.NO", "PORTB.IN.NO", "PORTB.IN.P0.X", "."}) {
        QVERIFY2(!m_symbols->findPath(wrong), wrong);
    }
    QVERIFY(m_symbols->findPath("g_sensor.position.x")); // variables as before
}

void TestRegisters::watchesRegisters()
{
    std::vector<MemoryRegion> regions = m_symbols->memoryRegions();
    regions.push_back({.range = {0x40011000, 0x20}});
    regions.push_back({.range = {0x40020000, 0x100}});
    MockProbe probe(regions);
    QCOMPARE(probe.connect(), ProbeStatus::Ok);
    QCOMPARE(probe.writeMem32(0x40020010, 0x0000A521), ProbeStatus::Ok);
    QCOMPARE(probe.writeMem32(0x40020000, 0xC0000041), ProbeStatus::Ok);
    QCOMPARE(probe.writeMem32(0x40011004, 0x1234AB07), ProbeStatus::Ok);

    WatchTreeModel model;
    model.setSymbols(m_symbols);
    model.setLive(true);
    QSignalSpy writes(&model, &WatchTreeModel::writeRequested);
    const QModelIndex in = model.addExpression("PORTA.IN");
    const QModelIndex mode = model.addExpression("PORTA.MODE");
    const QModelIndex set = model.addExpression("PORTA.SET");
    const QModelIndex baud = model.addExpression("SERIAL.BAUD");
    const QModelIndex pin = model.addExpression("pin = PORTA.IN.P5");
    const QModelIndex sum = model.addExpression("sum = PORTA.IN.HIGH + g_u8 * 0");
    QVERIFY(sum.isValid());
    QModelIndexList rows{in, mode, set, baud, pin, sum};
    for (int i = 0; i < model.rowCount(in); ++i) {
        rows.append(model.index(i, 0, in));
    }
    rows.append(model.index(0, 0, mode));
    rows.append(model.index(4, 0, mode));

    const auto ranges = planReads(model.setVisibleRows(rows));
    std::vector<MemoryBlock> blocks;
    for (const MemoryRange &range : ranges) {
        std::vector<std::uint32_t> words((range.size + 3) / 4);
        BlockRead read{.address = range.address, .words = words, .accessSize = range.accessSize};
        QCOMPARE(probe.readBlocks({&read, 1}), ProbeStatus::Ok);
        const auto *bytes = reinterpret_cast<const std::uint8_t *>(words.data());
        blocks.push_back({range.address, read.status, {bytes, bytes + range.size}});
        QVERIFY(range.address != 0x40020018); // cannot be read
    }
    model.applySnapshot(blocks);
    const auto cell = [](const QModelIndex &row, int column) {
        return row.siblingAtColumn(column).data().toString();
    };
    const auto value = [&](const QModelIndex &row) { return cell(row, WatchTreeModel::ValueColumn); };
    QCOMPARE(value(in), "0x0000A521");
    QCOMPARE(value(set), "<can only be written>");
    QCOMPARE(value(baud), "0x1234");
    QCOMPARE(value(pin), "1");
    QCOMPARE(value(sum), "165");
    QCOMPARE(value(model.index(0, 0, in)), "1");
    QCOMPARE(value(model.index(2, 0, in)), "165");
    QCOMPARE(value(model.index(0, 0, mode)), "OUTPUT (1)");
    QCOMPARE(value(model.index(4, 0, mode)), "ANALOG (3)");
    QCOMPARE(cell(in, WatchTreeModel::TypeColumn), "register");
    QCOMPARE(cell(model.index(1, 0, in), WatchTreeModel::TypeColumn), "bit 5");
    QCOMPARE(cell(model.index(2, 0, in), WatchTreeModel::TypeColumn), "bits 15 to 8");
    QCOMPARE(cell(model.index(2, 0, in), WatchTreeModel::AddressColumn), "0x40020010");

    // Small letters mean the same row, and a peripheral is explained.
    QCOMPARE(model.addExpression("porta.in"), in);
    QSignalSpy rejected(&model, &WatchTreeModel::expressionRejected);
    for (const char *text : {"PORTA", "porta.", " PORTA "}) {
        QVERIFY(!model.addExpression(text).isValid());
        QVERIFY(rejected.last().at(0).toString().contains("such as PORTA.IN"));
    }

    // Never written, whatever the description says.
    for (const QModelIndex &row : rows) {
        const QModelIndex index = row.siblingAtColumn(WatchTreeModel::ValueColumn);
        QVERIFY(!(model.flags(index) & Qt::ItemIsEditable));
        QVERIFY(!model.setData(index, "1", Qt::EditRole));
    }
    QCOMPARE(writes.size(), 0);

    model.setPlotted(model.index(1, 0, in), true);
    model.setPlotted(set, true);
    QCOMPARE(model.plottedSeries().size(), 1u);
    QCOMPARE(model.plottedSeries()[0].name, "PORTA.IN.P5");
    QCOMPARE(model.plotSamples(blocks).at(0).value, 1.0);

    // Without the chip the rows wait, and come back with it.
    const auto program = ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample.elf").symbols;
    model.setSymbols(program);
    QCOMPARE(model.rowCount(), 6);
    QVERIFY(model.plottedSeries().empty());
    model.setSymbols(m_symbols);
    QCOMPARE(model.plottedSeries().size(), 1u);
}

void TestRegisters::asksBeforeChangingReads()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex data = model.addExpression("SERIAL.DATA");
    const QModelIndex byte = model.index(0, 0, data);
    QVERIFY(data.isValid() && byte.isValid());
    QVERIFY(model.setVisibleRows({data, byte}).empty());
    QCOMPARE(data.siblingAtColumn(WatchTreeModel::ValueColumn).data().toString(),
             "<reading changes it>");
    QVERIFY(!model.isPlottable(byte));
    QSignalSpy rejected(&model, &WatchTreeModel::expressionRejected);
    QVERIFY(!model.addExpression("x = SERIAL.DATA + 1").isValid());
    QCOMPARE(rejected.size(), 1);

    QVERIFY(model.needsPermission(byte));
    model.allowReading(byte);
    QVERIFY(!model.needsPermission(data));
    QCOMPARE(model.setVisibleRows({data, byte}),
             (std::vector<MemoryRange>{{0x40011005, 1, 1}, {0x40011005, 1, 1}}));

    // Kept, but only for this row.
    WatchTreeModel other;
    other.setSymbols(m_symbols);
    other.restoreRows(model.saveRows());
    QVERIFY(!other.needsPermission(other.index(0, 0)));
    QVERIFY(!model.needsPermission(model.addExpression("PORTA.SET"))); // cannot be allowed
}

void TestRegisters::completesNames()
{
    ExpressionEdit edit;
    edit.setSymbols(m_symbols);
    edit.setText("port");
    QCOMPARE(edit.completions(), (QStringList{"PORTA", "PORTB"}));
    edit.setText("1 + PORTB.I");
    QCOMPARE(edit.completions(), (QStringList{"PORTB.IN", "PORTB.IN2"}));
    edit.setText("PORTB.IN.P");
    QCOMPARE(edit.completions(), (QStringList{"PORTB.IN.P0", "PORTB.IN.P5"}));
    // Choosing a peripheral goes on with its registers.
    edit.setText("2 * port");
    emit edit.findChild<QCompleter *>()->activated(QStringLiteral("PORTB"));
    QCOMPARE(edit.text(), "2 * PORTB.");
    QCOMPARE(edit.completions().size(), 4);
    emit edit.findChild<QCompleter *>()->activated(QStringLiteral("PORTB.IN"));
    QCOMPARE(edit.text(), "2 * PORTB.IN");
    edit.setText("g_sensor.pos");
    QCOMPARE(edit.completions(), QStringList{"g_sensor.position"});
}

void TestRegisters::windowRemembersChip()
{
    QTemporaryDir folder;
    const QString chips = write(folder, database(file("sample.svd")));
    const auto modelOf = [](MainWindow &window) {
        return static_cast<WatchTreeModel *>(window.findChild<WatchView *>("watch")->model());
    };
    const auto pick = [](MainWindow &window, const char *name) {
        auto *edit = window.findChild<QLineEdit *>("chip");
        edit->setText(name);
        emit edit->editingFinished();
    };
    {
        MainWindow window;
        window.useSettings(folder.filePath("settings"));
        window.useChips(chips);
        window.show();
        auto *edit = window.findChild<QLineEdit *>("chip");
        auto *tabs = window.findChild<QTabWidget *>();
        QVERIFY(!edit->isEnabled());
        window.openElf(COLDHEX_FIXTURE_DIR "/sample.elf");
        QTRY_VERIFY(edit->isEnabled());
        QVERIFY(!hasRegisterTab(window));

        edit->completer()->setCompletionPrefix("12x");
        QCOMPARE(edit->completer()->completionCount(), 1);
        pick(window, "nothing");
        QTest::qWait(50);
        QVERIFY(!hasRegisterTab(window));
        pick(window, "sample");
        QTRY_VERIFY(hasRegisterTab(window));
        QVERIFY(projectInfo(window).contains(" peripherals"));
        QCOMPARE(edit->text(), "SAMPLE");

        // A whole peripheral is not added, only its registers.
        QCOMPARE(tabs->tabText(1), "Registers");
        tabs->setCurrentIndex(1);
        auto *view = window.findChild<QTreeView *>("registers");
        window.findChild<QLineEdit *>("registerFilter")->setText("porta");
        QCOMPARE(view->model()->rowCount(), 1);
        const QModelIndex port = view->model()->index(0, 0);
        QCOMPARE(view->model()->rowCount(port), 4);
        emit view->activated(port);
        WatchTreeModel *model = modelOf(window);
        view->setCurrentIndex(port);
        emit view->activated(port);
        QCOMPARE(model->rowCount(), 1);
        view->setCurrentIndex(view->model()->index(1, 0, port));
        emit view->activated(view->currentIndex());
        QCOMPARE(model->rowCount(), 2);
        const QModelIndex in = model->index(0, 0);
        QCOMPARE(in.data().toString(), "PORTA.IN");
        model->setPlotted(model->index(1, 0, in), true);
        model->setPlotted(model->addVariable(*model->symbols()->findVariable("g_u8")), true);
        auto *plot = window.findChild<PlotView *>("plot");
        const auto series = model->plottedSeries();
        plot->joinGraphs(series[1].id, series[0].id);
        plot->setFixedRange(series[0].id, ValueRange{-1, 3});
        window.close();
    }
    {
        MainWindow window;
        window.useSettings(folder.filePath("settings"));
        window.useChips(chips);
        window.show();
        window.openLastElf();
        WatchTreeModel *model = modelOf(window);
        QTRY_COMPARE(model->rowCount(), 3);
        QCOMPARE(window.findChild<QLineEdit *>("chip")->text(), "SAMPLE");
        QCOMPARE(model->plottedSeries().size(), 2u);
        auto *plot = window.findChild<PlotView *>("plot");
        QCOMPARE(plot->graphs().size(), 1u);
        QCOMPARE(plot->fixedRange(model->plottedSeries()[0].id)->high, 3.0);

        // Another program has no chip; coming back brings it again.
        window.openElf(COLDHEX_FIXTURE_DIR "/sample_cpp.elf");
        QTRY_VERIFY(!hasRegisterTab(window));
        QVERIFY(window.findChild<QLineEdit *>("chip")->text().isEmpty());
        window.openElf(COLDHEX_FIXTURE_DIR "/sample.elf");
        QTRY_COMPARE(model->plottedSeries().size(), 2u);
        window.findChild<QLineEdit *>("chip")->clear();
        QTRY_VERIFY(!hasRegisterTab(window));
        QVERIFY(!projectInfo(window).contains("peripherals"));
        QCOMPARE(model->rowCount(), 3);
        pick(window, "SAMPLE");
        QTRY_COMPARE(model->plottedSeries().size(), 2u);
        window.close();
    }
    // Without the list of chips nothing is lost either.
    {
        MainWindow window;
        window.useSettings(folder.filePath("settings"));
        window.show();
        window.openLastElf();
        QTRY_COMPARE(modelOf(window)->rowCount(), 3);
        QCOMPARE(window.findChild<QLineEdit *>("chip")->text(), "SAMPLE");
        window.close();
    }
    MainWindow window;
    window.useSettings(folder.filePath("settings"));
    window.useChips(chips);
    window.show();
    window.openLastElf();
    QTRY_COMPARE(modelOf(window)->plottedSeries().size(), 2u);
}

void TestRegisters::windowWithoutChips()
{
    MainWindow window;
    window.useChips("/no/such/file");
    window.show();
    window.openElf(COLDHEX_FIXTURE_DIR "/sample.elf");
    auto *edit = window.findChild<QLineEdit *>("chip");
    QTRY_VERIFY(edit->isEnabled());
    edit->setText("SAMPLE");
    emit edit->editingFinished();
    QTest::qWait(50);
    QVERIFY(!hasRegisterTab(window));
}

QTEST_MAIN(TestRegisters)
#include "test_registers.moc"
