#include "ui/WatchTreeModel.h"

#include "ui/Theme.h"

#include <algorithm>

namespace {

constexpr std::uint32_t GroupSize = 100;
constexpr qint64 HighlightTime = 700; // milliseconds

QString fromStd(const std::string &text)
{
    return QString::fromStdString(text);
}

} // namespace

struct WatchTreeModel::Item
{
    Item *parent = nullptr;
    int row = 0;
    VariableNode node{};
    bool writable = false;
    NumberFormat format = NumberFormat::Dec;

    // A group of array elements. `node` is the array itself then.
    bool isGroup = false;
    std::uint32_t firstElement = 0;
    std::uint32_t elementCount = 0;

    // Top-level rows only: how to find the variable after a rebuild.
    std::string function{};
    std::string file{};
    bool resolved = true;

    bool hasChildren = false; // children were created
    std::vector<std::unique_ptr<Item>> children{};

    std::vector<std::uint8_t> bytes{}; // latest value, empty if none
    bool failed = false;               // the address could not be read
    qint64 changedAt = -1;             // -1: not highlighted

    int plotId = -1; // -1: not plotted
    int plotColor = 0;
};

WatchTreeModel::WatchTreeModel(QObject *parent)
    : QAbstractItemModel(parent)
{
    m_clock.start();
    m_highlightTimer.setInterval(100);
    connect(&m_highlightTimer, &QTimer::timeout, this, &WatchTreeModel::expireHighlights);
}

WatchTreeModel::~WatchTreeModel() = default;

void WatchTreeModel::setSymbols(std::shared_ptr<const ElfSymbols> symbols)
{
    beginResetModel();
    m_visible.clear();
    m_highlighted.clear();

    // The old rows are needed until the formats are copied, and reading them
    // needs the old symbols.
    std::vector<std::unique_ptr<Item>> oldRoots = std::move(m_roots);
    m_roots.clear();
    m_symbols = std::move(symbols);
    for (const std::unique_ptr<Item> &old : oldRoots) {
        const Variable *match = nullptr;
        for (const Variable &variable : m_symbols->variables()) {
            if (variable.node.name == old->node.name && variable.function == old->function
                && variable.file == old->file) {
                match = &variable;
                break;
            }
        }
        auto root = std::make_unique<Item>();
        root->row = old->row;
        root->node.name = old->node.name;
        root->function = old->function;
        root->file = old->file;
        resolve(*root, match);
        copyState(*old, *root);
        m_roots.push_back(std::move(root));
    }
    collectPlotted();
    endResetModel();
    emit plotsChanged();
}

void WatchTreeModel::clear()
{
    beginResetModel();
    m_visible.clear();
    m_highlighted.clear();
    m_roots.clear();
    m_plotted.clear();
    endResetModel();
    emit plotsChanged();
}

void WatchTreeModel::resolve(Item &root, const Variable *variable)
{
    root.resolved = variable != nullptr;
    if (variable) {
        root.node = variable->node;
        root.writable = variable->writable;
        if (typeOf(root).kind == TypeKind::Pointer) {
            root.format = NumberFormat::Hex;
        }
    }
}

void WatchTreeModel::copyState(const Item &from, Item &to) const
{
    to.format = from.format;
    to.plotId = from.plotId;
    to.plotColor = from.plotColor;
    if (!from.hasChildren || !to.resolved) {
        return;
    }
    createChildren(to);
    for (const std::unique_ptr<Item> &child : from.children) {
        for (const std::unique_ptr<Item> &match : to.children) {
            if (match->node.name == child->node.name && match->isGroup == child->isGroup
                && match->firstElement == child->firstElement) {
                copyState(*child, *match);
                break;
            }
        }
    }
}

QModelIndex WatchTreeModel::addVariable(const Variable &variable)
{
    for (const std::unique_ptr<Item> &root : m_roots) {
        if (root->node.name == variable.node.name && root->function == variable.function
            && root->file == variable.file) {
            return indexOf(*root, NameColumn);
        }
    }
    const int row = static_cast<int>(m_roots.size());
    auto root = std::make_unique<Item>();
    root->row = row;
    root->function = variable.function;
    root->file = variable.file;
    resolve(*root, &variable);

    beginInsertRows({}, row, row);
    m_roots.push_back(std::move(root));
    endInsertRows();
    return index(row, NameColumn);
}

