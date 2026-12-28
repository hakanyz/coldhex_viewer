#include "core/ElfSymbolParser.h"
#include "ui/BreakpointModel.h"
#include "ui/CodeView.h"
#include "ui/MainWindow.h"
#include "ui/SourceFileModel.h"
#include "ui/SourceFinder.h"
#include "ui/SourcePanel.h"

#include <QAbstractButton>
#include <QAction>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QToolButton>
#include <QTreeView>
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

QTEST_MAIN(TestSource)
#include "test_source.moc"
