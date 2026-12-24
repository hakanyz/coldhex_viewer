#ifndef COLDHEX_UI_PLOTSTYLE_H
#define COLDHEX_UI_PLOTSTYLE_H

#include <QColor>
#include <QPixmap>
#include <QPolygonF>

class QPainter;

// How the line of a variable looks.
struct PlotStyle
{
    enum class Line { Solid, Dashed, Dotted };
    enum class Marker { None, Square, Triangle, Circle };

    QColor color{};
    Line line = Line::Solid;
    Marker marker = Marker::None;

    bool operator==(const PlotStyle &) const = default;
};

namespace plotstyle {

void drawLine(QPainter &painter, const PlotStyle &style, double width, const QPolygonF &line);
void drawMarker(QPainter &painter, const PlotStyle &style, QPointF center);

// A square for a plain line, otherwise a short piece of the line.
QSize sampleSize(const PlotStyle &style);
void drawSample(QPainter &painter, const PlotStyle &style, const QRect &rect);
// `withArrow`: shows that a click opens a menu.
QPixmap samplePixmap(const PlotStyle &style, bool withArrow = false);

} // namespace plotstyle

#endif // COLDHEX_UI_PLOTSTYLE_H
