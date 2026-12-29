#include "core/ElfSymbolParser.h"
#include "ui/AssemblyModel.h"
#include "ui/AssemblyView.h"
#include "ui/BreakpointModel.h"
#include "ui/CodeView.h"
#include "ui/MainWindow.h"
#include "ui/SourceFileModel.h"
#include "ui/SourceFinder.h"
#include "ui/SourcePanel.h"
#include "ui/SourcePart.h"

#include <QAbstractButton>
#include <QAction>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QToolButton>
#include <QTreeView>
#include <QWindow>
#include <QtTest>

// Finding and showing the source code of a program.
class TestSource : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void finderLooksNearTheProgram();
    void finderDoesNotGuessByName();
    void finderLearnsFolders();
    void modelGroupsFiles();
    void codeViewShowsLines();
    void codeViewColorsComments();
    void panelOpensFilesOnce();
    void panelTellsProblems();
    void panelReadsOldEncodings();
    void panelRemembersFiles();
    void codeViewSearches();
    void panelSearches();
    void panelSplits();
    void panelClosesParts();
    void panelShowsHeldLineInParts();
    void panelRemembersParts();
    void windowShowsSourceInOwnWindow();
    void windowRemembersSourceWindow();
    void windowShowsWhereItIsPaused();
    void windowLeavesSourceClosed();
    void windowOpensFilesFromList();
    void windowMarksShownFile();
    void modelHoldsBreakpoints();
    void windowStopsAtBreakpoint();
    void windowTurnsBreakpointsOff();
    void windowLimitsBreakpoints();
    void windowAsksBeforeBreakpoint();
    void windowListsBreakpoints();
    void windowFindsFunctions();
    void windowSteps();
    void windowShowsAssembly();
    void windowRemembersAssembly();
    void panelMovesAssembly();

private:
    QString path(const QString &name) const { return m_dir->filePath(name); }
    QString write(const QString &name, const QByteArray &content = "int a;\nint b;\nint c;\n") const
    {
        QDir().mkpath(QFileInfo(path(name)).path());
        QFile file(path(name));
        return file.open(QIODevice::WriteOnly) && file.write(content) == content.size()
            ? file.fileName()
            : QString();
    }
    // Row by row, as on the screen.
    static QList<SourcePart *> partsOf(const QWidget &panel)
    {
        QList<SourcePart *> result;
        const auto *rows = panel.findChild<QSplitter *>();
        for (int row = 0; row < rows->count(); ++row) {
            const auto *splitter = qobject_cast<QSplitter *>(rows->widget(row));
            for (int i = 0; i < splitter->count(); ++i) {
                result.append(qobject_cast<SourcePart *>(splitter->widget(i)));
            }
        }
        return result;
    }
    static QTabWidget *tabsOf(const QWidget &panel, int part)
    {
        return partsOf(panel).at(part)->findChild<QTabWidget *>("sourceFiles");
    }
    // The files of each part; "*" for the one in front.
    static QStringList shownParts(const QWidget &panel)
    {
        QStringList result;
        for (const SourcePart *part : partsOf(panel)) {
            QStringList names;
            for (const SourcePage *page : part->pages()) {
                names.append(QFileInfo(page->recordedPath()).fileName()
                             + (page == part->currentPage() ? "*" : ""));
            }
            if (part->assembly()) {
                names.append(part->isAssemblyInFront() ? "Assembly*" : "Assembly");
            }
            result.append(names.join(' '));
        }
        return result;
    }
    // Right click on a tab, then a click in the menu. False if it is disabled.
    static bool choose(QWidget &panel, int part, int tab, const QString &text)
    {
        auto *bar = tabsOf(panel, part)->tabBar();
        emit bar->customContextMenuRequested(bar->tabRect(tab).center());
        auto *menu = panel.findChild<QMenu *>("sourceMenu");
        bool isEnabled = false;
        for (QAction *action : menu->actions()) {
            if (action->text() == text) {
                isEnabled = action->isEnabled();
                action->trigger();
            }
        }
        delete menu;
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return isEnabled;
    }
    static void setTime(const QString &path, const QDateTime &time)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(time, QFileDevice::FileModificationTime));
    }
    static QLabel *notice(const SourcePanel &panel)
    {
        const auto *files = panel.findChild<QTabWidget *>("sourceFiles");
        return files->currentWidget()->findChild<QWidget *>("sourceNotice")->findChild<QLabel *>();
    }
    // A click with the mouse beside a line, which must be visible.
    static void clickBeside(CodeView &view, int line)
    {
        view.showLine(line);
        const QTextCursor cursor(view.document()->findBlockByNumber(line - 1));
        const QPoint position(8, view.cursorRect(cursor).center().y());
        QTest::mouseClick(view.findChild<QWidget *>("codeMargin"), Qt::LeftButton, {}, position);
    }
    static CodeView *code(const QWidget &parent)
    {
        const auto *files = parent.findChild<QTabWidget *>("sourceFiles");
        return files->currentWidget() ? files->currentWidget()->findChild<CodeView *>() : nullptr;
    }

    std::unique_ptr<QTemporaryDir> m_dir;
};

void TestSource::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
}

void TestSource::finderLooksNearTheProgram()
{
    SourceFinder finder;
    finder.setProgram(path("project/build/debug/app.elf"));
    const QString main = write("project/Core/Src/main.c");
    QCOMPARE(finder.find(main), main); // still where it was built
    // Built on another computer, in either system.
    QCOMPARE(finder.find("/home/a/project/Core/Src/main.c"), main);
    QCOMPARE(finder.find("D:/work/project/Core/Src/main.c"), main);
    QCOMPARE(finder.find("Core/Src/main.c"), main);
    QCOMPARE(finder.find("Core/Src/other.c"), QString());
    // Beside the program, the name is enough.
    const QString beside = write("project/build/debug/beside.c");
    QCOMPARE(finder.find("/x/beside.c"), beside);
}

void TestSource::finderDoesNotGuessByName()
{
    SourceFinder finder;
    finder.setProgram(path("project/build/app.elf"));
    write("project/main.c");
    QCOMPARE(finder.find("/home/a/other/main.c"), QString());
}

