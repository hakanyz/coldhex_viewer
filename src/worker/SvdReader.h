#ifndef COLDHEX_WORKER_SVDREADER_H
#define COLDHEX_WORKER_SVDREADER_H

#include "core/Registers.h"

#include <QByteArray>

// Reads a chip description in the CMSIS SVD format. Peripherals are sorted by
// name and registers by address. Empty if the text is not such a description;
// parts that make no sense are left out.
std::vector<Peripheral> readSvd(const QByteArray &xml);

#endif // COLDHEX_WORKER_SVDREADER_H
