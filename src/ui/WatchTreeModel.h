#ifndef COLDHEX_UI_WATCHTREEMODEL_H
#define COLDHEX_UI_WATCHTREEMODEL_H

#include "core/ElfSymbols.h"
#include "core/ValueFormat.h"

#include "ui/PlotData.h"

#include <QAbstractItemModel>
#include <QElapsedTimer>
#include <QTimer>

#include <memory>

// The watched variables with their members and latest values.
//
// Rows are created when they are first shown. Arrays with more than 100
// elements are split into groups such as [0..99], so a large buffer stays usable.
class WatchTreeModel : public QAbstractItemModel
{
    Q_OBJECT

public:
    enum Column { NameColumn, ValueColumn, TypeColumn, AddressColumn, FormatColumn, PlotColumn, ColumnCount };

    explicit WatchTreeModel(QObject *parent = nullptr);
    ~WatchTreeModel() override;

    // Variables that are no longer in the file stay in the list without a value
    // and come back when a later build has them again.
    void setSymbols(std::shared_ptr<const ElfSymbols> symbols);
    // Forgets all variables, for a different program.
    void clear();

    // Returns the row of the variable, also if it was already there.
    QModelIndex addVariable(const Variable &variable);
    // Removes the variables that contain these rows.
    void removeVariables(const QModelIndexList &indexes);

    // Tells which rows are on screen; returns the memory needed to update them
    // and the plotted rows.
    std::vector<MemoryRange> setVisibleRows(const QModelIndexList &rows);
    int visibleValueCount() const { return static_cast<int>(m_visible.size()); }
    void applySnapshot(const std::vector<MemoryBlock> &blocks);

    // Rows checked in the Plot column, also if they are not on screen.
    std::vector<PlotSeries> plottedSeries() const;
    std::vector<PlotSample> plotSamples(const std::vector<MemoryBlock> &blocks) const;
    bool isPlottable(const QModelIndex &index) const;
    void setPlotted(const QModelIndex &index, bool plotted);

    // While not live, values are shown as outdated and cannot be edited.
    void setLive(bool live);

    // Applies to the row and everything below it.
    void setFormat(const QModelIndex &index, NumberFormat format);
    static QStringList formatNames();

    // Names from the variable down to the row; stays the same after a rebuild.
    QStringList pathOf(const QModelIndex &index) const;

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &index) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;

signals:
    void writeRequested(const ValueWrite &write);
    void inputRejected(const QString &text, const QString &typeName);
    void plotsChanged();

private:
    struct Item;

    Item *itemAt(const QModelIndex &index) const;
    QModelIndex indexOf(const Item &item, int column) const;
    int childCount(const Item &item) const;
    void createChildren(Item &item) const;
    const TypeInfo &typeOf(const Item &item) const;
    bool isLeaf(const Item &item) const;
    QString valueText(const Item &item) const;
    void resolve(Item &root, const Variable *variable);
    void copyState(const Item &from, Item &to) const;
    void collectPlotted();
    void collectPlotted(Item &item);
    QString plotName(const Item &item) const;
    void applyFormat(Item &item, NumberFormat format);
    void expireHighlights();

    std::shared_ptr<const ElfSymbols> m_symbols;
    std::vector<std::unique_ptr<Item>> m_roots;
    std::vector<Item *> m_visible;
    std::vector<Item *> m_highlighted;
    std::vector<Item *> m_plotted;
    int m_nextPlotId = 0;
    QElapsedTimer m_clock;
    QTimer m_highlightTimer;
    bool m_live = false;
};

#endif // COLDHEX_UI_WATCHTREEMODEL_H
