// The binary Runtime IR and source map (format revision 2): the goldens the
// TypeScript encoder wrote decode to the JSON goldens and re-encode to the
// same bytes; documents round-trip; unknown revisions and flags are refused
// by name; and corrupt input (every truncation, random byte changes, bad
// counts and indices, bad UTF-8) is refused without a crash.
#include "Engine/SDK/ContractBinary.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/SDK/SourceMap.h"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

namespace {

int gFailures = 0;

#define CHECK(condition)                                                           \
    do {                                                                           \
        if (!(condition)) {                                                        \
            std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK(" #condition ")\n"; \
            ++gFailures;                                                           \
        }                                                                          \
    } while (false)

std::string ReadFile(const char* path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::cerr << "cannot read " << path << '\n';
        std::exit(1);
    }
    std::ostringstream bytes;
    bytes << file.rdbuf();
    return bytes.str();
}

bool SameDocument(const px::sdk::RuntimeIrDocument& left, const px::sdk::RuntimeIrDocument& right) {
    if (left.documentId != right.documentId || left.committedRevision != right.committedRevision ||
        left.operations.size() != right.operations.size())
        return false;
    for (std::size_t index = 0; index < left.operations.size(); ++index) {
        const auto& a = left.operations[index];
        const auto& b = right.operations[index];
        if (a.operationId != b.operationId || a.sourceId != b.sourceId || a.sourceLine != b.sourceLine ||
            a.kind != b.kind || a.text != b.text || a.arguments != b.arguments)
            return false;
    }
    return true;
}

bool SameMap(const px::sdk::SourceMapDocument& left, const px::sdk::SourceMapDocument& right) {
    if (left.documentId != right.documentId || left.mappings.size() != right.mappings.size()) return false;
    for (std::size_t index = 0; index < left.mappings.size(); ++index) {
        const auto& a = left.mappings[index];
        const auto& b = right.mappings[index];
        if (a.operationId != b.operationId || a.sourceId != b.sourceId || a.sourceUri != b.sourceUri ||
            a.startLine != b.startLine || a.startColumn != b.startColumn || a.endLine != b.endLine ||
            a.endColumn != b.endColumn || a.macroFrames.size() != b.macroFrames.size())
            return false;
        for (std::size_t frame = 0; frame < a.macroFrames.size(); ++frame)
            if (a.macroFrames[frame].name != b.macroFrames[frame].name ||
                a.macroFrames[frame].sourceUri != b.macroFrames[frame].sourceUri ||
                a.macroFrames[frame].line != b.macroFrames[frame].line)
                return false;
    }
    return true;
}

bool HasCode(const auto& diagnostics, const std::string_view code) {
    for (const auto& diagnostic : diagnostics)
        if (diagnostic.code == code) return true;
    return false;
}

bool MessageContains(const auto& diagnostics, const std::string_view text) {
    for (const auto& diagnostic : diagnostics)
        if (diagnostic.message.find(text) != std::string::npos) return true;
    return false;
}

px::sdk::RuntimeIrOperation Operation(std::string operationId, std::string sourceId, const std::uint32_t line,
                                      std::string kind, std::string text,
                                      std::unordered_map<std::string, std::string> arguments) {
    return {std::move(operationId), std::move(sourceId), line, std::move(kind), std::move(text),
            std::move(arguments)};
}

// A deterministic generator for the corruption cases.
struct Random {
    std::uint64_t state = 0x9E3779B97F4A7C15ULL;
    std::uint64_t Next() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    }
};

// A binary IR header and string table followed by a hand-written body.
std::string HandWritten(const std::vector<std::string>& strings, const std::string& body) {
    px::sdk::binary::Writer out;
    out.Header(px::sdk::binary::kRuntimeIrMagic);
    out.Varint(strings.size());
    for (const auto& value : strings) out.String(value);
    out.Raw(body);
    return std::move(out.bytes);
}

}  // namespace

