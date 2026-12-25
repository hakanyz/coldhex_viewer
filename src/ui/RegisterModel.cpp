#include "ui/RegisterModel.h"

#include "ui/Theme.h"

void RegisterModel::setPeripherals(std::shared_ptr<const std::vector<Peripheral>> peripherals)
{
    beginResetModel();
    m_peripherals = std::move(peripherals);
    endResetModel();
}

QString RegisterModel::pathOf(const QModelIndex &index) const
{
    if (!index.isValid() || index.internalId() == 0) {
        return {};
    }
    const Peripheral &peripheral = m_peripherals->at(index.internalId() - 1);
    return QString::fromStdString(peripheral.name + '.'
                                  + peripheral.registers.at(index.row()).name);
}

QModelIndex RegisterModel::index(int row, int column, const QModelIndex &parent) const
{
    if (!hasIndex(row, column, parent)) {
        return {};
    }
    return createIndex(row, column,
                       parent.isValid() ? static_cast<quintptr>(parent.row()) + 1 : quintptr{0});
}

QModelIndex RegisterModel::parent(const QModelIndex &index) const
{
    if (!index.isValid() || index.internalId() == 0) {
        return {};
    }
    return createIndex(static_cast<int>(index.internalId() - 1), 0, quintptr{0});
}

int RegisterModel::rowCount(const QModelIndex &parent) const
{
    if (!m_peripherals || parent.column() > 0) {
        return 0;
    }
    if (!parent.isValid()) {
        return static_cast<int>(m_peripherals->size());
    }
    return parent.internalId() == 0
        ? static_cast<int>(m_peripherals->at(parent.row()).registers.size())
        : 0;
}

int RegisterModel::columnCount(const QModelIndex &) const
{
    return ColumnCount;
}

QVariant RegisterModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    return section == NameColumn ? tr("Name") : tr("Address");
}

QVariant RegisterModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return {};
    }
    const bool isPeripheral = index.internalId() == 0;
    const Peripheral &peripheral
        = m_peripherals->at(isPeripheral ? index.row() : index.internalId() - 1);
    const Register *reg = isPeripheral ? nullptr : &peripheral.registers.at(index.row());

    switch (role) {
    case Qt::DisplayRole:
        if (index.column() == NameColumn) {
            return QString::fromStdString(reg ? reg->name : peripheral.name);
        }
        return QLatin1String("0x")
            + QString::number(reg ? reg->address : peripheral.address, 16)
                  .toUpper()
                  .rightJustified(8, QLatin1Char('0'));
    case Qt::ForegroundRole:
        return index.column() == AddressColumn ? QVariant(theme::DimText) : QVariant();
    case Qt::FontRole:
        return theme::fixedFont();
    case Qt::ToolTipRole:
        return QString::fromStdString(reg ? reg->description : peripheral.description);
    default:
        return {};
    }
}
