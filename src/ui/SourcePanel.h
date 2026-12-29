#ifndef COLDHEX_UI_SOURCEPANEL_H
#define COLDHEX_UI_SOURCEPANEL_H

#include "core/ElfSymbols.h"
#include "ui/SourceFinder.h"

#include <QGroupBox>
#include <QJsonObject>

#include <memory>
#include <optional>
#include <vector>

class AssemblyModel;
class AssemblyView;
class BreakpointList;
class BreakpointModel;
class QLabel;
class QSplitter;
class QToolButton;
class SourcePage;
class SourcePart;

// The open source files, to read only. The panel can be split into parts, in up
// to two rows that do not depend on each other.
class SourcePanel : public QGroupBox
{
    Q_OBJECT

public:
    static constexpr int MaxRows = 2;
    static constexpr int MaxPartsInRow = 3;

    explicit SourcePanel(BreakpointModel &breakpoints, QWidget *parent = nullptr);
    ~SourcePanel() override;

    // How many the target can have at once; nothing if it is not known.
    void setBreakpointCapacity(std::optional<int> count);

    // Closes everything.
    void setProgram(const QString &programPath);
    void setSymbols(const std::shared_ptr<const ElfSymbols> &symbols);
    // The program was built again, so the files may be different.
    void reload();

    // Paths are those of the program file. Opens the file where it is visible,
    // otherwise in the part that was used last.
    void openFile(const QString &recordedPath, int line = 0);
    // Where the program stands. Opens the file, if possible where it is open.
    void showHeldLine(const QString &recordedPath, int line);
    // The same in the machine code.
    void showHeldAddress(quint32 address);
    void clearHeldLine();
    // After looking at something else, or while the panel was hidden.
    void returnToHeldLine();

    // The open files and where they are. For the program of setProgram().
    QJsonObject saveState() const;
    void restoreState(const QJsonObject &state);
    void setOwnWindow(bool ownWindow);

    // Whether the user looks at the machine code, so that a step is one
    // instruction.
    bool isAssemblyActive() const;

signals:
    // The machine code was opened or closed.
    void assemblyShown(bool shown);
    void fileShown(const QString &recordedPath);
    // The user clicked beside a line where a breakpoint can be or is.
    void breakpointClicked(const QString &recordedPath, int line);
    void breakpointSwitchRequested(const QString &recordedPath, int line, bool on);
    void allBreakpointsRequested();
    // The user wants the panel in a window of its own, or back in its place.
    void ownWindowRequested(bool ownWindow);

protected:
    // Closing the window puts the panel back in its place.
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    QSplitter *rowAt(int index) const;
    QSplitter *rowOf(const SourcePart *part) const;
    std::vector<SourcePart *> parts() const; // row by row
    std::vector<SourcePage *> pages() const; // of all parts
    QSplitter *addRow();
    SourcePart *addPart(QSplitter *row, int index);
    // Its files are lost, unless they were moved.
    void removePart(SourcePart *part);
    void removeAllParts(); // but one, which is empty
    void activate(SourcePart *part);
    // Shows the file also in a new part.
    void split(SourcePart *part, const QString &recordedPath, Qt::Orientation direction);
    // The files go to the part beside it.
    void closeSplit(SourcePart *part);
    // There is only one machine code, so it moves to the new part.
    void splitAssembly(SourcePart *part, Qt::Orientation direction);
    SourcePart *addPartBeside(SourcePart *part, Qt::Orientation direction);
    void showAssembly(bool shown);
    SourcePart *partWithAssembly() const; // nullptr if it is closed
    // Where the program stands, or the line in the current file.
    void findPlaceInAssembly();
    QStringList readSource(const QString &recordedPath) const;
    void showMenu(SourcePart *part, const QString &recordedPath, const QPoint &globalPosition);

    SourcePage *open(SourcePart *part, const QString &recordedPath);
    // Where the file is in front; the part used last goes first.
    SourcePart *partShowing(const QString &recordedPath) const;
    SourcePart *partWith(const QString &recordedPath) const; // also behind others
    void load(SourcePage *page) const;
    void search(const QString &recordedPath);
    void updateEmpty();
    void showBreakpoints();
    void addKeys();
    void placeControls();

    BreakpointModel &m_breakpoints;
    std::optional<int> m_breakpointCapacity;
    QWidget *m_controls = nullptr; // buttons in the line of the title
    QToolButton *m_breakpointButton = nullptr;
    QToolButton *m_assemblyButton = nullptr;
    QToolButton *m_windowButton = nullptr;
    BreakpointList *m_breakpointList = nullptr;
    SourceFinder m_finder;
    QString m_programPath;
    QString m_heldPath;
    int m_heldLine = 0; // where the program stands, 0 for none
    QSplitter *m_rows = nullptr; // of splitters with the parts of a row
    SourcePart *m_active = nullptr; // the part used last, never nullptr
    QLabel *m_empty = nullptr;
    std::shared_ptr<const ElfSymbols> m_symbols;
    AssemblyModel *m_assemblyModel = nullptr;
    AssemblyView *m_assembly = nullptr; // in a part, or hidden
};

#endif // COLDHEX_UI_SOURCEPANEL_H
