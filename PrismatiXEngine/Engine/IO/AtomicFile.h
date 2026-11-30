#pragma once

#include "Engine/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace px::io {

// Replaces a file so that it holds either its old or its new contents, never
// a mix: the data goes to a temporary sibling that is flushed to the storage
// device, then renamed over the destination, and the directory is flushed so
// the rename survives a power loss too. The browser build persists through
// its storage sync instead.
class AtomicFile {
public:
    enum class DirectorySync {
        Now,
        // A later write in the same directory flushes it (and, in the
        // browser, persists storage) for both.
        Later,
    };

    [[nodiscard]] static Status WriteText(const std::filesystem::path& path,
                                          std::string_view text);
    [[nodiscard]] static Status WriteBinary(const std::filesystem::path& path,
                                            std::span<const std::uint8_t> bytes,
                                            DirectorySync sync = DirectorySync::Now);
    // Renames `source` over `target` in one step. On failure `source` is
    // left where it is.
    [[nodiscard]] static Status Replace(const std::filesystem::path& source,
                                        const std::filesystem::path& target,
                                        DirectorySync sync = DirectorySync::Now);
    // A unique sibling name for staging a file that replaces `target`.
    [[nodiscard]] static std::filesystem::path TemporaryPathFor(
        const std::filesystem::path& target);
    // Makes renames and removals already done inside `directory` durable
    // (and, in the browser, persisted).
    [[nodiscard]] static Status SyncDirectory(const std::filesystem::path& directory);
};

}  // namespace px::io
