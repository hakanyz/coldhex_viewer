#include "ui/PlotView.h"

#include "ui/Theme.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>

#include <algorithm>
#include <cmath>

namespace {

constexpr int RefreshInterval = 33; // milliseconds, about 30 pictures per second

constexpr double MinSpan = 0.05;
constexpr double MaxSpan = 3600;
constexpr double ZoomPerStep = 1.25;
constexpr double StretchPixels = 100; // dragging this far changes the range by e

constexpr int LeftMargin = 76; // for ten digits
constexpr int RightMargin = 14;
constexpr int LegendHeight = 22;
constexpr int AxisHeight = 22;
constexpr int LaneGap = 6;
constexpr int MinLaneHeight = 60;

constexpr double LineWidth = 1.6;
constexpr double HighlightWidth = 3;
constexpr int DimmedAlpha = 60;
constexpr double MarkerDistance = 90; // pixels

constexpr QColor Background(0x18, 0x19, 0x1B);
constexpr QColor Grid(0x2E, 0x30, 0x34);
constexpr QColor Cursor(0x6B, 0x6E, 0x73);
constexpr QColor MeasuringLine(0xF2, 0xF3, 0xF5);
constexpr QColor MeasuredBox(0x3A, 0x3D, 0x42);
constexpr QColor MeasuredArea(0xFF, 0xFF, 0xFF, 16);

constexpr int LineLabelWidth = 18;
constexpr int LevelLabelWidth = 22;
constexpr int LineLabelHeight = 18;
constexpr int LineGrabDistance = 5; // pixels

// Whether the numbers are exact enough to draw this range.
bool isDrawable(const ValueRange &range)
{
    const double size = range.high - range.low;
    const double largest = std::max(std::abs(range.low), std::abs(range.high));
    return std::isfinite(size) && size > 1e-30 && size > largest * 1e-9;
}

// A round step (1, 2 or 5 times a power of ten) that gives about `count` lines.
double niceStep(double range, int count)
{
    const double rough = range / std::max(count, 1);
    const double power = std::pow(10.0, std::floor(std::log10(rough)));
    for (const double factor : {1.0, 2.0, 5.0}) {
        if (rough <= factor * power) {
            return factor * power;
        }
    }
    return 10 * power;
}

QString tickText(double value, double step)
{
    if (std::abs(value) >= 1e10) {
        return QString::number(value, 'g', 6); // more digits do not fit
    }
    const int decimals = std::clamp(-static_cast<int>(std::floor(std::log10(step) + 1e-9)), 0, 9);
    // Avoids "-0".
    return QString::number(std::abs(value) < step / 2 ? 0.0 : value, 'f', decimals);
}

} // namespace