void WatchTreeModel::removeVariables(const QModelIndexList &indexes)
{
    QList<int> rows;
    for (const QModelIndex &index : indexes) {
        const Item *item = itemAt(index);
        while (item->parent) {
            item = item->parent;
        }
        if (!rows.contains(item->row)) {
            rows.append(item->row);
        }
    }
    std::sort(rows.begin(), rows.end(), std::greater<>());

    for (const int row : rows) {
        beginRemoveRows({}, row, row);
        // These may point into the removed rows. The view reports the visible
        // rows again after every change.
        m_visible.clear();
        m_highlighted.clear();
        m_plotted.clear();
        m_roots.erase(m_roots.begin() + row);
        for (std::size_t i = row; i < m_roots.size(); ++i) {
            m_roots[i]->row = static_cast<int>(i);
        }
        endRemoveRows();
    }
    collectPlotted();
    emit plotsChanged();
}

std::vector<MemoryRange> WatchTreeModel::setVisibleRows(const QModelIndexList &rows)
{
    m_visible.clear();
    std::vector<MemoryRange> ranges;
    for (const QModelIndex &index : rows) {
        Item *item = itemAt(index);
        if (item && isLeaf(*item)) {
            m_visible.push_back(item);
            ranges.push_back({item->node.address, valueSize(typeOf(*item), item->node)});
        }
    }
    for (const Item *item : m_plotted) {
        ranges.push_back({item->node.address, valueSize(typeOf(*item), item->node)});
    }
    return ranges;
}

void WatchTreeModel::applySnapshot(const std::vector<MemoryBlock> &blocks)
{
    const qint64 now = m_clock.elapsed();
    for (Item *item : m_visible) {
        const std::uint32_t size = valueSize(typeOf(*item), item->node);
        std::uint32_t offset = 0;
        const MemoryBlock *block = findBlock(blocks, {item->node.address, size}, offset);
        if (!block) {
            continue; // the snapshot was taken before this row became visible
        }
        const bool failed = block->status != ProbeStatus::Ok;
        std::vector<std::uint8_t> bytes;
        if (!failed) {
            bytes.assign(block->bytes.begin() + offset, block->bytes.begin() + offset + size);
        }
        if (failed == item->failed && bytes == item->bytes) {
            continue;
        }
        if (!failed && !item->bytes.empty()) {
            if (item->changedAt < 0) {
                m_highlighted.push_back(item);
            }
            item->changedAt = now;
        }
        item->failed = failed;
        item->bytes = std::move(bytes);
        const QModelIndex changed = indexOf(*item, ValueColumn);
        emit dataChanged(changed, changed);
    }
    if (!m_highlighted.empty() && !m_highlightTimer.isActive()) {
        m_highlightTimer.start();
    }
}

void WatchTreeModel::collectPlotted()
{
    m_plotted.clear();
    for (const std::unique_ptr<Item> &root : m_roots) {
        collectPlotted(*root);
    }
}

void WatchTreeModel::collectPlotted(Item &item)
{
    // After a rebuild the type may be a different one.
    if (item.plotId >= 0 && isLeaf(item) && isNumeric(typeOf(item))) {
        m_plotted.push_back(&item);
    }
    for (const std::unique_ptr<Item> &child : item.children) {
        collectPlotted(*child);
    }
}

bool WatchTreeModel::isPlottable(const QModelIndex &index) const
{
    const Item *item = itemAt(index);
    return item && isLeaf(*item) && isNumeric(typeOf(*item));
}

void WatchTreeModel::setPlotted(const QModelIndex &index, bool plotted)
{
    Item *item = itemAt(index);
    if (!isPlottable(index) || plotted == (item->plotId >= 0)) {
        return;
    }
    item->plotId = -1;
    if (plotted) {
        // The first color that is free, or the least used one.
        std::vector<int> used(theme::plotColors().size(), 0);
        for (const Item *other : m_plotted) {
            ++used[other->plotColor];
        }
        item->plotColor
            = static_cast<int>(std::min_element(used.begin(), used.end()) - used.begin());
        item->plotId = m_nextPlotId++;
    }
    collectPlotted();
    const QModelIndex changed = indexOf(*item, PlotColumn);
    emit dataChanged(changed, changed);
    emit plotsChanged();
}

