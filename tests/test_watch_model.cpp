#include "core/ElfSymbolParser.h"
#include "core/MockProbe.h"
#include "ui/ConsoleDock.h"
#include "ui/MainWindow.h"
#include "ui/WatchTreeModel.h"
#include "ui/WatchView.h"

#include <QAbstractItemModelTester>
#include <QAction>
#include <QComboBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QtTest>

using Symbols = std::shared_ptr<const ElfSymbols>;

// The watch tree on its own, and the whole window working on the mock probe.
class TestWatchModel : public QObject
{
    Q_OBJECT

private slots:
    void showsTexts();
    void initTestCase();

    void showsStructAsTree();
    void addsVariableOnce();
    void removesByAnyRow();
    void updatesValuesAndHighlights();
    void editsOnlyWhenLive();
    void formatAppliesToChildren();
    void showsUnreadableMemory();
    void groupsLargeArrays();
    void keepsListAfterRebuild();
    void editorKeepsTypedText();

    void describesChangeOfMember();
    void windowShowsAndWritesValues();
    void consoleFoldsToItsHeader();
    void foldedConsoleShowsUnreadProblems();

private:
    QModelIndex add(WatchTreeModel &model, const char *name)
    {
        return model.addVariable(*m_symbols->findVariable(name));
    }
    static QModelIndex child(const QModelIndex &parent, const char *name)
    {
        for (int row = 0; row < parent.model()->rowCount(parent); ++row) {
            const QModelIndex index = parent.model()->index(row, 0, parent);
            if (index.data() == QLatin1String(name)) {
                return index;
            }
        }
        return {};
    }
    static QString value(const QModelIndex &row)
    {
        return row.siblingAtColumn(WatchTreeModel::ValueColumn).data().toString();
    }

    Symbols m_symbols;
};

void TestWatchModel::initTestCase()
{
    m_symbols = ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample.elf").symbols;
    QVERIFY(m_symbols);
}

void TestWatchModel::showsStructAsTree()
{
    WatchTreeModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    model.setSymbols(m_symbols);
    const QModelIndex sensor = add(model, "g_sensor");
    QCOMPARE(sensor.data().toString(), "g_sensor");
    QCOMPARE(value(sensor), "{...}");
    QCOMPARE(model.rowCount(sensor), 7);

    const QModelIndex y = child(child(sensor, "position"), "y");
    QVERIFY(y.isValid());
    QCOMPARE(y.siblingAtColumn(WatchTreeModel::TypeColumn).data().toString(), "float");
    QCOMPARE(y.siblingAtColumn(WatchTreeModel::AddressColumn).data().toString(), "0x20000020");
    QCOMPARE(value(child(sensor, "samples")), "[4]");
    QCOMPARE(child(sensor, "channel").siblingAtColumn(WatchTreeModel::TypeColumn).data().toString(),
             "uint32_t : 5");
    QCOMPARE(add(model, "s_local_counter").data().toString(), "s_local_counter (update)");
}

void TestWatchModel::addsVariableOnce()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex first = add(model, "g_u8");
    add(model, "g_i32");
    QCOMPARE(add(model, "g_u8"), first);
    QCOMPARE(model.rowCount(), 2);
}

void TestWatchModel::removesByAnyRow()
{
    WatchTreeModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    model.setSymbols(m_symbols);
    add(model, "g_u8");
    const QModelIndex sensor = add(model, "g_sensor");
    add(model, "g_i32");
    model.setVisibleRows({child(sensor, "id")});
    // Two members of one variable remove it once.
    model.removeVariables({child(sensor, "id"), child(sensor, "mode")});
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.index(1, 0).data().toString(), "g_i32");
    model.applySnapshot({}); // must not touch the removed rows
}

