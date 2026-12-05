#include "Engine/SDK/RuntimeIr.h"

#include "Engine/SDK/ContractBinary.h"
#include "Engine/SDK/RuntimeIrView.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <deque>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace px::sdk {
namespace {

using Json = nlohmann::json;

// Compiled projects aggregate chapters: 100k authored lines can exceed 32 MiB.
// Match the bounded source-map document budget; operation/string limits remain.
constexpr std::size_t kMaxRuntimeIrBytes = 64U * 1024U * 1024U;
constexpr std::size_t kMaxRuntimeOperations = 1'000'000U;
constexpr std::size_t kMaxOperationArguments = 1'024U;
constexpr std::size_t kMaxRuntimeStringBytes = 1U * 1024U * 1024U;

bool ExecutableOperationKind(const std::string_view kind) {
    static constexpr std::string_view kinds[] = {
        "scene",         "fragment",      "callFragment",
        "return",        "endStory",      "dialogue",
        "narration",     "choiceOption",  "background",
        "showCharacter", "hideCharacter", "hideCharacters", "voice",
        "bgm",           "stopBgm",       "soundEffect",
        "ambience",      "stopAmbience",  "video",
        "setVariable",
        "condition",     "else",           "endCondition",
        "label",         "jump",           "wait",
        "timeline",      "effect",         "shake",          "ui",
        "hudVisibility", "image",        "hideImage",      "transition", "actorAction",   "stopSoundEffect", "stopVoice",
        "unlock",        "customNode",     "camera",         "textMode",       "autoMode",       "skipControl",
        "musicControl",
    };
    for (const auto candidate : kinds)
        if (candidate == kind) return true;
    return false;
}

bool KnownIrRootField(const std::string_view key) {
    return key == "format" || key == "schemaRevision" ||
           key == "documentId" || key == "committedRevision" ||
           key == "operations";
}

bool KnownOperationField(const std::string_view key) {
    return key == "operationId" || key == "sourceId" ||
           key == "sourceLine" || key == "kind" || key == "text" ||
           key == "arguments";
}

void AddIrDiagnostic(RuntimeIrParseResult& result, std::string code,
                   std::string message, const std::size_t operationIndex = 0) {
    result.diagnostics.push_back(
        {std::move(code), std::move(message), operationIndex});
}

bool ReadRequiredString(const Json& object, const char* key, std::string& value) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_string() || found->empty()) return false;
    value = found->get<std::string>();
    return true;
}

// As ReadRequiredString, moving the string out of the parsed document.
bool TakeRequiredString(Json& object, const char* key, std::string& value) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_string() || found->empty()) return false;
    value = std::move(found->get_ref<std::string&>());
    return true;
}

// Ids seen so far, as views of the stored operations' ids (a deque never
// moves its elements, so the views stay valid).
struct SeenIds {
    std::unordered_set<std::string_view> operations;
    std::unordered_set<std::string_view> sources;
};

void StoreOperation(RuntimeIrOperation&& operation, std::size_t index,
                    std::vector<ContractDiagnostic>& diagnostics,
                    std::deque<RuntimeIrOperation>& operations, SeenIds& seen);