void TestSource::finderLearnsFolders()
{
    SourceFinder finder;
    finder.setProgram(path("somewhere/app.elf"));
    const QString main = write("moved/Core/Src/main.c");
    const QString other = write("moved/Drivers/gpio.c");
    QCOMPARE(finder.find("/build/p/Core/Src/main.c"), QString());
    QVERIFY(!finder.learn("/build/p/Core/Src/main.c", other)); // another file
    QVERIFY(finder.learn("/build/p/Core/Src/main.c", main));
    QCOMPARE(finder.find("/build/p/Core/Src/main.c"), main);
    QCOMPARE(finder.find("/build/p/Drivers/gpio.c"), other);
    QCOMPARE(finder.find("/build/pp/Drivers/gpio.c"), QString());

    SourceFinder restored;
    restored.setProgram(path("somewhere/app.elf"));
    restored.restoreState(finder.saveState());
    QCOMPARE(restored.find("/build/p/Drivers/gpio.c"), other);
    restored.restoreState({QJsonValue(3), QJsonObject{{"actual", 4}}}); // damaged
    QCOMPARE(restored.find("/build/p/Drivers/gpio.c"), QString());
}

void TestSource::modelGroupsFiles()
{
    SourceFileModel model;
    model.setFiles({"/a/p/Drivers/HAL/gpio.c", "/a/p/Core/Src/main.c", "/a/p/Core/Src/hakan.c"});
    QCOMPARE(model.rowCount(), 2);
    const QModelIndex core = model.index(0, 0);
    QCOMPARE(core.data().toString(), "Core/Src");
    QCOMPARE(model.index(1, 0).data().toString(), "Drivers/HAL");
    QCOMPARE(model.mainFolder(), core);
    QCOMPARE(model.index(0, 0, core).data().toString(), "hakan.c");
    QCOMPARE(SourceFileModel::pathOf(model.index(1, 0, core)), "/a/p/Core/Src/main.c");
    QCOMPARE(SourceFileModel::pathOf(core), QString());

    QCOMPARE(model.indexOf("/a/p/Core/Src/main.c"), model.index(1, 0, core));
    QVERIFY(!model.indexOf("/a/p/main.c").isValid());

    model.setFiles({"/a/p/src/one.c"});
    QCOMPARE(model.index(0, 0).data().toString(), "src");
    model.setFiles({"sample.c"});
    QCOMPARE(model.index(0, 0).data().toString(), ".");
    model.setFiles({"/a/p/x.c", "/a/p/sub/y.c"});
    QCOMPARE(model.index(0, 0).data().toString(), ".");
    QCOMPARE(model.index(1, 0).data().toString(), "sub");
    // Functions are below their files.
    model.setFiles({"/a/x.c", "/a/y.c"}, {{"first", {1, 3}}, {"second", {1, 8}}});
    QCOMPARE(model.rowCount(model.index(0, 0, model.index(0, 0))), 0);
    const QModelIndex y = model.index(1, 0, model.index(0, 0));
    QCOMPARE(model.rowCount(y), 2);
    QCOMPARE(model.index(1, 0, y).data().toString(), "second()");
    QCOMPARE(SourceFileModel::pathOf(model.index(1, 0, y)), "/a/y.c");
    QCOMPARE(SourceFileModel::lineOf(model.index(1, 0, y)), 8);
    QCOMPARE(SourceFileModel::lineOf(y), 0);
    QCOMPARE(model.indexOf("/a/y.c"), y);
    model.setFiles({});
    QCOMPARE(model.rowCount(), 0);
    QVERIFY(!model.mainFolder().isValid());
}

void TestSource::codeViewShowsLines()
{
    CodeView view;
    view.resize(400, 300);
    view.show();
    view.setHeldLine(3); // before there is any code
    QString text;
    for (int i = 1; i <= 500; ++i) {
        text += QStringLiteral("line %1\n").arg(i);
    }
    view.setCode(text);
    QCOMPARE(view.extraSelections().size(), 1);
    view.showLine(300);
    QVERIFY(view.verticalScrollBar()->value() > 250);
    QVERIFY(view.verticalScrollBar()->value() < 300);
    view.setHeldLine(300);
    QCOMPARE(view.extraSelections().at(0).cursor.block().text(), "line 300");
    view.setHeldLine(9999); // the file is shorter than the program tells
    QVERIFY(view.extraSelections().isEmpty());
    view.showLine(9999);
    view.grab();
    view.setHeldLine(0);
    // The beginning of a long line is visible, wherever the view was before.
    view.setCode(text + QString(300, 'x') + "\n" + text);
    view.horizontalScrollBar()->setValue(100);
    view.showLine(501, true);
    QCOMPARE(view.horizontalScrollBar()->value(), 0);
    QCOMPARE(view.textCursor().selectedText().size(), 300);
    view.setCode(text);
    QVERIFY(view.isReadOnly());
    QTest::keyClicks(&view, "x");
    QCOMPARE(view.toPlainText(), text);
}

void TestSource::codeViewColorsComments()
{
    CodeView view;
    view.setCode("int a; // if\n/* one\n return */ int b;\nchar *s = \"/* no\"; int c;\n");
    const auto colorAt = [&](int line, const QString &word) {
        const QTextBlock block = view.document()->findBlockByNumber(line);
        const auto position = block.text().indexOf(word);
        for (const QTextLayout::FormatRange &range : block.layout()->formats()) {
            if (position >= range.start && position < range.start + range.length) {
                return range.format.foreground().color();
            }
        }
        return QColor();
    };
    const QColor keyword = colorAt(0, "int");
    const QColor comment = colorAt(0, "if");
    QVERIFY(keyword.isValid() && comment.isValid() && keyword != comment);
    QCOMPARE(colorAt(1, "one"), comment);
    QCOMPARE(colorAt(2, "return"), comment);
    QCOMPARE(colorAt(2, "int"), keyword);
    QVERIFY(colorAt(3, "no") != comment);
    QCOMPARE(colorAt(3, "int"), keyword);
}

void TestSource::panelOpensFilesOnce()
{
    write("src/a.c");
    write("src/b.c");
    BreakpointModel breakpoints;
    SourcePanel panel(breakpoints);
    panel.setProgram(path("app.elf"));
    auto *files = panel.findChild<QTabWidget *>("sourceFiles");
    panel.openFile("/x/src/a.c");
    panel.openFile("/x/src/b.c");
    panel.openFile("/x/src/a.c");
    QCOMPARE(files->count(), 2);
    QCOMPARE(files->currentIndex(), 0);
    QCOMPARE(files->tabText(1), "b.c");

    panel.showHeldLine("/x/src/b.c", 2);
    QCOMPARE(code(panel)->heldLine(), 2);
    panel.showHeldLine("/x/src/a.c", 3);
    files->setCurrentIndex(1);
    QCOMPARE(code(panel)->heldLine(), 0); // only in one file
    panel.clearHeldLine();
    files->setCurrentIndex(0);
    QCOMPARE(code(panel)->heldLine(), 0);

    emit files->tabCloseRequested(0);
    QCOMPARE(files->count(), 1);
    panel.setProgram(path("other.elf"));
    QCOMPARE(files->count(), 0);
}

