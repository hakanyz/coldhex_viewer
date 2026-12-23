#ifndef COLDHEX_CORE_PLATFORMFILE_H
#define COLDHEX_CORE_PLATFORMFILE_H

#include <filesystem>

// A read-only file descriptor, as libdwarf needs one. This is the only place
// where opening a file differs between platforms: on Windows, only the wide
// character functions accept every path.
class PlatformFile
{
public:
    explicit PlatformFile(const std::filesystem::path &path);
    ~PlatformFile();

    PlatformFile(const PlatformFile &) = delete;
    PlatformFile &operator=(const PlatformFile &) = delete;

    bool isOpen() const { return m_descriptor >= 0; }
    int descriptor() const { return m_descriptor; }

private:
    int m_descriptor = -1;
};

#endif // COLDHEX_CORE_PLATFORMFILE_H
