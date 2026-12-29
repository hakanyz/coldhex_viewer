#include "ui/CpuRegisterModel.h"

#include "ui/Theme.h"

#include <bit>

namespace {

// What LR holds after a reset and in an interrupt.
constexpr quint32 AfterReset = 0xFFFFFFFF;
constexpr quint32 FirstExceptionReturn = 0xFF000000;
// A stack is not larger than this; otherwise the pointer is somewhere else.
constexpr quint32 MaxStack = 1024 * 1024;
constexpr quint32 UsesProcessStack = 1u << 25; // of CONTROL, in the special registers

} // namespace

CpuRegisterModel::CpuRegisterModel(QObject *parent)
    : QAbstractItemModel(parent)
{
    // The ones that are looked at most go first.
    m_entries = {{.name = QStringLiteral("PC")},
                 {.name = QStringLiteral("LR")},
                 {.name = QStringLiteral("SP")}};
    for (int i = 0; i < 13; ++i) {
        m_entries.push_back({.name = QStringLiteral("R%1").arg(i)});
    }
    m_entries.push_back({.name = QStringLiteral("xPSR")});
    m_entries.push_back({.name = QStringLiteral("FPU"), .meaning = QStringLiteral("S0 - S31")});
    m_entries.push_back({.name = tr("Special"), .meaning = QStringLiteral("MSP, PSP, PRIMASK")});
    for (int i = 0; i < 32; ++i) {
        m_floats.push_back({.name = QStringLiteral("S%1").arg(i)});
    }
    m_floats.push_back({.name = QStringLiteral("FPSCR")});
    m_specials = {{.name = QStringLiteral("MSP")},
                  {.name = QStringLiteral("PSP")},
                  {.name = QStringLiteral("PRIMASK"), .digits = 2},
                  {.name = QStringLiteral("BASEPRI"), .digits = 2},
                  {.name = QStringLiteral("FAULTMASK"), .digits = 2},
                  {.name = QStringLiteral("CONTROL"), .digits = 2}};
}

void CpuRegisterModel::setSymbols(const std::shared_ptr<const ElfSymbols> &symbols)
{
    m_symbols = symbols;
    update();
}

void CpuRegisterModel::setRegisters(const CpuRegisters &registers)
{
    const std::optional<CpuRegisters> before = std::exchange(m_registers, registers);
    m_isCurrent = true;
    const auto compare = [&](Entry &entry, quint32 value, std::optional<quint32> old) {
        entry.value = value;
        entry.isChanged = old && *old != value;
    };
    const auto oldValue = [&](auto member) {
        return before ? std::optional<quint32>(member(*before)) : std::nullopt;
    };
    const auto general = [&](std::size_t entry, std::size_t number) {
        compare(m_entries[entry], registers.general[number],
                oldValue([&](const CpuRegisters &all) { return all.general[number]; }));
    };
    general(0, 15);
    general(1, 14);
    general(2, 13);
    for (std::size_t i = 0; i < 13; ++i) {
        general(3 + i, i);
    }
    compare(m_entries[16], registers.status,
            oldValue([](const CpuRegisters &all) { return all.status; }));
    for (std::size_t i = 0; i < m_floats.size(); ++i) {
        if (registers.floats.empty()) {
            m_floats[i].value.reset();
            m_floats[i].isChanged = false;
        } else {
            compare(m_floats[i], registers.floats[i],
                    before && !before->floats.empty() ? std::optional(before->floats[i])
                                                      : std::nullopt);
        }
    }
    compare(m_specials[0], registers.mainStack,
            oldValue([](const CpuRegisters &all) { return all.mainStack; }));
    compare(m_specials[1], registers.processStack,
            oldValue([](const CpuRegisters &all) { return all.processStack; }));
    for (std::size_t i = 0; i < 4; ++i) {
        const auto part
            = [i](const CpuRegisters &all) { return (all.special >> (8 * i)) & 0xFF; };
        compare(m_specials[2 + i], part(registers), oldValue(part));
    }
    update();
}

