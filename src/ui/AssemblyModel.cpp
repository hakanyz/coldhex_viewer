#include "ui/AssemblyModel.h"

using Kind = AssemblyListing::Row::Kind;

namespace {

QString hexAddress(quint32 address)
{
    return QString::number(address, 16).toUpper().rightJustified(8, QLatin1Char('0'));
}

} // namespace

AssemblyModel::AssemblyModel(ReadSource readSource, QObject *parent)
    : QAbstractListModel(parent)
    , m_readSource(std::move(readSource))
{
}

void AssemblyModel::setSymbols(const std::shared_ptr<const ElfSymbols> &symbols)
{
    beginResetModel();
    m_sources.clear();
    m_listing = symbols ? std::make_unique<const AssemblyListing>(symbols) : nullptr;
    endResetModel();
}

void AssemblyModel::forgetSources()
{
    m_sources.clear();
    if (rowCount() > 0) {
        emit dataChanged(index(0), index(rowCount() - 1));
    }
}

void AssemblyModel::setBreakpoints(const QMap<quint32, bool> &breakpoints)
{
    m_breakpoints = breakpoints;
    if (rowCount() > 0) {
        emit dataChanged(index(0), index(rowCount() - 1), {BreakpointRole});
    }
}

QModelIndex AssemblyModel::indexOf(quint32 address) const
{
    return m_listing ? index(m_listing->rowOf(address)) : QModelIndex();
}

int AssemblyModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() || !m_listing ? 0 : static_cast<int>(m_listing->rows().size());
}

QString AssemblyModel::lineText(quint32 address) const
{
    const SourceLocation location
        = m_listing->symbols().locationOf(address).value_or(SourceLocation{});
    const QString path
        = QString::fromStdString(m_listing->symbols().sourceFiles().at(location.file));
    auto source = m_sources.find(location.file);
    if (source == m_sources.end()) {
        source = m_sources.insert(location.file, m_readSource(path));
    }
    const QString text = source->value(static_cast<int>(location.line) - 1).trimmed();
    return QStringLiteral("%1  %2")
        .arg(location.line, 4)
        .arg(source->isEmpty() ? path.mid(path.lastIndexOf(QLatin1Char('/')) + 1) : text);
}

QString AssemblyModel::textOf(int row) const
{
    const AssemblyListing::Row &place = m_listing->rows()[static_cast<std::size_t>(row)];
    if (place.kind == Kind::Function) {
        const CodeSymbol *function = m_listing->symbols().functionAt(place.address);
        return function ? QString::fromStdString(function->name) + QLatin1Char(':') : QString();
    }
    if (place.kind == Kind::Line) {
        return lineText(place.address);
    }
    const AssemblyListing::Text text = m_listing->textOf(row);
    return QStringLiteral("%1  %2 %3%4")
        .arg(hexAddress(place.address))
        .arg(QString::fromStdString(text.mnemonic), -9)
        .arg(QString::fromStdString(text.operands))
        .arg(text.comment.empty()
                 ? QString()
                 : QLatin1String("  ; ") + QString::fromStdString(text.comment));
}

QVariant AssemblyModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return {};
    }
    const AssemblyListing::Row &row = m_listing->rows()[static_cast<std::size_t>(index.row())];
    switch (role) {
    case Qt::DisplayRole:
        return textOf(index.row());
    case Qt::ToolTipRole:
        if (row.kind == Kind::Line) {
            const SourceLocation location
                = m_listing->symbols().locationOf(row.address).value_or(SourceLocation{});
            return tr("%1, line %2")
                .arg(QString::fromStdString(m_listing->symbols().sourceFiles().at(location.file)))
                .arg(location.line);
        }
        return {};
    case KindRole:
        return static_cast<int>(row.kind);
    case AddressRole:
        return hexAddress(row.address);
    case MnemonicRole:
        return QString::fromStdString(m_listing->textOf(index.row()).mnemonic);
    case OperandsRole:
        return QString::fromStdString(m_listing->textOf(index.row()).operands);
    case CommentRole:
        return QString::fromStdString(m_listing->textOf(index.row()).comment);
    case BreakpointRole: {
        const auto breakpoint = m_breakpoints.find(row.address);
        return row.kind == Kind::Instruction && breakpoint != m_breakpoints.end()
            ? QVariant(*breakpoint)
            : QVariant();
    }
    default:
        return {};
    }
}
