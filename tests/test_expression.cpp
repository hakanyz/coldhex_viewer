#include "core/ElfSymbolParser.h"
#include "core/Expression.h"
#include "ui/ExpressionEdit.h"
#include "ui/MainWindow.h"
#include "ui/PlotPanel.h"
#include "ui/WatchTreeModel.h"
#include "ui/WatchView.h"

#include <QAbstractItemModelTester>
#include <QAction>
#include <QComboBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSignalSpy>
#include <QtTest>

#include <cmath>
#include <random>

// Calculated rows: reading the text, finding the variables, showing the result.
class TestExpression : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void calculates_data();
    void calculates();
    void rejects_data();
    void rejects();
    void readsNamesAndVariables();
    void survivesRandomText();

    void findsPaths_data();
    void findsPaths();
    void findsMembersOfBaseClass();

    void modelCalculates();
    void modelReadsHiddenVariables();
    void modelRejectsMistakes();
    void modelHandlesUnreadableMemory();
    void modelPlots();
    void modelEdits();
    void modelKeepsExpressionsAfterRebuild();
    void singleVariableIsAnOrdinaryRow();
    void singleVariableCanBeAPart();
    void expressionBecomesOrdinaryRow();
    void addRowStaysLast();
    void addRowKeepsRejectedText();
    void completesInsideTheTable();

    void editProposesNames_data();
    void editProposesNames();
    void editInsertsName();
    void windowAddsExpression();

private:
    static double calculate(const char *text)
    {
        const auto parsed = Expression::parse(text);
        const auto *expression = std::get_if<Expression>(&parsed);
        return expression ? expression->evaluate({}) : NAN;
    }
    static QString value(const QModelIndex &row)
    {
        return row.siblingAtColumn(WatchTreeModel::ValueColumn).data().toString();
    }

    std::shared_ptr<const ElfSymbols> m_symbols;
};

void TestExpression::initTestCase()
{
    m_symbols = ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample.elf").symbols;
    QVERIFY(m_symbols);
}

void TestExpression::calculates_data()
{
    QTest::addColumn<QByteArray>("text");
    QTest::addColumn<double>("result");
    const auto row = [](const char *text, double result) {
        QTest::newRow(text) << QByteArray(text) << result;
    };
    row("1 + 2 * 3", 7);
    row("(1 + 2) * 3", 9);
    row("10 - 4 - 3", 3);
    row("24 / 4 / 2", 3);
    row("5 / 2", 2.5);
    row("-2 * -3", 6);
    row("2 - -3", 5);
    row("--2", 2);
    row("-(1 + 2)", -3);
    row("4095 * 3.3 / 4095", 3.3);
    row("0x10 + 1", 17);
    row(".5 + 1e3", 1000.5);
    row("  1+1  ", 2);
    row("abs(-3) + max(1, 2) * min(3, 4)", 9);
    row("sqrt(pow(3, 2) + pow(4, 2))", 5);
    row("cos(0) + sin(0)", 1);
    row("sum = 1 + 1", 2);
}

void TestExpression::calculates()
{
    QFETCH(QByteArray, text);
    QFETCH(double, result);
    QCOMPARE(calculate(text.constData()), result);
}

void TestExpression::rejects_data()
{
    using Kind = ExpressionError::Kind;
    QTest::addColumn<QByteArray>("text");
    QTest::addColumn<Kind>("kind");
    QTest::addColumn<QByteArray>("where");
    const auto row = [](const char *text, Kind kind, const char *where) {
        QTest::newRow(text) << QByteArray(text) << kind << QByteArray(where);
    };
    row("", Kind::Syntax, "");
    row("a -", Kind::Syntax, "");
    row("a b", Kind::Syntax, "b");
    row("(a", Kind::Syntax, "");
    row("a)", Kind::Syntax, ")");
    row("a * / b", Kind::Syntax, "/ b");
    row("12ab", Kind::Syntax, "ab");
    row("a[i]", Kind::Syntax, "i]");
    row("a[1", Kind::Syntax, "");
    row("a.", Kind::Syntax, "");
    row("a == b", Kind::Syntax, "= b");
    row("= a", Kind::Syntax, "= a");
    row("x =", Kind::Syntax, "");
    row("a % b", Kind::Syntax, "% b");
    row("0x", Kind::Syntax, "0x");
    row("foo(1)", Kind::UnknownFunction, "foo");
    row("max(1)", Kind::ArgumentCount, "max");
    row("abs()", Kind::ArgumentCount, "abs");
}

