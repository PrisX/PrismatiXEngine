#pragma once

#include "Engine/IO/Crypto.h"
#include "Engine/SDK/ContractVersions.h"
#include "Engine/Core/Result.h"
#include "Engine/Progression/SnapshotSections.h"
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Animation/Timeline.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VM.h"
#include "Engine/VN/Expression/Expression.h"
#include "Engine/UI/UIRouter.h"
#include "Engine/UI/UIRuntimeState.h"
#include "Engine/Script/ScriptState.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace px::progress {

struct ExecutionAnchor {
    std::string runtimeDocumentId;
    std::string sourceId;
    std::string operationId;
};

struct SaveSnapshot {
    std::string engineVersion = std::string(::px::sdk::kEngineVersion);
    std::string gameId;
    std::string packageFingerprint;
    std::string contentVersion;
    std::uint32_t saveVersion = 1;
    ExecutionAnchor anchor;
    // In-memory only. Rollback entries share the immutable compiled program;
    // disk saves reconstruct it from the verified package.
    std::shared_ptr<const vn::Program> runtimeProgram;
    std::string scriptPath;
    int pc = 0;
    std::string chapter;
    std::string bgmPath;
    vn::Stage::RuntimeState stage;
    audio::AudioEngine::RuntimeState audio;
    std::unordered_map<std::string, vn::Value> typedVariables;
    vn::VMRuntimeState vm;
    vn::DialogueSnapshot dialogue;
    ui::RouteState routes;
    std::vector<animation::PlaybackState> timelines;
    std::vector<animation::AnimationClip> animationClips;
    script::PendingCommandsState scriptPending;
    script::PendingActionsState scriptActions;
    script::ExtensionStates extensionState;
    ui::UIRuntimeState ui;
    std::vector<vn::BacklogEntry> backlog;
    bool nvlMode = false;
    // Story-forced auto-reading ([auto on]) and [skip.disable], kept by saves.
    bool storyAuto = false;
    int storyAutoSpeedMs = -1;
    int storyAutoWaitMs = -1;
    bool storyAutoLocked = false;
    bool skipDisabled = false;
    std::vector<vn::BacklogEntry> nvlLines;
    std::uint64_t timestamp = 0;
    std::uint64_t playtimeMs = 0;
    std::vector<std::uint8_t> thumbnailPng;
    // The player's note on the slot (save.comment); a new save has none.
    std::string comment;
    // A save: the rollback steps up to the one on screen when it was saved,
    // oldest first, so a load can roll back through them.
    std::vector<SavedRollbackStep> rollback;
    // In-memory only: SaveSystem::Load found the slot's file damaged and read
    // its previous generation.
    bool fromPreviousGeneration = false;
};

struct SlotInfo {
    bool exists = false;
    std::string chapter;
    std::uint64_t timestamp = 0;
    std::vector<std::uint8_t> thumbnailPng;
    std::string comment;
    // The line on screen when it was saved (its Story markup kept) and who
    // said it, else the newest backlog line; every save records them.
    std::string speaker;
    std::string line;
    std::uint64_t playtimeMs = 0;
    // The slot's file is damaged; this describes its previous generation.
    bool previousGeneration = false;
};

// Save migrations are deliberately pure-data transforms. The Player reads
// migration documents from the already verified package VFS; migration code
// never receives Engine, filesystem, network, or native bindings.
struct SaveMigrationDescriptor {
    std::string id;
    std::string fromContentVersion;
    std::uint32_t fromSaveVersion = 0;
    std::string toContentVersion;
    std::uint32_t toSaveVersion = 0;
    std::string asset;
};

struct SaveMigrationTarget {
    std::string gameId;
    std::string packageFingerprint;
    std::string contentVersion;
    std::uint32_t saveVersion = 0;
};

using SaveMigrationReadText =
    std::function<std::optional<std::string>(std::string_view asset)>;

// Strict in-memory decoder used by the Player, save inspector, and fuzzers.
// The input is the authenticated JSON envelope (without the persistence-file
// magic/encryption wrapper).  Keeping this public avoids tools growing a
// second, weaker interpretation of the current versioned save envelope.
[[nodiscard]] std::optional<SaveSnapshot> ParseSaveEnvelope(
    std::string_view json, std::string_view sourcePath = "<memory-save>");

// The JSON envelope SaveSystem::Save writes for a snapshot (before the
// persistence-file magic and encryption), or nothing when the snapshot lacks
// its identity or holds state a save cannot keep. Tests compare states by it
// without touching the disk.
[[nodiscard]] std::optional<std::string> SerializeSaveEnvelope(
    const SaveSnapshot& snapshot, std::string_view diagnosticPath = "<memory-save>");

// A snapshot's state as sections of its save JSON, or nothing when it holds
// state a save cannot keep; and back (nothing when a section is malformed).
// The in-memory runtime program is not part of it.
[[nodiscard]] std::optional<SnapshotSections> SnapshotToSections(const SaveSnapshot& snapshot);
[[nodiscard]] std::optional<SaveSnapshot> SnapshotFromSections(const SnapshotSections& sections);

// Finds one unambiguous ordered chain and applies it to an isolated copy.
// Failure never mutates the source snapshot or the live RuntimeSession.
[[nodiscard]] Result<SaveSnapshot> MigrateSaveSnapshot(
    const SaveSnapshot& source, const SaveMigrationTarget& target,
    const std::vector<SaveMigrationDescriptor>& migrations,
    const SaveMigrationReadText& readText);

class SaveSystem {
public:
    void Configure(const std::string& directory, const crypto::Key* key);

    bool Save(int slot, const SaveSnapshot& snapshot);
    [[nodiscard]] std::optional<SaveSnapshot> Load(int slot) const;
    [[nodiscard]] SlotInfo Peek(int slot) const;
    [[nodiscard]] std::vector<SlotInfo> List(int count) const;
    bool Delete(int slot);
    // Copies a readable save over `to` (replacing what is there).
    bool Copy(int from, int to);
    // Moves a readable save to `to`; an occupied `to` swaps places with it.
    bool Move(int from, int to);
    // Rewrites the slot's comment (empty removes it), keeping everything else.
    bool SetComment(int slot, const std::string& comment);

    [[nodiscard]] std::string SlotPath(int slot) const;

private:
    std::string m_dir = "Save";
    bool m_encrypt = false;
    crypto::Key m_key{};
};

}
