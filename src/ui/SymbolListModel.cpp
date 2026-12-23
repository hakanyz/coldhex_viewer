#include "ui/SymbolListModel.h"

#include "ui/Theme.h"

void SymbolListModel::setSymbols(std::shared_ptr<const ElfSymbols> symbols)
{
    beginResetModel();
    m_symbols = std::move(symbols);
    endResetModel();
}

int SymbolListModel::rowCount(const QModelIndex &parent) const
{
    return m_symbols && !parent.isValid() ? static_cast<int>(m_symbols->variables().size()) : 0;
}

int SymbolListModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant SymbolListModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    return section == NameColumn ? tr("Name") : tr("Type");
}

QVariant SymbolListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return {};
    }
    const Variable &variable = variableAt(index.row());
    const QString name = QString::fromStdString(variable.node.name);
    const QString function = QString::fromStdString(variable.function);
    const QString type = QString::fromStdString(m_symbols->type(variable.node.type).name);

    switch (role) {
    case Qt::DisplayRole:
        if (index.column() == TypeColumn) {
            return type;
        }
        return function.isEmpty() ? name : QStringLiteral("%1 (%2)").arg(name, function);
    case Qt::ForegroundRole:
        return index.column() == TypeColumn ? QVariant(theme::DimText) : QVariant();
    case Qt::FontRole:
        return index.column() == NameColumn ? QVariant(theme::fixedFont()) : QVariant();
    case Qt::ToolTipRole:
        return QStringLiteral("%1 %2\n%3").arg(type, name, QString::fromStdString(variable.file));
    default:
        return {};
    }
}
