#include "core/ElfSymbolParser.h"
#include "ui/MainWindow.h"
#include "ui/MeasureModel.h"
#include "ui/PlotPanel.h"
#include "ui/PlotView.h"
#include "ui/Theme.h"
#include "ui/WatchTreeModel.h"
#include "ui/WatchView.h"

#include <QAction>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTableView>
#include <QToolButton>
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
    void dataMeasuresBetweenTimes();
    void dataMeasuresTiming_data();
    void dataMeasuresTiming();
    void dataMeasuresNoTimingOfNoise();
    void dataMeasuresTimingWithGaps();

    void viewDrawsEveryLine();
    void viewShowsSpikesWithManySamples();
    void viewSurvivesUnusualValues();
    void viewZoomsAndMoves();
    void viewChangesValueRange();
    void viewKeepsRangePerGraph();
    void viewDrawsFixedRange();
    void viewAsksForRange();
    void viewSharesGraphs();
    void panelKeepsTimeAxisVisible();
    void viewShowsEqualLines_data();
    void viewShowsEqualLines();
    void viewDrawsNoisyLinesFast();
    void viewHighlightsNamedLine();
    void viewKeepsMeasuringLines();
    void viewDragsMeasuringLines();
    void viewMeasuresLevels();
    void viewAddsLevelsForNewGraphs();
    void viewKeepsLatestSamplesVisible();
    void viewShowsOneGraph();
    void modelShowsMeasuredValues();
    void modelCalculatesResult();
    void panelMeasures();
    void panelKeepsMeasureColumns();

    void modelPlotsRowsThatAreNotVisible();
    void modelKeepsPlotsAfterRebuild();
    void modelStopsPlottingRemovedRows();
    void modelKeepsPlotStyle();
    void watchViewChangesPlotStyle();

    void windowPlotsLiveValues();
    void windowShowsPlotInOwnWindow();

