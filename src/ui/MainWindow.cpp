#include "ui/MainWindow.h"

#include "core/CmsisDapProbe.h"
#include "core/CortexMRegisters.h"
#include "core/MockProbe.h"
#include "ui/BreakpointModel.h"
#include "ui/ChipListModel.h"
#include "ui/PlotPanel.h"
#include "ui/RegisterModel.h"
#include "ui/CpuRegisterModel.h"
#include "ui/SourceFileModel.h"
#include "ui/SourcePanel.h"
#include "ui/SymbolListModel.h"
#include "ui/Theme.h"
#include "ui/WatchTreeModel.h"
#include "ui/WatchView.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QtConcurrent>

#include <algorithm>
#include <utility>

namespace {

QIcon icon(const char *name)
{
    return QIcon(QStringLiteral(":/icons/%1.png").arg(QLatin1String(name)));
}

QString hexAddress(quint32 address)
{
    return QStringLiteral("0x%1").arg(address, 8, 16, QLatin1Char('0'));
}

QString probeName(const ProbeInfo &probe)
{
    const QString name = QString::fromStdString(probe.product);
    return QStringLiteral("%1 [%2:%3]")
        .arg(name.isEmpty() ? QStringLiteral("CMSIS-DAP") : name)
        .arg(probe.vendorId, 4, 16, QLatin1Char('0'))
        .arg(probe.productId, 4, 16, QLatin1Char('0'));
}

QString coreName(quint32 cpuid)
{
    switch (cortexm::cpuid::partNumber(cpuid)) {
    case 0xC20:
        return QStringLiteral("Cortex-M0");
    case 0xC60:
        return QStringLiteral("Cortex-M0+");
    case 0xC23:
        return QStringLiteral("Cortex-M3");
    case 0xC24:
        return QStringLiteral("Cortex-M4");
    case 0xC27:
        return QStringLiteral("Cortex-M7");
    case 0xD20:
        return QStringLiteral("Cortex-M23");
    case 0xD21:
        return QStringLiteral("Cortex-M33");
    default:
        return QStringLiteral("CPUID %1").arg(hexAddress(cpuid));
    }
}

const QString SettingsName = QStringLiteral("settings");
constexpr int SaveInterval = 3000; // milliseconds

// Lets the mock probe change plain numbers, so that the live view has something
// to show. Members of structs keep their value until the user changes them.
std::vector<MockProbe::MovingValue> movingValues(const ElfSymbols &symbols)
{
    std::vector<MockProbe::MovingValue> result;
    for (const Variable &variable : symbols.variables()) {
        const TypeInfo &type = symbols.type(variable.node.type);
        const bool isNumber = type.kind == TypeKind::UnsignedInt
            || type.kind == TypeKind::SignedInt || type.kind == TypeKind::Float;
        if (variable.writable && isNumber && type.size == 4 && variable.node.address % 4 == 0) {
            result.push_back({variable.node.address, type.kind});
        }
    }
    return result;
}

// Where the mock probe can stand when it is paused.
std::vector<std::uint32_t> codePlaces(const ElfSymbols &symbols)
{
    constexpr std::size_t Step = 7; // not always the next line
    std::vector<std::uint32_t> result;
    const std::vector<LineMapping> &places = symbols.breakpointPlaces();
    for (std::size_t i = 0; i < places.size(); i += Step) {
        result.push_back(places[i].address);
    }
    return result;
}

// Gives the action a key and shows it in the corner of its button.
void addKey(QToolBar *bar, QAction *action, const QKeySequence &key)
{
    action->setShortcut(key);
    action->setShortcutContext(Qt::ApplicationShortcut); // also in the window of the plot
    action->setAutoRepeat(false);
    QWidget *button = bar->widgetForAction(action);
    auto *label = new QLabel(action->shortcut().toString(QKeySequence::NativeText));
    label->setObjectName(QStringLiteral("key"));
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *layout = new QVBoxLayout(button);
    layout->setContentsMargins(0, 2, 4, 0);
    layout->addWidget(label, 0, Qt::AlignTop | Qt::AlignRight);
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_symbolModel(new SymbolListModel(this))
    , m_symbolFilter(new QSortFilterProxyModel(this))
    , m_registerModel(new RegisterModel(this))
    , m_registerFilter(new QSortFilterProxyModel(this))
    , m_fileModel(new SourceFileModel(this))
    , m_cpuModel(new CpuRegisterModel(this))
    , m_fileFilter(new QSortFilterProxyModel(this))
    , m_watchModel(new WatchTreeModel(this))
    , m_breakpointModel(new BreakpointModel(this))
{
    setWindowTitle(QStringLiteral("ColdHex Viewer"));
    setWindowIcon(icon("app"));
    resize(1400, 860);

    m_symbolFilter->setSourceModel(m_symbolModel);
    m_symbolFilter->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_registerFilter->setSourceModel(m_registerModel);
    m_registerFilter->setFilterCaseSensitivity(Qt::CaseInsensitive);
    // The name of a peripheral shows all of its registers.
    m_registerFilter->setRecursiveFilteringEnabled(true);
    m_registerFilter->setAutoAcceptChildRows(true);
    m_fileFilter->setSourceModel(m_fileModel);
    m_fileFilter->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_fileFilter->setRecursiveFilteringEnabled(true);

    createActions();
    createSettingsDock();
    createConsoleDock();
    createCentralArea();
    createMenus();
    startWorker();

    connect(&m_loader, &ElfLoader::loaded, this, &MainWindow::showSymbols);
    connect(&m_loader, &ElfLoader::failed, this, &MainWindow::showElfError);
    connect(&m_registerLoader, &QFutureWatcher<Peripherals>::finished, this,
            &MainWindow::showRegisters);

    connect(&m_rateTimer, &QTimer::timeout, this, &MainWindow::updateRate);
    m_rateTimer.start(1000);

    showState(PollingWorker::State::Disconnected);
}

void MainWindow::useSettings(const QString &folder)
{
    m_store.emplace(folder);
    QJsonObject loaded;
    if (m_store->load(SettingsName, loaded) == SettingsStore::Result::Damaged) {
        warnAboutDamage(tr("The settings"));
    }
    const QJsonObject &settings = loaded; // reading must not add missing keys
    const auto bytes = [&](const char *key) {
        return QByteArray::fromBase64(settings[QLatin1String(key)].toString().toLatin1());
    };
    restoreGeometry(bytes("geometry"));
    restoreState(bytes("layout"));
    if (settings[QLatin1String("consoleFolded")].toBool()) {
        m_console->setFolded(true);
        m_console->setOpenHeight(settings[QLatin1String("consoleHeight")].toInt(130));
    }
    m_splitterState = bytes("splitter");
    m_splitter->restoreState(m_splitterState);
    m_sourceSplitter->restoreState(bytes("sourceSplitter"));
    m_sourceWindowGeometry = bytes("sourceGeometry");
    winId(); // the window of the source belongs to this one, which is not shown yet
    m_sourcePanel->setOwnWindow(settings[QLatin1String("sourceWindow")].toBool());
    m_sourceAction->setChecked(settings[QLatin1String("source")].toBool());
    m_plotWindowGeometry = bytes("plotGeometry");
    m_plotPanel->setOwnWindow(settings[QLatin1String("plotWindow")].toBool());

    const auto choose = [&](QComboBox *box, const char *key) {
        const QJsonValue value = settings[QLatin1String(key)];
        const int index = value.isDouble() ? box->findData(value.toInt()) : -1;
        if (index >= 0) {
            box->setCurrentIndex(index);
        }
    };
    choose(m_speedBox, "speed");
    choose(m_rateBox, "rate");
    choose(m_onConnectBox, "onConnect");
    m_warnAction->setChecked(settings[QLatin1String("warnBeforeHolding")].toBool(true));
    m_lastProbe = settings[QLatin1String("probe")].toString();
    m_lastProgram = settings[QLatin1String("program")].toString();

    connect(&m_saveTimer, &QTimer::timeout, this, &MainWindow::saveSettings);
    m_saveTimer.start(SaveInterval);
}

void MainWindow::openLastElf()
{
    if (m_lastProgram.isEmpty()) {
        return;
    }
    if (QFileInfo::exists(m_lastProgram)) {
        openElf(m_lastProgram);
    } else {
        log(LogLevel::Warning, tr("The last program is not there any more: %1")
                                   .arg(QDir::toNativeSeparators(m_lastProgram)));
    }
}

void MainWindow::saveSettings()
{
    if (!m_store) {
        return;
    }
    if (m_plotPanel->isWindow()) {
        m_plotWindowGeometry = m_plotPanel->saveGeometry();
    } else if (m_plotPanel->isVisible()) {
        m_splitterState = m_splitter->saveState();
    }
    if (m_sourcePanel->isWindow()) {
        m_sourceWindowGeometry = m_sourcePanel->saveGeometry();
    } else {
        m_sourceSplitterState = m_sourceSplitter->saveState();
    }
    const auto text = [](const QByteArray &bytes) { return QString::fromLatin1(bytes.toBase64()); };
    const QJsonObject settings{
        {QStringLiteral("geometry"), text(saveGeometry())},
        {QStringLiteral("layout"), text(saveState())},
        {QStringLiteral("consoleFolded"), m_console->isFolded()},
        {QStringLiteral("consoleHeight"), m_console->openHeight()},
        {QStringLiteral("splitter"), text(m_splitterState)},
        {QStringLiteral("source"), m_sourceAction->isChecked()},
        {QStringLiteral("sourceSplitter"), text(m_sourceSplitterState)},
        {QStringLiteral("sourceGeometry"), text(m_sourceWindowGeometry)},
        {QStringLiteral("sourceWindow"), m_sourcePanel->isWindow()},
        {QStringLiteral("plotGeometry"), text(m_plotWindowGeometry)},
        {QStringLiteral("plotWindow"), m_plotPanel->isWindow()},
        {QStringLiteral("speed"), m_speedBox->currentData().toInt()},
        {QStringLiteral("rate"), m_rateBox->currentData().toInt()},
        {QStringLiteral("onConnect"), m_onConnectBox->currentData().toInt()},
        {QStringLiteral("warnBeforeHolding"), m_warnAction->isChecked()},
        {QStringLiteral("probe"), m_lastProbe},
        {QStringLiteral("program"), m_lastProgram},
    };
    const bool saved = m_store->save(SettingsName, settings);
    saveProgram();
    if (!saved && !m_saveFailed) {
        m_saveFailed = true; // once is enough
        log(LogLevel::Warning, tr("The settings cannot be saved."));
    }
}

void MainWindow::saveProgram()
{
    if (!m_store || m_program.isEmpty()) {
        return;
    }
    const QJsonObject content{
        {QStringLiteral("program"), m_program},
        {QStringLiteral("chip"), m_chip},
        {QStringLiteral("rows"), m_watchModel->saveRows()},
        {QStringLiteral("expanded"), m_watchView->saveExpandedRows()},
        {QStringLiteral("plot"), m_plotPanel->saveState()},
        {QStringLiteral("source"), m_sourcePanel->saveState()},
        {QStringLiteral("breakpoints"), m_breakpointModel->saveState()},
    };
    (void)m_store->save(SettingsStore::nameFor(m_program), content);
}

void MainWindow::restoreProgram()
{
    m_lastProgram = QFileInfo(m_loader.path()).absoluteFilePath();
    QJsonObject loaded;
    if (m_store
        && m_store->load(SettingsStore::nameFor(m_lastProgram), loaded)
            == SettingsStore::Result::Damaged) {
        warnAboutDamage(tr("The watch list"));
    }
    // The rows can contain registers, so the chip has to be loaded first. Until
    // then nothing is saved.
    m_savedProgram = loaded;
    const QString chip = std::as_const(loaded)[QLatin1String("chip")].toString();
    if (chip.isEmpty()) {
        const QSignalBlocker blocker(m_chipEdit);
        m_chipEdit->clear();
    }
    chooseChip(chip);
}

void MainWindow::restoreRows()
{
    if (!m_savedProgram) {
        return;
    }
    const QJsonObject content = *std::exchange(m_savedProgram, std::nullopt);
    m_program = m_lastProgram;
    if (content.isEmpty()) {
        return; // a new program
    }
    const std::map<int, int> ids
        = m_watchModel->restoreRows(content[QLatin1String("rows")].toArray());
    m_watchView->restoreExpandedRows(content[QLatin1String("expanded")].toArray());
    m_plotPanel->restoreState(content[QLatin1String("plot")].toObject(), ids);
    m_sourcePanel->restoreState(content[QLatin1String("source")].toObject());
    m_breakpointModel->restoreState(content[QLatin1String("breakpoints")].toArray());
}

void MainWindow::warnAboutDamage(const QString &what)
{
    log(LogLevel::Warning,
        tr("%1 cannot be read and starts empty. The old file was kept, with the ending .damaged.")
            .arg(what));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    saveSettings();
    QMainWindow::closeEvent(event);
}

MainWindow::~MainWindow()
{
    m_workerThread.quit();
    m_workerThread.wait();
}

void MainWindow::createActions()
{
    m_connectAction = new QAction(icon("connect"), tr("Connect"), this);
    connect(m_connectAction, &QAction::triggered, this, &MainWindow::connectAsChosen);

    m_disconnectAction = new QAction(icon("disconnect"), tr("Disconnect"), this);
    connect(m_disconnectAction, &QAction::triggered, this,
            [this] { QMetaObject::invokeMethod(m_worker, &PollingWorker::stop); });

    m_openAction = new QAction(icon("open"), tr("Open ELF"), this);
    m_openAction->setShortcut(QKeySequence::Open);
    connect(m_openAction, &QAction::triggered, this, &MainWindow::chooseElf);

    m_reloadAction = new QAction(icon("reload"), tr("Reload"), this);
    m_reloadAction->setShortcut(Qt::CTRL | Qt::Key_R); // F5 starts the program
    m_reloadAction->setEnabled(false);
    connect(m_reloadAction, &QAction::triggered, &m_loader, &ElfLoader::reload);

    m_startAction = new QAction(icon("start"), tr("Start"), this);
    connect(m_startAction, &QAction::triggered, this,
            [this] { QMetaObject::invokeMethod(m_worker, &PollingWorker::startCpu); });
    m_pauseAction = new QAction(icon("pause"), tr("Pause"), this);
    m_pauseAction->setToolTip(tr("Hold the program in the target where it is"));
    connect(m_pauseAction, &QAction::triggered, this, [this] { holdCpu(CpuState::Paused); });
    m_stopAction = new QAction(icon("stop"), tr("Stop"), this);
    m_stopAction->setToolTip(tr("Reset the chip and hold it at the beginning of its program"));
    connect(m_stopAction, &QAction::triggered, this, [this] { holdCpu(CpuState::Stopped); });

    m_warnAction = new QAction(tr("Warn before Pause and Stop"), this);
    m_warnAction->setCheckable(true);
    m_warnAction->setChecked(true);

    m_pauseReadingAction = new QAction(tr("Pause reading"), this);
    m_pauseReadingAction->setCheckable(true);
    m_pauseReadingAction->setToolTip(tr("Stop updating the values; the target keeps running"));
    connect(m_pauseReadingAction, &QAction::toggled, this, [this](bool paused) {
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, paused] {
            worker->setPaused(paused);
        });
        showState(m_state);
    });

