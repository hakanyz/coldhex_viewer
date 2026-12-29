#include "ui/AssemblyView.h"

#include "ui/AssemblyModel.h"
#include "ui/Theme.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTimer>

#include <algorithm>

namespace {

constexpr QColor LineText(0x7A, 0xA8, 0x74);
constexpr QColor AddressText(0x7C, 0x80, 0x87);
constexpr QColor MnemonicText(0x6C, 0xA9, 0xE8);
constexpr QColor HeldLine(0x4A, 0x3F, 0x1C);
constexpr int Margin = 34; // for the breakpoint and the arrow
constexpr int MnemonicWidth = 9; // both in characters
constexpr int OperandWidth = 20;

class AssemblyDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    // Set by the view.
    QPersistentModelIndex held;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override
    {
        return {Margin + 60 * option.fontMetrics.averageCharWidth(), option.fontMetrics.height()};
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        painter->save();
        painter->setFont(option.font);
        const QRect rect = option.rect;
        if (index == held) {
            painter->fillRect(rect, HeldLine);
        } else if (option.state & QStyle::State_Selected) {
            painter->fillRect(rect, option.palette.highlight());
        }
        const auto draw = [&](int x, const QColor &color, const QString &text) {
            painter->setPen(color);
            painter->drawText(QRect(x, rect.top(), rect.right() - x, rect.height()),
                              Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, text);
        };
        using Kind = AssemblyListing::Row::Kind;
        const auto kind = static_cast<Kind>(index.data(AssemblyModel::KindRole).toInt());
        const int left = rect.left();
        if (kind == Kind::Function) {
            QFont font = option.font;
            font.setBold(true);
            painter->setFont(font);
            draw(left + 6, theme::Text, index.data().toString());
        } else if (kind == Kind::Line) {
            draw(left + 6, LineText, index.data().toString());
        } else {
            drawMarks(*painter, rect, index);
            const int space = option.fontMetrics.horizontalAdvance(QLatin1Char('0'));
            const QString address = index.data(AssemblyModel::AddressRole).toString();
            const QString mnemonic = index.data(AssemblyModel::MnemonicRole).toString();
            const QString operands = index.data(AssemblyModel::OperandsRole).toString();
            const QString comment = index.data(AssemblyModel::CommentRole).toString();
            int x = left + Margin;
            draw(x, AddressText, address);
            x += (static_cast<int>(address.size()) + 2) * space;
            draw(x, MnemonicText, mnemonic);
            x += std::max(MnemonicWidth, static_cast<int>(mnemonic.size()) + 1) * space;
            draw(x, theme::Text, operands);
            if (!comment.isEmpty()) {
                x += std::max(OperandWidth, static_cast<int>(operands.size()) + 2) * space;
                draw(x, AddressText, comment);
            }
        }
        painter->restore();
    }

private:
    void drawMarks(QPainter &painter, const QRect &rect, const QModelIndex &index) const
    {
        painter.setRenderHint(QPainter::Antialiasing);
        const double y = rect.top() + rect.height() / 2.0;
        if (const QVariant isOn = index.data(AssemblyModel::BreakpointRole); isOn.isValid()) {
            painter.setPen(QPen(theme::Error, 1.5));
            painter.setBrush(isOn.toBool() ? QBrush(theme::Error) : QBrush());
            painter.drawEllipse(QPointF(rect.left() + 11, y), 4.5, 4.5);
        }
        if (index == held) {
            const double x = rect.left() + 22;
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme::Warning);
            painter.drawPolygon(QPolygonF({{x, y - 5}, {x + 7, y}, {x, y + 5}}));
        }
    }
};

} // namespace

AssemblyView::AssemblyView(AssemblyModel &model, QWidget *parent)
    : QListView(parent)
    , m_model(model)
{
    setObjectName(QStringLiteral("assembly"));
    setModel(&model);
    setItemDelegate(new AssemblyDelegate(this));
    setFont(theme::fixedFont());
    setUniformItemSizes(true);
    setSelectionMode(ExtendedSelection);
    setVerticalScrollMode(ScrollPerItem);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(&model, &QAbstractItemModel::modelReset, this, &AssemblyView::showHeld);
    auto *copy = new QAction(tr("Copy"), this);
    copy->setShortcut(QKeySequence::Copy);
    copy->setShortcutContext(Qt::WidgetShortcut);
    connect(copy, &QAction::triggered, this, &AssemblyView::copySelected);
    addAction(copy);
    setContextMenuPolicy(Qt::ActionsContextMenu);
}

void AssemblyView::setHeldAddress(std::optional<quint32> address)
{
    m_heldAddress = address;
    showHeld();
}

void AssemblyView::showHeld()
{
    static_cast<AssemblyDelegate *>(itemDelegate())->held
        = m_heldAddress ? m_model.indexOf(*m_heldAddress) : QModelIndex();
    if (m_heldAddress) {
        showAddress(*m_heldAddress);
    }
    viewport()->update();
}

void AssemblyView::showAddress(quint32 address)
{
    const QModelIndex index = m_model.indexOf(address);
    if (!index.isValid()) {
        return;
    }
    setCurrentIndex(index);
    // A step must not move everything, so only if it is not well visible.
    const int row = index.row();
    const auto isVisible = [&](int other) {
        const QRect rect = visualRect(m_model.index(std::clamp(other, 0, m_model.rowCount() - 1)));
        return viewport()->rect().contains(rect.center());
    };
    if (!isVisible(row - 1) || !isVisible(row + 2)) {
        scrollTo(index, PositionAtCenter);
    }
}

void AssemblyView::copySelected() const
{
    QModelIndexList rows = selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end());
    QStringList lines;
    for (const QModelIndex &row : std::as_const(rows)) {
        lines.append(row.data().toString());
    }
    if (!lines.isEmpty()) {
        QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
    }
}
