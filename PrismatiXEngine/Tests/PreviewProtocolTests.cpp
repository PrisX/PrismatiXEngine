#include "Engine/Preview/PreviewProtocol.h"

#include <cassert>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <string>

namespace {

using Json = nlohmann::json;

std::string RuntimeIr(const std::uint64_t revision,
                      const std::string& kind = "dialogue",
                      const Json& arguments =
                          Json{{"speaker", "雪"}, {"text", "晚安"}}) {
    return Json{{"format", "PrismatiXRuntimeIR"},
                {"schemaRevision", 1},
                {"documentId", "scene-01"},
                {"committedRevision", revision},
                {"operations",
                 Json::array({{{"operationId", "operation-01"},
                               {"sourceId", "block-01"},
                               {"sourceLine", 23},
                               {"kind", kind},
                               {"text", "@雪: 晚安"},
                               {"arguments", arguments}}})}}
        .dump();
}

std::string Envelope(const std::string& type, const std::uint64_t revision,
                     const std::string& runtimeIr,
                     const Json& runtimeFiles = nullptr,
                     const Json& localization = nullptr) {
    Json payload{{"runtimeIr", runtimeIr}};
    if (!runtimeFiles.is_null()) payload["runtimeFiles"] = runtimeFiles;
    if (!localization.is_null()) payload["localization"] = localization;
    return Json{{"protocol", "PrismatiXPreviewProtocol"},
                {"schemaRevision", 1},
                {"protocolVersion", 1},
                {"type", type},
                {"sessionId", "session-01"},
                {"requestId", type + "-" + std::to_string(revision)},
                {"documentId", "scene-01"},
                {"revision", revision},
                {"payload", std::move(payload)}}
        .dump();
}

std::string ControlEnvelope(const std::uint64_t revision,
                            const Json& payload) {
    return Json{{"protocol", "PrismatiXPreviewProtocol"},
                {"schemaRevision", 1},
                {"protocolVersion", 1},
                {"type", "control"},
                {"sessionId", "session-01"},
                {"requestId", "control-" + std::to_string(revision)},
                {"documentId", "scene-01"},
                {"revision", revision},
                {"payload", payload}}
        .dump();
}

Json RuntimeFiles() {
    return Json::array(
        {{{"virtualPath", "/project/Content/Extensions/game.pxextension"},
          {"sha256", std::string(64, 'a')},
          {"kind", "extensionManifest"},
          {"byteLength", 128}},
         {{"virtualPath", "/project/Content/Extensions/game.js"},
          {"sha256", std::string(64, 'b')},
          {"kind", "javascript"},
          {"byteLength", 256}}});
}

bool ContainsCode(const Json& events, const std::string& code) {
    for (const auto& event : events) {
        if (!event.contains("diagnostics") ||
            !event["diagnostics"].is_array())
            continue;
        for (const auto& diagnostic : event["diagnostics"])
            if (diagnostic.value("code", std::string{}) == code) return true;
    }
    return false;
}

}  // namespace