void TestExpression::rejects()
{
    QFETCH(QByteArray, text);
    QFETCH(ExpressionError::Kind, kind);
    QFETCH(QByteArray, where);
    const auto parsed = Expression::parse(text.toStdString());
    const auto *error = std::get_if<ExpressionError>(&parsed);
    QVERIFY(error);
    QCOMPARE(error->kind, kind);
    QCOMPARE(QByteArray::fromStdString(error->text), where);
}

void TestExpression::readsNamesAndVariables()
{
    const auto parsed = Expression::parse(" speed error = ns::a . b[2] - x + ns::a.b[2]");
    const auto *expression = std::get_if<Expression>(&parsed);
    QVERIFY(expression);
    QCOMPARE(expression->name(), "speed error");
    QCOMPARE(expression->variables(), (std::vector<std::string>{"ns::a.b[2]", "x"}));
    QCOMPARE(expression->evaluate(std::vector<double>{10, 3}), 17.0);

    const auto unnamed = Expression::parse("a - b");
    QCOMPARE(std::get<Expression>(unnamed).name(), "a - b");
}

void TestExpression::survivesRandomText()
{
    const std::string characters = "ab1.0x()[]+-*/,=: _e";
    std::mt19937 random(1);
    for (int round = 0; round < 20'000; ++round) {
        std::string text;
        for (auto length = random() % 16; length > 0; --length) {
            text += characters[random() % characters.size()];
        }
        const auto parsed = Expression::parse(text);
        if (const auto *expression = std::get_if<Expression>(&parsed)) {
            expression->evaluate(std::vector<double>(expression->variables().size(), 1));
        }
    }
    QVERIFY(std::holds_alternative<ExpressionError>(
        Expression::parse(std::string(100'000, '('))));
}

void TestExpression::findsPaths_data()
{
    QTest::addColumn<QByteArray>("path");
    QTest::addColumn<quint32>("address"); // 0: not found
    const auto row = [](const char *path, quint32 address) {
        QTest::newRow(path) << QByteArray(path) << address;
    };
    row("g_u8", 0x20000008);
    row("g_sensor.position.y", 0x20000018 + 8);
    row("g_sensor.samples[3]", 0x20000018 + 18);
    row("g_matrix[1][2]", 0x20000034 + 10);
    row("g_sensor.status.bytes[1]", 0x20000018 + 21);
    row("missing", 0);
    row("g_sensor.missing", 0);
    row("g_sensor.samples[4]", 0);
    row("g_u8[0]", 0);
    row("g_u8.x", 0);
    row("g_sensor.samples[1", 0);
    row("g_sensor.samples[]", 0);
    row("", 0);
}

void TestExpression::findsPaths()
{
    QFETCH(QByteArray, path);
    QFETCH(quint32, address);
    const auto node = m_symbols->findPath(path.toStdString());
    QCOMPARE(node ? node->address : 0, address);
}

void TestExpression::findsMembersOfBaseClass()
{
    const auto symbols = ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample_cpp.elf").symbols;
    QVERIFY(symbols);
    const auto motor = symbols->findPath("app::g_motor");
    const auto id = symbols->findPath("app::g_motor.id"); // declared in Base
    QVERIFY(motor && id);
    QCOMPARE(id->address, motor->address);
}

void TestExpression::modelCalculates()
{
    WatchTreeModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    model.setSymbols(m_symbols);
    model.setLive(true);
    const QModelIndex row = model.addExpression("diff = g_i32 - g_u8 * 2");
    QVERIFY(row.isValid());
    QCOMPARE(row.data().toString(), "diff");
    QCOMPARE(row.siblingAtColumn(WatchTreeModel::TypeColumn).data().toString(), "expression");
    QCOMPARE(model.rowCount(row), 0);
    QCOMPARE(value(row), "");

    QCOMPARE(model.setVisibleRows({row}),
             (std::vector<MemoryRange>{{0x2000000C, 4}, {0x20000008, 1}}));
    model.applySnapshot({{.address = 0x20000008, .bytes = {3, 0, 0, 0, 1, 0, 0, 0}}});
    QCOMPARE(value(row), "-5");
    const QModelIndex cell = row.siblingAtColumn(WatchTreeModel::ValueColumn);
    QVERIFY(!cell.data(Qt::BackgroundRole).isValid());
    QVERIFY(!(model.flags(cell) & Qt::ItemIsEditable));

    model.applySnapshot({{.address = 0x20000008, .bytes = {4, 0, 0, 0, 1, 0, 0, 0}}});
    QCOMPARE(value(row), "-7");
    QVERIFY(cell.data(Qt::BackgroundRole).isValid());
}

void TestExpression::modelReadsHiddenVariables()
{
    // The members do not have to be expanded or in the list.
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex row = model.addExpression("g_sensor.position.x + g_sensor.samples[0]");
    model.setVisibleRows({row});
    model.applySnapshot(
        {{.address = 0x2000001C,
          .bytes = {0, 0, 0xC0, 0x3F, 0, 0, 0, 0, 0xFE, 0xFF, 0, 0}}});
    QCOMPARE(value(row), "-0.5");
    model.removeVariables({row});
    QCOMPARE(model.rowCount(), 0);
}

void TestExpression::modelRejectsMistakes()
{
    WatchTreeModel model;
    QSignalSpy rejected(&model, &WatchTreeModel::expressionRejected);
    QVERIFY(!model.addExpression("1").isValid()); // no file is open
    model.setSymbols(m_symbols);
    for (const char *text : {"g_u8 -", "g_u9 - 1", "g_u9", "g_sensor.nothing", "g_sensor * 2", "foo(1)", "max(1)"}) {
        rejected.clear();
        QVERIFY(!model.addExpression(text).isValid());
        QCOMPARE(rejected.size(), 1);
        QVERIFY(!rejected[0].at(0).toString().isEmpty());
    }
    QCOMPARE(model.rowCount(), 0);
}

void TestExpression::modelHandlesUnreadableMemory()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex failed = model.addExpression("max(g_u8, 1)");
    const QModelIndex division = model.addExpression("1 / g_i32");
    model.setVisibleRows({failed, division});
    model.applySnapshot({{.address = 0x20000008, .status = ProbeStatus::BusFault},
                         {.address = 0x2000000C, .bytes = {0, 0, 0, 0}}});
    QCOMPARE(value(failed), "<no result>");
    QCOMPARE(value(division), "<no result>");
    // A snapshot without these addresses changes nothing.
    model.applySnapshot({{.address = 0x2000000C, .bytes = {2, 0, 0, 0}}});
    QCOMPARE(value(failed), "<no result>");
    QCOMPARE(value(division), "0.5");
}

void TestExpression::modelPlots()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex row = model.addExpression("double = g_u8 * 2");
    const QModelIndex cell = row.siblingAtColumn(WatchTreeModel::PlotColumn);
    QVERIFY(model.setData(cell, Qt::Checked, Qt::CheckStateRole));
    QCOMPARE(model.plottedSeries().at(0).name, "double");
    QCOMPARE(model.setVisibleRows({}), (std::vector<MemoryRange>{{0x20000008, 1}}));
    const auto samples = model.plotSamples({{.address = 0x20000008, .bytes = {21, 0, 0, 0}}});
    QCOMPARE(samples.size(), 1u);
    QCOMPARE(samples[0].value, 42.0);
}

void TestExpression::modelEdits()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex row = model.addExpression("e = g_u8 + 1");
    QSignalSpy reads(&model, &WatchTreeModel::readsChanged);
    QSignalSpy rejected(&model, &WatchTreeModel::expressionRejected);
    QVERIFY(model.flags(row) & Qt::ItemIsEditable);
    QCOMPARE(row.data(Qt::EditRole).toString(), "e = g_u8 + 1");
    QVERIFY(model.setData(row, "f = g_i32 * 2", Qt::EditRole));
    QCOMPARE(row.data().toString(), "f");
    QCOMPARE(reads.size(), 1);
    QVERIFY(!model.setData(row, "g_i32 +", Qt::EditRole));
    QCOMPARE(rejected.size(), 1);
    QCOMPARE(row.data().toString(), "f");
}

void TestExpression::modelKeepsExpressionsAfterRebuild()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    model.addVariable(*m_symbols->findVariable("g_u8"));
    model.setPlotted(model.addExpression("e = g_u8 + 1"), true);
    const int id = model.plottedSeries().at(0).id;

    model.setSymbols(ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample_cpp.elf").symbols);
    QCOMPARE(value(model.index(1, 0)), "<g_u8 not found>");
    QCOMPARE(model.setVisibleRows({model.index(1, 0)}).size(), 0u);

    model.setSymbols(m_symbols);
    QCOMPARE(value(model.index(1, 0)), "");
    QCOMPARE(model.setVisibleRows({model.index(1, 0)}).size(), 2u); // visible and plotted
    QCOMPARE(model.plottedSeries().at(0).id, id);
}

void TestExpression::singleVariableIsAnOrdinaryRow()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    model.setLive(true);
    const QModelIndex row = model.addExpression(" g_u8 ");
    QVERIFY(row.isValid());
    QVERIFY(!model.isExpression(row));
    QCOMPARE(row.siblingAtColumn(WatchTreeModel::TypeColumn).data().toString(), "uint8_t");
    // Adding it from the list of variables finds the same row.
    QCOMPARE(model.addVariable(*m_symbols->findVariable("g_u8")), row);

    model.setVisibleRows({row});
    model.applySnapshot({{.address = 0x20000008, .bytes = {3, 0, 0, 0}}});
    const QModelIndex cell = row.siblingAtColumn(WatchTreeModel::ValueColumn);
    QVERIFY(model.flags(cell) & Qt::ItemIsEditable);
    QSignalSpy writes(&model, &WatchTreeModel::writeRequested);
    QVERIFY(model.setData(cell, "7", Qt::EditRole));
    QCOMPARE(writes.size(), 1);
    QCOMPARE(writes[0].at(0).value<ValueWrite>().address, 0x20000008u);

    // A struct opens like any other.
    QCOMPARE(model.rowCount(model.addExpression("g_sensor")), 7);
}

void TestExpression::singleVariableCanBeAPart()
{
    WatchTreeModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    model.setSymbols(m_symbols);
    model.setLive(true);
    const QModelIndex x = model.addExpression("g_sensor.position.x");
    const QModelIndex named = model.addExpression("place = g_sensor.position");
    QCOMPARE(model.addExpression("g_sensor.position.x"), x); // not twice
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(x.data().toString(), "g_sensor.position.x");
    QCOMPARE(named.data().toString(), "place");
    QCOMPARE(model.rowCount(named), 2);

    // Names for use in another expression are those of the program.
    const QModelIndex y = model.index(1, 0, named);
    QCOMPARE(model.expressionName(y), "g_sensor.position.y");
    QCOMPARE(model.expressionName(named), "g_sensor.position");
    model.setPlotted(y, true);
    QCOMPARE(model.plottedSeries().at(0).name, "place.y");

    model.setVisibleRows({x});
    model.applySnapshot({{.address = 0x2000001C, .bytes = {0, 0, 0xC0, 0x3F}}});
    QCOMPARE(value(x), "1.5");
    QVERIFY(model.flags(x.siblingAtColumn(WatchTreeModel::ValueColumn)) & Qt::ItemIsEditable);

    model.setFormat(x, NumberFormat::Hex);
    model.setSymbols(ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample_cpp.elf").symbols);
    QCOMPARE(value(model.index(0, 0)), "<not in this build>");
    model.setSymbols(m_symbols);
    QCOMPARE(model.index(0, WatchTreeModel::AddressColumn).data().toString(), "0x2000001C");
    QCOMPARE(model.index(0, WatchTreeModel::FormatColumn).data().toString(), "Hex");
    QCOMPARE(model.index(1, 0).data().toString(), "place");
}

void TestExpression::expressionBecomesOrdinaryRow()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex row = model.addExpression("e = g_u8 + 1");
    QVERIFY(model.isExpression(row));
    QVERIFY(model.setData(row, "e = g_u8", Qt::EditRole));
    QVERIFY(!model.isExpression(row));
    QCOMPARE(row.siblingAtColumn(WatchTreeModel::TypeColumn).data().toString(), "uint8_t");
    QCOMPARE(row.data().toString(), "e");
}

void TestExpression::addRowStaysLast()
{
    WatchTreeModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    model.showAddRow();
    QCOMPARE(model.rowCount(), 1);
    model.setSymbols(m_symbols);
    model.addVariable(*m_symbols->findVariable("g_u8"));
    model.addExpression("g_u8 + 1");
    model.addVariable(*m_symbols->findVariable("g_i32"));
    QCOMPARE(model.rowCount(), 4);
    QCOMPARE(model.addRowIndex().row(), 3);
    QVERIFY(model.isAddRow(model.index(3, 0)));

    // It takes no part in anything that is done with variables.
    const QModelIndex row = model.addRowIndex();
    QVERIFY(!(model.flags(row) & Qt::ItemIsSelectable));
    QVERIFY(!model.isPlottable(row));
    QCOMPARE(model.setVisibleRows({row}).size(), 0u);
    model.removeVariables({row});
    QCOMPARE(model.rowCount(), 4);

    model.removeVariables({model.index(0, 0), model.index(1, 0)});
    QCOMPARE(model.addRowIndex().row(), 1);
    model.setSymbols(m_symbols);
    QCOMPARE(model.addRowIndex().row(), 1);
    model.clear();
    QCOMPARE(model.addRowIndex().row(), 0);
    QCOMPARE(model.rowCount(), 1);
}

void TestExpression::addRowKeepsRejectedText()
{
    WatchTreeModel model;
    model.showAddRow();
    model.setSymbols(m_symbols);
    QVERIFY(!model.setData(model.addRowIndex(), "g_u8 *", Qt::EditRole));
    QCOMPARE(model.addRowIndex().data(Qt::EditRole).toString(), "g_u8 *");
    QVERIFY(model.setData(model.addRowIndex(), "g_u8 * 2", Qt::EditRole));
    QCOMPARE(model.addRowIndex().data(Qt::EditRole).toString(), "");
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(model.setData(model.addRowIndex(), "  ", Qt::EditRole)); // just left again
    QCOMPARE(model.rowCount(), 2);
}

void TestExpression::completesInsideTheTable()
{
    WatchTreeModel model;
    WatchView view;
    view.setWatchModel(&model);
    model.setSymbols(m_symbols);
    view.resize(800, 300);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.addExpression();
    QPointer<ExpressionEdit> edit = view.findChild<ExpressionEdit *>();
    QVERIFY(edit);
    QVERIFY(edit->width() > 600); // not only the first column

    // The list of names must not close the editor or store the text.
    QTest::keyClicks(edit, "2 * g_dou");
    QTRY_VERIFY(QApplication::activePopupWidget());
    QVERIFY(edit);
    QCOMPARE(model.rowCount(), 1);
    QTest::keyClick(QApplication::activePopupWidget(), Qt::Key_Down);
    QTest::keyClick(QApplication::activePopupWidget(), Qt::Key_Return);
    QVERIFY(edit);
    QCOMPARE(edit->text(), "2 * g_double");
    QTest::keyClick(edit, Qt::Key_Return);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.index(0, 0).data().toString(), "2 * g_double");
}