void TestSource::panelTellsProblems()
{
    const QString program = write("app.elf");
    const QString file = write("src/a.c");
    const QDateTime now = QDateTime::currentDateTime();
    setTime(program, now.addSecs(-100));
    setTime(file, now.addSecs(-200));
    BreakpointModel breakpoints;
    SourcePanel panel(breakpoints);
    panel.setProgram(program);
    panel.openFile("/x/src/a.c");
    QVERIFY(notice(panel)->text().isEmpty());

    // Changed, but the program was not built again.
    write("src/a.c", "int changed;\n");
    setTime(file, now);
    panel.reload();
    QVERIFY(notice(panel)->text().contains("newer"));
    QCOMPARE(code(panel)->toPlainText(), "int changed;\n");
    setTime(program, now.addSecs(10));
    panel.reload();
    QVERIFY(notice(panel)->text().isEmpty());

    panel.showHeldLine("/x/src/missing.c", 42);
    QVERIFY(notice(panel)->text().contains("missing.c was not found"));
    QVERIFY(notice(panel)->text().contains("42"));
}

void TestSource::panelReadsOldEncodings()
{
    write("src/utf8.c", "// \xC3\xA7\n");
    write("src/old.c", "int a; // \xE7\n"); // not valid UTF-8
    BreakpointModel breakpoints;
    SourcePanel panel(breakpoints);
    panel.setProgram(path("app.elf"));
    panel.openFile("src/utf8.c");
    QCOMPARE(code(panel)->toPlainText(), QString::fromUtf8("// \xC3\xA7\n"));
    panel.openFile("src/old.c");
    QVERIFY(code(panel)->toPlainText().startsWith("int a; // "));
}

void TestSource::panelRemembersFiles()
{
    write("src/a.c");
    write("src/b.c");
    BreakpointModel breakpoints;
    SourcePanel panel(breakpoints);
    panel.setProgram(path("app.elf"));
    panel.openFile("src/a.c");
    panel.openFile("src/b.c");
    panel.openFile("src/a.c");
    const QJsonObject state = panel.saveState();
    SourcePanel other(breakpoints);
    other.setProgram(path("app.elf"));
    other.restoreState(state);
    auto *files = other.findChild<QTabWidget *>("sourceFiles");
    QCOMPARE(files->count(), 2);
    QCOMPARE(files->tabText(files->currentIndex()), "a.c");
    other.restoreState({{"files", 3}, {"current", QJsonArray{1}}}); // damaged
    QCOMPARE(files->count(), 2);
}

void TestSource::codeViewSearches()
{
    CodeView view;
    view.resize(400, 200);
    view.setCode("int main(void)\n{\n  Main();\n}\nint remain;\n");
    view.search("main");
    QCOMPARE(view.matchCount(), 3); // main, Main, remain
    QCOMPARE(view.currentMatch(), 0);
    view.searchNext();
    QCOMPARE(view.currentMatch(), 1);
    QCOMPARE(view.textCursor().blockNumber(), 2);
    view.searchNext(true);
    view.searchNext(true); // around the beginning
    QCOMPARE(view.currentMatch(), 2);
    view.searchNext();
    QCOMPARE(view.currentMatch(), 0);
    view.setHeldLine(1); // both marks together
    QCOMPARE(view.extraSelections().size(), 4);
    view.search("nothing");
    QCOMPARE(view.matchCount(), 0);
    QCOMPARE(view.currentMatch(), -1);
    view.searchNext();
    view.search({});
    QCOMPARE(view.extraSelections().size(), 1);
}

void TestSource::panelSearches()
{
    write("src/a.c", "int one;\nint two;\nint one_more;\n");
    write("src/b.c", "int one;\n");
    BreakpointModel breakpoints;
    SourcePanel panel(breakpoints);
    panel.show();
    QVERIFY(QTest::qWaitForWindowActive(&panel));
    auto *bar = panel.findChild<QWidget *>("sourceSearchBar");
    auto *edit = panel.findChild<QLineEdit *>("sourceSearch");
    auto *matches = panel.findChild<QLabel *>("sourceMatches");
    QTest::keyClick(&panel, Qt::Key_F, Qt::ControlModifier);
    QVERIFY(!bar->isVisible()); // there is no file
    panel.setProgram(path("app.elf"));
    panel.openFile("src/a.c");
    QTest::keyClick(&panel, Qt::Key_F, Qt::ControlModifier);
    QVERIFY(bar->isVisible());
    QVERIFY(edit->hasFocus());
    QTest::keyClicks(edit, "one");
    QCOMPARE(matches->text(), "1 of 2");
    QTest::keyClick(edit, Qt::Key_Return);
    QCOMPARE(matches->text(), "2 of 2");
    QCOMPARE(code(panel)->textCursor().blockNumber(), 2);
    QTest::keyClick(&panel, Qt::Key_F3);
    QCOMPARE(matches->text(), "1 of 2");
    QTest::keyClick(&panel, Qt::Key_F3, Qt::ShiftModifier);
    QCOMPARE(matches->text(), "2 of 2");
    panel.openFile("src/b.c"); // goes on in the other file
    QCOMPARE(matches->text(), "1 of 1");
    edit->setText("zero");
    QCOMPARE(matches->text(), "Not found");
    QTest::keyClick(edit, Qt::Key_Escape);
    QVERIFY(!bar->isVisible());
    QVERIFY(code(panel)->extraSelections().isEmpty());

    // The selected word is searched.
    panel.openFile("src/a.c");
    QTextCursor cursor = code(panel)->textCursor();
    cursor.setPosition(9 + 4);
    cursor.setPosition(9 + 7, QTextCursor::KeepAnchor);
    code(panel)->setTextCursor(cursor);
    QTest::keyClick(&panel, Qt::Key_F, Qt::ControlModifier);
    QCOMPARE(edit->text(), "two");
}

namespace {

// The main window with the sample program and the mock probe.
class Window : public MainWindow
{
public:
    QAction *action(const QString &text) const
    {
        for (QAction *action : findChildren<QAction *>()) {
            if (action->text() == text) {
                return action;
            }
        }
        return nullptr;
    }
    QString cpuText() const { return findChild<QLabel *>("cpuState")->text(); }
    void begin()
    {
        show();
        openElf(COLDHEX_FIXTURE_DIR "/sample.elf");
        QTRY_COMPARE(findChild<QTreeView *>("symbols")->model()->rowCount(), 10);
        action("Warn before Pause and Stop")->setChecked(false);
        QTest::qWait(300); // the search for probes runs in the background
        auto *probes = findChild<QComboBox *>("probe");
        probes->setCurrentIndex(probes->count() - 1);
        action("Connect")->trigger();
        QTRY_VERIFY(cpuText().contains("Running"));
    }
};

} // namespace