// Reads one operation's DOM into `operations`, or its problems into
// `diagnostics`. The DOM's strings are moved, not copied.
void ReadOperation(Json& item, const std::size_t index,
                   std::vector<ContractDiagnostic>& diagnostics,
                   std::deque<RuntimeIrOperation>& operations, SeenIds& seen) {
    const auto add = [&diagnostics, index](std::string code, std::string message) {
        diagnostics.push_back({std::move(code), std::move(message), index});
    };
    if (!item.is_object()) {
        add("PXSDKIR1010", "Runtime operation must be an object");
        return;
    }
    for (auto field = item.begin(); field != item.end(); ++field) {
        if (!KnownOperationField(field.key()))
            add("PXSDKIR1020", "Unknown Runtime operation field: " + field.key());
    }
    RuntimeIrOperation operation;
    bool valid = true;
    if (!TakeRequiredString(item, "operationId", operation.operationId)) {
        add("PXSDKIR1011", "Runtime operationId is required");
        valid = false;
    }
    if (!TakeRequiredString(item, "sourceId", operation.sourceId)) {
        add("PXSDKIR1012", "Runtime sourceId is required");
        valid = false;
    }
    const auto sourceLine = item.find("sourceLine");
    if (sourceLine == item.end()) {
        operation.sourceLine = static_cast<std::uint32_t>(index + 1);
    } else if (!sourceLine->is_number_unsigned() ||
               sourceLine->get<std::uint64_t>() == 0 ||
               sourceLine->get<std::uint64_t>() >
                   std::numeric_limits<std::uint32_t>::max()) {
        add("PXSDKIR1019", "Runtime sourceLine must be a positive 32-bit integer");
        valid = false;
    } else {
        operation.sourceLine = sourceLine->get<std::uint32_t>();
    }
    if (!TakeRequiredString(item, "kind", operation.kind)) {
        add("PXSDKIR1013", "Runtime operation kind is required");
        valid = false;
    } else if (!ExecutableOperationKind(operation.kind)) {
        add("PXSDKIR1021", "Unknown or structural Runtime operation kind: " + operation.kind);
        valid = false;
    }
    const auto operationText = item.find("text");
    if (operationText == item.end() || !operationText->is_string()) {
        add("PXSDKIR1014", "Runtime operation text must be a string");
        valid = false;
    } else {
        operation.text = std::move(operationText->get_ref<std::string&>());
        if (operation.text.size() > kMaxRuntimeStringBytes) {
            add("PXSDKIR1022", "Runtime operation text exceeds the size limit");
            valid = false;
        }
    }
    auto arguments = item.find("arguments");
    if (arguments == item.end() || !arguments->is_object()) {
        add("PXSDKIR1017", "Runtime operation arguments must be an object");
        valid = false;
    } else {
        if (arguments->size() > kMaxOperationArguments) {
            add("PXSDKIR1023", "Runtime operation argument count exceeds the limit");
            valid = false;
        }
        operation.arguments.reserve(arguments->size());
        for (auto argument = arguments->begin(); argument != arguments->end(); ++argument) {
            if (!argument.value().is_string()) {
                add("PXSDKIR1018", "Runtime operation arguments must contain string values");
                valid = false;
                continue;
            }
            std::string& value = argument.value().get_ref<std::string&>();
            if (argument.key().size() > kMaxRuntimeStringBytes ||
                value.size() > kMaxRuntimeStringBytes) {
                add("PXSDKIR1024", "Runtime operation argument exceeds the size limit");
                valid = false;
                continue;
            }
            operation.arguments.emplace(argument.key(), std::move(value));
        }
    }
    if (!valid) return;
    StoreOperation(std::move(operation), index, diagnostics, operations, seen);
}

// Unique identities, checked the same way for both forms.
void StoreOperation(RuntimeIrOperation&& operation, const std::size_t index,
                    std::vector<ContractDiagnostic>& diagnostics,
                    std::deque<RuntimeIrOperation>& operations, SeenIds& seen) {
    const auto add = [&diagnostics, index](std::string code, std::string message) {
        diagnostics.push_back({std::move(code), std::move(message), index});
    };
    const RuntimeIrOperation& stored = operations.emplace_back(std::move(operation));
    const bool newOperation = !seen.operations.contains(stored.operationId);
    const bool newSource = !seen.sources.contains(stored.sourceId);
    if (!newOperation) add("PXSDKIR1015", "Runtime operationId must be unique");
    if (!newSource) add("PXSDKIR1016", "Runtime sourceId must be unique");
    if (newOperation && newSource) {
        seen.operations.insert(stored.operationId);
        seen.sources.insert(stored.sourceId);
    } else {
        operations.pop_back();
    }
}

