#include "ui/PlotStyle.h"

#include "ui/Theme.h"

#include <QGuiApplication>
#include <QPainter>
#include <QPen>

#include <algorithm>

namespace {

// QPainter needs seconds for a long line that goes up and down many times, but
// not for the same line in short pieces.
void drawInPieces(QPainter &painter, const QPolygonF &line)
{
    constexpr qsizetype PieceSize = 16;
    for (qsizetype first = 0; first + 1 < line.size(); first += PieceSize) {
        const qsizetype count = std::min(PieceSize + 1, line.size() - first);
        painter.drawPolyline(line.constData() + first, static_cast<int>(count));
    }
}

} // namespace

void plotstyle::drawLine(QPainter &painter, const PlotStyle &style, double width,
                         const QPolygonF &line)
{
    double length = 0;
    for (qsizetype i = 1; i < line.size(); ++i) {
        length += QLineF(line[i - 1], line[i]).length();
    }
    // A very long line covers most of its area, so smooth edges would not be
    // seen, but they would take most of the time.
    constexpr double VeryLong = 50'000;
    const bool isVeryLong = length > VeryLong;
    const bool wasSmooth = painter.testRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::Antialiasing, wasSmooth && !isVeryLong);
    // Dots are thicker, otherwise they get lost on a line below.
    const bool dotted = style.line == PlotStyle::Line::Dotted;
    QPen pen(style.color, isVeryLong ? 1 : (dotted ? 1.8 : 1) * width);
    pen.setCapStyle(Qt::FlatCap);
    painter.setPen(pen);
    if (style.line == PlotStyle::Line::Solid) {
        drawInPieces(painter, line);
        painter.setRenderHint(QPainter::Antialiasing, wasSmooth);
        return;
    }
    // Not the dashes of QPen, which are as slow for a long, noisy line. Such a
    // line also gets longer dashes.
    const double scale = width * std::max(length / VeryLong, 1.0);
    const double drawn = (dotted ? 2 : 6) * scale;
    const double gap = 4 * scale;

    bool isDrawn = true;
    double left = drawn; // until the next change
    QPolygonF dash;
    for (qsizetype i = 1; i < line.size(); ++i) {
        const QLineF segment(line[i - 1], line[i]);
        const double size = segment.length();
        double position = 0;
        if (isDrawn && dash.isEmpty()) {
            dash.append(segment.p1());
        }
        while (size - position > left) {
            position += left;
            const QPointF point = segment.pointAt(position / size);
            dash.append(point);
            if (isDrawn) {
                drawInPieces(painter, dash);
                dash.clear();
            } else {
                dash = {point};
            }
            isDrawn = !isDrawn;
            left = isDrawn ? drawn : gap;
        }
        left -= size - position;
        if (isDrawn) {
            dash.append(segment.p2());
        }
    }
    if (isDrawn && dash.size() > 1) {
        drawInPieces(painter, dash);
    }
    painter.setRenderHint(QPainter::Antialiasing, wasSmooth);
}

void plotstyle::drawMarker(QPainter &painter, const PlotStyle &style, QPointF center)
{
    painter.setPen(Qt::NoPen);
    painter.setBrush(style.color);
    switch (style.marker) {
    case PlotStyle::Marker::None:
        break;
    case PlotStyle::Marker::Square:
        painter.drawRect(QRectF(center.x() - 4, center.y() - 4, 8, 8));
        break;
    case PlotStyle::Marker::Triangle:
        painter.drawPolygon(QPolygonF{center + QPointF(0, -5.5), center + QPointF(5.5, 4),
                                      center + QPointF(-5.5, 4)});
        break;
    case PlotStyle::Marker::Circle:
        painter.drawEllipse(center, 4.5, 4.5);
        break;
    }
}

QSize plotstyle::sampleSize(const PlotStyle &style)
{
    const bool plain
        = style.line == PlotStyle::Line::Solid && style.marker == PlotStyle::Marker::None;
    return plain ? QSize(10, 10) : QSize(26, 12);
}

void plotstyle::drawSample(QPainter &painter, const PlotStyle &style, const QRect &rect)
{
    if (sampleSize(style).width() == sampleSize({}).width()) {
        painter.fillRect(rect, style.color);
        return;
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF area(rect);
    drawLine(painter, style, 2,
             {QPointF(area.left(), area.center().y()), QPointF(area.right(), area.center().y())});
    drawMarker(painter, style, area.center());
    painter.restore();
}

QPixmap plotstyle::samplePixmap(const PlotStyle &style, bool withArrow)
{
    const QSize sample = sampleSize(style);
    const QSize size = withArrow ? sample + QSize(14, 0) : sample;
    const double ratio = qGuiApp->devicePixelRatio();
    QPixmap pixmap((QSizeF(size) * ratio).toSize());
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    drawSample(painter, style, QRect({0, 0}, sample));
    if (withArrow) {
        const QPointF tip(size.width() - 5, size.height() / 2.0 + 2);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(theme::Text, 1.4));
        painter.drawPolyline(QPolygonF{tip + QPointF(-4, -4), tip, tip + QPointF(4, -4)});
    }
    return pixmap;
}