    m_addAction = new QAction(icon("add"), tr("Add"), this);
    m_addAction->setToolTip(tr("Watch the selected variables"));
    m_addAction->setEnabled(false);
    connect(m_addAction, &QAction::triggered, this, &MainWindow::addSelectedVariables);

    m_removeAction = new QAction(icon("remove"), tr("Remove"), this);
    m_removeAction->setToolTip(tr("Stop watching the selected variables"));
    m_removeAction->setEnabled(false);

    m_plotAction = new QAction(icon("plot"), tr("Plot"), this);
    m_plotAction->setToolTip(tr("Draw the selected variables over time"));
    m_plotAction->setEnabled(false);

    m_sourceAction = new QAction(icon("source"), tr("Source"), this);
    m_sourceAction->setToolTip(tr("Show the source code beside the watch list"));
    m_sourceAction->setCheckable(true);
    connect(m_sourceAction, &QAction::toggled, this,
            [this](bool visible) {
                m_sourcePanel->setVisible(visible);
                if (visible) {
                    m_sourcePanel->returnToHeldLine();
                }
            });

    const auto addStep = [this](const char *iconName, const QString &text, const QString &toolTip,
                                StepKind kind) {
        auto *action = new QAction(icon(iconName), text, this);
        action->setToolTip(toolTip);
        connect(action, &QAction::triggered, this, [this, kind] { stepCpu(kind); });
        m_stepActions.append(action);
    };
    addStep("step-over", tr("Step over"), tr("Go to the next line, without entering functions"),
            StepKind::Over);
    addStep("step-into", tr("Step into"), tr("Go to the next line, also in a called function"),
            StepKind::Into);
    addStep("step-out", tr("Step out"), tr("Go on until this function returns"), StepKind::Out);

    QToolBar *bar = addToolBar(tr("Toolbar"));
    bar->setObjectName(QStringLiteral("toolbar")); // for saveState()
    bar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    bar->setIconSize({20, 20});
    bar->addActions({m_connectAction, m_disconnectAction});
    addKey(bar, m_connectAction, Qt::Key_F1);
    addKey(bar, m_disconnectAction, Qt::Key_F2);
    bar->addSeparator();
    // These affect the target, so they look different.
    for (QAction *action : QList{m_startAction, m_pauseAction, m_stopAction} + m_stepActions) {
        bar->addAction(action);
        QWidget *button = bar->widgetForAction(action);
        button->setProperty("controlsCpu", true);
        // The change from "Start" to "Resume" must not move the others.
        button->setMinimumWidth(button->fontMetrics().horizontalAdvance(
                                    m_stepActions.contains(action) ? action->text() : tr("Resume"))
                                + 34);
    }
    // Space for its long key.
    QWidget *outButton = bar->widgetForAction(m_stepActions.last());
    outButton->setMinimumWidth(outButton->minimumWidth() + 26);
    addKey(bar, m_startAction, Qt::Key_F5);
    addKey(bar, m_pauseAction, Qt::Key_F6);
    addKey(bar, m_stopAction, Qt::Key_F7);
    addKey(bar, m_stepActions[0], Qt::Key_F10);
    addKey(bar, m_stepActions[1], Qt::Key_F11);
    addKey(bar, m_stepActions[2], Qt::CTRL | Qt::Key_F11);
    bar->addSeparator();
    bar->addActions({m_openAction, m_reloadAction});
    bar->addSeparator();
    bar->addActions({m_addAction, m_removeAction, m_plotAction});
    bar->addSeparator();
    bar->addAction(m_sourceAction);
}

