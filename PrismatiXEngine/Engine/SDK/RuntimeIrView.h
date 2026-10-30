#pragma once

// A binary Runtime IR (format revision 2) read without copying its strings:
// the Player compiles it straight into its program (CompileRuntimeIr's view
// overload), so a large story is not held twice, as a document of strings
// and as commands, while it loads. Internal to the engine; not installed.

#include "Engine/SDK/RuntimeIr.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace px::sdk {

using RuntimeIrViewArgument = std::pair<std::string_view, std::string_view>;

// One operation's arguments: a run of RuntimeIrView::arguments. Lookups scan
// it (an operation has a handful), as find() on a map would.
class RuntimeIrViewArguments {
public:
    RuntimeIrViewArguments() = default;
    RuntimeIrViewArguments(const RuntimeIrViewArgument* first, const std::size_t count)
        : m_first(first), m_count(count) {}

    [[nodiscard]] const RuntimeIrViewArgument* begin() const { return m_first; }
    [[nodiscard]] const RuntimeIrViewArgument* end() const { return m_first + m_count; }
    [[nodiscard]] std::size_t size() const { return m_count; }
    [[nodiscard]] const RuntimeIrViewArgument* find(const std::string_view key) const {
        for (const auto& argument : *this)
            if (argument.first == key) return &argument;
        return end();
    }
    [[nodiscard]] bool contains(const std::string_view key) const { return find(key) != end(); }

private:
    const RuntimeIrViewArgument* m_first = nullptr;
    std::size_t m_count = 0;
};

struct RuntimeIrViewOperation {
    std::string_view operationId;
    std::string_view sourceId;
    std::uint32_t sourceLine = 0;
    std::string_view kind;
    std::string_view text;
    RuntimeIrViewArguments arguments;
};

// Views into the file's bytes (which must outlive it) and into its own
// storage for the identities the file stores as numbers. Move-only.
struct RuntimeIrView {
    std::string documentId;
    std::uint64_t committedRevision = 0;
    std::vector<RuntimeIrViewOperation> operations;

    std::vector<RuntimeIrViewArgument> arguments;
    std::vector<std::unique_ptr<char[]>> identityBlocks;

    RuntimeIrView() = default;
    RuntimeIrView(RuntimeIrView&&) noexcept = default;
    RuntimeIrView& operator=(RuntimeIrView&&) noexcept = default;
    RuntimeIrView(const RuntimeIrView&) = delete;
    RuntimeIrView& operator=(const RuntimeIrView&) = delete;
};

struct RuntimeIrViewParseResult {
    RuntimeIrView document;
    std::vector<ContractDiagnostic> diagnostics;

    [[nodiscard]] bool Valid() const { return diagnostics.empty(); }
};

// Reads binary Runtime IR (it must start with the format's signature; use
// ParseRuntimeIr for JSON) with every check ParseRuntimeIr makes and the same
// diagnostics. `bytes` must outlive the result.
[[nodiscard]] RuntimeIrViewParseResult ParseRuntimeIrView(std::string_view bytes);

// True when `bytes` is the binary form (ParseRuntimeIrView reads it).
[[nodiscard]] bool IsBinaryRuntimeIr(std::string_view bytes);

}  // namespace px::sdk
