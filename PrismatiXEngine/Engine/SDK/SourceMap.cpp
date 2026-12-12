#include "Engine/SDK/SourceMap.h"

#include "Engine/SDK/ContractBinary.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <limits>
#include <unordered_set>

namespace px::sdk {
namespace {

using Json = nlohmann::json;

constexpr std::size_t kMaxSourceMapBytes = 64U * 1024U * 1024U;
constexpr std::size_t kMaxMappings = 1'000'000U;
constexpr std::size_t kMaxIdentityBytes = 512U;
constexpr std::size_t kMaxSourceUriBytes = 4U * 1024U;
// Macros nest at most 16 deep (authoring-sdk story-macros.ts).
constexpr std::size_t kMaxMacroFrames = 16U;
// Binary flag: every mapping is followed by its macro frames.
constexpr std::uint32_t kMacroFramesFlag = 1U;

void Add(SourceMapParseResult& result, std::string code, std::string message,
         const std::size_t mappingIndex = 0) {
    result.diagnostics.push_back(
        {std::move(code), std::move(message), mappingIndex});
}

bool KnownSourceMapRootField(const std::string_view key) {
    return key == "format" || key == "schemaRevision" ||
           key == "documentId" || key == "mappings";
}

bool KnownMappingField(const std::string_view key) {
    return key == "operationId" || key == "sourceId" ||
           key == "sourceUri" || key == "startLine" ||
           key == "startColumn" || key == "endLine" ||
           key == "endColumn" || key == "macroFrames";
}

bool ReadIdentity(const Json& object, const char* key, std::string& result) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_string() || found->empty()) return false;
    result = found->get<std::string>();
    return result.size() <= kMaxIdentityBytes &&
           result.find('\0') == std::string::npos;
}

bool ReadPosition(const Json& object, const char* key, std::uint32_t& result) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_number_unsigned()) return false;
    const auto value = found->get<std::uint64_t>();
    if (value == 0 || value > std::numeric_limits<std::uint32_t>::max()) return false;
    result = static_cast<std::uint32_t>(value);
    return true;
}

bool SafeSourceUri(const std::string_view path) {
    if (path.empty() || path.size() > kMaxSourceUriBytes || path.front() == '/' ||
        path.find('\0') != std::string_view::npos ||
        path.find('\\') != std::string_view::npos ||
        path.find(':') != std::string_view::npos) {
        return false;
    }
    std::size_t offset = 0;
    while (offset < path.size()) {
        const auto separator = path.find('/', offset);
        const auto segment = path.substr(
            offset, separator == std::string_view::npos
                        ? path.size() - offset
                        : separator - offset);
        if (segment.empty() || segment == "." || segment == "..") return false;
        if (separator == std::string_view::npos) break;
        offset = separator + 1;
    }
    return true;
}

// Checks shared by both forms once a mapping's fields are read, and stores
// the mapping when it passes.
void FinishMapping(SourceMapParseResult& result, SourceMapMapping&& mapping, bool valid,
                   const std::size_t index, std::unordered_set<std::string>& operationIds) {
    if (valid && (mapping.endLine < mapping.startLine ||
                  (mapping.endLine == mapping.startLine &&
                   mapping.endColumn < mapping.startColumn))) {
        Add(result, "PXSDKMAP1116", "Mapping end precedes its start", index);
        valid = false;
    }
    if (!mapping.operationId.empty() &&
        !operationIds.insert(mapping.operationId).second) {
        Add(result, "PXSDKMAP1117", "Mapping operationId must be unique", index);
        valid = false;
    }
    if (valid) {
        result.document.operationIndex.emplace(
            mapping.operationId, result.document.mappings.size());
        result.document.mappings.push_back(std::move(mapping));
    }
}

bool ValidIdentity(const std::string& value) {
    return !value.empty() && value.size() <= kMaxIdentityBytes &&
           value.find('\0') == std::string::npos;
}