void MainWindow::createMenus()
{
    QMenu *file = menuBar()->addMenu(tr("File"));
    file->addActions({m_openAction, m_reloadAction});
    file->addSeparator();
    file->addAction(tr("Exit"), this, &QWidget::close);

    QMenu *target = menuBar()->addMenu(tr("Target"));
    target->addActions({m_connectAction, m_disconnectAction});
    target->addSeparator();
    target->addActions({m_startAction, m_pauseAction, m_stopAction});
    target->addActions(m_stepActions);
    target->addAction(m_warnAction);
    target->addSeparator();
    target->addAction(m_pauseReadingAction);

    menuBar()->addAction(createPopupMenu()->menuAction());
    menuBar()->actions().last()->setText(tr("View"));

    QMenu *help = menuBar()->addMenu(tr("Help"));
    help->addAction(tr("About ColdHex Viewer"), this, [this] {
        QMessageBox::about(this, tr("About ColdHex Viewer"),
                           tr("ColdHex Viewer %1\n\nLive watch for ARM Cortex-M targets.\n"
                              "Free software under the GNU GPL, version 3.")
                               .arg(QApplication::applicationVersion()));
    });
}

QMenu *MainWindow::createPopupMenu()
{
    // The console is folded, never hidden.
    QMenu *menu = QMainWindow::createPopupMenu();
    menu->removeAction(m_console->toggleViewAction());
    menu->addAction(m_console->openAction());
    menu->addAction(m_sourceAction);
    return menu;
}

void MainWindow::createSettingsDock()
{
    auto *elfGroup = new QGroupBox(tr("Project"));
    auto *openButton = new QPushButton(tr("Open"));
    connect(openButton, &QPushButton::clicked, m_openAction, &QAction::trigger);
    m_elfPath = new QLineEdit;
    m_elfPath->setReadOnly(true);
    m_elfPath->setPlaceholderText(tr("No file"));
    auto *elfLayout = new QGridLayout(elfGroup);
    elfLayout->addWidget(openButton, 0, 0);
    elfLayout->addWidget(m_elfPath, 0, 1);

    m_chipEdit = new QLineEdit;
    m_chipEdit->setObjectName(QStringLiteral("chip"));
    m_chipEdit->setClearButtonEnabled(true);
    m_chipEdit->setEnabled(false); // it belongs to a program
    m_chipEdit->setPlaceholderText(tr("No chip files"));
    connect(m_chipEdit, &QLineEdit::editingFinished, this, [this] {
        if (m_chipEdit->text().trimmed() != m_chip) {
            chooseChip(m_chipEdit->text().trimmed());
        }
    });
    connect(m_chipEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        if (text.isEmpty() && !m_chip.isEmpty()) {
            chooseChip({});
        }
    });
    auto *chipLabel = new QLabel(tr("Chip"));
    chipLabel->setAlignment(Qt::AlignCenter);
    elfLayout->addWidget(chipLabel, 1, 0);
    elfLayout->addWidget(m_chipEdit, 1, 1);
    m_projectInfo = new QLabel;
    m_projectInfo->setObjectName(QStringLiteral("dim"));
    m_projectInfo->setMinimumWidth(1); // a long text must not make the panel wider
    elfLayout->addWidget(m_projectInfo, 2, 0, 1, 2);
    m_variableText = tr("Built with debug information (-g)");
    showProjectInfo();

    auto *connectionGroup = new QGroupBox(tr("Connection"));
    m_probeBox = new QComboBox;
    m_probeBox->setObjectName(QStringLiteral("probe"));
    // A long probe name must not make the panel wider.
    m_probeBox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    connect(m_probeBox, &QComboBox::currentIndexChanged, this, &MainWindow::updateControls);
    m_findButton = new QToolButton;
    m_findButton->setIcon(icon("reload"));
    m_findButton->setToolTip(tr("Search for probes again"));
    connect(m_findButton, &QToolButton::clicked, this,
            [this] { QMetaObject::invokeMethod(m_worker, &PollingWorker::findProbes); });
    auto *probeRow = new QHBoxLayout;
    probeRow->addWidget(m_probeBox, 1);
    probeRow->addWidget(m_findButton);

    m_speedBox = new QComboBox;
    m_speedBox->setObjectName(QStringLiteral("speed"));
    for (const int kilohertz : {100, 500, 1000, 2000, 4000, 8000, 10000}) {
        m_speedBox->addItem(kilohertz < 1000 ? tr("%1 kHz").arg(kilohertz)
                                             : tr("%1 MHz").arg(kilohertz / 1000),
                            kilohertz * 1000);
    }
    m_speedBox->setCurrentIndex(3);
    m_speedBox->setToolTip(tr("SWD clock. Choose a lower one for long wires."));
    m_rateBox = new QComboBox;
    m_rateBox->setObjectName(QStringLiteral("rate"));
    for (const int rate : {5, 10, 20, 50, 100, 200, 500, 1000}) {
        m_rateBox->addItem(tr("%1 Hz").arg(rate), rate);
    }
    m_rateBox->addItem(tr("Fastest"), 0);
    m_rateBox->setToolTip(tr("Above 50 Hz, only plotted values are read that often. The status "
                             "bar shows the rate that is reached."));
    m_rateBox->setCurrentIndex(2);
    connect(m_rateBox, &QComboBox::currentIndexChanged, this, [this] {
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, interval = samplingInterval()] {
            worker->setInterval(interval);
        });
    });
    auto *connectionLayout = new QFormLayout(connectionGroup);
    connectionLayout->addRow(tr("Probe"), probeRow);
    connectionLayout->addRow(tr("Speed"), m_speedBox);
    connectionLayout->addRow(tr("Sampling"), m_rateBox);
    m_onConnectBox = new QComboBox;
    m_onConnectBox->setObjectName(QStringLiteral("onConnect"));
    m_onConnectBox->addItem(tr("Keep running"), static_cast<int>(CpuState::Running));
    m_onConnectBox->addItem(tr("Pause"), static_cast<int>(CpuState::Paused));
    m_onConnectBox->addItem(tr("Stop at the beginning"), static_cast<int>(CpuState::Stopped));
    m_onConnectBox->setToolTip(tr("What happens to the program in the target when you connect.\n"
                                  "Stop at the beginning resets the chip."));
    connectionLayout->addRow(tr("On connect"), m_onConnectBox);

    auto *variablesPage = new QWidget;
    auto *filter = new QLineEdit;
    filter->setObjectName(QStringLiteral("filter"));
    filter->setPlaceholderText(tr("Filter by name"));
    filter->setClearButtonEnabled(true);
    filter->addAction(icon("search"), QLineEdit::LeadingPosition);
    connect(filter, &QLineEdit::textChanged, m_symbolFilter,
            &QSortFilterProxyModel::setFilterFixedString);

    m_symbolView = new QTreeView;
    m_symbolView->setObjectName(QStringLiteral("symbols"));
    m_symbolView->setModel(m_symbolFilter);
    m_symbolView->setRootIsDecorated(false);
    m_symbolView->setUniformRowHeights(true);
    m_symbolView->setAlternatingRowColors(true);
    m_symbolView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_symbolView->header()->resizeSection(0, 170);
    connect(m_symbolView, &QTreeView::activated, this, &MainWindow::addSelectedVariables);
    connect(m_symbolView->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        m_addAction->setEnabled(m_symbolView->selectionModel()->hasSelection());
    });
    auto *variablesLayout = new QVBoxLayout(variablesPage);
    variablesLayout->addWidget(filter);
    variablesLayout->addWidget(m_symbolView);

    auto *registerFilter = new QLineEdit;
    registerFilter->setObjectName(QStringLiteral("registerFilter"));
    registerFilter->setPlaceholderText(tr("Filter by name"));
    registerFilter->setClearButtonEnabled(true);
    registerFilter->addAction(icon("search"), QLineEdit::LeadingPosition);
    connect(registerFilter, &QLineEdit::textChanged, m_registerFilter,
            &QSortFilterProxyModel::setFilterFixedString);
    m_registerView = new QTreeView;
    m_registerView->setObjectName(QStringLiteral("registers"));
    m_registerView->setModel(m_registerFilter);
    m_registerView->setUniformRowHeights(true);
    m_registerView->setAlternatingRowColors(true);
    m_registerView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_registerView->header()->resizeSection(0, 170);
    connect(m_registerView, &QTreeView::activated, this, &MainWindow::addSelectedVariables);
    connect(m_registerView->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this] { m_addAction->setEnabled(m_registerView->selectionModel()->hasSelection()); });
    m_registerPage = new QWidget;
    auto *registerLayout = new QVBoxLayout(m_registerPage);
    registerLayout->addWidget(registerFilter);
    registerLayout->addWidget(m_registerView);

    m_tabs = new QTabWidget;
    m_tabs->addTab(variablesPage, tr("Variables"));
    createFilePage();
    createCpuPage();
    connect(m_tabs, &QTabWidget::currentChanged, this, [this] {
        const QTreeView *view
            = m_tabs->currentWidget() == m_registerPage ? m_registerView : m_symbolView;
        m_addAction->setEnabled(m_tabs->currentWidget() != m_filePage
                                && m_tabs->currentWidget() != m_cpuPage
                                && view->selectionModel()->hasSelection());
    });

    auto *panel = new QWidget;
    auto *layout = new QVBoxLayout(panel);
    layout->addWidget(elfGroup);
    layout->addWidget(connectionGroup);
    layout->addWidget(m_tabs, 1);

    auto *dock = new QDockWidget(tr("Target Settings"), this);
    dock->setObjectName(QStringLiteral("settingsDock"));
    dock->setWidget(panel);
    addDockWidget(Qt::LeftDockWidgetArea, dock);
    resizeDocks({dock}, {330}, Qt::Horizontal);
}

