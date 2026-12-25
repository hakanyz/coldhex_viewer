#include "worker/SvdReader.h"

#include <QStringList>
#include <QXmlStreamReader>

#include <algorithm>
#include <cctype>
#include <memory>
#include <optional>

namespace {

// Far above any real chip; stops a damaged file from filling the memory.
constexpr int MaxDepth = 24;
constexpr std::size_t MaxRegisters = 200'000;
constexpr quint64 MaxDim = 4096;

struct Element
{
    QString tag{};
    QString text{};
    QString derivedFrom{};
    std::vector<std::shared_ptr<const Element>> children{};

    const Element *child(QLatin1String name) const
    {
        for (const auto &item : children) {
            if (item->tag == name) {
                return item.get();
            }
        }
        return nullptr;
    }
    QString value(QLatin1String name) const
    {
        const Element *item = child(name);
        return item ? item->text : QString();
    }
};
using ElementPtr = std::shared_ptr<const Element>;

ElementPtr readElement(QXmlStreamReader &xml, int depth)
{
    auto element = std::make_shared<Element>();
    element->tag = xml.name().toString();
    element->derivedFrom = xml.attributes().value(QLatin1String("derivedFrom")).toString();
    while (!xml.atEnd()) {
        switch (xml.readNext()) {
        case QXmlStreamReader::StartElement:
            if (depth >= MaxDepth) {
                xml.raiseError(QStringLiteral("nested too deeply"));
                break;
            }
            element->children.push_back(readElement(xml, depth + 1));
            break;
        case QXmlStreamReader::Characters:
            element->text += xml.text();
            break;
        case QXmlStreamReader::EndElement:
            element->text = element->text.simplified();
            return element;
        default:
            break;
        }
    }
    return element;
}

// Decimal, 0x, and binary with # or 0b. "x" in a binary number means "any".
std::optional<quint64> number(QString text)
{
    bool ok = false;
    quint64 value = 0;
    text = text.trimmed().toLower();
    if (text.startsWith(QLatin1String("0x"))) {
        value = text.mid(2).toULongLong(&ok, 16);
    } else if (text.startsWith(QLatin1Char('#')) || text.startsWith(QLatin1String("0b"))) {
        text = text.mid(text.startsWith(QLatin1Char('#')) ? 1 : 2);
        value = text.replace(QLatin1Char('x'), QLatin1Char('0')).toULongLong(&ok, 2);
    } else {
        value = text.toULongLong(&ok, 10);
    }
    return ok ? std::optional(value) : std::nullopt;
}

std::optional<quint64> number(const Element &element, const char *name)
{
    return number(element.value(QLatin1String(name)));
}

// What a register inherits from the levels above it.
struct Defaults
{
    quint64 bits = 32;
    QString access{};

    Defaults with(const Element &element) const
    {
        Defaults result = *this;
        result.bits = number(element, "size").value_or(bits);
        const QString own = element.value(QLatin1String("access"));
        result.access = own.isEmpty() ? access : own;
        return result;
    }
};

struct Copy
{
    QString name;
    quint64 offset = 0;
};

// One element with "dim" stands for several ones.
std::vector<Copy> copiesOf(const Element &element)
{
    const QString name = element.value(QLatin1String("name"));
    const quint64 count = number(element, "dim").value_or(0);
    const quint64 step = number(element, "dimIncrement").value_or(0);
    if (count == 0 || count > MaxDim || !name.contains(QLatin1String("%s"))) {
        return {{name, 0}};
    }
    QStringList indexes;
    const QString list = element.value(QLatin1String("dimIndex"));
    if (const qsizetype dash = list.indexOf(QLatin1Char('-'));
        dash > 0 && !list.contains(QLatin1Char(','))) {
        const QString first = list.left(dash).trimmed();
        const QString last = list.mid(dash + 1).trimmed();
        bool isNumber = false;
        const int start = first.toInt(&isNumber);
        for (quint64 i = 0; i < count; ++i) {
            if (isNumber) {
                indexes.append(QString::number(start + static_cast<int>(i)));
            } else if (first.size() == 1 && last.size() == 1) {
                indexes.append(QChar(first[0].unicode() + static_cast<int>(i)));
            }
        }
    } else if (!list.isEmpty()) {
        indexes = list.split(QLatin1Char(','));
    }
    std::vector<Copy> copies;
    for (quint64 i = 0; i < count; ++i) {
        const QString index = i < static_cast<quint64>(indexes.size())
            ? indexes[static_cast<qsizetype>(i)].trimmed()
            : QString::number(i);
        copies.push_back({QString(name).replace(QLatin1String("%s"), index), i * step});
    }
    return copies;
}

class Reader
{
public:
    std::vector<Peripheral> read(const ElementPtr &device);

private:
    using Scope = std::vector<ElementPtr>; // the elements beside the one to resolve

