#include "ui/CodeView.h"

#include "ui/Theme.h"

#include <QPaintEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSyntaxHighlighter>
#include <QTextBlock>

#include <algorithm>

namespace {

constexpr QColor HeldLine(0x4A, 0x3F, 0x1C);
constexpr QColor Match(0x4D, 0x5A, 0x2E);
constexpr QColor CurrentMatch(0xFF, 0xD8, 0x66);
constexpr QColor MarginText(0x8B, 0x8E, 0x94);
constexpr QColor Keyword(0x7F, 0xB2, 0xE5);
constexpr QColor Number(0xE0, 0xB0, 0x70);
constexpr QColor String(0xD0, 0x95, 0x80);
constexpr QColor Comment(0x7F, 0x9F, 0x7F);
constexpr QColor Preprocessor(0xB5, 0x8F, 0xC9);

constexpr int LeftSpace = 22; // for breakpoints
constexpr QColor PossibleBreakpoint(0x6B, 0x6E, 0x73);
constexpr int ArrowWidth = 20; // with the space before the code
constexpr int TabWidth = 4; // characters
constexpr int MaxMatches = 5000; // more cannot be drawn fast

class Highlighter : public QSyntaxHighlighter
{
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;

protected:
    void highlightBlock(const QString &text) override
    {
        static const QRegularExpression token(QStringLiteral(
            R"re((?<comment>//.*|/\*))re"
            R"re(|(?<string>"(?:\\.|[^"\\])*"?|'(?:\\.|[^'\\])*'?))re"
            R"re(|(?<directive>^\s*#\s*\w+))re"
            R"re(|(?<number>\b(?:0[xX][\da-fA-F]+|\d[\d.]*(?:[eE][+-]?\d+)?)[uUlLfF]*\b))re"
            R"re(|(?<keyword>\b(?:alignas|auto|bool|break|case|catch|char|class|const|constexpr)re"
            R"re(|continue|default|delete|do|double|else|enum|explicit|extern|false|float|for)re"
            R"re(|goto|if|inline|int|long|namespace|new|nullptr|operator|override|private)re"
            R"re(|protected|public|register|restrict|return|short|signed|sizeof|static|struct)re"
            R"re(|switch|template|this|true|typedef|typename|union|unsigned|using|virtual|void)re"
            R"re(|volatile|while|u?int(?:8|16|32|64)_t|size_t)\b))re"));

        qsizetype position = 0;
        setCurrentBlockState(0);
        if (previousBlockState() == InComment) {
            position = endComment(text, 0);
        }
        while (position < text.size()) {
            const QRegularExpressionMatch match = token.match(text, position);
            if (!match.hasMatch()) {
                return;
            }
            const qsizetype start = match.capturedStart();
            const auto paint = [&](const QColor &color) {
                setFormat(static_cast<int>(start), static_cast<int>(match.capturedLength()),
                          color);
            };
            position = match.capturedEnd();
            if (match.captured() == QLatin1String("/*")) {
                position = endComment(text, start);
            } else if (match.hasCaptured(u"comment")) {
                paint(Comment);
            } else if (match.hasCaptured(u"string")) {
                paint(String);
            } else if (match.hasCaptured(u"directive")) {
                paint(Preprocessor);
            } else if (match.hasCaptured(u"number")) {
                paint(Number);
            } else {
                paint(Keyword);
            }
        }
    }

private:
    static constexpr int InComment = 1;

    qsizetype endComment(const QString &text, qsizetype start)
    {
        const bool begins = QStringView(text).mid(start).startsWith(QLatin1String("/*"));
        const qsizetype end = text.indexOf(QLatin1String("*/"), begins ? start + 2 : start);
        const qsizetype next = end < 0 ? text.size() : end + 2;
        if (end < 0) {
            setCurrentBlockState(InComment);
        }
        setFormat(static_cast<int>(start), static_cast<int>(next - start), Comment);
        return next;
    }
};

} // namespace

CodeView::CodeView(QWidget *parent)
    : QPlainTextEdit(parent)
    , m_margin(new QWidget(this))
{
    setObjectName(QStringLiteral("code"));
    setReadOnly(true);
    setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    setLineWrapMode(NoWrap);
    setFrameShape(NoFrame);
    setFont(theme::fixedFont());
    setTabStopDistance(TabWidth * QFontMetricsF(font()).horizontalAdvance(QLatin1Char(' ')));
    document()->setDocumentMargin(0); // no gap in the line of the program
    new Highlighter(document());

    m_margin->installEventFilter(this);
    m_margin->setObjectName(QStringLiteral("codeMargin"));
    m_margin->setMouseTracking(true);
    connect(this, &QPlainTextEdit::blockCountChanged, this, &CodeView::updateMargin);
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &rect, int dy) {
        if (dy != 0) {
            m_margin->scroll(0, dy);
        } else {
            m_margin->update(0, rect.y(), m_margin->width(), rect.height());
        }
    });
    updateMargin();
}

void CodeView::setCode(const QString &code)
{
    setPlainText(code);
    search(m_searchText);
}

void CodeView::setHeldLine(int line)
{
    m_heldLine = line;
    updateMarks();
    m_margin->update();
}

void CodeView::updateMarks()
{
    QList<QTextEdit::ExtraSelection> selections;
    const QTextBlock block = document()->findBlockByNumber(m_heldLine - 1);
    if (m_heldLine > 0 && block.isValid()) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(block);
        selection.format.setBackground(HeldLine);
        selection.format.setProperty(QTextFormat::FullWidthSelection, true);
        selections.append(selection);
    }
    for (int i = 0; i < m_matches.size(); ++i) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(document());
        selection.cursor.setPosition(m_matches[i]);
        selection.cursor.setPosition(m_matches[i] + static_cast<int>(m_searchText.size()),
                                     QTextCursor::KeepAnchor);
        selection.format.setBackground(i == m_currentMatch ? CurrentMatch : Match);
        if (i == m_currentMatch) {
            selection.format.setForeground(Qt::black);
        }
        selections.append(selection);
    }
    setExtraSelections(selections);
}

