#ifndef COLDHEX_UI_SOURCEFILEMODEL_H
#define COLDHEX_UI_SOURCEFILEMODEL_H

#include "core/Types.h"

#include <QStandardItemModel>

#include <string>
#include <vector>

// The files that produced code, grouped by their folders, with their functions.
class SourceFileModel : public QStandardItemModel
{
    Q_OBJECT

public:
    explicit SourceFileModel(QObject *parent = nullptr);

    // The functions must be sorted by file and line.
    void setFiles(const std::vector<std::string> &files,
                  const std::vector<Function> &functions = {});

    // The path as in the program file; empty for a folder.
    static QString pathOf(const QModelIndex &index);
    static int lineOf(const QModelIndex &index); // of a function, otherwise 0
    QModelIndex indexOf(const QString &path) const;
    // The folder with main.c, otherwise the first one.
    QModelIndex mainFolder() const;
};

#endif // COLDHEX_UI_SOURCEFILEMODEL_H