PlotView::PlotView(const PlotData &data, QWidget *parent)
    : QWidget(parent)
    , m_data(data)
{
    setMouseTracking(true);
    setMinimumHeight(MinLaneHeight + LegendHeight + AxisHeight);
    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(RefreshInterval);
    connect(&m_refreshTimer, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    connect(&m_refreshTimer, &QTimer::timeout, this, &PlotView::refreshed);
    updateGraphs();
}

void PlotView::refresh()
{
    updateGraphs();
    addMissingLevels(false);
    updateLevelSpace();
    updateMinimumHeight();
    if (!m_refreshTimer.isActive()) {
        m_refreshTimer.start();
    }
}

void PlotView::setSpan(double seconds)
{
    m_span = std::clamp(seconds, MinSpan, MaxSpan);
    refresh();
}

void PlotView::setFollowing(bool following)
{
    if (following == isFollowing()) {
        return;
    }
    convertLines();
    if (following) {
        m_fixedEnd.reset();
    } else {
        m_fixedEnd = endTime();
    }
    emit followingChanged(following);
    refresh();
}

void PlotView::setSeparate(bool separate)
{
    m_separate = separate;
    m_onlyGraph.reset();
    refresh();
}

void PlotView::showOnlyGraph(int seriesId)
{
    updateGraphs();
    if (!m_separate || !graphOf(seriesId)) {
        return;
    }
    m_onlyGraph = seriesId;
    refresh();
}

void PlotView::showAllGraphs()
{
    m_onlyGraph.reset();
    refresh();
}

std::vector<PlotSeries> PlotView::visibleSeries() const
{
    std::vector<PlotSeries> result;
    for (const Lane &lane : lanes()) {
        result.insert(result.end(), lane.series.begin(), lane.series.end());
    }
    return result;
}

void PlotView::setFixedRange(int scaleId, std::optional<ValueRange> range)
{
    if (range && !isDrawable(*range)) {
        return;
    }
    if (scaleId == CommonScale) {
        m_commonRange = range;
    } else if (const auto graph = graphOf(scaleId)) {
        m_graphs[*graph].fixedRange = range;
    }
    refresh();
}

std::optional<ValueRange> PlotView::fixedRange(int scaleId) const
{
    if (scaleId == CommonScale) {
        return m_commonRange;
    }
    const auto graph = graphOf(scaleId);
    return graph ? m_graphs[*graph].fixedRange : std::nullopt;
}

void PlotView::setGraphs(std::vector<Graph> graphs)
{
    for (Graph &graph : graphs) {
        if (graph.fixedRange && !isDrawable(*graph.fixedRange)) {
            graph.fixedRange.reset();
        }
    }
    m_graphs = std::move(graphs);
    refresh();
}

void PlotView::joinGraphs(int seriesId, int targetSeriesId)
{
    const auto from = graphOf(seriesId);
    const auto to = graphOf(targetSeriesId);
    if (from && to && from != to) {
        // The lines Y1 and Y2 of the target stay.
        std::erase_if(m_levels, [&](const Levels &levels) {
            return graphOf(levels.scaleId) == from;
        });
        const std::vector<int> moved = std::move(m_graphs[*from].seriesIds);
        std::vector<int> &ids = m_graphs[*to].seriesIds;
        ids.insert(ids.end(), moved.begin(), moved.end());
        m_graphs.erase(m_graphs.begin() + static_cast<std::ptrdiff_t>(*from));
    }
    refresh();
}

void PlotView::splitGraph(int seriesId)
{
    if (const auto graph = graphOf(seriesId); graph && m_graphs[*graph].seriesIds.size() > 1) {
        std::erase(m_graphs[*graph].seriesIds, seriesId);
        m_graphs.push_back({.seriesIds = {seriesId}});
        m_onlyGraph.reset(); // the new graph would be hidden
    }
    refresh();
}

std::optional<std::size_t> PlotView::graphOf(int seriesId) const
{
    for (std::size_t i = 0; i < m_graphs.size(); ++i) {
        const std::vector<int> &ids = m_graphs[i].seriesIds;
        if (std::find(ids.begin(), ids.end(), seriesId) != ids.end()) {
            return i;
        }
    }
    return std::nullopt;
}

void PlotView::updateGraphs()
{
    // If the variable that names a graph was removed, another one of the same graph
    // takes its place.
    const auto isPresent = [this](int id) {
        return std::any_of(m_data.series().begin(), m_data.series().end(),
                           [id](const PlotSeries &item) { return item.id == id; });
    };
    const auto remaining = [&](int id) -> std::optional<int> {
        if (isPresent(id)) {
            return id;
        }
        const auto graph = graphOf(id);
        const std::vector<int> ids = graph ? m_graphs[*graph].seriesIds : std::vector<int>();
        const auto other = std::find_if(ids.begin(), ids.end(), isPresent);
        return other != ids.end() ? std::optional(*other) : std::nullopt;
    };
    if (m_onlyGraph) {
        m_onlyGraph = remaining(*m_onlyGraph);
    }
    std::erase_if(m_levels, [&](Levels &levels) {
        if (levels.scaleId == CommonScale) {
            return false;
        }
        const auto id = remaining(levels.scaleId);
        levels.scaleId = id.value_or(levels.scaleId);
        return !id;
    });
    // Built in the order of the variables; a graph is where its first one is.
    std::vector<Graph> graphs;
    std::vector<std::optional<std::size_t>> newIndex(m_graphs.size());
    for (const PlotSeries &series : m_data.series()) {
        const auto old = graphOf(series.id);
        if (old && newIndex[*old]) {
            graphs[*newIndex[*old]].seriesIds.push_back(series.id);
            continue;
        }
        Graph graph{.seriesIds = {series.id}};
        if (!old) {
            m_onlyGraph.reset(); // a new variable must not be hidden
        } else {
            newIndex[*old] = graphs.size();
            graph.fixedRange = m_graphs[*old].fixedRange;
        }
        graphs.push_back(std::move(graph));
    }
    m_graphs = std::move(graphs);

    // Two graphs that were joined keep the lines of one.
    for (std::size_t i = 0; i < m_levels.size(); ++i) {
        const auto graph = graphOf(m_levels[i].scaleId);
        const auto next = m_levels.begin() + static_cast<std::ptrdiff_t>(i) + 1;
        m_levels.erase(std::remove_if(next, m_levels.end(),
                                      [&](const Levels &other) {
                                          return graph && graphOf(other.scaleId) == graph;
                                      }),
                       m_levels.end());
    }
}

double PlotView::endTime() const
{
    return m_fixedEnd.value_or(m_data.lastTime().value_or(0));
}

std::vector<PlotView::Lane> PlotView::lanes() const
{
    std::vector<Lane> result;
    if (m_data.series().empty() || m_graphs.empty()) {
        return result;
    }
    if (m_separate) {
        for (const Graph &graph : m_graphs) {
            if (m_onlyGraph && graphOf(*m_onlyGraph) != graphOf(graph.seriesIds.front())) {
                continue;
            }
            Lane lane{.scaleId = graph.seriesIds.front()};
            for (const PlotSeries &series : m_data.series()) {
                if (graphOf(series.id) == graphOf(lane.scaleId)) {
                    lane.series.push_back(series);
                }
            }
            result.push_back(std::move(lane));
        }
    } else {
        result.push_back({.series = m_data.series()});
    }
    const QRect area = plotArea();
    const int height = (this->height() - AxisHeight) / static_cast<int>(result.size());
    int top = 0;
    for (Lane &lane : result) {
        lane.legend = QRect(area.left(), top, area.width(), LegendHeight);
        lane.graph = QRect(area.left(), top, area.width(), height)
                         .adjusted(0, LegendHeight, 0, -LaneGap);
        top += height;
    }
    return result;
}

std::optional<PlotView::Lane> PlotView::laneOf(int scaleId) const
{
    const auto graph = graphOf(scaleId);
    for (const Lane &lane : lanes()) {
        if (lane.scaleId == scaleId || (graph && graphOf(lane.scaleId) == graph)) {
            return lane;
        }
    }
    return std::nullopt;
}

std::optional<PlotView::Lane> PlotView::laneAt(double y) const
{
    if (y >= timeAxis().top()) {
        return std::nullopt;
    }
    for (const Lane &lane : lanes()) {
        if (y >= lane.legend.top() && y <= lane.graph.bottom()) {
            return lane;
        }
    }
    return std::nullopt;
}

std::optional<ValueRange> PlotView::visibleValues(const Lane &lane) const
{
    std::optional<ValueRange> range;
    for (const PlotSeries &item : lane.series) {
        if (const auto own = m_data.valueRange(item.id, endTime() - m_span, endTime())) {
            range = range ? ValueRange{std::min(range->low, own->low),
                                       std::max(range->high, own->high)}
                          : *own;
        }
    }
    return range;
}

ValueRange PlotView::visibleRange(const Lane &lane) const
{
    if (const auto fixed = fixedRange(lane.scaleId)) {
        return *fixed;
    }
    // A constant value gets a line in the middle; otherwise leave some space.
    const ValueRange view = visibleValues(lane).value_or(ValueRange{0, 1});
    const double margin = view.high > view.low ? (view.high - view.low) * 0.06
                                               : std::max(std::abs(view.high) * 0.05, 0.5);
    return {view.low - margin, view.high + margin};
}

void PlotView::updateMinimumHeight()
{
    const int count
        = m_separate && !m_onlyGraph ? std::max(static_cast<int>(m_graphs.size()), 1) : 1;
    setMinimumHeight(count * (LegendHeight + MinLaneHeight + LaneGap) + AxisHeight);
}

QRect PlotView::plotArea() const
{
    return rect().adjusted(LeftMargin, 0, -RightMargin - m_levelSpace, 0);
}

QRect PlotView::timeAxis() const
{
    // In a scroll area, only a part of this widget may be visible.
    const int bottom
        = isWindow() ? height() : std::min(height(), parentWidget()->height() - y());
    const QRect area = plotArea();
    return QRect(area.left(), bottom - AxisHeight, area.width(), AxisHeight);
}

double PlotView::timeAt(double x) const
{
    const QRect area = plotArea();
    return endTime() - m_span * (area.right() - x) / std::max(area.width() - 1, 1);
}

double PlotView::xOf(double time) const
{
    const QRect area = plotArea();
    return area.right() - (endTime() - time) / m_span * (area.width() - 1);
}

double PlotView::yOf(const QRect &rect, ValueRange range, double value)
{
    return rect.bottom() - (value - range.low) / (range.high - range.low) * (rect.height() - 1);
}

void PlotView::setEnd(double time)
{
    const std::optional<double> last = m_data.lastTime();
    if (!last || time >= *last) {
        setFollowing(true);
        return;
    }
    // Leave something to see when dragging past the beginning.
    const bool wasFollowing = isFollowing();
    if (wasFollowing) {
        convertLines();
    }
    m_fixedEnd = std::max(time, std::min(m_data.origin() + m_span / 10, *last));
    if (wasFollowing) {
        emit followingChanged(false);
    }
    refresh();
}

void PlotView::setMeasuring(bool measuring)
{
    if (measuring == isMeasuring()) {
        return;
    }
    if (measuring) {
        m_lines.emplace();
        setLineTime(0, endTime() - m_span * 0.75);
        setLineTime(1, endTime() - m_span * 0.25);
    } else {
        m_lines.reset();
        m_measuresLevels = false;
        m_levels.clear();
    }
    refresh();
}

std::array<double, 2> PlotView::lineTimes() const
{
    if (!m_lines) {
        return {};
    }
    const double end = endTime();
    return isFollowing() ? std::array{end - (*m_lines)[0], end - (*m_lines)[1]} : *m_lines;
}

void PlotView::setLineTime(std::size_t line, double time)
{
    if (m_lines) {
        m_lines->at(line) = isFollowing() ? endTime() - time : time;
        emit linesMoved();
        refresh();
    }
}

void PlotView::setMeasuringLevels(bool measuring)
{
    m_measuresLevels = measuring && m_lines;
    m_levels.clear();
    updateGraphs();
    addMissingLevels(true);
    emit linesMoved();
    refresh();
}

const PlotView::Levels *PlotView::findLevels(int scaleId) const
{
    const auto graph = graphOf(scaleId);
    const auto it = std::find_if(m_levels.begin(), m_levels.end(), [&](const Levels &levels) {
        return levels.scaleId == scaleId || (graph && graphOf(levels.scaleId) == graph);
    });
    return it != m_levels.end() ? &*it : nullptr;
}

const PlotView::Levels *PlotView::levelsOf(const Lane &lane) const
{
    const Levels *levels = findLevels(lane.scaleId);
    return levels && !levels->isHidden ? levels : nullptr;
}

PlotView::Levels PlotView::initialLevels(const Lane &lane) const
{
    const ValueRange range = visibleRange(lane);
    ValueRange start = visibleValues(lane).value_or(range);
    start = {std::clamp(start.low, range.low, range.high),
             std::clamp(start.high, range.low, range.high)};
    if (start.low == start.high) {
        const double quarter = (range.high - range.low) / 4;
        start = {range.low + quarter, range.high - quarter};
    }
    return {.scaleId = lane.scaleId, .values = {start.high, start.low}};
}

void PlotView::addMissingLevels(bool now)
{
    if (!m_measuresLevels) {
        return;
    }
    const double enough = endTime() - std::min(m_span / 2, 1.0);
    for (const Lane &lane : lanes()) {
        if (findLevels(lane.scaleId)) {
            continue;
        }
        const bool isReady = std::any_of(
            lane.series.begin(), lane.series.end(), [&](const PlotSeries &item) {
                const std::span<const PlotPoint> points = m_data.points(item.id);
                return !points.empty() && (now || points.front().time <= enough);
            });
        if (isReady && visibleValues(lane)) {
            m_levels.push_back(initialLevels(lane));
        }
    }
}

std::optional<std::array<double, 2>> PlotView::levels(int scaleId) const
{
    const Levels *levels = findLevels(scaleId);
    return levels && !levels->isHidden ? std::optional(levels->values) : std::nullopt;
}

void PlotView::setLevel(int scaleId, std::size_t line, double value)
{
    if (const Levels *levels = findLevels(scaleId)) {
        m_levels[static_cast<std::size_t>(levels - m_levels.data())].values.at(line) = value;
        refresh();
    }
}

void PlotView::setLevelsHidden(int scaleId, bool hidden)
{
    if (const Levels *levels = findLevels(scaleId)) {
        const auto position = levels - m_levels.data();
        if (hidden) {
            m_levels[static_cast<std::size_t>(position)].isHidden = true;
        } else {
            m_levels.erase(m_levels.begin() + position);
            addMissingLevels(true);
        }
        refresh();
    }
}

PlotView::LevelTexts PlotView::levelTexts(const Lane &lane, const Levels &levels) const
{
    // As exact as the picture.
    const ValueRange range = visibleRange(lane);
    const double step = (range.high - range.low) / std::max(lane.graph.height(), 1);
    return {.values = {tickText(levels.values[0], step), tickText(levels.values[1], step)},
            .difference = tr("\u0394Y %1").arg(
                tickText(std::abs(levels.values[0] - levels.values[1]), step))};
}

void PlotView::updateLevelSpace()
{
    int width = 0;
    for (const Lane &lane : lanes()) {
        if (const Levels *levels = levelsOf(lane)) {
            const LevelTexts texts = levelTexts(lane, *levels);
            for (const QString &text :
                 {texts.values[0], texts.values[1], texts.difference,
                  QStringLiteral("\u0394Y -0.0000")}) { // for most values
                width = std::max(width, fontMetrics().horizontalAdvance(text) + 12);
            }
        }
    }
    // It does not become narrower, so that the graphs do not jump with the values.
    m_levelSpace = width > 0 ? std::max(m_levelSpace, width + 3) : 0;
}

std::array<QRect, 2> PlotView::levelLabels(const Lane &lane, const Levels &levels) const
{
    // As the labels of the times: on the outer sides.
    const std::array<double, 2> &values = levels.values;
    const std::size_t upper = values[0] >= values[1] ? 0 : 1;
    const std::size_t lower = 1 - upper;
    const QRect &rect = lane.graph;
    const ValueRange range = visibleRange(lane);
    const auto clamped = [](double y, int low, int high) {
        return static_cast<int>(std::clamp(y, double(low), double(std::max(low, high))));
    };
    const int border = rect.bottom() + 1;
    const int upperY = clamped(std::round(yOf(rect, range, values[upper])) - LineLabelHeight,
                               rect.top(), border - 2 * LineLabelHeight);
    const int lowerY = clamped(std::round(yOf(rect, range, values[lower])),
                               upperY + LineLabelHeight, border - LineLabelHeight);
    const int x = rect.left() - LevelLabelWidth - 1;
    std::array<QRect, 2> result;
    result[upper] = QRect(x, upperY, LevelLabelWidth, LineLabelHeight);
    result[lower] = QRect(x, lowerY, LevelLabelWidth, LineLabelHeight);
    return result;
}

std::optional<PlotView::LevelAt> PlotView::levelAt(QPoint position) const
{
    const auto lane = laneAt(position.y());
    const Levels *levels = lane ? levelsOf(*lane) : nullptr;
    if (!levels) {
        return std::nullopt;
    }
    const std::array<QRect, 2> labels = levelLabels(*lane, *levels);
    for (std::size_t i = 0; i < labels.size(); ++i) {
        // The value at the other end can be taken, too.
        QRect value = labels[i];
        value.setLeft(lane->graph.right() + 1);
        value.setWidth(m_levelSpace);
        if (labels[i].contains(position) || value.contains(position)) {
            return LevelAt{lane->scaleId, i};
        }
    }
    if (!lane->graph.contains(position)) {
        return std::nullopt;
    }
    const ValueRange range = visibleRange(*lane);
    const double first = std::abs(yOf(lane->graph, range, levels->values[0]) - position.y());
    const double second = std::abs(yOf(lane->graph, range, levels->values[1]) - position.y());
    if (std::min(first, second) > LineGrabDistance) {
        return std::nullopt;
    }
    return LevelAt{lane->scaleId, first <= second ? 0u : 1u};
}

void PlotView::setTimeTexts(const TimeTexts &texts)
{
    if (texts != m_timeTexts) {
        m_timeTexts = texts;
        refresh();
    }
}

void PlotView::convertLines()
{
    if (m_lines) {
        // The same calculation in both directions.
        for (double &line : *m_lines) {
            line = endTime() - line;
        }
    }
}

QString PlotView::lineLabelText(std::size_t line) const
{
    const QString letter = line == 0 ? tr("A") : tr("B");
    const QString &time = m_timeTexts.times[line];
    return time.isEmpty() ? letter : letter + QStringLiteral("  ") + time;
}

std::array<QRect, 2> PlotView::lineLabels() const
{
    const auto widthOf = [this](std::size_t line) {
        return std::max(fontMetrics().horizontalAdvance(lineLabelText(line)) + 10, LineLabelWidth);
    };
    const std::array<double, 2> times = lineTimes();
    const std::size_t left = times[0] <= times[1] ? 0 : 1;
    const std::size_t right = 1 - left;
    const QRect area = plotArea();
    const QRect axis = timeAxis();
    // The labels are on the outer sides, so they do not cover each other.
    const auto clamped = [&](double x, int low, int high) {
        return static_cast<int>(std::clamp(x, double(low), double(std::max(low, high))));
    };
    const int border = area.right() + 1;
    const int leftWidth = widthOf(left);
    const int rightWidth = widthOf(right);
    const int leftX = clamped(std::round(xOf(times[left])) - leftWidth, area.left(),
                              border - leftWidth - rightWidth);
    const int rightX = clamped(std::round(xOf(times[right])), leftX + leftWidth,
                               border - rightWidth);
    std::array<QRect, 2> result;
    result[left] = QRect(leftX, axis.top() + 2, leftWidth, axis.height() - 4);
    result[right] = QRect(rightX, axis.top() + 2, rightWidth, axis.height() - 4);
    return result;
}

std::optional<std::size_t> PlotView::lineAt(QPoint position) const
{
    if (!m_lines || m_data.series().empty()) {
        return std::nullopt;
    }
    const std::array<QRect, 2> labels = lineLabels();
    for (std::size_t i = 0; i < labels.size(); ++i) {
        if (labels[i].contains(position)) {
            return i;
        }
    }
    const QRect area = plotArea();
    if (position.x() < area.left() || position.x() > area.right()) {
        return std::nullopt;
    }
    const std::array<double, 2> times = lineTimes();
    const double a = std::abs(xOf(times[0]) - position.x());
    const double b = std::abs(xOf(times[1]) - position.x());
    if (std::min(a, b) > LineGrabDistance) {
        return std::nullopt;
    }
    return a <= b ? 0 : 1;
}

void PlotView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), Background);

    updateGraphs();
    const std::vector<Lane> graphs = lanes();
    if (graphs.empty()) {
        return;
    }
    for (const Lane &lane : graphs) {
        drawLane(painter, lane);
        drawLegend(painter, lane);
    }
    const QRect axis = timeAxis();
    painter.fillRect(0, axis.top(), width(), height() - axis.top(), Background);
    drawTimeAxis(painter, axis);
}

