#include "ui/MainWindow.h"
#include "ui/WatchView.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QToolBar>
#include <QTreeView>
#include <QtTest>

// The controls of the main window, with the mock probe.
class TestMainWindow : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void controlsFollowCpuState();
    void asksOncePerConnection();
    void warningCanBeTurnedOff();
    void valuesStandStill();
    void readingIsPausedInMenu();
    void keysControlTheTarget();
    void connectsAsChosen();
    void showsProjectInfoInOneLine();

private:
    QAction *action(const QString &text) const
    {
        for (QAction *action : m_window->findChildren<QAction *>()) {
            if (action->text() == text) {
                return action;
            }
        }
        return nullptr;
    }
    bool isEnabled(const QString &text) const { return action(text) && action(text)->isEnabled(); }
    QString cpuText() const { return m_window->findChild<QLabel *>("cpuState")->text(); }
    QMessageBox *question() const { return m_window->findChild<QMessageBox *>("holdQuestion"); }
    void answer(QMessageBox::ButtonRole role)
    {
        QTRY_VERIFY(question());
        for (QAbstractButton *button : question()->buttons()) {
            if (question()->buttonRole(button) == role) {
                button->click();
                break;
            }
        }
        QTRY_VERIFY(!question());
    }
    void connectMock()
    {
        auto *probes = m_window->findChild<QComboBox *>("probe");
        probes->setCurrentIndex(probes->count() - 1);
        action("Connect")->trigger();
        QTRY_VERIFY(cpuText().contains("Running"));
    }

    std::unique_ptr<MainWindow> m_window;
};

void TestMainWindow::init()
{
    m_window = std::make_unique<MainWindow>();
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    QTest::qWait(300); // the search for probes runs in the background
}

void TestMainWindow::cleanup()
{
    m_window.reset();
}

void TestMainWindow::controlsFollowCpuState()
{
    QVERIFY(!isEnabled("Start"));
    QVERIFY(!isEnabled("Pause"));
    QVERIFY(!isEnabled("Stop"));
    connectMock();
    QVERIFY(!isEnabled("Start"));
    QVERIFY(isEnabled("Pause"));
    QVERIFY(isEnabled("Stop"));

    const auto *bar = m_window->findChild<QToolBar *>("toolbar");
    const int before = bar->widgetForAction(action("Stop"))->x();
    action("Pause")->trigger();
    answer(QMessageBox::AcceptRole);
    QTRY_VERIFY(cpuText().contains("Paused"));
    QVERIFY(isEnabled("Resume"));
    QTest::qWait(50);
    QCOMPARE(bar->widgetForAction(action("Stop"))->x(), before); // buttons do not jump
    QVERIFY(!isEnabled("Pause"));
    QVERIFY(isEnabled("Stop"));

    action("Resume")->trigger();
    QTRY_VERIFY(cpuText().contains("Running"));
    action("Stop")->trigger();
    QTRY_VERIFY(cpuText().contains("Stopped"));
    QVERIFY(isEnabled("Start"));
    QVERIFY(!isEnabled("Pause"));
    QVERIFY(!isEnabled("Stop"));

    action("Disconnect")->trigger();
    QTRY_VERIFY(isEnabled("Connect"));
    QVERIFY(!isEnabled("Start"));
    QVERIFY(!cpuText().contains("Stopped"));
}

void TestMainWindow::asksOncePerConnection()
{
    connectMock();
    action("Stop")->trigger();
    answer(QMessageBox::RejectRole);
    QTest::qWait(300);
    QVERIFY(cpuText().contains("Running")); // nothing was done
    action("Pause")->trigger();
    answer(QMessageBox::AcceptRole); // a refusal is not remembered
    QTRY_VERIFY(cpuText().contains("Paused"));
    action("Stop")->trigger();
    QVERIFY(!question());
    QTRY_VERIFY(cpuText().contains("Stopped"));

    action("Disconnect")->trigger();
    QTRY_VERIFY(isEnabled("Connect"));
    connectMock();
    action("Pause")->trigger();
    QTRY_VERIFY(question());
    answer(QMessageBox::RejectRole);
}

void TestMainWindow::warningCanBeTurnedOff()
{
    QTemporaryDir folder;
    m_window->useSettings(folder.path());
    QAction *warn = action("Warn before Pause and Stop");
    QVERIFY(warn && warn->isChecked());
    connectMock();
    // Only together with a yes.
    action("Pause")->trigger();
    QTRY_VERIFY(question());
    question()->checkBox()->setChecked(true);
    answer(QMessageBox::RejectRole);
    QVERIFY(warn->isChecked());
    action("Pause")->trigger();
    QTRY_VERIFY(question());
    QVERIFY(!question()->checkBox()->isChecked());
    question()->checkBox()->setChecked(true);
    answer(QMessageBox::AcceptRole);
    QTRY_VERIFY(cpuText().contains("Paused"));
    QVERIFY(!warn->isChecked());

    // Not after a restart either.
    m_window->close();
    m_window = std::make_unique<MainWindow>();
    m_window->useSettings(folder.path());
    m_window->show();
    QTest::qWait(300);
    connectMock();
    action("Stop")->trigger();
    QTRY_VERIFY(cpuText().contains("Stopped"));
    QVERIFY(!question());

    // The menu turns it on again.
    action("Start")->trigger();
    QTRY_VERIFY(cpuText().contains("Running"));
    action("Warn before Pause and Stop")->trigger();
    action("Pause")->trigger();
    answer(QMessageBox::RejectRole);
}

