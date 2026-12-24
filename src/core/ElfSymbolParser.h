#ifndef COLDHEX_CORE_ELFSYMBOLPARSER_H
#define COLDHEX_CORE_ELFSYMBOLPARSER_H

#include "core/ElfSymbols.h"

#include <filesystem>
#include <memory>

enum class ElfError {
    None,
    CannotOpen,  // missing, or locked by the linker
    NotElf,      // also an empty file, seen while the linker is still writing
    Unsupported, // not a linked 32-bit little-endian ARM image
    NoDebugInfo, // built without -g
    Corrupt,     // truncated or damaged
};

struct ElfParseResult
{
    std::shared_ptr<const ElfSymbols> symbols{}; // null on error
    ElfError error = ElfError::None;
    std::string detail{}; // technical text for logs, may be empty
};

namespace ElfSymbolParser {

// Reads variables, types and the line table. Keeps no state and closes the file
// before returning, so it can be called again whenever the file changes; on
// error the caller keeps using the symbols it already has.
ElfParseResult parse(const std::filesystem::path &path);

} // namespace ElfSymbolParser

#endif // COLDHEX_CORE_ELFSYMBOLPARSER_H
