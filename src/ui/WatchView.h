#ifndef COLDHEX_UI_WATCHVIEW_H
#define COLDHEX_UI_WATCHVIEW_H

#include <QJsonArray>
#include <QSet>
#include <QTimer>
#include <QTreeView>

class QMenu;
class WatchTreeModel;

// Shows a WatchTreeModel, reports which rows are on screen, and keeps the
// expanded rows when the model is rebuilt.
class WatchView : public QTreeView
{
    Q_OBJECT

public:
    explicit WatchView(QWidget *parent = nullptr);

    void setWatchModel(WatchTreeModel *model);
    QModelIndexList visibleRows() const;
    void removeSelected();
    // Opens the editor of the add row.
    void addExpression();
    // Opens the menu for the line of a plotted row.
    void showPlotStyleMenu(const QModelIndex &index, const QPoint &globalPosition);

    QJsonArray saveExpandedRows();
    void restoreExpandedRows(const QJsonArray &rows);

signals:
    void visibleRowsChanged();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    void fillPlotStyleMenu(QMenu *menu, const QModelIndex &index);
    void saveExpanded(const QModelIndex &parent);
    void restoreExpanded(const QModelIndex &parent);

    WatchTreeModel *m_watchModel = nullptr;
    QSet<QStringList> m_expanded;
    QTimer m_visibleTimer; // joins many changes into one signal
};

#endif // COLDHEX_UI_WATCHVIEW_H
