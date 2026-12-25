#ifndef COLDHEX_WORKER_CHIPDATABASE_H
#define COLDHEX_WORKER_CHIPDATABASE_H

#include "core/Registers.h"

#include <QString>

#include <vector>

// The register descriptions in one folder: the file chips.db with many chips,
// which is made by tools/build_chip_database.py, and SVD files, each named like
// its chip. Only the names are kept in memory.
class ChipDatabase
{
public:
    struct Chip
    {
        QString name{};
        QString vendor{};
        int file = 0;     // in chips.db
        QString svd{};    // or the path of an SVD file
    };

    // False if chips.db is damaged; the SVD files can be used anyway.
    bool open(const QString &folder);
    const std::vector<Chip> &chips() const { return m_chips; }

    // nullptr if there is no chip with this name; capital letters do not matter.
    const Chip *find(const QString &name) const;
    // Empty if the file is damaged.
    std::vector<Peripheral> registersOf(const Chip &chip) const;

private:
    struct Part
    {
        qint64 offset = 0;
        qint64 length = 0;
    };

    bool openDatabase();

    QString m_path; // of chips.db
    std::vector<Chip> m_chips; // by name in capital letters
    std::vector<Part> m_files;
};

#endif // COLDHEX_WORKER_CHIPDATABASE_H
