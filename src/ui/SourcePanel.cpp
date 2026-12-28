#include "ui/SourcePanel.h"

#include "ui/BreakpointList.h"
#include "ui/BreakpointModel.h"
#include "ui/CodeView.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStringDecoder>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>

namespace {

constexpr qint64 MaxFileSize = 10 * 1024 * 1024;
constexpr qint64 TimeTolerance = 2; // seconds, some file systems are not exact

QString nameOf(const QString &path)
{
    return path.mid(path.lastIndexOf(QLatin1Char('/')) + 1);
}

// Older projects are often written in the code page of the system.
QString decoded(const QByteArray &bytes)
{
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString text = decoder(bytes);
    return decoder.hasError() ? QString::fromLocal8Bit(bytes) : text;
}

} // namespace

SourcePage::SourcePage(const QString &recordedPath, QWidget *parent)
    : QWidget(parent)
    , m_recordedPath(recordedPath)
    , m_notice(new QWidget)
    , m_noticeText(new QLabel)
    , m_searchButton(new QPushButton(tr("Find it...")))
    , m_code(new CodeView)
{
    m_notice->setObjectName(QStringLiteral("sourceNotice"));
    m_noticeText->setWordWrap(true);
    connect(m_searchButton, &QPushButton::clicked, this, &SourcePage::searchRequested);
    auto *noticeLayout = new QHBoxLayout(m_notice);
    noticeLayout->setContentsMargins(8, 4, 8, 4);
    noticeLayout->addWidget(m_noticeText, 1);
    noticeLayout->addWidget(m_searchButton);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_notice);
    layout->addWidget(m_code, 1);
    updateNotice();
}

void SourcePage::load(const SourceFinder &finder, const QDateTime &programTime)
{
    const QString path = finder.find(m_recordedPath);
    const QFileInfo info(path);
    if (path.isEmpty() || path != m_path || info.lastModified() != m_time) {
        m_path = path;
        m_time = path.isEmpty() ? QDateTime() : info.lastModified();
        QFile file(path);
        m_isReadable = !path.isEmpty() && info.size() <= MaxFileSize
            && file.open(QIODevice::ReadOnly);
        m_code->setCode(m_isReadable ? decoded(file.readAll()) : QString());
    }
    m_isNewer = m_isReadable && programTime.isValid()
        && programTime.secsTo(m_time) > TimeTolerance;
    updateNotice();
}

void SourcePage::setHeldLine(int line)
{
    m_code->setHeldLine(line);
    if (line > 0) {
        m_code->showLine(line);
    }
    updateNotice();
}

void SourcePage::updateNotice()
{
    const QString name = nameOf(m_recordedPath);
    QString text;
    if (!m_isReadable) {
        text = m_path.isEmpty() ? tr("%1 was not found on this computer.").arg(name)
                                : tr("%1 cannot be read.").arg(name);
        if (m_code->heldLine() > 0) {
            text += QLatin1Char(' ') + tr("The program is in line %1.").arg(m_code->heldLine());
        }
    } else if (m_isNewer) {
        text = tr("%1 is newer than the program, so lines may be shifted.").arg(name);
    }
    m_noticeText->setText(text);
    m_searchButton->setVisible(!m_isReadable);
    m_notice->setVisible(!text.isEmpty());
    m_notice->setToolTip(QDir::toNativeSeparators(m_path.isEmpty() ? m_recordedPath : m_path));
}

