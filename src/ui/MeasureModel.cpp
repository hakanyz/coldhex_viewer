#include "ui/MeasureModel.h"

#include <algorithm>
#include <cmath>

QString MeasureModel::operationName(Operation operation)
{
    switch (operation) {
    case Operation::BMinusA:
        return tr("B − A");
    case Operation::AMinusB:
        return tr("A − B");
    case Operation::BOverA:
        return tr("B ÷ A");
    case Operation::AOverB:
        return tr("A ÷ B");
    case Operation::Sum:
        return tr("A + B");
    case Operation::Product:
        return tr("A × B");
    case Operation::Percent:
        return tr("Change in %");
    case Operation::Slope:
        return tr("(B − A) / Δt");
    }
    return {};
}

QString MeasureModel::columnKey(int column)
{
    static const QStringList keys{
        QStringLiteral("name"),   QStringLiteral("a"),         QStringLiteral("b"),
        QStringLiteral("result"), QStringLiteral("min"),       QStringLiteral("max"),
        QStringLiteral("pkpk"),   QStringLiteral("average"),   QStringLiteral("rms"),
        QStringLiteral("frequency"), QStringLiteral("period"), QStringLiteral("pulse"),
        QStringLiteral("duty")};
    return keys.value(column);
}

QString MeasureModel::columnName(int column)
{
    switch (column) {
    case Name:
        return tr("Variable");
    case ValueA:
        return tr("At A");
    case ValueB:
        return tr("At B");
    case Result:
        return tr("A with B");
    case Minimum:
        return tr("Min");
    case Maximum:
        return tr("Max");
    case PeakToPeak:
        return tr("Pk-Pk");
    case Average:
        return tr("Average");
    case Rms:
        return tr("RMS");
    case Frequency:
        return tr("Frequency");
    case Period:
        return tr("Period");
    case PulseWidth:
        return tr("Pulse");
    case Duty:
        return tr("Duty");
    default:
        return {};
    }
}

bool MeasureModel::isShownAtFirst(int column)
{
    return column <= Average || column == Frequency;
}

void MeasureModel::setOperation(Operation operation)
{
    m_operation = operation;
    emit headerDataChanged(Qt::Horizontal, Result, Result);
    if (!m_rows.empty()) {
        emit dataChanged(index(0, Result), index(rowCount() - 1, Result));
    }
}

void MeasureModel::measure(const PlotData &data, std::span<const PlotSeries> series, double timeA,
                           double timeB)
{
    m_duration = timeB - timeA;
    std::vector<Row> rows;
    for (const PlotSeries &item : series) {
        rows.push_back({item, data.valueAt(item.id, timeA), data.valueAt(item.id, timeB),
                        data.statistics(item.id, std::min(timeA, timeB),
                                        std::max(timeA, timeB)),
                        data.timing(item.id, std::min(timeA, timeB), std::max(timeA, timeB))});
    }
    if (rows.size() != m_rows.size()) {
        beginResetModel();
        m_rows = std::move(rows);
        endResetModel();
    } else if (!rows.empty()) {
        m_rows = std::move(rows);
        emit dataChanged(index(0, 0), index(rowCount() - 1, ColumnCount - 1));
    }
}

int MeasureModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

int MeasureModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

std::optional<double> MeasureModel::result(double a, double b) const
{
    const auto calculate = [&] {
        switch (m_operation) {
        case Operation::BMinusA:
            return b - a;
        case Operation::AMinusB:
            return a - b;
        case Operation::BOverA:
            return b / a;
        case Operation::AOverB:
            return a / b;
        case Operation::Sum:
            return a + b;
        case Operation::Product:
            return a * b;
        case Operation::Percent:
            return (b - a) / std::abs(a) * 100;
        case Operation::Slope:
            return (b - a) / m_duration;
        }
        return 0.0;
    };
    // Not after a division by zero.
    const double number = calculate();
    return std::isfinite(number) ? std::optional(number) : std::nullopt;
}

std::optional<double> MeasureModel::value(const Row &row, int column) const
{
    switch (column) {
    case ValueA:
        return row.a;
    case ValueB:
        return row.b;
    case Result:
        return row.a && row.b ? result(*row.a, *row.b) : std::nullopt;
    case Minimum:
        return row.between ? std::optional(row.between->low) : std::nullopt;
    case Maximum:
        return row.between ? std::optional(row.between->high) : std::nullopt;
    case PeakToPeak:
        return row.between ? std::optional(row.between->high - row.between->low) : std::nullopt;
    case Average:
        return row.between ? std::optional(row.between->average) : std::nullopt;
    case Rms:
        return row.between && std::isfinite(row.between->rms) ? std::optional(row.between->rms)
                                                              : std::nullopt;
    default:
        return std::nullopt;
    }
}

QString MeasureModel::timingText(const SignalTiming &timing, int column)
{
    const auto &[period, pulse] = timing;
    if (column == Frequency && period) {
        const double frequency = 1 / period->seconds;
        return tr("%1 Hz").arg(PlotData::uncertainText(
            frequency, frequency * period->uncertainty / period->seconds));
    }
    if (column == Period && period) {
        return PlotData::durationText(period->seconds, period->uncertainty);
    }
    if (column == PulseWidth && pulse) {
        return PlotData::durationText(pulse->seconds, pulse->uncertainty);
    }
    if (column == Duty && period && pulse) {
        return tr("%1 %").arg(PlotData::uncertainText(pulse->seconds / period->seconds * 100,
                                                      pulse->uncertainty / period->seconds * 100));
    }
    return QStringLiteral("–");
}

QVariant MeasureModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return {};
    }
    const Row &row = m_rows[static_cast<std::size_t>(index.row())];
    if (index.column() == Name) {
        switch (role) {
        case Qt::DisplayRole:
        case Qt::ToolTipRole:
            return row.series.name;
        case Qt::DecorationRole:
            return plotstyle::samplePixmap(row.series.style);
        default:
            return {};
        }
    }
    if (role == Qt::DisplayRole && index.column() >= Frequency) {
        return timingText(row.timing, index.column());
    }
    if (role == Qt::DisplayRole) {
        const auto number = value(row, index.column());
        return number ? PlotData::valueText(*number) : QStringLiteral("–");
    }
    if (role == Qt::TextAlignmentRole) {
        return QVariant::fromValue(Qt::Alignment(Qt::AlignCenter));
    }
    return {};
}

QVariant MeasureModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal) {
        return {};
    }
    if (role == Qt::TextAlignmentRole) {
        return QVariant::fromValue(
            section == Name ? Qt::AlignLeft | Qt::AlignVCenter : Qt::Alignment(Qt::AlignCenter));
    }
    if (role == Qt::ToolTipRole && section == Result) {
        return tr("Click to choose another calculation");
    }
    if (role == Qt::ToolTipRole && section >= Frequency) {
        return tr("Average of all complete periods between A and B, from one rise\n"
                  "through the middle to the next. Not shown for noise or with fewer\n"
                  "than four samples per period. A signal that is much faster than the\n"
                  "sampling can look like a slow one.");
    }
    if (role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
    case Result:
        return operationName(m_operation) + QStringLiteral(" ▾");
    default:
        return columnName(section);
    }
}
