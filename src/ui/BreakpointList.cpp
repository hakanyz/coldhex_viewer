#include "ui/BreakpointList.h"

#include "ui/BreakpointModel.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeView>

#include <algorithm>

namespace {

constexpr int Width = 340;
constexpr int MaxRows = 12; // more rows scroll

} // namespace

BreakpointList::BreakpointList(BreakpointModel &model, QWidget *parent)
    : QFrame(parent, Qt::Popup)
    , m_model(model)
    , m_view(new QTreeView)
    , m_empty(new QLabel(tr("Click beside a line number to set a breakpoint.")))
    , m_allOn(new QPushButton(tr("All on")))
    , m_allOff(new QPushButton(tr("All off")))
    , m_removeAll(new QPushButton(tr("Remove all")))
{
    setObjectName(QStringLiteral("breakpointList"));
    setFrameShape(StyledPanel);
    m_view->setObjectName(QStringLiteral("breakpoints"));
    m_view->setModel(&model);
    m_view->setRootIsDecorated(false);
    m_view->setUniformRowHeights(true);
    m_view->setSelectionMode(QAbstractItemView::NoSelection);
    m_view->setHeaderHidden(true);
    m_view->header()->setStretchLastSection(false);
    m_view->header()->setMinimumSectionSize(20);
    m_view->header()->setSectionResizeMode(BreakpointModel::Place, QHeaderView::Stretch);
    m_view->header()->resizeSection(BreakpointModel::State, 28);
    m_view->header()->resizeSection(BreakpointModel::Remove, 28);
    connect(m_view, &QTreeView::clicked, this, [this](const QModelIndex &index) {
        const BreakpointModel::Breakpoint breakpoint
            = m_model.breakpoints().at(static_cast<std::size_t>(index.row()));
        switch (index.column()) {
        case BreakpointModel::State:
            emit switchRequested(breakpoint.path, breakpoint.line, !breakpoint.isOn);
            break;
        case BreakpointModel::Remove:
            m_model.remove(index.row());
            break;
        default:
            hide();
            emit opened(breakpoint.path, breakpoint.line);
            break;
        }
    });
    m_empty->setObjectName(QStringLiteral("dim"));
    m_empty->setWordWrap(true);
    connect(m_allOn, &QPushButton::clicked, this, &BreakpointList::allOnRequested);
    connect(m_allOff, &QPushButton::clicked, &model, &BreakpointModel::turnAllOff);
    connect(m_removeAll, &QPushButton::clicked, &model, &BreakpointModel::removeAll);
    connect(&model, &BreakpointModel::changed, this, &BreakpointList::update);

    auto *buttons = new QHBoxLayout;
    buttons->addWidget(m_allOn);
    buttons->addWidget(m_allOff);
    buttons->addStretch();
    buttons->addWidget(m_removeAll);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_empty);
    layout->addWidget(m_view);
    layout->addLayout(buttons);
    update();
}

void BreakpointList::update()
{
    const int rows = m_model.rowCount();
    m_empty->setVisible(rows == 0);
    m_view->setVisible(rows > 0);
    if (rows > 0) {
        m_view->setFixedHeight(std::min(rows, MaxRows) * m_view->sizeHintForRow(0)
                               + 2 * m_view->frameWidth());
    }
    const int on = static_cast<int>(
        std::count_if(m_model.breakpoints().begin(), m_model.breakpoints().end(),
                      [](const auto &breakpoint) { return breakpoint.isOn; }));
    m_allOn->setEnabled(on < rows);
    m_allOff->setEnabled(on > 0);
    m_removeAll->setEnabled(rows > 0);
    if (isVisible()) {
        resize(Width, sizeHint().height());
    }
}

void BreakpointList::showBelow(const QWidget &button)
{
    resize(Width, sizeHint().height());
    move(button.mapToGlobal(QPoint(button.width() - Width, button.height() + 2)));
    show();
}
