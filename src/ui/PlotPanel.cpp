#include "ui/PlotPanel.h"

#include "ui/MeasureModel.h"
#include "ui/PlotView.h"

#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QSaveFile>
#include <QScrollArea>
#include <QTableView>
#include <QToolButton>

#include <cmath>

namespace {

// Numbers that change with every picture cannot be read.
constexpr int MeasureInterval = 250; // milliseconds
constexpr int MaxMeasureRows = 5; // more rows scroll

QString durationText(double seconds)
{
    return std::abs(seconds) < 1 ? PlotPanel::tr("%1 ms").arg(seconds * 1000, 0, 'f', 2)
                                 : PlotPanel::tr("%1 s").arg(seconds, 0, 'f', 4);
}

// The time axis stays at the bottom of the visible part, so scrolling and
// resizing change more than the newly visible strip.
class PlotScrollArea : public QScrollArea
{
protected:
    void scrollContentsBy(int dx, int dy) override
    {
        QScrollArea::scrollContentsBy(dx, dy);
        updatePlot();
    }
    void resizeEvent(QResizeEvent *event) override
    {
        QScrollArea::resizeEvent(event);
        updatePlot();
    }

private:
    void updatePlot()
    {
        if (widget()) {
            widget()->update();
        }
    }
};

} // namespace

