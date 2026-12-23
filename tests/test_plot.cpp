#include "core/ElfSymbolParser.h"
#include "ui/MainWindow.h"
#include "ui/PlotPanel.h"
#include "ui/PlotView.h"
#include "ui/Theme.h"
#include "ui/WatchTreeModel.h"
#include "ui/WatchView.h"

#include <QAction>
#include <QComboBox>
#include <QSignalSpy>
#include <QWheelEvent>
#include <QtTest>

#include <cmath>

// Recording and drawing the values of plotted variables.
class TestPlot : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void dataFindsRangesAndValues();
    void dataKeepsGaps();
    void dataForgetsRemovedSeries();
    void dataHasALimit();
    void exportsCsv();

    void viewDrawsEveryLine();
    void viewShowsSpikesWithManySamples();
    void viewSurvivesUnusualValues();
    void viewZoomsAndMoves();

    void modelPlotsRowsThatAreNotVisible();
    void modelKeepsPlotsAfterRebuild();
    void modelStopsPlottingRemovedRows();

    void windowPlotsLiveValues();

private:
    static std::vector<PlotSeries> twoSeries()
    {
        return {{1, "a", Qt::red}, {2, "b", Qt::green}};
    }
    // Counts also the blended pixels at the edge of a smooth line.
    static int countPixels(const QImage &image, const QColor &color)
    {
        const auto isSimilar = [&](const QColor &pixel) {
            return color == Qt::red ? pixel.red() > 2 * pixel.green()
                                    : pixel.green() > 2 * pixel.red();
        };
        int count = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                count += isSimilar(image.pixelColor(x, y));
            }
        }
        return count;
    }

    std::shared_ptr<const ElfSymbols> m_symbols;
};

void TestPlot::initTestCase()
{
    m_symbols = ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample.elf").symbols;
    QVERIFY(m_symbols);
}

void TestPlot::dataFindsRangesAndValues()
{
    PlotData data;
    data.setSeries(twoSeries());
    QVERIFY(!data.lastTime());
    for (int i = 0; i < 10; ++i) {
        data.append(100 + i, {{1, double(i)}, {2, double(-i)}});
    }
    QCOMPARE(data.origin(), 100.0);
    QCOMPARE(*data.lastTime(), 109.0);

    // One more point on each side, for the lines to the border.
    const auto points = data.pointsBetween(1, 102.5, 104.5);
    QCOMPARE(points.size(), 4u);
    QCOMPARE(points.front().time, 102.0);
    QCOMPARE(points.back().time, 105.0);
    QCOMPARE(data.pointsBetween(1, 200, 300).size(), 1u);

    const auto range = data.valueRange(2, 102, 104);
    QVERIFY(range);
    QCOMPARE(range->low, -5.0);
    QCOMPARE(range->high, -1.0);
    QCOMPARE(*data.valueAt(1, 103.7), 3.0);
    QVERIFY(!data.valueAt(1, 99));
    QVERIFY(!data.valueRange(7, 0, 1000));
}

void TestPlot::dataKeepsGaps()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    data.append(1, {{1, 5}});
    data.breakLines();
    data.breakLines(); // one gap is enough
    QCOMPARE(data.points(1).size(), 2u);
    data.append(9, {{1, 6}});
    QVERIFY(!data.valueAt(1, 5));
    QCOMPARE(*data.valueAt(1, 9), 6.0);
    data.append(10, {{1}}); // could not be read
    QVERIFY(!data.valueAt(1, 10));
}

void TestPlot::dataForgetsRemovedSeries()
{
    PlotData data;
    data.setSeries(twoSeries());
    data.append(1, {{1, 5}, {2, 6}});
    data.setSeries({{2, "b", Qt::green}});
    QCOMPARE(data.points(1).size(), 0u);
    QCOMPARE(data.points(2).size(), 1u);
}

void TestPlot::dataHasALimit()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    for (int i = 0; i < 500'000; ++i) {
        data.append(i, {{1, double(i)}});
    }
    QVERIFY(data.points(1).size() <= 200'000);
    QCOMPARE(data.points(1).back().value, 499'999.0);
    QCOMPARE(data.origin(), 0.0); // times on the axis must not jump
}

void TestPlot::exportsCsv()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}, {2, "std::pair<int, \"b\">", Qt::green}});
    data.append(10, {{1, 1.5}, {2, 2}});
    data.append(10.25, {{1, 0.1}});
    data.breakLines();
    data.append(11, {{2, 1.0 / 3}});
    QCOMPARE(data.toCsv(), "time_s,\"a\",\"std::pair<int, \"\"b\"\">\"\n"
                           "0.000000,1.5,2\n"
                           "0.250000,0.10000000000000001,\n"
                           "1.000000,,0.33333333333333331\n");
}

