#include "ui/ExpressionEdit.h"

#include "ui/Theme.h"

#include <QAbstractItemView>
#include <QCompleter>
#include <QRegularExpression>
#include <QStyle>

namespace {

constexpr int MinLength = 2; // of a name before proposals appear
constexpr int MaxCompletions = 200;

} // namespace

ExpressionEdit::ExpressionEdit(QWidget *parent)
    : QLineEdit(parent)
    , m_completer(new QCompleter(&m_model, this))
{
    setFont(theme::fixedFont());
    setPlaceholderText(tr("Add expression, for example:  error = target - speed"));
    setClearButtonEnabled(true);

    // Not setCompleter(): that would complete the whole line, not one name.
    m_completer->setWidget(this);
    m_completer->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
    m_completer->popup()->setFont(theme::fixedFont());
    connect(m_completer, qOverload<const QString &>(&QCompleter::activated), this,
            &ExpressionEdit::insertCompletion);
    connect(this, &QLineEdit::textEdited, this, &ExpressionEdit::showCompletions);
    connect(this, &QLineEdit::textChanged, this, [this] { setRejected(false); });
}

void ExpressionEdit::setSymbols(std::shared_ptr<const ElfSymbols> symbols)
{
    m_symbols = std::move(symbols);
}

void ExpressionEdit::setRejected(bool rejected)
{
    if (property("rejected").toBool() != rejected) {
        // The style sheet draws a red border.
        setProperty("rejected", rejected);
        style()->unpolish(this);
        style()->polish(this);
    }
}

int ExpressionEdit::nameStart() const
{
    static const QRegularExpression pattern(
        QStringLiteral("[A-Za-z_][A-Za-z0-9_]*(?:::|\\.|[A-Za-z0-9_]|\\[[0-9]+\\])*$"));
    const QRegularExpressionMatch match = pattern.match(text().left(cursorPosition()));
    return match.hasMatch() ? static_cast<int>(match.capturedStart()) : cursorPosition();
}

QStringList ExpressionEdit::completions() const
{
    const int start = nameStart();
    const QString name = text().mid(start, cursorPosition() - start);
    QStringList result;
    if (!m_symbols || name.size() < MinLength) {
        return result;
    }

    // "PERIPHERAL.REGISTER" is one name, but it is offered in two steps.
    const auto addRegisters = [&] {
        const bool hasPoint = name.contains(QLatin1Char('.'));
        for (const VariableNode &reg : m_symbols->registers()) {
            const QString full = QString::fromStdString(reg.name);
            const QString candidate = hasPoint ? full : full.section(QLatin1Char('.'), 0, 0);
            if (candidate.startsWith(name, Qt::CaseInsensitive)
                && (result.isEmpty() || result.last() != candidate)) {
                result.append(candidate);
            }
        }
    };

    const auto point = name.lastIndexOf(QLatin1Char('.'));
    if (point >= 0) {
        const QString prefix = name.mid(point + 1);
        const auto object = m_symbols->findPath(name.left(point).toStdString());
        if (object && m_symbols->type(object->type).kind == TypeKind::Array) {
            return result;
        }
        if (!object) {
            addRegisters();
        }
        for (std::uint32_t i = 0; object && i < m_symbols->childCount(*object); ++i) {
            const QString member = QString::fromStdString(m_symbols->child(*object, i).name);
            if (member.startsWith(prefix, Qt::CaseInsensitive)
                && !member.startsWith(QLatin1Char('<'))) {
                result.append(name.left(point + 1) + member);
            }
        }
    } else {
        // Names that begin with the text first, then those that contain it.
        QStringList containing;
        for (const Variable &variable : m_symbols->variables()) {
            const QString candidate = QString::fromStdString(variable.node.name);
            if (candidate.startsWith(name, Qt::CaseInsensitive)) {
                result.append(candidate);
            } else if (candidate.contains(name, Qt::CaseInsensitive)) {
                containing.append(candidate);
            }
        }
        addRegisters();
        result += containing;
        result.removeDuplicates();
    }
    if (result == QStringList(name)) {
        result.clear(); // already complete
    }
    return result.mid(0, MaxCompletions);
}

void ExpressionEdit::showCompletions()
{
    const QStringList names = completions();
    m_model.setStringList(names);
    if (names.isEmpty()) {
        m_completer->popup()->hide();
    } else {
        m_completer->complete();
    }
}

void ExpressionEdit::insertCompletion(const QString &name)
{
    const int start = nameStart();
    const int end = cursorPosition();
    setText(text().left(start) + name + text().mid(end));
    setCursorPosition(start + static_cast<int>(name.size()));

    // A peripheral alone cannot be added, so go on with its registers.
    const std::string path = name.toStdString();
    if (m_symbols && !m_symbols->findPath(path) && m_symbols->firstRegisterOf(path)) {
        insert(QStringLiteral("."));
        // Later, because the list that was just used is still closing.
        QMetaObject::invokeMethod(this, &ExpressionEdit::showCompletions, Qt::QueuedConnection);
    }
}