void TestWatchModel::updatesValuesAndHighlights()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    model.setLive(true);
    const QModelIndex row = add(model, "g_u8");
    const QModelIndex cell = row.siblingAtColumn(WatchTreeModel::ValueColumn);
    QCOMPARE(model.setVisibleRows({row}), (std::vector<MemoryRange>{{0x20000008, 1}}));

    QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);
    model.applySnapshot({{.address = 0x20000008, .bytes = {5, 0, 0, 0}}});
    QCOMPARE(value(row), "5");
    QCOMPARE(changes.size(), 1);
    QVERIFY(!cell.data(Qt::BackgroundRole).isValid()); // the first value is not a change

    model.applySnapshot({{.address = 0x20000008, .bytes = {5, 9, 9, 9}}});
    QCOMPARE(changes.size(), 1); // only neighbours changed

    model.applySnapshot({{.address = 0x20000008, .bytes = {6, 0, 0, 0}}});
    QCOMPARE(value(row), "6");
    QVERIFY(cell.data(Qt::BackgroundRole).isValid());
    QTRY_VERIFY(!cell.data(Qt::BackgroundRole).isValid());
}

void TestWatchModel::editsOnlyWhenLive()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex row = add(model, "g_i32");
    const QModelIndex cell = row.siblingAtColumn(WatchTreeModel::ValueColumn);
    model.setVisibleRows({row});
    model.applySnapshot({{.address = 0x2000000C, .bytes = {1, 0, 0, 0}}});
    QVERIFY(!(model.flags(cell) & Qt::ItemIsEditable));

    model.setLive(true);
    QVERIFY(model.flags(cell) & Qt::ItemIsEditable);
    QSignalSpy writes(&model, &WatchTreeModel::writeRequested);
    QSignalSpy rejected(&model, &WatchTreeModel::inputRejected);
    QVERIFY(model.setData(cell, "-2", Qt::EditRole));
    QCOMPARE(writes.size(), 1);
    QCOMPARE(writes[0].at(0).value<ValueWrite>().bytes,
             (std::vector<std::uint8_t>{0xFE, 0xFF, 0xFF, 0xFF}));
    QCOMPARE(writes[0].at(1).toString(), "g_i32: 1 -> -2");
    QVERIFY(!model.setData(cell, "many", Qt::EditRole));
    QCOMPARE(writes.size(), 1);
    QCOMPARE(rejected.size(), 1);
}

void TestWatchModel::formatAppliesToChildren()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex matrix = add(model, "g_matrix");
    model.setFormat(matrix, NumberFormat::Hex);
    const QModelIndex element = child(child(matrix, "[1]"), "[2]");
    QCOMPARE(element.siblingAtColumn(WatchTreeModel::FormatColumn).data().toString(), "Hex");
    model.setVisibleRows({element});
    model.applySnapshot({{.address = 0x2000003C, .bytes = {0, 0, 0x1F, 0}}});
    QCOMPARE(value(element), "0x001F");
}

void TestWatchModel::showsUnreadableMemory()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex row = add(model, "g_u8");
    model.setVisibleRows({row});
    model.applySnapshot({{.address = 0x20000008, .status = ProbeStatus::BusFault}});
    QCOMPARE(value(row), "<cannot read>");
}

void TestWatchModel::groupsLargeArrays()
{
    // void, uint8_t, and an array of 25 000 bytes
    std::vector<TypeInfo> types(3);
    types[1] = {.kind = TypeKind::UnsignedInt, .name = "uint8_t", .size = 1};
    types[2] = {.kind = TypeKind::Array, .name = "uint8_t[25000]", .size = 25000,
                .elementType = 1, .elementCount = 25000};
    const Variable buffer{.node = {.name = "buffer", .address = 0x20000000, .type = 2}};
    const auto symbols = std::make_shared<const ElfSymbols>(
        types, std::vector{buffer}, std::vector<std::string>{}, std::vector<LineRow>{},
        std::vector<MemoryRegion>{});

    WatchTreeModel model;
    model.setSymbols(symbols);
    const QModelIndex root = model.addVariable(buffer);
    QCOMPARE(model.rowCount(root), 3);
    const QModelIndex last = child(root, "[20000..24999]");
    QVERIFY(last.isValid());
    QCOMPARE(model.rowCount(last), 50);
    const QModelIndex inner = child(last, "[24900..24999]");
    QCOMPARE(model.rowCount(inner), 100);
    const QModelIndex element = child(inner, "[24999]");
    QCOMPARE(model.setVisibleRows({element}),
             (std::vector<MemoryRange>{{0x20000000 + 24999, 1}}));
}

