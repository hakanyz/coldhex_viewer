#include "ui/ConsoleDock.h"

#include "ui/Theme.h"

#include <QAbstractButton>
#include <QAction>
#include <QMainWindow>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTime>
#include <QVBoxLayout>

namespace {

constexpr int MaxLines = 2000;
constexpr int HeaderHeight = 30;
constexpr int ArrowLeft = 10;
constexpr int TitleLeft = 28;
constexpr int Spacing = 16;

} // namespace

// Title bar of the dock; all of it can be clicked.
class ConsoleHeader : public QAbstractButton
{
public:
    explicit ConsoleHeader(const QString &title)
        : m_title(title)
    {
        setObjectName(QStringLiteral("consoleHeader"));
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(HeaderHeight);
        setFolded(false);
        clearUnread();
    }

    void setFolded(bool folded)
    {
        m_folded = folded;
        setToolTip(folded ? ConsoleDock::tr("Open the console")
                          : ConsoleDock::tr("Fold the console"));
        update();
    }

    // Shows the latest of `count` messages.
    void setUnread(int count, const QString &message, const QColor &color)
    {
        m_unread = count > 1 ? QStringLiteral("(%1)  %2").arg(count).arg(message) : message;
        m_color = color;
        setAccessibleName(QStringLiteral("%1: %2").arg(m_title, m_unread));
        update();
    }

    void clearUnread()
    {
        m_unread.clear();
        setAccessibleName(m_title);
        update();
    }

    QSize sizeHint() const override { return {0, HeaderHeight}; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), underMouse() ? theme::HeaderHover : theme::Header);

        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(theme::Text, 1.5));
        // Points to where the console goes.
        const int tip = m_folded ? -2 : 2;
        const QPointF center(ArrowLeft + 5, height() / 2.0);
        painter.drawPolyline(QPolygonF{center + QPointF(-4, -tip), center + QPointF(0, tip),
                                       center + QPointF(4, -tip)});

        QFont bold = font();
        bold.setBold(true);
        painter.setFont(bold);
        const QRect titleArea = rect().adjusted(TitleLeft, 0, 0, 0);
        painter.drawText(titleArea, Qt::AlignVCenter | Qt::TextSingleLine, m_title);

        if (!m_unread.isEmpty()) {
            const int left = TitleLeft + painter.fontMetrics().horizontalAdvance(m_title) + Spacing;
            const QRect area = rect().adjusted(left, 0, -Spacing, 0);
            painter.setFont(font());
            painter.setPen(m_color);
            painter.drawText(area, Qt::AlignVCenter | Qt::TextSingleLine,
                             painter.fontMetrics().elidedText(m_unread, Qt::ElideRight,
                                                              area.width()));
        }
    }

private:
    QString m_title;
    QString m_unread;
    QColor m_color;
    bool m_folded = false;
};

ConsoleDock::ConsoleDock(QWidget *parent)
    : QDockWidget(tr("Console Output"), parent)
    , m_header(new ConsoleHeader(windowTitle()))
    , m_text(new QPlainTextEdit)
    , m_openAction(new QAction(windowTitle(), this))
{
    setObjectName(QStringLiteral("consoleDock"));
    setFeatures(QDockWidget::NoDockWidgetFeatures);
    setTitleBarWidget(m_header);
    connect(m_header, &QAbstractButton::clicked, this, [this] { setFolded(!m_folded); });

    m_text->setObjectName(QStringLiteral("console"));
    m_text->setReadOnly(true);
    m_text->setMaximumBlockCount(MaxLines);
    m_text->setFont(theme::fixedFont());
    // While folded only the text is hidden: a dock without visible content does
    // not get the full width.
    auto *content = new QWidget;
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_text);
    setWidget(content);

    m_openAction->setCheckable(true);
    m_openAction->setChecked(true);
    connect(m_openAction, &QAction::toggled, this, [this](bool open) { setFolded(!open); });
}

void ConsoleDock::setFolded(bool folded)
{
    if (folded == m_folded) {
        return;
    }
    m_folded = folded;
    m_header->setFolded(folded);
    m_openAction->setChecked(!folded);
    if (folded) {
        m_openHeight = height();
        m_text->hide();
        setFixedHeight(HeaderHeight);
        return;
    }
    m_unreadCount = 0;
    m_header->clearUnread();
    setMinimumHeight(0);
    setMaximumHeight(QWIDGETSIZE_MAX);
    m_text->show();
    if (auto *window = qobject_cast<QMainWindow *>(parentWidget())) {
        window->resizeDocks({this}, {m_openHeight}, Qt::Vertical);
    }
    m_text->verticalScrollBar()->setValue(m_text->verticalScrollBar()->maximum());
}

void ConsoleDock::log(Level level, const QString &text)
{
    QString name;
    QColor color;
    switch (level) {
    case Level::Info:
        name = tr("INFO");
        color = theme::Info;
        break;
    case Level::Warning:
        name = tr("WARNING");
        color = theme::Warning;
        break;
    case Level::Error:
        name = tr("ERROR");
        color = theme::Error;
        break;
    }
    m_text->appendHtml(
        QStringLiteral("<span style=\"color:%1\">[%2]</span> "
                       "<span style=\"color:%3;font-weight:bold\">%4:</span> %5")
            .arg(theme::DimText.name(), QTime::currentTime().toString(QStringLiteral("HH:mm:ss")),
                 color.name(), name, text.toHtmlEscaped()));
    if (m_folded && level != Level::Info) {
        m_header->setUnread(++m_unreadCount, text, color);
    }
}
