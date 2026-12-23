#ifndef COLDHEX_UI_SYMBOLLISTMODEL_H
#define COLDHEX_UI_SYMBOLLISTMODEL_H

#include "core/ElfSymbols.h"

#include <QAbstractTableModel>

#include <memory>

// All variables of the program, to pick from.
class SymbolListModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum Column { NameColumn, TypeColumn, ColumnCount };

    using QAbstractTableModel::QAbstractTableModel;

    void setSymbols(std::shared_ptr<const ElfSymbols> symbols);
    const Variable &variableAt(int row) const { return m_symbols->variables().at(row); }

    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    QVariant data(const QModelIndex &index, int role) const override;

private:
    std::shared_ptr<const ElfSymbols> m_symbols;
};

#endif // COLDHEX_UI_SYMBOLLISTMODEL_H
