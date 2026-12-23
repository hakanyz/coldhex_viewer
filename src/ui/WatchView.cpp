#include "ui/WatchView.h"

#include "ui/ExpressionEdit.h"
#include "ui/Theme.h"
#include "ui/WatchTreeModel.h"

#include <QAction>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QHeaderView>
#include <QKeyEvent>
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
        if (index.column() == WatchTreeModel::NameColumn) {
            auto *edit = new ExpressionEdit(parent);
            edit->setSymbols(qobject_cast<const WatchTreeModel *>(index.model())->symbols());
            return edit;
        }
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
        } else if (auto *edit = qobject_cast<QLineEdit *>(editor);
                   edit && edit->isModified() && !edit->property("rejected").toBool()) {
            // Leaving the cell without typing must not write the old value back.
            model->setData(index, edit->text());
        }
    }

    // An expression is often longer than the first column.
    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option,
                              const QModelIndex &index) const override
    {
        QStyledItemDelegate::updateEditorGeometry(editor, option, index);
        if (index.column() == WatchTreeModel::NameColumn) {
            QRect geometry = editor->geometry();
            geometry.setRight(editor->parentWidget()->width() - 1);
            editor->setGeometry(geometry);
        }
    }

protected:
    // Enter on a wrong expression keeps the editor open.
    bool eventFilter(QObject *object, QEvent *event) override
    {
        auto *edit = qobject_cast<ExpressionEdit *>(object);
        if (edit && event->type() == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent *>(event)->key();
            if (key == Qt::Key_Return || key == Qt::Key_Enter) {
                auto *view = qobject_cast<WatchView *>(parent());
                if (view->model()->setData(view->currentIndex(), edit->text())) {
                    edit->setModified(false); // it is stored already
                    emit closeEditor(edit);
                } else {
                    edit->setRejected(true);
                }
                return true;
            }
        }
        return QStyledItemDelegate::eventFilter(object, event);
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

    // One click is enough for the add row.
    connect(this, &QTreeView::clicked, this, [this](const QModelIndex &index) {
        if (m_watchModel->isAddRow(index)) {
            addExpression();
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
    model->showAddRow();
    const auto spanAddRow = [this] {
        setFirstColumnSpanned(m_watchModel->addRowIndex().row(), {}, true);
    };
    spanAddRow();
    connect(model, &QAbstractItemModel::modelReset, this, [this, schedule, spanAddRow] {
        spanAddRow();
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

void WatchView::addExpression()
{
    const QModelIndex row = m_watchModel->addRowIndex();
    scrollTo(row);
    setCurrentIndex(row);
    edit(row);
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
    QMenu menu(this);
    menu.addAction(tr("Add expression"), this, &WatchView::addExpression);
    if (!index.isValid() || m_watchModel->isAddRow(index)) {
        menu.exec(event->globalPos());
        return;
    }
    menu.addSeparator();
    QMenu *formats = menu.addMenu(tr("Format"));
    const QStringList names = WatchTreeModel::formatNames();
    for (int i = 0; i < names.size(); ++i) {
        formats->addAction(names[i], this, [this, i] {
            for (const QModelIndex &row : selectionModel()->selectedRows()) {
                m_watchModel->setFormat(row, static_cast<NumberFormat>(i));
            }
        });
    }
    // For use in an expression.
    const QString name = m_watchModel->expressionName(index);
    if (!name.isEmpty()) {
        menu.addAction(tr("Copy name"), this, [name] { QGuiApplication::clipboard()->setText(name); });
    }
    if (m_watchModel->isExpression(index)) {
        menu.addAction(tr("Edit expression"), this,
                       [this, index] { edit(index.siblingAtColumn(WatchTreeModel::NameColumn)); });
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
