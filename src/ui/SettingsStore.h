#ifndef COLDHEX_UI_SETTINGSSTORE_H
#define COLDHEX_UI_SETTINGSSTORE_H

#include <QJsonObject>
#include <QString>

// Keeps what the user has arranged in small files of one folder: one for the
// application and one for each program (.elf file).
class SettingsStore
{
public:
    enum class Result { Ok, Missing, Damaged };

    explicit SettingsStore(const QString &folder);

    // A damaged file is renamed, so that saving does not destroy it.
    Result load(const QString &name, QJsonObject &content);
    // Does nothing if the content is the same as the last time.
    bool save(const QString &name, const QJsonObject &content);

    // The name to use for a program. It depends on the whole path.
    static QString nameFor(const QString &programPath);

private:
    QString pathOf(const QString &name) const;

    QString m_folder;
    QHash<QString, QJsonObject> m_saved;
};

#endif // COLDHEX_UI_SETTINGSSTORE_H
