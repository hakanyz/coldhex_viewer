#include "ui/BreakpointModel.h"

#include "ui/Theme.h"

#include <QJsonObject>
#include <QPainter>
#include <QPixmap>

#include <algorithm>
#include <tuple>

namespace {

QPixmap dot(bool isOn)
{
    constexpr int Size = 14;
    constexpr int Scale = 2;
    QPixmap pixmap(Size * Scale, Size * Scale);
    pixmap.setDevicePixelRatio(Scale);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(theme::Error, 1.5));
    painter.setBrush(isOn ? QBrush(theme::Error) : QBrush());
    painter.drawEllipse(QPointF(Size / 2.0, Size / 2.0), 4.5, 4.5);
    return pixmap;
}

} // namespace

int BreakpointModel::setSymbols(const std::shared_ptr<const ElfSymbols> &symbols)
{
    beginResetModel();
    m_symbols = symbols;
    m_files.clear();
    for (std::size_t i = 0; i < symbols->sourceFiles().size(); ++i) {
        m_files.insert(QString::fromStdString(symbols->sourceFiles()[i]),
                       static_cast<quint32>(i));
    }
    for (Breakpoint &breakpoint : m_breakpoints) {
        breakpoint.isOn = false;
        breakpoint.address = addressOf(breakpoint.path, breakpoint.line);
    }
    const auto removed = std::erase_if(
        m_breakpoints, [](const Breakpoint &breakpoint) { return breakpoint.address == 0; });
    endResetModel();
    emit changed();
    return static_cast<int>(removed);
}

quint32 BreakpointModel::addressOf(const QString &path, int line) const
{
    const auto file = m_files.find(path);
    if (file == m_files.end() || line <= 0) {
        return 0;
    }
    const auto place = m_symbols->breakpointFor({*file, static_cast<quint32>(line)});
    return place && place->location.line == static_cast<quint32>(line) ? place->address : 0;
}

QSet<int> BreakpointModel::possibleLines(const QString &path) const
{
    QSet<int> result;
    if (const auto file = m_files.find(path); file != m_files.end()) {
        for (const LineMapping &place : m_symbols->breakpointPlaces()) {
            if (place.location.file == *file) {
                result.insert(static_cast<int>(place.location.line));
            }
        }
    }
    return result;
}

QMap<int, bool> BreakpointModel::linesOf(const QString &path) const
{
    QMap<int, bool> result;
    for (const Breakpoint &breakpoint : m_breakpoints) {
        if (breakpoint.path == path) {
            result.insert(breakpoint.line, breakpoint.isOn);
        }
    }
    return result;
}

int BreakpointModel::find(const QString &path, int line) const
{
    for (std::size_t i = 0; i < m_breakpoints.size(); ++i) {
        if (m_breakpoints[i].path == path && m_breakpoints[i].line == line) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void BreakpointModel::set(const QString &path, int line, bool isOn)
{
    if (const int row = find(path, line); row >= 0) {
        m_breakpoints[static_cast<std::size_t>(row)].isOn = isOn;
        emit dataChanged(index(row, 0), index(row, ColumnCount - 1));
        emit changed();
        return;
    }
    const quint32 address = addressOf(path, line);
    if (address == 0) {
        return;
    }
    const auto next = std::find_if(m_breakpoints.begin(), m_breakpoints.end(),
                                   [&](const Breakpoint &other) {
                                       return std::tie(path, line)
                                           < std::tie(other.path, other.line);
                                   });
    const int row = static_cast<int>(next - m_breakpoints.begin());
    beginInsertRows({}, row, row);
    m_breakpoints.insert(next, {path, line, address, isOn});
    endInsertRows();
    emit changed();
}

void BreakpointModel::remove(int row)
{
    beginRemoveRows({}, row, row);
    m_breakpoints.erase(m_breakpoints.begin() + row);
    endRemoveRows();
    emit changed();
}

void BreakpointModel::removeAll()
{
    beginResetModel();
    m_breakpoints.clear();
    endResetModel();
    emit changed();
}

void BreakpointModel::turnAllOff()
{
    if (onCount() == 0) {
        return;
    }
    for (Breakpoint &breakpoint : m_breakpoints) {
        breakpoint.isOn = false;
    }
    emit dataChanged(index(0, 0), index(rowCount() - 1, ColumnCount - 1));
    emit changed();
}

int BreakpointModel::onCount() const
{
    return static_cast<int>(addresses().size());
}

std::vector<quint32> BreakpointModel::addresses() const
{
    std::vector<quint32> result;
    for (const Breakpoint &breakpoint : m_breakpoints) {
        if (breakpoint.isOn) {
            result.push_back(breakpoint.address);
        }
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

QJsonArray BreakpointModel::saveState() const
{
    QJsonArray result;
    for (const Breakpoint &breakpoint : m_breakpoints) {
        result.append(QJsonObject{{QStringLiteral("file"), breakpoint.path},
                                  {QStringLiteral("line"), breakpoint.line}});
    }
    return result;
}

void BreakpointModel::restoreState(const QJsonArray &state)
{
    for (const QJsonValue &value : state) {
        const QString path = value[QLatin1String("file")].toString();
        const int line = value[QLatin1String("line")].toInt();
        if (find(path, line) < 0) {
            set(path, line, false);
        }
    }
}

int BreakpointModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_breakpoints.size());
}

int BreakpointModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant BreakpointModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return {};
    }
    const Breakpoint &breakpoint = m_breakpoints[static_cast<std::size_t>(index.row())];
    switch (index.column()) {
    case State:
        if (role == Qt::DecorationRole) {
            static const QPixmap on = dot(true);
            static const QPixmap off = dot(false);
            return breakpoint.isOn ? on : off;
        }
        if (role == Qt::ToolTipRole) {
            return breakpoint.isOn ? tr("On. Click to turn it off.")
                                   : tr("Off. Click to turn it on.");
        }
        break;
    case Place:
        if (role == Qt::DisplayRole) {
            return QStringLiteral("%1:%2")
                .arg(breakpoint.path.mid(breakpoint.path.lastIndexOf(QLatin1Char('/')) + 1))
                .arg(breakpoint.line);
        }
        if (role == Qt::ToolTipRole) {
            return breakpoint.path;
        }
        break;
    case Remove:
        if (role == Qt::DisplayRole) {
            return QStringLiteral("\u2715");
        }
        if (role == Qt::ToolTipRole) {
            return tr("Remove");
        }
        if (role == Qt::TextAlignmentRole) {
            return QVariant::fromValue(Qt::Alignment(Qt::AlignCenter));
        }
        break;
    default:
        break;
    }
    return {};
}
