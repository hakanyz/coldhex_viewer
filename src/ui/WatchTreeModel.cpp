#include "ui/WatchTreeModel.h"

#include "ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr std::uint32_t GroupSize = 100;
constexpr qint64 HighlightTime = 700; // milliseconds
constexpr std::uint32_t MaxTextSize = 128; // more would not fit into the cell

QString fromStd(const std::string &text)
{
    return QString::fromStdString(text);
}

// A register is always read as a whole, with its own size.
MemoryRange rangeOf(const VariableNode &node, std::uint32_t size)
{
    return node.registerSize == 0
        ? MemoryRange{node.address, size}
        : MemoryRange{node.registerAddress, node.registerSize, std::min(node.registerSize, 4u)};
}

constexpr double Nan = std::numeric_limits<double>::quiet_NaN();

// Names in the saved rows
constexpr QLatin1String ExpressionKey("expression");
constexpr QLatin1String NameKey("name");
constexpr QLatin1String PathKey("path");
constexpr QLatin1String FunctionKey("function");
constexpr QLatin1String FileKey("file");
constexpr QLatin1String StateKey("state");
constexpr QLatin1String FormatKey("format");
constexpr QLatin1String PlotKey("plot");
constexpr QLatin1String ColorKey("color");
constexpr QLatin1String ColorChosenKey("colorChosen");
constexpr QLatin1String LineKey("line");
constexpr QLatin1String MarkerKey("marker");
constexpr QLatin1String ChildrenKey("children");
constexpr QLatin1String RowKey("row");
constexpr QLatin1String GroupKey("group");
constexpr QLatin1String ReadKey("read");

} // namespace

struct WatchTreeModel::Calculation
{
    QString source;
    Expression expression;
    std::vector<VariableNode> inputs{}; // empty if `problem` is set
    QString problem{};
    std::optional<double> value{}; // NaN if it cannot be read or calculated
};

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
    QJsonObject missingState{}; // while it is not, see stateOf()

    // Set instead if the row was typed: what it shows, for example
    // "object.member". The name can be a different one.
    std::string path{};

    // Set for a calculated row. Such a row is top-level and never `resolved`,
    // because there is no variable behind it.
    std::unique_ptr<Calculation> calculation{};

    bool hasChildren = false; // children were created
    std::vector<std::unique_ptr<Item>> children{};

    std::vector<std::uint8_t> bytes{}; // latest value, empty if none
    bool failed = false;               // the address could not be read
    qint64 changedAt = -1;             // -1: not highlighted

    bool readAllowed = false; // see needsPermission()

    int plotId = -1; // -1: not plotted
    PlotStyle plotStyle{};
    bool plotColorChosen = false; // by the user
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
    const QJsonArray rows = saveRows(); // needs the old symbols
    m_symbols = std::move(symbols);
    buildRows(rows);
    endResetModel();
    emit plotsChanged();
}

QJsonArray WatchTreeModel::saveRows() const
{
    QJsonArray rows;
    for (const std::unique_ptr<Item> &root : m_roots) {
        QJsonObject row;
        if (root->calculation) {
            row[ExpressionKey] = root->calculation->source;
        } else {
            row[NameKey] = fromStd(root->node.name);
            if (!root->path.empty()) {
                row[PathKey] = fromStd(root->path);
            } else {
                row[FunctionKey] = fromStd(root->function);
                row[FileKey] = fromStd(root->file);
            }
        }
        row[StateKey] = stateOf(*root);
        rows.append(row);
    }
    return rows;
}

std::map<int, int> WatchTreeModel::restoreRows(const QJsonArray &rows)
{
    // New ids, because the saved ones may be in use.
    std::map<int, int> ids;
    const auto renumber = [&](const auto &self, QJsonObject state) -> QJsonObject {
        if (state.contains(PlotKey)) {
            const auto [entry, isNew] = ids.try_emplace(state[PlotKey].toInt(), m_nextPlotId);
            m_nextPlotId += isNew;
            state[PlotKey] = entry->second;
        }
        if (state.contains(ChildrenKey)) {
            QJsonArray children;
            for (const QJsonValue &child : state[ChildrenKey].toArray()) {
                children.append(self(self, child.toObject()));
            }
            state[ChildrenKey] = children;
        }
        return state;
    };
    QJsonArray renumbered;
    for (const QJsonValue &value : rows) {
        QJsonObject row = value.toObject();
        row[StateKey] = renumber(renumber, row[StateKey].toObject());
        renumbered.append(row);
    }
    beginResetModel();
    buildRows(renumbered);
    endResetModel();
    emit plotsChanged();
    return ids;
}

