#include "ui/CodeView.h"
#include "ui/MainWindow.h"
#include "ui/SourceFileModel.h"
#include "ui/SourceFinder.h"
#include "ui/SourcePanel.h"

#include <QAction>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBlock>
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
    void windowRespectsClosedSource();
    void windowOpensFilesFromList();
    void windowMarksShownFile();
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
    SourcePanel panel;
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
    SourcePanel panel;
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
    SourcePanel panel;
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
    SourcePanel panel;
    panel.setProgram(path("app.elf"));
    panel.openFile("src/a.c");
    panel.openFile("src/b.c");
    panel.openFile("src/a.c");
    const QJsonObject state = panel.saveState();
    SourcePanel other;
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
    SourcePanel panel;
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
    auto *panel = window.findChild<SourcePanel *>();
    QVERIFY(!panel->isVisible());
    window.action("Pause")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Paused at sample.c:"));
    QVERIFY(panel->isVisible());
    QVERIFY(window.action("Source")->isChecked());
    const int line = code(window)->heldLine();
    QVERIFY(line > 0);
    QVERIFY(window.cpuText().contains(QStringLiteral("sample.c:%1<").arg(line)));
    QVERIFY(code(window)->blockCount() > 50); // the text is there

    window.action("Resume")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Running"));
    QCOMPARE(code(window)->heldLine(), 0);
    QVERIFY(panel->isVisible());
    window.action("Pause")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Paused at"));
    window.action("Stop")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Stopped"));
    QCOMPARE(code(window)->heldLine(), 0);
}

void TestSource::windowRespectsClosedSource()
{
    Window window;
    window.begin();
    auto *panel = window.findChild<SourcePanel *>();
    window.action("Pause")->trigger();
    QTRY_VERIFY(panel->isVisible());
    window.action("Source")->trigger();
    QVERIFY(!panel->isVisible());
    window.action("Resume")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Running"));
    window.action("Pause")->trigger();
    QTRY_VERIFY(window.cpuText().contains("Paused at"));
    QVERIFY(!panel->isVisible());
    window.action("Source")->trigger();
    QVERIFY(panel->isVisible());
    QVERIFY(code(window)->heldLine() > 0);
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

QTEST_MAIN(TestSource)
#include "test_source.moc"
