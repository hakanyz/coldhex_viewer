#ifndef COLDHEX_UI_MAINWINDOW_H
#define COLDHEX_UI_MAINWINDOW_H

#include "ui/ConsoleDock.h"
#include "ui/SettingsStore.h"
#include "worker/ChipDatabase.h"
#include "worker/ElfLoader.h"
#include "worker/PollingWorker.h"

#include <QFutureWatcher>
#include <QMainWindow>
#include <QThread>

#include <functional>

class BreakpointModel;
class PlotPanel;
class QComboBox;
class QLabel;
class QLineEdit;
class QSortFilterProxyModel;
class QSplitter;
class QTabWidget;
class QToolButton;
class QTreeView;
class RegisterModel;
class SourceFileModel;
class CpuRegisterModel;
class SourcePanel;
class SymbolListModel;
class WatchTreeModel;
class WatchView;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    void openElf(const QString &path);

    // Without this nothing is remembered. Call it before the window is shown;
    // from then on, changes are saved in the folder by themselves.
    void useSettings(const QString &folder);
    void openLastElf();

    // The folder with the chips whose registers are known, see ChipDatabase.
    void useChips(const QString &folder);

    QMenu *createPopupMenu() override;

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    using LogLevel = ConsoleDock::Level;

    void createActions();
    void createMenus();
    void createSettingsDock();
    void createConsoleDock();
    void createFilePage();
    void createCpuPage();
    void showCpuPage(bool shown);
    void updateWantedRegisters();
    void createCentralArea();
    void startWorker();

    void chooseElf();
    void showSymbols(const std::shared_ptr<const ElfSymbols> &symbols, bool reloaded);
    void showElfError(ElfError error, const QString &detail);
    void addSelectedVariables();

    // As the user chose it in m_onConnectBox, with a warning if that holds the program.
    void connectAsChosen();
    void connectProbe(CpuState wanted = CpuState::Running);
    void showState(PollingWorker::State state);
    void showLinkLoss(ProbeStatus reason);
    // Pauses or stops the processor. Asks the first time after connecting, if the
    // user wants that.
    void holdCpu(CpuState wanted);
    void stepCpu(StepKind kind);
    void showStepProblem(CpuStepper::State reason);
    // Does it at once, or after the user agreed that the program can be held.
    void askToHold(const QString &actionText, const std::function<void()> &action);
    void toggleBreakpoint(const QString &path, int line);
    void switchBreakpoint(const QString &path, int line, bool on);
    void turnAllBreakpointsOn();
    void sendBreakpoints();
    void showCpuState(CpuState state);
    // The next instruction of a processor that stands still.
    void showPlace(quint32 address);
    void showCpuError(CpuState wanted, ProbeStatus status);
    void showSamples(const std::vector<Sample> &samples);
    void togglePlots();
    void updateReads();
    int samplingInterval() const; // in milliseconds
    void updateRate();
    void showProbes(const std::vector<ProbeInfo> &probes);
    void showConnectError(ProbeStatus status);
    void showWriteError(const QString &change, quint32 address, ProbeStatus status);
    void showProgramCheck(PollingWorker::ProgramCheck result, quint32 address);
    void updateControls();
    bool isMockSelected() const;
    ProbeFactory probeFactory() const;
    // The Flash content to expect; empty if there is nothing to compare.
    std::vector<MemoryRegion> expectedProgram() const;

    void log(LogLevel level, const QString &text);
    void setPlotWindow(bool ownWindow);
    void setSourceWindow(bool ownWindow);
    // The user asked for it, so it opens if it is closed.
    void showSource();

    void saveSettings();
    void saveProgram(); // the watch list and plot of the current program
    void restoreProgram();
    void restoreRows();
    // Empty for none.
    void chooseChip(const QString &chip);
    void showRegisters();
    void showUnknownChip(const QString &chip);
    void showProjectInfo();
    // The variables of the program, and the registers of the chip.
    std::shared_ptr<const ElfSymbols> watchSymbols() const;
    void warnAboutDamage(const QString &what);

    std::optional<SettingsStore> m_store;
    QTimer m_saveTimer;
    bool m_saveFailed = false;
    QString m_program;   // its watch list is shown; empty until it is restored
    QString m_lastProgram;
    QString m_lastProbe; // the last one that was connected

    using Peripherals = std::shared_ptr<const std::vector<Peripheral>>;
    ChipDatabase m_chips;
    QString m_chip; // see chooseChip()
    Peripherals m_peripherals;
    QFutureWatcher<Peripherals> m_registerLoader;
    std::optional<QJsonObject> m_savedProgram; // until it is restored

    ElfLoader m_loader;
    std::shared_ptr<const ElfSymbols> m_symbols;

    QThread m_workerThread;
    PollingWorker *m_worker = nullptr; // lives in m_workerThread
    PollingWorker::State m_state = PollingWorker::State::Disconnected;
    CpuState m_cpuState = CpuState::Unknown;
    std::optional<int> m_breakpointCapacity; // known shortly after connecting
    std::vector<quint32> m_sentBreakpoints;
    bool m_holdingAllowed = false; // the user answered holdCpu()
    std::vector<ProbeInfo> m_probes; // first entries of m_probeBox; the mock probe is last
    int m_valueCount = 0;
    int m_sampleCount = 0; // since the last updateRate()
    QTimer m_rateTimer;

    SymbolListModel *m_symbolModel = nullptr;
    QSortFilterProxyModel *m_symbolFilter = nullptr;
    RegisterModel *m_registerModel = nullptr;
    QSortFilterProxyModel *m_registerFilter = nullptr;
    SourceFileModel *m_fileModel = nullptr;
    CpuRegisterModel *m_cpuModel = nullptr;
    QSortFilterProxyModel *m_fileFilter = nullptr;
    WatchTreeModel *m_watchModel = nullptr;
    BreakpointModel *m_breakpointModel = nullptr;

    QAction *m_connectAction = nullptr;
    QAction *m_disconnectAction = nullptr;
    QAction *m_openAction = nullptr;
    QAction *m_reloadAction = nullptr;
    QAction *m_startAction = nullptr;
    QAction *m_pauseAction = nullptr;
    QAction *m_stopAction = nullptr;
    QList<QAction *> m_stepActions;
    QAction *m_warnAction = nullptr; // whether holdCpu() asks
    QAction *m_pauseReadingAction = nullptr;
    QAction *m_addAction = nullptr;
    QAction *m_removeAction = nullptr;
    QAction *m_plotAction = nullptr;
    QAction *m_sourceAction = nullptr; // shows m_sourcePanel

    QLineEdit *m_elfPath = nullptr;
    QLabel *m_projectInfo = nullptr;
    QString m_variableText; // both are in m_projectInfo
    QString m_chipText;
    QLineEdit *m_chipEdit = nullptr;
    QTabWidget *m_tabs = nullptr;
    QWidget *m_registerPage = nullptr;
    QTreeView *m_registerView = nullptr;
    QWidget *m_filePage = nullptr;
    QTreeView *m_fileView = nullptr;
    QComboBox *m_probeBox = nullptr;
    QToolButton *m_findButton = nullptr;
    QComboBox *m_speedBox = nullptr;
    QComboBox *m_rateBox = nullptr;
    QComboBox *m_onConnectBox = nullptr;
    QTreeView *m_symbolView = nullptr;
    WatchView *m_watchView = nullptr;
    PlotPanel *m_plotPanel = nullptr;
    SourcePanel *m_sourcePanel = nullptr;
    QWidget *m_cpuPage = nullptr; // a tab only while the machine code is shown
    QTreeView *m_cpuView = nullptr;
    QSplitter *m_sourceSplitter = nullptr; // source and watch list
    QSplitter *m_splitter = nullptr; // these two and plot
    QByteArray m_splitterState;
    QByteArray m_plotWindowGeometry;
    QByteArray m_sourceSplitterState; // while the source has its own window
    QByteArray m_sourceWindowGeometry;
    ConsoleDock *m_console = nullptr;
    QLabel *m_stateLabel = nullptr;
    QLabel *m_cpuLabel = nullptr;
    QLabel *m_rateLabel = nullptr;
};

#endif // COLDHEX_UI_MAINWINDOW_H