// The binary form (format revision 2; ContractBinary.h).
SourceMapParseResult ParseBinarySourceMap(const std::string_view data) {
    namespace bin = binary;
    SourceMapParseResult result;
    if (!bin::HasMagic(data, bin::kSourceMapMagic)) {
        Add(result, "PXSDKMAP1102",
            bin::HasMagic(data, bin::kRuntimeIrMagic)
                ? "Source map format is not PrismatiXSourceMap (this is a binary Runtime IR)"
                : "Source map format is not PrismatiXSourceMap (unknown binary signature)");
        return result;
    }
    bin::Reader reader(data.substr(bin::kSourceMapMagic.size()));
    std::uint32_t revision = 0, flags = 0;
    if (!reader.U32(revision) || !reader.U32(flags)) {
        Add(result, "PXSDKMAP1130", "Binary source map is truncated in its header");
        return result;
    }
    if (revision != bin::kFormatRevision) {
        Add(result, "PXSDKMAP1103",
            "Unsupported source map format revision " + std::to_string(revision) +
                "; this runtime reads revision 1 (JSON) and revision 2 (binary)");
        return result;
    }
    if ((flags & ~kMacroFramesFlag) != 0) {
        Add(result, "PXSDKMAP1131", "Binary source map sets flags that revision 2 does not define");
        return result;
    }
    const bool withFrames = (flags & kMacroFramesFlag) != 0;
    const auto corrupt = [&result](const std::string& where, const std::size_t index = 0) {
        Add(result, "PXSDKMAP1130", "Binary source map is truncated or corrupt in " + where, index);
        return std::move(result);
    };
    std::vector<std::string_view> strings;
    if (!bin::ReadStringTable(reader, kMaxSourceUriBytes, strings))
        return corrupt("its string table");
    std::size_t documentIndex = 0;
    if (!reader.Index(strings.size(), documentIndex)) return corrupt("its document identity");
    result.document.documentId.assign(strings[documentIndex]);
    if (!ValidIdentity(result.document.documentId))
        Add(result, "PXSDKMAP1104", "Source map documentId is required");
    std::uint64_t declared = 0;
    if (!reader.Varint(declared)) return corrupt("its mapping count");
    if (declared > kMaxMappings) {
        Add(result, "PXSDKMAP1106", "Source map mapping count exceeds the limit");
        return result;
    }
    // Each mapping takes at least seven bytes.
    if (declared > reader.Remaining() / 7) return corrupt("its mapping count");
    const auto count = static_cast<std::size_t>(declared);
    result.document.mappings.reserve(count);
    result.document.operationIndex.reserve(count);
    std::unordered_set<std::string> operationIds;
    operationIds.reserve(count);
    // Whether each table string is a safe sourceUri, decided once.
    std::vector<signed char> safeUris(strings.size(), -1);
    for (std::size_t index = 0; index < count; ++index) {
        SourceMapMapping mapping;
        std::size_t uri = 0;
        std::uint64_t startLine = 0, startColumn = 0, lineSpan = 0, endColumn = 0;
        if (!bin::ReadIdentity(reader, strings, mapping.operationId) ||
            !bin::ReadIdentity(reader, strings, mapping.sourceId) ||
            !reader.Index(strings.size(), uri) || !reader.Varint(startLine) ||
            !reader.Varint(startColumn) || !reader.Varint(lineSpan) || !reader.Varint(endColumn))
            return corrupt("mapping " + std::to_string(index), index);
        bool valid = true;
        if (!ValidIdentity(mapping.operationId)) {
            Add(result, "PXSDKMAP1111", "Mapping operationId is required", index);
            valid = false;
        }
        if (!ValidIdentity(mapping.sourceId)) {
            Add(result, "PXSDKMAP1112", "Mapping sourceId is required", index);
            valid = false;
        }
        if (safeUris[uri] < 0) safeUris[uri] = SafeSourceUri(strings[uri]) ? 1 : 0;
        if (safeUris[uri] == 0) {
            Add(result, "PXSDKMAP1114", "Mapping sourceUri must be a safe project-relative path", index);
            valid = false;
        }
        mapping.sourceUri.assign(strings[uri]);
        constexpr std::uint64_t limit = std::numeric_limits<std::uint32_t>::max();
        if (startLine == 0 || startColumn == 0 || endColumn == 0 || startLine > limit ||
            startColumn > limit || endColumn > limit || lineSpan > limit - startLine) {
            Add(result, "PXSDKMAP1115", "Mapping positions must be positive 32-bit integers", index);
            valid = false;
        } else {
            mapping.startLine = static_cast<std::uint32_t>(startLine);
            mapping.startColumn = static_cast<std::uint32_t>(startColumn);
            mapping.endLine = static_cast<std::uint32_t>(startLine + lineSpan);
            mapping.endColumn = static_cast<std::uint32_t>(endColumn);
        }
        if (withFrames) {
            std::uint64_t frames = 0;
            if (!reader.Varint(frames) || frames > kMaxMacroFrames)
                return corrupt("mapping " + std::to_string(index), index);
            for (std::uint64_t frame = 0; frame < frames; ++frame) {
                std::size_t name = 0, file = 0;
                std::uint64_t line = 0;
                if (!reader.Index(strings.size(), name) || !reader.Index(strings.size(), file) ||
                    !reader.Varint(line))
                    return corrupt("mapping " + std::to_string(index), index);
                if (safeUris[file] < 0) safeUris[file] = SafeSourceUri(strings[file]) ? 1 : 0;
                if (strings[name].empty() || strings[name].size() > kMaxIdentityBytes || safeUris[file] == 0 ||
                    line == 0 || line > std::numeric_limits<std::uint32_t>::max()) {
                    Add(result, "PXSDKMAP1121", "Mapping macro frames need a name, a safe file and a line", index);
                    valid = false;
                    continue;
                }
                mapping.macroFrames.push_back(
                    {std::string(strings[name]), std::string(strings[file]), static_cast<std::uint32_t>(line)});
            }
        }
        FinishMapping(result, std::move(mapping), valid, index, operationIds);
    }
    if (!reader.AtEnd()) return corrupt("its end (bytes after the last mapping)");
    return result;
}

}  // namespace