void TestSource::panelSplits()
{
    write("src/a.c");
    write("src/b.c");
    BreakpointModel breakpoints;
    SourcePanel panel(breakpoints);
    panel.resize(900, 600);
    panel.show();
    panel.setProgram(path("app.elf"));
    panel.openFile("src/a.c");
    QVERIFY(!choose(panel, 0, 0, "Close split")); // there is only one

    // The buttons are above the files, also with a longer text.
    const auto *button = panel.findChild<QToolButton *>("sourceWindow");
    const auto place = [&](const QWidget *widget) {
        return QRect(widget->mapTo(&panel, QPoint()), widget->size());
    };
    const QRect before = place(button);
    panel.setBreakpointCapacity(6);
    QTRY_VERIFY(place(panel.findChild<QToolButton *>("breakpointButton")).right()
                < place(button).left());
    QCOMPARE(place(button).right(), before.right());
    QVERIFY(place(button).bottom() <= place(tabsOf(panel, 0)).top());

    // The same file twice, then another one in the new part.
    QVERIFY(choose(panel, 0, 0, "Split right"));
    QCOMPARE(shownParts(panel), (QStringList{"a.c*", "a.c*"}));
    panel.openFile("src/b.c");
    QCOMPARE(shownParts(panel), (QStringList{"a.c*", "a.c b.c*"}));
    panel.openFile("src/a.c", 2); // where it is visible
    QCOMPARE(shownParts(panel), (QStringList{"a.c*", "a.c b.c*"}));
    QCOMPARE(partsOf(panel).at(0)->currentPage()->code()->textCursor().blockNumber(), 1);

    // Not more than three in a row, and two rows.
    QVERIFY(choose(panel, 0, 0, "Split right"));
    QCOMPARE(shownParts(panel), (QStringList{"a.c*", "a.c*", "a.c b.c*"}));
    QVERIFY(!choose(panel, 0, 0, "Split right"));
    QVERIFY(choose(panel, 2, 1, "Split down"));
    QCOMPARE(shownParts(panel), (QStringList{"a.c*", "a.c*", "a.c b.c*", "b.c*"}));
    QVERIFY(!choose(panel, 0, 0, "Split down"));
    QVERIFY(!choose(panel, 3, 0, "Split down"));
    QVERIFY(choose(panel, 3, 0, "Split right")); // the rows are independent
    QVERIFY(choose(panel, 3, 0, "Split right"));
    QVERIFY(!choose(panel, 3, 0, "Split right"));
    QCOMPARE(shownParts(panel).size(), 6);
    const QList<SourcePart *> all = partsOf(panel);
    QTRY_VERIFY(std::all_of(all.begin(), all.end(), [&](const SourcePart *part) {
        return part->width() > 200 && part->height() > 200;
    }));

    // A click on a tab chooses the part for the next file.
    emit tabsOf(panel, 1)->tabBarClicked(0);
    write("src/c.c");
    panel.openFile("src/c.c");
    QCOMPARE(shownParts(panel).at(1), "a.c c.c*");
    // So does the focus.
    panel.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&panel));
    all.at(0)->currentPage()->code()->setFocus();
    panel.openFile("src/d.c");
    QCOMPARE(shownParts(panel).at(0), "a.c d.c*");

    panel.setProgram(path("other.elf"));
    QCOMPARE(shownParts(panel), (QStringList{""}));
}

void TestSource::panelClosesParts()
{
    BreakpointModel breakpoints;
    SourcePanel panel(breakpoints);
    panel.setProgram(path("app.elf"));
    panel.openFile("a.c");
    choose(panel, 0, 0, "Split right");
    panel.openFile("b.c");
    choose(panel, 1, 0, "Split down");
    panel.openFile("c.c");
    QCOMPARE(shownParts(panel), (QStringList{"a.c*", "a.c b.c*", "a.c c.c*"}));

    // No file is lost, and none is there twice.
    QVERIFY(choose(panel, 1, 0, "Close split"));
    QCOMPARE(shownParts(panel), (QStringList{"a.c* b.c", "a.c c.c*"}));
    QVERIFY(choose(panel, 0, 0, "Close split")); // the only one of its row
    QCOMPARE(shownParts(panel), (QStringList{"a.c c.c* b.c"}));

    // A part goes with its last file, but one part always stays.
    choose(panel, 0, 0, "Split down");
    emit tabsOf(panel, 1)->tabCloseRequested(0);
    QCOMPARE(shownParts(panel), (QStringList{"a.c c.c* b.c"}));
    for (int i = 0; i < 3; ++i) {
        emit panel.findChild<QTabWidget *>("sourceFiles")->tabCloseRequested(0);
    }
    QCOMPARE(shownParts(panel), (QStringList{""}));
    panel.openFile("a.c");
    QCOMPARE(shownParts(panel), (QStringList{"a.c*"}));
}

void TestSource::panelShowsHeldLineInParts()
{
    const QByteArray text = QByteArray("int a;\n").repeated(500);
    write("a.c", text);
    write("b.c", text);
    BreakpointModel breakpoints;
    SourcePanel panel(breakpoints);
    panel.resize(900, 600);
    panel.show();
    panel.setProgram(path("app.elf"));
    panel.openFile("b.c");
    panel.openFile("a.c");
    choose(panel, 0, 1, "Split right");
    const auto part = [&](int index) { return partsOf(panel).at(index); };
    const auto top = [&](int index) {
        return part(index)->currentPage()->code()->verticalScrollBar()->value();
    };
    QTest::qWait(50);

    // Only one of the two places moves, but both have the mark.
    panel.showHeldLine("a.c", 400);
    QCOMPARE(part(0)->currentPage()->code()->heldLine(), 400);
    QCOMPARE(part(1)->currentPage()->code()->heldLine(), 400);
    QCOMPARE(top(0), 0);
    QVERIFY(top(1) > 300);

    // Where the file is open, also behind another one.
    panel.showHeldLine("b.c", 300);
    QCOMPARE(shownParts(panel), (QStringList{"b.c* a.c", "a.c*"}));
    QCOMPARE(part(1)->currentPage()->code()->heldLine(), 0);
    // A new part has the mark, too, and shows the same place.
    QVERIFY(top(0) > 200);
    choose(panel, 0, 0, "Split down");
    QCOMPARE(part(2)->currentPage()->code()->heldLine(), 300);
    QTRY_VERIFY(top(2) > 200);
    // A file that is not open goes to the part that was used last.
    panel.showHeldLine("c.c", 1);
    QCOMPARE(shownParts(panel), (QStringList{"b.c* a.c", "a.c*", "b.c c.c*"}));
    panel.clearHeldLine();
    QCOMPARE(part(2)->currentPage()->code()->heldLine(), 0);
}

