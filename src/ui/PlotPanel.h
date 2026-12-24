#ifndef COLDHEX_UI_PLOTPANEL_H
#define COLDHEX_UI_PLOTPANEL_H

#include "ui/PlotData.h"

#include <QGroupBox>

class PlotView;
class QComboBox;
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

signals:
    void exported(const QString &path, bool success);

private:
    void exportCsv();

    PlotData m_data;
    PlotView *m_view = nullptr;
    QComboBox *m_spanBox = nullptr;
    QToolButton *m_liveButton = nullptr;
};

#endif // COLDHEX_UI_PLOTPANEL_H
