#ifndef COLDHEX_UI_MEASUREMODEL_H
#define COLDHEX_UI_MEASUREMODEL_H

#include "ui/PlotData.h"

#include <QAbstractTableModel>

#include <array>

// The values of the plotted variables at the measuring lines A and B, and
// between them. One row per variable.
class MeasureModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum Column { Name, ValueA, ValueB, Result, Minimum, Maximum, PeakToPeak, Average,
                  ColumnCount };
    // What the column Result calculates from the values at A and B.
    enum class Operation {
        BMinusA,
        AMinusB,
        BOverA,
        AOverB,
        Sum,
        Product,
        Percent, // the change from A to B
        Slope,   // per second
    };
    static constexpr int OperationCount = 8;
    static QString operationName(Operation operation);

    using QAbstractTableModel::QAbstractTableModel;

    void setOperation(Operation operation);
    Operation operation() const { return m_operation; }

    void measure(const PlotData &data, std::span<const PlotSeries> series, double timeA,
                 double timeB);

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
    std::optional<double> value(const Row &row, int column) const;
    std::optional<double> result(double a, double b) const;

    std::vector<Row> m_rows;
    std::array<QString, 2> m_times; // of A and B
    double m_duration = 0; // from A to B; negative if B is earlier
    Operation m_operation = Operation::BMinusA;
};

#endif // COLDHEX_UI_MEASUREMODEL_H