void TestWatchModel::keepsListAfterRebuild()
{
    WatchTreeModel model;
    WatchView view;
    view.setWatchModel(&model);
    model.setSymbols(m_symbols);
    const QModelIndex sensor = add(model, "g_sensor");
    view.expand(sensor);
    model.setFormat(child(sensor, "id"), NumberFormat::Hex);
    add(model, "g_u8");

    // A build without these variables, then one that has them again.
    model.setSymbols(ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample_cpp.elf").symbols);
    QCOMPARE(model.rowCount(), 3); // with the row for adding
    QCOMPARE(value(model.index(0, 0)), "<not in this build>");
    QCOMPARE(model.rowCount(model.index(0, 0)), 0);

    model.setSymbols(m_symbols);
    QCOMPARE(model.rowCount(model.index(0, 0)), 7);
    QCOMPARE(value(model.index(0, 0)), "{...}");

    // An ordinary rebuild keeps expanded rows and formats too.
    view.expand(model.index(0, 0));
    model.setFormat(child(model.index(0, 0), "id"), NumberFormat::Hex);
    model.setSymbols(m_symbols);
    QVERIFY(view.isExpanded(model.index(0, 0)));
    QCOMPARE(child(model.index(0, 0), "id")
                 .siblingAtColumn(WatchTreeModel::FormatColumn).data().toString(), "Hex");
}

void TestWatchModel::editorKeepsTypedText()
{
    WatchTreeModel model;
    WatchView view;
    view.setWatchModel(&model);
    model.setSymbols(m_symbols);
    model.setLive(true);
    const QModelIndex row = add(model, "g_u8");
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    model.setVisibleRows({row});
    model.applySnapshot({{.address = 0x20000008, .bytes = {5, 0, 0, 0}}});

    view.edit(row.siblingAtColumn(WatchTreeModel::ValueColumn));
    auto *editor = view.findChild<QLineEdit *>();
    QVERIFY(editor);
    QCOMPARE(editor->text(), "5");
    editor->selectAll();
    QTest::keyClicks(editor, "77");
    model.setVisibleRows({row});
    model.applySnapshot({{.address = 0x20000008, .bytes = {6, 0, 0, 0}}});
    QCOMPARE(editor->text(), "77");

    QSignalSpy writes(&model, &WatchTreeModel::writeRequested);
    QTest::keyClick(editor, Qt::Key_Return);
    QTRY_COMPARE(writes.size(), 1);
    QCOMPARE(writes[0].at(0).value<ValueWrite>().bytes, (std::vector<std::uint8_t>{77}));
}

void TestWatchModel::describesChangeOfMember()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    model.setLive(true);
    const QModelIndex channel = child(add(model, "g_sensor"), "channel"); // bits 1 to 5
    const std::vector<MemoryRange> ranges = model.setVisibleRows({channel});
    QCOMPARE(ranges.size(), 1u);
    model.applySnapshot({{.address = ranges[0].address, .bytes = {0x07, 0, 0, 0}}});
    model.setFormat(channel, NumberFormat::Hex);
    QSignalSpy writes(&model, &WatchTreeModel::writeRequested);
    QVERIFY(model.setData(channel.siblingAtColumn(WatchTreeModel::ValueColumn), "17",
                          Qt::EditRole));
    QCOMPARE(writes[0].at(1).toString(), "g_sensor.channel: 0x03 -> 0x11");
}