void TestSource::panelRemembersParts()
{
    BreakpointModel breakpoints;
    SourcePanel panel(breakpoints);
    panel.setProgram(path("app.elf"));
    panel.openFile("a.c");
    choose(panel, 0, 0, "Split down");
    panel.openFile("b.c");
    choose(panel, 1, 0, "Split right");
    panel.openFile("c.c");
    panel.openFile("b.c"); // the second part is now the active one
    const QStringList expected{"a.c*", "a.c b.c*", "a.c c.c*"};
    panel.resize(900, 600);
    panel.show();
    const auto sizes = [](const QWidget &widget) {
        QList<QList<int>> result;
        for (const QSplitter *splitter : widget.findChildren<QSplitter *>()) {
            result.append(splitter->sizes());
        }
        return result;
    };
    panel.findChildren<QSplitter *>().at(0)->setSizes({200, 350});
    qobject_cast<QSplitter *>(partsOf(panel).at(1)->parentWidget())->setSizes({300, 600});
    QCOMPARE(shownParts(panel), expected);
    const QJsonObject state = panel.saveState();

    SourcePanel other(breakpoints);
    other.setProgram(path("app.elf"));
    other.restoreState(state);
    QCOMPARE(shownParts(other), expected);
    other.resize(900, 600);
    other.show();
    QCOMPARE(sizes(other), sizes(panel));
    other.openFile("d.c");
    QCOMPARE(shownParts(other).at(1), "a.c b.c d.c*");

    // Damaged: too many, and without files.
    const QJsonObject part{{"files", QJsonArray{"a.c", 3, "a.c"}}};
    const QJsonObject row{{"parts", QJsonArray{part, 1, part, QJsonObject(), part, part, part}},
                          {"widths", "%"}};
    SourcePanel damaged(breakpoints);
    damaged.restoreState({{"rows", QJsonArray{3, row, QJsonObject(), row, row}}, {"heights", 1}});
    QCOMPARE(shownParts(damaged), QStringList(6, "a.c*"));
    damaged.restoreState({{"rows", "x"}});
    QCOMPARE(shownParts(damaged).size(), 6);
}

void TestSource::windowShowsSourceInOwnWindow()
{
    Window window;
    window.begin();
    auto *panel = window.findChild<SourcePanel *>();
    auto *button = window.findChild<QToolButton *>("sourceWindow");
    window.action("Source")->trigger();
    panel->openFile("sample.c");
    QVERIFY(!panel->isWindow());
    button->click();
    QVERIFY(panel->isWindow());
    QVERIFY(panel->isVisible());
    QCOMPARE(shownParts(*panel), (QStringList{"sample.c*"}));

    // The keys work there, too.
    panel->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(panel));
    QTest::keyClick(panel, Qt::Key_F6);
    QTRY_VERIFY(window.cpuText().contains("Paused at"));
    QVERIFY(code(*panel)->heldLine() > 0);
    QTest::keyClick(panel, Qt::Key_F5);
    QTRY_VERIFY(window.cpuText().contains("Running"));

    // The question is asked there, only once, and blocks both windows.
    window.action("Warn before Pause and Stop")->setChecked(true);
    window.action("Disconnect")->trigger(); // it is asked once per connection
    QTRY_VERIFY(window.action("Connect")->isEnabled());
    window.action("Connect")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Running"));
    QTest::keyClick(panel, Qt::Key_F6);
    QTest::keyClick(panel, Qt::Key_F6);
    const auto questions = window.findChildren<QMessageBox *>("holdQuestion");
    QCOMPARE(questions.size(), 1);
    QCOMPARE(questions.at(0)->parentWidget(), panel);
    questions.at(0)->reject();
    QTRY_VERIFY(!window.findChild<QMessageBox *>("holdQuestion"));
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QTest::keyClick(&window, Qt::Key_F6);
    QTest::keyClick(panel, Qt::Key_F6);
    QCOMPARE(window.findChildren<QMessageBox *>("holdQuestion").size(), 1);
    QCOMPARE(window.findChild<QMessageBox *>("holdQuestion")->parentWidget(), &window);
    window.findChild<QMessageBox *>("holdQuestion")->reject();
    QTRY_VERIFY(!window.findChild<QMessageBox *>("holdQuestion"));
    window.action("Warn before Pause and Stop")->setChecked(false);
    QVERIFY(window.cpuText().contains("Running"));

    // The Source button hides it, and it stays a window.
    window.action("Source")->trigger();
    QVERIFY(!panel->isVisible());
    window.action("Source")->trigger();
    QVERIFY(panel->isVisible());
    QVERIFY(panel->isWindow());

    // Closing it puts it back beside the watch list.
    panel->close();
    QTRY_VERIFY(!panel->isWindow());
    QVERIFY(panel->isVisible());
    QVERIFY(!button->isChecked());
    QVERIFY(panel->mapTo(&window, QPoint()).x()
            < window.findChild<QTreeView *>("watch")->mapTo(&window, QPoint()).x());
    // And the keys are not ambiguous.
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QTest::keyClick(&window, Qt::Key_F6);
    QTRY_VERIFY(window.cpuText().contains("Paused at"));
}

void TestSource::windowRemembersSourceWindow()
{
    {
        MainWindow window;
        window.useSettings(m_dir->path());
        window.show();
        window.findChild<SourcePanel *>()->setOwnWindow(true);
        for (QAction *action : window.findChildren<QAction *>()) {
            if (action->text() == "Source") {
                action->trigger();
            }
        }
        QVERIFY(window.findChild<SourcePanel *>()->isVisible());
        window.close();
    }
    MainWindow window;
    window.useSettings(m_dir->path());
    window.show();
    auto *panel = window.findChild<SourcePanel *>();
    QVERIFY(panel->isWindow());
    QVERIFY(panel->isVisible());
    QCOMPARE(panel->windowHandle()->transientParent(), window.windowHandle());

    // It does not keep the application running after the main window.
    QTimer::singleShot(0, &window, &QWidget::close);
    QTimer timeout;
    connect(&timeout, &QTimer::timeout, qApp, [] { QApplication::exit(1); });
    timeout.start(3000);
    QCOMPARE(QApplication::exec(), 0);
}

