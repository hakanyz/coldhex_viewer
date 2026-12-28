#ifndef COLDHEX_UI_MEASUREMODEL_H
#define COLDHEX_UI_MEASUREMODEL_H

#include "ui/PlotData.h"

#include <QAbstractTableModel>

// The values of the plotted variables at the measuring lines A and B, and
// between them. One row per variable.
class MeasureModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum Column { Name, ValueA, ValueB, Difference, Minimum, Maximum, Average, ColumnCount };

    using QAbstractTableModel::QAbstractTableModel;

    void measure(const PlotData &data, double timeA, double timeB);

    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

private:
    struct Row
    {
        PlotSeries series{};
        std::optional<double> a{};
        std::optional<double> b{};
        std::optional<ValueStatistics> between{};
    };
    static std::optional<double> value(const Row &row, int column);

    std::vector<Row> m_rows;
};

#endif // COLDHEX_UI_MEASUREMODEL_H