// Builds the DOM of one JSON value from SAX events (as nlohmann's own DOM
// parser does: a repeated key keeps its last value).
class ValueBuilder {
public:
    Json value;

    [[nodiscard]] bool Done() const { return m_started && m_stack.empty(); }

    template <typename Value>
    void Add(Value&& item) {
        m_started = true;
        if (m_stack.empty()) {
            value = Json(std::forward<Value>(item));
        } else if (m_stack.back()->is_array()) {
            m_stack.back()->emplace_back(std::forward<Value>(item));
        } else {
            *m_element = Json(std::forward<Value>(item));
        }
    }
    void StartObject() { Open(Json::value_t::object); }
    void StartArray() { Open(Json::value_t::array); }
    void Key(std::string& key) { m_element = &(*m_stack.back())[std::move(key)]; }
    void End() { m_stack.pop_back(); }

private:
    void Open(const Json::value_t type) {
        Json* opened = nullptr;
        m_started = true;
        if (m_stack.empty()) {
            value = Json(type);
            opened = &value;
        } else if (m_stack.back()->is_array()) {
            m_stack.back()->emplace_back(type);
            opened = &m_stack.back()->back();
        } else {
            *m_element = Json(type);
            opened = m_element;
        }
        m_stack.push_back(opened);
    }

    std::vector<Json*> m_stack;
    Json* m_element = nullptr;
    bool m_started = false;
};

// Reads the Runtime IR as it is parsed: the root's fields as small DOMs,
// and each operation's DOM only while that operation is read. A whole-file
// DOM of a large story (100k lines) is several times the size of its text.
class RuntimeIrReader final : public nlohmann::json_sax<Json> {
public:
    Json root = Json::object();
    bool rootIsObject = false;
    bool sawOperations = false;
    bool operationsIsArray = false;
    bool tooManyOperations = false;
    std::size_t operationCount = 0;
    std::deque<RuntimeIrOperation> operations;
    std::vector<ContractDiagnostic> operationDiagnostics;
    SeenIds seen;

    bool null() override { return Scalar(nullptr); }
    bool boolean(const bool value) override { return Scalar(value); }
    bool number_integer(const number_integer_t value) override { return Scalar(value); }
    bool number_unsigned(const number_unsigned_t value) override { return Scalar(value); }
    bool number_float(const number_float_t value, const string_t&) override { return Scalar(value); }
    bool string(string_t& value) override { return Scalar(std::move(value)); }
    bool binary(binary_t&) override { return false; }

    bool start_object(std::size_t) override {
        if (m_depth == 0) {
            rootIsObject = true;
            ++m_depth;
            return true;
        }
        Builder().StartObject();
        ++m_depth;
        return true;
    }
    bool key(string_t& key) override {
        if (m_depth == 1) {
            m_rootKey = key;
            m_inOperations = false;
            if (m_rootKey == "operations") {
                // A repeated key keeps its last value, as in a DOM.
                sawOperations = true;
                operationsIsArray = false;
                tooManyOperations = false;
                operationCount = 0;
                operations.clear();
                operationDiagnostics.clear();
                seen = {};
            }
            m_value = ValueBuilder{};
            return true;
        }
        Builder().Key(key);
        return true;
    }
    bool end_object() override {
        --m_depth;
        if (m_depth == 0) return true;
        Builder().End();
        return Finished();
    }
    bool start_array(std::size_t) override {
        if (m_depth == 0) return false;  // Not an object: rejected below.
        if (m_depth == 1 && m_rootKey == "operations") {
            operationsIsArray = true;
            m_inOperations = true;
            ++m_depth;
            return true;
        }
        Builder().StartArray();
        ++m_depth;
        return true;
    }
    bool end_array() override {
        --m_depth;
        if (m_depth == 1 && m_inOperations) {
            m_inOperations = false;
            return true;
        }
        Builder().End();
        return Finished();
    }
    bool parse_error(std::size_t, const std::string&, const nlohmann::detail::exception&) override {
        return false;
    }

private:
    // The value being built: an operation inside "operations", else a root field.
    ValueBuilder& Builder() { return m_value; }