void PlotView::drawLane(QPainter &painter, const Lane &lane)
{
    const QRect &rect = lane.graph;
    const double end = endTime();
    const double start = end - m_span;
    const ValueRange view = visibleRange(lane);
    const double height = view.high - view.low;

    painter.setRenderHint(QPainter::Antialiasing, false);
    const Levels *levels = levelsOf(lane);
    const std::array<QRect, 2> labels
        = levels ? levelLabels(lane, *levels) : std::array<QRect, 2>{};
    const double step = niceStep(height, std::max(rect.height() / 24, 3));
    for (double tick = std::ceil(view.low / step) * step; tick <= view.high; tick += step) {
        const int y = qRound(yOf(rect, view, tick));
        painter.setPen(Grid);
        painter.drawLine(rect.left(), y, rect.right(), y);
        const QRect box(0, y - 10, LeftMargin - 6, 20);
        // Not half covered by the letter of a measuring line.
        if (std::none_of(labels.begin(), labels.end(), [&](const QRect &label) {
                return label.intersects(box.adjusted(0, 4, 0, -4));
            })) {
            painter.setPen(theme::DimText);
            painter.drawText(box, Qt::AlignRight | Qt::AlignVCenter, tickText(tick, step));
        }
        if (tick + step == tick) {
            break; // the numbers are too large for such a small step
        }
    }
    const double timeStep = niceStep(m_span, rect.width() / 100);
    const double origin = m_data.origin();
    for (double tick = std::ceil((start - origin) / timeStep) * timeStep; tick <= end - origin;
         tick += timeStep) {
        const int x = qRound(xOf(origin + tick));
        painter.setPen(Grid);
        painter.drawLine(x, rect.top(), x, rect.bottom());
    }

    painter.save();
    painter.setClipRect(rect);
    painter.setRenderHint(QPainter::Antialiasing);
    // Interrupted lines come later, so that a line below shows in the gaps; the
    // highlighted one is on top.
    std::vector<PlotSeries> series = lane.series;
    const auto isHighlighted = [this](const PlotSeries &item) { return item.id == m_highlighted; };
    std::stable_sort(series.begin(), series.end(),
                     [&](const PlotSeries &a, const PlotSeries &b) {
                         return std::pair(isHighlighted(a), a.style.line)
                             < std::pair(isHighlighted(b), b.style.line);
                     });
    if (std::any_of(series.begin(), series.end(), isHighlighted)) {
        for (PlotSeries &item : series) {
            item.style.color.setAlpha(isHighlighted(item) ? 255 : DimmedAlpha);
        }
    }
    for (const PlotSeries &item : series) {
        drawLine(painter, item, rect, view, isHighlighted(item));
    }
    for (const PlotSeries &item : series) {
        drawMarkers(painter, item, rect, view);
    }
    if (m_lines) {
        drawMeasuredTime(painter, rect);
    }
    painter.restore();
    if (levels) {
        drawLevels(painter, lane, *levels);
    }

    if (m_cursorX) {
        painter.setPen(Cursor);
        painter.drawLine(*m_cursorX, rect.top(), *m_cursorX, rect.bottom());
    }
}

