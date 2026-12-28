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
#include <QMenu>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QTableView>
#include <QToolButton>

#include <cmath>

namespace {

// Numbers that change with every picture cannot be read.
constexpr int MeasureInterval = 250; // milliseconds
// More rows scroll. The graphs need the space more than the table.
constexpr int MinMeasureRows = 2;
constexpr int MaxMeasureRows = 5;
constexpr double MaxMeasureHeight = 0.33; // of the panel
constexpr int MaxNameWidth = 280;

// The time from A to B and its frequency.
QString differenceText(double seconds, std::optional<double> interval)
{
    const double duration = std::abs(seconds);
    const double uncertainty = interval.value_or(0.00001);
    QString text = PlotPanel::tr("Δt %1").arg(PlotData::durationText(seconds, uncertainty));
    if (interval) {
        // In the same unit.
        text += PlotPanel::tr(" ± %1").arg(
            duration < 1 ? PlotPanel::tr("%1 ms").arg(
                               PlotData::uncertainText(uncertainty * 1000, uncertainty * 1000))
                         : PlotPanel::tr("%1 s").arg(
                               PlotData::uncertainText(uncertainty, uncertainty)));
    }
    // Shorter than the time between two samples, it means nothing.
    if (interval && duration >= *interval) {
        const double frequency = 1 / duration;
        text += PlotPanel::tr("  ·  %1 Hz")
                    .arg(PlotData::uncertainText(frequency, frequency * *interval / duration));
    }
    return text;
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
    , m_allGraphsButton(new QToolButton)
    , m_levelsButton(new QToolButton)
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
           "belongs to a line outside of the visible time.\n"
           "± is the average time between two samples: what happens between\n"
           "them is not visible."));
    m_measureButton->setCheckable(true);
    m_columnMenu = new QMenu(this);
    m_columnMenu->setObjectName(QStringLiteral("measureColumns"));
    m_measureButton->setMenu(m_columnMenu);
    m_measureButton->setPopupMode(QToolButton::MenuButtonPopup);
    connect(m_measureButton, &QToolButton::toggled, this, &PlotPanel::setMeasuring);

    m_levelsButton->setObjectName(QStringLiteral("measureLevels"));
    m_levelsButton->setText(tr("Value lines"));
    m_levelsButton->setToolTip(
        tr("Two horizontal lines, C and D, to measure values in one graph.\n"
           "They start at the largest and smallest visible value.\n"
           "Right click on another graph to move them there."));
    m_levelsButton->setCheckable(true);
    m_levelsButton->hide();
    connect(m_levelsButton, &QToolButton::clicked, m_view, &PlotView::setMeasuringLevels);
    m_measureTable->setObjectName(QStringLiteral("measuredValues"));
    m_measureTable->setModel(m_measureModel);
    m_measureTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_measureTable->setFocusPolicy(Qt::NoFocus);
    m_measureTable->setShowGrid(false);
    m_measureTable->setFrameShape(QFrame::NoFrame);
    m_measureTable->verticalHeader()->hide();
    m_measureTable->verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 6);
    // Fixed widths, so that the columns do not jump with the live values.
    QHeaderView *header = m_measureTable->horizontalHeader();
    header->setHighlightSections(false);
    header->setMinimumSectionSize(20);
    header->setDefaultSectionSize(fontMetrics().horizontalAdvance(QStringLiteral("-0.000000e-000")) + 8);
    header->resizeSection(MeasureModel::Result, header->defaultSectionSize() * 5 / 4);
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header, &QWidget::customContextMenuRequested, this, [this, header](QPoint position) {
        m_columnMenu->popup(header->viewport()->mapToGlobal(position));
    });
    fillColumnMenu();
    header->setSectionsClickable(true);
    connect(header, &QHeaderView::sectionClicked, this, [this](int section) {
        if (section == MeasureModel::Result) {
            showOperationMenu();
        }
    });
    m_measureTable->hide();
    m_measureTimer.setSingleShot(true);
    m_measureTimer.setInterval(MeasureInterval);
    connect(&m_measureTimer, &QTimer::timeout, this, &PlotPanel::updateMeasurement);
    connect(m_view, &PlotView::linesMoved, this, &PlotPanel::updateMeasurement);
    connect(m_view, &PlotView::refreshed, this, [this] {
        if (m_view->isMeasuring() && !m_measureTimer.isActive()) {
            m_measureTimer.start();
        }
    });

    m_allGraphsButton->setObjectName(QStringLiteral("allGraphs"));
    m_allGraphsButton->setText(tr("Show all graphs"));
    m_allGraphsButton->hide();
    connect(m_allGraphsButton, &QToolButton::clicked, m_view, &PlotView::showAllGraphs);
    connect(m_view, &PlotView::refreshed, this,
            [this] { m_allGraphsButton->setVisible(m_view->isShowingOneGraph()); });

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
    controls->addWidget(m_allGraphsButton);
    controls->addWidget(m_liveButton);
    controls->addWidget(m_measureButton);
    controls->addWidget(m_levelsButton);
    auto *help = new QLabel(tr("Wheel: zoom, drag: move, double click: live. "
                               "With Ctrl: values"));
    help->setToolTip(tr("Value axis: drag to stretch, double click for the automatic range.\n"
                        "Right click on a graph to enter a fixed range, or to show "
                        "variables together.\n"
                        "Point at a name to find its line. Click the sample in the "
                        "Plot column to change the line."));
    help->setObjectName(QStringLiteral("dim"));
    help->setMinimumWidth(1); // cut off in a narrow window, instead of making it wider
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
    layout->addWidget(m_measureTable);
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
    m_levelsButton->setVisible(measuring);
    m_measureTable->setVisible(measuring);
}