    template <typename Item>
    bool Scalar(Item&& item) {
        if (m_depth == 0) return false;  // A bare value is not an object.
        Builder().Add(std::forward<Item>(item));
        return Finished();
    }

    // A complete value: an operation is read and let go, a root field kept.
    bool Finished() {
        if (!m_value.Done()) return true;
        if (m_inOperations && m_depth == 2) {
            const std::size_t index = operationCount++;
            if (operationCount > kMaxRuntimeOperations) {
                tooManyOperations = true;
                operations.clear();
                operationDiagnostics.clear();
            } else if (!tooManyOperations) {
                ReadOperation(m_value.value, index, operationDiagnostics, operations, seen);
            }
        } else if (m_depth == 1 && m_rootKey != "operations") {
            root[m_rootKey] = std::move(m_value.value);
        }
        m_value = ValueBuilder{};
        return true;
    }

    std::size_t m_depth = 0;
    std::string m_rootKey;
    bool m_inOperations = false;
    ValueBuilder m_value;
};


// Room for the identities the file stores as a prefix and a number: blocks
// that never move, so views into them stay valid.
class IdentityArena {
public:
    explicit IdentityArena(std::vector<std::unique_ptr<char[]>>& blocks) : m_blocks(blocks) {}

    std::string_view Store(const std::string_view prefix, const std::uint64_t number) {
        const std::size_t size = prefix.size() + 16;
        if (size > m_left) {
            const std::size_t block = std::max<std::size_t>(size, 64U * 1024U);
            m_blocks.push_back(std::make_unique<char[]>(block));
            m_next = m_blocks.back().get();
            m_left = block;
        }
        char* out = m_next;
        prefix.copy(out, prefix.size());
        for (std::size_t digit = 0; digit < 16; ++digit)
            out[prefix.size() + 15 - digit] = binary::kHexDigits[(number >> (digit * 4)) & 0xFu];
        m_next += size;
        m_left -= size;
        return {out, size};
    }

private:
    std::vector<std::unique_ptr<char[]>>& m_blocks;
    char* m_next = nullptr;
    std::size_t m_left = 0;
};

bool ReadIdentityView(binary::Reader& reader, const std::vector<std::string_view>& strings,
                      IdentityArena& arena, std::string_view& value) {
    std::uint64_t tag = 0;
    if (!reader.Varint(tag) || (tag >> 1) >= strings.size()) return false;
    const std::string_view text = strings[static_cast<std::size_t>(tag >> 1)];
    if ((tag & 1u) == 0) {
        value = text;
        return true;
    }
    std::uint64_t number = 0;
    if (!reader.U64(number)) return false;
    value = arena.Store(text, number);
    return true;
}

