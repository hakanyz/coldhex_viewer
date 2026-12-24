#ifndef COLDHEX_WORKER_ELFLOADER_H
#define COLDHEX_WORKER_ELFLOADER_H

#include "core/ElfSymbolParser.h"

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QTimer>

// Parses an .elf file in the background and again whenever it changes.
class ElfLoader : public QObject
{
    Q_OBJECT

public:
    explicit ElfLoader(QObject *parent = nullptr);
    ~ElfLoader() override;

    void open(const QString &path);
    void reload();
    QString path() const { return m_path; }

signals:
    // `reloaded` is false for the first load after open().
    void loaded(const std::shared_ptr<const ElfSymbols> &symbols, bool reloaded);
    // The symbols loaded before stay valid.
    void failed(ElfError error, const QString &detail);

private:
    struct FileStamp
    {
        QDateTime modified;
        qint64 size = -1;

        bool operator==(const FileStamp &) const = default;
    };

    FileStamp currentStamp() const;
    void watch();
    void checkFile();
    void startParsing();
    void finishParsing();

    QString m_path;
    bool m_loadedOnce = false;
    bool m_restart = false; // something changed while parsing
    int m_retriesLeft = 0;
    FileStamp m_stamp;
    QFileSystemWatcher m_watcher;
    QTimer m_delay;
    QFutureWatcher<ElfParseResult> m_parsing;
};

#endif // COLDHEX_WORKER_ELFLOADER_H