int main() {
    px::preview::PreviewProtocol protocol;

    const auto applied = protocol.AcceptApply(
        Envelope("apply", 7, RuntimeIr(7), RuntimeFiles()),
        false);
    assert(applied.Accepted());
    assert(applied.request->uiSceneJson.empty());
    assert(Json::parse(applied.request->uiComponentsJson).empty());
    assert(applied.request->localizationJson.empty());
    assert(Json::parse(applied.request->runtimeFilesJson) == RuntimeFiles());
    assert(protocol.SessionId().empty());
    assert(protocol.DocumentId().empty());
    assert(protocol.Revision() == 0);
    protocol.CommitApply(*applied.request);
    assert(protocol.SessionId() == "session-01");
    assert(protocol.DocumentId() == "scene-01");
    assert(protocol.Revision() == 7);

    auto events = Json::parse(protocol.DrainEvents());
    assert(events.is_array());
    assert(events.size() == 1);
    assert(events.front().value("type", std::string{}) == "state");
    assert(events.front().value("status", std::string{}) == "applying");

    px::preview::PreviewProtocol malformedProtocol;
    const auto malformedRuntimeFiles = malformedProtocol.AcceptApply(
        Envelope("apply", 1, RuntimeIr(1),
                 Json{{"virtualPath", "/project/Content/Extensions/game.js"}}),
        false);
    assert(!malformedRuntimeFiles.Accepted());
    assert(ContainsCode(Json::parse(malformedProtocol.DrainEvents()),
                        "PXWASM-PROTOCOL-008"));
    const auto incompleteRuntimeFile = malformedProtocol.AcceptApply(
        Envelope("apply", 1, RuntimeIr(1),
                 Json::array({{{"virtualPath",
                                "/project/Content/Extensions/game.js"},
                               {"kind", "javascript"},
                               {"byteLength", 256}}})),
        false);
    assert(!incompleteRuntimeFile.Accepted());
    assert(ContainsCode(Json::parse(malformedProtocol.DrainEvents()),
                        "PXWASM-PROTOCOL-009"));
    const auto malformedLocalization = malformedProtocol.AcceptApply(
        Envelope("apply", 1, RuntimeIr(1), nullptr, Json::array()),
        false);
    assert(!malformedLocalization.Accepted());
    assert(ContainsCode(Json::parse(malformedProtocol.DrainEvents()),
                        "PXWASM-PROTOCOL-010"));
    const Json localization = {
        {"locale", "ja-JP"},
        {"pseudo", false},
        {"focusSourceId", "block-01"},
        {"document", {{"format", "PrismatiXLocalization"}}}};
    const auto localizedApply = malformedProtocol.AcceptApply(
        Envelope("apply", 1, RuntimeIr(1), nullptr, localization),
        false);
    assert(localizedApply.Accepted());
    assert(Json::parse(localizedApply.request->localizationJson) ==
           localization);

    const auto storySeek = protocol.AcceptControl(ControlEnvelope(
        7, {{"command", "seekStory"},
            {"operation", 4},
            {"branchPath", Json::array({1, 0})}}));
    assert(storySeek.Accepted() && storySeek.request->command == "seekStory");
    const auto timelineSeek = protocol.AcceptControl(ControlEnvelope(
        7, {{"command", "seekTimeline"},
            {"playbackHandle", 9},
            {"time", 1.25}}));
    assert(timelineSeek.Accepted() &&
           timelineSeek.request->command == "seekTimeline");
    assert(Json::parse(timelineSeek.request->payloadJson).value("time", 0.0) ==
           1.25);
    const auto timelineApply = protocol.AcceptControl(ControlEnvelope(
        7, {{"command", "applyTimeline"},
            {"timelineDocumentId", "chapter01.intro"},
            {"timelineRevision", 1},
            {"timeline", {{"format", "PrismatiXTimeline"}}}}));
    assert(timelineApply.Accepted() &&
           timelineApply.request->command == "applyTimeline");

    const auto staleControl = protocol.AcceptControl(
        ControlEnvelope(6, {{"command", "pause"}}));
    assert(!staleControl.Accepted());
    assert(staleControl.resyncRequired);
    events = Json::parse(protocol.DrainEvents());
    assert(ContainsCode(events, "PXWASM-CONTROL-REVISION-001"));
    assert(events.back().value("status", std::string{}) ==
           "resyncRequired");

    const auto gap =
        protocol.AcceptApply(Envelope("patch", 9, RuntimeIr(9)), true);
    assert(!gap.Accepted());
    assert(gap.resyncRequired);
    events = Json::parse(protocol.DrainEvents());
    assert(ContainsCode(events, "PXWASM-REVISION-001"));
    assert(events.back().value("status", std::string{}) ==
           "resyncRequired");

    const auto patched =
        protocol.AcceptApply(Envelope("patch", 8, RuntimeIr(8)), true);
    assert(patched.Accepted());
    assert(protocol.Revision() == 7);
    protocol.CommitApply(*patched.request);
    assert(protocol.Revision() == 8);
    (void)protocol.DrainEvents();

    const auto video = protocol.AcceptApply(
        Envelope("apply", 9,
                 RuntimeIr(9, "customNode",
                           {{"type", "video"}, {"file", "op.mp4"}})),
        false);
    assert(!video.Accepted());
    events = Json::parse(protocol.DrainEvents());
    assert(ContainsCode(events, "PXWASM-VIDEO-001"));
    assert(events.front().value("sessionId", std::string{}) == "session-01");
    assert(events.front().value("documentId", std::string{}) == "scene-01");
    assert(events.front().value("revision", 0) == 9);
    bool hasSource = false;
    for (const auto& event : events) {
        if (event.value("type", std::string{}) != "unsupported") continue;
        const auto& diagnostic = event["diagnostics"].front();
        hasSource = diagnostic["source"].value("blockId", std::string{}) ==
                        "block-01" &&
                    diagnostic.value("capability", std::string{}) ==
                        "video.ffmpeg" &&
                    diagnostic.value("nativeCheckAvailable", false);
    }
    assert(hasSource);

    const auto speech = protocol.AcceptApply(
        Envelope("apply", 9,
                 RuntimeIr(9, "customNode",
                           {{"type", "tts"}, {"voice", "system"}})),
        false);
    assert(!speech.Accepted());
    assert(ContainsCode(Json::parse(protocol.DrainEvents()),
                        "PXWASM-SPEECH-001"));

    // The Runtime IR beside the envelope (the WASM Preview has it written into
    // its heap): taken when the payload has none, and handed on parsed.
    {
        px::preview::PreviewProtocol separate;
        Json envelope = Json::parse(Envelope("apply", 3, RuntimeIr(3)));
        envelope["payload"].erase("runtimeIr");
        std::string runtimeIr = RuntimeIr(3);
        const auto taken = separate.AcceptApply(envelope.dump(), false, &runtimeIr);
        assert(taken.Accepted());
        assert(runtimeIr.empty());
        assert(taken.request->runtimeIr == RuntimeIr(3));
        assert(taken.request->runtimeIrDocument);
        assert(taken.request->runtimeIrDocument->documentId == "scene-01");
        assert(taken.request->runtimeIrDocument->committedRevision == 3);
        assert(taken.request->runtimeIrDocument->operations.size() == 1);
        assert(taken.request->runtimeIrDocument->operations.front().sourceId == "block-01");
        (void)separate.DrainEvents();

        // In neither place: refused as before.
        std::string none;
        assert(!separate.AcceptApply(envelope.dump(), false, &none).Accepted());
        assert(ContainsCode(Json::parse(separate.DrainEvents()), "PXWASM-PROTOCOL-004"));
        assert(!separate.AcceptApply(envelope.dump(), false).Accepted());
        (void)separate.DrainEvents();

        // In the payload: that one, and the one beside it is left alone.
        std::string beside = RuntimeIr(4);
        const auto inPayload = separate.AcceptApply(Envelope("apply", 3, RuntimeIr(3)), false, &beside);
        assert(inPayload.Accepted());
        assert(beside == RuntimeIr(4));
        assert(inPayload.request->runtimeIrDocument->committedRevision == 3);
    }

    // The Screens editor: which screen, its sample data, the UI language and
    // the project's engine version.
    {
        const auto screenEnvelope = [](const Json& fields) {
            Json envelope = Json::parse(Envelope("apply", 2, RuntimeIr(2)));
            for (auto field = fields.begin(); field != fields.end(); ++field)
                envelope["payload"][field.key()] = field.value();
            return envelope.dump();
        };
        px::preview::PreviewProtocol screens;
        const Json sample{{"format", "PrismatiXUiSampleData"}, {"version", 1},
                          {"dialogue", {{"speaker", "A"}}}};
        const auto accepted = screens.AcceptApply(
            screenEnvelope({{"uiScreen", "save"}, {"uiSampleData", sample}, {"uiLocale", "ja"},
                            {"projectEngineVersion", std::string(px::sdk::kEngineVersion)}}),
            false);
        assert(accepted.Accepted());
        assert(accepted.request->uiScreen == "save");
        assert(Json::parse(accepted.request->uiSampleDataJson) == sample);
        assert(Json::parse(accepted.request->uiLocaleJson) == (Json{{"locale", "ja"}}));
        assert(accepted.request->projectEngineVersion == px::sdk::kEngineVersion);
        // The same version says nothing.
        assert(!ContainsCode(Json::parse(screens.DrainEvents()), "PXPREVIEW-VERSION-002"));

        const Json described{{"locale", "zh-TW"}, {"strings", {{"ui.title.start", "開始"}}},
                             {"fonts", Json::array({"Content/Fonts/a.ttf"})}};
        const auto withStrings = screens.AcceptApply(screenEnvelope({{"uiLocale", described}}), false);
        assert(withStrings.Accepted() && Json::parse(withStrings.request->uiLocaleJson) == described);
        assert(withStrings.request->uiScreen.empty() && withStrings.request->uiSampleDataJson.empty());
        (void)screens.DrainEvents();

        for (const auto& [fields, code] : std::initializer_list<std::pair<Json, const char*>>{
                 {{{"uiScreen", "save screen"}}, "PXWASM-PROTOCOL-011"},
                 {{{"uiScreen", 3}}, "PXWASM-PROTOCOL-011"},
                 {{{"uiSampleData", "saves"}}, "PXWASM-PROTOCOL-012"},
                 {{{"uiLocale", Json::object()}}, "PXWASM-PROTOCOL-013"},
                 {{{"uiLocale", ""}}, "PXWASM-PROTOCOL-013"},
                 {{{"projectEngineVersion", 1}}, "PXWASM-PROTOCOL-014"}}) {
            assert(!screens.AcceptApply(screenEnvelope(fields), false).Accepted());
            assert(ContainsCode(Json::parse(screens.DrainEvents()), code));
        }

        // Version rule: another major.minor is refused, saying which side
        // is older; the same line with another patch or prerelease is shown.
        const std::string engine(px::sdk::kEngineVersion);
        const auto newer = screens.AcceptApply(screenEnvelope({{"projectEngineVersion", "99.0.0"}}), false);
        assert(!newer.Accepted());
        events = Json::parse(screens.DrainEvents());
        assert(ContainsCode(events, "PXPREVIEW-VERSION-001"));
        bool namesOlder = false;
        for (const auto& event : events)
            if (event.contains("diagnostics"))
                for (const auto& diagnostic : event["diagnostics"])
                    namesOlder = namesOlder ||
                                 (diagnostic.value("code", std::string{}) == "PXPREVIEW-VERSION-001" &&
                                  Json::parse(diagnostic.value("details", std::string("{}"))).value("older", "") ==
                                      "preview" &&
                                  !diagnostic.value("quickFix", std::string{}).empty());
        assert(namesOlder);
        const auto prerelease = screens.AcceptApply(
            screenEnvelope({{"projectEngineVersion", engine.find('-') == std::string::npos
                                                   ? engine + "-rc.1"
                                                   : engine.substr(0, engine.find('-'))}}),
            false);
        const auto prereleaseEvents = Json::parse(screens.DrainEvents());
        if (!ContainsCode(prereleaseEvents, "PXPREVIEW-VERSION-002"))
            std::fprintf(stderr, "engine %s events %s\n", engine.c_str(), prereleaseEvents.dump().c_str());
        assert(prerelease.Accepted());
        assert(ContainsCode(prereleaseEvents, "PXPREVIEW-VERSION-002"));
    }

    return 0;
}