void TestSource::windowShowsWhereItIsPaused()
{
    Window window;
    window.begin();
    window.action("Source")->trigger();
    window.action("Pause")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Paused at sample.c:"));
    const int line = code(window)->heldLine();
    QVERIFY(line > 0);
    QVERIFY(window.cpuText().contains(QStringLiteral("sample.c:%1<").arg(line)));
    QVERIFY(code(window)->blockCount() > 50); // the text is there

    window.action("Resume")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Running"));
    QCOMPARE(code(window)->heldLine(), 0);
    window.action("Pause")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Paused at"));
    window.action("Stop")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Stopped"));
    QCOMPARE(code(window)->heldLine(), 0);
}

void TestSource::windowLeavesSourceClosed()
{
    Window window;
    window.begin();
    auto *panel = window.findChild<SourcePanel *>();
    for (int i = 0; i < 3; ++i) {
        window.action("Pause")->trigger();
        QTRY_VERIFY(window.cpuText().contains("Paused at"));
        QVERIFY(!panel->isVisible());
        window.action("Resume")->trigger();
        QTRY_VERIFY(window.cpuText().contains("Running"));
    }
    // Also after connecting again.
    window.action("Disconnect")->trigger();
    QTRY_VERIFY(window.action("Connect")->isEnabled());
    window.action("Connect")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Running"));
    window.action("Pause")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Paused at"));
    QVERIFY(!panel->isVisible());

    // The text in the status bar leads to the line.
    auto *label = window.findChild<QLabel *>("cpuState");
    QVERIFY(label->text().contains("href"));
    emit label->linkActivated("source");
    QVERIFY(panel->isVisible());
    const int line = code(window)->heldLine();
    QVERIFY(line > 0);
    QTRY_COMPARE(code(window)->textCursor().blockNumber(), line - 1);
    const auto isLineVisible = [&] {
        const CodeView *view = code(window);
        return view->viewport()->rect().contains(view->cursorRect().center());
    };
    QTRY_VERIFY(isLineVisible());
    // And back to it.
    code(window)->showLine(1);
    emit label->linkActivated("source");
    QTRY_COMPARE(code(window)->textCursor().blockNumber(), line - 1);
    QVERIFY(isLineVisible());
    window.action("Resume")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Running"));
    QVERIFY(!label->text().contains("href"));
}

void TestSource::windowOpensFilesFromList()
{
    Window window;
    window.begin();
    auto *tabs = window.findChild<QTabWidget *>();
    QCOMPARE(tabs->tabText(tabs->count() - 1), "Files");
    auto *files = window.findChild<QTreeView *>("files");
    const QModelIndex folder = files->model()->index(0, 0);
    QVERIFY(files->isExpanded(folder));
    window.findChild<QLineEdit *>("fileFilter")->setText("nothing");
    QCOMPARE(files->model()->rowCount(), 0);
    window.findChild<QLineEdit *>("fileFilter")->setText("SAMPLE");
    QCOMPARE(files->model()->rowCount(), 1);
    const QModelIndex file = files->model()->index(0, 0, files->model()->index(0, 0));
    QCOMPARE(file.data().toString(), "sample.c");
    emit files->clicked(file);
    QVERIFY(window.findChild<SourcePanel *>()->isVisible());
    QVERIFY(code(window)->toPlainText().contains("Sensor"));
    window.findChild<QLineEdit *>("fileFilter")->clear();
    QVERIFY(files->isExpanded(files->model()->index(0, 0)));
}

void TestSource::windowFindsFunctions()
{
    Window window;
    window.begin();
    auto *files = window.findChild<QTreeView *>("files");
    window.findChild<QLineEdit *>("fileFilter")->setText("reset");
    const QModelIndex file = files->model()->index(0, 0, files->model()->index(0, 0));
    QCOMPARE(files->model()->rowCount(file), 1);
    const QModelIndex function = files->model()->index(0, 0, file);
    QCOMPARE(function.data().toString(), "Reset_Handler()");
    QVERIFY(files->isExpanded(file));
    emit files->clicked(function);
    QVERIFY(window.findChild<SourcePanel *>()->isVisible());
    QCOMPARE(code(window)->textCursor().selectedText(), "void Reset_Handler(void)");
}

void TestSource::windowMarksShownFile()
{
    Window window;
    window.begin();
    window.action("Pause")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Paused at"));
    QCOMPARE(window.findChild<QTreeView *>("files")->currentIndex().data().toString(),
             "sample.c");
}

void TestSource::modelHoldsBreakpoints()
{
    const auto symbols = ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample.elf").symbols;
    QVERIFY(symbols);
    BreakpointModel model;
    model.setSymbols(symbols);
    const QSet<int> possible = model.possibleLines("sample.c");
    QVERIFY(possible.contains(62));
    QVERIFY(!possible.contains(52)); // empty
    QVERIFY(model.possibleLines("other.c").isEmpty());

    QSignalSpy changes(&model, &BreakpointModel::changed);
    model.set("sample.c", 62, true);
    model.set("sample.c", 53, false);
    model.set("sample.c", 52, true); // no code
    model.set("other.c", 1, true);
    QCOMPARE(changes.size(), 2);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.index(0, BreakpointModel::Place).data().toString(), "sample.c:53");
    QCOMPARE(model.addresses(), (std::vector<quint32>{0x08000024}));
    QCOMPARE(model.linesOf("sample.c"), (QMap<int, bool>{{53, false}, {62, true}}));

    // They come back turned off.
    BreakpointModel restored;
    restored.setSymbols(symbols);
    restored.restoreState(model.saveState());
    QCOMPARE(restored.rowCount(), 2);
    QCOMPARE(restored.onCount(), 0);
    restored.restoreState({QJsonValue(1), QJsonObject{{"file", "sample.c"}, {"line", "x"}}});
    QCOMPARE(restored.rowCount(), 2); // damaged

    // Another program.
    QCOMPARE(model.setSymbols(
                 ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample_cpp.elf").symbols),
             2);
    QCOMPARE(model.rowCount(), 0);
}