void MainWindow::createFilePage()
{
    auto *filter = new QLineEdit;
    filter->setObjectName(QStringLiteral("fileFilter"));
    filter->setPlaceholderText(tr("Find a file or function"));
    filter->setClearButtonEnabled(true);
    filter->addAction(icon("search"), QLineEdit::LeadingPosition);
    m_fileView = new QTreeView;
    m_fileView->setObjectName(QStringLiteral("files"));
    m_fileView->setModel(m_fileFilter);
    m_fileView->setUniformRowHeights(true);
    m_fileView->setAlternatingRowColors(true);
    connect(filter, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_fileFilter->setFilterFixedString(text);
        if (text.isEmpty()) {
            m_fileView->collapseAll();
            m_fileView->expand(m_fileFilter->mapFromSource(m_fileModel->mainFolder()));
        } else {
            m_fileView->expandAll();
        }
    });
    const auto open = [this](const QModelIndex &index) {
        if (const QString path = SourceFileModel::pathOf(index); !path.isEmpty()) {
            showSource();
            m_sourcePanel->openFile(path, SourceFileModel::lineOf(index));
        }
    };
    connect(m_fileView, &QTreeView::clicked, this, open);
    connect(m_fileView, &QTreeView::activated, this, open);
    m_filePage = new QWidget;
    auto *layout = new QVBoxLayout(m_filePage);
    layout->addWidget(filter);
    layout->addWidget(m_fileView);
}

void MainWindow::createCpuPage()
{
    m_cpuView = new QTreeView;
    m_cpuView->setObjectName(QStringLiteral("cpuRegisters"));
    m_cpuView->setModel(m_cpuModel);
    m_cpuView->setUniformRowHeights(true);
    m_cpuView->setAlternatingRowColors(true);
    m_cpuView->header()->resizeSection(CpuRegisterModel::NameColumn, 88);
    m_cpuView->header()->resizeSection(CpuRegisterModel::ValueColumn, 84);
    connect(m_cpuView, &QTreeView::expanded, this, &MainWindow::updateWantedRegisters);
    connect(m_cpuView, &QTreeView::collapsed, this, &MainWindow::updateWantedRegisters);
    m_cpuPage = new QWidget(this);
    m_cpuPage->hide();
    auto *layout = new QVBoxLayout(m_cpuPage);
    layout->addWidget(m_cpuView);
}

void MainWindow::showCpuPage(bool shown)
{
    if (shown) {
        m_tabs->setCurrentIndex(m_tabs->addTab(m_cpuPage, tr("CPU")));
    } else if (const int index = m_tabs->indexOf(m_cpuPage); index >= 0) {
        m_tabs->removeTab(index);
    }
    updateWantedRegisters();
}

void MainWindow::updateWantedRegisters()
{
    using Registers = PollingWorker::Registers;
    const Registers wanted = m_tabs->indexOf(m_cpuPage) < 0 ? Registers::None
        : m_cpuView->isExpanded(m_cpuModel->floatGroup())   ? Registers::All
                                                            : Registers::WithoutFloats;
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, wanted] {
        worker->setRegisters(wanted);
    });
}

void MainWindow::createConsoleDock()
{
    m_console = new ConsoleDock(this);
    addDockWidget(Qt::BottomDockWidgetArea, m_console);
    resizeDocks({m_console}, {130}, Qt::Vertical);
}

void MainWindow::createCentralArea()
{
    m_watchView = new WatchView;
    m_watchView->setObjectName(QStringLiteral("watch"));
    m_watchView->setWatchModel(m_watchModel);
    connect(m_watchView, &WatchView::visibleRowsChanged, this, &MainWindow::updateReads);
    connect(m_removeAction, &QAction::triggered, m_watchView, &WatchView::removeSelected);
    const auto updateSelection = [this] {
        const QModelIndexList rows = m_watchView->selectionModel()->selectedRows();
        m_removeAction->setEnabled(!rows.isEmpty());
        m_plotAction->setEnabled(std::any_of(rows.begin(), rows.end(), [this](const auto &row) {
            return m_watchModel->isPlottable(row);
        }));
    };
    connect(m_watchView->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            updateSelection);
    connect(m_watchModel, &QAbstractItemModel::modelReset, this, updateSelection);

    connect(m_plotAction, &QAction::triggered, this, &MainWindow::togglePlots);

    connect(m_watchModel, &WatchTreeModel::writeRequested, this,
            [this](const ValueWrite &write, const QString &change) {
                QMetaObject::invokeMethod(m_worker, [worker = m_worker, write, change] {
                    worker->write(write, change);
                });
            });
    connect(m_watchModel, &WatchTreeModel::inputRejected, this,
            [this](const QString &text, const QString &typeName) {
                log(LogLevel::Warning,
                    tr("\"%1\" is not a valid value for %2, nothing was written.")
                        .arg(text, typeName));
            });

    auto *group = new QGroupBox(tr("Live Watch"));
    auto *groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(m_watchView);

    connect(m_watchModel, &WatchTreeModel::expressionRejected, this,
            [this](const QString &reason) { log(LogLevel::Warning, reason); });
    connect(m_watchModel, &WatchTreeModel::readsChanged, this, &MainWindow::updateReads);

    // Visible only while something is plotted.
    m_plotPanel = new PlotPanel;
    m_plotPanel->setObjectName(QStringLiteral("plotPanel"));
    m_plotPanel->hide();
    connect(m_watchModel, &WatchTreeModel::plotsChanged, this, [this] {
        m_plotPanel->setSeries(m_watchModel->plottedSeries());
        m_plotPanel->setVisible(!m_watchModel->plottedSeries().empty());
        updateReads();
    });
    connect(m_plotPanel, &PlotPanel::exported, this, [this](const QString &path, bool success) {
        const QString name = QDir::toNativeSeparators(path);
        log(success ? LogLevel::Info : LogLevel::Error,
            success ? tr("Samples written to %1.").arg(name)
                    : tr("%1 cannot be written.").arg(name));
    });

    connect(m_plotPanel, &PlotPanel::ownWindowRequested, this, &MainWindow::setPlotWindow);

    m_splitter = new QSplitter(Qt::Vertical);
    m_splitter->setChildrenCollapsible(false);
    m_sourcePanel = new SourcePanel(*m_breakpointModel);
    m_sourcePanel->setObjectName(QStringLiteral("sourcePanel"));
    m_sourcePanel->hide();
    connect(m_sourcePanel, &SourcePanel::assemblyShown, this, &MainWindow::showCpuPage);
    connect(m_sourcePanel, &SourcePanel::ownWindowRequested, this, &MainWindow::setSourceWindow);
    connect(m_sourcePanel, &SourcePanel::breakpointClicked, this, &MainWindow::toggleBreakpoint);
    connect(m_sourcePanel, &SourcePanel::breakpointSwitchRequested, this,
            &MainWindow::switchBreakpoint);
    connect(m_sourcePanel, &SourcePanel::allBreakpointsRequested, this,
            &MainWindow::turnAllBreakpointsOn);
    connect(m_breakpointModel, &BreakpointModel::changed, this, &MainWindow::sendBreakpoints);
    connect(m_sourcePanel, &SourcePanel::fileShown, this, [this](const QString &path) {
        const QModelIndex index = m_fileFilter->mapFromSource(m_fileModel->indexOf(path));
        // Not in a closed folder, which would open it.
        if (index.isValid() && m_fileView->isExpanded(index.parent())) {
            m_fileView->setCurrentIndex(index);
        } else {
            m_fileView->clearSelection();
        }
    });
    m_sourceSplitter = new QSplitter(Qt::Horizontal);
    m_sourceSplitter->setChildrenCollapsible(false);
    m_sourceSplitter->addWidget(m_sourcePanel);
    m_sourceSplitter->addWidget(group);
    m_sourceSplitter->setSizes({550, 450});
    m_splitter->addWidget(m_sourceSplitter);
    m_splitter->addWidget(m_plotPanel);
    m_splitter->setSizes({500, 400});
    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    layout->addWidget(m_splitter);
    setCentralWidget(central);

    m_stateLabel = new QLabel;
    m_rateLabel = new QLabel;
    statusBar()->addWidget(m_stateLabel);
    m_cpuLabel = new QLabel;
    m_cpuLabel->setObjectName(QStringLiteral("cpuState"));
    connect(m_cpuLabel, &QLabel::linkActivated, this, [this] {
        showSource();
        m_sourcePanel->returnToHeldLine();
    });
    statusBar()->addWidget(m_cpuLabel);
    statusBar()->addPermanentWidget(m_rateLabel);
}