private:
    static std::vector<PlotSeries> twoSeries()
    {
        return {{1, "a", Qt::red}, {2, "b", Qt::green}};
    }
    // Does not depend on the real mouse cursor.
    static void moveMouse(QWidget &widget, QPointF position, Qt::MouseButtons buttons = {})
    {
        QMouseEvent event(QEvent::MouseMove, position, widget.mapToGlobal(position), Qt::NoButton,
                          buttons, Qt::NoModifier);
        QApplication::sendEvent(&widget, &event);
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
    for (int i = 0; i < 1'000'000; ++i) {
        data.append(i, {{1, double(i)}});
    }
    QVERIFY(data.points(1).size() <= 600'000);
    QCOMPARE(data.points(1).back().value, 999'999.0);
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

void TestPlot::dataMeasuresBetweenTimes()
{
    PlotData data;
    data.setSeries(twoSeries());
    for (int i = 0; i < 10; ++i) {
        data.append(100 + i, {{1, double(i)}, {2, i == 5 ? NAN : 7.0}});
    }
    // The sample at 102 is still valid at 102.5.
    const auto result = data.statistics(1, 102.5, 105);
    QVERIFY(result);
    QCOMPARE(result->low, 2.0);
    QCOMPARE(result->high, 5.0);
    QCOMPARE(result->average, 3.5);
    QCOMPARE(result->rms, std::sqrt((4 + 9 + 16 + 25) / 4.0));
    QCOMPARE(data.statistics(1, 102.2, 102.4)->average, 2.0);
    QVERIFY(!data.statistics(1, 50, 60));
    QCOMPARE(data.statistics(2, 104, 106)->average, 7.0);
    QVERIFY(!data.statistics(2, 105, 105.5)); // could not be read
    QVERIFY(!data.statistics(7, 0, 1000));
    QCOMPARE(*data.sampleInterval(102.2, 102.4), 1.0);

    // A pause is not a time between two samples.
    data.breakLines();
    data.append(500, {{1, 1}});
    data.append(501, {{1, 2}});
    QCOMPARE(*data.sampleInterval(100, 501), 1.0);

    constexpr double Largest = std::numeric_limits<double>::max();
    data.append(502, {{1, Largest}});
    data.append(503, {{1, Largest}});
    QVERIFY(std::isfinite(data.statistics(1, 502, 503)->average));

    QCOMPARE(PlotData::valueText(4294967295.0), "4294967295");
    QCOMPARE(PlotData::valueText(0.1f), "0.1");
    QCOMPARE(PlotData::uncertainText(37.2529, 0.1), "37.3");
    QCOMPARE(PlotData::uncertainText(20.48, 0.79), "20.5");
    QCOMPARE(PlotData::uncertainText(300, 100), "300");
    QCOMPARE(PlotData::uncertainText(1, 0), "1.000000000");
}

void TestPlot::dataMeasuresTiming_data()
{
    // A signal of the phase from 0 to 1.
    using Signal = double (*)(double);
    QTest::addColumn<Signal>("signal");
    QTest::addColumn<double>("frequency");
    QTest::addColumn<double>("rate"); // of the samples
    QTest::addColumn<double>("seconds");
    QTest::addColumn<double>("duty"); // zero: no result expected
    const Signal sine = [](double phase) { return std::sin(2 * M_PI * phase); };
    const Signal offset = [](double phase) { return 1000 + 3 * std::sin(2 * M_PI * phase); };
    const Signal pulse = [](double phase) { return phase < 0.1 ? 1.0 : 0.0; };
    const Signal inverted = [](double phase) { return phase < 0.1 ? 0.0 : 1.0; };
    const Signal sawtooth = [](double phase) { return phase * 360; };
    // Small steps back at the middle are not a new period.
    const Signal rough = [](double phase) {
        return std::sin(2 * M_PI * phase) + 0.15 * std::sin(2 * M_PI * 15 * phase);
    };
    const Signal constant = [](double) { return 5.0; };
    QTest::newRow("sine") << sine << 50.0 << 1230.0 << 1.0 << 0.5;
    QTest::newRow("few samples") << sine << 50.0 << 230.0 << 2.0 << 0.5;
    QTest::newRow("slow") << sine << 0.5 << 1000.0 << 10.0 << 0.5;
    QTest::newRow("offset") << offset << 7.0 << 1000.0 << 3.0 << 0.5;
    QTest::newRow("pulse") << pulse << 20.0 << 1230.0 << 2.0 << 0.1;
    QTest::newRow("inverted") << inverted << 20.0 << 1230.0 << 2.0 << 0.9;
    QTest::newRow("sawtooth") << sawtooth << 3.0 << 1000.0 << 4.0 << 0.5;
    QTest::newRow("rough") << rough << 2.0 << 1000.0 << 4.0 << 0.5;
    QTest::newRow("constant") << constant << 2.0 << 1000.0 << 4.0 << 0.0;
    QTest::newRow("too fast") << sine << 400.0 << 1000.0 << 1.0 << 0.0;
    QTest::newRow("less than a period") << sine << 0.5 << 1000.0 << 1.8 << 0.0;
}

void TestPlot::dataMeasuresTiming()
{
    using Signal = double (*)(double);
    QFETCH(const Signal, signal);
    QFETCH(const double, frequency);
    QFETCH(const double, rate);
    QFETCH(const double, seconds);
    QFETCH(const double, duty);
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    for (int i = 0; i <= seconds * rate; ++i) {
        const double time = i / rate;
        const double phase = time * frequency + 0.3;
        data.append(time, {{1, signal(phase - std::floor(phase))}});
    }
    const SignalTiming timing = data.timing(1, 0, seconds);
    if (duty == 0) {
        QVERIFY(!timing.period);
        return;
    }
    QVERIFY(timing.period);
    QVERIFY(timing.pulseWidth);
    // As exact as promised.
    QVERIFY2(std::abs(timing.period->seconds - 1 / frequency) <= timing.period->uncertainty,
             qPrintable(QString::number(timing.period->seconds)));
    QVERIFY(timing.period->uncertainty < 0.05 / frequency);
    QVERIFY2(std::abs(timing.pulseWidth->seconds - duty / frequency) <= 1 / rate,
             qPrintable(QString::number(timing.pulseWidth->seconds)));
}

void TestPlot::dataMeasuresNoTimingOfNoise()
{
    int wrong = 0;
    for (quint32 seed = 0; seed < 200; ++seed) {
        QRandomGenerator random(seed);
        PlotData data;
        data.setSeries({{1, "a", Qt::red}});
        for (int i = 0; i < 1000; ++i) {
            data.append(i * 0.001, {{1, random.generateDouble()}});
        }
        const SignalTiming timing = data.timing(1, 0, 1);
        wrong += timing.period || timing.pulseWidth;
    }
    QCOMPARE(wrong, 0);
}

void TestPlot::dataMeasuresTimingWithGaps()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    const auto record = [&](double from, double to) {
        for (int i = 0; i < (to - from) * 1000; ++i) {
            const double time = from + i * 0.001;
            data.append(time, {{1, std::sin(2 * M_PI * 20 * time)}});
        }
    };
    record(0, 1.01);
    data.breakLines();
    record(7.03, 8);
    const auto period = data.timing(1, 0, 8).period;
    QVERIFY(period);
    QVERIFY(std::abs(period->seconds - 0.05) < 0.0002);

    // A single pulse has a width, but no period.
    data.clear();
    for (int i = 0; i < 1000; ++i) {
        data.append(i * 0.001, {{1, i >= 300 && i < 320 ? 1.0 : 0.0}});
    }
    const SignalTiming single = data.timing(1, 0, 1);
    QVERIFY(!single.period);
    QVERIFY(single.pulseWidth);
    QVERIFY(std::abs(single.pulseWidth->seconds - 0.02) < 0.0001);
    QVERIFY(!data.timing(7, 0, 1).period);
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

void TestPlot::viewChangesValueRange()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    for (int i = 0; i <= 100; ++i) {
        data.append(i * 0.1, {{1, double(i)}});
    }
    PlotView view(data);
    view.resize(600, 251); // the graph is from y = 22 to y = 222
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const auto wheel = [&](int y, int delta) {
        const QPointF position(300, y);
        QWheelEvent event(position, view.mapToGlobal(position), {}, {0, delta}, Qt::NoButton,
                          Qt::ControlModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&view, &event);
    };
    const auto drag = [&](int x, int from, int to, Qt::KeyboardModifiers modifiers) {
        QTest::mousePress(&view, Qt::LeftButton, modifiers, {x, from});
        moveMouse(view, QPointF(x, to), Qt::LeftButton);
        QTest::mouseRelease(&view, Qt::LeftButton, modifiers, {x, to});
    };
    const auto size = [&] { return view.fixedRange(1)->high - view.fixedRange(1)->low; };
    QVERIFY(!view.fixedRange(1));

    // The automatic range is -6 to 106. The time stays.
    wheel(222, 120);
    QVERIFY(view.fixedRange(1));
    QCOMPARE(view.fixedRange(1)->low, -6.0);
    QCOMPARE(size(), 112 / 1.25);
    QCOMPARE(view.span(), 10.0);
    QVERIFY(view.isFollowing());

    // Dragging moves the curve with the mouse.
    view.setFixedRange(1, ValueRange{0, 100});
    drag(300, 100, 150, Qt::ControlModifier);
    QVERIFY(view.fixedRange(1)->low > 24);
    QVERIFY(view.fixedRange(1)->low < 26);
    QVERIFY(std::abs(size() - 100) < 1e-9);
    QVERIFY(view.isFollowing());

    // Stretching the axis keeps the middle.
    view.setFixedRange(1, ValueRange{0, 100});
    drag(30, 150, 100, {});
    QVERIFY(size() < 99);
    QVERIFY(std::abs(view.fixedRange(1)->low + view.fixedRange(1)->high - 100) < 1e-9);

    // A double click in the graph does not touch the range, on the axis it does.
    QTest::mouseDClick(&view, Qt::LeftButton, {}, {300, 100});
    QVERIFY(view.fixedRange(1));
    QTest::mouseDClick(&view, Qt::LeftButton, {}, {30, 100});
    QVERIFY(!view.fixedRange(1));

    // The limits of the numbers are never passed.
    for (const int delta : {120, -120}) {
        for (int i = 0; i < 4000; ++i) {
            wheel(100, delta);
        }
        QVERIFY(std::isfinite(size()));
        QVERIFY(size() > 0);
        view.grab();
    }
    const ValueRange last = *view.fixedRange(1);
    view.setFixedRange(1, ValueRange{5, 5});
    view.setFixedRange(1, ValueRange{5, 4});
    view.setFixedRange(1, ValueRange{0, double(NAN)});
    QCOMPARE(view.fixedRange(1)->high, last.high);
}

void TestPlot::viewKeepsRangePerGraph()
{
    PlotData data;
    data.setSeries(twoSeries());
    data.append(0, {{1, 3}, {2, 1000}});
    PlotView view(data);
    view.resize(600, 400);
    view.setFixedRange(2, ValueRange{0, 10});
    QVERIFY(!view.fixedRange(1));
    QVERIFY(!view.fixedRange(PlotView::CommonScale));

    // The graph with all variables has its own range.
    view.setSeparate(false);
    view.setFixedRange(PlotView::CommonScale, ValueRange{0, 5});
    view.setSeparate(true);
    QCOMPARE(view.fixedRange(2)->high, 10.0);
    QCOMPARE(view.fixedRange(PlotView::CommonScale)->high, 5.0);

    // Forgotten together with the variable.
    data.setSeries({{1, "a", Qt::red}});
    view.refresh();
    QVERIFY(!view.fixedRange(2));
    QVERIFY(view.fixedRange(PlotView::CommonScale));
}

void TestPlot::viewDrawsFixedRange()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    for (int i = 0; i <= 100; ++i) {
        data.append(i * 0.1, {{1, i == 50 ? 1e300 : 3.0}});
    }
    PlotView view(data);
    view.resize(600, 300);
    view.setFixedRange(1, ValueRange{0, 10});
    QVERIFY(countPixels(view.grab().toImage(), Qt::red) > 400);
    // Outside: only the legend and the spike are left.
    view.setFixedRange(1, ValueRange{5, 10});
    const QImage image = view.grab().toImage().copy(76, 30, 200, 200);
    QCOMPARE(countPixels(image, Qt::red), 0);
}

void TestPlot::viewAsksForRange()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    data.append(0, {{1, 3}});
    PlotView view(data);
    view.resize(600, 300);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const auto choose = [&](int index) {
        QContextMenuEvent event(QContextMenuEvent::Mouse, {300, 100},
                                view.mapToGlobal(QPoint(300, 100)));
        QApplication::sendEvent(&view, &event);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        QCOMPARE(menu->actions().at(1)->isEnabled(), view.fixedRange(1).has_value());
        menu->actions().at(index)->trigger();
        menu->close();
    };
    choose(0);
    auto *dialog = view.findChild<QDialog *>("rangeDialog");
    QVERIFY(dialog);
    auto *low = dialog->findChild<QLineEdit *>("low");
    auto *high = dialog->findChild<QLineEdit *>("high");
    auto *ok = dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
    QVERIFY(ok->isEnabled());
    low->setText("20");
    high->setText("abc");
    QVERIFY(!ok->isEnabled());
    high->setText("10");
    QVERIFY(!ok->isEnabled());
    low->setText("-2.5");
    QVERIFY(ok->isEnabled());
    ok->click();
    QVERIFY(view.fixedRange(1));
    QCOMPARE(view.fixedRange(1)->low, -2.5);
    QCOMPARE(view.fixedRange(1)->high, 10.0);

    choose(1);
    QVERIFY(!view.fixedRange(1));
}