void PlotView::drawLine(QPainter &painter, const PlotSeries &series, const QRect &rect,
                        ValueRange range, bool isHighlighted)
{
    const double end = endTime();
    double start = end - m_span;
    if (series.style.line != PlotStyle::Line::Solid) {
        // Dashes are counted from the first point. Starting at a round time
        // keeps them from moving along the line with every new sample.
        const double step = m_span / 4;
        start = std::floor(start / step) * step;
    }
    const double width = isHighlighted ? HighlightWidth : LineWidth;
    const auto points = m_data.pointsBetween(series.id, start, end);
    // Draw the parts between interruptions one by one.
    for (std::size_t first = 0; first < points.size();) {
        std::size_t last = first;
        while (last < points.size() && !std::isnan(points[last].value)) {
            ++last;
        }
        const auto part = points.subspan(first, last - first);
        first = last + 1;
        if (part.empty()) {
            continue;
        }
        const QPolygonF line = outline(part, rect, range);
        if (line.size() == 1) {
            painter.setPen(QPen(series.style.color, width));
            painter.drawPoint(line.first());
            continue;
        }
        plotstyle::drawLine(painter, series.style, width, line);
    }
}

// At fixed distances instead of at each sample, and for each variable at other
// times, so that the markers of equal lines are beside each other.
void PlotView::drawMarkers(QPainter &painter, const PlotSeries &series, const QRect &rect,
                           ValueRange range)
{
    if (series.style.marker == PlotStyle::Marker::None) {
        return;
    }
    const std::vector<PlotSeries> &all = m_data.series();
    const auto position = std::find_if(all.begin(), all.end(), [&](const PlotSeries &item) {
        return item.id == series.id;
    });
    const double part = static_cast<double>(position - all.begin()) * 0.382;
    const double end = endTime();
    const double start = end - m_span;
    const double step = m_span * MarkerDistance / std::max(rect.width(), 1);
    const double offset = (part - std::floor(part)) * step;
    const auto points = m_data.pointsBetween(series.id, start, end);
    for (double time = std::ceil((start - offset) / step) * step + offset; time <= end;
         time += step) {
        const auto next
            = std::lower_bound(points.begin(), points.end(), time,
                               [](const PlotPoint &point, double t) { return point.time < t; });
        if (next == points.end() || next == points.begin()) {
            continue;
        }
        const PlotPoint &a = *(next - 1);
        const PlotPoint &b = *next;
        const double value
            = a.value + (b.value - a.value) * (time - a.time) / (b.time - a.time);
        if (std::isnan(value) || value < range.low || value > range.high) {
            continue;
        }
        const PlotPoint point{time, value};
        plotstyle::drawMarker(painter, series.style, outline({&point, 1}, rect, range).first());
    }
}