void CpuRegisterModel::setCurrent(bool current)
{
    if (current != m_isCurrent) {
        m_isCurrent = current;
        changeAll();
    }
}

void CpuRegisterModel::clear()
{
    m_registers.reset();
    m_isCurrent = false;
    for (std::vector<Entry> *entries : {&m_entries, &m_floats, &m_specials}) {
        for (Entry &entry : *entries) {
            entry.value.reset();
            entry.isChanged = false;
        }
    }
    update();
}

void CpuRegisterModel::update()
{
    for (int i = 0; i < FloatRow; ++i) {
        Entry &entry = m_entries[static_cast<std::size_t>(i)];
        const quint32 value = entry.value.value_or(0);
        const bool isMain = !m_registers || !(m_registers->special & UsesProcessStack);
        entry.meaning = !entry.value ? QString()
            : i == 2                 ? meaningOfStack(value, isMain)
            : i == 16                ? meaningOfStatus(value)
                                     : meaningOfAddress(value);
        if (entry.value && i >= 3 && i < 16 && entry.meaning.isEmpty()) {
            entry.meaning = QString::number(static_cast<qint32>(value));
        }
    }
    if (const std::optional<quint32> link = m_entries[1].value) {
        if (*link == AfterReset) {
            m_entries[1].meaning = tr("as after a reset");
        } else if (*link >= FirstExceptionReturn) {
            m_entries[1].meaning = tr("end of interrupt");
        }
    }
    for (std::size_t i = 0; i < 32; ++i) {
        m_floats[i].meaning = m_floats[i].value
            ? QString::number(std::bit_cast<float>(*m_floats[i].value), 'g', 7)
            : QString();
    }
    if (m_specials[0].value) {
        m_specials[0].meaning = meaningOfStack(*m_specials[0].value, true);
        m_specials[2].meaning = *m_specials[2].value ? tr("interrupts are off") : QString();
    } else {
        m_specials[0].meaning.clear();
        m_specials[2].meaning.clear();
    }
    changeAll();
}

void CpuRegisterModel::changeAll()
{
    emit dataChanged(index(0, 0), index(RowCount - 1, ColumnCount - 1));
    for (const int row : {int(FloatRow), int(SpecialRow)}) {
        const QModelIndex group = index(row, 0);
        emit dataChanged(index(0, 0, group),
                         index(rowCount(group) - 1, ColumnCount - 1, group));
    }
}

QString CpuRegisterModel::meaningOfAddress(quint32 value) const
{
    if (!m_symbols) {
        return {};
    }
    if (const CodeSymbol *function = m_symbols->functionAt(value & ~1u)) {
        return QString::fromStdString(function->name);
    }
    if (const Variable *variable = m_symbols->variableAt(value)) {
        const quint32 offset = value - variable->node.address;
        const QString name = QString::fromStdString(variable->node.name);
        return offset > 0 ? QStringLiteral("%1 + %2").arg(name).arg(offset) : name;
    }
    return {};
}

QString CpuRegisterModel::meaningOfStack(quint32 value, bool isMain) const
{
    if (!isMain) {
        return tr("process stack");
    }
    // The first word of the program is where the stack begins.
    quint32 top = 0;
    if (m_symbols) {
        quint32 first = 0xFFFFFFFF;
        for (const MemoryRegion &region : m_symbols->memoryRegions()) {
            if (!region.data.empty()) {
                first = std::min(first, region.range.address);
            }
        }
        top = m_symbols->contentAt(first).value_or(0)
            | (m_symbols->contentAt(first + 2).value_or(0) << 16);
    }
    return value <= top && top - value < MaxStack ? tr("%1 bytes used").arg(top - value)
                                                  : QString();
}

