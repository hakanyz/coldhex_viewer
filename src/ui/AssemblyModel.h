#ifndef COLDHEX_UI_ASSEMBLYMODEL_H
#define COLDHEX_UI_ASSEMBLYMODEL_H

#include "core/AssemblyListing.h"

#include <QAbstractListModel>
#include <QHash>
#include <QMap>
#include <QStringList>

#include <functional>
#include <memory>

// The machine code of the program, with the source lines above their
// instructions. The texts are made only for the rows that are visible.
class AssemblyModel : public QAbstractListModel
{
    Q_OBJECT

public:
    enum Role {
        KindRole = Qt::UserRole + 1, // AssemblyListing::Row::Kind as int
        AddressRole,
        MnemonicRole,
        OperandsRole,
        CommentRole,
        BreakpointRole, // bool whether it is on; nothing without one
    };
    // Reads the lines of a source file, empty if it is not found. The path is that
    // of the program file.
    using ReadSource = std::function<QStringList(const QString &recordedPath)>;

    explicit AssemblyModel(ReadSource readSource, QObject *parent = nullptr);

    void setSymbols(const std::shared_ptr<const ElfSymbols> &symbols);
    // The source files may be different, or found now.
    void forgetSources();
    // The addresses, and whether they are on.
    void setBreakpoints(const QMap<quint32, bool> &breakpoints);

    // The instruction at this address, or an invalid index.
    QModelIndex indexOf(quint32 address) const;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;

private:
    QString lineText(quint32 address) const;
    QString textOf(int row) const; // of the whole row, to copy it

    const ReadSource m_readSource;
    std::unique_ptr<const AssemblyListing> m_listing;
    mutable QHash<std::uint32_t, QStringList> m_sources; // by file index
    QMap<quint32, bool> m_breakpoints;
};

#endif // COLDHEX_UI_ASSEMBLYMODEL_H