void TestPlot::viewSharesGraphs()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}, {2, "b", Qt::green}, {3, "c", Qt::blue}});
    for (int i = 0; i <= 100; ++i) {
        data.append(i * 0.1, {{1, 3}, {2, 1000}, {3, 5}});
    }
    PlotView view(data);
    view.resize(600, 400);
    view.refresh();
    QCOMPARE(view.minimumHeight(), 3 * (22 + 60 + 6) + 22);
    view.setFixedRange(2, ValueRange{0, 2000});
    view.joinGraphs(1, 2);
    QCOMPARE(view.minimumHeight(), 2 * (22 + 60 + 6) + 22);
    // One graph now, so one range; the target keeps its own.
    QCOMPARE(view.fixedRange(1)->high, 2000.0);
    QVERIFY(!view.fixedRange(3));
    const QImage image = view.grab().toImage();
    QVERIFY(countPixels(image, Qt::red) > 400);
    QVERIFY(countPixels(image, Qt::green) > 400);

    view.joinGraphs(1, 1);
    view.joinGraphs(1, 2);
    view.joinGraphs(1, 99);
    view.splitGraph(3); // alone already
    QCOMPARE(view.minimumHeight(), 2 * (22 + 60 + 6) + 22);

    // A removed variable leaves the others together.
    data.setSeries({{2, "b", Qt::green}, {3, "c", Qt::blue}});
    view.refresh();
    QCOMPARE(view.fixedRange(2)->high, 2000.0);
    view.joinGraphs(3, 2);
    QCOMPARE(view.minimumHeight(), 22 + 60 + 6 + 22);

    view.splitGraph(2);
    QCOMPARE(view.minimumHeight(), 2 * (22 + 60 + 6) + 22);
    QVERIFY(!view.fixedRange(2));
    QCOMPARE(view.fixedRange(3)->high, 2000.0);
    data.setSeries({});
    view.refresh();
    view.grab();
}