void TestPlot::viewDrawsEveryLine()
{
    PlotData data;
    data.setSeries(twoSeries());
    for (int i = 0; i <= 100; ++i) {
        data.append(i * 0.1, {{1, 3}, {2, 1000}});
    }
    PlotView view(data);
    view.resize(600, 400);
    for (const bool separate : {true, false}) {
        view.setSeparate(separate);
        const QImage image = view.grab().toImage();
        // Horizontal lines over the whole width, besides the legend.
        QVERIFY(countPixels(image, Qt::red) > 400);
        QVERIFY(countPixels(image, Qt::green) > 400);
    }
}

void TestPlot::viewShowsSpikesWithManySamples()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    for (int i = 0; i < 100'000; ++i) {
        data.append(i * 0.0001, {{1, i == 50'000 ? 100.0 : 0.0}});
    }
    PlotView view(data);
    view.resize(600, 300);
    const QImage image = view.grab().toImage();
    // The single high sample is a vertical line in the middle.
    int reddish = 0;
    const int middle = 76 + (600 - 76 - 14) / 2;
    for (int y = 40; y < 200; ++y) {
        for (int x = middle - 4; x <= middle + 4; ++x) {
            if (image.pixelColor(x, y).red() > 120) {
                ++reddish;
                break;
            }
        }
    }
    QVERIFY(reddish > 120);
}

void TestPlot::viewSurvivesUnusualValues()
{
    PlotData data;
    PlotView view(data);
    view.resize(500, 200);
    view.grab(); // nothing plotted
    data.setSeries({{1, "a", Qt::red}});
    view.grab(); // no samples

    double time = 0;
    for (const double value : {0.0, -0.0, 1e300, -1e300, 1e-300, 1.8e19,
                               double(INFINITY), double(NAN)}) {
        data.clear();
        data.append(time += 1, {{1, value}});
        view.grab();
        data.append(time += 1, {{1, value * (1 + 1e-15)}});
        view.grab();
    }
    // The difference of these two is not a finite number.
    constexpr double Largest = std::numeric_limits<double>::max();
    data.append(time += 1, {{1, Largest}});
    data.append(time += 1, {{1, -Largest}});
    view.grab();
}

void TestPlot::viewZoomsAndMoves()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    for (int i = 0; i <= 1000; ++i) {
        data.append(i * 0.1, {{1, double(i)}});
    }
    PlotView view(data);
    view.resize(600, 200);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QSignalSpy following(&view, &PlotView::followingChanged);
    const auto wheel = [&](int x, int delta) {
        const QPointF position(x, 100);
        QWheelEvent event(position, view.mapToGlobal(position), {}, {0, delta}, Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&view, &event);
    };

    wheel(300, 120);
    QCOMPARE(view.span(), 8.0);
    QVERIFY(view.isFollowing());
    QCOMPARE(view.endTime(), 100.0);

    // Dragging to the right shows earlier samples, and new ones do not move it.
    QTest::mousePress(&view, Qt::LeftButton, {}, {200, 100});
    QTest::mouseMove(&view, {400, 100});
    QTest::mouseRelease(&view, Qt::LeftButton, {}, {400, 100});
    QTRY_COMPARE(following.size(), 1);
    QVERIFY(!view.isFollowing());
    const double end = view.endTime();
    QVERIFY(end > 95 && end < 98);
    data.append(101, {{1, 0}});
    QCOMPARE(view.endTime(), end);

    QTest::mouseDClick(&view, Qt::LeftButton, {}, {300, 100});
    QVERIFY(view.isFollowing());
    QCOMPARE(view.endTime(), 101.0);

    for (int i = 0; i < 200; ++i) {
        wheel(300, 120);
    }
    QCOMPARE(view.span(), 0.05);
}

void TestPlot::modelPlotsRowsThatAreNotVisible()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    QSignalSpy changes(&model, &WatchTreeModel::plotsChanged);
    const QModelIndex sensor = model.addVariable(*m_symbols->findVariable("g_sensor"));
    const QModelIndex x = model.index(0, WatchTreeModel::PlotColumn, model.index(1, 0, sensor));
    QVERIFY(model.setData(x, Qt::Checked, Qt::CheckStateRole));
    const QModelIndex sample = model.index(2, WatchTreeModel::PlotColumn, model.index(2, 0, sensor));
    QVERIFY(model.setData(sample, Qt::Checked, Qt::CheckStateRole));
    QCOMPARE(changes.size(), 2);

    const auto series = model.plottedSeries();
    QCOMPARE(series.size(), 2u);
    QCOMPARE(series[0].name, "g_sensor.position.x");
    QCOMPARE(series[1].name, "g_sensor.samples[2]");
    QVERIFY(series[0].color != series[1].color);

    // A struct and a pointer cannot be plotted.
    QVERIFY(!(model.flags(sensor.siblingAtColumn(WatchTreeModel::PlotColumn))
              & Qt::ItemIsUserCheckable));
    const QModelIndex pointer = model.addVariable(*m_symbols->findVariable("g_sensor_ptr"));
    QVERIFY(!model.isPlottable(pointer));

    QCOMPARE(model.setVisibleRows({}),
             (std::vector<MemoryRange>{{0x2000001C, 4}, {0x20000028, 2}}));
    const auto samples = model.plotSamples(
        {{.address = 0x2000001C,
          .bytes = {0, 0, 0xC0, 0x3F, 0, 0, 0, 0, 0, 0, 0, 0, 0xFE, 0xFF, 0, 0}}});
    QCOMPARE(samples.size(), 2u);
    QCOMPARE(samples[0].value, 1.5);
    QCOMPARE(samples[1].value, -2.0);

    const auto failed = model.plotSamples(
        {{.address = 0x2000001C, .status = ProbeStatus::BusFault}});
    QCOMPARE(failed.size(), 2u);
    QVERIFY(std::isnan(failed[0].value));
}

