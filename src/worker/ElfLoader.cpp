#include "worker/ElfLoader.h"

#include <QFileInfo>
#include <QtConcurrentRun>

namespace {

// A linker writes the file in many steps. Wait until it is quiet for a moment,
// and if the file is still incomplete then, try again for a while.
constexpr int SettleTime = 300;
constexpr int RetryTime = 500;
constexpr int MaxRetries = 20;

} // namespace

ElfLoader::ElfLoader(QObject *parent)
    : QObject(parent)
{
    m_delay.setSingleShot(true);
    connect(&m_delay, &QTimer::timeout, this, &ElfLoader::startParsing);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &ElfLoader::checkFile);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &ElfLoader::checkFile);
    connect(&m_parsing, &QFutureWatcher<ElfParseResult>::finished, this,
            &ElfLoader::finishParsing);
}

ElfLoader::~ElfLoader()
{
    m_parsing.waitForFinished();
}

void ElfLoader::open(const QString &path)
{
    m_path = QFileInfo(path).absoluteFilePath();
    m_loadedOnce = false;
    reload();
}

void ElfLoader::reload()
{
    if (m_path.isEmpty()) {
        return;
    }
    m_retriesLeft = 0; // the user is waiting, report errors at once
    m_delay.stop();
    startParsing();
}

ElfLoader::FileStamp ElfLoader::currentStamp() const
{
    const QFileInfo info(m_path);
    return info.exists() ? FileStamp{info.lastModified(), info.size()} : FileStamp{};
}

// A linker usually deletes the file and creates a new one. That ends the watch
// on the file, so the folder is watched too.
void ElfLoader::watch()
{
    const QStringList wanted{m_path, QFileInfo(m_path).absolutePath()};
    for (const QString &old : m_watcher.files() + m_watcher.directories()) {
        if (!wanted.contains(old)) {
            m_watcher.removePath(old);
        }
    }
    for (const QString &path : wanted) {
        if (QFileInfo::exists(path) && !m_watcher.files().contains(path)
            && !m_watcher.directories().contains(path)) {
            m_watcher.addPath(path);
        }
    }
}

void ElfLoader::checkFile()
{
    watch();
    const FileStamp stamp = currentStamp();
    if (stamp.size < 0 || stamp == m_stamp) {
        return; // deleted for the moment, or another file in the folder
    }
    m_retriesLeft = MaxRetries;
    m_delay.start(SettleTime);
}

void ElfLoader::startParsing()
{
    if (m_parsing.isRunning()) {
        m_restart = true;
        return;
    }
    watch();
    m_stamp = currentStamp();
    m_parsing.setFuture(QtConcurrent::run(
        [path = std::filesystem::path(m_path.toStdU16String())] {
            return ElfSymbolParser::parse(path);
        }));
}

void ElfLoader::finishParsing()
{
    if (m_restart) {
        m_restart = false;
        startParsing();
        return;
    }
    const ElfParseResult result = m_parsing.result();
    if (result.symbols) {
        const bool reloaded = m_loadedOnce;
        m_loadedOnce = true;
        m_retriesLeft = 0;
        emit loaded(result.symbols, reloaded);
    } else if (m_retriesLeft > 0) {
        --m_retriesLeft;
        m_delay.start(RetryTime);
    } else {
        emit failed(result.error, QString::fromStdString(result.detail));
    }
}