void TestPlot::panelKeepsTimeAxisVisible()
{
    PlotPanel panel;
    std::vector<PlotSeries> series;
    std::vector<PlotSample> samples;
    for (int i = 0; i < 12; ++i) {
        series.push_back({i, "v", Qt::red});
        samples.push_back({i, 1});
    }
    panel.setSeries(series);
    panel.addSamples(0, samples);
    panel.addSamples(20, samples);
    panel.resize(800, 400);
    panel.show();
    QVERIFY(QTest::qWaitForWindowExposed(&panel));
    auto *scroll = panel.findChild<QScrollArea *>();
    QVERIFY(scroll->verticalScrollBar()->maximum() > 100);

    // The same picture of the time axis at each position and size.
    const auto axis = [&] {
        const QImage image = scroll->viewport()->grab().toImage();
        return image.copy(0, image.height() - 20, image.width(), 20);
    };
    const QImage top = axis();
    int textPixels = 0;
    for (int x = 0; x < top.width(); ++x) {
        for (int y = 0; y < top.height(); ++y) {
            textPixels += top.pixelColor(x, y).lightness() > 100;
        }
    }
    QVERIFY(textPixels > 20);
    for (const int value : {37, 150, scroll->verticalScrollBar()->maximum()}) {
        scroll->verticalScrollBar()->setValue(value);
        QCOMPARE(axis(), top);
    }
    panel.resize(800, 520);
    QCOMPARE(axis(), top);
}

void TestPlot::viewShowsEqualLines_data()
{
    using Line = PlotStyle::Line;
    using Marker = PlotStyle::Marker;
    QTest::addColumn<PlotStyle>("red");
    QTest::addColumn<PlotStyle>("green");
    // Whatever comes first in the list, both have to be visible.
    QTest::newRow("dashed first") << PlotStyle{Qt::red, Line::Dashed} << PlotStyle{Qt::green};
    QTest::newRow("dashed last") << PlotStyle{Qt::red} << PlotStyle{Qt::green, Line::Dashed};
    QTest::newRow("dotted on dashed")
        << PlotStyle{Qt::red, Line::Dotted} << PlotStyle{Qt::green, Line::Dashed};
    QTest::newRow("markers") << PlotStyle{Qt::red, Line::Solid, Marker::Triangle}
                             << PlotStyle{Qt::green, Line::Solid, Marker::Circle};
    QTest::newRow("marker on one")
        << PlotStyle{Qt::red, Line::Solid, Marker::Square} << PlotStyle{Qt::green};
}

void TestPlot::viewShowsEqualLines()
{
    QFETCH(PlotStyle, red);
    QFETCH(PlotStyle, green);
    PlotData data;
    data.setSeries({{1, "a", red}, {2, "b", green}});
    for (int i = 0; i <= 100; ++i) {
        data.append(i * 0.1, {{1, std::sin(i * 0.1)}, {2, std::sin(i * 0.1)}});
    }
    PlotView view(data);
    view.resize(700, 300);
    view.setSeparate(false);
    const QImage graph = view.grab().toImage().copy(76, 24, 600, 240); // without the legend
    QVERIFY(countPixels(graph, Qt::red) > 100);
    QVERIFY(countPixels(graph, Qt::green) > 100);
}

void TestPlot::viewDrawsNoisyLinesFast()
{
    PlotData data;
    PlotSeries series{1, "a", {Qt::red, PlotStyle::Line::Solid, PlotStyle::Marker::Circle}};
    data.setSeries({series});
    for (int i = 0; i < 100'000; ++i) {
        data.append(i * 0.0001, {{1, i % 2 ? 1.0 : -1.0}});
    }
    PlotView view(data);
    view.resize(1800, 900);
    view.grab();
    for (const auto line : {PlotStyle::Line::Solid, PlotStyle::Line::Dashed,
                            PlotStyle::Line::Dotted}) {
        series.style.line = line;
        data.setSeries({series});
        QElapsedTimer timer;
        timer.start();
        view.grab();
        QVERIFY(timer.elapsed() < 500); // far more than needed, for slow computers
    }
}

void TestPlot::viewHighlightsNamedLine()
{
    PlotData data;
    data.setSeries(twoSeries());
    for (int i = 0; i <= 100; ++i) {
        data.append(i * 0.1, {{1, 1}, {2, 2}});
    }
    PlotView view(data);
    view.resize(600, 300);
    view.setSeparate(false);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const auto graph = [&] { return view.grab().toImage().copy(76, 24, 500, 240); };
    const int normal = countPixels(graph(), Qt::red);

    moveMouse(view, {82, 11});
    QCOMPARE(view.highlighted(), std::optional(1));
    QVERIFY(countPixels(graph(), Qt::red) > normal);
    moveMouse(view, {300, 150});
    QVERIFY(!view.highlighted());
}

void TestPlot::viewKeepsMeasuringLines()
{
    PlotData data;
    data.setSeries(twoSeries());
    for (int i = 0; i <= 1000; ++i) {
        data.append(i * 0.1, {{1, double(i)}, {2, 5}});
    }
    PlotView view(data);
    view.resize(600, 300);
    view.setMeasuring(true);
    QCOMPARE(view.lineTimes()[0], 92.5);
    QCOMPARE(view.lineTimes()[1], 97.5);

    // Live: they stay on the screen while the samples move.
    data.append(101, {{1, 0}, {2, 5}});
    QCOMPARE(view.lineTimes()[0], 93.5);
    QCOMPARE(view.lineTimes()[1], 98.5);

    // Stopped: they stay at their time, also when zooming.
    view.setFollowing(false);
    data.append(102, {{1, 0}, {2, 5}});
    view.setSpan(1);
    QCOMPARE(view.lineTimes()[0], 93.5);
    QCOMPARE(view.lineTimes()[1], 98.5);
    view.grab(); // both are outside

    // Live again: the same places as before.
    view.setSpan(10);
    view.setFollowing(true);
    QCOMPARE(view.lineTimes()[0], 94.5);
    QCOMPARE(view.lineTimes()[1], 99.5);

    view.setMeasuring(false);
    const QImage without = view.grab().toImage();
    view.setMeasuring(true);
    QVERIFY(view.grab().toImage() != without);
}

