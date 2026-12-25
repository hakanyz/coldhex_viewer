#include "worker/ChipDatabase.h"

#include "worker/SvdReader.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

#include <algorithm>

namespace {

const QByteArray Magic = QByteArrayLiteral("ColdHexChips1\n");
constexpr qint64 MaxIndexSize = 64 * 1024 * 1024;

} // namespace

bool ChipDatabase::open(const QString &folder)
{
    m_path = folder + QStringLiteral("/chips.db");
    const bool isDamaged = QFileInfo::exists(m_path) && !openDatabase();
    if (isDamaged || !QFileInfo::exists(m_path)) {
        m_chips.clear();
        m_files.clear();
    }

    // An SVD file is there because the user wants it, so it goes first.
    const QFileInfoList files
        = QDir(folder).entryInfoList({QStringLiteral("*.svd")}, QDir::Files);
    std::vector<Chip> chips;
    for (const QFileInfo &file : files) {
        chips.push_back({.name = file.completeBaseName(),
                         .vendor = QStringLiteral("SVD"),
                         .svd = file.absoluteFilePath()});
    }
    chips.insert(chips.end(), m_chips.begin(), m_chips.end());
    std::stable_sort(chips.begin(), chips.end(), [](const Chip &a, const Chip &b) {
        return a.name.toUpper() < b.name.toUpper();
    });
    chips.erase(std::unique(chips.begin(), chips.end(),
                            [](const Chip &a, const Chip &b) {
                                return a.name.toUpper() == b.name.toUpper();
                            }),
                chips.end());
    m_chips = std::move(chips);
    return !isDamaged;
}

bool ChipDatabase::openDatabase()
{
    m_chips.clear();
    m_files.clear();
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly) || file.read(Magic.size()) != Magic) {
        return false;
    }
    const QByteArray sizeBytes = file.read(4);
    const qint64 size = sizeBytes.size() == 4 ? qFromLittleEndian<quint32>(sizeBytes.data()) : 0;
    if (size == 0 || size > std::min(file.size(), MaxIndexSize)) {
        return false;
    }
    const QJsonObject index
        = QJsonDocument::fromJson(qUncompress(file.read(size))).object();
    const qint64 start = file.pos();
    for (const QJsonValue &value : index[QLatin1String("files")].toArray()) {
        const Part part{start + value[0].toInteger(), value[1].toInteger()};
        if (part.offset < start || part.length <= 0 || part.length > file.size()
            || part.offset > file.size() - part.length) {
            m_files.clear();
            return false;
        }
        m_files.push_back(part);
    }
    for (const QJsonValue &value : index[QLatin1String("chips")].toArray()) {
        const Chip chip{
            .name = value[0].toString(), .vendor = value[1].toString(), .file = value[2].toInt(-1)};
        if (!chip.name.isEmpty() && chip.file >= 0
            && chip.file < static_cast<int>(m_files.size())) {
            m_chips.push_back(chip);
        }
    }
    return !m_chips.empty();
}

const ChipDatabase::Chip *ChipDatabase::find(const QString &name) const
{
    const QString wanted = name.trimmed().toUpper();
    const auto entry
        = std::lower_bound(m_chips.begin(), m_chips.end(), wanted,
                           [](const Chip &chip, const QString &key) {
                               return chip.name.toUpper() < key;
                           });
    return entry != m_chips.end() && entry->name.toUpper() == wanted ? &*entry : nullptr;
}

std::vector<Peripheral> ChipDatabase::registersOf(const Chip &chip) const
{
    if (!chip.svd.isEmpty()) {
        QFile svd(chip.svd);
        return svd.open(QIODevice::ReadOnly) ? readSvd(svd.readAll()) : std::vector<Peripheral>();
    }
    const Part &part = m_files.at(static_cast<std::size_t>(chip.file));
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly) || !file.seek(part.offset)) {
        return {};
    }
    return readSvd(qUncompress(file.read(part.length)));
}
