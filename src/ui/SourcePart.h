#ifndef COLDHEX_UI_SOURCEPART_H
#define COLDHEX_UI_SOURCEPART_H

#include <QDateTime>
#include <QWidget>

#include <optional>
#include <vector>

class CodeView;
class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class SourceFinder;

// One source file, with a line above it if something is wrong with it.
class SourcePage : public QWidget
{
    Q_OBJECT

public:
    explicit SourcePage(const QString &recordedPath, QWidget *parent = nullptr);

    // As in the program file.
    const QString &recordedPath() const { return m_recordedPath; }

    // Nothing if it cannot be read, or is no source file by its size.
    static std::optional<QString> read(const QString &path);

    // Reads the file if it changed. `programTime` is when the program was built.
    void load(const SourceFinder &finder, const QDateTime &programTime);

    // Marks the line where the program stands, 0 for none.
    void setHeldLine(int line);
    CodeView *code() const { return m_code; }

signals:
    void searchRequested();

private:
    void updateNotice();

    const QString m_recordedPath;
    QString m_path; // empty if the file was not found
    QDateTime m_time;
    bool m_isReadable = false;
    bool m_isNewer = false; // than the program
    QWidget *m_notice = nullptr;
    QLabel *m_noticeText = nullptr;
    QPushButton *m_searchButton = nullptr;
    CodeView *m_code = nullptr;
};

// One part of the split source panel: open files as tabs, and a bar to search in
// the text of the current one.
class SourcePart : public QWidget
{
    Q_OBJECT

public:
    explicit SourcePart(QWidget *parent = nullptr);

    std::vector<SourcePage *> pages() const;
    SourcePage *currentPage() const; // nullptr if there is no file in front
    SourcePage *find(const QString &recordedPath) const;
    // Takes the page over. It does not come to the front, except as the first one.
    void add(SourcePage *page);
    void show(SourcePage *page);

    // The machine code can be a tab, too. It belongs to somebody else.
    void addAssembly(QWidget *view);
    void removeAssembly();
    QWidget *assembly() const; // nullptr if it is not here
    void showAssembly();
    bool isAssemblyInFront() const;

    // Whether the next file opens in another part.
    void setInactive(bool inactive);

    void openSearchBar();
    void searchNext(bool backward);

signals:
    void currentPageChanged(SourcePage *page);
    // The last tab was closed.
    void emptied();
    void assemblyClosed();
    // The user clicked a tab.
    void clicked();
    // The path is empty for the machine code.
    void menuRequested(const QString &recordedPath, const QPoint &globalPosition);

private:
    SourcePage *pageAt(int index) const;
    CodeView *currentCode() const;
    void createSearchBar();
    void closeSearchBar();
    void searchText();
    void showMatches();
    bool eventFilter(QObject *object, QEvent *event) override;

    QTabWidget *m_files = nullptr;
    QWidget *m_searchBar = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QLabel *m_matches = nullptr;
};

#endif // COLDHEX_UI_SOURCEPART_H
