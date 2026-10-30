#include "Engine/IO/FileIdentity.h"

#include <cstring>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

namespace px::io {

#ifdef _WIN32
namespace {

class Handle {
public:
    explicit Handle(const std::filesystem::path& path)
        // No access rights and every share mode: the identity of a file
        // another process holds open can still be read. Backup semantics
        // open directories too.
        : m_handle(CreateFileW(path.c_str(), 0,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS,
                               nullptr)) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() {
        if (m_handle != INVALID_HANDLE_VALUE) CloseHandle(m_handle);
    }
    [[nodiscard]] HANDLE Get() const { return m_handle; }
    [[nodiscard]] bool Valid() const { return m_handle != INVALID_HANDLE_VALUE; }

private:
    HANDLE m_handle;
};

}  // namespace

std::optional<bool> SameFile(const std::filesystem::path& left,
                             const std::filesystem::path& right) {
    // Both stay open while they are compared: FAT reuses a deleted file's
    // index for the next file created in its place.
    const Handle first(left);
    const Handle second(right);
    if (!first.Valid() || !second.Valid()) return std::nullopt;
    // ReFS identifies files by 128 bits; its 64-bit index below may collide.
    FILE_ID_INFO firstId{};
    FILE_ID_INFO secondId{};
    if (GetFileInformationByHandleEx(first.Get(), FileIdInfo, &firstId, sizeof(firstId)) &&
        GetFileInformationByHandleEx(second.Get(), FileIdInfo, &secondId, sizeof(secondId)))
        return firstId.VolumeSerialNumber == secondId.VolumeSerialNumber &&
               std::memcmp(&firstId.FileId, &secondId.FileId, sizeof(firstId.FileId)) == 0;
    // FAT32 and exFAT have no FILE_ID_INFO, but every local file system
    // reports a volume serial and file index.
    BY_HANDLE_FILE_INFORMATION firstInfo{};
    BY_HANDLE_FILE_INFORMATION secondInfo{};
    if (!GetFileInformationByHandle(first.Get(), &firstInfo) ||
        !GetFileInformationByHandle(second.Get(), &secondInfo))
        return std::nullopt;
    return firstInfo.dwVolumeSerialNumber == secondInfo.dwVolumeSerialNumber &&
           firstInfo.nFileIndexHigh == secondInfo.nFileIndexHigh &&
           firstInfo.nFileIndexLow == secondInfo.nFileIndexLow;
}
#else
std::optional<bool> SameFile(const std::filesystem::path& left,
                             const std::filesystem::path& right) {
    std::error_code error;
    const bool same = std::filesystem::equivalent(left, right, error);
    if (error) return std::nullopt;
    return same;
}
#endif

}  // namespace px::io