void MainWindow::startWorker()
{
    m_worker = new PollingWorker;
    m_worker->moveToThread(&m_workerThread);
    connect(&m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &PollingWorker::stateChanged, this, &MainWindow::showState);
    connect(m_worker, &PollingWorker::linkLost, this, &MainWindow::showLinkLoss);
    connect(m_worker, &PollingWorker::cpuStateChanged, this, &MainWindow::showCpuState);
    connect(m_worker, &PollingWorker::cpuHeldAt, this, &MainWindow::showPlace);
    connect(m_worker, &PollingWorker::registersRead, m_cpuModel, &CpuRegisterModel::setRegisters);
    connect(m_worker, &PollingWorker::breakpointCapacityFound, this, [this](int count) {
        m_breakpointCapacity = count;
        m_sourcePanel->setBreakpointCapacity(count);
        if (m_breakpointModel->rowCount() > 0) {
            log(LogLevel::Info, tr("Your breakpoints are off, so that nothing stops by surprise. "
                                   "Click one to turn it on."));
        }
    });
    connect(m_worker, &PollingWorker::breakpointsFailed, this, [this](ProbeStatus status) {
        m_sentBreakpoints.clear();
        m_breakpointModel->turnAllOff();
        if (!IProbe::isConnectionError(status)) {
            log(LogLevel::Error, tr("The target did not accept the breakpoints. All are off."));
        }
    });
    connect(m_worker, &PollingWorker::cpuFailed, this, &MainWindow::showCpuError);
    connect(m_worker, &PollingWorker::stepFailed, this, &MainWindow::showStepProblem);
    connect(m_worker, &PollingWorker::cpuWasReset, this, [this] {
        log(LogLevel::Warning, tr("The target was reset, by a watchdog, its reset button or its "
                                  "own program."));
    });
    connect(m_worker, &PollingWorker::cpuLeftHeld, this, [this] {
        log(LogLevel::Error, tr("The processor may still be halted or have breakpoints, it could not "
                                "be reached. Switch the board off and on, or connect again."));
    });
    connect(m_worker, &PollingWorker::readsRepeated, this, [this](int count) {
        log(LogLevel::Warning,
            (count == 1 ? tr("A read from the target was damaged and repeated.")
                        : tr("%1 reads from the target were damaged and repeated.").arg(count))
                + QLatin1Char(' ') + tr("Check the wires or choose a lower speed."));
    });
    connect(m_worker, &PollingWorker::samplesReady, this, &MainWindow::showSamples);
    connect(m_worker, &PollingWorker::probesFound, this, &MainWindow::showProbes);
    connect(m_worker, &PollingWorker::connectFailed, this, &MainWindow::showConnectError);
    connect(m_worker, &PollingWorker::targetFound, this, [this](quint32 idcode, quint32 cpuid) {
        log(LogLevel::Info, idcode ? tr("Target: %1, SWD IDCODE %2.")
                                         .arg(coreName(cpuid), hexAddress(idcode))
                                   : tr("Target: %1.").arg(coreName(cpuid)));
    });
    connect(m_worker, &PollingWorker::writeDone, this,
            [this](const QString &change) { log(LogLevel::Info, change); });
    connect(m_worker, &PollingWorker::writeFailed, this, &MainWindow::showWriteError);
    connect(m_worker, &PollingWorker::programChecked, this, &MainWindow::showProgramCheck);
    m_workerThread.setObjectName(QStringLiteral("polling"));
    m_workerThread.start();
    showProbes({});
    QMetaObject::invokeMethod(m_worker, &PollingWorker::findProbes);
}

void MainWindow::chooseElf()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Open ELF"), QFileInfo(m_loader.path()).absolutePath(),
        tr("Firmware with debug information (*.elf *.axf *.out);;All files (*)"));
    if (!path.isEmpty()) {
        openElf(path);
    }
}

void MainWindow::openElf(const QString &path)
{
    m_loader.open(path);
    m_reloadAction->setEnabled(true);
}

void MainWindow::showSymbols(const std::shared_ptr<const ElfSymbols> &symbols, bool reloaded)
{
    const QFileInfo file(m_loader.path());
    const auto count = static_cast<int>(symbols->variables().size());
    if (!reloaded) {
        saveProgram(); // the one before
        m_program.clear();
        m_watchModel->clear();
        m_sourcePanel->setProgram(file.absoluteFilePath());
        m_breakpointModel->removeAll();
    } else {
        m_sourcePanel->clearHeldLine(); // the target has the old program
        m_sourcePanel->reload();
    }
    m_symbols = symbols;
    m_sourcePanel->setSymbols(symbols);
    m_cpuModel->setSymbols(symbols);
    m_fileModel->setFiles(symbols->sourceFiles(), symbols->functions());
    const bool hadBreakpoints = m_breakpointModel->onCount() > 0;
    if (const int removed = m_breakpointModel->setSymbols(symbols); removed > 0) {
        log(LogLevel::Warning,
            tr("%1 breakpoints were removed, their lines have no code any more.").arg(removed));
    }
    if (hadBreakpoints) {
        log(LogLevel::Info, tr("The breakpoints were turned off, the target has the old program."));
    }
    m_fileView->expand(m_fileFilter->mapFromSource(m_fileModel->mainFolder()));
    const bool hasFiles = !symbols->sourceFiles().empty();
    if (hasFiles && m_tabs->indexOf(m_filePage) < 0) {
        m_tabs->addTab(m_filePage, tr("Files"));
    } else if (!hasFiles) {
        m_tabs->removeTab(m_tabs->indexOf(m_filePage));
    }
    m_symbolModel->setSymbols(symbols);
    m_watchModel->setSymbols(watchSymbols());
    m_chipEdit->setEnabled(true);
    if (!reloaded) {
        restoreProgram();
    }
    m_addAction->setEnabled(false);

    m_elfPath->setText(file.fileName());
    m_elfPath->setToolTip(QDir::toNativeSeparators(file.absoluteFilePath()));
    m_variableText = tr("%1 variables").arg(count);
    showProjectInfo();
    if (reloaded) {
        log(LogLevel::Info, tr("%1 was rebuilt, addresses updated.").arg(file.fileName()));
    } else {
        log(LogLevel::Info, tr("%1 loaded: %2 variables, %3 source files.")
                                .arg(file.fileName())
                                .arg(count)
                                .arg(symbols->sourceFiles().size()));
    }

    // The mock probe takes its memory from the file.
    if (m_state != PollingWorker::State::Disconnected) {
        if (isMockSelected()) {
            connectProbe();
        } else {
            QMetaObject::invokeMethod(m_worker,
                                      [worker = m_worker, program = expectedProgram()] {
                                          worker->setProgram(program);
                                      });
        }
    }
}

void MainWindow::showElfError(ElfError error, const QString &detail)
{
    const QString name = QFileInfo(m_loader.path()).fileName();
    QString text;
    switch (error) {
    case ElfError::None:
        return;
    case ElfError::CannotOpen:
        text = tr("%1 cannot be opened.").arg(name);
        break;
    case ElfError::NotElf:
        text = tr("%1 is not an ELF file.").arg(name);
        break;
    case ElfError::Unsupported:
        text = tr("%1 is not a linked 32-bit ARM program.").arg(name);
        break;
    case ElfError::NoDebugInfo:
        text = tr("%1 has no debug information. Build it with -g.").arg(name);
        break;
    case ElfError::Corrupt:
        text = tr("%1 is incomplete or damaged (%2).").arg(name, detail);
        break;
    }
    if (m_symbols) {
        text += QLatin1Char(' ') + tr("The variables loaded before are kept.");
    }
    log(LogLevel::Error, text);
}

void MainWindow::setPlotWindow(bool ownWindow)
{
    if (ownWindow) {
        if (m_plotPanel->isVisible()) {
            m_splitterState = m_splitter->saveState();
        }
        m_plotPanel->setParent(this, Qt::Window);
        m_plotPanel->setWindowTitle(tr("Plot - %1").arg(QApplication::applicationName()));
        if (!m_plotPanel->restoreGeometry(m_plotWindowGeometry)) {
            m_plotPanel->resize(1000, 600);
        }
    } else {
        m_plotWindowGeometry = m_plotPanel->saveGeometry();
        m_splitter->addWidget(m_plotPanel);
        m_splitter->restoreState(m_splitterState);
    }
    m_plotPanel->setVisible(!m_watchModel->plottedSeries().empty());
}

