#include "ui/SourcePanel.h"

#include "ui/AssemblyModel.h"
#include "ui/AssemblyView.h"
#include "ui/BreakpointList.h"
#include "ui/BreakpointModel.h"
#include "ui/CodeView.h"
#include "ui/SourcePart.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QScrollBar>
#include <QSplitter>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

namespace {

QString textOf(const QByteArray &bytes)
{
    return QString::fromLatin1(bytes.toBase64());
}

QByteArray bytesOf(const QJsonValue &value)
{
    return QByteArray::fromBase64(value.toString().toLatin1());
}

void shareSpace(QSplitter *splitter)
{
    splitter->setSizes(QList<int>(splitter->count(), 1000)); // only the ratio matters
}

} // namespace

SourcePanel::SourcePanel(BreakpointModel &breakpoints, QWidget *parent)
    : QGroupBox(tr("Source"), parent)
    , m_breakpoints(breakpoints)
    , m_controls(new QWidget(this))
    , m_breakpointButton(new QToolButton)
    , m_assemblyButton(new QToolButton)
    , m_windowButton(new QToolButton)
    , m_breakpointList(new BreakpointList(breakpoints, this))
    , m_rows(new QSplitter(Qt::Vertical))
    , m_empty(new QLabel(tr("Choose a file in the Files tab, or pause the program.")))
{
    m_assemblyModel = new AssemblyModel(
        [this](const QString &recordedPath) { return readSource(recordedPath); }, this);
    m_assembly = new AssemblyView(*m_assemblyModel, this);
    m_assembly->hide();
    m_rows->setChildrenCollapsible(false);
    m_active = addPart(addRow(), 0);
    // A click into the code makes its part the one for the next file.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        for (SourcePart *part : parts()) {
            if (now && part->isAncestorOf(now)) {
                activate(part);
            }
        }
    });

    m_breakpointButton->setObjectName(QStringLiteral("breakpointButton"));
    m_breakpointButton->setToolTip(tr("The breakpoints of all files"));
    connect(m_breakpointButton, &QToolButton::clicked, this,
            [this] { m_breakpointList->showBelow(*m_breakpointButton); });
    connect(m_breakpointList, &BreakpointList::opened, this, &SourcePanel::openFile);
    connect(m_breakpointList, &BreakpointList::switchRequested, this,
            &SourcePanel::breakpointSwitchRequested);
    connect(m_breakpointList, &BreakpointList::allOnRequested, this,
            &SourcePanel::allBreakpointsRequested);
    connect(&breakpoints, &BreakpointModel::changed, this, &SourcePanel::showBreakpoints);
    showBreakpoints();
    m_assemblyButton->setObjectName(QStringLiteral("assemblyButton"));
    m_assemblyButton->setText(tr("Assembly"));
    m_assemblyButton->setToolTip(tr("The machine code of the program, and the registers of the "
                                    "processor"));
    m_assemblyButton->setCheckable(true);
    connect(m_assemblyButton, &QToolButton::toggled, this, &SourcePanel::showAssembly);
    m_windowButton->setObjectName(QStringLiteral("sourceWindow"));
    m_windowButton->setText(tr("Own window"));
    m_windowButton->setCheckable(true);
    connect(m_windowButton, &QToolButton::toggled, this, &SourcePanel::ownWindowRequested);

    m_empty->setObjectName(QStringLiteral("dim"));
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setWordWrap(true);
    // In the line of the title, so that the files start right below it.
    m_controls->installEventFilter(this);
    auto *controls = new QHBoxLayout(m_controls);
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setSpacing(6);
    controls->addWidget(m_breakpointButton);
    controls->addWidget(m_assemblyButton);
    controls->addWidget(m_windowButton);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_rows, 1);
    layout->addWidget(m_empty, 1);
    addKeys();
    updateEmpty();
}

SourcePanel::~SourcePanel()
{
    // Focus and tabs still change while the widgets are deleted.
    disconnect(qApp, nullptr, this, nullptr);
    for (SourcePart *part : parts()) {
        disconnect(part, nullptr, this, nullptr);
    }
}