void TestPlot::viewDragsMeasuringLines()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    for (int i = 0; i <= 1000; ++i) {
        data.append(i * 0.1, {{1, double(i)}});
    }
    PlotView view(data);
    view.resize(590, 200); // 50 pixels per second, from x = 76 to x = 575
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setMeasuring(true);
    const auto drag = [&](QPoint from, QPoint to) {
        QTest::mousePress(&view, Qt::LeftButton, {}, from);
        moveMouse(view, to, Qt::LeftButton);
        QTest::mouseRelease(&view, Qt::LeftButton, {}, to);
    };
    const auto xOf = [](double time) { return qRound(575 - (100 - time) * 49.9); };

    // Grabbed beside the line: it moves as far as the mouse.
    const int a = xOf(92.5);
    drag({a + 3, 100}, {a + 103, 100});
    QVERIFY(std::abs(view.lineTimes()[0] - 94.5) < 0.01);
    QCOMPARE(view.lineTimes()[1], 97.5);
    QVERIFY(view.isFollowing());
    // Not past the border.
    drag({xOf(97.5), 100}, {2000, 100});
    QCOMPARE(view.lineTimes()[1], 100.0);

    // Beside the lines, the view moves; now it is stopped.
    drag({200, 100}, {210, 100});
    QVERIFY(!view.isFollowing());

    // Outside of the visible time, the letters at the left border bring the
    // lines back, one after the other.
    view.setFollowing(true);
    view.setLineTime(0, 20);
    view.setLineTime(1, 30);
    drag({76 + 9, 190}, {300, 190});
    drag({76 + 9, 190}, {400, 190});
    QVERIFY(std::abs(view.lineTimes()[0] - (100 - 275 / 49.9)) < 0.01);
    QVERIFY(std::abs(view.lineTimes()[1] - (100 - 175 / 49.9)) < 0.01);

    // The label is wider with a time. Taken at its far end, the line does not jump.
    view.setTimeTexts({{"94.5000 s", "96.5000 s"}, "2 s"});
    view.setLineTime(0, 95);
    drag({xOf(95) - 50, 190}, {xOf(95) - 40, 190});
    QVERIFY(std::abs(view.lineTimes()[0] - 95 - 10 / 49.9) < 0.01);
    view.setTimeTexts({});

    // At the same time, each one can still be taken by its letter.
    view.setLineTime(0, 95);
    view.setLineTime(1, 95);
    drag({xOf(95) + 9, 190}, {xOf(95) + 59, 190});
    QCOMPARE(view.lineTimes()[0], 95.0);
    QVERIFY(view.lineTimes()[1] > 95.9);
}

void TestPlot::viewMeasuresLevels()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}, {2, "b", Qt::green}, {3, "c", Qt::green}});
    for (int i = 0; i <= 100; ++i) {
        data.append(i * 0.1, {{1, double(i % 11)}, {2, 500.0 + i}, {3, 7}});
    }
    PlotView view(data);
    view.resize(600, 472); // graphs of 150 pixels
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setMeasuringLevels(true); // not without the lines A and B
    QVERIFY(!view.isMeasuringLevels());
    view.setMeasuring(true);
    view.setMeasuringLevels(true);
    // Each graph has its own, also one with a constant value.
    const auto level = [&](int id, int line) { return view.levels(id)->at(line); };
    QCOMPARE(level(1, 0), 10.0);
    QCOMPARE(level(1, 1), 0.0);
    QCOMPARE(level(2, 0), 600.0);
    QCOMPARE(level(2, 1), 500.0);
    QVERIFY(level(3, 0) > level(3, 1));

    // The first graph is from y = 22 to y = 143, the second one 150 pixels below.
    view.setFixedRange(1, ValueRange{0, 10});
    view.setFixedRange(2, ValueRange{500, 600});
    const auto drag = [&](QPoint from, QPoint to) {
        QTest::mousePress(&view, Qt::LeftButton, {}, from);
        moveMouse(view, to, Qt::LeftButton);
        QTest::mouseRelease(&view, Qt::LeftButton, {}, to);
    };
    drag({300, 22}, {300, 83});
    QVERIFY(std::abs(level(1, 0) - 5) < 0.1);
    QCOMPARE(level(1, 1), 0.0);
    QCOMPARE(level(2, 0), 600.0); // only in this graph
    QVERIFY(view.isFollowing());
    drag({300, 172}, {300, 233});
    QVERIFY(std::abs(level(2, 0) - 550) < 1);
    drag({300, 143}, {300, 400}); // not past the border into another graph
    QCOMPARE(level(1, 1), 0.0);
    QCOMPARE(level(2, 1), 500.0);

    // They keep their value; outside of the range, the letter brings one back.
    view.setLevel(1, 0, 5);
    view.setFixedRange(1, ValueRange{6, 10});
    QCOMPARE(level(1, 0), 5.0);
    view.grab();
    drag({66, 143 - 27}, {66, 60});
    QVERIFY(level(1, 0) > 8);
    // Or the value at the other end.
    drag({560, 143 - 9}, {560, 100});
    QVERIFY(level(1, 1) > 6);

    // Hidden in one graph only, and shown again as at first.
    view.setLevelsHidden(2, true);
    QVERIFY(!view.levels(2));
    QVERIFY(view.levels(1));
    view.grab();
    view.setLevelsHidden(2, false);
    QCOMPARE(level(2, 0), 600.0);

    // All in one graph has lines of its own.
    view.setSeparate(false);
    QCOMPARE(level(PlotView::CommonScale, 0), 600.0);
    view.grab();
    view.setSeparate(true);
    QVERIFY(level(1, 0) > 8);

    // Joined graphs have the lines of one, and separated ones both.
    view.joinGraphs(3, 2);
    QCOMPARE(level(3, 0), level(2, 0));
    data.setSeries({{1, "a", Qt::red}, {3, "c", Qt::green}});
    view.refresh();
    QCOMPARE(level(3, 0), 600.0);
    data.setSeries({{1, "a", Qt::red}});
    view.refresh();
    QVERIFY(!view.levels(3));
    QVERIFY(view.isMeasuringLevels());
    view.setMeasuring(false);
    QVERIFY(!view.isMeasuringLevels());
    QVERIFY(!view.levels(1));
}