QString WatchTreeModel::plotName(const Item &item) const
{
    QString name;
    for (const Item *part = &item; part; part = part->parent) {
        if (part->isGroup) {
            continue;
        }
        const bool needsDot = !name.isEmpty() && !name.startsWith(QLatin1Char('['));
        name.prepend(fromStd(part->node.name) + (needsDot ? QStringLiteral(".") : QString()));
    }
    return name;
}

std::vector<PlotSeries> WatchTreeModel::plottedSeries() const
{
    std::vector<PlotSeries> series;
    for (const Item *item : m_plotted) {
        series.push_back({item->plotId, plotName(*item), theme::plotColors().at(item->plotColor)});
    }
    return series;
}

std::vector<PlotSample> WatchTreeModel::plotSamples(const std::vector<MemoryBlock> &blocks) const
{
    std::vector<PlotSample> samples;
    for (const Item *item : m_plotted) {
        const std::uint32_t size = valueSize(typeOf(*item), item->node);
        std::uint32_t offset = 0;
        const MemoryBlock *block = findBlock(blocks, {item->node.address, size}, offset);
        if (!block) {
            continue; // not part of the snapshot yet
        }
        PlotSample sample{.seriesId = item->plotId};
        if (block->status == ProbeStatus::Ok) {
            const auto bytes = std::span(block->bytes).subspan(offset, size);
            sample.value = numericValue(typeOf(*item), item->node, bytes).value_or(sample.value);
        }
        samples.push_back(sample);
    }
    return samples;
}

void WatchTreeModel::expireHighlights()
{
    const qint64 now = m_clock.elapsed();
    std::erase_if(m_highlighted, [&](Item *item) {
        if (now - item->changedAt < HighlightTime) {
            return false;
        }
        item->changedAt = -1;
        const QModelIndex changed = indexOf(*item, ValueColumn);
        emit dataChanged(changed, changed, {Qt::BackgroundRole, Qt::ForegroundRole});
        return true;
    });
    if (m_highlighted.empty()) {
        m_highlightTimer.stop();
    }
}

void WatchTreeModel::setLive(bool live)
{
    if (live == m_live) {
        return;
    }
    m_live = live;
    for (Item *item : m_visible) {
        const QModelIndex changed = indexOf(*item, ValueColumn);
        emit dataChanged(changed, changed, {Qt::ForegroundRole});
    }
}

void WatchTreeModel::setFormat(const QModelIndex &index, NumberFormat format)
{
    if (Item *item = itemAt(index)) {
        applyFormat(*item, format);
    }
}

void WatchTreeModel::applyFormat(Item &item, NumberFormat format)
{
    item.format = format;
    emit dataChanged(indexOf(item, ValueColumn), indexOf(item, FormatColumn));
    for (const std::unique_ptr<Item> &child : item.children) {
        applyFormat(*child, format);
    }
}

QStringList WatchTreeModel::formatNames()
{
    return {tr("Dec"), tr("Hex"), tr("Bin")}; // in the order of NumberFormat
}

QStringList WatchTreeModel::pathOf(const QModelIndex &index) const
{
    QStringList path;
    for (const Item *item = itemAt(index); item; item = item->parent) {
        path.prepend(data(indexOf(*item, NameColumn), Qt::DisplayRole).toString());
        if (!item->parent) {
            path.prepend(fromStd(item->file));
        }
    }
    return path;
}

WatchTreeModel::Item *WatchTreeModel::itemAt(const QModelIndex &index) const
{
    return static_cast<Item *>(index.internalPointer());
}

QModelIndex WatchTreeModel::indexOf(const Item &item, int column) const
{
    return createIndex(item.row, column, &item);
}

const TypeInfo &WatchTreeModel::typeOf(const Item &item) const
{
    return m_symbols->type(item.node.type);
}

bool WatchTreeModel::isLeaf(const Item &item) const
{
    return item.resolved && !item.isGroup && isReadable(typeOf(item));
}