void WatchTreeModel::buildRows(const QJsonArray &rows)
{
    m_visible.clear();
    m_highlighted.clear();
    m_roots.clear();
    for (const QJsonValue &value : rows) {
        const QJsonObject row = value.toObject();
        auto root = std::make_unique<Item>();
        if (row.contains(ExpressionKey)) {
            auto calculation = std::make_unique<Calculation>();
            if (!parseCalculation(row[ExpressionKey].toString(), *calculation).isEmpty()) {
                continue; // only if the saved text was changed by hand
            }
            resolveCalculation(*calculation);
            root->resolved = false;
            root->node.name = calculation->expression.name();
            root->calculation = std::move(calculation);
        } else {
            root->node.name = row[NameKey].toString().toStdString();
            root->path = row[PathKey].toString().toStdString();
            if (!root->path.empty()) {
                resolvePath(*root);
            } else {
                root->function = row[FunctionKey].toString().toStdString();
                root->file = row[FileKey].toString().toStdString();
                const std::vector<Variable> &variables = m_symbols->variables();
                const auto match = std::find_if(
                    variables.begin(), variables.end(), [&](const Variable &variable) {
                        return variable.node.name == root->node.name
                            && variable.function == root->function && variable.file == root->file;
                    });
                resolve(*root, match != variables.end() ? &*match : nullptr);
            }
        }
        applyState(*root, row[StateKey].toObject());
        m_roots.push_back(std::move(root));
    }
    renumberRoots();
    collectPlotted();
}

void WatchTreeModel::clear()
{
    beginResetModel();
    m_visible.clear();
    m_highlighted.clear();
    m_roots.clear();
    renumberRoots();
    m_plotted.clear();
    endResetModel();
    emit plotsChanged();
}

void WatchTreeModel::showAddRow()
{
    if (m_addRow) {
        return;
    }
    const int row = static_cast<int>(m_roots.size());
    beginInsertRows({}, row, row);
    m_addRow = std::make_unique<Item>();
    m_addRow->row = row;
    m_addRow->resolved = false;
    endInsertRows();
}

QModelIndex WatchTreeModel::addRowIndex() const
{
    return m_addRow ? indexOf(*m_addRow, NameColumn) : QModelIndex();
}

bool WatchTreeModel::isAddRow(const QModelIndex &index) const
{
    return m_addRow && index.internalPointer() == m_addRow.get();
}

QModelIndex WatchTreeModel::appendRoot(std::unique_ptr<Item> root)
{
    const int row = static_cast<int>(m_roots.size());
    beginInsertRows({}, row, row);
    m_roots.push_back(std::move(root));
    renumberRoots();
    endInsertRows();
    return index(row, NameColumn);
}

