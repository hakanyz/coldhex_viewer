#include "ui/SourceFileModel.h"

#include "ui/Theme.h"

#include <map>

namespace {

constexpr int PathRole = Qt::UserRole + 1;
constexpr int LineRole = Qt::UserRole + 2;

QStandardItem *newItem(const QString &text, const QString &toolTip)
{
    auto *item = new QStandardItem(text);
    item->setToolTip(toolTip);
    item->setEditable(false);
    return item;
}

} // namespace

SourceFileModel::SourceFileModel(QObject *parent)
    : QStandardItemModel(parent)
{
}

void SourceFileModel::setFiles(const std::vector<std::string> &files,
                               const std::vector<Function> &functions)
{
    clear();
    setHorizontalHeaderLabels({tr("File and function")});

    std::map<QString, std::map<QString, QString>> folders; // name and path of files
    for (const std::string &file : files) {
        const QString path = QString::fromStdString(file);
        const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
        folders[path.left(std::max<qsizetype>(slash, 0))][path.mid(slash + 1)] = path;
    }
    if (folders.empty()) {
        return;
    }

    // What all folders have in common says nothing, except for a single one.
    QStringList common = folders.begin()->first.split(QLatin1Char('/'));
    for (const auto &[folder, names] : folders) {
        const QStringList parts = folder.split(QLatin1Char('/'));
        qsizetype same = 0;
        while (same < std::min(common.size(), parts.size()) && common[same] == parts[same]) {
            ++same;
        }
        common.resize(same);
    }
    if (folders.size() == 1) {
        common.removeLast();
    }
    std::map<QString, QStandardItem *> items; // by path
    for (const auto &[folder, names] : folders) {
        const QStringList parts = folder.split(QLatin1Char('/'));
        const QString shown = parts.mid(common.size()).join(QLatin1Char('/'));
        QStandardItem *parent = newItem(shown.isEmpty() ? QStringLiteral(".") : shown, folder);
        parent->setForeground(theme::DimText);
        for (const auto &[name, path] : names) {
            QStandardItem *item = newItem(name, path);
            item->setData(path, PathRole);
            items[path] = item;
            parent->appendRow(item);
        }
        appendRow(parent);
    }
    for (const Function &function : functions) {
        const QString path = QString::fromStdString(files.at(function.location.file));
        const int line = static_cast<int>(function.location.line);
        QStandardItem *item = newItem(QString::fromStdString(function.name) + QLatin1String("()"),
                                      tr("%1, line %2").arg(path).arg(line));
        item->setData(path, PathRole);
        item->setData(line, LineRole);
        items.at(path)->appendRow(item);
    }
}

int SourceFileModel::lineOf(const QModelIndex &index)
{
    return index.data(LineRole).toInt();
}

QString SourceFileModel::pathOf(const QModelIndex &index)
{
    return index.data(PathRole).toString();
}

QModelIndex SourceFileModel::indexOf(const QString &path) const
{
    const QModelIndexList found
        = match(index(0, 0), PathRole, path, 1, Qt::MatchExactly | Qt::MatchRecursive);
    return found.value(0);
}

QModelIndex SourceFileModel::mainFolder() const
{
    for (int row = 0; row < rowCount(); ++row) {
        const QStandardItem *folder = item(row);
        for (int child = 0; child < folder->rowCount(); ++child) {
            if (folder->child(child)->text().startsWith(QLatin1String("main."),
                                                        Qt::CaseInsensitive)) {
                return folder->index();
            }
        }
    }
    return index(0, 0);
}
