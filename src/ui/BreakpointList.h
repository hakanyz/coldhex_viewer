#ifndef COLDHEX_UI_BREAKPOINTLIST_H
#define COLDHEX_UI_BREAKPOINTLIST_H

#include <QFrame>

class BreakpointModel;
class QLabel;
class QPushButton;
class QTreeView;

// Opens below a button and shows the breakpoints of all files.
class BreakpointList : public QFrame
{
    Q_OBJECT

public:
    explicit BreakpointList(BreakpointModel &model, QWidget *parent = nullptr);

    void showBelow(const QWidget &button);

signals:
    void switchRequested(const QString &path, int line, bool on);
    void allOnRequested();
    void opened(const QString &path, int line);

private:
    void update();

    BreakpointModel &m_model;
    QTreeView *m_view = nullptr;
    QLabel *m_empty = nullptr;
    QPushButton *m_allOn = nullptr;
    QPushButton *m_allOff = nullptr;
    QPushButton *m_removeAll = nullptr;
};

#endif // COLDHEX_UI_BREAKPOINTLIST_H