void SourcePanel::addKeys()
{
    // Only while the panel is visible.
    const auto addKey = [this](const QKeySequence &key, auto function) {
        auto *action = new QAction(this);
        action->setShortcut(key);
        connect(action, &QAction::triggered, this, function);
        addAction(action);
    };
    addKey(QKeySequence::Find, [this] { m_active->openSearchBar(); });
    addKey(Qt::Key_F3, [this] { m_active->searchNext(false); });
    addKey(Qt::SHIFT | Qt::Key_F3, [this] { m_active->searchNext(true); });
}

void SourcePanel::placeControls()
{
    constexpr int Right = 10;
    constexpr int TitleWidth = 80;
    const QSize size = m_controls->sizeHint();
    m_controls->setGeometry(width() - size.width() - Right, 0, size.width(), size.height());
    setMinimumWidth(TitleWidth + size.width() + Right);
}

void SourcePanel::resizeEvent(QResizeEvent *event)
{
    QGroupBox::resizeEvent(event);
    placeControls();
}

bool SourcePanel::eventFilter(QObject *object, QEvent *event)
{
    // A button has another text or font.
    if (object == m_controls && event->type() == QEvent::LayoutRequest) {
        placeControls();
    }
    return QGroupBox::eventFilter(object, event);
}

void SourcePanel::setOwnWindow(bool ownWindow)
{
    m_windowButton->setChecked(ownWindow);
}

void SourcePanel::closeEvent(QCloseEvent *event)
{
    // Later, because this window is still being closed. Ignoring the event
    // instead would also stop the application from quitting.
    QMetaObject::invokeMethod(
        this, [this] { m_windowButton->setChecked(false); }, Qt::QueuedConnection);
    event->accept();
}

QSplitter *SourcePanel::rowAt(int index) const
{
    return qobject_cast<QSplitter *>(m_rows->widget(index));
}

QSplitter *SourcePanel::rowOf(const SourcePart *part) const
{
    return qobject_cast<QSplitter *>(part->parentWidget());
}

std::vector<SourcePart *> SourcePanel::parts() const
{
    std::vector<SourcePart *> result;
    for (int row = 0; row < m_rows->count(); ++row) {
        for (int i = 0; i < rowAt(row)->count(); ++i) {
            result.push_back(qobject_cast<SourcePart *>(rowAt(row)->widget(i)));
        }
    }
    return result;
}

std::vector<SourcePage *> SourcePanel::pages() const
{
    std::vector<SourcePage *> result;
    for (const SourcePart *part : parts()) {
        const std::vector<SourcePage *> own = part->pages();
        result.insert(result.end(), own.begin(), own.end());
    }
    return result;
}

QSplitter *SourcePanel::addRow()
{
    auto *row = new QSplitter(Qt::Horizontal);
    row->setChildrenCollapsible(false);
    m_rows->addWidget(row);
    return row;
}

SourcePart *SourcePanel::addPart(QSplitter *row, int index)
{
    auto *part = new SourcePart;
    row->insertWidget(index, part);
    connect(part, &SourcePart::currentPageChanged, this, [this, part](SourcePage *page) {
        load(page);
        if (part == m_active) {
            emit fileShown(page->recordedPath());
        }
    });
    connect(part, &SourcePart::clicked, this, [this, part] { activate(part); });
    connect(part, &SourcePart::menuRequested, this,
            [this, part](const QString &recordedPath, const QPoint &position) {
                showMenu(part, recordedPath, position);
            });
    connect(part, &SourcePart::assemblyClosed, this,
            [this] { m_assemblyButton->setChecked(false); });
    connect(part, &SourcePart::emptied, this, [this, part] {
        if (parts().size() > 1) {
            removePart(part);
        }
        updateEmpty();
    });
    return part;
}

