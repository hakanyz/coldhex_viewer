#include "ui/PlotData.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace {

// 10 minutes at 1000 Hz, about 10 MB per variable. When it is full,
// the oldest quarter is dropped at once, because removing single points from
// the front of a vector is slow.
constexpr std::size_t MaxPoints = 600'000;

constexpr double Nan = std::numeric_limits<double>::quiet_NaN();

bool isBefore(const PlotPoint &point, double time)
{
    return point.time < time;
}

bool isAfter(double time, const PlotPoint &point)
{
    return time < point.time;
}

// Below this, a period may just as well be noise or a much faster signal.
constexpr double MinSamplesPerPeriod = 4;
// A signal must go this part of its height past the middle, so that small
// disturbances there do not count as a new period.
constexpr double Hysteresis = 0.15;

double medianOf(std::vector<double> values)
{
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

} // namespace

void PlotData::setSeries(std::vector<PlotSeries> series)
{
    m_series = std::move(series);
    std::erase_if(m_points, [this](const auto &entry) {
        return std::none_of(m_series.begin(), m_series.end(),
                            [&](const PlotSeries &item) { return item.id == entry.first; });
    });
}

void PlotData::append(double time, const std::vector<PlotSample> &samples)
{
    if (!m_origin && !samples.empty()) {
        m_origin = time;
    }
    for (const PlotSample &sample : samples) {
        std::vector<PlotPoint> &points = m_points[sample.seriesId];
        if (points.size() >= MaxPoints) {
            points.erase(points.begin(), points.begin() + MaxPoints / 4);
        }
        // An infinite value cannot be drawn either.
        points.push_back({time, std::isfinite(sample.value) ? sample.value : Nan});
    }
}

void PlotData::breakLines()
{
    for (auto &[id, points] : m_points) {
        if (!points.empty() && !std::isnan(points.back().value)) {
            points.push_back({points.back().time, Nan});
        }
    }
}

void PlotData::clear()
{
    m_points.clear();
    m_origin.reset();
}

std::optional<double> PlotData::lastTime() const
{
    std::optional<double> result;
    for (const auto &[id, points] : m_points) {
        if (!points.empty()) {
            result = std::max(result.value_or(points.back().time), points.back().time);
        }
    }
    return result;
}

std::span<const PlotPoint> PlotData::points(int seriesId) const
{
    const auto it = m_points.find(seriesId);
    return it != m_points.end() ? std::span<const PlotPoint>(it->second)
                                : std::span<const PlotPoint>();
}

std::span<const PlotPoint> PlotData::pointsBetween(int seriesId, double from, double to) const
{
    const std::span<const PlotPoint> all = points(seriesId);
    auto first = std::lower_bound(all.begin(), all.end(), from, isBefore);
    auto last = std::upper_bound(first, all.end(), to, isAfter);
    if (first != all.begin()) {
        --first;
    }
    if (last != all.end()) {
        ++last;
    }
    return {first, last};
}

std::optional<ValueRange> PlotData::valueRange(int seriesId, double from, double to) const
{
    std::optional<ValueRange> range;
    for (const PlotPoint &point : pointsBetween(seriesId, from, to)) {
        if (std::isnan(point.value)) {
            continue;
        }
        if (!range) {
            range = {point.value, point.value};
        }
        range->low = std::min(range->low, point.value);
        range->high = std::max(range->high, point.value);
    }
    return range;
}

std::optional<double> PlotData::valueAt(int seriesId, double time) const
{
    const std::span<const PlotPoint> all = points(seriesId);
    const auto next = std::upper_bound(all.begin(), all.end(), time, isAfter);
    if (next == all.begin() || std::isnan(std::prev(next)->value)) {
        return std::nullopt;
    }
    return std::prev(next)->value;
}

std::span<const PlotPoint> PlotData::validPoints(int seriesId, double from, double to) const
{
    const std::span<const PlotPoint> all = points(seriesId);
    auto first = std::upper_bound(all.begin(), all.end(), from, isAfter);
    const auto last = std::upper_bound(first, all.end(), to, isAfter);
    if (first != all.begin()) {
        --first;
    }
    return {first, last};
}

std::optional<ValueStatistics> PlotData::statistics(int seriesId, double from, double to) const
{
    std::optional<ValueStatistics> result;
    double count = 0;
    double square = 0;
    for (const PlotPoint &point : validPoints(seriesId, from, to)) {
        if (std::isnan(point.value)) {
            continue;
        }
        if (!result) {
            result = ValueStatistics{.low = point.value, .high = point.value};
        }
        result->low = std::min(result->low, point.value);
        result->high = std::max(result->high, point.value);
        // A sum of very large values would be infinite.
        ++count;
        result->average += point.value / count - result->average / count;
        square += point.value * point.value / count - square / count;
    }
    if (result) {
        result->rms = std::sqrt(square);
    }
    return result;
}