void TestMainWindow::valuesStandStill()
{
    m_window->openElf(COLDHEX_FIXTURE_DIR "/sample.elf");
    auto *symbols = m_window->findChild<QTreeView *>("symbols");
    QTRY_COMPARE(symbols->model()->rowCount(), 10);
    symbols->selectAll();
    action("Add")->trigger();
    connectMock();
    const auto values = [this] {
        QStringList result;
        const auto *model = m_window->findChild<WatchView *>("watch")->model();
        for (int row = 0; row < model->rowCount(); ++row) {
            result.append(model->index(row, 1).data().toString());
        }
        return result;
    };
    QTest::qWait(400);
    const QStringList first = values();
    QTRY_VERIFY(values() != first);

    action("Pause")->trigger();
    answer(QMessageBox::AcceptRole);
    QTRY_VERIFY(cpuText().contains("Paused"));
    QTest::qWait(200);
    const QStringList paused = values();
    QTest::qWait(500);
    QCOMPARE(values(), paused);
    action("Resume")->trigger();
    QTRY_VERIFY(values() != paused);
}

void TestMainWindow::readingIsPausedInMenu()
{
    connectMock();
    QAction *reading = action("Pause reading");
    QVERIFY(reading);
    QVERIFY(!m_window->findChild<QToolBar *>("toolbar")->actions().contains(reading));
    reading->trigger();
    // The program in the target is not affected, and can still be controlled.
    QTest::qWait(300);
    QVERIFY(cpuText().contains("Running"));
    action("Pause")->trigger();
    answer(QMessageBox::AcceptRole);
    QTRY_VERIFY(cpuText().contains("Paused"));
}

void TestMainWindow::keysControlTheTarget()
{
    auto *probes = m_window->findChild<QComboBox *>("probe");
    probes->setCurrentIndex(probes->count() - 1);
    m_window->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
    const auto press = [this](Qt::Key key) { QTest::keyClick(m_window.get(), key); };
    press(Qt::Key_F1);
    QTRY_VERIFY(cpuText().contains("Running"));
    press(Qt::Key_F6);
    answer(QMessageBox::AcceptRole);
    QTRY_VERIFY(cpuText().contains("Paused"));
    m_window->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
    press(Qt::Key_F5);
    QTRY_VERIFY(cpuText().contains("Running"));
    press(Qt::Key_F7);
    QTRY_VERIFY(cpuText().contains("Stopped"));
    press(Qt::Key_F5);
    QTRY_VERIFY(cpuText().contains("Running"));

    // Also with the cursor in the watch list, where F2 is often used to edit.
    m_window->findChild<WatchView *>("watch")->setFocus();
    press(Qt::Key_F2);
    QTRY_VERIFY(isEnabled("Connect"));

    // No key has two meanings.
    QStringList keys;
    for (const QAction *action : m_window->findChildren<QAction *>()) {
        if (!action->shortcut().isEmpty()) {
            keys.append(action->shortcut().toString());
        }
    }
    QCOMPARE(keys.removeDuplicates(), 0);
}

void TestMainWindow::connectsAsChosen()
{
    QTemporaryDir folder;
    m_window->useSettings(folder.path());
    auto *choice = m_window->findChild<QComboBox *>("onConnect");
    auto *probes = m_window->findChild<QComboBox *>("probe");
    probes->setCurrentIndex(probes->count() - 1);
    QCOMPARE(choice->currentText(), "Keep running");
    connectMock(); // without a question
    QVERIFY(!choice->isEnabled());
    action("Disconnect")->trigger();
    QTRY_VERIFY(choice->isEnabled());

    choice->setCurrentIndex(1);
    action("Connect")->trigger();
    answer(QMessageBox::RejectRole);
    QTest::qWait(300);
    QVERIFY(isEnabled("Connect")); // not connected at all
    action("Connect")->trigger();
    answer(QMessageBox::AcceptRole);
    QTRY_VERIFY(cpuText().contains("Paused"));
    action("Stop")->trigger(); // once per connection is enough
    QTRY_VERIFY(cpuText().contains("Stopped"));
    action("Disconnect")->trigger();
    QTRY_VERIFY(isEnabled("Connect"));

    choice->setCurrentIndex(2);
    action("Warn before Pause and Stop")->setChecked(false);
    m_window->close();
    m_window = std::make_unique<MainWindow>();
    m_window->useSettings(folder.path());
    m_window->show();
    QTest::qWait(300);
    QCOMPARE(m_window->findChild<QComboBox *>("onConnect")->currentText(),
             "Stop at the beginning");
    probes = m_window->findChild<QComboBox *>("probe");
    probes->setCurrentIndex(probes->count() - 1);
    action("Connect")->trigger();
    QTRY_VERIFY(cpuText().contains("Stopped"));
    // Another program for the mock probe connects again, but holds nothing.
    m_window->openElf(COLDHEX_FIXTURE_DIR "/sample.elf");
    QTRY_VERIFY(cpuText().contains("Running"));
}

void TestMainWindow::showsProjectInfoInOneLine()
{
    const auto info = [this] {
        QStringList texts;
        for (const QLabel *label : m_window->findChildren<QLabel *>("dim")) {
            if (label->text().contains("variables") || label->text().contains("chip")) {
                texts.append(label->text());
            }
        }
        return texts;
    };
    m_window->openElf(COLDHEX_FIXTURE_DIR "/sample.elf");
    QTRY_COMPARE(info(), QStringList{"10 variables"});
    auto *chip = m_window->findChild<QLineEdit *>("chip");
    chip->setText("STM32F407VE");
    emit chip->editingFinished();
    QTRY_COMPARE(info(), QStringList{QString::fromUtf8("10 variables \u00B7 There are no chip files")});
}

QTEST_MAIN(TestMainWindow)
#include "test_main_window.moc"