    // The element together with everything it derives from.
    ElementPtr resolve(const ElementPtr &element, const Scope &scope, int depth = 0) const;
    ElementPtr find(const QString &path, const QString &tag, const Scope &scope) const;
    void readRegisters(const ElementPtr &parent, const Scope &scope, const QString &prefix,
                       quint64 address, const Defaults &defaults, Peripheral &peripheral,
                       int depth);
    std::vector<RegisterField> readFields(const Element &reg, quint64 bits, bool &hasReadEffect);

    Scope m_peripherals;
    std::size_t m_registerCount = 0;
};

ElementPtr Reader::find(const QString &path, const QString &tag, const Scope &scope) const
{
    const auto named = [&](const Scope &elements, const QString &name,
                           const QString &wanted) -> ElementPtr {
        for (const ElementPtr &item : elements) {
            if (item->tag == wanted && item->value(QLatin1String("name")) == name) {
                return item;
            }
        }
        return nullptr;
    };
    if (const ElementPtr near = named(scope, path, tag)) {
        return near;
    }
    // "PERIPHERAL.CLUSTER.REGISTER.FIELD"
    QStringList parts = path.split(QLatin1Char('.'));
    ElementPtr element = named(m_peripherals, parts.takeFirst(), QStringLiteral("peripheral"));
    while (element && !parts.isEmpty()) {
        Scope inside = element->children;
        for (const ElementPtr &item : element->children) {
            if (item->tag == QLatin1String("registers") || item->tag == QLatin1String("fields")) {
                inside.insert(inside.end(), item->children.begin(), item->children.end());
            }
        }
        const QString name = parts.takeFirst();
        ElementPtr next;
        for (const char *wanted : {"register", "cluster", "field", "enumeratedValues"}) {
            next = next ? next : named(inside, name, QLatin1String(wanted));
        }
        element = next;
    }
    return element && element->tag == tag ? element : nullptr;
}

ElementPtr Reader::resolve(const ElementPtr &element, const Scope &scope, int depth) const
{
    if (element->derivedFrom.isEmpty() || depth >= MaxDepth) {
        return element;
    }
    ElementPtr base = find(element->derivedFrom, element->tag, scope);
    if (!base || base == element) {
        return element;
    }
    base = resolve(base, scope, depth + 1);
    auto result = std::make_shared<Element>(*element);
    for (const ElementPtr &item : base->children) {
        // Compared with the element itself: a tag can occur several times.
        const QByteArray tag = item->tag.toLatin1();
        const Element *own = element->child(QLatin1String(tag));
        const bool isCopy = item->tag.startsWith(QLatin1String("dim"));
        if (!own && !isCopy) {
            result->children.push_back(item);
        } else if (item->tag == QLatin1String("registers")) {
            // The registers of both; the own ones replace those with their name.
            auto registers = std::make_shared<Element>(*own);
            for (const ElementPtr &reg : item->children) {
                const QString name = reg->value(QLatin1String("name"));
                if (std::none_of(own->children.begin(), own->children.end(), [&](const auto &o) {
                        return o->value(QLatin1String("name")) == name;
                    })) {
                    registers->children.push_back(reg);
                }
            }
            std::replace_if(
                result->children.begin(), result->children.end(),
                [&](const ElementPtr &child) { return child.get() == own; }, registers);
        }
    }
    return result;
}

std::vector<RegisterField> Reader::readFields(const Element &reg, quint64 bits,
                                              bool &hasReadEffect)
{
    std::vector<RegisterField> result;
    const Element *fields = reg.child(QLatin1String("fields"));
    if (!fields) {
        return result;
    }
    for (const ElementPtr &item : fields->children) {
        if (item->tag != QLatin1String("field")) {
            continue;
        }
        const ElementPtr field = resolve(item, fields->children);
        hasReadEffect = hasReadEffect || field->child(QLatin1String("readAction"));

        std::optional<quint64> first = number(*field, "bitOffset");
        std::optional<quint64> count = number(*field, "bitWidth");
        if (const auto low = number(*field, "lsb"), high = number(*field, "msb");
            low && high && *high >= *low) {
            first = low;
            count = *high - *low + 1;
        }
        const QString range = field->value(QLatin1String("bitRange")); // "[7:4]"
        if (const qsizetype colon = range.indexOf(QLatin1Char(':')); colon > 1) {
            const auto high = number(range.mid(1, colon - 1));
            const auto low = number(range.mid(colon + 1).chopped(1));
            if (low && high && *high >= *low) {
                first = low;
                count = *high - *low + 1;
            }
        }
        const quint64 width = count.value_or(1);
        if (!first || width == 0 || width > 64) {
            continue;
        }

        std::vector<Enumerator> values;
        for (const ElementPtr &list : field->children) {
            if (list->tag != QLatin1String("enumeratedValues")
                || list->value(QLatin1String("usage")) == QLatin1String("write")) {
                continue;
            }
            Scope beside = field->children;
            for (const ElementPtr &other : fields->children) {
                beside.insert(beside.end(), other->children.begin(), other->children.end());
            }
            const ElementPtr source = resolve(list, beside);
            for (const ElementPtr &entry : source->children) {
                const auto value = number(*entry, "value");
                if (entry->tag == QLatin1String("enumeratedValue") && value) {
                    values.push_back({entry->value(QLatin1String("name")).toStdString(),
                                      static_cast<std::int64_t>(*value)});
                }
            }
        }
        for (const Copy &copy : copiesOf(*field)) {
            const quint64 start = *first + copy.offset;
            if (start < bits && width <= bits - start && !copy.name.isEmpty()) {
                result.push_back({.name = copy.name.toStdString(),
                                  .firstBit = static_cast<std::uint32_t>(start),
                                  .bitCount = static_cast<std::uint32_t>(width),
                                  .values = values});
            }
        }
    }
    std::stable_sort(result.begin(), result.end(),
                     [](const auto &a, const auto &b) { return a.firstBit < b.firstBit; });
    return result;
}

void Reader::readRegisters(const ElementPtr &parent, const Scope &scope, const QString &prefix,
                           quint64 address, const Defaults &defaults, Peripheral &peripheral,
                           int depth)
{
    if (depth >= MaxDepth) {
        return;
    }
    for (const ElementPtr &item : parent->children) {
        const bool isCluster = item->tag == QLatin1String("cluster");
        if (!isCluster && item->tag != QLatin1String("register")) {
            continue;
        }
        const ElementPtr element = resolve(item, scope);
        const Defaults own = defaults.with(*element);
        const quint64 offset = number(*element, "addressOffset").value_or(0);
        for (const Copy &copy : copiesOf(*element)) {
            const quint64 position = address + offset + copy.offset;
            const QString name = prefix + copy.name;
            if (isCluster) {
                readRegisters(element, element->children, name + QLatin1Char('.'), position, own,
                              peripheral, depth + 1);
                continue;
            }
            const quint64 size = own.bits / 8;
            const bool isPossible = (size == 1 || size == 2 || size == 4 || size == 8)
                && own.bits % 8 == 0 && position % std::min<quint64>(size, 4) == 0
                && position + size <= 0x1'0000'0000;
            if (!isPossible || copy.name.isEmpty() || ++m_registerCount > MaxRegisters) {
                continue;
            }
            bool hasReadEffect = element->child(QLatin1String("readAction"));
            std::vector<RegisterField> fields = readFields(*element, own.bits, hasReadEffect);
            peripheral.registers.push_back(
                {.name = name.toStdString(),
                 .description = element->value(QLatin1String("description")).toStdString(),
                 .address = static_cast<std::uint32_t>(position),
                 .size = static_cast<std::uint32_t>(size),
                 .isWriteOnly = own.access.startsWith(QLatin1String("write")),
                 .hasReadEffect = hasReadEffect,
                 .fields = std::move(fields)});
        }
    }
}

std::vector<Peripheral> Reader::read(const ElementPtr &device)
{
    const Element *list = device->child(QLatin1String("peripherals"));
    if (device->tag != QLatin1String("device") || !list) {
        return {};
    }
    m_peripherals = list->children;
    const Defaults defaults = Defaults().with(*device);

    std::vector<Peripheral> result;
    for (const ElementPtr &item : m_peripherals) {
        if (item->tag != QLatin1String("peripheral")) {
            continue;
        }
        const ElementPtr element = resolve(item, m_peripherals);
        const auto base = number(*element, "baseAddress");
        const auto registers
            = std::find_if(element->children.begin(), element->children.end(), [](const auto &c) {
                  return c->tag == QLatin1String("registers");
              });
        if (!base || registers == element->children.end()) {
            continue;
        }
        for (const Copy &copy : copiesOf(*element)) {
            Peripheral peripheral{
                .name = copy.name.toStdString(),
                .description = element->value(QLatin1String("description")).toStdString(),
                .address = static_cast<std::uint32_t>(*base + copy.offset)};
            readRegisters(*registers, (*registers)->children, {}, *base + copy.offset,
                          defaults.with(*element), peripheral, 0);
            std::stable_sort(peripheral.registers.begin(), peripheral.registers.end(),
                             [](const auto &a, const auto &b) { return a.address < b.address; });
            if (!peripheral.name.empty() && !peripheral.registers.empty()) {
                result.push_back(std::move(peripheral));
            }
        }
    }
    std::stable_sort(result.begin(), result.end(),
                     [](const auto &a, const auto &b) { return a.name < b.name; });
    return result;
}

} // namespace

std::vector<Peripheral> readSvd(const QByteArray &xml)
{
    // Some vendors start with empty lines, which XML does not allow.
    qsizetype start = 0;
    while (start < xml.size() && std::isspace(static_cast<unsigned char>(xml[start]))) {
        ++start;
    }
    QXmlStreamReader stream(xml.mid(start));
    if (!stream.readNextStartElement()) {
        return {};
    }
    const ElementPtr device = readElement(stream, 0);
    return stream.hasError() ? std::vector<Peripheral>() : Reader().read(device);
}