PlotPanel::PlotPanel(QWidget *parent)
    : QGroupBox(tr("Plot"), parent)
    , m_view(new PlotView(m_data))
    , m_spanBox(new QComboBox)
    , m_layoutBox(new QComboBox)
    , m_liveButton(new QToolButton)
    , m_measureButton(new QToolButton)
    , m_windowButton(new QToolButton)
    , m_measurement(new QWidget)
    , m_measuredTimes(new QLabel)
    , m_measureTable(new QTableView)
    , m_measureModel(new MeasureModel(this))
{
    m_view->setObjectName(QStringLiteral("plot"));
    for (const int seconds : {1, 5, 10, 30, 60, 300}) {
        m_spanBox->addItem(tr("%1 s").arg(seconds), seconds);
    }
    m_spanBox->setCurrentIndex(m_spanBox->findData(static_cast<int>(m_view->span())));
    m_spanBox->setPlaceholderText(tr("Zoomed"));
    connect(m_spanBox, &QComboBox::activated, this,
            [this] { m_view->setSpan(m_spanBox->currentData().toDouble()); });
    connect(m_view, &PlotView::zoomed, this, [this] { m_spanBox->setCurrentIndex(-1); });

    m_layoutBox->addItems({tr("Separate graphs"), tr("All in one graph")});
    connect(m_layoutBox, &QComboBox::currentIndexChanged, m_view,
            [this](int index) { m_view->setSeparate(index == 0); });

    m_liveButton->setText(tr("Live"));
    m_liveButton->setToolTip(tr("Follow the latest samples"));
    m_liveButton->setCheckable(true);
    m_liveButton->setChecked(true);
    connect(m_liveButton, &QToolButton::toggled, m_view, &PlotView::setFollowing);
    connect(m_view, &PlotView::followingChanged, m_liveButton, &QToolButton::setChecked);

    m_measureButton->setObjectName(QStringLiteral("measure"));
    m_measureButton->setText(tr("Measure"));
    m_measureButton->setToolTip(
        tr("Two lines, A and B, to measure times and values.\n"
           "Drag a line, or its letter on the time axis. A letter at the border\n"
           "belongs to a line outside of the visible time."));
    m_measureButton->setCheckable(true);
    connect(m_measureButton, &QToolButton::toggled, this, &PlotPanel::setMeasuring);

    m_measuredTimes->setObjectName(QStringLiteral("measuredTimes"));
    m_measuredTimes->setToolTip(tr("± is the average time between two samples: "
                                   "what happens between them is not visible."));
    m_measureTable->setObjectName(QStringLiteral("measuredValues"));
    m_measureTable->setModel(m_measureModel);
    m_measureTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_measureTable->setFocusPolicy(Qt::NoFocus);
    m_measureTable->setShowGrid(false);
    m_measureTable->setFrameShape(QFrame::NoFrame);
    m_measureTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_measureTable->verticalHeader()->hide();
    m_measureTable->verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 6);
    m_measureTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_measureTable->horizontalHeader()->setHighlightSections(false);
    auto *measureLayout = new QVBoxLayout(m_measurement);
    measureLayout->setContentsMargins(0, 0, 0, 0);
    measureLayout->addWidget(m_measuredTimes);
    measureLayout->addWidget(m_measureTable);
    m_measurement->hide();
    m_measureTimer.setSingleShot(true);
    m_measureTimer.setInterval(MeasureInterval);
    connect(&m_measureTimer, &QTimer::timeout, this, &PlotPanel::updateMeasurement);
    connect(m_view, &PlotView::linesMoved, this, &PlotPanel::updateMeasurement);
    connect(m_view, &PlotView::refreshed, this, [this] {
        if (m_view->isMeasuring() && !m_measureTimer.isActive()) {
            m_measureTimer.start();
        }
    });

    auto *clearButton = new QToolButton;
    clearButton->setText(tr("Clear"));
    connect(clearButton, &QToolButton::clicked, this, [this] {
        m_data.clear();
        m_view->setFollowing(true);
        m_view->refresh();
    });
    auto *exportButton = new QToolButton;
    exportButton->setText(tr("Export CSV"));
    connect(exportButton, &QToolButton::clicked, this, &PlotPanel::exportCsv);

    m_windowButton->setObjectName(QStringLiteral("plotWindow"));
    m_windowButton->setText(tr("Own window"));
    m_windowButton->setCheckable(true);
    connect(m_windowButton, &QToolButton::toggled, this, &PlotPanel::ownWindowRequested);

    auto *controls = new QHBoxLayout;
    controls->addWidget(new QLabel(tr("Time span")));
    controls->addWidget(m_spanBox);
    controls->addWidget(m_layoutBox);
    controls->addWidget(m_liveButton);
    controls->addWidget(m_measureButton);
    auto *help = new QLabel(tr("Wheel: zoom, drag: move, double click: live. "
                               "With Ctrl: values"));
    help->setToolTip(tr("Value axis: drag to stretch, double click for the automatic range.\n"
                        "Right click on a graph to enter a fixed range, or to show "
                        "variables together.\n"
                        "Point at a name to find its line. Click the sample in the "
                        "Plot column to change the line."));
    help->setObjectName(QStringLiteral("dim"));
    controls->addWidget(help);
    controls->addStretch();
    controls->addWidget(m_windowButton);
    controls->addWidget(clearButton);
    controls->addWidget(exportButton);

    // Many separate graphs do not fit; then the area scrolls.
    auto *scroll = new PlotScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setWidget(m_view);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(controls);
    layout->addWidget(scroll, 1);
    layout->addWidget(m_measurement);
}

void PlotPanel::setSeries(std::vector<PlotSeries> series)
{
    m_data.setSeries(std::move(series));
    m_view->refresh();
}

void PlotPanel::addSamples(double time, const std::vector<PlotSample> &samples)
{
    if (!samples.empty()) {
        m_data.append(time, samples);
        m_view->refresh();
    }
}

void PlotPanel::breakLines()
{
    m_data.breakLines();
}

void PlotPanel::setMeasuring(bool measuring)
{
    m_view->setMeasuring(measuring);
    updateMeasurement();
    m_measurement->setVisible(measuring);
}