void TestSource::windowStopsAtBreakpoint()
{
    Window window;
    window.begin();
    window.action("Source")->trigger();
    window.findChild<SourcePanel *>()->openFile("sample.c");
    CodeView *view = code(window);
    auto *model = window.findChild<BreakpointModel *>();
    clickBeside(*view, 52); // no code
    QCOMPARE(model->rowCount(), 0);
    clickBeside(*view, 62);
    QCOMPARE(model->onCount(), 1);
    QTRY_VERIFY(window.cpuText().contains("Breakpoint at sample.c:62"));
    QCOMPARE(view->heldLine(), 62);
    for (int i = 0; i < 2; ++i) {
        window.action("Resume")->trigger();
        QTRY_VERIFY(window.cpuText().contains("Running") || view->heldLine() == 0);
        QTRY_VERIFY(window.cpuText().contains("Breakpoint at sample.c:62"));
    }
    // Another click removes it, and the program runs on.
    clickBeside(*view, 62);
    QCOMPARE(model->rowCount(), 0);
    window.action("Resume")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Running"));
    QTest::qWait(700);
    QVERIFY(window.cpuText().contains("Running"));
}

void TestSource::windowTurnsBreakpointsOff()
{
    Window window;
    window.begin();
    window.action("Source")->trigger();
    window.findChild<SourcePanel *>()->openFile("sample.c");
    auto *model = window.findChild<BreakpointModel *>();
    clickBeside(*code(window), 62);
    QTRY_VERIFY(window.cpuText().contains("Breakpoint at"));
    window.action("Disconnect")->trigger();
    QTRY_VERIFY(window.action("Connect")->isEnabled());
    QCOMPARE(model->rowCount(), 1);
    QCOMPARE(model->onCount(), 0);
    window.action("Connect")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Running"));
    QTest::qWait(700);
    QVERIFY(window.cpuText().contains("Running")); // nothing stops by surprise
    clickBeside(*code(window), 62); // one click turns it on
    QCOMPARE(model->onCount(), 1);
    QTRY_VERIFY(window.cpuText().contains("Breakpoint at"));

    window.action("Disconnect")->trigger();
    QTRY_VERIFY(window.action("Connect")->isEnabled());
    clickBeside(*code(window), 62);
    QCOMPARE(model->rowCount(), 0);
    clickBeside(*code(window), 53);
    QCOMPARE(model->linesOf("sample.c"), (QMap<int, bool>{{53, false}}));
}

void TestSource::windowLimitsBreakpoints()
{
    Window window;
    window.begin();
    window.action("Source")->trigger();
    window.findChild<SourcePanel *>()->openFile("sample.c");
    auto *model = window.findChild<BreakpointModel *>();
    const auto *button = window.findChild<QToolButton *>("breakpointButton");
    QTRY_VERIFY(button->text().startsWith("0 of 6"));
    QList<int> lines = model->possibleLines("sample.c").values();
    std::sort(lines.begin(), lines.end());
    for (const int line : lines) {
        clickBeside(*code(window), line);
    }
    QCOMPARE(model->rowCount(), lines.size());
    QCOMPARE(model->onCount(), 6); // lines with the same address count once
    QVERIFY(button->text().startsWith("6 of 6"));
    QVERIFY(window.findChild<QPlainTextEdit *>("console")->toPlainText().contains("in use"));
}

void TestSource::windowAsksBeforeBreakpoint()
{
    Window window;
    window.begin();
    window.action("Warn before Pause and Stop")->setChecked(true);
    window.action("Source")->trigger();
    window.findChild<SourcePanel *>()->openFile("sample.c");
    auto *model = window.findChild<BreakpointModel *>();
    const auto answer = [&](QMessageBox::ButtonRole role) {
        auto *question = window.findChild<QMessageBox *>("holdQuestion");
        QVERIFY(question);
        for (QAbstractButton *button : question->buttons()) {
            if (question->buttonRole(button) == role) {
                button->click();
                break;
            }
        }
        QTRY_VERIFY(!window.findChild<QMessageBox *>("holdQuestion"));
    };
    clickBeside(*code(window), 62);
    answer(QMessageBox::RejectRole);
    QCOMPARE(model->onCount(), 0);
    clickBeside(*code(window), 62);
    answer(QMessageBox::AcceptRole);
    QCOMPARE(model->onCount(), 1);
    clickBeside(*code(window), 53);
    QVERIFY(!window.findChild<QMessageBox *>("holdQuestion")); // once per connection
    QCOMPARE(model->onCount(), 2);
}

void TestSource::windowListsBreakpoints()
{
    Window window;
    window.begin();
    window.action("Source")->trigger();
    window.findChild<SourcePanel *>()->openFile("sample.c");
    auto *model = window.findChild<BreakpointModel *>();
    clickBeside(*code(window), 53);
    clickBeside(*code(window), 62);
    window.findChild<QToolButton *>("breakpointButton")->click();
    auto *list = window.findChild<QTreeView *>("breakpoints");
    QVERIFY(list->isVisible());
    emit list->clicked(model->index(0, BreakpointModel::State));
    QCOMPARE(model->linesOf("sample.c"), (QMap<int, bool>{{53, false}, {62, true}}));
    emit list->clicked(model->index(0, BreakpointModel::State));
    QCOMPARE(model->onCount(), 2);
    emit list->clicked(model->index(1, BreakpointModel::Remove));
    QCOMPARE(model->rowCount(), 1);
    emit list->clicked(model->index(0, BreakpointModel::Place));
    QVERIFY(!list->isVisible());
    QCOMPARE(code(window)->textCursor().blockNumber(), 52);
}

void TestSource::windowSteps()
{
    Window window;
    window.begin();
    window.action("Source")->trigger();
    const QStringList names{"Step over", "Step into", "Step out"};
    for (const QString &name : names) {
        QVERIFY(!window.action(name)->isEnabled()); // the program runs
    }
    window.findChild<SourcePanel *>()->openFile("sample.c");
    auto *breakpoints = window.findChild<BreakpointModel *>();
    const auto possible = breakpoints->possibleLines("sample.c").values();
    const int line = *std::min_element(possible.begin(), possible.end());
    breakpoints->set("sample.c", line, true);
    QTRY_VERIFY(window.cpuText().contains("Breakpoint at"));
    breakpoints->removeAll();
    for (const QString &name : names) {
        QVERIFY(window.action(name)->isEnabled());
    }
    // The mock probe goes straight on.
    const int before = code(window)->heldLine();
    QVERIFY(before > 0);
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QTest::keyClick(&window, Qt::Key_F10);
    QTRY_VERIFY(code(window)->heldLine() != before);
    QVERIFY(code(window)->heldLine() > 0);
    const int second = code(window)->heldLine();
    QTest::keyClick(&window, Qt::Key_F11);
    QTRY_VERIFY(code(window)->heldLine() != second);
    QTest::keyClick(&window, Qt::Key_F11, Qt::ControlModifier);
    QTRY_VERIFY(window.findChild<QPlainTextEdit *>("console")->toPlainText().contains(
        "not known where this function was called"));
    window.action("Resume")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Running"));
    QVERIFY(!window.action("Step over")->isEnabled());
}

