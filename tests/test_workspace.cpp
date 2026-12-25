#include "core/ElfSymbolParser.h"
#include "ui/ConsoleDock.h"
#include "ui/MainWindow.h"
#include "ui/PlotPanel.h"
#include "ui/PlotView.h"
#include "ui/SettingsStore.h"
#include "ui/Theme.h"
#include "ui/WatchTreeModel.h"
#include "ui/WatchView.h"

#include <QComboBox>
#include <QJsonDocument>
#include <QPlainTextEdit>
#include <QTemporaryDir>
#include <QtTest>

// Saving what the user has arranged, and getting it back after a restart.
class TestWorkspace : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();

    void storeKeepsFiles();
    void storeKeepsDamagedFiles();
    void modelRestoresRows();
    void modelRestoresMissingRowsLater();
    void modelSurvivesNonsense();
    void windowRemembersPrograms();
    void windowRemembersSettings();
    void windowReportsProblems();

private:
    static std::shared_ptr<const ElfSymbols> load(const char *name)
    {
        return ElfSymbolParser::parse(std::string(COLDHEX_FIXTURE_DIR "/") + name).symbols;
    }
    static QModelIndex child(const WatchTreeModel &model, const QModelIndex &parent,
                             const QString &name)
    {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            if (index.data().toString() == name) {
                return index;
            }
        }
        return {};
    }
    static QString consoleText(const MainWindow &window)
    {
        return window.findChild<QPlainTextEdit *>("console")->toPlainText();
    }
    QString folder() const { return m_dir->path(); }

    std::unique_ptr<QTemporaryDir> m_dir;
    std::shared_ptr<const ElfSymbols> m_symbols;
};

void TestWorkspace::initTestCase()
{
    m_symbols = load("sample.elf");
    QVERIFY(m_symbols);
}

void TestWorkspace::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
}

void TestWorkspace::storeKeepsFiles()
{
    const QString subfolder = folder() + "/new/folder";
    QJsonObject content;
    {
        SettingsStore store(subfolder);
        QCOMPARE(store.load("a", content), SettingsStore::Result::Missing);
        QVERIFY(store.save("a", {{"x", 1}}));
        QVERIFY(store.save("b", {{"x", 2}}));
    }
    SettingsStore store(subfolder);
    QCOMPARE(store.load("a", content), SettingsStore::Result::Ok);
    QCOMPARE(content["x"].toInt(), 1);

    // Not written again without a change.
    const QString path = subfolder + "/a.json";
    QVERIFY(QFile::remove(path));
    QVERIFY(store.save("a", {{"x", 1}}));
    QVERIFY(!QFile::exists(path));
    QVERIFY(store.save("a", {{"x", 3}}));
    QVERIFY(QFile::exists(path));

    const QString one = SettingsStore::nameFor(COLDHEX_FIXTURE_DIR "/sample.elf");
    QCOMPARE(SettingsStore::nameFor(COLDHEX_FIXTURE_DIR "/../fixtures/sample.elf"), one);
    QVERIFY(SettingsStore::nameFor("/other/sample.elf") != one);
    QVERIFY(one.startsWith("sample-"));
}

void TestWorkspace::storeKeepsDamagedFiles()
{
    for (const QByteArray &text : {QByteArray(), QByteArray("{\"version\": 1, \"x\""),
                                   QByteArray("[1, 2]"), QByteArray("{\"version\": 99}")}) {
        QFile file(folder() + "/a.json");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
        file.close();
        SettingsStore store(folder());
        QJsonObject content;
        QCOMPARE(store.load("a", content), SettingsStore::Result::Damaged);
        QVERIFY(content.isEmpty());
        QVERIFY(store.save("a", {{"x", 1}}));
        QFile kept(folder() + "/a.json.damaged");
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), text);
    }
}