// With many samples per pixel, only the smallest and largest value of each
// pixel are drawn. That looks the same, short spikes included.
QPolygonF PlotView::outline(std::span<const PlotPoint> points, const QRect &rect,
                            ValueRange range) const
{
    // Values far outside of a fixed range would be too large for the painter.
    constexpr double Outside = 1e5;
    const auto yOf = [&](double value) {
        const double y
            = rect.bottom() - (value - range.low) / (range.high - range.low) * (rect.height() - 1);
        return std::clamp(y, -Outside, Outside);
    };
    // As xOf(), but calculated once for all points.
    const double x0 = xOf(0);
    const double perSecond = xOf(1) - x0;
    const auto xAt = [&](double time) { return x0 + time * perSecond; };
    QPolygonF result;
    const bool reduce = points.size() > 4 * static_cast<std::size_t>(std::max(rect.width(), 1));
    if (!reduce) {
        result.reserve(static_cast<qsizetype>(points.size()));
        for (const PlotPoint &point : points) {
            result.append({xAt(point.time), yOf(point.value)});
        }
        return result;
    }
    for (std::size_t i = 0; i < points.size();) {
        const int x = static_cast<int>(xAt(points[i].time));
        std::size_t low = i;
        std::size_t high = i;
        for (; i < points.size() && static_cast<int>(xAt(points[i].time)) == x; ++i) {
            low = points[i].value < points[low].value ? i : low;
            high = points[i].value > points[high].value ? i : high;
        }
        result.append({double(x), yOf(points[std::min(low, high)].value)});
        result.append({double(x), yOf(points[std::max(low, high)].value)});
    }
    return result;
}