// The binary form (format revision 2; ContractBinary.h), as views of `data`.
// Problems with one operation are reported as the JSON reader reports them
// and leave that operation out; a structural problem (truncated, an index out
// of range, bad UTF-8) stops the read.
RuntimeIrViewParseResult ReadBinaryRuntimeIr(const std::string_view data) {
    RuntimeIrViewParseResult result;
    namespace bin = binary;
    const auto add = [&result](std::string code, std::string message, const std::size_t index = 0) {
        result.diagnostics.push_back({std::move(code), std::move(message), index});
    };
    if (data.size() > kMaxRuntimeIrBytes) {
        add("PXSDKIR1007", "Runtime IR exceeds the size limit");
        return result;
    }
    if (!bin::HasMagic(data, bin::kRuntimeIrMagic)) {
        add("PXSDKIR1002", bin::HasMagic(data, bin::kSourceMapMagic)
                               ? "Runtime IR format is not PrismatiXRuntimeIR (this is a binary source map)"
                               : "Runtime IR format is not PrismatiXRuntimeIR (unknown binary signature)");
        return result;
    }
    bin::Reader reader(data.substr(bin::kRuntimeIrMagic.size()));
    std::uint32_t revision = 0, flags = 0;
    if (!reader.U32(revision) || !reader.U32(flags)) {
        add("PXSDKIR1030", "Binary Runtime IR is truncated in its header");
        return result;
    }
    if (revision != bin::kFormatRevision) {
        add("PXSDKIR1003", "Unsupported Runtime IR format revision " + std::to_string(revision) +
                               "; this runtime reads revision 1 (JSON) and revision 2 (binary)");
        return result;
    }
    if (flags != 0) {
        add("PXSDKIR1031", "Binary Runtime IR sets flags that revision 2 does not define");
        return result;
    }
    const auto corrupt = [&result](const std::string& where, const std::size_t index = 0) {
        result.document = {};
        result.diagnostics.push_back(
            {"PXSDKIR1030", "Binary Runtime IR is truncated or corrupt in " + where, index});
        return std::move(result);
    };
    std::vector<std::string_view> strings;
    if (!bin::ReadStringTable(reader, kMaxRuntimeStringBytes, strings))
        return corrupt("its string table");
    std::size_t documentIndex = 0;
    std::uint64_t committedRevision = 0;
    if (!reader.Index(strings.size(), documentIndex) || !reader.Varint(committedRevision))
        return corrupt("its document identity");
    RuntimeIrView& view = result.document;
    view.documentId.assign(strings[documentIndex]);
    view.committedRevision = committedRevision;
    if (view.documentId.empty()) add("PXSDKIR1004", "Runtime IR documentId is required");
    std::uint64_t declared = 0;
    if (!reader.Varint(declared)) return corrupt("its operation count");
    if (declared > kMaxRuntimeOperations) {
        add("PXSDKIR1009", "Runtime IR operation count exceeds the limit");
        return result;
    }
    // Each operation takes at least six bytes.
    if (declared > reader.Remaining() / 6) return corrupt("its operation count");
    const auto count = static_cast<std::size_t>(declared);

    // Arguments are views into one vector; each operation's run is fixed up
    // once the vector stops growing.
    std::vector<std::pair<std::size_t, std::size_t>> runs;
    view.operations.reserve(count);
    runs.reserve(count);
    view.arguments.reserve(count * 3);
    IdentityArena arena(view.identityBlocks);
    // Whether each table string is an executable kind, decided once.
    std::vector<signed char> kinds(strings.size(), -1);
    std::unordered_set<std::string_view> operationIds, sourceIds;
    operationIds.reserve(count);
    sourceIds.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        RuntimeIrViewOperation operation;
        std::size_t kind = 0, text = 0, arguments = 0;
        std::uint64_t sourceLine = 0;
        if (!reader.Index(strings.size(), kind) ||
            !ReadIdentityView(reader, strings, arena, operation.operationId) ||
            !ReadIdentityView(reader, strings, arena, operation.sourceId) ||
            !reader.Varint(sourceLine) || !reader.Index(strings.size(), text) ||
            !reader.Count(kMaxOperationArguments, arguments))
            return corrupt("operation " + std::to_string(index), index);
        bool valid = true;
        if (operation.operationId.empty()) {
            add("PXSDKIR1011", "Runtime operationId is required", index);
            valid = false;
        }
        if (operation.sourceId.empty()) {
            add("PXSDKIR1012", "Runtime sourceId is required", index);
            valid = false;
        }
        if (sourceLine == 0 || sourceLine > std::numeric_limits<std::uint32_t>::max()) {
            add("PXSDKIR1019", "Runtime sourceLine must be a positive 32-bit integer", index);
            valid = false;
        }
        operation.sourceLine = static_cast<std::uint32_t>(sourceLine);
        if (kinds[kind] < 0) kinds[kind] = ExecutableOperationKind(strings[kind]) ? 1 : 0;
        operation.kind = strings[kind];
        if (operation.kind.empty()) {
            add("PXSDKIR1013", "Runtime operation kind is required", index);
            valid = false;
        } else if (kinds[kind] == 0) {
            add("PXSDKIR1021", "Unknown or structural Runtime operation kind: " +
                                   std::string(operation.kind), index);
            valid = false;
        }
        operation.text = strings[text];
        const std::size_t first = view.arguments.size();
        for (std::size_t argument = 0; argument < arguments; ++argument) {
            std::size_t key = 0, value = 0;
            if (!reader.Index(strings.size(), key) || !reader.Index(strings.size(), value))
                return corrupt("operation " + std::to_string(index), index);
            bool repeated = false;
            for (std::size_t earlier = first; earlier < view.arguments.size(); ++earlier)
                repeated = repeated || view.arguments[earlier].first == strings[key];
            if (repeated) {
                add("PXSDKIR1025", "Runtime operation repeats an argument: " + std::string(strings[key]),
                    index);
                valid = false;
            }
            view.arguments.emplace_back(strings[key], strings[value]);
        }
        if (!valid) {
            view.arguments.resize(first);
            continue;
        }
        const bool newOperation = !operationIds.contains(operation.operationId);
        const bool newSource = !sourceIds.contains(operation.sourceId);
        if (!newOperation) add("PXSDKIR1015", "Runtime operationId must be unique", index);
        if (!newSource) add("PXSDKIR1016", "Runtime sourceId must be unique", index);
        if (!newOperation || !newSource) {
            view.arguments.resize(first);
            continue;
        }
        operationIds.insert(operation.operationId);
        sourceIds.insert(operation.sourceId);
        runs.emplace_back(first, view.arguments.size() - first);
        view.operations.push_back(operation);
    }
    if (!reader.AtEnd()) return corrupt("its end (bytes after the last operation)");
    for (std::size_t index = 0; index < view.operations.size(); ++index)
        view.operations[index].arguments =
            RuntimeIrViewArguments(view.arguments.data() + runs[index].first, runs[index].second);
    return result;
}