void TestWorkspace::modelRestoresRows()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex plain = model.addVariable(*m_symbols->findVariable("g_u8"));
    model.setFormat(plain, NumberFormat::Bin);
    const QModelIndex sensor = model.addVariable(*m_symbols->findVariable("g_sensor"));
    const QModelIndex x = child(model, child(model, sensor, "position"), "x");
    QVERIFY(x.isValid());
    model.setPlotted(x, true);
    model.setPlotStyle(x, {QColor(1, 2, 3), PlotStyle::Line::Dotted, PlotStyle::Marker::Circle});
    const QModelIndex sample = child(model, child(model, sensor, "samples"), "[2]");
    model.setFormat(sample, NumberFormat::Hex);
    const QModelIndex sum = model.addExpression("sum = g_u8 + 2 * g_i32");
    model.setPlotted(sum, true);
    QVERIFY(model.addExpression("px = g_sensor.position.x").isValid());

    // Through text, as in a file.
    const QJsonArray saved
        = QJsonDocument::fromJson(QJsonDocument(model.saveRows()).toJson()).array();
    WatchTreeModel other;
    other.setSymbols(m_symbols);
    other.showAddRow();
    // Ids that are in use must not come back.
    other.setPlotted(other.addVariable(*m_symbols->findVariable("g_u8")), true);
    const int used = other.plottedSeries().at(0).id;
    const std::map<int, int> ids = other.restoreRows(saved);

    QCOMPARE(other.saveRows().size(), saved.size());
    QCOMPARE(other.rowCount(), 5); // and the add row
    QCOMPARE(other.addRowIndex().row(), 4);
    QCOMPARE(other.index(0, WatchTreeModel::FormatColumn).data().toString(), "Bin");
    const QModelIndex samples = child(other, other.index(1, 0), "samples");
    QCOMPARE(child(other, samples, "[2]").siblingAtColumn(WatchTreeModel::FormatColumn).data(),
             "Hex");
    QCOMPARE(child(other, samples, "[1]").siblingAtColumn(WatchTreeModel::FormatColumn).data(),
             "Dec");
    QVERIFY(other.isExpression(other.index(2, 0)));
    QCOMPARE(other.expressionName(other.index(2, 0)), "sum = g_u8 + 2 * g_i32");
    QCOMPARE(other.index(3, 0).data().toString(), "px");
    QCOMPARE(other.expressionName(other.index(3, 0)), "g_sensor.position.x");

    const auto before = model.plottedSeries();
    const auto after = other.plottedSeries();
    QCOMPARE(after.size(), 2u);
    for (std::size_t i = 0; i < after.size(); ++i) {
        QCOMPARE(after[i].name, before[i].name);
        QVERIFY(after[i].style == before[i].style);
        QCOMPARE(ids.at(before[i].id), after[i].id);
        QVERIFY(after[i].id != used);
    }
}

void TestWorkspace::modelRestoresMissingRowsLater()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex sensor = model.addVariable(*m_symbols->findVariable("g_sensor"));
    const QModelIndex x = child(model, child(model, sensor, "position"), "x");
    model.setPlotted(x, true);
    const auto before = model.plottedSeries();
    QVERIFY(model.addExpression("e = g_u8 + 1").isValid());

    // Another program does not have them, not even after a restart.
    const auto cpp = load("sample_cpp.elf");
    QVERIFY(cpp && !cpp->findVariable("g_sensor"));
    model.setSymbols(cpp);
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(model.plottedSeries().empty()
            || model.plottedSeries().at(0).name != before.at(0).name);
    WatchTreeModel other;
    other.setSymbols(cpp);
    other.restoreRows(model.saveRows());
    QCOMPARE(other.rowCount(), 2);

    other.setSymbols(m_symbols);
    QCOMPARE(other.plottedSeries().size(), 1u);
    QCOMPARE(other.plottedSeries().at(0).name, before.at(0).name);
    QVERIFY(other.isPlottable(other.index(1, 0)));
}

void TestWorkspace::modelSurvivesNonsense()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QByteArray text = R"([
        1, "text", null, {}, {"expression": "1 +"}, {"expression": 5}, {"name": 3},
        {"path": "g_sensor..x", "name": "y"}, {"path": "no.such[7]", "name": "z"},
        {"name": "g_u8", "function": "", "file": 7, "state": []},
        {"path": "g_sensor", "name": "s", "state": {"format": 99, "plot": "a", "color": "zz",
            "line": -5, "marker": 1e30, "children": [3, {"row": -1}, {"row": 1e9, "name": "id",
            "format": -7}, {"name": "position", "plot": 4, "group": 1},
            {"name": "position", "row": 7, "children": [{"name": "x", "plot": 4}]}]}}
    ])";
    const QJsonArray rows = QJsonDocument::fromJson(text).array();
    QVERIFY(!rows.isEmpty());
    model.restoreRows(rows);
    for (int row = 0; row < model.rowCount(); ++row) {
        for (int column = 0; column < WatchTreeModel::ColumnCount; ++column) {
            model.index(row, column).data();
        }
    }
    QCOMPARE(model.plottedSeries().size(), 1u);
    QCOMPARE(model.plottedSeries().at(0).name, "s.position.x");
    model.setSymbols(m_symbols);
}