void TestPlot::viewAddsLevelsForNewGraphs()
{
    PlotData data;
    PlotView view(data);
    view.resize(600, 300);
    view.setMeasuring(true);
    view.setMeasuringLevels(true); // before there is anything
    QVERIFY(view.isMeasuringLevels());
    data.setSeries({{1, "a", Qt::red}});
    data.append(0, {{1, 5}});
    view.refresh();
    QVERIFY(!view.levels(1)); // the range of a single sample means nothing
    for (int i = 1; i <= 200; ++i) {
        data.append(i * 0.01, {{1, double(i % 50)}});
        view.refresh();
    }
    QVERIFY(view.levels(1));
    QCOMPARE(view.levels(1)->at(0), 49.0);
}

void TestPlot::viewKeepsLatestSamplesVisible()
{
    // A line at the right border, where the values of Y1 and Y2 are shown.
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    for (int i = 0; i <= 1000; ++i) {
        data.append(i * 0.01, {{1, i % 100 < 50 ? 0.0 : 12345.0}});
    }
    PlotView view(data);
    view.resize(600, 300);
    const auto lastRed = [&] {
        const QImage image = view.grab().toImage().copy(0, 30, 600, 230);
        for (int x = image.width() - 1; x > 0; --x) {
            if (countPixels(image.copy(x, 0, 1, image.height()), Qt::red) > 100) {
                return x; // an edge of the signal
            }
        }
        return 0;
    };
    view.setMeasuring(true);
    const int before = lastRed();
    QVERIFY(before > 500);
    view.setMeasuringLevels(true);
    const int after = lastRed();
    QVERIFY(after > 400);
    QVERIFY(after < before); // moved away from the values, not covered
    view.setMeasuringLevels(false);
    QCOMPARE(lastRed(), before);
}

void TestPlot::viewShowsOneGraph()
{
    PlotData data;
    data.setSeries({{1, "a", Qt::red}, {2, "b", Qt::green}, {3, "c", Qt::green}});
    for (int i = 0; i <= 100; ++i) {
        data.append(i * 0.1, {{1, double(i % 11)}, {2, 500.0 + i}, {3, 7}});
    }
    PlotView view(data);
    view.resize(600, 400);
    view.setMeasuring(true);
    view.setMeasuringLevels(true);
    QCOMPARE(view.visibleSeries().size(), 3u);

    view.showOnlyGraph(2);
    QVERIFY(view.isShowingOneGraph());
    QCOMPARE(view.visibleSeries().size(), 1u);
    QCOMPARE(view.visibleSeries().front().id, 2);
    QCOMPARE(view.levels(2)->at(0), 600.0);
    // Without the texts, their edges can be reddish.
    const QRect lines(100, 40, 350, 320);
    QCOMPARE(countPixels(view.grab().toImage().copy(lines), Qt::red), 0);
    view.showAllGraphs();
    QVERIFY(countPixels(view.grab().toImage().copy(lines), Qt::red) > 0);
    QCOMPARE(view.visibleSeries().size(), 3u);

    // Nothing is hidden by surprise.
    view.showOnlyGraph(2);
    data.setSeries({{1, "a", Qt::red}, {2, "b", Qt::green}, {3, "c", Qt::green}, {4, "d", Qt::red}});
    view.refresh();
    QVERIFY(!view.isShowingOneGraph());
    view.showOnlyGraph(2);
    data.setSeries({{1, "a", Qt::red}, {3, "c", Qt::green}});
    view.refresh();
    QVERIFY(!view.isShowingOneGraph());
    view.joinGraphs(3, 1);
    view.showOnlyGraph(1);
    QCOMPARE(view.visibleSeries().size(), 2u);
    view.splitGraph(3);
    QVERIFY(!view.isShowingOneGraph());
    view.showOnlyGraph(1);
    view.setSeparate(false);
    QVERIFY(!view.isShowingOneGraph());
    QCOMPARE(view.visibleSeries().size(), 2u);
}

void TestPlot::modelCalculatesResult()
{
    using Operation = MeasureModel::Operation;
    PlotData data;
    data.setSeries(twoSeries());
    data.append(0, {{1, -4}, {2, 0}});
    data.append(2, {{1, 1}, {2, 3}});
    MeasureModel model;
    model.measure(data, data.series(), 0, 2);
    const auto text = [&](Operation operation, int row) {
        model.setOperation(operation);
        return model.index(row, MeasureModel::Result).data().toString();
    };
    QCOMPARE(text(Operation::BMinusA, 0), "5");
    QCOMPARE(text(Operation::AMinusB, 0), "-5");
    QCOMPARE(text(Operation::BOverA, 0), "-0.25");
    QCOMPARE(text(Operation::AOverB, 0), "-4");
    QCOMPARE(text(Operation::Sum, 0), "-3");
    QCOMPARE(text(Operation::Product, 0), "-4");
    QCOMPARE(text(Operation::Percent, 0), "125");
    QCOMPARE(text(Operation::Slope, 0), "2.5");
    QCOMPARE(text(Operation::BOverA, 1), "–"); // A is zero
    QCOMPARE(text(Operation::Percent, 1), "–");
    model.measure(data, data.series(), 2, 2);
    QCOMPARE(text(Operation::Slope, 0), "–");
    for (int i = 0; i < MeasureModel::OperationCount; ++i) {
        QVERIFY(!MeasureModel::operationName(static_cast<Operation>(i)).isEmpty());
    }
}