int WatchTreeModel::childCount(const Item &item) const
{
    if (!item.resolved) {
        return 0;
    }
    if (item.hasChildren) {
        return static_cast<int>(item.children.size());
    }
    const std::uint32_t count
        = item.isGroup ? item.elementCount : m_symbols->childCount(item.node);
    if (typeOf(item).kind != TypeKind::Array || count <= GroupSize) {
        return static_cast<int>(count);
    }
    std::uint64_t size = GroupSize;
    while ((count + size - 1) / size > GroupSize) {
        size *= GroupSize;
    }
    return static_cast<int>((count + size - 1) / size);
}

void WatchTreeModel::createChildren(Item &item) const
{
    if (item.hasChildren) {
        return;
    }
    const int rows = childCount(item);
    const bool isArray = typeOf(item).kind == TypeKind::Array;
    const std::uint32_t count
        = item.isGroup ? item.elementCount : m_symbols->childCount(item.node);

    std::uint64_t groupSize = 1;
    while (isArray && (count + groupSize - 1) / groupSize > static_cast<std::uint64_t>(rows)) {
        groupSize *= GroupSize;
    }

    item.children.reserve(rows);
    for (int row = 0; row < rows; ++row) {
        auto child = std::make_unique<Item>();
        child->parent = &item;
        child->row = row;
        child->writable = item.writable;
        child->format = item.format;
        const auto first = static_cast<std::uint32_t>(row * groupSize);
        if (groupSize > 1) {
            child->isGroup = true;
            child->node = item.node;
            child->firstElement = item.firstElement + first;
            child->elementCount
                = static_cast<std::uint32_t>(std::min<std::uint64_t>(groupSize, count - first));
        } else {
            child->node = m_symbols->child(item.node, item.firstElement + first);
            if (typeOf(*child).kind == TypeKind::Pointer) {
                child->format = NumberFormat::Hex;
            }
        }
        item.children.push_back(std::move(child));
    }
    item.hasChildren = true;
}

QModelIndex WatchTreeModel::index(int row, int column, const QModelIndex &parent) const
{
    if (column < 0 || column >= ColumnCount || row < 0 || row >= rowCount(parent)) {
        return {};
    }
    if (!parent.isValid()) {
        return createIndex(row, column, m_roots[row].get());
    }
    Item *item = itemAt(parent);
    createChildren(*item);
    return createIndex(row, column, item->children[row].get());
}

QModelIndex WatchTreeModel::parent(const QModelIndex &index) const
{
    const Item *item = index.isValid() ? itemAt(index)->parent : nullptr;
    return item ? indexOf(*item, NameColumn) : QModelIndex();
}

int WatchTreeModel::rowCount(const QModelIndex &parent) const
{
    if (!parent.isValid()) {
        return static_cast<int>(m_roots.size());
    }
    return parent.column() == NameColumn ? childCount(*itemAt(parent)) : 0;
}

int WatchTreeModel::columnCount(const QModelIndex &) const
{
    return ColumnCount;
}

QVariant WatchTreeModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
    case NameColumn:
        return tr("Name");
    case ValueColumn:
        return tr("Value");
    case TypeColumn:
        return tr("Type");
    case AddressColumn:
        return tr("Address");
    case FormatColumn:
        return tr("Format");
    case PlotColumn:
        return tr("Plot");
    default:
        return {};
    }
}

QString WatchTreeModel::valueText(const Item &item) const
{
    if (!item.resolved) {
        return tr("<not in this build>");
    }
    const TypeInfo &type = typeOf(item);
    if (type.kind == TypeKind::Array) {
        return item.isGroup ? QString() : QStringLiteral("[%1]").arg(type.elementCount);
    }
    if (!isLeaf(item)) {
        return QStringLiteral("{...}");
    }
    if (item.failed) {
        return tr("<cannot read>");
    }
    return item.bytes.empty() ? QString()
                              : fromStd(formatValue(type, item.node, item.bytes, item.format));
}

