#include "ui/PlotPanel.h"

#include "ui/PlotView.h"

#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QSaveFile>
#include <QScrollArea>
#include <QToolButton>

namespace {

// The time axis stays at the bottom of the visible part, so scrolling and
// resizing change more than the newly visible strip.
class PlotScrollArea : public QScrollArea
{
protected:
    void scrollContentsBy(int dx, int dy) override
    {
        QScrollArea::scrollContentsBy(dx, dy);
        updatePlot();
    }
    void resizeEvent(QResizeEvent *event) override
    {
        QScrollArea::resizeEvent(event);
        updatePlot();
    }

private:
    void updatePlot()
    {
        if (widget()) {
            widget()->update();
        }
    }
};

} // namespace

PlotPanel::PlotPanel(QWidget *parent)
    : QGroupBox(tr("Plot"), parent)
    , m_view(new PlotView(m_data))
    , m_spanBox(new QComboBox)
    , m_liveButton(new QToolButton)
    , m_windowButton(new QToolButton)
{
    m_view->setObjectName(QStringLiteral("plot"));
    for (const int seconds : {1, 5, 10, 30, 60, 300}) {
        m_spanBox->addItem(tr("%1 s").arg(seconds), seconds);
    }
    m_spanBox->setCurrentIndex(m_spanBox->findData(static_cast<int>(m_view->span())));
    m_spanBox->setPlaceholderText(tr("Zoomed"));
    connect(m_spanBox, &QComboBox::activated, this,
            [this] { m_view->setSpan(m_spanBox->currentData().toDouble()); });
    connect(m_view, &PlotView::zoomed, this, [this] { m_spanBox->setCurrentIndex(-1); });

    auto *layoutBox = new QComboBox;
    layoutBox->addItems({tr("Separate graphs"), tr("All in one graph")});
    connect(layoutBox, &QComboBox::currentIndexChanged, m_view,
            [this](int index) { m_view->setSeparate(index == 0); });

    m_liveButton->setText(tr("Live"));
    m_liveButton->setToolTip(tr("Follow the latest samples"));
    m_liveButton->setCheckable(true);
    m_liveButton->setChecked(true);
    connect(m_liveButton, &QToolButton::toggled, m_view, &PlotView::setFollowing);
    connect(m_view, &PlotView::followingChanged, m_liveButton, &QToolButton::setChecked);

    auto *clearButton = new QToolButton;
    clearButton->setText(tr("Clear"));
    connect(clearButton, &QToolButton::clicked, this, [this] {
        m_data.clear();
        m_view->setFollowing(true);
        m_view->refresh();
    });
    auto *exportButton = new QToolButton;
    exportButton->setText(tr("Export CSV"));
    connect(exportButton, &QToolButton::clicked, this, &PlotPanel::exportCsv);

    m_windowButton->setObjectName(QStringLiteral("plotWindow"));
    m_windowButton->setText(tr("Own window"));
    m_windowButton->setCheckable(true);
    connect(m_windowButton, &QToolButton::toggled, this, &PlotPanel::ownWindowRequested);

    auto *controls = new QHBoxLayout;
    controls->addWidget(new QLabel(tr("Time span")));
    controls->addWidget(m_spanBox);
    controls->addWidget(layoutBox);
    controls->addWidget(m_liveButton);
    auto *help = new QLabel(tr("Wheel: zoom, drag: move, double click: live. "
                               "With Ctrl: values"));
    help->setToolTip(tr("Value axis: drag to stretch, double click for the automatic range.\n"
                        "Right click on a graph to enter a fixed range, or to show "
                        "variables together.\n"
                        "Point at a name to find its line. Click the sample in the "
                        "Plot column to change the line."));
    help->setObjectName(QStringLiteral("dim"));
    controls->addWidget(help);
    controls->addStretch();
    controls->addWidget(m_windowButton);
    controls->addWidget(clearButton);
    controls->addWidget(exportButton);

    // Many separate graphs do not fit; then the area scrolls.
    auto *scroll = new PlotScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setWidget(m_view);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(controls);
    layout->addWidget(scroll, 1);
}

void PlotPanel::setSeries(std::vector<PlotSeries> series)
{
    m_data.setSeries(std::move(series));
    m_view->refresh();
}

void PlotPanel::addSamples(double time, const std::vector<PlotSample> &samples)
{
    if (!samples.empty()) {
        m_data.append(time, samples);
        m_view->refresh();
    }
}

void PlotPanel::breakLines()
{
    m_data.breakLines();
}

void PlotPanel::closeEvent(QCloseEvent *event)
{
    // Later, because this window is still being closed. Ignoring the event
    // instead would also stop the application from quitting.
    QMetaObject::invokeMethod(
        this, [this] { m_windowButton->setChecked(false); }, Qt::QueuedConnection);
    event->accept();
}

void PlotPanel::exportCsv()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Export CSV"), QString(),
                                                      tr("CSV files (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    QSaveFile file(path);
    const QByteArray text = m_data.toCsv().toUtf8();
    const bool success = file.open(QIODevice::WriteOnly) && file.write(text) == text.size()
        && file.commit();
    emit exported(path, success);
}
