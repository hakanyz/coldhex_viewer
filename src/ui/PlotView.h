#ifndef COLDHEX_UI_PLOTVIEW_H
#define COLDHEX_UI_PLOTVIEW_H

#include "ui/PlotData.h"

#include <QTimer>
#include <QWidget>

// Draws PlotData over time. The wheel zooms, dragging moves back in time, and a
// double click returns to the latest samples.
class PlotView : public QWidget
{
    Q_OBJECT

public:
    explicit PlotView(const PlotData &data, QWidget *parent = nullptr);

    // Draws again soon; many calls lead to one repaint.
    void refresh();

    void setSpan(double seconds);
    double span() const { return m_span; }

    // Following: the right border is the latest sample.
    void setFollowing(bool following);
    bool isFollowing() const { return !m_fixedEnd; }

    // One graph for each variable, or all in one graph with a common scale.
    void setSeparate(bool separate);

    double endTime() const;

signals:
    void zoomed();
    void followingChanged(bool following);

protected:
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    std::vector<std::vector<PlotSeries>> lanes() const;
    void updateMinimumHeight();
    QRect plotArea() const; // horizontal extent of all graphs
    double timeAt(double x) const;
    double xOf(double time) const;
    void setEnd(double time);
    void drawLane(QPainter &painter, const QRect &rect, const std::vector<PlotSeries> &series);
    void drawLegend(QPainter &painter, const QRect &rect, const std::vector<PlotSeries> &series);
    void drawTimeAxis(QPainter &painter, const QRect &rect);
    QPolygonF outline(std::span<const PlotPoint> points, const QRect &rect, ValueRange range) const;

    const PlotData &m_data;
    double m_span = 10;
    std::optional<double> m_fixedEnd;
    bool m_separate = true;
    std::optional<int> m_cursorX;
    int m_dragX = 0;
    double m_dragEnd = 0;
    bool m_dragging = false;
    QTimer m_refreshTimer;
};

#endif // COLDHEX_UI_PLOTVIEW_H