void TestExpression::editProposesNames_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<QStringList>("names");
    QTest::newRow("start") << "g_s" << QStringList{"g_sensor", "g_sensor_ptr"};
    QTest::newRow("inside a name") << "1 + counter" << QStringList{"s_file_counter", "s_local_counter"};
    QTest::newRow("member") << "g_u8 - g_sensor.po" << QStringList{"g_sensor.position"};
    QTest::newRow("nested") << "g_sensor.position." << QStringList{"g_sensor.position.x", "g_sensor.position.y"};
    QTest::newRow("too short") << "g" << QStringList{};
    QTest::newRow("complete") << "g_double" << QStringList{};
    QTest::newRow("number") << "12" << QStringList{};
    QTest::newRow("unknown object") << "nothing.x" << QStringList{};
}

void TestExpression::editProposesNames()
{
    QFETCH(QString, text);
    QFETCH(QStringList, names);
    ExpressionEdit edit;
    edit.setSymbols(m_symbols);
    edit.setText(text);
    QCOMPARE(edit.completions(), names);
}

void TestExpression::editInsertsName()
{
    ExpressionEdit edit;
    edit.setSymbols(m_symbols);
    edit.show();
    QVERIFY(QTest::qWaitForWindowExposed(&edit));
    edit.setFocus();
    QTest::keyClicks(&edit, "2 * g_dou");
    QTRY_VERIFY(QApplication::activePopupWidget());
    QTest::keyClick(QApplication::activePopupWidget(), Qt::Key_Down);
    QTest::keyClick(QApplication::activePopupWidget(), Qt::Key_Return);
    QCOMPARE(edit.text(), "2 * g_double");
}

