#ifndef COLDHEX_UI_PLOTPANEL_H
#define COLDHEX_UI_PLOTPANEL_H

#include "ui/PlotData.h"

#include <QGroupBox>
#include <QJsonObject>
#include <QTimer>

class MeasureModel;
class PlotView;
class QComboBox;
class QMenu;
class QTableView;
class QToolButton;

// The graph with its controls.
class PlotPanel : public QGroupBox
{
    Q_OBJECT

public:
    explicit PlotPanel(QWidget *parent = nullptr);

    void setSeries(std::vector<PlotSeries> series);
    void addSamples(double time, const std::vector<PlotSample> &samples);
    // Call when sampling stops, so that the pause is visible as a gap.
    void breakLines();

    // How the graphs are arranged, without samples. `ids` tells the current id
    // for each saved one.
    QJsonObject saveState() const;
    void restoreState(const QJsonObject &state, const std::map<int, int> &ids);
    void setOwnWindow(bool ownWindow);

signals:
    // The user wants the plot in a window of its own, or back in its place.
    void ownWindowRequested(bool ownWindow);
    void exported(const QString &path, bool success);

protected:
    // Closing the window puts the plot back in its place.
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void exportCsv();
    void setMeasuring(bool measuring);
    void updateMeasurement();
    void updateTableHeight();
    void showOperationMenu();
    // Which results are shown.
    void fillColumnMenu();

    PlotData m_data;
    PlotView *m_view = nullptr;
    QComboBox *m_spanBox = nullptr;
    QComboBox *m_layoutBox = nullptr;
    QToolButton *m_liveButton = nullptr;
    QToolButton *m_measureButton = nullptr;
    QToolButton *m_windowButton = nullptr;
    QToolButton *m_allGraphsButton = nullptr;
    QToolButton *m_levelsButton = nullptr;
    QMenu *m_columnMenu = nullptr;
    QTableView *m_measureTable = nullptr;
    MeasureModel *m_measureModel = nullptr;
    QTimer m_measureTimer;
};

#endif // COLDHEX_UI_PLOTPANEL_H