// The binary form as the public document: the views, copied.
RuntimeIrParseResult ParseBinaryRuntimeIr(const std::string_view data) {
    auto view = ReadBinaryRuntimeIr(data);
    RuntimeIrParseResult result;
    result.diagnostics = std::move(view.diagnostics);
    result.document.documentId = std::move(view.document.documentId);
    result.document.committedRevision = view.document.committedRevision;
    result.document.operations.reserve(view.document.operations.size());
    for (const auto& operation : view.document.operations) {
        RuntimeIrOperation& copy = result.document.operations.emplace_back();
        copy.operationId.assign(operation.operationId);
        copy.sourceId.assign(operation.sourceId);
        copy.sourceLine = operation.sourceLine;
        copy.kind.assign(operation.kind);
        copy.text.assign(operation.text);
        copy.arguments.reserve(operation.arguments.size());
        for (const auto& [key, value] : operation.arguments) copy.arguments.emplace(key, value);
    }
    return result;
}

}  // namespace

bool IsBinaryRuntimeIr(const std::string_view bytes) {
    return binary::HasMagic(bytes, binary::kRuntimeIrMagic);
}

RuntimeIrViewParseResult ParseRuntimeIrView(const std::string_view bytes) {
    return ReadBinaryRuntimeIr(bytes);
}

