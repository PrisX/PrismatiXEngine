#include "Engine/Support/Utf8Path.h"
#include "Engine/IO/AtomicFile.h"

#include "Engine/Diagnostics/Diagnostic.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>

#if defined(PRISMATIX_WEB_PLAYER)
#include <emscripten/emscripten.h>
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace px::io {

namespace {
#if defined(PRISMATIX_WEB_PLAYER)
EM_ASYNC_JS(int, FlushWebPersistence, (), {
    try {
        await new Promise((resolve, reject) => FS.syncfs(false, error =>
            error ? reject(error) : resolve()));
        return 1;
    } catch (error) {
        Module.prismatix.error(error);
        return 0;
    }
});
#endif
std::atomic<std::uint64_t> g_tempId{ 0 };

diag::Diagnostic FileError(const std::filesystem::path& path, std::string message,
                           std::string details = {}) {
    diag::Diagnostic d;
    d.severity = diag::Severity::Error;
    d.code = "PXIO-E1001";
    d.category = "io";
    d.message = std::move(message);
    d.details = std::move(details);
    d.source.path = px::PathToUtf8(path);
    return d;
}

std::filesystem::path TempPathFor(const std::filesystem::path& target) {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return target.parent_path() /
           px::PathFromUtf8(px::PathToUtf8(target.filename()) + ".tmp." + std::to_string(now) + "." +
            std::to_string(g_tempId.fetch_add(1)));
}

#ifdef _WIN32
std::string Win32ErrorText(const DWORD code) {
    return "Win32 error " + std::to_string(code);
}
#else
std::string ErrnoText(const int code) {
    return std::strerror(code);
}

// Flushes the file's data to the storage device. On Apple platforms fsync
// only reaches the drive's cache; F_FULLFSYNC asks the drive to write it.
bool SyncDescriptor(const int fd) {
#if defined(__EMSCRIPTEN__)
    // The browser build persists through FS.syncfs after the rename.
    (void)fd;
    return true;
#else
#if defined(__APPLE__)
    if (fcntl(fd, F_FULLFSYNC) == 0) return true;
#endif
    while (fsync(fd) != 0) {
        if (errno != EINTR) return false;
    }
    return true;
#endif
}
#endif

// Writes `bytes` to a new file at `temp` and flushes it to the storage
// device before returning, so a rename that follows never publishes a file
// whose data is still only in the OS cache.
Status WriteDurable(const std::filesystem::path& temp, const std::filesystem::path& target,
                    std::span<const std::uint8_t> bytes) {
#ifdef _WIN32
    const HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return Status::Fail(FileError(target, "Could not open a temporary file for writing.",
                                      Win32ErrorText(GetLastError())));
    }
    DWORD failure = 0;
    std::size_t offset = 0;
    while (offset < bytes.size() && failure == 0) {
        const DWORD chunk = static_cast<DWORD>(
            (std::min<std::size_t>)(bytes.size() - offset, 64u * 1024u * 1024u));
        DWORD written = 0;
        if (!WriteFile(file, bytes.data() + offset, chunk, &written, nullptr) || written == 0)
            failure = GetLastError() == 0 ? ERROR_WRITE_FAULT : GetLastError();
        offset += written;
    }
    if (failure == 0 && !FlushFileBuffers(file)) failure = GetLastError();
    CloseHandle(file);
    if (failure != 0) {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        return Status::Fail(FileError(target, "Writing the temporary file failed.",
                                      Win32ErrorText(failure)));
    }
    return Status::Ok();
#else
    int fd = -1;
    do {
        fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return Status::Fail(FileError(target, "Could not open a temporary file for writing.",
                                      ErrnoText(errno)));
    }
    int failure = 0;
    std::size_t offset = 0;
    while (offset < bytes.size() && failure == 0) {
        const ssize_t written = write(fd, bytes.data() + offset, bytes.size() - offset);
        if (written > 0) offset += static_cast<std::size_t>(written);
        else if (written < 0 && errno == EINTR) continue;
        else failure = written < 0 ? errno : EIO;
    }
    if (failure == 0 && !SyncDescriptor(fd)) failure = errno;
    if (close(fd) != 0 && failure == 0 && errno != EINTR) failure = errno;
    if (failure != 0) {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        return Status::Fail(FileError(target, "Writing the temporary file failed.",
                                      ErrnoText(failure)));
    }
    return Status::Ok();
#endif
}

// Makes a rename, creation or removal inside `directory` durable on POSIX.
// Windows has no directory flush; there MOVEFILE_WRITE_THROUGH is what keeps
// a replaced file whole: after a power loss it is the complete old file or
// the complete new one, though a rename just before the loss may be lost.
Status SyncDirectoryEntries(const std::filesystem::path& directory) {
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
    (void)directory;
    return Status::Ok();
#else
    const std::filesystem::path path = directory.empty() ? std::filesystem::path(".") : directory;
    int fd = -1;
    do {
        fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return Status::Fail(FileError(path, "Could not open the directory to flush it.",
                                      ErrnoText(errno)));
    }
    int failure = 0;
    while (fsync(fd) != 0) {
        if (errno == EINTR) continue;
        // Some file systems (and some Android kernels) cannot fsync a
        // directory; that is no write error.
        if (errno != EINVAL && errno != ENOTSUP && errno != EBADF) failure = errno;
        break;
    }
    close(fd);
    if (failure != 0) {
        return Status::Fail(FileError(path, "Could not flush the directory to disk.",
                                      ErrnoText(failure)));
    }
    return Status::Ok();
#endif
}

Status Rename(const std::filesystem::path& source, const std::filesystem::path& target) {
#ifdef _WIN32
    // Antivirus scanners, search indexers and readers that opened the file
    // without FILE_SHARE_DELETE hold it briefly; the rename succeeds once
    // they let go.
    constexpr int kAttempts = 6;
    for (int attempt = 1;; ++attempt) {
        if (MoveFileExW(source.c_str(), target.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return Status::Ok();
        const DWORD code = GetLastError();
        const bool transient = code == ERROR_ACCESS_DENIED || code == ERROR_SHARING_VIOLATION ||
                               code == ERROR_LOCK_VIOLATION;
        if (!transient || attempt == kAttempts) {
            return Status::Fail(FileError(target, "Could not replace the destination file atomically.",
                                          Win32ErrorText(code)));
        }
        Sleep(50);
    }
#else
    std::error_code ec;
    std::filesystem::rename(source, target, ec);
    if (ec) {
        return Status::Fail(FileError(target, "Could not replace the destination file atomically.",
                                      ec.message()));
    }
    return Status::Ok();
#endif
}

// The rename already happened, so the file is saved; a directory that cannot
// be flushed only leaves the rename less certain to survive a power loss.
Status SyncAfterRename(const std::filesystem::path& directory) {
    if (const Status synced = SyncDirectoryEntries(directory); !synced) {
        for (auto diagnostic : synced.Diagnostics()) {
            diagnostic.severity = diag::Severity::Warning;
            diag::Emit(std::move(diagnostic));
        }
    }
#if defined(PRISMATIX_WEB_PLAYER)
    // In the browser the write only exists once the storage sync is done.
    if (!FlushWebPersistence())
        return Status::Fail(FileError(directory, "Could not persist the save in browser storage."));
#endif
    return Status::Ok();
}

Status Commit(const std::filesystem::path& temp, const std::filesystem::path& target,
              const AtomicFile::DirectorySync sync) {
    if (const Status renamed = Rename(temp, target); !renamed) {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        return renamed;
    }
    return sync == AtomicFile::DirectorySync::Now ? SyncAfterRename(target.parent_path())
                                                  : Status::Ok();
}
}  // namespace

std::filesystem::path AtomicFile::TemporaryPathFor(const std::filesystem::path& target) {
    return TempPathFor(target);
}

Status AtomicFile::SyncDirectory(const std::filesystem::path& directory) {
    if (const Status synced = SyncDirectoryEntries(directory); !synced) return synced;
#if defined(PRISMATIX_WEB_PLAYER)
    if (!FlushWebPersistence())
        return Status::Fail(FileError(directory, "Could not persist the save in browser storage."));
#endif
    return Status::Ok();
}

Status AtomicFile::Replace(const std::filesystem::path& source, const std::filesystem::path& target,
                           const DirectorySync sync) {
    if (const Status renamed = Rename(source, target); !renamed) return renamed;
    return sync == DirectorySync::Now ? SyncAfterRename(target.parent_path()) : Status::Ok();
}

Status AtomicFile::WriteText(const std::filesystem::path& path, std::string_view text) {
    return WriteBinary(path, std::span<const std::uint8_t>(
                                 reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

Status AtomicFile::WriteBinary(const std::filesystem::path& path,
                               std::span<const std::uint8_t> bytes, const DirectorySync sync) {
    std::error_code ec;
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            return Status::Fail(
                FileError(path, "Could not create the destination directory.", ec.message()));
        }
    }

    const std::filesystem::path temp = TempPathFor(path);
    if (const Status written = WriteDurable(temp, path, bytes); !written) return written;
    return Commit(temp, path, sync);
}

}  // namespace px::io
