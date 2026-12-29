#include "ui/SourceFinder.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonObject>

#include <algorithm>

namespace {

// From the folder of the program upwards; it is often in a build folder.
constexpr int MaxLevelsUp = 5;

bool isFile(const QString &path)
{
    return QFileInfo(path).isFile();
}

// The names of files do not differ only in capital letters.
bool isSameName(const QString &a, const QString &b)
{
    return a.compare(b, Qt::CaseInsensitive) == 0;
}

} // namespace

void SourceFinder::setProgram(const QString &programPath)
{
    m_programFolder = QFileInfo(programPath).absolutePath();
    m_folders.clear();
}

QString SourceFinder::find(const QString &recordedPath) const
{
    for (const Folder &folder : m_folders) {
        if (recordedPath.startsWith(folder.recorded)) {
            const QString path = folder.actual + recordedPath.mid(folder.recorded.size());
            if (isFile(path)) {
                return path;
            }
        }
    }
    if (QDir::isAbsolutePath(recordedPath) && isFile(recordedPath)) {
        return recordedPath;
    }

    // The project may have been moved as a whole: look for the end of the path
    // near the program, the longest one first. Only the name is not enough
    // elsewhere, there can be many files called main.c.
    const QStringList parts = recordedPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (qsizetype count = parts.size(); count > 0; --count) {
        const QString end = parts.last(count).join(QLatin1Char('/'));
        QString folder = m_programFolder; // may have been deleted, so not cdUp()
        for (int level = 0; level <= (count == 1 ? 0 : MaxLevelsUp); ++level) {
            const QString path = QDir::cleanPath(folder + QLatin1Char('/') + end);
            if (isFile(path)) {
                return path;
            }
            folder = QDir::cleanPath(folder + QLatin1String("/.."));
        }
    }
    return {};
}

bool SourceFinder::learn(const QString &recordedPath, const QString &actualPath)
{
    const QStringList recorded = recordedPath.split(QLatin1Char('/'));
    const QStringList actual
        = QDir::fromNativeSeparators(actualPath).split(QLatin1Char('/'));
    // The end that both have in common stays, the rest is the folder.
    qsizetype same = 0;
    while (same < recorded.size() && same < actual.size()
           && isSameName(recorded[recorded.size() - 1 - same], actual[actual.size() - 1 - same])) {
        ++same;
    }
    if (same == 0) {
        return false;
    }
    const auto folderOf = [same](const QStringList &parts) {
        const QString folder = parts.first(parts.size() - same).join(QLatin1Char('/'));
        // Ends with a separator, so that "a/b" does not stand for "a/bc".
        return parts.size() > same ? folder + QLatin1Char('/') : QString();
    };
    const Folder folder{folderOf(recorded), folderOf(actual)};
    std::erase_if(m_folders,
                  [&](const Folder &known) { return known.recorded == folder.recorded; });
    m_folders.insert(m_folders.begin(), folder);
    return true;
}

QJsonArray SourceFinder::saveState() const
{
    QJsonArray result;
    for (const Folder &folder : m_folders) {
        result.append(QJsonObject{{QStringLiteral("recorded"), folder.recorded},
                                  {QStringLiteral("actual"), folder.actual}});
    }
    return result;
}

void SourceFinder::restoreState(const QJsonArray &state)
{
    m_folders.clear();
    for (const QJsonValue &value : state) {
        const Folder folder{value[QLatin1String("recorded")].toString(),
                            value[QLatin1String("actual")].toString()};
        if (!folder.actual.isEmpty()) {
            m_folders.push_back(folder);
        }
    }
}