SourcePanel::SourcePanel(BreakpointModel &breakpoints, QWidget *parent)
    : QGroupBox(tr("Source"), parent)
    , m_breakpoints(breakpoints)
    , m_breakpointButton(new QToolButton)
    , m_breakpointList(new BreakpointList(breakpoints, this))
    , m_files(new QTabWidget)
    , m_empty(new QLabel(tr("Choose a file in the Files tab, or pause the program.")))
{
    m_files->setObjectName(QStringLiteral("sourceFiles"));
    m_files->setTabsClosable(true);
    m_files->setMovable(true);
    m_files->setDocumentMode(true);
    m_files->tabBar()->setDrawBase(false);
    connect(m_files, &QTabWidget::tabCloseRequested, this, [this](int index) {
        delete m_files->widget(index);
        updateEmpty();
    });
    connect(m_files, &QTabWidget::currentChanged, this, [this](int index) {
        if (SourcePage *page = pageAt(index)) {
            page->load(m_finder, QFileInfo(m_programPath).lastModified());
            emit fileShown(page->recordedPath());
            searchText(); // the marks belong to the current file
        }
    });
    m_breakpointButton->setObjectName(QStringLiteral("breakpointButton"));
    m_breakpointButton->setToolTip(tr("The breakpoints of all files"));
    m_files->setCornerWidget(m_breakpointButton);
    connect(m_breakpointButton, &QToolButton::clicked, this,
            [this] { m_breakpointList->showBelow(*m_breakpointButton); });
    connect(m_breakpointList, &BreakpointList::opened, this, &SourcePanel::openFile);
    connect(m_breakpointList, &BreakpointList::switchRequested, this,
            &SourcePanel::breakpointSwitchRequested);
    connect(m_breakpointList, &BreakpointList::allOnRequested, this,
            &SourcePanel::allBreakpointsRequested);
    connect(&breakpoints, &BreakpointModel::changed, this, &SourcePanel::showBreakpoints);
    showBreakpoints();
    m_empty->setObjectName(QStringLiteral("dim"));
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setWordWrap(true);
    createSearchBar();
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_files, 1);
    layout->addWidget(m_empty, 1);
    layout->addWidget(m_searchBar);
    updateEmpty();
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
    for (int i = 0; i < m_files->count(); ++i) {
        const QString &path = pageAt(i)->recordedPath();
        pageAt(i)->code()->setBreakpoints(m_breakpoints.possibleLines(path),
                                          m_breakpoints.linesOf(path));
    }
}

SourcePage *SourcePanel::pageAt(int index) const
{
    return qobject_cast<SourcePage *>(m_files->widget(index));
}

void SourcePanel::updateEmpty()
{
    m_files->setVisible(m_files->count() > 0);
    m_empty->setVisible(m_files->count() == 0);
    if (m_files->count() == 0) {
        m_searchBar->hide();
    }
}

void SourcePanel::setProgram(const QString &programPath)
{
    while (m_files->count() > 0) {
        delete m_files->widget(0);
    }
    m_programPath = programPath;
    m_finder.setProgram(programPath);
    updateEmpty();
}

void SourcePanel::reload()
{
    loadPages();
}

void SourcePanel::loadPages()
{
    const QDateTime programTime = QFileInfo(m_programPath).lastModified();
    for (int i = 0; i < m_files->count(); ++i) {
        pageAt(i)->load(m_finder, programTime);
    }
}

SourcePage *SourcePanel::open(const QString &recordedPath)
{
    for (int i = 0; i < m_files->count(); ++i) {
        if (pageAt(i)->recordedPath() == recordedPath) {
            m_files->setCurrentIndex(i);
            return pageAt(i);
        }
    }
    auto *page = new SourcePage(recordedPath);
    connect(page, &SourcePage::searchRequested, this,
            [this, recordedPath] { search(recordedPath); });
    connect(page->code(), &CodeView::breakpointClicked, this,
            [this, recordedPath](int line) { emit breakpointClicked(recordedPath, line); });
    page->code()->setBreakpoints(m_breakpoints.possibleLines(recordedPath),
                                 m_breakpoints.linesOf(recordedPath));
    const int index = m_files->addTab(page, nameOf(recordedPath));
    m_files->setTabToolTip(index, recordedPath);
    m_files->setCurrentIndex(index);
    updateEmpty();
    page->load(m_finder, QFileInfo(m_programPath).lastModified());
    return page;
}

void SourcePanel::openFile(const QString &recordedPath, int line)
{
    SourcePage *page = open(recordedPath);
    if (line > 0) {
        page->code()->showLine(line, true);
    }
}

CodeView *SourcePanel::currentCode() const
{
    const SourcePage *page = pageAt(m_files->currentIndex());
    return page ? page->code() : nullptr;
}

void SourcePanel::createSearchBar()
{
    m_searchBar = new QWidget;
    m_searchBar->setObjectName(QStringLiteral("sourceSearchBar"));
    m_searchEdit = new QLineEdit;
    m_searchEdit->setObjectName(QStringLiteral("sourceSearch"));
    m_searchEdit->setPlaceholderText(tr("Find in this file"));
    m_searchEdit->installEventFilter(this);
    connect(m_searchEdit, &QLineEdit::textChanged, this, &SourcePanel::searchText);
    m_matches = new QLabel;
    m_matches->setObjectName(QStringLiteral("sourceMatches"));
    const auto newButton = [this](const QString &text, const QString &toolTip) {
        auto *button = new QToolButton;
        button->setText(text);
        button->setToolTip(toolTip);
        return button;
    };
    auto *previous = newButton(QStringLiteral("\u25B2"), tr("Previous (Shift+F3)"));
    auto *next = newButton(QStringLiteral("\u25BC"), tr("Next (F3)"));
    auto *close = newButton(QStringLiteral("\u2715"), tr("Close (Esc)"));
    connect(previous, &QToolButton::clicked, this, [this] { searchNext(true); });
    connect(next, &QToolButton::clicked, this, [this] { searchNext(false); });
    connect(close, &QToolButton::clicked, this, &SourcePanel::closeSearchBar);
    auto *layout = new QHBoxLayout(m_searchBar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_searchEdit, 1);
    layout->addWidget(m_matches);
    layout->addWidget(previous);
    layout->addWidget(next);
    layout->addWidget(close);
    m_searchBar->hide();

    // Only while the panel is visible.
    const auto addKey = [this](const QKeySequence &key, auto function) {
        auto *action = new QAction(this);
        action->setShortcut(key);
        connect(action, &QAction::triggered, this, function);
        addAction(action);
    };
    addKey(QKeySequence::Find, [this] { openSearchBar(); });
    addKey(Qt::Key_F3, [this] { searchNext(false); });
    addKey(Qt::SHIFT | Qt::Key_F3, [this] { searchNext(true); });
}

