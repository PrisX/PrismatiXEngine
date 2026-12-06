#pragma once

// A save made at fixed points of a fixed Runtime IR story. The committed
// fixture Tests/Fixtures/Saves/vm-registry-v0.1.0 was written by this code
// (`PrismatiXVmRegistryTests --write-save-fixture <dir>`); VmRegistryTests
// writes it again with the current engine and requires the same bytes, and
// loads the committed file.
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/Progression/SaveSystem.h"
#include "Engine/SDK/ContractVersions.h"
#include "Engine/Session/RuntimeSession.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace px::test::savecompat {

inline constexpr std::string_view kDocumentId = "save-compatibility-story";

inline std::string StoryRuntimeIr() {
    return R"({"format":"PrismatiXRuntimeIR","schemaRevision":1,
"documentId":"save-compatibility-story","committedRevision":3,"operations":[
{"operationId":"o1","sourceId":"s1","sourceLine":1,"kind":"scene","text":"","arguments":{"title":"Chapter One"}},
{"operationId":"o2","sourceId":"s2","sourceLine":2,"kind":"background","text":"","arguments":{"asset":"Content/Images/room.png","duration":"0ms","zoom":"1.25","x":"-12","anchor":"640,360"}},
{"operationId":"o3","sourceId":"s3","sourceLine":3,"kind":"showCharacter","text":"","arguments":{"character":"aoi","sprite":"Content/Images/aoi.png","position":"1","x":"24","scale":"1.1","transition":"none"}},
{"operationId":"o4","sourceId":"s4","sourceLine":4,"kind":"image","text":"","arguments":{"name":"sign","asset":"Content/Images/sign.png","x":"100","y":"40","alpha":"200","z":"2","duration":"0ms"}},
{"operationId":"o5","sourceId":"s5","sourceLine":5,"kind":"setVariable","text":"","arguments":{"name":"affection","value":"2","type":"integer"}},
{"operationId":"o6","sourceId":"s6","sourceLine":6,"kind":"setVariable","text":"","arguments":{"name":"affection","add":"3"}},
{"operationId":"o7","sourceId":"s7","sourceLine":7,"kind":"setVariable","text":"","arguments":{"name":"met","value":"true","type":"boolean"}},
{"operationId":"o8","sourceId":"s8","sourceLine":8,"kind":"dialogue","text":"","arguments":{"speaker":"Aoi","character":"aoi","text":"Good morning.","color":"255,200,180","speed":"40","effect":"wave"}},
{"operationId":"o9","sourceId":"s9","sourceLine":9,"kind":"timeline","text":"","arguments":{"mode":"move","target":"aoi","position":"3","x":"8","duration":"0ms"}},
{"operationId":"o10","sourceId":"s10","sourceLine":10,"kind":"shake","text":"","arguments":{"duration":"300ms","amplitude":"6","dir":"h","count":"4"}},
{"operationId":"o11","sourceId":"s11","sourceLine":11,"kind":"narration","text":"","arguments":{"text":"The room is quiet."}},
{"operationId":"o12","sourceId":"s12","sourceLine":12,"kind":"condition","text":"","arguments":{"expression":"affection >= 5"}},
{"operationId":"o13","sourceId":"s13","sourceLine":13,"kind":"dialogue","text":"","arguments":{"speaker":"Aoi","text":"You came back!"}},
{"operationId":"o14","sourceId":"s14","sourceLine":14,"kind":"else","text":"","arguments":{}},
{"operationId":"o15","sourceId":"s15","sourceLine":15,"kind":"dialogue","text":"","arguments":{"speaker":"Aoi","text":"Oh. Hello."}},
{"operationId":"o16","sourceId":"s16","sourceLine":16,"kind":"endCondition","text":"","arguments":{}},
{"operationId":"o17","sourceId":"s17","sourceLine":17,"kind":"hideImage","text":"","arguments":{"name":"sign","duration":"0ms"}},
{"operationId":"o18","sourceId":"s18","sourceLine":18,"kind":"choiceOption","text":"","arguments":{"text":"Stay","target":"stay"}},
{"operationId":"o19","sourceId":"s19","sourceLine":19,"kind":"choiceOption","text":"","arguments":{"text":"Leave","target":"leave"}},
{"operationId":"o20","sourceId":"s20","sourceLine":20,"kind":"label","text":"*stay","arguments":{"target":"stay"}},
{"operationId":"o21","sourceId":"s21","sourceLine":21,"kind":"dialogue","text":"","arguments":{"speaker":"Aoi","text":"Then stay a while."}},
{"operationId":"o22","sourceId":"s22","sourceLine":22,"kind":"endStory","text":"","arguments":{}},
{"operationId":"o23","sourceId":"s23","sourceLine":23,"kind":"label","text":"*leave","arguments":{"target":"leave"}},
{"operationId":"o24","sourceId":"s24","sourceLine":24,"kind":"dialogue","text":"","arguments":{"speaker":"Aoi","text":"See you."}},
{"operationId":"o25","sourceId":"s25","sourceLine":25,"kind":"endStory","text":"","arguments":{}}
]})";
}

inline constexpr std::string_view kStoryPath = "Content/Runtime/story.pxir";

// A 1x1 PNG: restore requires the Stage's images to exist.
inline void WriteAssets(const std::filesystem::path& root) {
    static constexpr std::array<unsigned char, 67> png{
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48,
        0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00,
        0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00, 0x0A, 0x49, 0x44, 0x41, 0x54, 0x78,
        0x9C, 0x63, 0x00, 0x01, 0x00, 0x00, 0x05, 0x00, 0x01, 0x0D, 0x0A, 0x2D, 0xB4, 0x00,
        0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
    for (const char* image : {"Content/Images/room.png", "Content/Images/aoi.png",
                              "Content/Images/sign.png"}) {
        const auto path = root / image;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(png.data()),
                     static_cast<std::streamsize>(png.size()));
    }
    const auto story = root / std::string(kStoryPath);
    std::filesystem::create_directories(story.parent_path());
    std::ofstream stream(story, std::ios::binary | std::ios::trunc);
    const std::string text = StoryRuntimeIr();
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
}