void TestWorkspace::windowRemembersPrograms()
{
    const auto open = [](MainWindow &window, const char *name) {
        const auto *view = window.findChild<QTreeView *>("symbols");
        window.openElf(QStringLiteral(COLDHEX_FIXTURE_DIR "/") + QLatin1String(name));
        QTRY_VERIFY(consoleText(window).contains(QLatin1String(name) + " loaded"));
        QTRY_VERIFY(view->model()->rowCount() > 0);
    };
    const auto modelOf = [](MainWindow &window) {
        return static_cast<WatchTreeModel *>(window.findChild<WatchView *>("watch")->model());
    };
    {
        MainWindow window;
        window.useSettings(folder());
        window.show();
        open(window, "sample.elf");
        WatchTreeModel *model = modelOf(window);
        QCOMPARE(model->rowCount(), 1); // only the add row
        const auto symbols = model->symbols();
        const QModelIndex sensor = model->addVariable(*symbols->findVariable("g_sensor"));
        for (const char *name : {"g_u8", "g_i32"}) {
            model->setPlotted(model->addVariable(*symbols->findVariable(name)), true);
        }
        model->setPlotted(model->addExpression("e = g_u8 + 1"), true);
        window.findChild<WatchView *>("watch")->expand(sensor);
        auto *plot = window.findChild<PlotView *>("plot");
        const auto series = model->plottedSeries();
        plot->joinGraphs(series[2].id, series[0].id);
        plot->setFixedRange(series[1].id, ValueRange{-5, 7.5});
        plot->setSpan(30);

        // Another program has its own list.
        open(window, "sample_cpp.elf");
        QCOMPARE(model->rowCount(), 1);
        QVERIFY(model->plottedSeries().empty());
        open(window, "sample.elf");
        QTRY_COMPARE(model->rowCount(), 5);
        window.close();
    }
    QCOMPARE(QDir(folder()).entryList({"*.json"}, QDir::Files).size(), 3);

    MainWindow window;
    window.useSettings(folder());
    window.show();
    window.openLastElf();
    WatchTreeModel *model = modelOf(window);
    QTRY_COMPARE(model->rowCount(), 5);
    QVERIFY(window.findChild<WatchView *>("watch")->isExpanded(model->index(0, 0)));
    const auto series = model->plottedSeries();
    QCOMPARE(series.size(), 3u);
    auto *plot = window.findChild<PlotView *>("plot");
    QCOMPARE(plot->span(), 30.0);
    QCOMPARE(plot->graphs().size(), 2u);
    QCOMPARE(plot->graphs()[0].seriesIds, (std::vector<int>{series[0].id, series[2].id}));
    QCOMPARE(plot->fixedRange(series[1].id)->high, 7.5);
    QVERIFY(!plot->fixedRange(series[0].id));
    QTRY_VERIFY(window.findChild<PlotPanel *>("plotPanel")->isVisible());
    // Never connects by itself.
    QTest::qWait(300);
    QVERIFY(!consoleText(window).contains("Connected to"));
}

void TestWorkspace::windowRemembersSettings()
{
    QSize size;
    {
        MainWindow window;
        window.useSettings(folder());
        window.show();
        // Nothing is saved yet, so everything is as usual.
        QCOMPARE(window.findChild<QComboBox *>("speed")->currentText(), "2 MHz");
        QCOMPARE(window.findChild<QComboBox *>("rate")->currentText(), "20 Hz");
        QVERIFY(!window.findChild<ConsoleDock *>()->isFolded());
        window.resize(770, 700); // the screen of the test has 800 x 800
        window.findChild<QComboBox *>("speed")->setCurrentIndex(1);
        window.findChild<QComboBox *>("rate")->setCurrentIndex(8);
        window.findChild<ConsoleDock *>()->setFolded(true);
        window.findChild<PlotPanel *>("plotPanel")->setOwnWindow(true);
        // Without closing, as after a crash.
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(folder() + "/settings.json"), 6000);
        size = window.size();
    }
    MainWindow window;
    window.useSettings(folder());
    window.show();
    QCOMPARE(window.size(), size);
    QCOMPARE(window.findChild<QComboBox *>("speed")->currentIndex(), 1);
    QCOMPARE(window.findChild<QComboBox *>("rate")->currentText(), "Fastest");
    QVERIFY(window.findChild<PlotPanel *>("plotPanel")->isWindow());
    QVERIFY(!window.findChild<PlotPanel *>("plotPanel")->isVisible());
    auto *console = window.findChild<ConsoleDock *>();
    QVERIFY(console->isFolded());
    console->setFolded(false);
    QTRY_VERIFY(console->height() > 60);
    QVERIFY(console->height() < 400);
}

void TestWorkspace::windowReportsProblems()
{
    {
        SettingsStore store(folder());
        QVERIFY(store.save("settings", {{"program", "/no/such/file.elf"}, {"rate", "x"},
                                        {"speed", 12345}, {"geometry", 3}, {"layout", "%%"}}));
    }
    {
        MainWindow window;
        window.useSettings(folder());
        window.show();
        window.openLastElf();
        QVERIFY(consoleText(window).contains("not there any more"));
        QCOMPARE(window.findChild<QComboBox *>("speed")->currentText(), "2 MHz");
        QCOMPARE(window.findChild<QComboBox *>("rate")->currentText(), "20 Hz");
    }
    QFile file(folder() + "/settings.json");
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("broken");
    file.close();
    MainWindow window;
    window.useSettings(folder());
    window.show();
    QVERIFY(consoleText(window).contains("cannot be read"));
}

QTEST_MAIN(TestWorkspace)
#include "test_workspace.moc"
