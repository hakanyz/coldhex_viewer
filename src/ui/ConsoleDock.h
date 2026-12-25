#ifndef COLDHEX_UI_CONSOLEDOCK_H
#define COLDHEX_UI_CONSOLEDOCK_H

#include <QDockWidget>

class ConsoleHeader;
class QPlainTextEdit;

// All messages of the application. It cannot be closed: a click on the header
// folds it to one line. Warnings and errors that arrive while it is folded are
// shown there until the console is opened, so an empty line means all was seen.
class ConsoleDock : public QDockWidget
{
    Q_OBJECT

public:
    enum class Level { Info, Warning, Error };

    explicit ConsoleDock(QWidget *parent = nullptr);

    void log(Level level, const QString &text);

    bool isFolded() const { return m_folded; }
    void setFolded(bool folded);
    // The height while it is open.
    int openHeight() const { return m_folded ? m_openHeight : height(); }
    void setOpenHeight(int height) { m_openHeight = height; }
    // For a menu; checked while the console is open.
    QAction *openAction() const { return m_openAction; }

private:
    ConsoleHeader *m_header = nullptr;
    QPlainTextEdit *m_text = nullptr;
    QAction *m_openAction = nullptr;
    bool m_folded = false;
    int m_unreadCount = 0; // warnings and errors since it was folded
    int m_openHeight = 0; // to return to after folding
};

#endif // COLDHEX_UI_CONSOLEDOCK_H