struct Headless {
    io::VFS vfs;
    audio::AudioEngine audio{vfs};
    graphics::AssetCache assets{nullptr, vfs};
    graphics::Renderer2D renderer{nullptr, assets};
    RuntimeSession session{{vfs, audio, renderer, assets}};

    explicit Headless(const std::filesystem::path& root) {
        vfs.MountDirectory(root.string());
    }
};

// The engine version the committed saves name: the release they belong to
// (formats.json "release"). A pre-release of it (0.1.0-rc.1) writes the same
// bytes apart from this label, so the saves written here carry the release.
inline std::string GoldenEngineVersion() {
    return std::to_string(sdk::kEngineVersionMajor) + "." + std::to_string(sdk::kEngineVersionMinor) + "." +
           std::to_string(sdk::kEngineVersionPatch);
}

// The save the Player writes for the session's current state.
inline progress::SaveSnapshot Snapshot(RuntimeSession& session) {
    const RuntimeSession::GameState state = session.CaptureState(0, true);
    progress::SaveSnapshot snapshot;
    snapshot.engineVersion = GoldenEngineVersion();
    snapshot.gameId = "save-compatibility";
    snapshot.packageFingerprint = std::string(64, 'c');
    snapshot.contentVersion = "fixture-v1";
    snapshot.anchor = {session.VM().CurrentDocumentId(), session.VM().CurrentSourceId(),
                       session.VM().CurrentOperationId()};
    snapshot.runtimeProgram = state.runtimeProgram;
    snapshot.scriptPath = state.vm.scriptPath;
    snapshot.pc = state.vm.pc;
    snapshot.chapter = state.vm.chapter;
    snapshot.bgmPath = state.vm.currentBgm;
    snapshot.stage = state.stage;
    snapshot.audio = state.audio;
    snapshot.typedVariables = state.typedVariables;
    snapshot.vm = state.vm;
    snapshot.dialogue = state.dialogue;
    snapshot.routes = state.routes;
    snapshot.timelines = state.timelines;
    snapshot.animationClips = state.animationClips;
    snapshot.ui = state.ui;
    snapshot.backlog = state.backlog;
    snapshot.timestamp = 1'700'000'000;
    snapshot.playtimeMs = 0;
    return snapshot;
}

// Save points: 0 = the first line ("Good morning."), 1 = after the move and
// quake on the narration, 2 = the condition's line, 3 = the choice.
inline bool AdvanceTo(RuntimeSession& session, const int point) {
    if (!session.StartRuntimeIr(std::string(kStoryPath))) return false;
    for (int step = 0; step < point; ++step) {
        session.VM().SetFastForward(true);
        session.Dialogue().ShowAll();
        session.Advance();
        session.VM().SetFastForward(false);
    }
    return true;
}

inline constexpr int kSavePoints = 4;

// Where a written file differs from the committed one (the first four
// places), with the text around each from both (bytes outside printable
// ASCII as \xNN), so a failing comparison on another platform says what
// changed: a save's integrity hash differs whenever anything after it does.
inline std::string DescribeDifference(const std::string_view written,
                                      const std::string_view committed) {
    const auto excerpt = [](const std::string_view text, const std::size_t at) {
        const std::size_t begin = at > 60 ? at - 60 : 0;
        std::string out;
        for (std::size_t index = begin; index < text.size() && index < at + 100; ++index) {
            const auto byte = static_cast<unsigned char>(text[index]);
            if (byte >= 0x20 && byte < 0x7f) {
                out += static_cast<char>(byte);
            } else {
                static constexpr char kHex[] = "0123456789abcdef";
                out += "\\x";
                out += kHex[byte >> 4];
                out += kHex[byte & 0x0f];
            }
        }
        return out;
    };
    std::string out = std::to_string(written.size()) + " bytes written, " +
                      std::to_string(committed.size()) + " committed";
    const std::size_t common = written.size() < committed.size() ? written.size() : committed.size();
    std::size_t at = 0;
    for (int shown = 0; shown < 4; ++shown) {
        while (at < common && written[at] == committed[at]) ++at;
        if (at >= common && written.size() == committed.size()) break;
        out += "\n  difference at byte " + std::to_string(at) + "\n    written:   " +
               excerpt(written, at) + "\n    committed: " + excerpt(committed, at);
        if (at >= common) break;
        // The next place: past this one's run of differing bytes, at least
        // the excerpt's width further on.
        std::size_t same = 0;
        while (at < common && same < 100) {
            same = written[at] == committed[at] ? same + 1 : 0;
            ++at;
        }
    }
    return out;
}

inline std::filesystem::path FixtureDirectory(const std::filesystem::path& sourceRoot) {
    return sourceRoot / "Tests" / "Fixtures" / "Saves" / "vm-registry-v0.1.0";
}

// Writes slot <point + 1> for every save point into `directory`.
inline bool WriteSaves(const std::filesystem::path& assetRoot,
                       const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    progress::SaveSystem saves;
    saves.Configure(directory.string(), nullptr);
    for (int point = 0; point < kSavePoints; ++point) {
        Headless headless(assetRoot);
        if (!AdvanceTo(headless.session, point)) return false;
        std::filesystem::remove(saves.SlotPath(point + 1));
        if (!saves.Save(point + 1, Snapshot(headless.session))) return false;
    }
    return true;
}

}  // namespace px::test::savecompat