std::string SerializeSourceMap(const SourceMapDocument& document) {
    namespace bin = binary;
    bin::StringTable table;
    bin::Writer body;
    body.bytes.reserve(document.mappings.size() * 26 + 64);
    const bool withFrames = std::ranges::any_of(document.mappings, [](const SourceMapMapping& mapping) {
        return !mapping.macroFrames.empty();
    });
    body.Varint(table.Index(document.documentId));
    body.Varint(document.mappings.size());
    for (const auto& mapping : document.mappings) {
        bin::Identity(mapping.operationId).Write(body, table);
        bin::Identity(mapping.sourceId).Write(body, table);
        body.Varint(table.Index(mapping.sourceUri));
        body.Varint(mapping.startLine);
        body.Varint(mapping.startColumn);
        body.Varint(mapping.endLine - mapping.startLine);
        body.Varint(mapping.endColumn);
        if (!withFrames) continue;
        body.Varint(mapping.macroFrames.size());
        for (const auto& frame : mapping.macroFrames) {
            body.Varint(table.Index(frame.name));
            body.Varint(table.Index(frame.sourceUri));
            body.Varint(frame.line);
        }
    }
    bin::Writer out;
    out.Header(bin::kSourceMapMagic, withFrames ? kMacroFramesFlag : 0U);
    table.Write(out);
    out.Raw(body.bytes);
    return std::move(out.bytes);
}

const SourceMapMapping* SourceMapDocument::Find(
    const std::string_view operationId) const {
    const auto found = operationIndex.find(std::string(operationId));
    if (found == operationIndex.end() || found->second >= mappings.size()) return nullptr;
    return &mappings[found->second];
}