void WatchTreeModel::renumberRoots()
{
    for (std::size_t i = 0; i < m_roots.size(); ++i) {
        m_roots[i]->row = static_cast<int>(i);
    }
    if (m_addRow) {
        m_addRow->row = static_cast<int>(m_roots.size());
    }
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

NumberFormat WatchTreeModel::defaultFormat(const Item &item) const
{
    if (!item.calculation && !item.isGroup
        && (typeOf(item).kind == TypeKind::Pointer || typeOf(item).isRegister)) {
        return NumberFormat::Hex;
    }
    if (item.parent && typeOf(*item.parent).isRegister) {
        return NumberFormat::Dec;
    }
    return item.parent ? item.parent->format : NumberFormat::Dec;
}

QJsonObject WatchTreeModel::stateOf(const Item &item) const
{
    if (!item.resolved && !item.calculation && !item.parent) {
        return item.missingState;
    }
    QJsonObject state;
    if (item.format != defaultFormat(item)) {
        state[FormatKey] = static_cast<int>(item.format);
    }
    if (item.readAllowed) {
        state[ReadKey] = true;
    }
    if (item.plotId >= 0) {
        state[PlotKey] = item.plotId;
    }
    if (item.plotId >= 0 || item.plotColorChosen) {
        state[ColorKey] = item.plotStyle.color.name();
        state[ColorChosenKey] = item.plotColorChosen;
    }
    if (item.plotStyle.line != PlotStyle::Line::Solid) {
        state[LineKey] = static_cast<int>(item.plotStyle.line);
    }
    if (item.plotStyle.marker != PlotStyle::Marker::None) {
        state[MarkerKey] = static_cast<int>(item.plotStyle.marker);
    }
    QJsonArray children;
    for (const std::unique_ptr<Item> &child : item.children) {
        QJsonObject childState = stateOf(*child);
        if (!childState.isEmpty()) {
            childState[NameKey] = fromStd(child->node.name);
            childState[RowKey] = child->row;
            if (child->isGroup) {
                childState[GroupKey] = static_cast<qint64>(child->firstElement);
            }
            children.append(childState);
        }
    }
    if (!children.isEmpty()) {
        state[ChildrenKey] = children;
    }
    return state;
}

void WatchTreeModel::applyState(Item &item, const QJsonObject &state) const
{
    if (!item.resolved && !item.calculation) {
        item.missingState = state; // for a later build that has it again
        return;
    }
    // The numbers may come from a file.
    const auto number = [&](QLatin1String key, int highest) {
        return std::clamp(state[key].toInt(), 0, highest);
    };
    if (state.contains(FormatKey)) {
        item.format = static_cast<NumberFormat>(number(FormatKey, 2));
    }
    item.readAllowed = state[ReadKey].toBool();
    item.plotId = state[PlotKey].toInt(-1);
    if (const QColor color(state[ColorKey].toString()); color.isValid()) {
        item.plotStyle.color = color;
        item.plotColorChosen = state[ColorChosenKey].toBool();
    }
    item.plotStyle.line = static_cast<PlotStyle::Line>(number(LineKey, 2));
    item.plotStyle.marker = static_cast<PlotStyle::Marker>(number(MarkerKey, 3));

    const QJsonArray children = state[ChildrenKey].toArray();
    if (children.isEmpty()) {
        return;
    }
    createChildren(item);
    for (const QJsonValue &value : children) {
        const QJsonObject childState = value.toObject();
        const std::string name = childState[NameKey].toString().toStdString();
        const auto matches = [&](const std::unique_ptr<Item> &child) {
            return child->node.name == name && child->isGroup == childState.contains(GroupKey)
                && (!child->isGroup
                    || child->firstElement == childState[GroupKey].toInteger());
        };
        // Members without a name are told apart by their row.
        const auto row = static_cast<std::size_t>(childState[RowKey].toInt());
        if (row < item.children.size() && matches(item.children[row])) {
            applyState(*item.children[row], childState);
        } else if (const auto match
                   = std::find_if(item.children.begin(), item.children.end(), matches);
                   match != item.children.end()) {
            applyState(**match, childState);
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
    auto root = std::make_unique<Item>();
    root->function = variable.function;
    root->file = variable.file;
    resolve(*root, &variable);
    return appendRoot(std::move(root));
}

QModelIndex WatchTreeModel::addExpression(const QString &source)
{
    // Not as a whole: reading all registers of a serial port, for example, would
    // take received bytes away from the program.
    QString peripheral = source.trimmed();
    if (peripheral.endsWith(QLatin1Char('.'))) {
        peripheral.chop(1);
    }
    if (m_symbols && !m_symbols->findPath(peripheral.toStdString())) {
        if (const VariableNode *example = m_symbols->firstRegisterOf(peripheral.toStdString())) {
            emit expressionRejected(tr("%1 is a peripheral. Add one of its registers, such as %2.")
                                        .arg(peripheral, fromStd(example->name)));
            return {};
        }
    }

    auto calculation = std::make_unique<Calculation>();
    QString reason = parseCalculation(source, *calculation);
    if (reason.isEmpty()) {
        if (const auto path = calculation->expression.singleVariable()) {
            const bool hasName = calculation->source.contains(QLatin1Char('='));
            return addPath(*path, hasName ? calculation->expression.name() : *path);
        }
        if (!resolveCalculation(*calculation)) {
            reason = calculation->problem;
        }
    }
    if (!reason.isEmpty()) {
        emit expressionRejected(reason);
        return {};
    }

    auto root = std::make_unique<Item>();
    root->resolved = false;
    root->node.name = calculation->expression.name();
    root->calculation = std::move(calculation);
    return appendRoot(std::move(root));
}

QModelIndex WatchTreeModel::addPath(const std::string &path, const std::string &name)
{
    const std::optional<VariableNode> node = m_symbols->findPath(path);
    if (!node) {
        emit expressionRejected(tr("%1 not found").arg(fromStd(path)));
        return {};
    }
    if (m_symbols->type(node->type).isRegister && node->name != path) {
        return addPath(node->name, name == path ? node->name : name); // as the vendor writes it
    }
    if (const Variable *variable = m_symbols->findVariable(path); variable && name == path) {
        return addVariable(*variable); // the same as choosing it in the list
    }
    for (const std::unique_ptr<Item> &root : m_roots) {
        if (root->path == path && root->node.name == name) {
            return indexOf(*root, NameColumn);
        }
    }
    auto root = std::make_unique<Item>();
    root->node.name = name;
    root->path = path;
    resolvePath(*root);
    return appendRoot(std::move(root));
}

void WatchTreeModel::resolvePath(Item &root) const
{
    const std::optional<VariableNode> node = m_symbols->findPath(root.path);
    root.resolved = node.has_value();
    if (!node) {
        return;
    }
    const std::string name = std::move(root.node.name);
    root.node = *node;
    root.node.name = name;
    const Variable *variable
        = m_symbols->findVariable(root.path.substr(0, root.path.find_first_of(".[")));
    // A wrong bit in a register can start a motor, so registers are only read.
    root.writable = variable && variable->writable;
    if (typeOf(root).kind == TypeKind::Pointer || typeOf(root).isRegister) {
        root.format = NumberFormat::Hex;
    }
}

bool WatchTreeModel::changeExpression(Item &item, const QString &source)
{
    auto calculation = std::make_unique<Calculation>();
    QString reason = parseCalculation(source, *calculation);
    if (reason.isEmpty() && !resolveCalculation(*calculation)) {
        reason = calculation->problem;
    }
    if (!reason.isEmpty()) {
        emit expressionRejected(reason);
        return false;
    }
    item.node.name = calculation->expression.name();
    if (const auto path = calculation->expression.singleVariable()) {
        // Now an ordinary row. It is a number, so no rows appear below it.
        item.calculation.reset();
        item.path = *path;
        resolvePath(item);
    } else {
        item.calculation = std::move(calculation);
    }
    emit dataChanged(indexOf(item, NameColumn), indexOf(item, PlotColumn));
    emit plotsChanged(); // the name of the line
    emit readsChanged();
    return true;
}

QString WatchTreeModel::parseCalculation(const QString &source, Calculation &calculation) const
{
    if (!m_symbols) {
        return tr("Open an ELF file first.");
    }
    calculation.source = source.trimmed();
    auto parsed = Expression::parse(calculation.source.toStdString());
    if (const auto *error = std::get_if<ExpressionError>(&parsed)) {
        const QString text = fromStd(error->text);
        switch (error->kind) {
        case ExpressionError::Kind::Syntax:
            return text.isEmpty() ? tr("The expression is not complete.")
                                  : tr("The expression is not valid at \"%1\".").arg(text);
        case ExpressionError::Kind::UnknownFunction: {
            QStringList names;
            for (const std::string &name : Expression::functionNames()) {
                names.append(fromStd(name));
            }
            return tr("There is no function \"%1\". Available: %2.")
                .arg(text, names.join(QLatin1String(", ")));
        }
        case ExpressionError::Kind::ArgumentCount:
            return tr("Wrong number of values for \"%1\".").arg(text);
        }
    }
    calculation.expression = std::get<Expression>(std::move(parsed));
    return {};
}

bool WatchTreeModel::resolveCalculation(Calculation &calculation) const
{
    calculation.inputs.clear();
    calculation.problem.clear();
    for (const std::string &path : calculation.expression.variables()) {
        const std::optional<VariableNode> node = m_symbols->findPath(path);
        if (!node) {
            calculation.problem = tr("%1 not found").arg(fromStd(path));
        } else if (!isNumeric(m_symbols->type(node->type))) {
            calculation.problem = tr("%1 is not a number").arg(fromStd(path));
        } else if (!registerProblem(*node, false).isEmpty()) {
            calculation.problem = tr("%1 cannot be used, reading it changes it").arg(fromStd(path));
        } else {
            calculation.inputs.push_back(*node);
            continue;
        }
        calculation.inputs.clear();
        return false;
    }
    return true;
}

bool WatchTreeModel::isExpression(const QModelIndex &index) const
{
    const Item *item = itemAt(index);
    return item && item->calculation;
}

QString WatchTreeModel::expressionName(const QModelIndex &index) const
{
    const Item *item = itemAt(index);
    if (!item || item->isGroup) {
        return {};
    }
    if (item->calculation) {
        return item->calculation->source;
    }
    // The name of a typed row may not exist in the program.
    const Item *root = item;
    while (root->parent) {
        root = root->parent;
    }
    QString name = plotName(*item);
    return root->path.empty() ? name : name.replace(0, fromStd(root->node.name).size(), fromStd(root->path));
}

bool WatchTreeModel::hasReadableValue(const Item &item) const
{
    return item.calculation ? item.calculation->problem.isEmpty()
                            : isText(item) || (isLeaf(item) && registerProblem(item).isEmpty());
}

void WatchTreeModel::appendRanges(const Item &item, std::vector<MemoryRange> &ranges) const
{
    if (!item.calculation) {
        ranges.push_back(rangeOf(item.node, readSize(item)));
        return;
    }
    for (const VariableNode &input : item.calculation->inputs) {
        ranges.push_back(rangeOf(input, valueSize(m_symbols->type(input.type), input)));
    }
}

std::optional<double> WatchTreeModel::numberFrom(const std::vector<MemoryBlock> &blocks,
                                                 const VariableNode &node) const
{
    const TypeInfo &type = m_symbols->type(node.type);
    const std::uint32_t size = valueSize(type, node);
    std::uint32_t offset = 0;
    const MemoryBlock *block = findBlock(blocks, {node.address, size}, offset);
    if (!block) {
        return std::nullopt; // the snapshot was taken before the row was needed
    }
    if (block->status != ProbeStatus::Ok) {
        return Nan;
    }
    return numericValue(type, node, std::span(block->bytes).subspan(offset, size)).value_or(Nan);
}

std::optional<double> WatchTreeModel::numberFrom(const std::vector<MemoryBlock> &blocks,
                                                 const Item &item) const
{
    if (!item.calculation) {
        return numberFrom(blocks, item.node);
    }
    if (!item.calculation->problem.isEmpty()) {
        return Nan;
    }
    std::vector<double> values;
    bool failed = false;
    for (const VariableNode &input : item.calculation->inputs) {
        const std::optional<double> value = numberFrom(blocks, input);
        if (!value) {
            return std::nullopt;
        }
        // Checked here, because min() and max() ignore a NaN.
        failed = failed || std::isnan(*value);
        values.push_back(*value);
    }
    return failed ? Nan : item.calculation->expression.evaluate(values);
}

void WatchTreeModel::removeVariables(const QModelIndexList &indexes)
{
    QList<int> rows;
    for (const QModelIndex &index : indexes) {
        if (isAddRow(index)) {
            continue;
        }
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
        renumberRoots();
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
        if (item && hasReadableValue(*item)) {
            m_visible.push_back(item);
            appendRanges(*item, ranges);
        }
    }
    const std::vector<MemoryRange> plotted = plottedRanges();
    ranges.insert(ranges.end(), plotted.begin(), plotted.end());
    return ranges;
}

std::vector<MemoryRange> WatchTreeModel::plottedRanges() const
{
    std::vector<MemoryRange> ranges;
    for (const Item *item : m_plotted) {
        appendRanges(*item, ranges);
    }
    return ranges;
}

void WatchTreeModel::applySnapshot(const std::vector<MemoryBlock> &blocks)
{
    const qint64 now = m_clock.elapsed();
    for (Item *item : m_visible) {
        if (item->calculation) {
            updateCalculation(*item, blocks, now);
            continue;
        }
        const std::uint32_t size = readSize(*item);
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
            highlight(*item, now);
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

void WatchTreeModel::updateCalculation(Item &item, const std::vector<MemoryBlock> &blocks,
                                       qint64 now)
{
    std::optional<double> &old = item.calculation->value;
    const std::optional<double> value = numberFrom(blocks, item);
    if (!value || (old && (*old == *value || (std::isnan(*old) && std::isnan(*value))))) {
        return;
    }
    if (old) {
        highlight(item, now);
    }
    old = value;
    const QModelIndex changed = indexOf(item, ValueColumn);
    emit dataChanged(changed, changed);
}

void WatchTreeModel::highlight(Item &item, qint64 now)
{
    if (item.changedAt < 0) {
        m_highlighted.push_back(&item);
    }
    item.changedAt = now;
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
    if (item.plotId >= 0
        && (item.calculation
            || (isLeaf(item) && hasReadableValue(item) && isNumeric(typeOf(item))))) {
        m_plotted.push_back(&item);
    }
    for (const std::unique_ptr<Item> &child : item.children) {
        collectPlotted(*child);
    }
}

bool WatchTreeModel::isPlottable(const QModelIndex &index) const
{
    const Item *item = itemAt(index);
    return item
        && (item->calculation
            || (isLeaf(*item) && hasReadableValue(*item) && isNumeric(typeOf(*item))));
}

QString WatchTreeModel::registerProblem(const VariableNode &node, bool isAllowed) const
{
    if (node.registerSize == 0) {
        return {};
    }
    const TypeInfo &type = m_symbols->type(node.registerType);
    if (type.isWriteOnly) {
        return tr("<can only be written>");
    }
    return type.hasReadEffect && !isAllowed ? tr("<reading changes it>") : QString();
}

QString WatchTreeModel::registerProblem(const Item &item) const
{
    // The fields are read together with their register.
    const bool isAllowed = item.readAllowed || (item.parent && item.parent->readAllowed);
    return item.resolved ? registerProblem(item.node, isAllowed) : QString();
}

bool WatchTreeModel::needsPermission(const QModelIndex &index) const
{
    const Item *item = itemAt(index);
    return item && !item->calculation && !registerProblem(*item).isEmpty()
        && registerProblem(item->node, true).isEmpty();
}

void WatchTreeModel::allowReading(const QModelIndex &index)
{
    if (!needsPermission(index)) {
        return;
    }
    Item *item = itemAt(index);
    if (item->parent) {
        item = item->parent;
    }
    item->readAllowed = true;
    emit dataChanged(indexOf(*item, NameColumn), indexOf(*item, PlotColumn));
    emit readsChanged();
}

void WatchTreeModel::setPlotted(const QModelIndex &index, bool plotted)
{
    Item *item = itemAt(index);
    if (!isPlottable(index) || plotted == (item->plotId >= 0)) {
        return;
    }
    item->plotId = -1;
    if (plotted) {
        if (!item->plotColorChosen) {
            // The first color that is free, or the least used one.
            const auto uses = [this](const QColor &color) {
                return std::count_if(m_plotted.begin(), m_plotted.end(), [&](const Item *other) {
                    return other->plotStyle.color == color;
                });
            };
            const std::vector<QColor> &colors = theme::plotColors();
            item->plotStyle.color = *std::min_element(
                colors.begin(), colors.end(),
                [&](const QColor &a, const QColor &b) { return uses(a) < uses(b); });
        }
        item->plotId = m_nextPlotId++;
    }
    collectPlotted();
    const QModelIndex changed = indexOf(*item, PlotColumn);
    emit dataChanged(changed, changed);
    emit plotsChanged();
}

std::optional<PlotStyle> WatchTreeModel::plotStyle(const QModelIndex &index) const
{
    const Item *item = itemAt(index);
    return item && item->plotId >= 0 ? std::optional(item->plotStyle) : std::nullopt;
}

void WatchTreeModel::setPlotStyle(const QModelIndex &index, const PlotStyle &style)
{
    if (!plotStyle(index)) {
        return;
    }
    Item *item = itemAt(index);
    item->plotColorChosen |= style.color != item->plotStyle.color;
    item->plotStyle = style;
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
        series.push_back({item->plotId, plotName(*item), item->plotStyle});
    }
    return series;
}

std::vector<PlotSample> WatchTreeModel::plotSamples(const std::vector<MemoryBlock> &blocks) const
{
    std::vector<PlotSample> samples;
    for (const Item *item : m_plotted) {
        if (const std::optional<double> value = numberFrom(blocks, *item)) {
            samples.push_back({item->plotId, *value});
        }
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

bool WatchTreeModel::isText(const Item &item) const
{
    if (!item.resolved || item.isGroup || item.calculation) {
        return false;
    }
    const TypeInfo &type = typeOf(item);
    return type.kind == TypeKind::Array && type.elementCount > 0
        && m_symbols->type(type.elementType).isCharacter;
}

std::uint32_t WatchTreeModel::readSize(const Item &item) const
{
    return isText(item) ? std::min(typeOf(item).elementCount, MaxTextSize)
                        : valueSize(typeOf(item), item.node);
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
            child->format = defaultFormat(*child);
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
        const bool isLast = static_cast<std::size_t>(row) == m_roots.size();
        return createIndex(row, column, isLast ? m_addRow.get() : m_roots[row].get());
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
        return static_cast<int>(m_roots.size()) + (m_addRow ? 1 : 0);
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
    if (item.calculation) {
        const Calculation &calculation = *item.calculation;
        if (!calculation.problem.isEmpty()) {
            return QLatin1Char('<') + calculation.problem + QLatin1Char('>');
        }
        if (!calculation.value) {
            return {};
        }
        // Ten digits hide the rounding of binary fractions, as in 0.1 + 0.2.
        return std::isfinite(*calculation.value) ? QString::number(*calculation.value, 'g', 10)
                                                 : tr("<no result>");
    }
    if (!item.resolved) {
        return tr("<not in this build>");
    }
    const TypeInfo &type = typeOf(item);
    if (isText(item) && item.failed) {
        return tr("<cannot read>");
    }
    if (isText(item) && !item.bytes.empty()) {
        return fromStd(formatText(item.bytes, type.elementCount > MaxTextSize));
    }
    if (type.kind == TypeKind::Array) {
        return item.isGroup ? QString() : QStringLiteral("[%1]").arg(type.elementCount);
    }
    if (!isLeaf(item)) {
        return QStringLiteral("{...}");
    }
    if (const QString problem = registerProblem(item); !problem.isEmpty()) {
        return problem;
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
    if (isAddRow(index)) {
        if (index.column() != NameColumn) {
            return {};
        }
        switch (role) {
        case Qt::DisplayRole:
            return m_draft.isEmpty() ? tr("+ Add expression") : m_draft;
        case Qt::EditRole:
            return m_draft;
        case Qt::ForegroundRole:
            return theme::DimText;
        case Qt::ToolTipRole: {
            QStringList functions;
            for (const std::string &name : Expression::functionNames()) {
                functions.append(fromStd(name));
            }
            return tr("Calculate with variables, for example  error = target - speed\n"
                      "Available: + - * / ( ) %1")
                .arg(functions.join(QLatin1Char(' ')));
        }
        default:
            return {};
        }
    }
    const Item &item = *itemAt(index);
    const bool hasValue = item.calculation ? item.calculation->value.has_value()
                                           : hasReadableValue(item) && !item.bytes.empty();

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
            if (item.calculation) {
                return tr("expression");
            }
            if (!item.resolved || item.isGroup) {
                return {};
            }
            const QString name = fromStd(typeOf(item).name);
            if (item.node.registerSize != 0 && !typeOf(item).isRegister) {
                const std::uint32_t first
                    = (item.node.address - item.node.registerAddress) * 8 + item.node.bitOffset;
                return item.node.bitSize == 1
                    ? tr("bit %1").arg(first)
                    : tr("bits %1 to %2").arg(first + item.node.bitSize - 1).arg(first);
            }
            return item.node.bitSize ? QStringLiteral("%1 : %2").arg(name).arg(item.node.bitSize)
                                     : name;
        }
        case AddressColumn: {
            if (!item.resolved) {
                return {};
            }
            // The bits of a register do not have addresses of their own.
            std::uint32_t address
                = item.node.registerSize ? item.node.registerAddress : item.node.address;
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
        if (index.column() == NameColumn && item.calculation) {
            return item.calculation->source;
        }
        if (index.column() == ValueColumn && hasValue) {
            // "NAME (3)" is shown for an enum and "65 'A'" for a character; the
            // first part alone can be typed.
            const QString text = valueText(item);
            const auto rest = text.indexOf(
                typeOf(item).isCharacter ? QLatin1String(" '") : QLatin1String(" ("));
            return rest < 0 ? text : text.left(rest);
        }
        return {};
    case Qt::CheckStateRole:
        if (index.column() == PlotColumn && isPlottable(index)) {
            return item.plotId >= 0 ? Qt::Checked : Qt::Unchecked;
        }
        return {};
    case Qt::DecorationRole:
        return index.column() == PlotColumn && item.plotId >= 0
            ? QVariant(plotstyle::samplePixmap(item.plotStyle, true))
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
        if (index.column() == PlotColumn && item.plotId >= 0) {
            return tr("Click the line to choose its color, style and marker");
        }
        if (item.calculation) {
            return index.column() == ValueColumn ? tr("Calculated, cannot be changed")
                                                 : item.calculation->source;
        }
        if (index.column() == ValueColumn && item.resolved && item.node.registerSize != 0) {
            return needsPermission(index)
                ? tr("Reading this register changes it. The menu allows reading it anyway.")
                : tr("Registers are shown, but not changed");
        }
        if (index.column() == ValueColumn && hasReadableValue(item) && !item.writable) {
            return tr("In Flash, read-only");
        }
        return item.parent ? QVariant() : QVariant(fromStd(item.path.empty() ? item.file : item.path));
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
    if (isAddRow(index)) {
        // Not selectable: it cannot be removed or plotted.
        result &= ~Qt::ItemIsSelectable;
        return index.column() == NameColumn ? result | Qt::ItemIsEditable : result;
    }
    const Item &item = *itemAt(index);
    if (item.calculation && index.column() == NameColumn) {
        return result | Qt::ItemIsEditable;
    }
    if (!isLeaf(item) && !item.calculation) {
        return result;
    }
    if (index.column() == PlotColumn) {
        return isPlottable(index) ? result | Qt::ItemIsUserCheckable : result;
    }
    if (item.calculation) {
        return result; // calculated, so there is nothing to write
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
    if (isAddRow(index)) {
        const QString text = value.toString().trimmed();
        const bool added = !text.isEmpty() && addExpression(text).isValid();
        m_draft = added ? QString() : text;
        const QModelIndex row = addRowIndex();
        emit dataChanged(row, row);
        return added || text.isEmpty();
    }
    Item &item = *itemAt(index);
    if (item.calculation) {
        return changeExpression(item, value.toString());
    }
    const auto write = parseValue(typeOf(item), item.node, value.toString().toStdString());
    if (!write) {
        emit inputRejected(value.toString(), fromStd(typeOf(item).name));
        return false;
    }
    // The next snapshot shows what the target really holds.
    const QString newValue
        = fromStd(formatValue(typeOf(item), item.node, write->bytes, item.format));
    emit writeRequested(*write, QStringLiteral("%1: %2 -> %3")
                                    .arg(plotName(item), valueText(item), newValue));
    return true;
}
