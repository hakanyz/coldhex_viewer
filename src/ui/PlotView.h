#ifndef COLDHEX_UI_PLOTVIEW_H
#define COLDHEX_UI_PLOTVIEW_H

#include "ui/PlotData.h"

#include <QTimer>
#include <QWidget>

#include <array>

// Draws PlotData over time. The wheel zooms, dragging moves back in time, and a
// double click returns to the latest samples.
//
// With Ctrl, the wheel and dragging change the range of the values instead.
// Dragging the value axis stretches it, and a double click on it returns to the
// automatic range. The context menu asks for a fixed range.
//
// Two lines, A and B, can be dragged to measure. They stay at their place on the
// screen while the samples move, and at their time when the view is stopped. The
// horizontal lines C and D belong to one graph and stay at their value.
//
// With the mouse on the name of a line, the other lines of its graph are dimmed.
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

    // Separate graphs, or all variables in one graph with a common scale.
    void setSeparate(bool separate);
    bool isSeparate() const { return m_separate; }

    // The separate graphs, from top to bottom.
    struct Graph
    {
        std::vector<int> seriesIds{};
        std::optional<ValueRange> fixedRange{};
    };
    const std::vector<Graph> &graphs() const { return m_graphs; }
    void setGraphs(std::vector<Graph> graphs);

    // Hides the other separate graphs, until all are wanted again or a new
    // variable is plotted. The graph is named by any of its variables.
    void showOnlyGraph(int seriesId);
    void showAllGraphs();
    bool isShowingOneGraph() const { return m_separate && m_onlyGraph; }
    std::vector<PlotSeries> visibleSeries() const;

    // Among the separate graphs: moves all variables of the first graph to the
    // second one, or gives a variable a graph of its own. The graphs are named
    // by any of their variables.
    void joinGraphs(int seriesId, int targetSeriesId);
    void splitGraph(int seriesId);

    // A graph without a fixed range shows all values of the visible time.
    // `scaleId` is any variable of the graph, or CommonScale for the graph with
    // all variables. A range that cannot be drawn is ignored.
    static constexpr int CommonScale = -1;
    void setFixedRange(int scaleId, std::optional<ValueRange> range);
    std::optional<ValueRange> fixedRange(int scaleId) const;

    double endTime() const;

    // Shows the lines A and B, inside the visible time.
    void setMeasuring(bool measuring);
    bool isMeasuring() const { return m_lines.has_value(); }
    // The times of A and B. Zero without the lines.
    std::array<double, 2> lineTimes() const;
    void setLineTime(std::size_t line, double time);
    // Shown on the time axis: beside the letters A and B, and between them.
    struct TimeTexts
    {
        std::array<QString, 2> times{};
        QString difference{};
        bool operator==(const TimeTexts &) const = default;
    };
    void setTimeTexts(const TimeTexts &texts);
    const TimeTexts &timeTexts() const { return m_timeTexts; }

    // The horizontal lines, only while measuring. Each graph has its own, because it
    // has its own scale. They start at its largest and smallest visible value.
    void setMeasuringLevels(bool measuring);
    bool isMeasuringLevels() const { return m_measuresLevels; }
    // The values of Y1 and Y2 in a graph, see setFixedRange() for `scaleId`. Nothing
    // if they are not shown there.
    std::optional<std::array<double, 2>> levels(int scaleId) const;
    void setLevel(int scaleId, std::size_t line, double value);
    // Shown again, they start as before.
    void setLevelsHidden(int scaleId, bool hidden);

    std::optional<int> highlighted() const { return m_highlighted; }

signals:
    void zoomed();
    void followingChanged(bool following);
    // Something changed: samples, view or variables. Not more often than the
    // picture is drawn.
    void refreshed();
    void linesMoved();