void SourcePanel::removePart(SourcePart *part)
{
    QSplitter *row = rowOf(part);
    const bool wasActive = part == m_active;
    const int index = row->indexOf(part);
    disconnect(part, nullptr, this, nullptr);
    part->hide();
    part->setParent(nullptr);
    part->deleteLater(); // it may have asked for this itself
    SourcePart *next = nullptr;
    if (row->count() > 0) {
        next = qobject_cast<SourcePart *>(row->widget(std::max(index - 1, 0)));
    } else {
        delete row;
        next = parts().front();
    }
    if (wasActive) {
        m_active = nullptr;
    }
    activate(wasActive ? next : m_active);
}

void SourcePanel::removeAllParts()
{
    while (parts().size() > 1) {
        removePart(parts().back());
    }
    for (SourcePage *page : pages()) {
        delete page;
    }
}

void SourcePanel::activate(SourcePart *part)
{
    const std::vector<SourcePart *> all = parts();
    for (SourcePart *other : all) {
        other->setInactive(other != part);
    }
    if (part != m_active) {
        m_active = part;
        if (const SourcePage *page = part->currentPage()) {
            emit fileShown(page->recordedPath());
        }
    }
}

SourcePart *SourcePanel::addPartBeside(SourcePart *part, Qt::Orientation direction)
{
    QSplitter *row = rowOf(part);
    SourcePart *added = nullptr;
    if (direction == Qt::Horizontal) {
        added = addPart(row, row->indexOf(part) + 1);
        shareSpace(row);
    } else {
        added = addPart(addRow(), 0);
        shareSpace(m_rows);
    }
    return added;
}

void SourcePanel::splitAssembly(SourcePart *part, Qt::Orientation direction)
{
    if (!part->assembly()) {
        return;
    }
    SourcePart *added = addPartBeside(part, direction);
    part->removeAssembly();
    added->addAssembly(m_assembly);
    added->showAssembly();
    activate(added);
    m_assembly->setFocus();
}

SourcePart *SourcePanel::partWithAssembly() const
{
    const std::vector<SourcePart *> all = parts();
    const auto found = std::find_if(all.begin(), all.end(), [](const SourcePart *part) {
        return part->assembly() != nullptr;
    });
    return found == all.end() ? nullptr : *found;
}

bool SourcePanel::isAssemblyActive() const
{
    return isVisible() && m_active->isAssemblyInFront();
}

void SourcePanel::showAssembly(bool shown)
{
    SourcePart *part = partWithAssembly();
    if (shown && !part) {
        findPlaceInAssembly(); // before it covers the file
        m_active->addAssembly(m_assembly);
        m_active->showAssembly();
        updateEmpty();
        m_assembly->setFocus();
    } else if (!shown && part) {
        part->removeAssembly();
        m_assembly->setParent(this);
        m_assembly->hide();
        if (part->pages().empty() && parts().size() > 1) {
            removePart(part);
        }
        updateEmpty();
    }
    emit assemblyShown(shown);
}

void SourcePanel::findPlaceInAssembly()
{
    std::optional<quint32> address = m_assembly->heldAddress();
    if (const SourcePage *page = m_active->currentPage(); !address && page && m_symbols) {
        const std::vector<std::string> &files = m_symbols->sourceFiles();
        const auto file
            = std::find(files.begin(), files.end(), page->recordedPath().toStdString());
        if (file != files.end()) {
            const std::optional<LineMapping> place = m_symbols->breakpointFor(
                {static_cast<std::uint32_t>(file - files.begin()),
                 static_cast<std::uint32_t>(page->code()->textCursor().blockNumber() + 1)});
            address = place ? std::optional<quint32>(place->address) : std::nullopt;
        }
    }
    if (address) {
        // Its size is only known after it is shown.
        QTimer::singleShot(0, m_assembly,
                           [view = m_assembly, where = *address] { view->showAddress(where); });
    }
}

QStringList SourcePanel::readSource(const QString &recordedPath) const
{
    const std::optional<QString> code = SourcePage::read(m_finder.find(recordedPath));
    return code ? code->split(QLatin1Char('\n')) : QStringList();
}

void SourcePanel::setSymbols(const std::shared_ptr<const ElfSymbols> &symbols)
{
    m_symbols = symbols;
    m_assemblyModel->setSymbols(symbols);
}