void TestSource::windowShowsAssembly()
{
    Window window;
    window.begin();
    window.action("Source")->trigger();
    auto *panel = window.findChild<SourcePanel *>();
    auto *button = window.findChild<QToolButton *>("assemblyButton");
    auto *view = window.findChild<AssemblyView *>();
    auto *tabs = window.findChild<QTreeView *>("symbols")->parentWidget()->parentWidget()
                     ->parentWidget();
    const auto *left = qobject_cast<QTabWidget *>(tabs);
    QVERIFY(left);
    const int before = left->count();
    panel->openFile("sample.c");

    button->click();
    QCOMPARE(shownParts(*panel), (QStringList{"sample.c Assembly*"}));
    QVERIFY(view->isVisible());
    QVERIFY(view->model()->rowCount() > 20);
    QCOMPARE(left->count(), before + 1);
    QCOMPARE(left->tabText(left->currentIndex()), "CPU");
    auto *registers = window.findChild<QTreeView *>("cpuRegisters");
    QVERIFY(registers->model()->index(0, 1).data().toString().isEmpty()); // it runs

    // Paused, the machine code stays in front, and steps are single instructions.
    window.action("Pause")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Paused at"));
    QTRY_VERIFY(!registers->model()->index(0, 1).data().toString().isEmpty());
    QCOMPARE(shownParts(*panel), (QStringList{"sample.c Assembly*"}));
    QVERIFY(view->heldAddress());
    const quint32 first = *view->heldAddress();
    QVERIFY(view->currentIndex().isValid());
    window.action("Step into")->trigger();
    QTRY_VERIFY(view->heldAddress() != first);
    QVERIFY(*view->heldAddress() - first <= 4);
    QTRY_COMPARE(registers->model()->index(0, 1).data().toString().toUInt(nullptr, 16),
                 *view->heldAddress());

    // The same place is marked in the source code, which comes back with a click.
    tabsOf(*panel, 0)->setCurrentIndex(0);
    QVERIFY(code(*panel)->heldLine() > 0);
    QVERIFY(!panel->isAssemblyActive());
    window.action("Resume")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Running"));
    QVERIFY(!view->heldAddress());

    // Closed with its tab or with the button.
    emit tabsOf(*panel, 0)->tabCloseRequested(1);
    QVERIFY(!button->isChecked());
    QCOMPARE(shownParts(*panel), (QStringList{"sample.c*"}));
    QCOMPARE(left->count(), before);
    button->click();
    button->click();
    QCOMPARE(left->count(), before);
    QVERIFY(!view->isVisible());
}

void TestSource::windowRemembersAssembly()
{
    const auto start = [&](MainWindow &window) {
        window.useSettings(m_dir->path());
        window.show();
        window.openElf(COLDHEX_FIXTURE_DIR "/sample.elf");
        QTRY_COMPARE(window.findChild<QTreeView *>("symbols")->model()->rowCount(), 10);
    };
    {
        MainWindow window;
        start(window);
        window.findChild<SourcePanel *>()->openFile("sample.c");
        window.findChild<QToolButton *>("assemblyButton")->click();
        window.close();
    }
    {
        MainWindow window;
        start(window);
        QTRY_COMPARE(shownParts(*window.findChild<SourcePanel *>()),
                     (QStringList{"sample.c Assembly*"}));
        QVERIFY(window.findChild<QToolButton *>("assemblyButton")->isChecked());
        // Another program starts without it.
        window.openElf(COLDHEX_FIXTURE_DIR "/sample_cpp.elf");
        QTRY_COMPARE(shownParts(*window.findChild<SourcePanel *>()), (QStringList{""}));
        QVERIFY(!window.findChild<QToolButton *>("assemblyButton")->isChecked());
        QVERIFY(window.findChild<AssemblyView *>()->model()->rowCount() > 0);
    }
}

void TestSource::panelMovesAssembly()
{
    write("a.c");
    write("b.c");
    BreakpointModel breakpoints;
    SourcePanel panel(breakpoints);
    panel.resize(900, 600);
    panel.show();
    panel.setProgram(path("app.elf"));
    auto *button = panel.findChild<QToolButton *>("assemblyButton");
    button->click(); // also without a file
    QCOMPARE(shownParts(panel), (QStringList{"Assembly*"}));
    QVERIFY(!choose(panel, 0, 0, "Split right")); // nothing would stay
    panel.openFile("a.c");
    QCOMPARE(shownParts(panel), (QStringList{"a.c* Assembly"}));
    QVERIFY(choose(panel, 0, 0, "Split right")); // its tab was the first one
    QCOMPARE(shownParts(panel), (QStringList{"a.c*", "Assembly*"}));
    QVERIFY(panel.isAssemblyActive());

    // The source code beside it follows the program.
    panel.showHeldLine("a.c", 2);
    QCOMPARE(shownParts(panel), (QStringList{"a.c*", "Assembly*"}));
    QCOMPARE(partsOf(panel).at(0)->currentPage()->code()->heldLine(), 2);
    // A file that is not open does not cover the machine code.
    panel.showHeldLine("b.c", 2);
    QCOMPARE(shownParts(panel), (QStringList{"a.c*", "Assembly*"}));
    panel.openFile("b.c");
    QCOMPARE(shownParts(panel), (QStringList{"a.c*", "b.c* Assembly"}));
    QVERIFY(!panel.isAssemblyActive());

    const QJsonObject state = panel.saveState();
    QVERIFY(choose(panel, 1, 0, "Close split"));
    QCOMPARE(shownParts(panel), (QStringList{"a.c* b.c Assembly"}));
    button->click();
    QCOMPARE(shownParts(panel), (QStringList{"a.c* b.c"}));

    SourcePanel other(breakpoints);
    other.setProgram(path("app.elf"));
    other.restoreState(state);
    QCOMPARE(shownParts(other), (QStringList{"a.c*", "b.c* Assembly"}));
    // The part goes with it if nothing else is there.
    emit tabsOf(other, 1)->tabCloseRequested(tabsOf(other, 1)->indexOf(
        partsOf(other).at(1)->currentPage()));
    QCOMPARE(shownParts(other), (QStringList{"a.c*", "Assembly*"}));
    other.findChild<QToolButton *>("assemblyButton")->click();
    QCOMPARE(shownParts(other), (QStringList{"a.c*"}));
}

QTEST_MAIN(TestSource)
#include "test_source.moc"