std::vector<PlotView::LegendItem> PlotView::legendItems(const Lane &lane) const
{
    std::vector<LegendItem> items;
    const QRect &rect = lane.legend;
    // The value under the mouse, otherwise the one at the right border.
    const double time = m_cursorX ? timeAt(*m_cursorX) : endTime();
    int x = rect.left();
    for (const PlotSeries &item : lane.series) {
        const auto value = m_data.valueAt(item.id, time);
        const QString text = value
            ? QStringLiteral("%1 = %2").arg(item.name, PlotData::valueText(*value))
            : item.name;
        const int width = plotstyle::sampleSize(item.style).width() + 5
            + fontMetrics().horizontalAdvance(text) + 4;
        items.push_back({item, text, QRect(x, rect.top(), width, rect.height())});
        x += width + 21;
    }
    return items;
}

void PlotView::drawLegend(QPainter &painter, const Lane &lane)
{
    const QRect &rect = lane.legend;
    for (const LegendItem &item : legendItems(lane)) {
        QRect sample({0, 0}, plotstyle::sampleSize(item.series.style));
        sample.moveCenter(rect.center());
        sample.moveLeft(item.rect.left());
        plotstyle::drawSample(painter, item.series.style, sample);
        painter.setPen(theme::Text);
        painter.drawText(item.rect.adjusted(sample.width() + 5, 0, 0, 0), Qt::AlignVCenter,
                         item.text);
    }
    if (fixedRange(lane.scaleId)) {
        const QString text = tr("Fixed range");
        QRect box = rect;
        box.setLeft(rect.right() - painter.fontMetrics().horizontalAdvance(text) - 8);
        painter.fillRect(box, Background); // over a long legend
        painter.setPen(theme::Warning);
        painter.drawText(box, Qt::AlignRight | Qt::AlignVCenter, text);
    }
}

void PlotView::drawMeasuredTime(QPainter &painter, const QRect &rect)
{
    painter.setRenderHint(QPainter::Antialiasing, false);
    std::array<int, 2> x{};
    const std::array<double, 2> times = lineTimes();
    for (std::size_t i = 0; i < x.size(); ++i) {
        // Lines far outside would be too large for the painter.
        x[i] = static_cast<int>(
            std::clamp(std::round(xOf(times[i])), rect.left() - 10.0, rect.right() + 10.0));
    }
    painter.fillRect(QRect(QPoint(std::min(x[0], x[1]), rect.top()),
                           QPoint(std::max(x[0], x[1]), rect.bottom())),
                     MeasuredArea);
    for (std::size_t i = 0; i < x.size(); ++i) {
        painter.setPen(QPen(MeasuringLine, 1, i == 0 ? Qt::SolidLine : Qt::DashLine));
        painter.drawLine(x[i], rect.top(), x[i], rect.bottom());
    }
}

void PlotView::drawLevels(QPainter &painter, const Lane &lane, const Levels &levels)
{
    painter.setRenderHint(QPainter::Antialiasing, false);
    const std::array<QRect, 2> labels = levelLabels(lane, levels);
    const LevelTexts texts = levelTexts(lane, levels);
    const QRect &rect = lane.graph;
    const ValueRange range = visibleRange(lane);
    std::array<QRect, 2> boxes = labels;
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const double y = yOf(rect, range, levels.values[i]);
        const bool isVisible = y >= rect.top() - 0.5 && y <= rect.bottom() + 0.5;
        if (isVisible) {
            painter.setPen(QPen(MeasuringLine, 1, i == 0 ? Qt::SolidLine : Qt::DashLine));
            painter.drawLine(rect.left(), qRound(y), rect.right(), qRound(y));
        }
        drawLabel(painter, labels[i], i == 0 ? tr("Y1") : tr("Y2"), isVisible);
        // The value is beside the graph, so that it does not cover the latest samples.
        boxes[i].setLeft(rect.right() + 3);
        boxes[i].setWidth(m_levelSpace - 3);
        drawLabel(painter, boxes[i], texts.values[i], isVisible);
    }

    const QRect &upper = boxes[0].top() < boxes[1].top() ? boxes[0] : boxes[1];
    const QRect &lower = boxes[0].top() < boxes[1].top() ? boxes[1] : boxes[0];
    QRect box = lower;
    if (lower.top() - upper.bottom() > LineLabelHeight) {
        box.moveCenter({box.center().x(), (upper.top() + lower.bottom()) / 2});
    } else if (rect.bottom() - lower.bottom() >= upper.top() - rect.top()) {
        box.moveTop(lower.bottom() + 1); // no space between them
    } else {
        box.moveBottom(upper.top() - 1);
    }
    drawBox(painter, box, texts.difference);
}

void PlotView::drawBox(QPainter &painter, const QRect &rect, const QString &text)
{
    painter.fillRect(rect, MeasuredBox);
    painter.setPen(Qt::white);
    painter.drawText(rect, Qt::AlignCenter, text);
}

void PlotView::drawLabel(QPainter &painter, const QRect &rect, const QString &text, bool isVisible)
{
    painter.fillRect(rect, isVisible ? MeasuringLine : Cursor);
    painter.setPen(isVisible ? Background : MeasuringLine);
    painter.drawText(rect, Qt::AlignCenter, text);
}

