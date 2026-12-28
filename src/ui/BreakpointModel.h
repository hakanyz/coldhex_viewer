#ifndef COLDHEX_UI_BREAKPOINTMODEL_H
#define COLDHEX_UI_BREAKPOINTMODEL_H

#include "core/ElfSymbols.h"

#include <QAbstractTableModel>
#include <QJsonArray>
#include <QMap>
#include <QSet>

#include <memory>

// The breakpoints of all files. One that is off is only remembered.
class BreakpointModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum Column { State, Place, Remove, ColumnCount };

    struct Breakpoint
    {
        QString path{}; // as in the program file
        int line = 0;
        quint32 address = 0;
        bool isOn = false;
    };

    using QAbstractTableModel::QAbstractTableModel;

    // The lines can have other addresses now, or no code any more. Turns all off
    // and returns how many had to be removed.
    int setSymbols(const std::shared_ptr<const ElfSymbols> &symbols);

    // The lines of a file where a breakpoint can be.
    QSet<int> possibleLines(const QString &path) const;
    // The breakpoints of a file, and whether they are on.
    QMap<int, bool> linesOf(const QString &path) const;

    const std::vector<Breakpoint> &breakpoints() const { return m_breakpoints; }
    // The row, or -1.
    int find(const QString &path, int line) const;
    // Adds it if there is none. Ignored if there is no code in this line.
    void set(const QString &path, int line, bool isOn);
    void remove(int row);
    void removeAll();
    void turnAllOff();

    int onCount() const;
    // Of those that are on, each one once.
    std::vector<quint32> addresses() const;

    // They come back turned off.
    QJsonArray saveState() const;
    void restoreState(const QJsonArray &state);

    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;

signals:
    void changed();

private:
    // 0 if there is no code.
    quint32 addressOf(const QString &path, int line) const;

    std::shared_ptr<const ElfSymbols> m_symbols;
    QMap<QString, quint32> m_files; // indexes in the symbols
    std::vector<Breakpoint> m_breakpoints; // by path and line
};

#endif // COLDHEX_UI_BREAKPOINTMODEL_H