void SourcePanel::split(SourcePart *part, const QString &recordedPath, Qt::Orientation direction)
{
    const SourcePage *page = part->find(recordedPath);
    if (!page) {
        return;
    }
    SourcePart *added = addPartBeside(part, direction);
    const CodeView *code = page->code();
    CodeView *copy = open(added, recordedPath)->code();
    activate(added);
    // At the same place. The size is only known after it is shown.
    QTimer::singleShot(0, copy, [copy, top = code->verticalScrollBar()->value()] {
        copy->verticalScrollBar()->setValue(top);
    });
    copy->setFocus();
}

void SourcePanel::closeSplit(SourcePart *part)
{
    const std::vector<SourcePart *> all = parts();
    QSplitter *row = rowOf(part);
    const int index = row->indexOf(part);
    SourcePart *target = row->count() > 1
        ? qobject_cast<SourcePart *>(row->widget(index > 0 ? index - 1 : 1))
        : *std::find_if(all.begin(), all.end(), [&](const auto *other) { return other != part; });
    for (SourcePage *page : part->pages()) {
        if (!target->find(page->recordedPath())) {
            target->add(page);
        }
    }
    if (part->assembly()) {
        part->removeAssembly();
        target->addAssembly(m_assembly);
    }
    removePart(part);
    activate(target);
}

