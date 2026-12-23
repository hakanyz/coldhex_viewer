#include "ui/PlotView.h"

#include "ui/Theme.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace {

constexpr int RefreshInterval = 33; // milliseconds, about 30 pictures per second

constexpr double MinSpan = 0.05;
constexpr double MaxSpan = 3600;
constexpr double ZoomPerStep = 1.25;

constexpr int LeftMargin = 76;
constexpr int RightMargin = 14;
constexpr int LegendHeight = 22;
constexpr int AxisHeight = 22;
constexpr int LaneGap = 6;
constexpr int MinLaneHeight = 60;

constexpr QColor Background(0x18, 0x19, 0x1B);
constexpr QColor Grid(0x2E, 0x30, 0x34);
constexpr QColor Cursor(0x6B, 0x6E, 0x73);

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
    if (std::abs(value) >= 1e7) {
        return QString::number(value, 'g', 6);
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
}

void PlotView::refresh()
{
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

double PlotView::endTime() const
{
    return m_fixedEnd.value_or(m_data.lastTime().value_or(0));
}

std::vector<std::vector<PlotSeries>> PlotView::lanes() const
{
    if (!m_separate) {
        return {m_data.series()};
    }
    std::vector<std::vector<PlotSeries>> result;
    for (const PlotSeries &series : m_data.series()) {
        result.push_back({series});
    }
    return result;
}

void PlotView::updateMinimumHeight()
{
    const int count = m_separate ? std::max(static_cast<int>(m_data.series().size()), 1) : 1;
    setMinimumHeight(count * (LegendHeight + MinLaneHeight + LaneGap) + AxisHeight);
}

QRect PlotView::plotArea() const
{
    return rect().adjusted(LeftMargin, 0, -RightMargin, 0);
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
    m_fixedEnd = std::max(time, std::min(m_data.origin() + m_span / 10, *last));
    if (wasFollowing) {
        emit followingChanged(false);
    }
    refresh();
}

void PlotView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), Background);

    const auto graphs = lanes();
    if (graphs.empty() || graphs.front().empty()) {
        return;
    }
    const int count = static_cast<int>(graphs.size());
    const int laneHeight = (height() - AxisHeight) / count;
    for (int i = 0; i < count; ++i) {
        const QRect lane(plotArea().left(), i * laneHeight, plotArea().width(), laneHeight);
        drawLane(painter, lane.adjusted(0, LegendHeight, 0, -LaneGap), graphs[i]);
        drawLegend(painter, QRect(lane.left(), lane.top(), lane.width(), LegendHeight), graphs[i]);
    }
    drawTimeAxis(painter, plotArea().adjusted(0, height() - AxisHeight, 0, 0));
}

void PlotView::drawLane(QPainter &painter, const QRect &rect, const std::vector<PlotSeries> &series)
{
    const double end = endTime();
    const double start = end - m_span;

    std::optional<ValueRange> range;
    for (const PlotSeries &item : series) {
        if (const auto own = m_data.valueRange(item.id, start, end)) {
            range = range ? ValueRange{std::min(range->low, own->low),
                                       std::max(range->high, own->high)}
                          : *own;
        }
    }
    // A constant value gets a line in the middle; otherwise leave some space.
    ValueRange view = range.value_or(ValueRange{0, 1});
    const double margin = view.high > view.low ? (view.high - view.low) * 0.06
                                               : std::max(std::abs(view.high) * 0.05, 0.5);
    view = {view.low - margin, view.high + margin};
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
    for (const PlotSeries &item : series) {
        painter.setPen(QPen(item.color, 1.6));
        const auto points = m_data.pointsBetween(item.id, start, end);
        // Draw the parts between interruptions one by one.
        for (std::size_t first = 0; first < points.size();) {
            std::size_t last = first;
            while (last < points.size() && !std::isnan(points[last].value)) {
                ++last;
            }
            const auto part = points.subspan(first, last - first);
            if (part.size() == 1) {
                painter.drawPoint(outline(part, rect, view).first());
            } else if (!part.empty()) {
                painter.drawPolyline(outline(part, rect, view));
            }
            first = last + 1;
        }
    }
    painter.restore();

    if (m_cursorX) {
        painter.setPen(Cursor);
        painter.drawLine(*m_cursorX, rect.top(), *m_cursorX, rect.bottom());
    }
}