std::string SerializeRuntimeIr(const RuntimeIrDocument& document) {
    namespace bin = binary;
    bin::StringTable table;
    bin::Writer body;
    body.bytes.reserve(document.operations.size() * 40 + 64);
    body.Varint(table.Index(document.documentId));
    body.Varint(document.committedRevision);
    body.Varint(document.operations.size());
    std::vector<const std::pair<const std::string, std::string>*> arguments;
    for (const auto& operation : document.operations) {
        body.Varint(table.Index(operation.kind));
        bin::Identity(operation.operationId).Write(body, table);
        bin::Identity(operation.sourceId).Write(body, table);
        body.Varint(operation.sourceLine);
        body.Varint(table.Index(operation.text));
        body.Varint(operation.arguments.size());
        // Keys in byte order, as the TypeScript encoder writes them.
        arguments.clear();
        for (const auto& argument : operation.arguments) arguments.push_back(&argument);
        std::sort(arguments.begin(), arguments.end(),
                  [](const auto* left, const auto* right) { return left->first < right->first; });
        for (const auto* argument : arguments) {
            body.Varint(table.Index(argument->first));
            body.Varint(table.Index(argument->second));
        }
    }
    bin::Writer out;
    out.Header(bin::kRuntimeIrMagic);
    table.Write(out);
    out.Raw(body.bytes);
    return std::move(out.bytes);
}

RuntimeIrParseResult ParseRuntimeIr(const std::string_view text) {
    RuntimeIrParseResult result;
    if (text.size() > kMaxRuntimeIrBytes) {
        AddIrDiagnostic(result, "PXSDKIR1007", "Runtime IR exceeds the size limit");
        return result;
    }
    if (binary::LooksBinary(text)) return ParseBinaryRuntimeIr(text);
    RuntimeIrReader reader;
    const bool parsed = Json::sax_parse(text, &reader);
    if (!parsed || !reader.rootIsObject) {
        AddIrDiagnostic(result, "PXSDKIR1001", "Runtime IR must be a JSON object");
        return result;
    }
    Json& root = reader.root;
    for (auto field = root.begin(); field != root.end(); ++field) {
        if (!KnownIrRootField(field.key()))
            AddIrDiagnostic(result, "PXSDKIR1008",
                          "Unknown Runtime IR field: " + field.key());
    }
    if (root.value("format", std::string{}) != "PrismatiXRuntimeIR") {
        AddIrDiagnostic(result, "PXSDKIR1002", "Runtime IR format is not PrismatiXRuntimeIR");
    }
    const auto revision = root.find("schemaRevision");
    if (revision == root.end() || !revision->is_number_unsigned() ||
        revision->get<std::uint32_t>() != 1) {
        AddIrDiagnostic(result, "PXSDKIR1003",
                      revision != root.end() && revision->is_number_unsigned()
                          ? "Unsupported Runtime IR schema revision " +
                                std::to_string(revision->get<std::uint64_t>()) +
                                "; JSON Runtime IR is revision 1 (revision 2 is binary)"
                          : "Unsupported Runtime IR schema revision");
    }
    if (!ReadRequiredString(root, "documentId", result.document.documentId)) {
        AddIrDiagnostic(result, "PXSDKIR1004", "Runtime IR documentId is required");
    }
    const auto committedRevision = root.find("committedRevision");
    if (committedRevision == root.end() || !committedRevision->is_number_unsigned()) {
        AddIrDiagnostic(result, "PXSDKIR1005", "Runtime IR committedRevision is required");
    } else {
        result.document.committedRevision = committedRevision->get<std::uint64_t>();
    }

    if (!reader.sawOperations || !reader.operationsIsArray) {
        AddIrDiagnostic(result, "PXSDKIR1006", "Runtime IR operations must be an array");
        return result;
    }
    if (reader.tooManyOperations) {
        AddIrDiagnostic(result, "PXSDKIR1009",
                      "Runtime IR operation count exceeds the limit");
        return result;
    }
    reader.seen = {};
    result.document.operations.reserve(reader.operations.size());
    for (auto& operation : reader.operations)
        result.document.operations.push_back(std::move(operation));
    reader.operations.clear();
    for (auto& diagnostic : reader.operationDiagnostics)
        result.diagnostics.push_back(std::move(diagnostic));
    return result;
}

}  // namespace px::sdk