void SourcePanel::showMenu(SourcePart *part, const QString &recordedPath,
                           const QPoint &globalPosition)
{
    auto *menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("sourceMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QAction *right = menu->addAction(tr("Split right"));
    const bool isAssembly = recordedPath.isEmpty();
    const bool canSplit = !isAssembly || !part->pages().empty(); // something must stay
    right->setEnabled(canSplit && rowOf(part)->count() < MaxPartsInRow);
    QAction *down = menu->addAction(tr("Split down"));
    down->setEnabled(canSplit && m_rows->count() < MaxRows);
    menu->addSeparator();
    QAction *close = menu->addAction(tr("Close split"));
    close->setEnabled(parts().size() > 1);
    // Another program can be loaded while the menu is open.
    const auto connectTo = [this, part = QPointer(part)](QAction *action, auto function) {
        connect(action, &QAction::triggered, this, [part, function] {
            if (part) {
                function(part.data());
            }
        });
    };
    const auto splitTo = [this, isAssembly, recordedPath](Qt::Orientation direction) {
        return [this, isAssembly, recordedPath, direction](SourcePart *which) {
            if (isAssembly) {
                splitAssembly(which, direction);
            } else {
                split(which, recordedPath, direction);
            }
        };
    };
    connectTo(right, splitTo(Qt::Horizontal));
    connectTo(down, splitTo(Qt::Vertical));
    connectTo(close, [this](SourcePart *which) { closeSplit(which); });
    menu->popup(globalPosition);
}

void SourcePanel::setBreakpointCapacity(std::optional<int> count)
{
    m_breakpointCapacity = count;
    showBreakpoints();
}

void SourcePanel::showBreakpoints()
{
    const int on = m_breakpoints.onCount();
    m_breakpointButton->setText(
        (m_breakpointCapacity ? tr("%1 of %2 breakpoints").arg(on).arg(*m_breakpointCapacity)
                              : tr("Breakpoints: %1").arg(m_breakpoints.rowCount()))
        + QStringLiteral(" \u25BE"));
    for (const SourcePage *page : pages()) {
        const QString &path = page->recordedPath();
        page->code()->setBreakpoints(m_breakpoints.possibleLines(path),
                                     m_breakpoints.linesOf(path));
    }
    QMap<quint32, bool> places;
    for (const BreakpointModel::Breakpoint &breakpoint : m_breakpoints.breakpoints()) {
        places[breakpoint.address] = breakpoint.isOn;
    }
    m_assemblyModel->setBreakpoints(places);
}

void SourcePanel::updateEmpty()
{
    const bool isEmpty = pages().empty() && !partWithAssembly();
    m_rows->setVisible(!isEmpty);
    m_empty->setVisible(isEmpty);
}

void SourcePanel::setProgram(const QString &programPath)
{
    m_assemblyButton->setChecked(false);
    removeAllParts();
    m_heldPath.clear();
    m_heldLine = 0;
    m_assembly->setHeldAddress(std::nullopt);
    m_programPath = programPath;
    m_finder.setProgram(programPath);
    updateEmpty();
}

void SourcePanel::reload()
{
    for (SourcePage *page : pages()) {
        load(page);
    }
    m_assemblyModel->forgetSources();
}

void SourcePanel::load(SourcePage *page) const
{
    page->load(m_finder, QFileInfo(m_programPath).lastModified());
}

SourcePage *SourcePanel::open(SourcePart *part, const QString &recordedPath)
{
    if (SourcePage *page = part->find(recordedPath)) {
        part->show(page);
        return page;
    }
    auto *page = new SourcePage(recordedPath);
    connect(page, &SourcePage::searchRequested, this,
            [this, recordedPath] { search(recordedPath); });
    connect(page->code(), &CodeView::breakpointClicked, this,
            [this, recordedPath](int line) { emit breakpointClicked(recordedPath, line); });
    page->code()->setBreakpoints(m_breakpoints.possibleLines(recordedPath),
                                 m_breakpoints.linesOf(recordedPath));
    part->add(page);
    part->show(page);
    updateEmpty();
    load(page);
    if (recordedPath == m_heldPath) {
        page->setHeldLine(m_heldLine);
    }
    return page;
}

SourcePart *SourcePanel::partShowing(const QString &recordedPath) const
{
    const auto isShowing = [&](const SourcePart *part) {
        const SourcePage *page = part->currentPage();
        return page && page->recordedPath() == recordedPath;
    };
    if (isShowing(m_active)) {
        return m_active;
    }
    const std::vector<SourcePart *> all = parts();
    const auto found = std::find_if(all.begin(), all.end(), isShowing);
    return found == all.end() ? nullptr : *found;
}

SourcePart *SourcePanel::partWith(const QString &recordedPath) const
{
    if (SourcePart *part = partShowing(recordedPath)) {
        return part;
    }
    if (m_active->find(recordedPath)) {
        return m_active;
    }
    const std::vector<SourcePart *> all = parts();
    const auto found = std::find_if(all.begin(), all.end(), [&](const SourcePart *part) {
        return part->find(recordedPath) != nullptr;
    });
    return found == all.end() ? nullptr : *found;
}

void SourcePanel::openFile(const QString &recordedPath, int line)
{
    if (SourcePart *part = partShowing(recordedPath)) {
        activate(part);
    }
    const SourcePage *page = open(m_active, recordedPath);
    if (line > 0) {
        page->code()->showLine(line, true);
    }
}

void SourcePanel::showHeldLine(const QString &recordedPath, int line)
{
    clearHeldLine();
    m_heldPath = recordedPath;
    m_heldLine = line;
    // The other parts stay as they are, also with another place of this file.
    SourcePart *part = partWith(recordedPath);
    if (!part) {
        part = m_active;
    }
    // The machine code stays in front, if the user looks at it.
    const SourcePage *shown = part->isAssemblyInFront() ? part->find(recordedPath)
                                                        : open(part, recordedPath);
    for (SourcePage *page : pages()) {
        if (page->recordedPath() == recordedPath) {
            load(page);
            page->setHeldLine(line);
        }
    }
    if (shown) {
        shown->code()->showLine(line);
    }
}

void SourcePanel::showHeldAddress(quint32 address)
{
    m_assembly->setHeldAddress(address);
}

void SourcePanel::returnToHeldLine()
{
    if (SourcePart *assembly = partWithAssembly(); assembly && assembly->isAssemblyInFront()) {
        m_assembly->setHeldAddress(m_assembly->heldAddress());
        if (assembly == partWith(m_heldPath) || !partWith(m_heldPath)) {
            return; // it covers the source code
        }
    }
    SourcePart *part = m_heldLine > 0 ? partWith(m_heldPath) : nullptr;
    if (!part) {
        return;
    }
    // Its size is only known after it is shown.
    CodeView *code = open(part, m_heldPath)->code();
    QTimer::singleShot(0, code, [code, line = m_heldLine] { code->showLine(line); });
}

void SourcePanel::clearHeldLine()
{
    m_heldPath.clear();
    m_heldLine = 0;
    m_assembly->setHeldAddress(std::nullopt);
    for (SourcePage *page : pages()) {
        page->setHeldLine(0);
    }
}

void SourcePanel::search(const QString &recordedPath)
{
    const QString name = recordedPath.mid(recordedPath.lastIndexOf(QLatin1Char('/')) + 1);
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Find %1").arg(name), QFileInfo(m_programPath).absolutePath(),
        QStringLiteral("%1 (%1)").arg(name));
    if (path.isEmpty()) {
        return;
    }
    if (!m_finder.learn(recordedPath, path)) {
        QMessageBox::warning(this, tr("Another file"),
                             tr("The program was built from a file with the name %1.").arg(name));
        return;
    }
    reload(); // others may be found now, too
}