void SourcePanel::openSearchBar()
{
    const CodeView *code = currentCode();
    if (!code) {
        return;
    }
    // A selected word is most likely what is wanted.
    const QString selected = code->textCursor().selectedText();
    m_searchBar->show();
    if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator)
        && !selected.contains(QLatin1Char(' '))) {
        m_searchEdit->setText(selected);
    }
    m_searchEdit->setFocus();
    m_searchEdit->selectAll();
    searchText();
}

void SourcePanel::closeSearchBar()
{
    m_searchBar->hide();
    searchText();
    if (CodeView *code = currentCode()) {
        code->setFocus();
    }
}

void SourcePanel::searchText()
{
    if (CodeView *code = currentCode()) {
        code->search(m_searchBar->isHidden() ? QString() : m_searchEdit->text());
        showMatches();
    }
}

void SourcePanel::searchNext(bool backward)
{
    if (m_searchBar->isHidden()) {
        openSearchBar();
        return;
    }
    if (CodeView *code = currentCode()) {
        code->searchNext(backward);
        showMatches();
    }
}

void SourcePanel::showMatches()
{
    const CodeView *code = currentCode();
    m_matches->setText(m_searchEdit->text().isEmpty() ? QString()
                       : code->matchCount() == 0
                           ? tr("Not found")
                           : tr("%1 of %2").arg(code->currentMatch() + 1).arg(code->matchCount()));
}

bool SourcePanel::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_searchEdit && event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            searchNext(key->modifiers() & Qt::ShiftModifier);
            return true;
        }
        if (key->key() == Qt::Key_Escape) {
            closeSearchBar();
            return true;
        }
    }
    return QGroupBox::eventFilter(object, event);
}

void SourcePanel::showHeldLine(const QString &recordedPath, int line)
{
    clearHeldLine();
    SourcePage *page = open(recordedPath);
    page->load(m_finder, QFileInfo(m_programPath).lastModified());
    page->setHeldLine(line);
}

void SourcePanel::returnToHeldLine()
{
    for (int i = 0; i < m_files->count(); ++i) {
        if (const int line = pageAt(i)->code()->heldLine(); line > 0) {
            m_files->setCurrentIndex(i);
            // Its size is only known after it is shown.
            QTimer::singleShot(0, pageAt(i)->code(),
                               [code = pageAt(i)->code(), line] { code->showLine(line); });
            return;
        }
    }
}

void SourcePanel::clearHeldLine()
{
    for (int i = 0; i < m_files->count(); ++i) {
        pageAt(i)->setHeldLine(0);
    }
}

void SourcePanel::search(const QString &recordedPath)
{
    const QString name = nameOf(recordedPath);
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
    loadPages(); // others may be found now, too
}

QJsonObject SourcePanel::saveState() const
{
    QJsonArray files;
    for (int i = 0; i < m_files->count(); ++i) {
        files.append(pageAt(i)->recordedPath());
    }
    const SourcePage *current = pageAt(m_files->currentIndex());
    return {{QStringLiteral("files"), files},
            {QStringLiteral("current"), current ? current->recordedPath() : QString()},
            {QStringLiteral("folders"), m_finder.saveState()}};
}

void SourcePanel::restoreState(const QJsonObject &state)
{
    m_finder.restoreState(state[QLatin1String("folders")].toArray());
    for (const QJsonValue &value : state[QLatin1String("files")].toArray()) {
        if (!value.toString().isEmpty()) {
            open(value.toString());
        }
    }
    if (const QString current = state[QLatin1String("current")].toString(); !current.isEmpty()) {
        open(current);
    }
}