void TestPlot::modelKeepsPlotsAfterRebuild()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex row = model.addVariable(*m_symbols->findVariable("g_u8"));
    model.setPlotted(row, true);
    const int id = model.plottedSeries().at(0).id;
    model.setSymbols(m_symbols);
    QCOMPARE(model.plottedSeries().size(), 1u);
    QCOMPARE(model.plottedSeries()[0].id, id);

    model.clear();
    QCOMPARE(model.plottedSeries().size(), 0u);
}

void TestPlot::modelStopsPlottingRemovedRows()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex first = model.addVariable(*m_symbols->findVariable("g_u8"));
    model.setPlotted(first, true);
    model.setPlotted(model.addVariable(*m_symbols->findVariable("g_i32")), true);
    model.removeVariables({model.index(0, 0)});
    QCOMPARE(model.plottedSeries().size(), 1u);
    QCOMPARE(model.plottedSeries()[0].name, "g_i32");
}

void TestPlot::windowPlotsLiveValues()
{
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *symbols = window.findChild<QTreeView *>("symbols");
    auto *watch = window.findChild<WatchView *>("watch");
    auto *panel = window.findChild<PlotPanel *>("plotPanel");
    auto *plot = window.findChild<PlotView *>("plot");
    auto *probes = window.findChild<QComboBox *>("probe");
    const auto trigger = [&](const char *text) {
        for (QAction *action : window.findChildren<QAction *>()) {
            if (action->text() == QLatin1String(text)) {
                action->trigger();
                return;
            }
        }
        QFAIL(text);
    };
    QVERIFY(!panel->isVisible());

    window.openElf(COLDHEX_FIXTURE_DIR "/sample.elf");
    QTRY_COMPARE(symbols->model()->rowCount(), 10);
    symbols->selectAll();
    trigger("Add");
    QTest::qWait(300); // the search for probes runs in the background
    probes->setCurrentIndex(probes->count() - 1);
    trigger("Connect");

    watch->selectAll();
    trigger("Plot");
    QTRY_VERIFY(panel->isVisible());
    QTRY_VERIFY(plot->endTime() > 0);
    const double before = plot->endTime();
    QTRY_VERIFY(plot->endTime() > before + 0.2);

    trigger("Plot"); // the same rows again: off
    QTRY_VERIFY(!panel->isVisible());
}

QTEST_MAIN(TestPlot)
#include "test_plot.moc"