SignalTiming PlotData::timing(int seriesId, double from, double to) const
{
    const auto range = statistics(seriesId, from, to);
    if (!range || range->low == range->high) {
        return {};
    }
    const double middle = range->low / 2 + range->high / 2;
    const double margin = (range->high / 2 - range->low / 2) * 2 * Hysteresis;

    enum class State { Unknown, Low, High };
    State state = State::Unknown;
    double rise = Nan; // of the current period
    double crossing = 0;
    double sampled = 0;
    double sampleCount = 0;
    std::vector<double> periods;
    std::vector<double> pulses;
    const std::span<const PlotPoint> points = validPoints(seriesId, from, to);
    for (std::size_t i = 0; i < points.size(); ++i) {
        const PlotPoint &point = points[i];
        if (std::isnan(point.value)) {
            state = State::Unknown;
            rise = Nan;
            continue;
        }
        if (i > 0 && !std::isnan(points[i - 1].value)) {
            const PlotPoint &last = points[i - 1];
            sampled += point.time - last.time;
            ++sampleCount;
            if ((last.value < middle) != (point.value < middle)) {
                // Where the drawn line goes through the middle.
                crossing = last.time
                    + (point.time - last.time) * (middle - last.value) / (point.value - last.value);
            }
        }
        if (point.value > middle + margin && state != State::High) {
            if (state == State::Low) {
                if (!std::isnan(rise)) {
                    periods.push_back(crossing - rise);
                }
                rise = crossing;
            }
            state = State::High;
        } else if (point.value < middle - margin && state != State::Low) {
            if (state == State::High && !std::isnan(rise)) {
                pulses.push_back(crossing - rise);
            }
            state = State::Low;
        }
    }
    if (sampleCount == 0) {
        return {};
    }
    const double interval = sampled / sampleCount;

    SignalTiming result;
    if (!periods.empty()) {
        // A missed sample can hide a period, so a few may be different.
        const double median = medianOf(periods);
        const double tolerance = std::max(0.3 * median, 1.5 * interval);
        double sum = 0;
        double count = 0;
        for (const double period : periods) {
            if (std::abs(period - median) <= tolerance) {
                sum += period;
                ++count;
            }
        }
        const bool isRegular = count >= 0.8 * static_cast<double>(periods.size());
        if (isRegular && sum / count >= MinSamplesPerPeriod * interval) {
            result.period = MeasuredTime{sum / count, interval / count};
        } else if (median < 10 * interval) {
            return {}; // looks like noise
        }
    }
    if (!pulses.empty()) {
        double sum = 0;
        for (const double pulse : pulses) {
            sum += pulse;
        }
        const double count = static_cast<double>(pulses.size());
        result.pulseWidth = MeasuredTime{sum / count, interval / std::sqrt(count)};
    }
    return result;
}

std::optional<double> PlotData::sampleInterval(double from, double to) const
{
    std::optional<double> result;
    for (const PlotSeries &item : m_series) {
        const std::span<const PlotPoint> part = pointsBetween(item.id, from, to);
        double sum = 0;
        int count = 0;
        for (std::size_t i = 1; i < part.size(); ++i) {
            if (!std::isnan(part[i - 1].value) && !std::isnan(part[i].value)) {
                sum += part[i].time - part[i - 1].time;
                ++count;
            }
        }
        if (count > 0) {
            result = std::max(result.value_or(0), sum / count);
        }
    }
    return result;
}

QString PlotData::valueText(double value)
{
    const bool isInteger = std::abs(value) < 1e15 && value == std::trunc(value);
    return isInteger ? QString::number(value, 'f', 0) : QString::number(value, 'g', 7);
}

QString PlotData::uncertainText(double value, double uncertainty)
{
    // The small addition: 0.0999 counts as 0.1.
    const int decimals = uncertainty > 0
        ? static_cast<int>(std::clamp(-std::floor(std::log10(uncertainty) + 0.02), 0.0, 9.0))
        : 9;
    return QString::number(value, 'f', decimals);
}

QString PlotData::durationText(double seconds, double uncertainty)
{
    return std::abs(seconds) < 1
        ? QCoreApplication::translate("PlotData", "%1 ms")
              .arg(uncertainText(seconds * 1000, uncertainty * 1000))
        : QCoreApplication::translate("PlotData", "%1 s").arg(uncertainText(seconds, uncertainty));
}

QString PlotData::toCsv() const
{
    const auto quoted = [](QString name) {
        // Names of C++ templates contain commas.
        return QLatin1Char('"') + name.replace(QLatin1Char('"'), QLatin1String("\"\""))
            + QLatin1Char('"');
    };
    QString text = QStringLiteral("time_s");
    std::vector<std::span<const PlotPoint>> columns;
    for (const PlotSeries &item : m_series) {
        text += QLatin1Char(',') + quoted(item.name);
        columns.push_back(points(item.id));
    }
    text += QLatin1Char('\n');

    std::vector<std::size_t> next(columns.size(), 0);
    for (;;) {
        double time = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < columns.size(); ++i) {
            if (next[i] < columns[i].size()) {
                time = std::min(time, columns[i][next[i]].time);
            }
        }
        if (std::isinf(time)) {
            return text;
        }
        QString line = QString::number(time - origin(), 'f', 6);
        bool hasValue = false;
        for (std::size_t i = 0; i < columns.size(); ++i) {
            line += QLatin1Char(',');
            for (; next[i] < columns[i].size() && columns[i][next[i]].time == time; ++next[i]) {
                if (const double value = columns[i][next[i]].value; !std::isnan(value)) {
                    line += QString::number(value, 'g', value == static_cast<float>(value) ? 9 : 17);
                    hasValue = true;
                }
            }
        }
        if (hasValue) {
            text += line + QLatin1Char('\n');
        }
    }
}
