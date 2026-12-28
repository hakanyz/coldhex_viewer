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
constexpr QColor MeasuredTime(0xFF, 0xFF, 0xFF, 16);

constexpr int LineLabelWidth = 18;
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
    refresh();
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
        if (old) {
            newIndex[*old] = graphs.size();
            graph.fixedRange = m_graphs[*old].fixedRange;
        }
        graphs.push_back(std::move(graph));
    }
    m_graphs = std::move(graphs);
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

ValueRange PlotView::visibleRange(const Lane &lane) const
{
    if (const auto fixed = fixedRange(lane.scaleId)) {
        return *fixed;
    }
    std::optional<ValueRange> range;
    for (const PlotSeries &item : lane.series) {
        if (const auto own = m_data.valueRange(item.id, endTime() - m_span, endTime())) {
            range = range ? ValueRange{std::min(range->low, own->low),
                                       std::max(range->high, own->high)}
                          : *own;
        }
    }
    // A constant value gets a line in the middle; otherwise leave some space.
    const ValueRange view = range.value_or(ValueRange{0, 1});
    const double margin = view.high > view.low ? (view.high - view.low) * 0.06
                                               : std::max(std::abs(view.high) * 0.05, 0.5);
    return {view.low - margin, view.high + margin};
}

void PlotView::updateMinimumHeight()
{
    const int count = m_separate ? std::max(static_cast<int>(m_graphs.size()), 1) : 1;
    setMinimumHeight(count * (LegendHeight + MinLaneHeight + LaneGap) + AxisHeight);
}

QRect PlotView::plotArea() const
{
    return rect().adjusted(LeftMargin, 0, -RightMargin, 0);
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

void PlotView::convertLines()
{
    if (m_lines) {
        // The same calculation in both directions.
        for (double &line : *m_lines) {
            line = endTime() - line;
        }
    }
}

std::array<QRect, 2> PlotView::lineLabels() const
{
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
    const int leftX = clamped(std::round(xOf(times[left])) - LineLabelWidth, area.left(),
                              border - 2 * LineLabelWidth);
    const int rightX = clamped(std::round(xOf(times[right])), leftX + LineLabelWidth,
                               border - LineLabelWidth);
    std::array<QRect, 2> result;
    result[left] = QRect(leftX, axis.top() + 2, LineLabelWidth, axis.height() - 4);
    result[right] = QRect(rightX, axis.top() + 2, LineLabelWidth, axis.height() - 4);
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
    if (m_lines) {
        drawLineLabels(painter);
    }
}

void PlotView::drawLane(QPainter &painter, const Lane &lane)
{
    const QRect &rect = lane.graph;
    const double end = endTime();
    const double start = end - m_span;
    const ValueRange view = visibleRange(lane);
    const double height = view.high - view.low;

    painter.setRenderHint(QPainter::Antialiasing, false);
    const double step = niceStep(height, std::max(rect.height() / 24, 3));
    for (double tick = std::ceil(view.low / step) * step; tick <= view.high; tick += step) {
        const int y = qRound(rect.bottom() - (tick - view.low) / height * (rect.height() - 1));
        painter.setPen(Grid);
        painter.drawLine(rect.left(), y, rect.right(), y);
        painter.setPen(theme::DimText);
        painter.drawText(QRect(0, y - 10, LeftMargin - 6, 20), Qt::AlignRight | Qt::AlignVCenter,
                         tickText(tick, step));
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
                     MeasuredTime);
    for (std::size_t i = 0; i < x.size(); ++i) {
        painter.setPen(QPen(MeasuringLine, 1, i == 0 ? Qt::SolidLine : Qt::DashLine));
        painter.drawLine(x[i], rect.top(), x[i], rect.bottom());
    }
}

void PlotView::drawLineLabels(QPainter &painter)
{
    const std::array<QRect, 2> labels = lineLabels();
    const std::array<double, 2> times = lineTimes();
    const QRect area = plotArea();
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const double x = xOf(times[i]);
        const bool isVisible = x >= area.left() - 0.5 && x <= area.right() + 0.5;
        painter.fillRect(labels[i], isVisible ? MeasuringLine : Cursor);
        painter.setPen(isVisible ? Background : MeasuringLine);
        painter.drawText(labels[i], Qt::AlignCenter, i == 0 ? tr("A") : tr("B"));
    }
}

void PlotView::drawTimeAxis(QPainter &painter, const QRect &rect)
{
    const double origin = m_data.origin();
    const double end = endTime() - origin;
    const double step = niceStep(m_span, rect.width() / 100);
    const std::array<QRect, 2> labels = m_lines ? lineLabels() : std::array<QRect, 2>{};
    painter.setPen(theme::DimText);
    for (double tick = std::max(std::ceil((end - m_span) / step), 0.0) * step; tick <= end;
         tick += step) {
        const QString text = tr("%1 s").arg(tickText(tick, step));
        const QRect box(qRound(xOf(origin + tick)) - 45, rect.top(), 90, rect.height());
        // Not half covered by the letter of a measuring line.
        const QRect used = painter.boundingRect(box, Qt::AlignCenter, text);
        if (std::none_of(labels.begin(), labels.end(),
                         [&](const QRect &label) { return label.intersects(used); })) {
            painter.drawText(box, Qt::AlignCenter, text);
        }
    }
    if (m_cursorX) {
        const QString text = tr("%1 s").arg(timeAt(*m_cursorX) - origin, 0, 'f', 3);
        const int width = painter.fontMetrics().horizontalAdvance(text) + 12;
        QRect box(*m_cursorX - width / 2, rect.top() + 2, width, rect.height() - 4);
        box.moveLeft(std::clamp(box.left(), 0, std::max(this->width() - width, 0)));
        painter.fillRect(box, Cursor);
        painter.setPen(Qt::white);
        painter.drawText(box, Qt::AlignCenter, text);
    }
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
    if (const auto line = lineAt(m_dragStart);
        line && !(event->modifiers() & Qt::ControlModifier)) {
        m_drag = Drag::Line;
        m_dragLine = *line;
        // A line outside of the visible time comes to the mouse.
        const double offset = m_dragStart.x() - xOf(lineTimes()[*line]);
        m_dragOffset = std::abs(offset) <= LineLabelWidth ? offset : 0;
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
        if (lineAt(position) && !(event->modifiers() & Qt::ControlModifier)) {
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
    }
    m_cursorX = m_drag != Drag::Line && position.x() >= area.left() && position.x() <= area.right()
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

    if (m_separate) {
        menu->addSeparator();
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