void TestPlot::modelShowsMeasuredValues()
{
    PlotData data;
    data.setSeries(twoSeries());
    for (int i = 0; i < 10; ++i) {
        data.append(i, {{1, i * 0.5}});
    }
    MeasureModel model;
    model.measure(data, data.series(), 6, 2);
    QCOMPARE(model.rowCount(), 2);
    const auto text = [&](int row, int column) {
        return model.index(row, column).data().toString();
    };
    QCOMPARE(text(0, MeasureModel::Name), "a");
    QCOMPARE(text(0, MeasureModel::ValueA), "3");
    QCOMPARE(text(0, MeasureModel::ValueB), "1");
    QCOMPARE(text(0, MeasureModel::Result), "-2");
    QCOMPARE(text(0, MeasureModel::PeakToPeak), "2");
    QCOMPARE(text(0, MeasureModel::Minimum), "1");
    QCOMPARE(text(0, MeasureModel::Maximum), "3");
    QCOMPARE(text(0, MeasureModel::Average), "2");
    QCOMPARE(text(1, MeasureModel::ValueA), "–"); // no samples
    QCOMPARE(text(1, MeasureModel::Average), "–");
    data.setSeries({});
    model.measure(data, data.series(), 6, 2);
    QCOMPARE(model.rowCount(), 0);
}

void TestPlot::panelMeasures()
{
    PlotPanel panel;
    panel.resize(1000, 400);
    panel.show();
    QVERIFY(QTest::qWaitForWindowExposed(&panel));
    auto *view = panel.findChild<PlotView *>("plot");
    auto *button = panel.findChild<QToolButton *>("measure");
    auto *table = panel.findChild<QTableView *>("measuredValues");
    auto *levelsButton = panel.findChild<QToolButton *>("measureLevels");
    auto *allButton = panel.findChild<QToolButton *>("allGraphs");
    QVERIFY(!table->isVisible());
    QVERIFY(!levelsButton->isVisible());
    button->click(); // without variables
    button->click();

    panel.setSeries(twoSeries());
    for (int i = 0; i <= 10'000; ++i) {
        panel.addSamples(50 + i * 0.001, {{1, double(i)}, {2, 5}});
    }
    button->click();
    QVERIFY(table->isVisible());
    view->setLineTime(0, 55);
    view->setLineTime(1, 55.02);
    QCOMPARE(view->timeTexts().times[0], "5.000 s");
    QCOMPARE(view->timeTexts().times[1], "5.020 s");
    // 50 Hz is only known to a few Hz.
    QCOMPARE(view->timeTexts().difference, "Δt 20 ms ± 1 ms  ·  50 Hz");
    view->setLineTime(1, 57);
    QCOMPARE(view->timeTexts().difference, "Δt 2.000 s ± 0.001 s  ·  0.5000 Hz");
    view->setLineTime(1, 55.0001);
    QCOMPARE(view->timeTexts().difference, "Δt 0 ms ± 1 ms");

    levelsButton->click();
    QVERIFY(levelsButton->isChecked());
    QCOMPARE(view->levels(1)->front(), 10'000.0);
    levelsButton->click();
    QVERIFY(!levelsButton->isChecked());

    // In a narrow window the help is cut off, so that the buttons have space.
    const int helpWidth = panel.findChild<QLabel *>("dim")->sizeHint().width();
    QVERIFY(panel.minimumSizeHint().width() <= panel.sizeHint().width() - helpWidth + 1);

    // One graph: only its variable is in the table.
    QCOMPARE(table->model()->rowCount(), 2);
    view->showOnlyGraph(2);
    QTRY_COMPARE(table->model()->rowCount(), 1);
    QTRY_VERIFY(allButton->isVisible());
    allButton->click();
    QTRY_COMPARE(table->model()->rowCount(), 2);
    QTRY_VERIFY(!allButton->isVisible());

    // In a low window, most of the space stays for the graphs.
    panel.setSeries({{1, "a", Qt::red}, {2, "b", Qt::green}, {3, "c", Qt::red},
                     {4, "d", Qt::red}, {5, "e", Qt::red}, {6, "f", Qt::red}});
    panel.resize(1000, 800);
    QTRY_COMPARE(table->model()->rowCount(), 6);
    QTRY_VERIFY(table->height() > 5 * table->rowHeight(0));
    panel.resize(1000, 290);
    const int twoRows = table->horizontalHeader()->sizeHint().height() + 2 * table->rowHeight(0);
    QTRY_VERIFY(table->height() <= std::max(panel.height() / 3, twoRows));
    QVERIFY(table->height() >= twoRows);

    // Live: updated without touching the lines.
    const QString before = view->timeTexts().times[0];
    panel.addSamples(61, {{1, 3}, {2, 5}});
    QTRY_VERIFY(view->timeTexts().times[0] != before);

    button->click();
    QVERIFY(!table->isVisible());
    QVERIFY(!levelsButton->isVisible());
    QVERIFY(!view->isMeasuring());
}

void TestPlot::panelKeepsMeasureColumns()
{
    PlotPanel panel;
    auto *table = panel.findChild<QTableView *>("measuredValues");
    auto *menu = panel.findChild<QMenu *>("measureColumns");
    auto *model = panel.findChild<MeasureModel *>();
    const QJsonObject before = panel.saveState();
    QVERIFY(!table->isColumnHidden(MeasureModel::Frequency));
    QVERIFY(table->isColumnHidden(MeasureModel::Duty));
    for (QAction *action : menu->actions()) {
        action->toggle();
    }
    QVERIFY(table->isColumnHidden(MeasureModel::Frequency));
    QVERIFY(!table->isColumnHidden(MeasureModel::Duty));
    QVERIFY(!table->isColumnHidden(MeasureModel::Name));
    model->setOperation(MeasureModel::Operation::Slope);

    PlotPanel other;
    other.restoreState(panel.saveState(), {});
    auto *otherTable = other.findChild<QTableView *>("measuredValues");
    for (int column = 0; column < MeasureModel::ColumnCount; ++column) {
        QCOMPARE(otherTable->isColumnHidden(column), table->isColumnHidden(column));
    }
    QCOMPARE(other.findChild<MeasureModel *>()->operation(), MeasureModel::Operation::Slope);
    // From an older version, or damaged.
    other.restoreState({{"measureOperation", 99}}, {});
    QCOMPARE(other.saveState()["measureColumns"], before["measureColumns"]);
    QCOMPARE(other.saveState()["measureOperation"], before["measureOperation"]);

    // A sine of 50 Hz.
    PlotData data;
    data.setSeries({{1, "a", Qt::red}});
    for (int i = 0; i <= 1000; ++i) {
        data.append(i * 0.001, {{1, std::sin(2 * M_PI * 50 * i * 0.001)}});
    }
    model->measure(data, data.series(), 0, 1);
    const auto text = [&](int column) { return model->index(0, column).data().toString(); };
    QCOMPARE(text(MeasureModel::Frequency), "50.00 Hz");
    QCOMPARE(text(MeasureModel::Period), "20.00 ms");
    QCOMPARE(text(MeasureModel::PulseWidth), "10.0 ms");
    QCOMPARE(text(MeasureModel::Duty), "50.0 %");
    QVERIFY(text(MeasureModel::Rms).startsWith("0.70"));
    model->measure(data, data.series(), 0, 0.01);
    QCOMPARE(text(MeasureModel::Frequency), "–");
    QCOMPARE(text(MeasureModel::Duty), "–");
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
    QVERIFY(series[0].style.color != series[1].style.color);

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

void TestPlot::modelKeepsPlotStyle()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    const QModelIndex first = model.addVariable(*m_symbols->findVariable("g_u8"));
    const QModelIndex second = model.addVariable(*m_symbols->findVariable("g_i32"));
    QVERIFY(!model.plotStyle(first));
    model.setPlotStyle(first, {Qt::white}); // not plotted
    QVERIFY(!model.plotStyle(first));

    model.setPlotted(first, true);
    PlotStyle style = *model.plotStyle(first);
    QCOMPARE(style.color, theme::plotColors()[0]);
    style.line = PlotStyle::Line::Dashed;
    style.marker = PlotStyle::Marker::Circle;
    QSignalSpy changes(&model, &WatchTreeModel::plotsChanged);
    model.setPlotStyle(first, style);
    QCOMPARE(changes.size(), 1);
    QVERIFY(model.plottedSeries().at(0).style == style);

    // A color that was not chosen stays automatic.
    model.setPlotted(first, false);
    model.setPlotted(second, true);
    model.setPlotted(first, true);
    QCOMPARE(model.plotStyle(first)->color, theme::plotColors()[1]);
    QVERIFY(model.plotStyle(first)->line == PlotStyle::Line::Dashed);

    style.color = QColor(1, 2, 3);
    model.setPlotStyle(first, style);
    model.setPlotted(first, false);
    model.setPlotted(first, true);
    QVERIFY(model.plotStyle(first) == style);
    model.setSymbols(m_symbols);
    QVERIFY(model.plottedSeries().at(0).style == style);
}

void TestPlot::watchViewChangesPlotStyle()
{
    WatchTreeModel model;
    model.setSymbols(m_symbols);
    WatchView view;
    view.setWatchModel(&model);
    view.resize(1000, 300);
    const QModelIndex row = model.addVariable(*m_symbols->findVariable("g_u8"))
                                .siblingAtColumn(WatchTreeModel::PlotColumn);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const QRect cell = view.visualRect(row);
    const QPoint box(cell.left() + 10, cell.center().y());
    const QPoint sample(cell.left() + 32, cell.center().y());

    QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, sample);
    QVERIFY(!QApplication::activePopupWidget()); // not plotted
    QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, box);
    QVERIFY(model.plotStyle(row));
    QVERIFY(!QApplication::activePopupWidget());
    QVERIFY(!row.data(Qt::ToolTipRole).toString().isEmpty());
    moveMouse(*view.viewport(), sample);
    QCOMPARE(view.viewport()->cursor().shape(), Qt::PointingHandCursor);
    moveMouse(*view.viewport(), QPointF(20, sample.y()));
    QCOMPARE(view.viewport()->cursor().shape(), Qt::ArrowCursor);

    const auto choose = [&](const char *text) {
        QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, sample);
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        QAction *found = nullptr;
        for (QAction *action : menu->findChildren<QAction *>()) {
            found = action->text() == QLatin1String(text) ? action : found;
        }
        QVERIFY(found);
        found->trigger();
        menu->close();
    };
    choose("Dashed line");
    choose("Triangle");
    choose("Red");
    const PlotStyle expected{theme::plotColors()[4], PlotStyle::Line::Dashed,
                             PlotStyle::Marker::Triangle};
    QVERIFY(model.plotStyle(row) == expected);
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

