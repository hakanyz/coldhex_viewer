#ifndef COLDHEX_UI_SOURCEFINDER_H
#define COLDHEX_UI_SOURCEFINDER_H

#include <QJsonArray>
#include <QString>

#include <vector>

// Finds the source files on this computer. The program file holds the paths of
// the computer where it was built.
class SourceFinder
{
public:
    void setProgram(const QString &programPath);

    // Empty if the file is not there.
    QString find(const QString &recordedPath) const;

    // The user showed where a file is. Others are then found the same way.
    // False if it is another file.
    bool learn(const QString &recordedPath, const QString &actualPath);

    QJsonArray saveState() const;
    void restoreState(const QJsonArray &state);

private:
    // A folder that has another place on this computer.
    struct Folder
    {
        QString recorded{};
        QString actual{};
    };

    QString m_programFolder;
    std::vector<Folder> m_folders; // the latest one goes first
};

#endif // COLDHEX_UI_SOURCEFINDER_H