void PlotPanel::updateMeasurement()
{
    if (!m_view->isMeasuring()) {
        return;
    }
    const auto [a, b] = m_view->lineTimes();
    const auto interval = m_data.sampleInterval(std::min(a, b), std::max(a, b));
    const auto timeText = [&](double time) {
        return tr("%1 s").arg(
            PlotData::uncertainText(time - m_data.origin(), interval.value_or(0.001)));
    };
    m_view->setTimeTexts({{timeText(a), timeText(b)}, differenceText(b - a, interval)});
    // The context menu can change them, too.
    m_levelsButton->setChecked(m_view->levels().has_value());

    const std::vector<PlotSeries> series = m_view->visibleSeries();
    m_measureModel->measure(m_data, series, a, b);
    QHeaderView *header = m_measureTable->horizontalHeader();
    int nameWidth = header->defaultSectionSize();
    for (const PlotSeries &item : series) {
        nameWidth = std::max(nameWidth, fontMetrics().horizontalAdvance(item.name)
                                 + plotstyle::sampleSize(item.style).width() + 20);
    }
    header->resizeSection(MeasureModel::Name, std::min(nameWidth, MaxNameWidth));
    updateTableHeight();
}

void PlotPanel::updateTableHeight()
{
    const QHeaderView *header = m_measureTable->horizontalHeader();
    const int rowHeight = m_measureTable->verticalHeader()->defaultSectionSize();
    const bool scrolls = header->length() > m_measureTable->viewport()->width();
    const int otherHeight = header->sizeHint().height()
        + (scrolls ? m_measureTable->horizontalScrollBar()->sizeHint().height() : 0);
    const int space = (static_cast<int>(height() * MaxMeasureHeight) - otherHeight) / rowHeight;
    const int rows = std::min(m_measureModel->rowCount(),
                              std::clamp(space, MinMeasureRows, MaxMeasureRows));
    m_measureTable->setFixedHeight(otherHeight + rows * rowHeight);
}

void PlotPanel::resizeEvent(QResizeEvent *event)
{
    QGroupBox::resizeEvent(event);
    updateTableHeight();
}

void PlotPanel::fillColumnMenu()
{
    for (int column = MeasureModel::ValueA; column < MeasureModel::ColumnCount; ++column) {
        QAction *action = m_columnMenu->addAction(MeasureModel::columnName(column));
        action->setCheckable(true);
        action->setData(column);
        action->setChecked(MeasureModel::isShownAtFirst(column));
        m_measureTable->setColumnHidden(column, !action->isChecked());
        connect(action, &QAction::toggled, this, [this, column](bool checked) {
            m_measureTable->setColumnHidden(column, !checked);
            updateMeasurement(); // the height, if it scrolls now
        });
    }
}

void PlotPanel::showOperationMenu()
{
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    for (int i = 0; i < MeasureModel::OperationCount; ++i) {
        const auto operation = static_cast<MeasureModel::Operation>(i);
        QAction *action
            = menu->addAction(MeasureModel::operationName(operation), this,
                              [this, operation] { m_measureModel->setOperation(operation); });
        action->setCheckable(true);
        action->setChecked(operation == m_measureModel->operation());
    }
    const QHeaderView *header = m_measureTable->horizontalHeader();
    menu->popup(header->viewport()->mapToGlobal(
        QPoint(header->sectionViewportPosition(MeasureModel::Result), header->height())));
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
    QJsonArray columns;
    for (const QAction *action : m_columnMenu->actions()) {
        if (action->isChecked()) {
            columns.append(MeasureModel::columnKey(action->data().toInt()));
        }
    }
    return {{QStringLiteral("span"), m_view->span()},
            {QStringLiteral("separate"), m_view->isSeparate()},
            {QStringLiteral("graphs"), graphs},
            {QStringLiteral("commonRange"),
             rangeArray(m_view->fixedRange(PlotView::CommonScale))},
            {QStringLiteral("measureColumns"), columns},
            {QStringLiteral("measureOperation"), static_cast<int>(m_measureModel->operation())}};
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

    const QJsonValue columns = state[QLatin1String("measureColumns")];
    for (QAction *action : m_columnMenu->actions()) {
        const int column = action->data().toInt();
        action->setChecked(columns.isArray()
                               ? columns.toArray().contains(MeasureModel::columnKey(column))
                               : MeasureModel::isShownAtFirst(column));
    }
    const int operation = state[QLatin1String("measureOperation")].toInt();
    m_measureModel->setOperation(static_cast<MeasureModel::Operation>(
        operation >= 0 && operation < MeasureModel::OperationCount ? operation : 0));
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
