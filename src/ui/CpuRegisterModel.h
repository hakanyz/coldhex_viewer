#ifndef COLDHEX_UI_CPUREGISTERMODEL_H
#define COLDHEX_UI_CPUREGISTERMODEL_H

#include "core/CpuControl.h"
#include "core/ElfSymbols.h"

#include <QAbstractItemModel>

#include <memory>
#include <vector>

// The registers of the processor and what their values mean.
class CpuRegisterModel : public QAbstractItemModel
{
    Q_OBJECT

public:
    enum Column { NameColumn, ValueColumn, MeaningColumn, ColumnCount };

    explicit CpuRegisterModel(QObject *parent = nullptr);

    void setSymbols(const std::shared_ptr<const ElfSymbols> &symbols);
    // Marks what is different from before.
    void setRegisters(const CpuRegisters &registers);
    // Old values are grey, for example while the program runs.
    void setCurrent(bool current);
    void clear();

    // These are read only while their group is open.
    QModelIndex floatGroup() const { return index(FloatRow, 0); }

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &index) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    QVariant data(const QModelIndex &index, int role) const override;

private:
    struct Entry
    {
        QString name{};
        std::optional<quint32> value{};
        QString meaning{};
        bool isChanged = false;
        int digits = 8;
    };
    enum { FloatRow = 17, SpecialRow, RowCount };

    void update();
    void changeAll();
    const Entry *entryAt(const QModelIndex &index) const;
    QString meaningOfAddress(quint32 value) const;
    QString meaningOfStack(quint32 value, bool isMain) const;
    QString meaningOfStatus(quint32 value) const;

    std::shared_ptr<const ElfSymbols> m_symbols;
    std::optional<CpuRegisters> m_registers;
    bool m_isCurrent = false;
    std::vector<Entry> m_entries; // the rows at the top
    std::vector<Entry> m_floats;
    std::vector<Entry> m_specials;
};

#endif // COLDHEX_UI_CPUREGISTERMODEL_H