void CodeView::showLine(int line, bool select)
{
    const QTextBlock block = document()->findBlockByNumber(line - 1);
    if (block.isValid()) {
        QTextCursor cursor(block);
        if (select) {
            // Backwards, so that the beginning of the line stays visible.
            cursor.movePosition(QTextCursor::EndOfBlock);
            cursor.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
        }
        setTextCursor(cursor);
        centerCursor();
        horizontalScrollBar()->setValue(0);
    }
}

void CodeView::search(const QString &text)
{
    m_searchText = text;
    m_matches.clear();
    m_currentMatch = -1;
    if (!text.isEmpty()) {
        // Line ends are the same length here as in the document.
        const QString code = toPlainText();
        for (qsizetype position = code.indexOf(text, 0, Qt::CaseInsensitive);
             position >= 0 && m_matches.size() < MaxMatches;
             position = code.indexOf(text, position + text.size(), Qt::CaseInsensitive)) {
            m_matches.append(static_cast<int>(position));
        }
    }
    if (m_matches.isEmpty()) {
        updateMarks();
        return;
    }
    // While typing, stay at the place that still fits.
    const auto next = std::lower_bound(m_matches.begin(), m_matches.end(),
                                       textCursor().selectionStart());
    showMatch(next == m_matches.end() ? 0 : static_cast<int>(next - m_matches.begin()));
}

void CodeView::searchNext(bool backward)
{
    if (!m_matches.isEmpty()) {
        const int count = matchCount();
        showMatch((m_currentMatch + (backward ? count - 1 : 1)) % count);
    }
}

void CodeView::showMatch(int match)
{
    m_currentMatch = match;
    QTextCursor cursor(document());
    cursor.setPosition(m_matches[match]);
    setTextCursor(cursor);
    centerCursor();
    updateMarks();
}

void CodeView::setBreakpoints(const QSet<int> &possible, const QMap<int, bool> &set)
{
    m_possibleLines = possible;
    m_breakpoints = set;
    m_margin->update();
}

int CodeView::lineAt(int y) const
{
    const QTextBlock block = cursorForPosition(QPoint(0, y)).block();
    const QRectF row = blockBoundingGeometry(block).translated(contentOffset());
    return y <= row.bottom() ? block.blockNumber() + 1 : 0;
}

int CodeView::marginWidth() const
{
    const int digits = std::max(3, static_cast<int>(QString::number(blockCount()).size()));
    return LeftSpace + digits * fontMetrics().horizontalAdvance(QLatin1Char('9')) + ArrowWidth;
}

void CodeView::updateMargin()
{
    setViewportMargins(marginWidth(), 0, 0, 0);
    const QRect area = contentsRect();
    m_margin->setGeometry(area.left(), area.top(), marginWidth(), area.height());
}

void CodeView::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    updateMargin();
}

bool CodeView::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_margin && event->type() == QEvent::Paint) {
        paintMargin(static_cast<QPaintEvent *>(event));
        return true;
    }
    if (object == m_margin
        && (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress)) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        const int line = lineAt(mouse->position().toPoint().y());
        const bool isPossible = m_possibleLines.contains(line) || m_breakpoints.contains(line);
        if (event->type() == QEvent::MouseMove) {
            m_margin->setCursor(isPossible ? Qt::PointingHandCursor : Qt::ArrowCursor);
            m_margin->setToolTip(isPossible ? tr("Click to set or remove a breakpoint")
                                            : tr("There is no code in this line"));
        } else if (isPossible && mouse->button() == Qt::LeftButton) {
            emit breakpointClicked(line);
        }
        return true;
    }
    return QPlainTextEdit::eventFilter(object, event);
}

void CodeView::paintMargin(QPaintEvent *event)
{
    QPainter painter(m_margin);
    painter.setFont(font());
    painter.setRenderHint(QPainter::Antialiasing);
    const int height = fontMetrics().height();
    for (QTextBlock block = firstVisibleBlock(); block.isValid(); block = block.next()) {
        const double top = blockBoundingGeometry(block).translated(contentOffset()).top();
        if (top > event->rect().bottom()) {
            break;
        }
        const int line = block.blockNumber() + 1;
        const QRectF row(0, top, m_margin->width(), height);
        if (line == m_heldLine) {
            painter.fillRect(row, HeldLine);
        }
        const QPointF center(LeftSpace / 2.0, row.center().y());
        if (const auto breakpoint = m_breakpoints.find(line); breakpoint != m_breakpoints.end()) {
            painter.setPen(QPen(theme::Error, 1.5));
            painter.setBrush(*breakpoint ? QBrush(theme::Error) : QBrush());
            painter.drawEllipse(center, 4.5, 4.5);
        } else if (m_possibleLines.contains(line)) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(PossibleBreakpoint);
            painter.drawEllipse(center, 1.7, 1.7);
        }
        painter.setPen(MarginText);
        painter.drawText(row.adjusted(0, 0, -ArrowWidth, 0), Qt::AlignRight | Qt::AlignVCenter,
                         QString::number(line));
        if (line == m_heldLine) {
            const double x = row.right() - ArrowWidth + 4;
            const double y = row.center().y();
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme::Warning);
            painter.drawPolygon(QPolygonF({{x, y - 5}, {x + 7, y}, {x, y + 5}}));
        }
    }
}
