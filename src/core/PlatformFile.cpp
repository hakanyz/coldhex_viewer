#include "core/PlatformFile.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

PlatformFile::PlatformFile(const std::filesystem::path &path)
{
#ifdef _WIN32
    m_descriptor = _wopen(path.c_str(), _O_RDONLY | _O_BINARY);
#else
    m_descriptor = open(path.c_str(), O_RDONLY | O_CLOEXEC);
#endif
}

PlatformFile::~PlatformFile()
{
    if (!isOpen()) {
        return;
    }
#ifdef _WIN32
    _close(m_descriptor);
#else
    close(m_descriptor);
#endif
}
