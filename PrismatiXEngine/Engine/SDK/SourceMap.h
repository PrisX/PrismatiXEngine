#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace px::sdk {

// An operation of an author-defined command ([macro] call): one command body
// it runs in, with the line of that body in the file that defines it.
struct SourceMapMacroFrame {
    std::string name;
    std::string sourceUri;
    std::uint32_t line = 0;
};

struct SourceMapMapping {
    std::string operationId;
    std::string sourceId;
    std::string sourceUri;
    std::uint32_t startLine = 0;
    std::uint32_t startColumn = 0;
    std::uint32_t endLine = 0;
    std::uint32_t endColumn = 0;
    // Outermost first; empty for an operation written in the Story itself.
    // The mapping's own place is the command's call in the Story.
    std::vector<SourceMapMacroFrame> macroFrames;
};

struct SourceMapDocument {
    std::string documentId;
    std::vector<SourceMapMapping> mappings;
    std::unordered_map<std::string, std::size_t> operationIndex;

    [[nodiscard]] const SourceMapMapping* Find(
        std::string_view operationId) const;
};

struct SourceMapDiagnostic {
    std::string code;
    std::string message;
    std::size_t mappingIndex = 0;
};

struct SourceMapParseResult {
    SourceMapDocument document;
    std::vector<SourceMapDiagnostic> diagnostics;

    [[nodiscard]] bool Valid() const { return diagnostics.empty(); }
};

// Parses the published RuntimeIR-to-authoring mapping, binary (format
// revision 2, "\x89PXMP\r\n\x1a") or JSON (revision 1). The parser is strict so
// Player diagnostics never fall back to a misleading or traversal-capable URI.
[[nodiscard]] SourceMapParseResult ParseSourceMap(std::string_view bytes);

// The binary form (format revision 2) of a source map; the same bytes the
// TypeScript encoder (encodeSourceMap) writes for it.
[[nodiscard]] std::string SerializeSourceMap(const SourceMapDocument& document);

}  // namespace px::sdk