protected:
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    struct Lane
    {
        int scaleId = CommonScale;
        std::vector<PlotSeries> series{};
        QRect legend{};
        QRect graph{};
    };
    struct LegendItem
    {
        PlotSeries series{};
        QString text{};
        QRect rect{}; // sample and text
    };
    enum class Drag { None, Time, MoveValues, StretchValues, Line, Level };

    // Drops removed variables and adds a graph for each new one.
    void updateGraphs();
    std::optional<std::size_t> graphOf(int seriesId) const;
    std::vector<Lane> lanes() const;
    std::optional<Lane> laneAt(double y) const;
    std::optional<Lane> laneOf(int scaleId) const;
    // Smallest and largest value; nothing if there are no values.
    std::optional<ValueRange> visibleValues(const Lane &lane) const;
    ValueRange visibleRange(const Lane &lane) const;
    void askForRange(int scaleId, ValueRange current);
    void updateMinimumHeight();
    QRect plotArea() const; // horizontal extent of all graphs
    QRect timeAxis() const; // at the bottom of the visible part
    double timeAt(double x) const;
    double xOf(double time) const;
    static double yOf(const QRect &rect, ValueRange range, double value);
    void setEnd(double time);
    // To be called before the view starts or stops following.
    void convertLines();
    // Where the letters of A and B are: beside their line, or at the border if
    // the line is outside of the visible time.
    std::array<QRect, 2> lineLabels() const;
    QString lineLabelText(std::size_t line) const;
    // Where the time between A and B is written; empty if there is no space.
    QRect timeDifferenceBox(const QFontMetrics &metrics, const std::array<QRect, 2> &labels,
                            const QRect &cursorBox) const;
    std::optional<std::size_t> lineAt(QPoint position) const;
    std::vector<LegendItem> legendItems(const Lane &lane) const;
    void drawLane(QPainter &painter, const Lane &lane);
    void drawLine(QPainter &painter, const PlotSeries &series, const QRect &rect,
                  ValueRange range, bool isHighlighted);
    void drawMarkers(QPainter &painter, const PlotSeries &series, const QRect &rect,
                     ValueRange range);
    void drawLegend(QPainter &painter, const Lane &lane);
    // The lines Y1 and Y2 of one graph.
    struct Levels
    {
        int scaleId = CommonScale; // or any variable of the graph
        std::array<double, 2> values{};
        bool isHidden = false;
    };
    struct LevelTexts
    {
        std::array<QString, 2> values{};
        QString difference{};
    };
    struct LevelAt
    {
        int scaleId = CommonScale;
        std::size_t line = 0;
    };
    const Levels *findLevels(int scaleId) const;
    // Nothing if they are hidden, too.
    const Levels *levelsOf(const Lane &lane) const;
    Levels initialLevels(const Lane &lane) const;
    // For graphs that have no lines yet. Not for one with only a few samples, whose
    // range means nothing, unless `now`.
    void addMissingLevels(bool now);
    LevelTexts levelTexts(const Lane &lane, const Levels &levels) const;
    // Makes room for the values at the right border.
    void updateLevelSpace();
    std::array<QRect, 2> levelLabels(const Lane &lane, const Levels &levels) const;
    std::optional<LevelAt> levelAt(QPoint position) const;
    void drawLevels(QPainter &painter, const Lane &lane, const Levels &levels);
    // Beside a letter, or a place for the difference between two of them.
    static void drawBox(QPainter &painter, const QRect &rect, const QString &text);
    void drawLabel(QPainter &painter, const QRect &rect, const QString &text, bool isVisible);
    void drawMeasuredTime(QPainter &painter, const QRect &rect);
    void drawTimeAxis(QPainter &painter, const QRect &rect);
    QPolygonF outline(std::span<const PlotPoint> points, const QRect &rect, ValueRange range) const;

    const PlotData &m_data;
    double m_span = 10;
    std::optional<double> m_fixedEnd;
    bool m_separate = true;
    std::vector<Graph> m_graphs;
    std::optional<ValueRange> m_commonRange;
    // Following: the time from the line to the right border. Otherwise the time
    // of the line.
    std::optional<std::array<double, 2>> m_lines;
    bool m_measuresLevels = false;
    std::vector<Levels> m_levels;
    int m_levelSpace = 0; // pixels
    TimeTexts m_timeTexts;
    std::optional<int> m_onlyGraph; // any variable of the graph
    std::optional<int> m_cursorX;
    std::optional<int> m_highlighted; // id of the variable
    Drag m_drag = Drag::None;
    QPoint m_dragStart;
    double m_dragEnd = 0;
    Lane m_dragLane;
    ValueRange m_dragRange;
    std::size_t m_dragLine = 0;
    int m_dragScale = CommonScale;
    double m_dragOffset = 0; // from the line to the mouse
    QTimer m_refreshTimer;
};

#endif // COLDHEX_UI_PLOTVIEW_H
