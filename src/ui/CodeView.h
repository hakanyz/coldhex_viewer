#ifndef COLDHEX_UI_CODEVIEW_H
#define COLDHEX_UI_CODEVIEW_H

#include <QPlainTextEdit>

// C and C++ code to read, with the numbers of its lines.
class CodeView : public QPlainTextEdit
{
    Q_OBJECT

public:
    explicit CodeView(QWidget *parent = nullptr);

    void setCode(const QString &code);

    // The line where the program stands, 0 for none. Lines start with 1.
    void setHeldLine(int line);
    int heldLine() const { return m_heldLine; }
    // Shows the line in the middle; `select` marks it for the eye.
    void showLine(int line, bool select = false);

    // Marks the text everywhere, and moves to the first place from the cursor on.
    // Capital letters do not matter. Empty for none.
    void search(const QString &text);
    // To the next place, or the one before.
    void searchNext(bool backward = false);
    int matchCount() const { return static_cast<int>(m_matches.size()); }
    int currentMatch() const { return m_currentMatch; } // from 0, -1 for none

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    int marginWidth() const;
    void updateMargin();
    void paintMargin(QPaintEvent *event);
    void updateMarks();
    void showMatch(int match);

    QWidget *m_margin = nullptr;
    int m_heldLine = 0;
    QString m_searchText;
    QList<int> m_matches; // positions in the text
    int m_currentMatch = -1;
};

#endif // COLDHEX_UI_CODEVIEW_H