SourceMapParseResult ParseSourceMap(const std::string_view text) {
    SourceMapParseResult result;
    if (text.size() > kMaxSourceMapBytes) {
        Add(result, "PXSDKMAP1107", "Source map exceeds the size limit");
        return result;
    }
    if (binary::LooksBinary(text)) return ParseBinarySourceMap(text);
    const Json root = Json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        Add(result, "PXSDKMAP1101", "Source map must be a JSON object");
        return result;
    }
    for (auto field = root.begin(); field != root.end(); ++field) {
        if (!KnownSourceMapRootField(field.key())) {
            Add(result, "PXSDKMAP1108", "Unknown source map field: " + field.key());
        }
    }
    if (root.value("format", std::string{}) != "PrismatiXSourceMap") {
        Add(result, "PXSDKMAP1102", "Source map format is not PrismatiXSourceMap");
    }
    const auto revision = root.find("schemaRevision");
    if (revision == root.end() || !revision->is_number_unsigned() ||
        revision->get<std::uint32_t>() != 1) {
        Add(result, "PXSDKMAP1103",
            revision != root.end() && revision->is_number_unsigned()
                ? "Unsupported source map schema revision " +
                      std::to_string(revision->get<std::uint64_t>()) +
                      "; JSON source maps are revision 1 (revision 2 is binary)"
                : "Unsupported source map schema revision");
    }
    if (!ReadIdentity(root, "documentId", result.document.documentId)) {
        Add(result, "PXSDKMAP1104", "Source map documentId is required");
    }
    const auto mappings = root.find("mappings");
    if (mappings == root.end() || !mappings->is_array()) {
        Add(result, "PXSDKMAP1105", "Source map mappings must be an array");
        return result;
    }
    if (mappings->size() > kMaxMappings) {
        Add(result, "PXSDKMAP1106", "Source map mapping count exceeds the limit");
        return result;
    }

    result.document.mappings.reserve(mappings->size());
    std::unordered_set<std::string> operationIds;
    for (std::size_t index = 0; index < mappings->size(); ++index) {
        const Json& item = (*mappings)[index];
        if (!item.is_object()) {
            Add(result, "PXSDKMAP1110", "Source map mapping must be an object", index);
            continue;
        }
        for (auto field = item.begin(); field != item.end(); ++field) {
            if (!KnownMappingField(field.key())) {
                Add(result, "PXSDKMAP1120",
                    "Unknown source map mapping field: " + field.key(), index);
            }
        }
        SourceMapMapping mapping;
        bool valid = true;
        if (!ReadIdentity(item, "operationId", mapping.operationId)) {
            Add(result, "PXSDKMAP1111", "Mapping operationId is required", index);
            valid = false;
        }
        if (!ReadIdentity(item, "sourceId", mapping.sourceId)) {
            Add(result, "PXSDKMAP1112", "Mapping sourceId is required", index);
            valid = false;
        }
        const auto sourceUri = item.find("sourceUri");
        if (sourceUri == item.end() || !sourceUri->is_string()) {
            Add(result, "PXSDKMAP1113", "Mapping sourceUri is required", index);
            valid = false;
        } else {
            mapping.sourceUri = sourceUri->get<std::string>();
            if (!SafeSourceUri(mapping.sourceUri)) {
                Add(result, "PXSDKMAP1114",
                    "Mapping sourceUri must be a safe project-relative path", index);
                valid = false;
            }
        }
        if (!ReadPosition(item, "startLine", mapping.startLine) ||
            !ReadPosition(item, "startColumn", mapping.startColumn) ||
            !ReadPosition(item, "endLine", mapping.endLine) ||
            !ReadPosition(item, "endColumn", mapping.endColumn)) {
            Add(result, "PXSDKMAP1115",
                "Mapping positions must be positive 32-bit integers", index);
            valid = false;
        }
        if (const auto frames = item.find("macroFrames"); frames != item.end()) {
            const bool shaped = frames->is_array() && !frames->empty() && frames->size() <= kMaxMacroFrames &&
                                std::ranges::all_of(*frames, [](const Json& frame) {
                                    return frame.is_object() && frame.size() == 3;
                                });
            bool framesValid = shaped;
            for (const Json& frame : shaped ? *frames : Json::array()) {
                SourceMapMacroFrame read;
                const auto file = frame.find("sourceUri");
                if (!ReadIdentity(frame, "name", read.name) || file == frame.end() || !file->is_string() ||
                    !SafeSourceUri(file->get_ref<const std::string&>()) || !ReadPosition(frame, "line", read.line)) {
                    framesValid = false;
                    break;
                }
                read.sourceUri = file->get<std::string>();
                mapping.macroFrames.push_back(std::move(read));
            }
            if (!framesValid) {
                Add(result, "PXSDKMAP1121", "Mapping macro frames need a name, a safe file and a line", index);
                valid = false;
            }
        }
        FinishMapping(result, std::move(mapping), valid, index, operationIds);
    }
    return result;
}

}  // namespace px::sdk