void TestWatchModel::windowShowsAndWritesValues()
{
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *symbols = window.findChild<QTreeView *>("symbols");
    auto *watch = window.findChild<WatchView *>("watch");
    auto *console = window.findChild<QPlainTextEdit *>("console");
    const auto trigger = [&](const char *text) {
        for (QAction *action : window.findChildren<QAction *>()) {
            if (action->text() == QLatin1String(text)) {
                action->trigger();
                return;
            }
        }
        QFAIL(text);
    };

    window.openElf(COLDHEX_FIXTURE_DIR "/sample.elf");
    QTRY_COMPARE(symbols->model()->rowCount(), 10);
    window.findChild<QLineEdit *>("filter")->setText("G_U8");
    QCOMPARE(symbols->model()->rowCount(), 1);
    symbols->selectAll();
    trigger("Add");
    QCOMPARE(watch->model()->rowCount(), 2); // and the row for adding

    // The mock probe is last, after any probe plugged into this computer.
    auto *probes = window.findChild<QComboBox *>("probe");
    QTest::qWait(300); // the search for probes runs in the background
    probes->setCurrentIndex(probes->count() - 1);
    trigger("Connect");
    const auto cell = [&] { return watch->model()->index(0, WatchTreeModel::ValueColumn); };
    QTRY_COMPARE(cell().data().toString(), "18"); // the initial value in the file

    QVERIFY(watch->model()->setData(cell(), "0x2A"));
    QTRY_COMPARE(cell().data().toString(), "42");
    QTRY_VERIFY(console->toPlainText().contains("INFO: g_u8: 18 -> 42"));

    trigger("Disconnect");
    QTRY_VERIFY(console->toPlainText().contains("Not connected"));
    QVERIFY(!(cell().flags() & Qt::ItemIsEditable));
}

void TestWatchModel::consoleFoldsToItsHeader()
{
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *dock = window.findChild<ConsoleDock *>();
    auto *console = window.findChild<QPlainTextEdit *>("console");
    auto *header = window.findChild<QWidget *>("consoleHeader");
    QVERIFY(console->isVisible());
    QTest::qWait(50); // the first layout
    const int openHeight = dock->height();

    QTest::mouseClick(header, Qt::LeftButton);
    QVERIFY(dock->isFolded());
    QVERIFY(!console->isVisible());
    QVERIFY(header->isVisible());
    QTRY_COMPARE(dock->height(), header->height());
    QCOMPARE(header->width(), window.width());
    QVERIFY(!dock->openAction()->isChecked());

    // Messages are kept, and a long one does not make the window wider.
    const int width = window.minimumSizeHint().width();
    dock->log(ConsoleDock::Level::Warning, QString(1000, 'x'));
    QCOMPARE(window.minimumSizeHint().width(), width);

    QTest::mouseClick(header, Qt::LeftButton);
    QVERIFY(console->isVisible());
    QTRY_COMPARE(dock->height(), openHeight);
    QVERIFY(console->toPlainText().contains("WARNING: xxx"));

    // The menu does the same.
    dock->openAction()->trigger();
    QVERIFY(dock->isFolded());
}

void TestWatchModel::foldedConsoleShowsUnreadProblems()
{
    using Level = ConsoleDock::Level;
    ConsoleDock dock;
    auto *header = dock.findChild<QWidget *>("consoleHeader");
    auto *console = dock.findChild<QPlainTextEdit *>("console");
    const auto shown = [&] { return header->accessibleName(); };

    // Seen, because the console was open.
    dock.log(Level::Warning, "seen");
    dock.setFolded(true);
    QCOMPARE(shown(), "Console Output");

    dock.log(Level::Info, "a: 1 -> 0");
    QCOMPARE(shown(), "Console Output");
    dock.log(Level::Warning, "another program");
    QCOMPARE(shown(), "Console Output: another program");
    dock.log(Level::Error, "connection lost");
    dock.log(Level::Info, "connected");
    QCOMPARE(shown(), "Console Output: (2)  connection lost");

    dock.setFolded(false);
    QCOMPARE(shown(), "Console Output");
    dock.setFolded(true);
    QCOMPARE(shown(), "Console Output");
    QVERIFY(console->toPlainText().contains("another program"));

    // Counting starts again.
    dock.log(Level::Warning, "new");
    QCOMPARE(shown(), "Console Output: new");
}