void TestExpression::windowAddsExpression()
{
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *symbols = window.findChild<QTreeView *>("symbols");
    auto *watch = window.findChild<WatchView *>("watch");
    auto *console = window.findChild<QPlainTextEdit *>("console");
    auto *probes = window.findChild<QComboBox *>("probe");
    window.openElf(COLDHEX_FIXTURE_DIR "/sample.elf");
    QTRY_COMPARE(symbols->model()->rowCount(), 10);

    auto *model = qobject_cast<WatchTreeModel *>(watch->model());
    QCOMPARE(model->rowCount(), 1); // only the row for adding
    QCOMPARE(model->addRowIndex().data().toString(), "+ Add expression");

    // One click opens the editor; a mistake keeps it open.
    QTest::mouseClick(watch->viewport(), Qt::LeftButton, {},
                      watch->visualRect(model->addRowIndex()).center());
    QPointer<ExpressionEdit> edit = watch->findChild<ExpressionEdit *>();
    QVERIFY(edit);
    edit->setText("sum = g_u8 + ");
    QTest::keyClick(edit, Qt::Key_Return);
    QCOMPARE(model->rowCount(), 1);
    QVERIFY(edit && edit->isVisible());
    QVERIFY(edit->property("rejected").toBool());
    QVERIFY(console->toPlainText().contains("not complete"));

    edit->setText("sum = g_u8 + g_double"); // 18 + 2.25 in the file
    QVERIFY(!edit->property("rejected").toBool());
    QTest::keyClick(edit, Qt::Key_Return);
    QCOMPARE(model->rowCount(), 2);
    QTRY_VERIFY(!edit);
    QCOMPARE(model->index(0, 0).data().toString(), "sum");
    QCOMPARE(model->addRowIndex().row(), 1);
    QCOMPARE(model->addRowIndex().data().toString(), "+ Add expression");

    QTest::qWait(300); // the search for probes runs in the background
    probes->setCurrentIndex(probes->count() - 1);
    for (QAction *action : window.findChildren<QAction *>()) {
        if (action->text() == "Connect") {
            action->trigger();
        }
    }
    QTRY_COMPARE(value(watch->model()->index(0, 0)), "20.25");
}

QTEST_MAIN(TestExpression)
#include "test_expression.moc"