int main() {
    using namespace px::sdk;

    // The goldens: TypeScript wrote the binary files from the JSON ones.
    {
        const std::string jsonIr = ReadFile(PRISMATIX_STORY_GOLDEN_IR_PATH);
        const std::string binaryIr = ReadFile(PRISMATIX_STORY_GOLDEN_BINARY_IR_PATH);
        const auto fromJson = ParseRuntimeIr(jsonIr);
        const auto fromBinary = ParseRuntimeIr(binaryIr);
        CHECK(fromJson.Valid());
        CHECK(fromBinary.Valid());
        CHECK(SameDocument(fromJson.document, fromBinary.document));
        CHECK(SerializeRuntimeIr(fromJson.document) == binaryIr);
        CHECK(binaryIr.size() * 3 < jsonIr.size());

        const std::string jsonMap = ReadFile(PRISMATIX_STORY_GOLDEN_MAP_PATH);
        const std::string binaryMap = ReadFile(PRISMATIX_STORY_GOLDEN_BINARY_MAP_PATH);
        const auto mapFromJson = ParseSourceMap(jsonMap);
        const auto mapFromBinary = ParseSourceMap(binaryMap);
        CHECK(mapFromJson.Valid());
        CHECK(mapFromBinary.Valid());
        CHECK(SameMap(mapFromJson.document, mapFromBinary.document));
        CHECK(mapFromBinary.document.Find(mapFromJson.document.mappings.front().operationId) != nullptr);
        CHECK(SerializeSourceMap(mapFromJson.document) == binaryMap);
    }

    // Author-defined commands: the macro frames of each mapping, written by
    // TypeScript in both forms (Contracts/fixtures/source-map-macro-frames.*).
    {
        const std::string jsonMap = ReadFile(PRISMATIX_MACRO_FRAMES_MAP_PATH);
        const std::string binaryMap = ReadFile(PRISMATIX_MACRO_FRAMES_BINARY_MAP_PATH);
        const auto fromJson = ParseSourceMap(jsonMap);
        const auto fromBinary = ParseSourceMap(binaryMap);
        CHECK(fromJson.Valid());
        CHECK(fromBinary.Valid());
        CHECK(SameMap(fromJson.document, fromBinary.document));
        CHECK(SerializeSourceMap(fromJson.document) == binaryMap);
        std::size_t nested = 0;
        for (const auto& mapping : fromBinary.document.mappings)
            if (mapping.macroFrames.size() == 2 && mapping.macroFrames[0].name == "登場" &&
                mapping.macroFrames[1].name == "招手" && mapping.macroFrames[1].line == 11 && mapping.startLine == 15)
                ++nested;
        CHECK(nested == 1);
        // A frame without its line is refused, naming the mapping.
        std::string broken = jsonMap;
        const auto at = broken.find("\"line\": 6");
        CHECK(at != std::string::npos);
        broken.replace(at, 10, "\"line\": 0");
        CHECK(HasCode(ParseSourceMap(broken).diagnostics, "PXSDKMAP1121"));
    }

    // Round trip: identities of every shape, Unicode, empty and shared text.
    RuntimeIrDocument document;
    document.documentId = "scene-01";
    document.committedRevision = 0xFFFF'FFFF'FFFFULL;
    document.operations.push_back(Operation("op-0123456789abcdef", "story-fedcba9876543210", 1, "label",
                                            "*start", {{"target", "start"}}));
    document.operations.push_back(Operation("0123456789abcdef", "story-project-ffffffffffffffff", 4'000'000'000U,
                                            "dialogue", "晚安🌙", {{"speaker", "雪"}, {"text", "晚安🌙"}}));
    document.operations.push_back(Operation("e1b61b69-8441-44f3-99c1-7232ce273187", "OP-0123456789ABCDEF", 7,
                                            "narration", "", {{"text", ""}}));
    document.operations.push_back(Operation("op-0000000000000000", "x", 8, "wait", "[wait]",
                                            {{"duration", "1s"}, {"z", "last"}, {"a", "first"}, {"é", "accent"}}));
    {
        const std::string bytes = SerializeRuntimeIr(document);
        CHECK(binary::HasMagic(bytes, binary::kRuntimeIrMagic));
        const auto parsed = ParseRuntimeIr(bytes);
        CHECK(parsed.Valid());
        CHECK(SameDocument(parsed.document, document));
        CHECK(SerializeRuntimeIr(parsed.document) == bytes);
    }
    SourceMapDocument map;
    map.documentId = "scene-01";
    map.mappings.push_back({"op-0123456789abcdef", "story-fedcba9876543210", "Story/a.pxstory", 1, 1, 1, 7});
    map.mappings.push_back({"0123456789abcdef", "plain", "Story/日本/b.pxstory", 9, 3, 12, 1});
    {
        const std::string bytes = SerializeSourceMap(map);
        const auto parsed = ParseSourceMap(bytes);
        CHECK(parsed.Valid());
        CHECK(SameMap(parsed.document, map));
        CHECK(parsed.document.Find("0123456789abcdef") == &parsed.document.mappings[1]);
    }

    // Revisions: an unknown one is refused by number; JSON stays revision 1.
    {
        std::string future = SerializeRuntimeIr(document);
        future[8] = 3;
        const auto refused = ParseRuntimeIr(future);
        CHECK(!refused.Valid() && refused.diagnostics.size() == 1);
        CHECK(HasCode(refused.diagnostics, "PXSDKIR1003"));
        CHECK(MessageContains(refused.diagnostics, "revision 3"));
        CHECK(MessageContains(refused.diagnostics, "revision 1 (JSON) and revision 2 (binary)"));

        std::string flagged = SerializeRuntimeIr(document);
        flagged[12] = 1;
        CHECK(HasCode(ParseRuntimeIr(flagged).diagnostics, "PXSDKIR1031"));

        const auto jsonTwo = ParseRuntimeIr(R"({"format":"PrismatiXRuntimeIR","schemaRevision":2,
            "documentId":"a","committedRevision":1,"operations":[]})");
        CHECK(HasCode(jsonTwo.diagnostics, "PXSDKIR1003"));
        CHECK(MessageContains(jsonTwo.diagnostics, "revision 2"));

        std::string futureMap = SerializeSourceMap(map);
        futureMap[8] = 9;
        const auto refusedMap = ParseSourceMap(futureMap);
        CHECK(HasCode(refusedMap.diagnostics, "PXSDKMAP1103"));
        CHECK(MessageContains(refusedMap.diagnostics, "revision 9"));
        std::string flaggedMap = SerializeSourceMap(map);
        flaggedMap[15] = 0x40;
        CHECK(HasCode(ParseSourceMap(flaggedMap).diagnostics, "PXSDKMAP1131"));
    }

    // The other document's signature, and one neither knows.
    {
        const auto mapAsIr = ParseRuntimeIr(SerializeSourceMap(map));
        CHECK(HasCode(mapAsIr.diagnostics, "PXSDKIR1002"));
        CHECK(MessageContains(mapAsIr.diagnostics, "binary source map"));
        const auto irAsMap = ParseSourceMap(SerializeRuntimeIr(document));
        CHECK(HasCode(irAsMap.diagnostics, "PXSDKMAP1102"));
        CHECK(HasCode(ParseRuntimeIr(std::string("\x89PNG\r\n\x1a\n", 8)).diagnostics, "PXSDKIR1002"));
    }

    // Problems with one operation are reported as the JSON reader does.
    {
        RuntimeIrDocument bad = document;
        bad.operations[1].operationId = bad.operations[0].operationId;
        CHECK(HasCode(ParseRuntimeIr(SerializeRuntimeIr(bad)).diagnostics, "PXSDKIR1015"));
        bad = document;
        bad.operations[2].kind = "sequence";
        CHECK(HasCode(ParseRuntimeIr(SerializeRuntimeIr(bad)).diagnostics, "PXSDKIR1021"));
        bad = document;
        bad.operations[0].sourceLine = 0;
        CHECK(HasCode(ParseRuntimeIr(SerializeRuntimeIr(bad)).diagnostics, "PXSDKIR1019"));
        bad = document;
        bad.documentId.clear();
        CHECK(HasCode(ParseRuntimeIr(SerializeRuntimeIr(bad)).diagnostics, "PXSDKIR1004"));

        // A repeated argument key (no encoder writes one).
        binary::Writer body;
        for (const std::uint64_t value : {0u, 1u, 1u}) body.Varint(value);  // document, revision, count
        body.Varint(1);                                                // kind "wait"
        body.Varint(2 << 1);                                           // operationId "a"
        body.Varint(3 << 1);                                           // sourceId "b"
        body.Varint(1);                                                // sourceLine
        body.Varint(4);                                                // text ""
        body.Varint(2);
        for (const std::uint64_t value : {5u, 4u, 5u, 4u}) body.Varint(value);  // k="" twice
        const auto repeated = ParseRuntimeIr(HandWritten({"doc", "wait", "a", "b", "", "k"}, body.bytes));
        CHECK(HasCode(repeated.diagnostics, "PXSDKIR1025"));
    }

    // Structural damage stops the read with PXSDKIR1030.
    {
        const std::string bytes = SerializeRuntimeIr(document);
        CHECK(HasCode(ParseRuntimeIr(bytes + '\0').diagnostics, "PXSDKIR1030"));
        // Every truncation is refused.
        for (std::size_t size = 1; size < bytes.size(); ++size)
            CHECK(!ParseRuntimeIr(std::string_view(bytes).substr(0, size)).Valid());
        const std::string mapBytes = SerializeSourceMap(map);
        for (std::size_t size = 1; size < mapBytes.size(); ++size)
            CHECK(!ParseSourceMap(std::string_view(mapBytes).substr(0, size)).Valid());
        // Invalid UTF-8 in the table, and a string longer than the file.
        binary::Writer body;
        for (const std::uint64_t value : {0u, 0u, 0u}) body.Varint(value);
        CHECK(ParseRuntimeIr(HandWritten({"doc"}, body.bytes)).Valid());
        CHECK(HasCode(ParseRuntimeIr(HandWritten({"d\xC0\xAF"}, body.bytes)).diagnostics, "PXSDKIR1030"));
        CHECK(HasCode(ParseRuntimeIr(HandWritten({"\xED\xA0\x80"}, body.bytes)).diagnostics, "PXSDKIR1030"));
        std::string longString = HandWritten({"doc"}, body.bytes);
        longString[17] = 0x7F;  // the first string's length, past the end
        CHECK(HasCode(ParseRuntimeIr(longString).diagnostics, "PXSDKIR1030"));
        // Counts that claim far more than the file holds are refused at once.
        binary::Writer huge;
        huge.Varint(0);
        huge.Varint(0);
        huge.Varint(999'999);
        CHECK(HasCode(ParseRuntimeIr(HandWritten({"doc"}, huge.bytes)).diagnostics, "PXSDKIR1030"));
        binary::Writer tooMany;
        tooMany.Varint(0);
        tooMany.Varint(0);
        tooMany.Varint(1'000'001);
        CHECK(HasCode(ParseRuntimeIr(HandWritten({"doc"}, tooMany.bytes)).diagnostics, "PXSDKIR1009"));
        binary::Writer badIndex;
        badIndex.Varint(5);  // the document id: no string 5
        CHECK(HasCode(ParseRuntimeIr(HandWritten({"doc"}, badIndex.bytes)).diagnostics, "PXSDKIR1030"));
        binary::Writer overlong;
        for (int index = 0; index < 11; ++index) overlong.bytes.push_back(static_cast<char>(0xFF));
        CHECK(HasCode(ParseRuntimeIr(HandWritten({"doc"}, overlong.bytes)).diagnostics, "PXSDKIR1030"));
    }

    // Random damage: never a crash, and a valid result only when every
    // operation still checks out.
    {
        const std::string irBytes = SerializeRuntimeIr(document);
        const std::string mapBytes = SerializeSourceMap(map);
        Random random;
        for (int round = 0; round < 20'000; ++round) {
            std::string ir = irBytes;
            std::string sourceMap = mapBytes;
            const int changes = 1 + static_cast<int>(random.Next() % 4);
            for (int change = 0; change < changes; ++change) {
                ir[random.Next() % ir.size()] = static_cast<char>(random.Next());
                sourceMap[random.Next() % sourceMap.size()] = static_cast<char>(random.Next());
            }
            if (round % 3 == 0) ir.resize(random.Next() % ir.size());
            const auto parsed = ParseRuntimeIr(ir);
            if (parsed.Valid()) {
                for (const auto& operation : parsed.document.operations) {
                    CHECK(!operation.operationId.empty());
                    CHECK(operation.sourceLine > 0);
                    CHECK(binary::ValidUtf8(operation.text));
                }
            }
            const auto parsedMap = ParseSourceMap(sourceMap);
            if (parsedMap.Valid())
                for (const auto& mapping : parsedMap.document.mappings)
                    CHECK(mapping.endLine >= mapping.startLine && mapping.startLine > 0);
        }
    }

    // UTF-8: the reader's check agrees with the standard on edge cases.
    CHECK(binary::ValidUtf8("plain ascii text that is long enough for words"));
    CHECK(binary::ValidUtf8("\xF0\x9F\x8C\x99 \xE6\x99\x9A"));
    CHECK(!binary::ValidUtf8("\xF4\x90\x80\x80"));  // above U+10FFFF
    CHECK(!binary::ValidUtf8("\xE0\x80\xAF"));      // overlong
    CHECK(!binary::ValidUtf8("\xE6\x99"));          // truncated
    CHECK(!binary::ValidUtf8("12345678\x80"));      // stray continuation after an ASCII run

    if (gFailures != 0) {
        std::cerr << gFailures << " check(s) failed\n";
        return 1;
    }
    std::cout << "RuntimeIrBinary: all checks passed\n";
    return 0;
}
