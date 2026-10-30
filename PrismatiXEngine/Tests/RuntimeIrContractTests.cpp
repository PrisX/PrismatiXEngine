#include "Engine/SDK/RuntimeIr.h"

#include <cassert>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

int main() {
    {
        std::ifstream fixture(PRISMATIX_STORY_GOLDEN_IR_PATH,
                              std::ios::binary);
        assert(fixture.good());
        std::ostringstream text;
        text << fixture.rdbuf();
        const auto crossLanguage = px::sdk::ParseRuntimeIr(text.str());
        assert(crossLanguage.Valid());
        assert(crossLanguage.document.documentId ==
               "contract.story-golden");
        assert(crossLanguage.document.operations.size() == 4);
    }
    const std::string valid = R"({
      "format": "PrismatiXRuntimeIR",
      "schemaRevision": 1,
      "documentId": "scene-01",
      "committedRevision": 7,
      "operations": [{
        "operationId": "e1b61b69-8441-44f3-99c1-7232ce273187",
        "sourceId": "e1b61b69-8441-44f3-99c1-7232ce273187",
        "sourceLine": 23,
        "kind": "dialogue",
        "text": "@雪: 晚安🌙",
        "arguments": {"speaker":"雪", "text":"晚安🌙"}
      }]
    })";
    const auto parsed = px::sdk::ParseRuntimeIr(valid);
    assert(parsed.Valid());
    assert(parsed.document.documentId == "scene-01");
    assert(parsed.document.committedRevision == 7);
    assert(parsed.document.operations.size() == 1);
    assert(parsed.document.operations.front().operationId ==
           parsed.document.operations.front().sourceId);
    assert(parsed.document.operations.front().sourceLine == 23);

    const std::string duplicate = R"({
      "format": "PrismatiXRuntimeIR",
      "schemaRevision": 1,
      "documentId": "scene-01",
      "committedRevision": 8,
      "operations": [
        {"operationId":"same","sourceId":"source-a","kind":"scene","text":"a","arguments":{}},
        {"operationId":"same","sourceId":"source-b","kind":"dialogue","text":"b","arguments":{"text":"b"}}
      ]
    })";
    const auto rejected = px::sdk::ParseRuntimeIr(duplicate);
    assert(!rejected.Valid());
    assert(rejected.diagnostics.back().code == "PXSDKIR1015");

    const auto defaultLine = px::sdk::ParseRuntimeIr(R"({
      "format":"PrismatiXRuntimeIR", "schemaRevision":1,
      "documentId":"scene-01", "committedRevision":1,
      "operations":[
        {"operationId":"first","sourceId":"source-a","kind":"scene","text":"a","arguments":{}},
        {"operationId":"second","sourceId":"source-b","kind":"narration","text":"b","arguments":{"text":"b"}}
      ]
    })");
    assert(defaultLine.Valid());
    assert(defaultLine.document.operations.front().sourceLine == 1);
    assert(defaultLine.document.operations.back().sourceLine == 2);

    const auto invalidLine = px::sdk::ParseRuntimeIr(R"({
      "format":"PrismatiXRuntimeIR", "schemaRevision":1,
      "documentId":"scene-01", "committedRevision":1,
      "operations":[
        {"operationId":"first","sourceId":"source-a","sourceLine":0,
         "kind":"scene","text":"a","arguments":{}}
      ]
    })");
    assert(!invalidLine.Valid());
    assert(invalidLine.diagnostics.back().code == "PXSDKIR1019");

    const auto structural = px::sdk::ParseRuntimeIr(R"({
      "format":"PrismatiXRuntimeIR", "schemaRevision":1,
      "documentId":"scene-01", "committedRevision":1,
      "operations":[
        {"operationId":"structure","sourceId":"source-a","kind":"sequence",
         "text":"structure","arguments":{}}
      ]
    })");
    assert(!structural.Valid());
    assert(structural.diagnostics.back().code == "PXSDKIR1021");

    const auto unknownField = px::sdk::ParseRuntimeIr(R"({
      "format":"PrismatiXRuntimeIR", "schemaRevision":1,
      "documentId":"scene-01", "committedRevision":1, "editorState":{},
      "operations":[]
    })");
    assert(!unknownField.Valid());
    assert(unknownField.diagnostics.back().code == "PXSDKIR1008");

    std::string boundary = valid;
    boundary.resize(64 * 1024 * 1024, ' ');
    assert(px::sdk::ParseRuntimeIr(boundary).Valid());
    boundary.push_back(' ');
    const std::string& oversized = boundary;
    const auto bounded = px::sdk::ParseRuntimeIr(oversized);
    assert(!bounded.Valid());
    assert(bounded.diagnostics.back().code == "PXSDKIR1007");

    // The Runtime IR is read as it is parsed (one operation's DOM at a time):
    // the result is the same as reading a whole-file DOM.
    {
        // Root fields after the operations: their problems still come first.
        const auto late = px::sdk::ParseRuntimeIr(R"({
          "operations":[
            {"operationId":"a","sourceId":"a","kind":"sequence","text":"","arguments":{}}
          ],
          "format":"Other", "schemaRevision":1,
          "documentId":"scene-01", "committedRevision":1
        })");
        assert(late.diagnostics.size() == 2);
        assert(late.diagnostics.front().code == "PXSDKIR1002");
        assert(late.diagnostics.back().code == "PXSDKIR1021");
        assert(late.diagnostics.back().operationIndex == 0);

        // A repeated key keeps its last value, in the root and in an operation.
        const auto repeated = px::sdk::ParseRuntimeIr(R"({
          "format":"PrismatiXRuntimeIR", "schemaRevision":1,
          "documentId":"first", "documentId":"scene-01", "committedRevision":1,
          "operations":[
            {"operationId":"a","sourceId":"a","kind":"narration","text":"","arguments":{}},
            {"operationId":"b","sourceId":"b","kind":"narration","text":"","arguments":{}}
          ],
          "operations":[
            {"operationId":"c","sourceId":"c","kind":"narration","text":"old","text":"new",
             "arguments":{"text":"x","text":"y"}}
          ]
        })");
        assert(repeated.Valid());
        assert(repeated.document.documentId == "scene-01");
        assert(repeated.document.operations.size() == 1);
        assert(repeated.document.operations.front().text == "new");
        assert(repeated.document.operations.front().arguments.at("text") == "y");

        // Not an object, not JSON, cut short.
        for (const char* text : {"[]", R"("text")", "7", "{", R"({"operations":[{]})", ""}) {
            const auto refused = px::sdk::ParseRuntimeIr(text);
            assert(refused.diagnostics.size() == 1);
            assert(refused.diagnostics.front().code == "PXSDKIR1001");
        }

        // Operations missing, or not an array.
        for (const char* operations : {"", R"(,"operations":{})", R"(,"operations":"x")"}) {
            const auto refused = px::sdk::ParseRuntimeIr(
                std::string(R"({"format":"PrismatiXRuntimeIR","schemaRevision":1,)"
                            R"("documentId":"scene-01","committedRevision":1)") +
                operations + "}");
            assert(refused.diagnostics.back().code == "PXSDKIR1006");
            assert(refused.document.operations.empty());
        }

        // Operations that are not objects, values that are not strings, nesting.
        const auto shapes = px::sdk::ParseRuntimeIr(R"({
          "format":"PrismatiXRuntimeIR", "schemaRevision":1,
          "documentId":"scene-01", "committedRevision":1,
          "operations":[
            1, [2, {"x":3}],
            {"operationId":"a","sourceId":"a","kind":"narration","text":"",
             "arguments":{"text":{"nested":[1,{"deep":true}]}}},
            {"operationId":"b","sourceId":"b","kind":"narration","text":"kept","arguments":{"text":"ok"}}
          ]
        })");
        assert(shapes.diagnostics.size() == 3);
        assert(shapes.diagnostics[0].code == "PXSDKIR1010" && shapes.diagnostics[0].operationIndex == 0);
        assert(shapes.diagnostics[1].code == "PXSDKIR1010" && shapes.diagnostics[1].operationIndex == 1);
        assert(shapes.diagnostics[2].code == "PXSDKIR1018" && shapes.diagnostics[2].operationIndex == 2);
        assert(shapes.document.operations.size() == 1);
        assert(shapes.document.operations.front().text == "kept");

        // Many operations, with short ids (kept inside the string objects):
        // every id stays intact and repeats are still found far apart.
        std::string many = R"({"format":"PrismatiXRuntimeIR","schemaRevision":1,)"
                           R"("documentId":"scene-01","committedRevision":1,"operations":[)";
        constexpr int count = 20000;
        for (int index = 0; index < count; ++index) {
            if (index > 0) many += ",";
            const std::string id = "o" + std::to_string(index);
            many += R"({"operationId":")" + id + R"(","sourceId":"s)" +
                    std::to_string(index) + R"(","kind":"narration","text":"t)" +
                    std::to_string(index) + R"(","arguments":{"text":"x"}})";
        }
        many += R"(,{"operationId":"o7","sourceId":"again","kind":"narration","text":"","arguments":{}})";
        many += "]}";
        const auto large = px::sdk::ParseRuntimeIr(many);
        assert(large.diagnostics.size() == 1);
        assert(large.diagnostics.front().code == "PXSDKIR1015");
        assert(large.diagnostics.front().operationIndex == count);
        assert(large.document.operations.size() == count);
        for (int index = 0; index < count; index += 997) {
            const auto& operation = large.document.operations[static_cast<std::size_t>(index)];
            assert(operation.operationId == "o" + std::to_string(index));
            assert(operation.sourceId == "s" + std::to_string(index));
            assert(operation.text == "t" + std::to_string(index));
            assert(operation.sourceLine == static_cast<std::uint32_t>(index + 1));
        }
    }
    return 0;
}
