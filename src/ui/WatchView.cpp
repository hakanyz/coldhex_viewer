#include "ui/WatchView.h"

#include "ui/Theme.h"
#include "ui/WatchTreeModel.h"

#include <QAction>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QScrollBar>
#include <QStyledItemDelegate>

namespace {

class WatchDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &,
                          const QModelIndex &index) const override
    {
        if (index.column() != WatchTreeModel::FormatColumn) {
            auto *edit = new QLineEdit(parent);
            edit->setFont(theme::fixedFont());
            return edit;
        }
        auto *box = new QComboBox(parent);
        box->addItems(WatchTreeModel::formatNames());
        connect(box, &QComboBox::activated, this, [this, box] {
            auto *self = const_cast<WatchDelegate *>(this);
            emit self->commitData(box);
            emit self->closeEditor(box);
        });
        return box;
    }

    // The view calls this again whenever the value changes on the target. Only
    // the first call counts, otherwise typing would be overwritten.
    void setEditorData(QWidget *editor, const QModelIndex &index) const override
    {
        if (editor->property("filled").toBool()) {
            return;
        }
        editor->setProperty("filled", true);
        const QVariant value = index.data(Qt::EditRole);
        if (auto *box = qobject_cast<QComboBox *>(editor)) {
            box->setCurrentIndex(value.toInt());
        } else if (auto *edit = qobject_cast<QLineEdit *>(editor)) {
            edit->setText(value.toString());
        }
    }

    void setModelData(QWidget *editor, QAbstractItemModel *model,
                      const QModelIndex &index) const override
    {
        if (auto *box = qobject_cast<QComboBox *>(editor)) {
            model->setData(index, box->currentIndex());
        } else if (auto *edit = qobject_cast<QLineEdit *>(editor); edit && edit->isModified()) {
            // Leaving the cell without typing must not write the old value back.
            model->setData(index, edit->text());
        }
    }
};

} // namespace

WatchView::WatchView(QWidget *parent)
    : QTreeView(parent)
{
    setAlternatingRowColors(true);
    setUniformRowHeights(true);
    setSelectionMode(ExtendedSelection);
    setEditTriggers(DoubleClicked | EditKeyPressed);
    setExpandsOnDoubleClick(false);
    setItemDelegate(new WatchDelegate(this));

    m_visibleTimer.setSingleShot(true);
    m_visibleTimer.setInterval(20);
    connect(&m_visibleTimer, &QTimer::timeout, this, &WatchView::visibleRowsChanged);

    const auto schedule = [this] { m_visibleTimer.start(); };
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, schedule);
    connect(this, &QTreeView::expanded, this, schedule);
    connect(this, &QTreeView::collapsed, this, schedule);

    // Double-clicking a struct opens it, except in cells that can be edited.
    connect(this, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
        const QModelIndex first = index.siblingAtColumn(0);
        if (!(index.flags() & Qt::ItemIsEditable) && model()->hasChildren(first)) {
            setExpanded(first, !isExpanded(first));
        }
    });

    auto *remove = new QAction(tr("Remove"), this);
    remove->setShortcut(QKeySequence::Delete);
    remove->setShortcutContext(Qt::WidgetShortcut);
    connect(remove, &QAction::triggered, this, &WatchView::removeSelected);
    addAction(remove);
}

void WatchView::setWatchModel(WatchTreeModel *model)
{
    m_watchModel = model;
    setModel(model);
    const int widths[] = {290, 210, 170, 120, 80, 60};
    for (int column = 0; column < WatchTreeModel::ColumnCount; ++column) {
        header()->resizeSection(column, widths[column]);
    }

    const auto schedule = [this] { m_visibleTimer.start(); };
    connect(model, &QAbstractItemModel::rowsInserted, this, schedule);
    connect(model, &QAbstractItemModel::rowsRemoved, this, schedule);
    connect(model, &QAbstractItemModel::modelAboutToBeReset, this, [this] {
        m_expanded.clear();
        saveExpanded({});
    });
    connect(model, &QAbstractItemModel::modelReset, this, [this, schedule] {
        restoreExpanded({});
        schedule();
    });
}

QModelIndexList WatchView::visibleRows() const
{
    QModelIndexList rows;
    for (QModelIndex index = indexAt({0, 0}); index.isValid(); index = indexBelow(index)) {
        if (visualRect(index).top() > viewport()->height()) {
            break;
        }
        rows.append(index);
    }
    return rows;
}

void WatchView::removeSelected()
{
    m_watchModel->removeVariables(selectionModel()->selectedRows());
}

void WatchView::resizeEvent(QResizeEvent *event)
{
    QTreeView::resizeEvent(event);
    m_visibleTimer.start();
}

void WatchView::contextMenuEvent(QContextMenuEvent *event)
{
    const QModelIndex index = indexAt(event->pos());
    if (!index.isValid()) {
        return;
    }
    QMenu menu(this);
    QMenu *formats = menu.addMenu(tr("Format"));
    const QStringList names = WatchTreeModel::formatNames();
    for (int i = 0; i < names.size(); ++i) {
        formats->addAction(names[i], this, [this, i] {
            for (const QModelIndex &row : selectionModel()->selectedRows()) {
                m_watchModel->setFormat(row, static_cast<NumberFormat>(i));
            }
        });
    }
    menu.addActions(actions());
    menu.exec(event->globalPos());
}

void WatchView::saveExpanded(const QModelIndex &parent)
{
    for (int row = 0; row < model()->rowCount(parent); ++row) {
        const QModelIndex index = model()->index(row, 0, parent);
        if (isExpanded(index)) {
            m_expanded.insert(m_watchModel->pathOf(index));
            saveExpanded(index);
        }
    }
}

void WatchView::restoreExpanded(const QModelIndex &parent)
{
    for (int row = 0; row < model()->rowCount(parent); ++row) {
        const QModelIndex index = model()->index(row, 0, parent);
        if (m_expanded.contains(m_watchModel->pathOf(index))) {
            expand(index);
            restoreExpanded(index);
        }
    }
}