QVariant WatchTreeModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return {};
    }
    const Item &item = *itemAt(index);
    const bool hasValue = isLeaf(item) && !item.bytes.empty();

    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case NameColumn:
            if (item.isGroup) {
                return QStringLiteral("[%1..%2]")
                    .arg(item.firstElement)
                    .arg(item.firstElement + item.elementCount - 1);
            }
            return item.function.empty()
                ? fromStd(item.node.name)
                : QStringLiteral("%1 (%2)").arg(fromStd(item.node.name), fromStd(item.function));
        case ValueColumn:
            return valueText(item);
        case TypeColumn: {
            if (!item.resolved || item.isGroup) {
                return {};
            }
            const QString name = fromStd(typeOf(item).name);
            return item.node.bitSize ? QStringLiteral("%1 : %2").arg(name).arg(item.node.bitSize)
                                     : name;
        }
        case AddressColumn: {
            if (!item.resolved) {
                return {};
            }
            std::uint32_t address = item.node.address;
            if (item.isGroup) {
                address += item.firstElement * m_symbols->type(typeOf(item).elementType).size;
            }
            return QStringLiteral("0x%1").arg(address, 8, 16, QLatin1Char('0')).toUpper().replace(
                1, 1, QLatin1Char('x'));
        }
        case FormatColumn:
            return isLeaf(item) ? formatNames().at(static_cast<int>(item.format)) : QString();
        default:
            return {};
        }
    case Qt::EditRole:
        if (index.column() == FormatColumn) {
            return static_cast<int>(item.format);
        }
        if (index.column() == ValueColumn && hasValue) {
            // "NAME (3)" is shown for an enum; the name alone can be typed.
            QString text = valueText(item);
            const auto bracket = text.indexOf(QLatin1String(" ("));
            return bracket < 0 ? text : text.left(bracket);
        }
        return {};
    case Qt::CheckStateRole:
        if (index.column() == PlotColumn && isPlottable(index)) {
            return item.plotId >= 0 ? Qt::Checked : Qt::Unchecked;
        }
        return {};
    case Qt::DecorationRole:
        return index.column() == PlotColumn && item.plotId >= 0
            ? QVariant(theme::plotColors().at(item.plotColor))
            : QVariant();
    case Qt::ForegroundRole:
        if (index.column() == AddressColumn) {
            return theme::DimText;
        }
        if (index.column() == ValueColumn) {
            if (item.changedAt >= 0 && m_live) {
                return theme::ChangedText;
            }
            if (!hasValue || !m_live) {
                return theme::DimText;
            }
        }
        return {};
    case Qt::BackgroundRole:
        return index.column() == ValueColumn && item.changedAt >= 0 && m_live
            ? QVariant(theme::ChangedBackground)
            : QVariant();
    case Qt::FontRole:
        return index.column() == TypeColumn || index.column() == FormatColumn
            ? QVariant()
            : QVariant(theme::fixedFont());
    case Qt::ToolTipRole:
        if (index.column() == ValueColumn && isLeaf(item) && !item.writable) {
            return tr("In Flash, read-only");
        }
        return item.parent ? QVariant() : QVariant(fromStd(item.file));
    default:
        return {};
    }
}

Qt::ItemFlags WatchTreeModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags result = QAbstractItemModel::flags(index);
    if (!index.isValid()) {
        return result;
    }
    const Item &item = *itemAt(index);
    if (!isLeaf(item)) {
        return result;
    }
    if (index.column() == PlotColumn) {
        return isPlottable(index) ? result | Qt::ItemIsUserCheckable : result;
    }
    const bool editable = index.column() == FormatColumn
        || (index.column() == ValueColumn && m_live && item.writable && !item.bytes.empty()
            && isEditable(typeOf(item)));
    return editable ? result | Qt::ItemIsEditable : result;
}

bool WatchTreeModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (role == Qt::CheckStateRole && index.column() == PlotColumn && isPlottable(index)) {
        setPlotted(index, value.toInt() == Qt::Checked);
        return true;
    }
    if (role != Qt::EditRole || !(flags(index) & Qt::ItemIsEditable)) {
        return false;
    }
    if (index.column() == FormatColumn) {
        setFormat(index, static_cast<NumberFormat>(value.toInt()));
        return true;
    }
    const Item &item = *itemAt(index);
    const auto write = parseValue(typeOf(item), item.node, value.toString().toStdString());
    if (!write) {
        emit inputRejected(value.toString(), fromStd(typeOf(item).name));
        return false;
    }
    // The next snapshot shows what the target really holds.
    emit writeRequested(*write);
    return true;
}