void PlotView::drawTimeAxis(QPainter &painter, const QRect &rect)
{
    const double origin = m_data.origin();
    const double end = endTime() - origin;
    const double step = niceStep(m_span, rect.width() / 100);
    const QString cursorText = m_cursorX
        ? tr("%1 s").arg(timeAt(*m_cursorX) - origin, 0, 'f', 3)
        : QString();
    QRect cursorBox;
    if (m_cursorX) {
        const int width = painter.fontMetrics().horizontalAdvance(cursorText) + 12;
        cursorBox = QRect(*m_cursorX - width / 2, rect.top() + 2, width, rect.height() - 4);
        cursorBox.moveLeft(std::clamp(cursorBox.left(), 0, std::max(this->width() - width, 0)));
    }
    const std::array<QRect, 2> labels = m_lines ? lineLabels() : std::array<QRect, 2>{};
    const QRect difference
        = m_lines ? timeDifferenceBox(painter.fontMetrics(), labels, cursorBox) : QRect();
    painter.setPen(theme::DimText);
    for (double tick = std::max(std::ceil((end - m_span) / step), 0.0) * step; tick <= end;
         tick += step) {
        const QString text = tr("%1 s").arg(tickText(tick, step));
        const QRect box(qRound(xOf(origin + tick)) - 45, rect.top(), 90, rect.height());
        // Not half covered by a measurement.
        const QRect used = painter.boundingRect(box, Qt::AlignCenter, text);
        if (!difference.intersects(used) && std::none_of(labels.begin(), labels.end(),
                         [&](const QRect &label) { return label.intersects(used); })) {
            painter.drawText(box, Qt::AlignCenter, text);
        }
    }
    if (m_lines) {
        const std::array<double, 2> times = lineTimes();
        const QRect area = plotArea();
        for (std::size_t i = 0; i < labels.size(); ++i) {
            const double x = xOf(times[i]);
            drawLabel(painter, labels[i], lineLabelText(i),
                      x >= area.left() - 0.5 && x <= area.right() + 0.5);
        }
        if (!difference.isEmpty()) {
            drawBox(painter, difference, m_timeTexts.difference);
        }
    }
    if (m_cursorX) {
        painter.fillRect(cursorBox, Cursor);
        painter.setPen(Qt::white);
        painter.drawText(cursorBox, Qt::AlignCenter, cursorText);
    }
}

QRect PlotView::timeDifferenceBox(const QFontMetrics &metrics, const std::array<QRect, 2> &labels,
                                  const QRect &cursorBox) const
{
    if (m_timeTexts.difference.isEmpty()) {
        return {};
    }
    const QRect &left = labels[0].left() < labels[1].left() ? labels[0] : labels[1];
    const QRect &right = labels[0].left() < labels[1].left() ? labels[1] : labels[0];
    const QRect area = plotArea();
    QRect box(0, left.top(), metrics.horizontalAdvance(m_timeTexts.difference) + 12, left.height());
    constexpr int Space = 2;
    // In the middle between the lines; beside the mouse if that is there; outside
    // if the lines are too close.
    for (const int x : {(left.right() + right.left() - box.width()) / 2,
                        cursorBox.left() - box.width() - Space, cursorBox.right() + 1 + Space,
                        right.right() + 1 + Space, left.left() - box.width() - Space}) {
        box.moveLeft(x);
        const bool isFree = !box.intersects(left) && !box.intersects(right)
            && !box.intersects(cursorBox);
        if (isFree && box.left() >= area.left() && box.right() <= area.right()) {
            return box;
        }
    }
    return {};
}

void PlotView::wheelEvent(QWheelEvent *event)
{
    const double steps = event->angleDelta().y() / 120.0;
    if (steps == 0) {
        event->ignore();
        return;
    }
    if (event->modifiers() & Qt::ControlModifier) {
        if (const auto lane = laneAt(event->position().y())) {
            // The value under the mouse stays where it is.
            const ValueRange range = visibleRange(*lane);
            const double part = std::clamp((lane->graph.bottom() - event->position().y())
                                               / std::max(lane->graph.height() - 1, 1),
                                           0.0, 1.0);
            const double size = range.high - range.low;
            const double newSize = size * std::pow(ZoomPerStep, -steps);
            const double low = range.low + part * (size - newSize);
            setFixedRange(lane->scaleId, ValueRange{low, low + newSize});
        }
        event->accept();
        return;
    }
    // Following, the right border stays; otherwise the time under the mouse.
    const double x = event->position().x();
    const double time = timeAt(x);
    setSpan(m_span * std::pow(ZoomPerStep, -steps));
    if (!isFollowing()) {
        m_fixedEnd = *m_fixedEnd + time - timeAt(x);
        setEnd(*m_fixedEnd);
    }
    emit zoomed();
    event->accept();
}

void PlotView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }
    m_drag = Drag::Time;
    m_dragStart = event->position().toPoint();
    m_dragEnd = endTime();
    // First the horizontal lines: the others go through all graphs and the time
    // axis, so they can be taken somewhere else.
    if (const auto level = levelAt(m_dragStart);
        level && !(event->modifiers() & Qt::ControlModifier)) {
        m_drag = Drag::Level;
        m_dragLine = level->line;
        m_dragScale = level->scaleId;
        const Lane lane = *laneAt(m_dragStart.y());
        const double offset = m_dragStart.y()
            - yOf(lane.graph, visibleRange(lane), levels(m_dragScale)->at(m_dragLine));
        m_dragOffset = std::abs(offset) <= LineLabelHeight ? offset : 0;
        return;
    }
    if (const auto line = lineAt(m_dragStart);
        line && !(event->modifiers() & Qt::ControlModifier)) {
        m_drag = Drag::Line;
        m_dragLine = *line;
        // A line outside of the visible time comes to the mouse.
        const double x = xOf(lineTimes()[*line]);
        const bool isVisible = x >= plotArea().left() - 0.5 && x <= plotArea().right() + 0.5;
        m_dragOffset = isVisible ? m_dragStart.x() - x : 0;
        return;
    }
    const bool onAxis = m_dragStart.x() < plotArea().left();
    if (onAxis || (event->modifiers() & Qt::ControlModifier)) {
        const auto lane = laneAt(m_dragStart.y());
        if (!lane) {
            m_drag = Drag::None;
            return;
        }
        m_drag = onAxis ? Drag::StretchValues : Drag::MoveValues;
        m_dragLane = *lane;
        m_dragRange = visibleRange(*lane);
    }
}