QJsonObject SourcePanel::saveState() const
{
    QJsonArray rows;
    for (int i = 0; i < m_rows->count(); ++i) {
        const QSplitter *row = rowAt(i);
        QJsonArray rowParts;
        for (int column = 0; column < row->count(); ++column) {
            const auto *part = qobject_cast<SourcePart *>(row->widget(column));
            QJsonArray files;
            for (const SourcePage *page : part->pages()) {
                files.append(page->recordedPath());
            }
            const SourcePage *current = part->currentPage();
            rowParts.append(QJsonObject{
                {QStringLiteral("files"), files},
                {QStringLiteral("current"), current ? current->recordedPath() : QString()},
                {QStringLiteral("assembly"), part->assembly() != nullptr},
                {QStringLiteral("active"), part == m_active}});
        }
        rows.append(QJsonObject{{QStringLiteral("parts"), rowParts},
                                {QStringLiteral("widths"), textOf(row->saveState())}});
    }
    return {{QStringLiteral("rows"), rows},
            {QStringLiteral("heights"), textOf(m_rows->saveState())},
            {QStringLiteral("folders"), m_finder.saveState()}};
}

void SourcePanel::restoreState(const QJsonObject &state)
{
    m_finder.restoreState(state[QLatin1String("folders")].toArray());
    // Before the panel could be split, the state was that of its only part.
    const QJsonArray rows = state.contains(QLatin1String("rows"))
        ? state[QLatin1String("rows")].toArray()
        : QJsonArray{QJsonObject{{QStringLiteral("parts"), QJsonArray{state}}}};
    SourcePart *active = nullptr;
    bool isFirst = true; // the first part is always there
    for (const QJsonValue &savedRow : rows) {
        QSplitter *row = nullptr;
        for (const QJsonValue &saved : savedRow[QLatin1String("parts")].toArray()) {
            QStringList files;
            for (const QJsonValue &file : saved[QLatin1String("files")].toArray()) {
                if (!file.toString().isEmpty()) {
                    files.append(file.toString());
                }
            }
            const bool hasAssembly
                = saved[QLatin1String("assembly")].toBool() && !partWithAssembly();
            if ((files.isEmpty() && !hasAssembly) || (row && row->count() >= MaxPartsInRow)
                || (!row && !isFirst && m_rows->count() >= MaxRows)) {
                continue;
            }
            SourcePart *part = nullptr;
            if (isFirst) {
                part = m_active;
                row = rowOf(part);
                isFirst = false;
            } else {
                row = row ? row : addRow();
                part = addPart(row, row->count());
            }
            for (const QString &file : files) {
                open(part, file);
            }
            if (hasAssembly) {
                m_active = part;
                m_assemblyButton->setChecked(true);
            }
            if (SourcePage *current = part->find(saved[QLatin1String("current")].toString())) {
                part->show(current);
            }
            if (saved[QLatin1String("active")].toBool()) {
                active = part;
            }
        }
        if (row) {
            row->restoreState(bytesOf(savedRow[QLatin1String("widths")]));
        }
    }
    m_rows->restoreState(bytesOf(state[QLatin1String("heights")]));
    activate(active ? active : m_active);
    updateEmpty();
}