void TestPlot::windowShowsPlotInOwnWindow()
{
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *symbols = window.findChild<QTreeView *>("symbols");
    auto *watch = window.findChild<WatchView *>("watch");
    auto *panel = window.findChild<PlotPanel *>("plotPanel");
    auto *button = window.findChild<QToolButton *>("plotWindow");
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
    symbols->selectAll();
    trigger("Add");
    watch->selectAll();
    trigger("Plot");
    QTRY_VERIFY(panel->isVisible());
    QVERIFY(!panel->isWindow());

    button->click();
    QVERIFY(panel->isWindow());
    QVERIFY(panel->isVisible());

    // Closing it puts the plot back.
    panel->close();
    QTRY_VERIFY(!panel->isWindow());
    QVERIFY(panel->isVisible());
    QVERIFY(!button->isChecked());

    // Hidden without plots, and still a window with the next one.
    button->click();
    trigger("Plot");
    QTRY_VERIFY(!panel->isVisible());
    watch->selectAll();
    trigger("Plot");
    QTRY_VERIFY(panel->isVisible());
    QVERIFY(panel->isWindow());

    // It does not keep the application running after the main window.
    QTimer::singleShot(0, &window, &QWidget::close);
    QTimer timeout;
    connect(&timeout, &QTimer::timeout, qApp, [] { QApplication::exit(1); });
    timeout.start(3000);
    QCOMPARE(QApplication::exec(), 0);
}

QTEST_MAIN(TestPlot)
#include "test_plot.moc"