void PlotView::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint position = event->position().toPoint();
    const QPoint moved = position - m_dragStart;
    const QRect area = plotArea();
    const double size = m_dragRange.high - m_dragRange.low;
    switch (m_drag) {
    case Drag::None:
        if (levelAt(position) && !(event->modifiers() & Qt::ControlModifier)) {
            setCursor(Qt::SizeVerCursor);
        } else if (lineAt(position) && !(event->modifiers() & Qt::ControlModifier)) {
            setCursor(Qt::SizeHorCursor);
        } else if (position.x() < area.left() && laneAt(position.y())) {
            setCursor(Qt::SizeVerCursor);
        } else {
            unsetCursor();
        }
        m_highlighted.reset();
        if (const auto lane = laneAt(position.y())) {
            for (const LegendItem &item : legendItems(*lane)) {
                if (item.rect.contains(position)) {
                    m_highlighted = item.series.id;
                }
            }
        }
        break;
    case Drag::Time:
        if (moved.x() != 0) {
            setCursor(Qt::ClosedHandCursor);
            setEnd(m_dragEnd - moved.x() * m_span / std::max(area.width() - 1, 1));
        }
        break;
    case Drag::MoveValues:
        if (moved.y() != 0) {
            setCursor(Qt::ClosedHandCursor);
            const double shift = moved.y() * size / std::max(m_dragLane.graph.height() - 1, 1);
            setFixedRange(m_dragLane.scaleId,
                          ValueRange{m_dragRange.low + shift, m_dragRange.high + shift});
        }
        break;
    case Drag::StretchValues:
        if (moved.y() != 0) {
            // Around the middle; upwards makes the curve higher.
            const double middle = m_dragRange.low + size / 2;
            const double half = size / 2 * std::exp(moved.y() / StretchPixels);
            setFixedRange(m_dragLane.scaleId, ValueRange{middle - half, middle + half});
        }
        break;
    case Drag::Line:
        if (moved.x() != 0) {
            setLineTime(m_dragLine, timeAt(std::clamp(position.x() - m_dragOffset,
                                                      double(area.left()), double(area.right()))));
        }
        break;
    case Drag::Level:
        // Dragged into another graph, it stays in its own one.
        if (const auto lane = laneOf(m_dragScale); lane && moved.y() != 0) {
            const QRect &rect = lane->graph;
            const ValueRange range = visibleRange(*lane);
            const double y = std::clamp(position.y() - m_dragOffset, double(rect.top()),
                                        double(rect.bottom()));
            setLevel(m_dragScale, m_dragLine, range.low
                         + (rect.bottom() - y) / std::max(rect.height() - 1, 1)
                             * (range.high - range.low));
        }
        break;
    }
    m_cursorX = m_drag != Drag::Line && m_drag != Drag::Level && position.x() >= area.left() && position.x() <= area.right()
        ? std::optional(position.x())
        : std::nullopt;
    refresh();
}

void PlotView::mouseReleaseEvent(QMouseEvent *)
{
    m_drag = Drag::None;
    unsetCursor();
}

void PlotView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->position().x() >= plotArea().left()) {
        setFollowing(true);
    } else if (const auto lane = laneAt(event->position().y())) {
        setFixedRange(lane->scaleId, std::nullopt);
    }
}

void PlotView::leaveEvent(QEvent *)
{
    m_cursorX.reset();
    m_highlighted.reset();
    refresh();
}

void PlotView::contextMenuEvent(QContextMenuEvent *event)
{
    const auto lane = laneAt(event->pos().y());
    if (!lane) {
        return;
    }
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(tr("Fixed range..."), this,
                    [this, id = lane->scaleId, range = visibleRange(*lane)] {
                        askForRange(id, range);
                    });
    QAction *automatic = menu->addAction(tr("Automatic range"), this, [this, id = lane->scaleId] {
        setFixedRange(id, std::nullopt);
    });
    automatic->setEnabled(fixedRange(lane->scaleId).has_value());
    if (const Levels *levels = findLevels(lane->scaleId)) {
        menu->addAction(levels->isHidden ? tr("Show value lines here")
                                         : tr("Hide value lines here"),
                        this, [this, id = lane->scaleId, hidden = levels->isHidden] {
                            setLevelsHidden(id, !hidden);
                        });
    }

    if (m_separate) {
        menu->addSeparator();
        if (m_onlyGraph) {
            menu->addAction(tr("Show all graphs"), this, &PlotView::showAllGraphs);
        } else {
            menu->addAction(tr("Show only this graph"), this,
                            [this, id = lane->scaleId] { showOnlyGraph(id); })
                ->setEnabled(m_graphs.size() > 1);
        }
        QMenu *join = menu->addMenu(tr("Show together with"));
        for (const Lane &other : lanes()) {
            if (other.scaleId != lane->scaleId) {
                QStringList names;
                for (const PlotSeries &item : other.series) {
                    names.append(item.name);
                }
                join->addAction(names.join(QStringLiteral(", ")), this,
                                [this, id = lane->scaleId, target = other.scaleId] {
                                    joinGraphs(id, target);
                                });
            }
        }
        join->setEnabled(!join->isEmpty());
        QMenu *split = menu->addMenu(tr("Own graph for"));
        for (const PlotSeries &item : lane->series) {
            split->addAction(item.name, this, [this, id = item.id] { splitGraph(id); });
        }
        split->setEnabled(lane->series.size() > 1);
    }
    menu->popup(event->globalPos());
}

void PlotView::askForRange(int scaleId, ValueRange current)
{
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("rangeDialog"));
    dialog->setWindowTitle(tr("Fixed range"));
    auto *high = new QLineEdit(QString::number(current.high, 'g', 10));
    high->setObjectName(QStringLiteral("high"));
    auto *low = new QLineEdit(QString::number(current.low, 'g', 10));
    low->setObjectName(QStringLiteral("low"));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto *layout = new QFormLayout(dialog);
    layout->addRow(tr("Highest value"), high);
    layout->addRow(tr("Lowest value"), low);
    layout->addRow(buttons);

    const auto entered = [low, high]() -> std::optional<ValueRange> {
        bool lowOk = false;
        bool highOk = false;
        const ValueRange range{low->text().toDouble(&lowOk), high->text().toDouble(&highOk)};
        return lowOk && highOk && isDrawable(range) ? std::optional(range) : std::nullopt;
    };
    const auto check = [buttons, entered] {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(entered().has_value());
    };
    connect(low, &QLineEdit::textChanged, dialog, check);
    connect(high, &QLineEdit::textChanged, dialog, check);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(dialog, &QDialog::accepted, this,
            [this, scaleId, entered] { setFixedRange(scaleId, entered()); });
    check();
    high->selectAll();
    dialog->open();
}