void TestWatchModel::showsTexts()
{
    const auto symbols = ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample_text.elf").symbols;
    QVERIFY(symbols);
    MockProbe probe(symbols->memoryRegions());
    QCOMPARE(probe.connect(), ProbeStatus::Ok);
    WatchTreeModel model;
    model.setSymbols(symbols);
    model.setLive(true);
    QModelIndexList rows;
    for (const char *name : {"g_text", "g_long", "g_names", "g_device", "g_version", "g_bytes",
                             "g_signed", "g_letter"}) {
        rows.append(model.addVariable(*symbols->findVariable(name)));
    }
    rows.append(model.index(0, 0, rows[2])); // g_names[0]
    rows.append(model.index(0, 0, rows[3])); // g_device.name
    const auto update = [&] {
        std::vector<MemoryBlock> blocks;
        for (const MemoryRange &range : planReads(model.setVisibleRows(rows))) {
            std::vector<std::uint32_t> words(range.size / 4);
            QCOMPARE(probe.readMem32(range.address, words), ProbeStatus::Ok);
            const auto *bytes = reinterpret_cast<const std::uint8_t *>(words.data());
            blocks.push_back({range.address, ProbeStatus::Ok, {bytes, bytes + range.size}});
        }
        model.applySnapshot(blocks);
    };
    const auto value = [&](int row) {
        return rows[row].siblingAtColumn(WatchTreeModel::ValueColumn).data().toString();
    };
    QCOMPARE(value(0), "[16]"); // nothing was read yet
    update();
    QCOMPARE(value(0), "\"ready\"");
    QCOMPARE(value(1), "\"long\"");
    QCOMPARE(value(2), "[2]"); // two texts
    QCOMPARE(value(3), "{...}");
    QCOMPARE(value(4), "\"v1.0\"");
    QCOMPARE(value(5), "[4]"); // numbers, although they could be letters
    QCOMPARE(value(6), "[4]");
    QCOMPARE(value(7), "65 'A'");
    QCOMPARE(value(8), "\"one\"");
    QCOMPARE(value(9), "\"probe\"");
    QVERIFY(!model.isPlottable(rows[0]));
    QVERIFY(model.isPlottable(rows[7]));

    // The whole text is not edited, but a single character is.
    const auto cell = [&](int row) { return rows[row].siblingAtColumn(WatchTreeModel::ValueColumn); };
    QVERIFY(!(model.flags(cell(0)) & Qt::ItemIsEditable));
    QCOMPARE(cell(7).data(Qt::EditRole).toString(), "65");
    QSignalSpy writes(&model, &WatchTreeModel::writeRequested);
    QVERIFY(model.setData(cell(7), "Z", Qt::EditRole));
    QCOMPARE(writes.size(), 1);
    QCOMPARE(writes[0].at(1).toString(), "g_letter: 65 'A' -> 90 'Z'");

    const std::uint32_t address = symbols->findVariable("g_text")->node.address;
    QCOMPARE(probe.writeMem8(address + 5, '!'), ProbeStatus::Ok);
    const std::uint32_t longAddress = symbols->findVariable("g_long")->node.address;
    for (std::uint32_t i = 0; i < 300; ++i) {
        QCOMPARE(probe.writeMem8(longAddress + i, 'x'), ProbeStatus::Ok);
    }
    update();
    QCOMPARE(value(0), "\"ready!\"");
    QCOMPARE(value(1), '"' + QString(128, 'x') + "\"...");
    QVERIFY(cell(0).data(Qt::BackgroundRole).isValid()); // it changed

    model.applySnapshot({{address & ~3u, ProbeStatus::BusFault, {}}});
}

QTEST_MAIN(TestWatchModel)
#include "test_watch_model.moc"