void MainWindow::setSourceWindow(bool ownWindow)
{
    if (ownWindow) {
        m_sourceSplitterState = m_sourceSplitter->saveState();
        m_sourcePanel->setParent(this, Qt::Window);
        m_sourcePanel->setWindowTitle(tr("Source - %1").arg(QApplication::applicationName()));
        if (!m_sourcePanel->restoreGeometry(m_sourceWindowGeometry)) {
            m_sourcePanel->resize(1200, 800);
        }
    } else {
        m_sourceWindowGeometry = m_sourcePanel->saveGeometry();
        m_sourceSplitter->insertWidget(0, m_sourcePanel);
        m_sourceSplitter->restoreState(m_sourceSplitterState);
    }
    m_sourcePanel->setVisible(m_sourceAction->isChecked());
}

void MainWindow::showSource()
{
    m_sourceAction->setChecked(true);
    if (m_sourcePanel->isWindow()) {
        m_sourcePanel->setWindowState(m_sourcePanel->windowState() & ~Qt::WindowMinimized);
        m_sourcePanel->raise();
    }
}

void MainWindow::useChips(const QString &folder)
{
    const QString shown = QDir::toNativeSeparators(QDir::cleanPath(folder));
    if (!m_chips.open(folder)) {
        log(LogLevel::Warning, tr("The list of chips is damaged: %1").arg(shown));
    }
    m_chipEdit->setToolTip(tr("For the names of registers. The chips are in %1").arg(shown));
    if (m_chips.chips().empty()) {
        return;
    }
    m_chipEdit->setPlaceholderText(tr("Optional, for register names"));
    auto *completer = new QCompleter(new ChipListModel(m_chips, m_chipEdit), m_chipEdit);
    completer->setCompletionRole(Qt::EditRole);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    completer->setMaxVisibleItems(12);
    m_chipEdit->setCompleter(completer);
    connect(completer, qOverload<const QString &>(&QCompleter::activated), this,
            &MainWindow::chooseChip);
}

void MainWindow::chooseChip(const QString &chip)
{
    const ChipDatabase::Chip *known = m_chips.find(chip);
    if (!chip.isEmpty() && !known && !m_savedProgram) {
        showUnknownChip(chip); // and keep the registers of the one before
        return;
    }
    const QString name = known ? known->name : chip;
    if (name == m_chip) {
        if (!m_registerLoader.isRunning()) {
            restoreRows();
        }
        return;
    }
    m_chip = name;
    {
        const QSignalBlocker blocker(m_chipEdit);
        m_chipEdit->setText(name);
    }
    // The result of an earlier choice, if it is still loading, is dropped.
    m_registerLoader.setFuture(QtConcurrent::run(
        [chips = m_chips, entry = known ? std::optional(*known) : std::nullopt]() -> Peripherals {
            return std::make_shared<const std::vector<Peripheral>>(
                entry ? chips.registersOf(*entry) : std::vector<Peripheral>());
        }));
}

void MainWindow::showUnknownChip(const QString &chip)
{
    m_chipText = m_chips.chips().empty() ? tr("There are no chip files")
                                         : tr("%1 is not in the list").arg(chip);
    showProjectInfo();
}

void MainWindow::showProjectInfo()
{
    const QString text = m_chipText.isEmpty()
        ? m_variableText
        : m_variableText + QStringLiteral(" \u00B7 ") + m_chipText;
    m_projectInfo->setText(text);
    m_projectInfo->setToolTip(m_symbols ? text + QLatin1Char('\n')
                                      + tr("The file is loaded again after every build.")
                                        : text);
}

void MainWindow::showRegisters()
{
    m_peripherals = m_registerLoader.result();
    m_registerModel->setPeripherals(m_peripherals);
    const bool hasRegisters = !m_peripherals->empty();
    if (hasRegisters && m_tabs->indexOf(m_registerPage) < 0) {
        m_tabs->insertTab(1, m_registerPage, tr("Registers"));
    } else if (!hasRegisters) {
        m_tabs->removeTab(m_tabs->indexOf(m_registerPage));
    }

    const QString name = m_chipEdit->text();
    m_chipText.clear();
    if (hasRegisters) {
        m_chipText = tr("%1 peripherals").arg(m_peripherals->size());
        log(LogLevel::Info, tr("Registers of %1 loaded, %2 peripherals.")
                                .arg(name)
                                .arg(m_peripherals->size()));
    } else if (!m_chip.isEmpty() && !m_chips.find(m_chip)) {
        showUnknownChip(m_chip); // saved by a version with other chips
    } else if (!m_chip.isEmpty()) {
        m_chipText = tr("No registers found");
        log(LogLevel::Warning, tr("%1 does not describe any registers.").arg(name));
    }
    showProjectInfo();

    if (m_symbols) {
        m_watchModel->setSymbols(watchSymbols());
    }
    restoreRows();
    if (m_state != PollingWorker::State::Disconnected && isMockSelected()) {
        connectProbe(); // its memory depends on the chip
    }
}

std::shared_ptr<const ElfSymbols> MainWindow::watchSymbols() const
{
    return m_peripherals && !m_peripherals->empty()
        ? std::make_shared<const ElfSymbols>(m_symbols->withRegisters(*m_peripherals))
        : m_symbols;
}

void MainWindow::addSelectedVariables()
{
    if (m_tabs->currentWidget() == m_registerPage) {
        for (const QModelIndex &index : m_registerView->selectionModel()->selectedRows()) {
            const QString path = m_registerModel->pathOf(m_registerFilter->mapToSource(index));
            if (!path.isEmpty()) {
                m_watchView->scrollTo(m_watchModel->addExpression(path));
            }
        }
        return;
    }
    for (const QModelIndex &index : m_symbolView->selectionModel()->selectedRows()) {
        const int row = m_symbolFilter->mapToSource(index).row();
        const QModelIndex added = m_watchModel->addVariable(m_symbolModel->variableAt(row));
        m_watchView->scrollTo(added);
    }
}

bool MainWindow::isMockSelected() const
{
    return m_probeBox->currentIndex() >= static_cast<int>(m_probes.size());
}

void MainWindow::showProbes(const std::vector<ProbeInfo> &probes)
{
    if (m_state != PollingWorker::State::Disconnected) {
        return; // the list belongs to the connected probe
    }
    // Keep the choice of the user; otherwise prefer real hardware.
    const bool hadProbe = !m_probes.empty();
    const QString previous = m_probeBox->currentText();
    m_probes = probes;
    {
        const QSignalBlocker blocker(m_probeBox);
        m_probeBox->clear();
        for (const ProbeInfo &probe : m_probes) {
            const QString name = probeName(probe);
            const QString serial = QString::fromStdString(probe.serial);
            m_probeBox->addItem(name);
            m_probeBox->setItemData(m_probeBox->count() - 1,
                                    serial.isEmpty() ? name
                                                     : tr("%1, serial number %2").arg(name, serial),
                                    Qt::ToolTipRole);
            if (!hadProbe) {
                log(LogLevel::Info, tr("Found probe: %1").arg(name));
            }
        }
        m_probeBox->addItem(tr("Mock probe (no hardware)"));
        m_probeBox->setCurrentIndex(
            std::max(m_probeBox->findText(hadProbe ? previous : m_lastProbe), 0));
    }
    updateControls();
}

void MainWindow::showConnectError(ProbeStatus status)
{
    m_holdingAllowed = false;
    QString text;
    switch (status) {
    case ProbeStatus::NoTarget:
        text = tr("No target answers. Check its power, the SWDIO, SWCLK and GND wires, or choose "
                  "a lower speed.");
        break;
    case ProbeStatus::TargetError:
        text = tr("A target answers, but its debug port does not start. Try a lower speed.");
        break;
    default:
        text = tr("The probe cannot be opened. It may be unplugged or used by another program.");
#ifdef Q_OS_LINUX
        text += QLatin1Char(' ')
            + tr("On Linux, access needs the udev rule from packaging/linux.");
#endif
        break;
    }
    log(LogLevel::Error, text);
}

void MainWindow::showWriteError(const QString &change, quint32 address, ProbeStatus status)
{
    const QString reason = IProbe::isConnectionError(status)
        ? tr("there is no connection to the target")
        : tr("the target rejected address %1").arg(hexAddress(address));
    log(LogLevel::Error, tr("Not written, %1 (%2).").arg(reason, change));
}

void MainWindow::showProgramCheck(PollingWorker::ProgramCheck result, quint32 address)
{
    const QString name = m_elfPath->text();
    switch (result) {
    case PollingWorker::ProgramCheck::Same:
        log(LogLevel::Info, tr("The program in the target is %1.").arg(name));
        break;
    case PollingWorker::ProgramCheck::Different:
        log(LogLevel::Warning, tr("The program in the target is not %1, values may be wrong. "
                                  "First difference at %2.")
                                   .arg(name, hexAddress(address)));
        break;
    case PollingWorker::ProgramCheck::Unreadable:
        log(LogLevel::Warning, tr("The program in the target could not be compared with %1: "
                                  "%2 cannot be read.")
                                   .arg(name, hexAddress(address)));
        break;
    }
}

