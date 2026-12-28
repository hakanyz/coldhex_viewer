#include "ui/MeasureModel.h"

#include <algorithm>

void MeasureModel::measure(const PlotData &data, double timeA, double timeB)
{
    std::vector<Row> rows;
    for (const PlotSeries &item : data.series()) {
        rows.push_back({item, data.valueAt(item.id, timeA), data.valueAt(item.id, timeB),
                        data.statistics(item.id, std::min(timeA, timeB),
                                        std::max(timeA, timeB))});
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

std::optional<double> MeasureModel::value(const Row &row, int column)
{
    switch (column) {
    case ValueA:
        return row.a;
    case ValueB:
        return row.b;
    case Difference:
        return row.a && row.b ? std::optional(*row.b - *row.a) : std::nullopt;
    case Minimum:
        return row.between ? std::optional(row.between->low) : std::nullopt;
    case Maximum:
        return row.between ? std::optional(row.between->high) : std::nullopt;
    case Average:
        return row.between ? std::optional(row.between->average) : std::nullopt;
    default:
        return std::nullopt;
    }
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
    if (role == Qt::DisplayRole) {
        const auto number = value(row, index.column());
        return number ? PlotData::valueText(*number) : QStringLiteral("–");
    }
    if (role == Qt::TextAlignmentRole) {
        return QVariant::fromValue(Qt::Alignment(Qt::AlignRight | Qt::AlignVCenter));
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
            Qt::Alignment((section == Name ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter));
    }
    if (role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
    case Name:
        return tr("Variable");
    case ValueA:
        return tr("A");
    case ValueB:
        return tr("B");
    case Difference:
        return tr("B − A");
    case Minimum:
        return tr("Min");
    case Maximum:
        return tr("Max");
    case Average:
        return tr("Average");
    default:
        return {};
    }
}