QString CpuRegisterModel::meaningOfStatus(quint32 value) const
{
    QStringList parts;
    QString flags;
    for (int i = 0; i < 5; ++i) {
        if (value & (0x80000000u >> i)) {
            flags += QLatin1Char("NZCVQ"[i]);
        }
    }
    if (!flags.isEmpty()) {
        parts.append(flags);
    }
    // The vector table of the program tells the name of an interrupt.
    if (const quint32 number = value & 0x1FF; number == 0) {
        parts.append(tr("no interrupt"));
    } else {
        QString name;
        if (m_symbols) {
            quint32 first = 0xFFFFFFFF;
            for (const MemoryRegion &region : m_symbols->memoryRegions()) {
                if (!region.data.empty()) {
                    first = std::min(first, region.range.address);
                }
            }
            const quint32 handler = m_symbols->contentAt(first + 4 * number).value_or(0)
                | (m_symbols->contentAt(first + 4 * number + 2).value_or(0) << 16);
            if (const CodeSymbol *function = m_symbols->functionAt(handler & ~1u);
                function && function->address == (handler & ~1u)) {
                name = QString::fromStdString(function->name);
            }
        }
        parts.append(name.isEmpty() ? tr("interrupt %1").arg(number) : name);
    }
    return parts.join(QLatin1String(", "));
}

QModelIndex CpuRegisterModel::index(int row, int column, const QModelIndex &parent) const
{
    if (!hasIndex(row, column, parent)) {
        return {};
    }
    // The id is 0 at the top, otherwise the row of the group.
    return createIndex(row, column,
                       parent.isValid() ? static_cast<quintptr>(parent.row()) : quintptr{0});
}

QModelIndex CpuRegisterModel::parent(const QModelIndex &index) const
{
    if (!index.isValid() || index.internalId() == 0) {
        return {};
    }
    return createIndex(static_cast<int>(index.internalId()), 0, quintptr{0});
}

int CpuRegisterModel::rowCount(const QModelIndex &parent) const
{
    if (!parent.isValid()) {
        return RowCount;
    }
    if (parent.internalId() != 0 || parent.column() != 0) {
        return 0;
    }
    return parent.row() == FloatRow ? static_cast<int>(m_floats.size())
        : parent.row() == SpecialRow ? static_cast<int>(m_specials.size())
                                     : 0;
}

int CpuRegisterModel::columnCount(const QModelIndex &) const
{
    return ColumnCount;
}

QVariant CpuRegisterModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    return section == NameColumn ? tr("Register") : section == ValueColumn ? tr("Value")
                                                                           : tr("Meaning");
}

const CpuRegisterModel::Entry *CpuRegisterModel::entryAt(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return nullptr;
    }
    const std::vector<Entry> &entries = index.internalId() == FloatRow ? m_floats
        : index.internalId() == SpecialRow                             ? m_specials
                                                                       : m_entries;
    return &entries.at(static_cast<std::size_t>(index.row()));
}

QVariant CpuRegisterModel::data(const QModelIndex &index, int role) const
{
    const Entry *entry = entryAt(index);
    if (!entry) {
        return {};
    }
    const bool isMarked = entry->isChanged && m_isCurrent && index.column() == ValueColumn;
    switch (role) {
    case Qt::DisplayRole:
        if (index.column() == NameColumn) {
            return entry->name;
        }
        if (index.column() == MeaningColumn) {
            return entry->meaning;
        }
        return entry->value ? QString::number(*entry->value, 16)
                                  .toUpper()
                                  .rightJustified(entry->digits, QLatin1Char('0'))
                            : QString();
    case Qt::ToolTipRole:
        return index.column() == MeaningColumn ? QVariant(entry->meaning) : QVariant();
    case Qt::FontRole:
        return index.column() == MeaningColumn ? QVariant() : QVariant(theme::fixedFont());
    case Qt::ForegroundRole:
        return isMarked ? QVariant(theme::ChangedText)
            : index.column() == MeaningColumn || (entry->value && !m_isCurrent)
            ? QVariant(theme::DimText)
            : QVariant();
    case Qt::BackgroundRole:
        return isMarked ? QVariant(theme::ChangedBackground) : QVariant();
    default:
        return {};
    }
}
