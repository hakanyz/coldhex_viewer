#ifndef COLDHEX_UI_WATCHTREEMODEL_H
#define COLDHEX_UI_WATCHTREEMODEL_H

#include "core/ElfSymbols.h"
#include "core/Expression.h"
#include "core/ValueFormat.h"

#include "ui/PlotData.h"
#include "ui/PlotStyle.h"

#include <QAbstractItemModel>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>

#include <map>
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
    std::shared_ptr<const ElfSymbols> symbols() const { return m_symbols; }

    // The rows with their formats and plots, but without values. The plot ids are
    // new after restoring; the result tells the new one for each saved one. A
    // file must be open.
    QJsonArray saveRows() const;
    std::map<int, int> restoreRows(const QJsonArray &rows);

    // Returns the row of the variable, also if it was already there.
    QModelIndex addVariable(const Variable &variable);
    // Adds a calculated row, or an ordinary one if the text is just a variable
    // or a part of it, such as "object.member". On a mistake nothing is added, expressionRejected()
    // tells the reason, and the result is not valid.
    QModelIndex addExpression(const QString &source);
    bool isExpression(const QModelIndex &index) const;

    // An extra last row; writing into its name adds an expression.
    void showAddRow();
    QModelIndex addRowIndex() const;
    bool isAddRow(const QModelIndex &index) const;

    // The row as it can be written in an expression, empty for a group.
    QString expressionName(const QModelIndex &index) const;

    // Removes the variables that contain these rows.
    void removeVariables(const QModelIndexList &indexes);

    // Tells which rows are on screen; returns the memory needed to update them
    // and the plotted rows.
    std::vector<MemoryRange> setVisibleRows(const QModelIndexList &rows);
    // The memory for the plotted rows only.
    std::vector<MemoryRange> plottedRanges() const;
    int visibleValueCount() const { return static_cast<int>(m_visible.size()); }
    void applySnapshot(const std::vector<MemoryBlock> &blocks);

    // Rows checked in the Plot column, also if they are not on screen.
    std::vector<PlotSeries> plottedSeries() const;
    std::vector<PlotSample> plotSamples(const std::vector<MemoryBlock> &blocks) const;
    bool isPlottable(const QModelIndex &index) const;
    void setPlotted(const QModelIndex &index, bool plotted);
    // The style is kept when a row is not plotted for a while. Until a color is
    // chosen, each plotted row gets a free one.
    std::optional<PlotStyle> plotStyle(const QModelIndex &index) const; // of a plotted row
    void setPlotStyle(const QModelIndex &index, const PlotStyle &style);

    // A register that changes when it is read is only read after this.
    bool needsPermission(const QModelIndex &index) const;
    void allowReading(const QModelIndex &index);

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
    // `change` tells the user what is written, such as "speed: 1 -> 0".
    void writeRequested(const ValueWrite &write, const QString &change);
    void inputRejected(const QString &text, const QString &typeName);
    void expressionRejected(const QString &reason);
    void plotsChanged();
    // Rows need other memory than setVisibleRows() returned.
    void readsChanged();

private:
    struct Item;
    struct Calculation;

    Item *itemAt(const QModelIndex &index) const;
    QModelIndex indexOf(const Item &item, int column) const;
    int childCount(const Item &item) const;
    void createChildren(Item &item) const;
    const TypeInfo &typeOf(const Item &item) const;
    bool isLeaf(const Item &item) const;
    // An array of characters. It shows its text, and has a row for each of them.
    bool isText(const Item &item) const;
    std::uint32_t readSize(const Item &item) const;
    QString valueText(const Item &item) const;
    // Appends to m_roots, in front of the add row.
    QModelIndex appendRoot(std::unique_ptr<Item> root);
    void renumberRoots();
    void resolve(Item &root, const Variable *variable);
    // Reads the expression; the reason if that is not possible.
    QString parseCalculation(const QString &source, Calculation &calculation) const;
    // Finds the variables. False if one is missing or not a number.
    bool resolveCalculation(Calculation &calculation) const;
    bool changeExpression(Item &item, const QString &source);
    // Whether the row shows a value, from one place in memory or calculated.
    bool hasReadableValue(const Item &item) const;
    // Why a register is not read; empty if it is, and for everything else.
    QString registerProblem(const VariableNode &node, bool isAllowed) const;
    QString registerProblem(const Item &item) const;
    void appendRanges(const Item &item, std::vector<MemoryRange> &ranges) const;
    // The value as a number, NaN if it cannot be read. Nothing if the blocks do
    // not contain the row.
    std::optional<double> numberFrom(const std::vector<MemoryBlock> &blocks,
                                     const VariableNode &node) const;
    std::optional<double> numberFrom(const std::vector<MemoryBlock> &blocks,
                                     const Item &item) const;
    void updateCalculation(Item &item, const std::vector<MemoryBlock> &blocks, qint64 now);
    void highlight(Item &item, qint64 now);
    // What the user changed in this row and below, compared to a new row.
    QJsonObject stateOf(const Item &item) const;
    void applyState(Item &item, const QJsonObject &state) const;
    NumberFormat defaultFormat(const Item &item) const;
    // Replaces all rows by saved ones, for the current symbols.
    void buildRows(const QJsonArray &rows);
    void collectPlotted();
    void collectPlotted(Item &item);
    QString plotName(const Item &item) const;
    // Adds a variable or a part of it under the name given by the user.
    QModelIndex addPath(const std::string &path, const std::string &name);
    void resolvePath(Item &root) const;
    void applyFormat(Item &item, NumberFormat format);
    void expireHighlights();

    std::shared_ptr<const ElfSymbols> m_symbols;
    std::vector<std::unique_ptr<Item>> m_roots;
    std::unique_ptr<Item> m_addRow; // null if not shown
    QString m_draft;                // rejected text, to continue with
    std::vector<Item *> m_visible;
    std::vector<Item *> m_highlighted;
    std::vector<Item *> m_plotted;
    int m_nextPlotId = 0;
    QElapsedTimer m_clock;
    QTimer m_highlightTimer;
    bool m_live = false;
};

#endif // COLDHEX_UI_WATCHTREEMODEL_H
