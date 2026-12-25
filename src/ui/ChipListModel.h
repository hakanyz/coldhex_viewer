#ifndef COLDHEX_UI_CHIPLISTMODEL_H
#define COLDHEX_UI_CHIPLISTMODEL_H

#include "worker/ChipDatabase.h"

#include <QAbstractListModel>

// The names of all known chips, for completing what is typed. Qt::EditRole is
// the name alone, Qt::DisplayRole also tells the vendor.
class ChipListModel : public QAbstractListModel
{
    Q_OBJECT

public:
    explicit ChipListModel(const ChipDatabase &database, QObject *parent = nullptr)
        : QAbstractListModel(parent)
        , m_database(database)
    {
    }

    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : static_cast<int>(m_database.chips().size());
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::EditRole)) {
            return {};
        }
        const ChipDatabase::Chip &chip = m_database.chips().at(index.row());
        return role == Qt::EditRole ? chip.name
                                    : QStringLiteral("%1   %2").arg(chip.name, chip.vendor);
    }

private:
    const ChipDatabase &m_database;
};

#endif // COLDHEX_UI_CHIPLISTMODEL_H
