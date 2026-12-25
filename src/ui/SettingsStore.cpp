#include "ui/SettingsStore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>

namespace {

constexpr int Version = 1;

} // namespace

SettingsStore::SettingsStore(const QString &folder)
    : m_folder(folder)
{
}

QString SettingsStore::nameFor(const QString &programPath)
{
    const QFileInfo file(programPath);
    const QString canonical = file.canonicalFilePath();
    const QString path = canonical.isEmpty() ? file.absoluteFilePath() : canonical;
    const QByteArray hash = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1);
    return file.completeBaseName() + QLatin1Char('-') + QString::fromLatin1(hash.toHex().left(12));
}

QString SettingsStore::pathOf(const QString &name) const
{
    return m_folder + QLatin1Char('/') + name + QLatin1String(".json");
}

SettingsStore::Result SettingsStore::load(const QString &name, QJsonObject &content)
{
    const QString path = pathOf(name);
    QFile file(path);
    if (!file.exists()) {
        return Result::Missing;
    }
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        if (object.value(QLatin1String("version")).toInt() == Version) {
            content = object;
            m_saved[name] = object;
            return Result::Ok;
        }
    }
    const QString damaged = path + QLatin1String(".damaged");
    QFile::remove(damaged);
    QFile::rename(path, damaged);
    return Result::Damaged;
}

bool SettingsStore::save(const QString &name, const QJsonObject &content)
{
    QJsonObject object = content;
    object[QLatin1String("version")] = Version;
    if (m_saved.value(name) == object) {
        return true;
    }
    // Writes a new file first, so that a crash cannot leave half of one.
    QSaveFile file(pathOf(name));
    const QByteArray text = QJsonDocument(object).toJson();
    if (!QDir().mkpath(m_folder) || !file.open(QIODevice::WriteOnly)
        || file.write(text) != text.size() || !file.commit()) {
        return false;
    }
    m_saved[name] = object;
    return true;
}