void PlotPanel::updateMeasurement()
{
    if (!m_view->isMeasuring()) {
        return;
    }
    const auto [a, b] = m_view->lineTimes();
    const double difference = b - a;
    const double duration = std::abs(difference);
    const auto interval = m_data.sampleInterval(std::min(a, b), std::max(a, b));

    QStringList parts{tr("A  %1 s").arg(a - m_data.origin(), 0, 'f', 4),
                      tr("B  %1 s").arg(b - m_data.origin(), 0, 'f', 4)};
    parts.append(interval ? tr("Δt  %1 ± %2").arg(durationText(difference), durationText(*interval))
                          : tr("Δt  %1").arg(durationText(difference)));
    // Shorter than the time between two samples, it means nothing.
    parts.append(interval && duration >= *interval
                     ? tr("1/Δt  %1 Hz").arg(1 / duration, 0, 'g', 4)
                     : tr("1/Δt  –"));
    m_measuredTimes->setText(parts.join(QStringLiteral("        ")));

    m_measureModel->measure(m_data, a, b);
    const int rows = std::min(m_measureModel->rowCount(), MaxMeasureRows);
    m_measureTable->setFixedHeight(m_measureTable->horizontalHeader()->sizeHint().height()
                                   + rows * m_measureTable->verticalHeader()->defaultSectionSize());
}

QJsonObject PlotPanel::saveState() const
{
    const auto rangeArray = [](const std::optional<ValueRange> &range) {
        return range ? QJsonArray{range->low, range->high} : QJsonArray();
    };
    QJsonArray graphs;
    for (const PlotView::Graph &graph : m_view->graphs()) {
        QJsonArray ids;
        for (const int id : graph.seriesIds) {
            ids.append(id);
        }
        graphs.append(QJsonObject{{QStringLiteral("series"), ids},
                                  {QStringLiteral("range"), rangeArray(graph.fixedRange)}});
    }
    return {{QStringLiteral("span"), m_view->span()},
            {QStringLiteral("separate"), m_view->isSeparate()},
            {QStringLiteral("graphs"), graphs},
            {QStringLiteral("commonRange"),
             rangeArray(m_view->fixedRange(PlotView::CommonScale))}};
}

void PlotPanel::restoreState(const QJsonObject &state, const std::map<int, int> &ids)
{
    const auto rangeOf = [](const QJsonValue &value) -> std::optional<ValueRange> {
        const QJsonArray array = value.toArray();
        return array.size() == 2
            ? std::optional(ValueRange{array[0].toDouble(), array[1].toDouble()})
            : std::nullopt;
    };
    m_view->setSpan(state[QLatin1String("span")].toDouble(10));
    const int span = m_spanBox->findData(static_cast<int>(m_view->span()));
    m_spanBox->setCurrentIndex(span >= 0 && m_spanBox->itemData(span).toDouble() == m_view->span()
                                   ? span
                                   : -1);
    m_layoutBox->setCurrentIndex(state[QLatin1String("separate")].toBool(true) ? 0 : 1);

    std::vector<PlotView::Graph> graphs;
    for (const QJsonValue &value : state[QLatin1String("graphs")].toArray()) {
        PlotView::Graph graph{.fixedRange = rangeOf(value[QLatin1String("range")])};
        for (const QJsonValue &id : value[QLatin1String("series")].toArray()) {
            if (const auto entry = ids.find(id.toInt()); entry != ids.end()) {
                graph.seriesIds.push_back(entry->second);
            }
        }
        graphs.push_back(std::move(graph));
    }
    m_view->setGraphs(std::move(graphs));
    m_view->setFixedRange(PlotView::CommonScale, rangeOf(state[QLatin1String("commonRange")]));
}

void PlotPanel::setOwnWindow(bool ownWindow)
{
    m_windowButton->setChecked(ownWindow);
}

void PlotPanel::closeEvent(QCloseEvent *event)
{
    // Later, because this window is still being closed. Ignoring the event
    // instead would also stop the application from quitting.
    QMetaObject::invokeMethod(
        this, [this] { m_windowButton->setChecked(false); }, Qt::QueuedConnection);
    event->accept();
}

void PlotPanel::exportCsv()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Export CSV"), QString(),
                                                      tr("CSV files (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    QSaveFile file(path);
    const QByteArray text = m_data.toCsv().toUtf8();
    const bool success = file.open(QIODevice::WriteOnly) && file.write(text) == text.size()
        && file.commit();
    emit exported(path, success);
}
