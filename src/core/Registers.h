#ifndef COLDHEX_CORE_REGISTERS_H
#define COLDHEX_CORE_REGISTERS_H

#include "core/Types.h"

// The registers of a chip, as its vendor describes them in an SVD file.

struct RegisterField
{
    std::string name{};
    std::uint32_t firstBit = 0;
    std::uint32_t bitCount = 0;
    std::vector<Enumerator> values{}; // names of values, if there are any
};

struct Register
{
    std::string name{}; // in a cluster "CLUSTER.NAME"
    std::string description{};
    std::uint32_t address = 0;
    std::uint32_t size = 4; // in bytes; it has to be read with this size
    bool isWriteOnly = false;
    // Reading changes something, for example it takes a byte out of a buffer.
    // Many vendors do not tell this, so false does not mean that it is harmless.
    bool hasReadEffect = false;
    std::vector<RegisterField> fields{};
};

struct Peripheral
{
    std::string name{};
    std::string description{};
    std::uint32_t address = 0;
    std::vector<Register> registers{};
};

#endif // COLDHEX_CORE_REGISTERS_H
