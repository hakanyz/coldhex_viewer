#ifndef COLDHEX_UI_MAINWINDOW_H
#define COLDHEX_UI_MAINWINDOW_H

#include "ui/ConsoleDock.h"
#include "worker/ElfLoader.h"
#include "worker/PollingWorker.h"

#include <QMainWindow>
#include <QThread>

class PlotPanel;
class QComboBox;
class QLabel;
class QLineEdit;
class QSortFilterProxyModel;
class QSplitter;
class QToolButton;
class QTreeView;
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

    QMenu *createPopupMenu() override;

private:
    using LogLevel = ConsoleDock::Level;

    void createActions();
    void createMenus();
    void createSettingsDock();
    void createConsoleDock();
    void createCentralArea();
    void startWorker();

    void chooseElf();
    void showSymbols(const std::shared_ptr<const ElfSymbols> &symbols, bool reloaded);
    void showElfError(ElfError error, const QString &detail);
    void addSelectedVariables();

    void connectProbe();
    void showState(PollingWorker::State state);
    void showLinkLoss(ProbeStatus reason);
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

    ElfLoader m_loader;
    std::shared_ptr<const ElfSymbols> m_symbols;

    QThread m_workerThread;
    PollingWorker *m_worker = nullptr; // lives in m_workerThread
    PollingWorker::State m_state = PollingWorker::State::Disconnected;
    std::vector<ProbeInfo> m_probes; // first entries of m_probeBox; the mock probe is last
    int m_valueCount = 0;
    int m_sampleCount = 0; // since the last updateRate()
    QTimer m_rateTimer;

    SymbolListModel *m_symbolModel = nullptr;
    QSortFilterProxyModel *m_symbolFilter = nullptr;
    WatchTreeModel *m_watchModel = nullptr;

    QAction *m_connectAction = nullptr;
    QAction *m_disconnectAction = nullptr;
    QAction *m_openAction = nullptr;
    QAction *m_reloadAction = nullptr;
    QAction *m_pauseAction = nullptr;
    QAction *m_addAction = nullptr;
    QAction *m_removeAction = nullptr;
    QAction *m_plotAction = nullptr;

    QLineEdit *m_elfPath = nullptr;
    QLabel *m_elfInfo = nullptr;
    QComboBox *m_probeBox = nullptr;
    QToolButton *m_findButton = nullptr;
    QComboBox *m_speedBox = nullptr;
    QComboBox *m_rateBox = nullptr;
    QTreeView *m_symbolView = nullptr;
    WatchView *m_watchView = nullptr;
    PlotPanel *m_plotPanel = nullptr;
    QSplitter *m_splitter = nullptr; // watch list and plot
    QByteArray m_splitterState;
    QByteArray m_plotWindowGeometry;
    ConsoleDock *m_console = nullptr;
    QLabel *m_stateLabel = nullptr;
    QLabel *m_rateLabel = nullptr;
};

#endif // COLDHEX_UI_MAINWINDOW_H
