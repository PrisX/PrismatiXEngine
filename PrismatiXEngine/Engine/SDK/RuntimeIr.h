#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace px::sdk {

struct RuntimeIrOperation {
    std::string operationId;
    std::string sourceId;
    std::uint32_t sourceLine = 0;
    std::string kind;
    std::string text;
    std::unordered_map<std::string, std::string> arguments;
};

struct RuntimeIrDocument {
    std::string documentId;
    std::uint64_t committedRevision = 0;
    std::vector<RuntimeIrOperation> operations;
};

struct ContractDiagnostic {
    std::string code;
    std::string message;
    std::size_t operationIndex = 0;
};

struct RuntimeIrParseResult {
    RuntimeIrDocument document;
    std::vector<ContractDiagnostic> diagnostics;

    [[nodiscard]] bool Valid() const { return diagnostics.empty(); }
};

// Parses the public authoring-to-runtime contract in either form: format
// revision 2 (binary, what the compiler writes; it starts with
// "\x89PXIR\r\n\x1a") or revision 1 (JSON, schemaRevision 1, the debug and
// interchange form). Contract revisions are strict: callers must never guess
// at newer fields or silently reinterpret old data, and an unknown revision
// is refused (PXSDKIR1003) naming the revisions this runtime reads.
[[nodiscard]] RuntimeIrParseResult ParseRuntimeIr(std::string_view bytes);

// The binary form (format revision 2) of a document; the same bytes the
// TypeScript encoder (encodeRuntimeIr) writes for it.
[[nodiscard]] std::string SerializeRuntimeIr(const RuntimeIrDocument& document);

}  // namespace px::sdk
