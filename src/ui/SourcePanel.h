#ifndef COLDHEX_UI_SOURCEPANEL_H
#define COLDHEX_UI_SOURCEPANEL_H

#include "ui/SourceFinder.h"

#include <QDateTime>
#include <QGroupBox>
#include <QJsonObject>

#include <optional>

class BreakpointList;
class BreakpointModel;
class CodeView;
class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QToolButton;

// One source file, with a line above it if something is wrong with it.
class SourcePage : public QWidget
{
    Q_OBJECT

public:
    explicit SourcePage(const QString &recordedPath, QWidget *parent = nullptr);

    // As in the program file.
    const QString &recordedPath() const { return m_recordedPath; }

    // Reads the file if it changed. `programTime` is when the program was built.
    void load(const SourceFinder &finder, const QDateTime &programTime);

    // The line where the program stands, 0 for none.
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

// The open source files, to read only.
class SourcePanel : public QGroupBox
{
    Q_OBJECT

public:
    explicit SourcePanel(BreakpointModel &breakpoints, QWidget *parent = nullptr);

    // How many the target can have at once; nothing if it is not known.
    void setBreakpointCapacity(std::optional<int> count);

    // Closes all files.
    void setProgram(const QString &programPath);
    // The program was built again, so the files may be different.
    void reload();

    // Paths are those of the program file.
    void openFile(const QString &recordedPath, int line = 0);
    // Where the program stands. Opens the file.
    void showHeldLine(const QString &recordedPath, int line);
    void clearHeldLine();
    // After looking at something else, or while the panel was hidden.
    void returnToHeldLine();

    // The open files and where they are. For the program of setProgram().
    QJsonObject saveState() const;
    void restoreState(const QJsonObject &state);

signals:
    void fileShown(const QString &recordedPath);
    // The user clicked beside a line where a breakpoint can be or is.
    void breakpointClicked(const QString &recordedPath, int line);
    void breakpointSwitchRequested(const QString &recordedPath, int line, bool on);
    void allBreakpointsRequested();

private:
    SourcePage *pageAt(int index) const;
    SourcePage *open(const QString &recordedPath);
    void loadPages();
    void search(const QString &recordedPath);
    void updateEmpty();
    void showBreakpoints();
    CodeView *currentCode() const;
    // The bar to search in the text of the current file.
    void createSearchBar();
    void openSearchBar();
    void closeSearchBar();
    void searchText();
    void searchNext(bool backward);
    void showMatches();
    bool eventFilter(QObject *object, QEvent *event) override;

    BreakpointModel &m_breakpoints;
    std::optional<int> m_breakpointCapacity;
    QToolButton *m_breakpointButton = nullptr;
    BreakpointList *m_breakpointList = nullptr;
    SourceFinder m_finder;
    QString m_programPath;
    QTabWidget *m_files = nullptr;
    QLabel *m_empty = nullptr;
    QWidget *m_searchBar = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QLabel *m_matches = nullptr;
};

#endif // COLDHEX_UI_SOURCEPANEL_H
