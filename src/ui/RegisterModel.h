#ifndef COLDHEX_UI_REGISTERMODEL_H
#define COLDHEX_UI_REGISTERMODEL_H

#include "core/Registers.h"

#include <QAbstractItemModel>

#include <memory>

// The peripherals of a chip with their registers, to pick from. Looking at them
// does not read anything from the target.
class RegisterModel : public QAbstractItemModel
{
    Q_OBJECT

public:
    enum Column { NameColumn, AddressColumn, ColumnCount };

    using QAbstractItemModel::QAbstractItemModel;

    void setPeripherals(std::shared_ptr<const std::vector<Peripheral>> peripherals);
    // "PERIPHERAL.REGISTER", empty for a peripheral.
    QString pathOf(const QModelIndex &index) const;

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &index) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    QVariant data(const QModelIndex &index, int role) const override;

private:
    // The id of an index is 0 for a peripheral, otherwise its row plus one.
    std::shared_ptr<const std::vector<Peripheral>> m_peripherals;
};

#endif // COLDHEX_UI_REGISTERMODEL_H
