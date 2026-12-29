#include "ui/SourcePart.h"

#include "ui/CodeView.h"
#include "ui/SourceFinder.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStringDecoder>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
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

std::optional<QString> SourcePage::read(const QString &path)
{
    QFile file(path);
    if (path.isEmpty() || file.size() > MaxFileSize || !file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    return decoded(file.readAll());
}

void SourcePage::load(const SourceFinder &finder, const QDateTime &programTime)
{
    const QString path = finder.find(m_recordedPath);
    const QFileInfo info(path);
    if (path.isEmpty() || path != m_path || info.lastModified() != m_time) {
        m_path = path;
        m_time = path.isEmpty() ? QDateTime() : info.lastModified();
        const std::optional<QString> code = read(path);
        m_isReadable = code.has_value();
        m_code->setCode(code.value_or(QString()));
    }
    m_isNewer = m_isReadable && programTime.isValid()
        && programTime.secsTo(m_time) > TimeTolerance;
    updateNotice();
}

void SourcePage::setHeldLine(int line)
{
    m_code->setHeldLine(line);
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

SourcePart::SourcePart(QWidget *parent)
    : QWidget(parent)
    , m_files(new QTabWidget)
{
    m_files->setObjectName(QStringLiteral("sourceFiles"));
    m_files->setTabsClosable(true);
    m_files->setMovable(true);
    m_files->setDocumentMode(true);
    m_files->tabBar()->setDrawBase(false);
    connect(m_files, &QTabWidget::tabCloseRequested, this, [this](int index) {
        if (!pageAt(index)) {
            emit assemblyClosed();
            return;
        }
        delete m_files->widget(index);
        if (m_files->count() == 0) {
            m_searchBar->hide();
            emit emptied();
        }
    });
    connect(m_files, &QTabWidget::currentChanged, this, [this](int index) {
        if (SourcePage *page = pageAt(index)) {
            emit currentPageChanged(page);
            searchText(); // the marks belong to the current file
        } else {
            m_searchBar->hide(); // it only searches in files
        }
    });
    connect(m_files, &QTabWidget::tabBarClicked, this, &SourcePart::clicked);
    QTabBar *bar = m_files->tabBar();
    bar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(bar, &QWidget::customContextMenuRequested, this, [this, bar](const QPoint &position) {
        if (const int index = bar->tabAt(position); index >= 0) {
            const SourcePage *page = pageAt(index);
            emit menuRequested(page ? page->recordedPath() : QString(),
                               bar->mapToGlobal(position));
        }
    });
    createSearchBar();
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_files, 1);
    layout->addWidget(m_searchBar);
}

SourcePage *SourcePart::pageAt(int index) const
{
    return qobject_cast<SourcePage *>(m_files->widget(index));
}

std::vector<SourcePage *> SourcePart::pages() const
{
    std::vector<SourcePage *> result;
    for (int i = 0; i < m_files->count(); ++i) {
        if (SourcePage *page = pageAt(i)) {
            result.push_back(page);
        }
    }
    return result;
}

SourcePage *SourcePart::currentPage() const
{
    return pageAt(m_files->currentIndex());
}

SourcePage *SourcePart::find(const QString &recordedPath) const
{
    for (SourcePage *page : pages()) {
        if (page->recordedPath() == recordedPath) {
            return page;
        }
    }
    return nullptr;
}

void SourcePart::add(SourcePage *page)
{
    const int index = m_files->addTab(page, nameOf(page->recordedPath()));
    m_files->setTabToolTip(index, page->recordedPath());
}

void SourcePart::show(SourcePage *page)
{
    m_files->setCurrentWidget(page);
}

QWidget *SourcePart::assembly() const
{
    for (int i = 0; i < m_files->count(); ++i) {
        if (!pageAt(i)) {
            return m_files->widget(i);
        }
    }
    return nullptr;
}

void SourcePart::addAssembly(QWidget *view)
{
    m_files->setTabToolTip(m_files->addTab(view, tr("Assembly")),
                           tr("The machine code of the program"));
}

void SourcePart::removeAssembly()
{
    m_files->removeTab(m_files->indexOf(assembly()));
}

void SourcePart::showAssembly()
{
    m_files->setCurrentWidget(assembly());
}

bool SourcePart::isAssemblyInFront() const
{
    return m_files->count() > 0 && !currentPage();
}

void SourcePart::setInactive(bool inactive)
{
    QTabBar *bar = m_files->tabBar();
    if (bar->property("inactive").toBool() != inactive) {
        bar->setProperty("inactive", inactive); // for the style sheet
        bar->style()->unpolish(bar);
        bar->style()->polish(bar);
        bar->update();
    }
}

CodeView *SourcePart::currentCode() const
{
    const SourcePage *page = currentPage();
    return page ? page->code() : nullptr;
}

void SourcePart::createSearchBar()
{
    m_searchBar = new QWidget;
    m_searchBar->setObjectName(QStringLiteral("sourceSearchBar"));
    m_searchEdit = new QLineEdit;
    m_searchEdit->setObjectName(QStringLiteral("sourceSearch"));
    m_searchEdit->setPlaceholderText(tr("Find in this file"));
    m_searchEdit->installEventFilter(this);
    connect(m_searchEdit, &QLineEdit::textChanged, this, &SourcePart::searchText);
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
    connect(close, &QToolButton::clicked, this, &SourcePart::closeSearchBar);
    auto *layout = new QHBoxLayout(m_searchBar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_searchEdit, 1);
    layout->addWidget(m_matches);
    layout->addWidget(previous);
    layout->addWidget(next);
    layout->addWidget(close);
    m_searchBar->hide();
}

void SourcePart::openSearchBar()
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

void SourcePart::closeSearchBar()
{
    m_searchBar->hide();
    searchText();
    if (CodeView *code = currentCode()) {
        code->setFocus();
    }
}

void SourcePart::searchText()
{
    if (CodeView *code = currentCode()) {
        code->search(m_searchBar->isHidden() ? QString() : m_searchEdit->text());
        showMatches();
    }
}

void SourcePart::searchNext(bool backward)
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

void SourcePart::showMatches()
{
    const CodeView *code = currentCode();
    m_matches->setText(m_searchEdit->text().isEmpty() ? QString()
                       : code->matchCount() == 0
                           ? tr("Not found")
                           : tr("%1 of %2").arg(code->currentMatch() + 1).arg(code->matchCount()));
}

bool SourcePart::eventFilter(QObject *object, QEvent *event)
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
    return QWidget::eventFilter(object, event);
}