// With many samples per pixel, only the smallest and largest value of each
// pixel are drawn. That looks the same, short spikes included.
QPolygonF PlotView::outline(std::span<const PlotPoint> points, const QRect &rect,
                            ValueRange range) const
{
    const auto yOf = [&](double value) {
        return rect.bottom() - (value - range.low) / (range.high - range.low) * (rect.height() - 1);
    };
    QPolygonF result;
    const bool reduce = points.size() > 4 * static_cast<std::size_t>(std::max(rect.width(), 1));
    if (!reduce) {
        result.reserve(static_cast<qsizetype>(points.size()));
        for (const PlotPoint &point : points) {
            result.append({xOf(point.time), yOf(point.value)});
        }
        return result;
    }
    for (std::size_t i = 0; i < points.size();) {
        const int x = static_cast<int>(xOf(points[i].time));
        std::size_t low = i;
        std::size_t high = i;
        for (; i < points.size() && static_cast<int>(xOf(points[i].time)) == x; ++i) {
            low = points[i].value < points[low].value ? i : low;
            high = points[i].value > points[high].value ? i : high;
        }
        result.append({double(x), yOf(points[std::min(low, high)].value)});
        result.append({double(x), yOf(points[std::max(low, high)].value)});
    }
    return result;
}

void PlotView::drawLegend(QPainter &painter, const QRect &rect,
                          const std::vector<PlotSeries> &series)
{
    // The value under the mouse, otherwise the one at the right border.
    const double time = m_cursorX ? timeAt(*m_cursorX) : endTime();
    int x = rect.left();
    for (const PlotSeries &item : series) {
        const auto value = m_data.valueAt(item.id, time);
        const QString text = value ? QStringLiteral("%1 = %2").arg(item.name).arg(*value, 0, 'g', 7)
                                   : item.name;
        const int width = painter.fontMetrics().horizontalAdvance(text);
        painter.fillRect(QRect(x, rect.center().y() - 4, 10, 10), item.color);
        painter.setPen(theme::Text);
        painter.drawText(QRect(x + 15, rect.top(), width + 4, rect.height()), Qt::AlignVCenter,
                         text);
        x += width + 40;
    }
}

void PlotView::drawTimeAxis(QPainter &painter, const QRect &rect)
{
    const double origin = m_data.origin();
    const double end = endTime() - origin;
    const double step = niceStep(m_span, rect.width() / 100);
    painter.setPen(theme::DimText);
    for (double tick = std::max(std::ceil((end - m_span) / step), 0.0) * step; tick <= end;
         tick += step) {
        painter.drawText(QRect(qRound(xOf(origin + tick)) - 45, rect.top(), 90, rect.height()),
                         Qt::AlignCenter, tr("%1 s").arg(tickText(tick, step)));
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
    if (event->button() == Qt::LeftButton) {
        m_dragging = true;
        m_dragX = qRound(event->position().x());
        m_dragEnd = endTime();
    }
}

void PlotView::mouseMoveEvent(QMouseEvent *event)
{
    const int x = qRound(event->position().x());
    if (m_dragging && x != m_dragX) {
        setCursor(Qt::ClosedHandCursor);
        setEnd(m_dragEnd - (x - m_dragX) * m_span / std::max(plotArea().width() - 1, 1));
    }
    const QRect area = plotArea();
    m_cursorX = x >= area.left() && x <= area.right() ? std::optional(x) : std::nullopt;
    refresh();
}

void PlotView::mouseReleaseEvent(QMouseEvent *)
{
    m_dragging = false;
    unsetCursor();
}

void PlotView::mouseDoubleClickEvent(QMouseEvent *)
{
    setFollowing(true);
}

void PlotView::leaveEvent(QEvent *)
{
    m_cursorX.reset();
    refresh();
}