std::vector<MemoryRegion> MainWindow::expectedProgram() const
{
    // The mock probe takes its memory from the file, so it always matches.
    return m_symbols && !isMockSelected() ? flashContent(m_symbols->memoryRegions())
                                          : std::vector<MemoryRegion>{};
}

ProbeFactory MainWindow::probeFactory() const
{
    if (!isMockSelected()) {
        const ProbeInfo probe = m_probes.at(m_probeBox->currentIndex());
        const quint32 clock = m_speedBox->currentData().toUInt();
        return [probe, clock]() -> std::unique_ptr<IProbe> {
            return std::make_unique<CmsisDapProbe>(createTransport(probe), clock);
        };
    }
    // The factory runs in the worker thread, so it holds what it needs.
    return [symbols = m_symbols, peripherals = m_peripherals]() -> std::unique_ptr<IProbe> {
        if (!symbols) {
            return std::make_unique<MockProbe>();
        }
        std::vector<MemoryRegion> regions = symbols->memoryRegions();
        for (const Peripheral &peripheral :
             peripherals ? *peripherals : std::vector<Peripheral>()) {
            const Register &last = peripheral.registers.back();
            regions.push_back({.range = {peripheral.registers.front().address,
                                         last.address + last.size
                                             - peripheral.registers.front().address}});
        }
        auto probe = std::make_unique<MockProbe>(regions, movingValues(*symbols));
        probe->setPlaces(codePlaces(*symbols));
        return probe;
    };
}

void MainWindow::connectAsChosen()
{
    const auto wanted = static_cast<CpuState>(m_onConnectBox->currentData().toInt());
    if (wanted == CpuState::Running) {
        connectProbe();
        return;
    }
    askToHold(wanted == CpuState::Paused ? tr("Connect and pause") : tr("Connect and stop"),
              [this, wanted] {
                  connectProbe(wanted);
                  m_holdingAllowed = true; // for this connection
              });
}

void MainWindow::connectProbe(CpuState wanted)
{
    m_lastProbe = m_probeBox->currentText();
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, interval = samplingInterval(),
                                         factory = probeFactory(), program = expectedProgram(),
                                         wanted] {
        worker->setInterval(interval);
        worker->stop(); // a comparison belongs to the new connection
        worker->setProgram(program);
        worker->start(factory, wanted);
    });
}

void MainWindow::showLinkLoss(ProbeStatus reason)
{
    QString text;
    switch (reason) {
    case ProbeStatus::ProbeLost:
        text = tr("the probe does not answer on USB");
        break;
    case ProbeStatus::TargetReset:
        text = tr("the target lost its power for a moment");
        break;
    default:
        text = tr("the target does not answer");
        break;
    }
    log(LogLevel::Error, tr("Connection lost, %1. Trying again.").arg(text));
    if (m_cpuState == CpuState::Paused || m_cpuState == CpuState::Stopped) {
        log(LogLevel::Warning, tr("The processor was halted and stays so until the connection is "
                                  "back or the board is reset."));
    }
}

void MainWindow::holdCpu(CpuState wanted)
{
    const bool isPause = wanted == CpuState::Paused;
    askToHold(isPause ? m_pauseAction->text() : m_stopAction->text(), [this, isPause] {
        QMetaObject::invokeMethod(m_worker, isPause ? &PollingWorker::pauseCpu
                                                    : &PollingWorker::stopCpu);
    });
}

void MainWindow::stepCpu(StepKind kind)
{
    if (m_sourcePanel->isAssemblyActive()) {
        kind = kind == StepKind::Over ? StepKind::OverInstruction
            : kind == StepKind::Into  ? StepKind::IntoInstruction
                                      : kind;
    }
    // Asked, too, because the program runs for a moment.
    askToHold(tr("Step"), [this, kind] {
        if (m_symbols) {
            QMetaObject::invokeMethod(m_worker, [worker = m_worker, kind, symbols = m_symbols] {
                worker->stepCpu(kind, symbols);
            });
        }
    });
}

void MainWindow::showStepProblem(CpuStepper::State reason)
{
    switch (reason) {
    case CpuStepper::State::NoBreakpoint:
        log(LogLevel::Warning, tr("This step needs a free breakpoint of the target. Turn one off."));
        break;
    case CpuStepper::State::NoCaller:
        log(LogLevel::Warning, tr("It is not known where this function was called."));
        break;
    default:
        log(LogLevel::Error, tr("The step could not be finished."));
        break;
    }
}

void MainWindow::askToHold(const QString &actionText, const std::function<void()> &action)
{
    if (m_holdingAllowed || !m_warnAction->isChecked()) {
        action();
        return;
    }
    // Where the user is, which can be the window of the source on another screen.
    QWidget *parent = this;
    if (m_sourcePanel->isWindow() && m_sourcePanel->isActiveWindow()) {
        parent = m_sourcePanel;
    }
    auto *question = new QMessageBox(QMessageBox::Warning, tr("The program will be held"),
                                     tr("The code in the target will stand still, also its control "
                                        "loops and protections."),
                                     QMessageBox::Cancel, parent);
    question->setObjectName(QStringLiteral("holdQuestion"));
    question->setAttribute(Qt::WA_DeleteOnClose);
    question->setInformativeText(
        tr("Pause, or a breakpoint: outputs keep their level, and a running PWM goes on.\n"
           "Stop: the chip is reset, and its pins are as after switching on.\n\n"
           "Is it safe for everything that is connected, such as a motor or a power stage? "
           "This is asked once per connection."));
    QPushButton *yes = question->addButton(actionText, QMessageBox::AcceptRole);
    question->setDefaultButton(QMessageBox::Cancel);
    auto *never = new QCheckBox(tr("Do not show this again"));
    never->setToolTip(tr("The menu Target turns it on again"));
    question->setCheckBox(never);
    connect(yes, &QPushButton::clicked, this, [this, action, never] {
        if (never->isChecked()) {
            m_warnAction->setChecked(false);
        }
        m_holdingAllowed = m_state == PollingWorker::State::Connected;
        action();
    });
    question->open();
}

void MainWindow::toggleBreakpoint(const QString &path, int line)
{
    const int row = m_breakpointModel->find(path, line);
    const bool isConnected = m_breakpointCapacity.has_value();
    if (row >= 0
        && (!isConnected
            || m_breakpointModel->breakpoints()[static_cast<std::size_t>(row)].isOn)) {
        m_breakpointModel->remove(row);
    } else if (isConnected) {
        switchBreakpoint(path, line, true);
    } else {
        m_breakpointModel->set(path, line, false);
        log(LogLevel::Info,
            tr("The breakpoint is off until you connect and click it, or turn it on in the list."));
    }
}

void MainWindow::switchBreakpoint(const QString &path, int line, bool on)
{
    if (!on) {
        m_breakpointModel->set(path, line, false);
        return;
    }
    if (!m_breakpointCapacity) {
        log(LogLevel::Info, tr("Breakpoints can be turned on after connecting."));
        return;
    }
    if (m_breakpointModel->onCount() >= *m_breakpointCapacity) {
        m_breakpointModel->set(path, line, false);
        log(LogLevel::Warning,
            *m_breakpointCapacity == 0
                ? tr("This target has no breakpoints.")
                : tr("All %1 breakpoints of the target are in use. Turn one off first.")
                      .arg(*m_breakpointCapacity));
        return;
    }
    askToHold(tr("Set breakpoint"),
              // The connection may be gone when the question is answered.
              [this, path, line] {
                  m_breakpointModel->set(path, line, m_breakpointCapacity.has_value());
              });
}

void MainWindow::turnAllBreakpointsOn()
{
    if (!m_breakpointCapacity) {
        log(LogLevel::Info, tr("Breakpoints can be turned on after connecting."));
        return;
    }
    askToHold(tr("Turn on"), [this, capacity = *m_breakpointCapacity] {
        if (!m_breakpointCapacity) {
            return; // the connection was lost during the question
        }
        const std::vector<BreakpointModel::Breakpoint> all = m_breakpointModel->breakpoints();
        for (const BreakpointModel::Breakpoint &breakpoint : all) {
            if (breakpoint.isOn) {
                continue;
            }
            if (m_breakpointModel->onCount() >= capacity) {
                log(LogLevel::Warning,
                    tr("The target has only %1 breakpoints, the others stay off.").arg(capacity));
                break;
            }
            m_breakpointModel->set(breakpoint.path, breakpoint.line, true);
        }
    });
}

void MainWindow::sendBreakpoints()
{
    if (m_state != PollingWorker::State::Connected) {
        return;
    }
    std::vector<quint32> addresses = m_breakpointModel->addresses();
    if (addresses != m_sentBreakpoints) {
        m_sentBreakpoints = addresses;
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, addresses] {
            worker->setBreakpoints(addresses);
        });
    }
}

