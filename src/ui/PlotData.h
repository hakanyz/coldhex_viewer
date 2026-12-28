#ifndef COLDHEX_UI_PLOTDATA_H
#define COLDHEX_UI_PLOTDATA_H

#include "ui/PlotStyle.h"

#include <QString>

#include <limits>
#include <map>
#include <optional>
#include <span>
#include <vector>

struct PlotSeries
{
    int id = 0;
    QString name{};
    PlotStyle style{};
};

struct PlotSample
{
    int seriesId = 0;
    double value = std::numeric_limits<double>::quiet_NaN(); // could not be read
};

struct PlotPoint
{
    double time = 0;
    double value = 0; // NaN interrupts the line
};

struct ValueRange
{
    double low = 0;
    double high = 0;
};

struct ValueStatistics
{
    double low = 0;
    double high = 0;
    double average = 0; // of the samples
    double rms = 0;
};

// A measured time and how far it can be wrong.
struct MeasuredTime
{
    double seconds = 0;
    double uncertainty = 0;
};

// Of a signal that repeats, averages of all complete periods and pulses.
struct SignalTiming
{
    std::optional<MeasuredTime> period{};
    std::optional<MeasuredTime> pulseWidth{}; // above the middle
};

// The recorded samples of all plotted variables.
class PlotData
{
public:
    // Samples of a variable are kept as long as it is in the list.
    void setSeries(std::vector<PlotSeries> series);
    const std::vector<PlotSeries> &series() const { return m_series; }

    // Times must not decrease.
    void append(double time, const std::vector<PlotSample> &samples);
    // Interrupts all lines, for a time without samples.
    void breakLines();
    void clear();

    // The time of the first sample since the last clear(). Shown as 0 s.
    double origin() const { return m_origin.value_or(0); }

    std::optional<double> lastTime() const;

    std::span<const PlotPoint> points(int seriesId) const;
    // The points between two times and one more on each side, so that lines
    // reach the border.
    std::span<const PlotPoint> pointsBetween(int seriesId, double from, double to) const;
    // Smallest and largest value; nothing if there are no values.
    std::optional<ValueRange> valueRange(int seriesId, double from, double to) const;
    // The latest sample at this time; nothing before the first or in a gap.
    std::optional<double> valueAt(int seriesId, double time) const;

    // Starts with the sample that is valid at `from`, so that the values at both
    // times are always included. Nothing if there are no values.
    std::optional<ValueStatistics> statistics(int seriesId, double from, double to) const;
    // Between the smallest and largest value at these times, a period goes from
    // one rise through the middle to the next. Nothing for noise, for periods of
    // too different length, and for fewer than four samples per period.
    SignalTiming timing(int seriesId, double from, double to) const;
    // The average time between two samples around these times, without gaps.
    // With several variables, the longest one.
    std::optional<double> sampleInterval(double from, double to) const;

    // All digits of an integer, but not the rounding of a float.
    static QString valueText(double value);
    // Not more digits than the uncertainty allows.
    static QString uncertainText(double value, double uncertainty);
    // Milliseconds below one second.
    static QString durationText(double seconds, double uncertainty);

    // One line per time, one column per variable. Uses a point as decimal
    // separator and a comma between columns.
    QString toCsv() const;

private:
    // Starts with the sample that is valid at `from`.
    std::span<const PlotPoint> validPoints(int seriesId, double from, double to) const;

    std::vector<PlotSeries> m_series;
    std::map<int, std::vector<PlotPoint>> m_points;
    std::optional<double> m_origin;
};

#endif // COLDHEX_UI_PLOTDATA_H