void MainWindow::showCpuState(CpuState state)
{
    const CpuState before = std::exchange(m_cpuState, state);
    QString text;
    QColor color;
    switch (state) {
    case CpuState::Unknown:
        break;
    case CpuState::Running:
        text = tr("Running");
        color = theme::Good;
        if (before != CpuState::Unknown) {
            log(LogLevel::Info, tr("The program in the target is running."));
        }
        break;
    case CpuState::Paused:
        text = tr("Paused");
        color = theme::Warning;
        if (before == CpuState::Unknown) {
            log(LogLevel::Warning, tr("The processor is halted. Resume lets it go on."));
        } else {
            log(LogLevel::Info, tr("The program in the target is paused."));
        }
        break;
    case CpuState::Stopped:
        text = tr("Stopped at the beginning");
        color = theme::Error;
        log(LogLevel::Info, tr("The chip was reset and waits at the beginning of its program."));
        break;
    }
    m_cpuLabel->setText(QStringLiteral("<b style=\"color:%1\">%2</b>").arg(color.name(), text));
    m_cpuLabel->setToolTip({});
    if (state != CpuState::Paused) {
        m_sourcePanel->clearHeldLine();
    }
    if (state == CpuState::Unknown) {
        m_cpuModel->clear();
    } else if (state == CpuState::Running) {
        m_cpuModel->setCurrent(false);
    }
    m_startAction->setText(state == CpuState::Paused ? tr("Resume") : tr("Start"));
    m_startAction->setToolTip(state == CpuState::Paused
                                  ? tr("Go on where the program was paused")
                                  : tr("Run the program from its beginning"));
    updateControls();
}

void MainWindow::showPlace(quint32 address)
{
    if (m_cpuState == CpuState::Paused || m_cpuState == CpuState::Stopped) {
        m_sourcePanel->showHeldAddress(address);
    }
    // At the beginning there is only the startup code.
    if (m_cpuState != CpuState::Paused) {
        return;
    }
    // Line 0: the code has no debug information, as many libraries.
    const SourceLocation location
        = m_symbols ? m_symbols->locationOf(address).value_or(SourceLocation{}) : SourceLocation{};
    const int line = static_cast<int>(location.line);
    const QString path = line > 0
        ? QString::fromStdString(m_symbols->sourceFiles().at(location.file))
        : QString();
    const QString place = line > 0 ? QStringLiteral("%1:%2")
                                         .arg(path.mid(path.lastIndexOf(QLatin1Char('/')) + 1))
                                         .arg(line)
                                   : tr("%1, no source").arg(hexAddress(address));
    const bool isBreakpoint
        = std::find(m_sentBreakpoints.begin(), m_sentBreakpoints.end(), address)
        != m_sentBreakpoints.end();
    const QString text
        = (isBreakpoint ? tr("Breakpoint at %1") : tr("Paused at %1")).arg(place.toHtmlEscaped());
    // A click shows the line.
    m_cpuLabel->setText(
        QStringLiteral("<b style=\"color:%1\">%2</b>")
            .arg(theme::Warning.name(),
                 line > 0 ? QStringLiteral("<a href=\"source\" style=\"color:%1\">%2</a>")
                                .arg(theme::Warning.name(), text)
                          : text));
    m_cpuLabel->setToolTip(line > 0 ? tr("Show this line in the source code") : QString());
    if (line > 0) {
        // Only the user opens the panel: a layout that changes by itself disturbs.
        m_sourcePanel->showHeldLine(path, line);
        m_sourcePanel->showHeldAddress(address);
    }
}

void MainWindow::showCpuError(CpuState wanted, ProbeStatus status)
{
    const QString reason = IProbe::isConnectionError(status) ? tr("The connection was lost.")
        : status == ProbeStatus::Ok                          ? tr("The target did not react.")
                                    : tr("The target rejected the access.");
    QString text;
    switch (wanted) {
    case CpuState::Running:
        text = tr("The program could not be started.");
        break;
    case CpuState::Paused:
        text = tr("The program could not be paused.");
        break;
    default:
        text = tr("The chip could not be reset and held at the beginning of its program.");
        break;
    }
    log(LogLevel::Error, text + QLatin1Char(' ') + reason);
}

void MainWindow::showState(PollingWorker::State state)
{
    const bool changed = state != m_state;
    m_state = state;
    if (state != PollingWorker::State::Connected) {
        // They are removed from the target, too.
        const bool hadBreakpoints = m_breakpointModel->onCount() > 0;
        m_sentBreakpoints.clear();
        m_breakpointModel->turnAllOff();
        m_breakpointCapacity.reset();
        m_sourcePanel->setBreakpointCapacity(std::nullopt);
        if (hadBreakpoints && state == PollingWorker::State::Reconnecting) {
            log(LogLevel::Warning, tr("Breakpoints can still be set in the target until the "
                                      "connection is back. Then they are off."));
        }
    }
    if (state == PollingWorker::State::Disconnected) {
        m_holdingAllowed = false; // the next target may be another one
    }

    QString text;
    QColor color;
    switch (state) {
    case PollingWorker::State::Disconnected:
        text = tr("Not connected");
        color = theme::DimText;
        break;
    case PollingWorker::State::Connected:
        text = tr("Connected to %1").arg(m_probeBox->currentText());
        if (m_pauseReadingAction->isChecked()) {
            text += tr(", reading paused");
        }
        color = m_pauseReadingAction->isChecked() ? theme::Warning : theme::Good;
        break;
    case PollingWorker::State::Reconnecting:
        text = tr("Connection lost, trying again");
        color = theme::Error;
        break;
    }
    m_stateLabel->setText(QStringLiteral("<span style=\"color:%1\">\u25CF</span>&nbsp;&nbsp;%2")
                              .arg(color.name(), text));
    // The loss of a connection is logged by showLinkLoss().
    if (changed && state != PollingWorker::State::Reconnecting) {
        log(LogLevel::Info, text + QLatin1Char('.'));
    }

    const bool live = state == PollingWorker::State::Connected && !m_pauseReadingAction->isChecked();
    if (!live) {
        m_plotPanel->breakLines();
    }
    m_watchModel->setLive(live);
    updateControls();
}

void MainWindow::updateControls()
{
    const bool disconnected = m_state == PollingWorker::State::Disconnected;
    m_connectAction->setEnabled(disconnected);
    m_disconnectAction->setEnabled(!disconnected);
    const bool connected = m_state == PollingWorker::State::Connected;
    const bool running = m_cpuState == CpuState::Running;
    const bool paused = m_cpuState == CpuState::Paused;
    const bool stopped = m_cpuState == CpuState::Stopped;
    m_startAction->setEnabled(connected && (paused || stopped));
    m_pauseAction->setEnabled(connected && running);
    m_stopAction->setEnabled(connected && (running || paused));
    for (QAction *action : std::as_const(m_stepActions)) {
        action->setEnabled(connected && (paused || stopped));
    }
    m_probeBox->setEnabled(disconnected);
    m_findButton->setEnabled(disconnected);
    m_onConnectBox->setEnabled(disconnected);
    m_speedBox->setEnabled(disconnected && !isMockSelected());
}

void MainWindow::togglePlots()
{
    QModelIndexList rows;
    bool allPlotted = true;
    for (const QModelIndex &row : m_watchView->selectionModel()->selectedRows()) {
        if (m_watchModel->isPlottable(row)) {
            rows.append(row);
            allPlotted = allPlotted
                && row.siblingAtColumn(WatchTreeModel::PlotColumn).data(Qt::CheckStateRole)
                    == Qt::Checked;
        }
    }
    for (const QModelIndex &row : rows) {
        m_watchModel->setPlotted(row, !allPlotted);
    }
}

void MainWindow::showSamples(const std::vector<Sample> &samples)
{
    m_sampleCount += static_cast<int>(samples.size());
    // The graph gets every sample, the table only the latest values.
    const auto latest = std::find_if(samples.rbegin(), samples.rend(),
                                     [](const Sample &sample) { return sample.isComplete; });
    if (latest != samples.rend()) {
        m_watchModel->applySnapshot(latest->blocks);
    }
    for (const Sample &sample : samples) {
        m_plotPanel->addSamples(sample.time, m_watchModel->plotSamples(sample.blocks));
    }
}

int MainWindow::samplingInterval() const
{
    const int rate = m_rateBox->currentData().toInt();
    return rate > 0 ? 1000 / rate : 0;
}

void MainWindow::updateReads()
{
    std::vector<MemoryRange> ranges = m_watchModel->setVisibleRows(m_watchView->visibleRows());
    m_valueCount = m_watchModel->visibleValueCount();
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, ranges = std::move(ranges),
                                         plotted = m_watchModel->plottedRanges()] {
        worker->setRanges(ranges, plotted);
    });
}

void MainWindow::updateRate()
{
    m_rateLabel->setText(m_sampleCount > 0
                             ? tr("%1 values, %2 Hz").arg(m_valueCount).arg(m_sampleCount)
                             : QString());
    m_sampleCount = 0;
}

void MainWindow::log(LogLevel level, const QString &text)
{
    m_console->log(level, text);
}
