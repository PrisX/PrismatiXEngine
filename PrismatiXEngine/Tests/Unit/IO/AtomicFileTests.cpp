#include "Engine/IO/AtomicFile.h"
#include "Engine/IO/Crypto.h"
#include "Engine/Progression/Persist.h"
#include "Engine/Progression/SaveSystem.h"
#include "Engine/Support/Utf8Path.h"
#include "Tests/TestSupport/TestHarness.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

std::string ReadText(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), {});
}

bool HasStagingFile(const std::filesystem::path& directory) {
    for (const auto& entry : std::filesystem::directory_iterator(directory))
        if (entry.path().filename().string().find(".tmp.") != std::string::npos) return true;
    return false;
}

int Generation(const px::progress::PersistLoadResult& loaded) {
    return loaded.Loaded() ? loaded.value->value("generation", -1) : -1;
}

#if defined(_WIN32)
// Opens `path` the way a scanner or a careless reader does: without letting
// anyone rename or delete it.
HANDLE HoldWithoutDeleteSharing(const std::filesystem::path& path, const DWORD share) {
    return CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
}
#endif

px::progress::SaveSnapshot SlotSnapshot(const std::string& chapter) {
    px::progress::SaveSnapshot snapshot;
    snapshot.gameId = "atomic-file-test";
    snapshot.packageFingerprint = std::string(64, 'a');
    snapshot.contentVersion = "1";
    snapshot.saveVersion = 1;
    snapshot.anchor = {"runtime-main", "line-1", "operation-1"};
    snapshot.scriptPath = "Runtime/main.pxir";
    snapshot.vm.scriptPath = snapshot.scriptPath;
    snapshot.chapter = chapter;
    return snapshot;
}

}  // namespace

int main() {
    px::test::Suite suite("AtomicFile");
    const auto key = px::crypto::DeriveKey("atomic-file-tests");

    suite.Run("ReplacesTheFileAndLeavesNoStagingFile", [&] {
        px::test::TempDirectory temp("atomic-file-replace");
        const auto path = temp.path / "nested" / "value.txt";
        suite.Require(static_cast<bool>(px::io::AtomicFile::WriteText(path, "first")),
                      "the first write creates the file and its directory");
        suite.Require(static_cast<bool>(px::io::AtomicFile::WriteText(path, "second")),
                      "the second write replaces it");
        suite.Equal("second", ReadText(path), "contents after the replacement");
        suite.Require(static_cast<bool>(px::io::AtomicFile::WriteText(path, "")),
                      "an empty write succeeds");
        suite.Equal("", ReadText(path), "contents after an empty write");
        suite.Expect(!HasStagingFile(path.parent_path()), "no temporary file is left behind");
        suite.Expect(static_cast<bool>(px::io::AtomicFile::SyncDirectory(path.parent_path())),
                     "the directory can be flushed");
    });

    for (const bool encrypted : {true, false}) {
        const std::string mode = encrypted ? "Encrypted" : "Plain";
        const px::crypto::Key* writer = encrypted ? &key : nullptr;

        suite.Run(mode + "WriteKeepsThePreviousGeneration", [&] {
            px::test::TempDirectory temp("persist-previous-generation");
            const std::string path = px::PathToUtf8(temp.path / "profile.dat");
            const auto previous = px::progress::PreviousGenerationPath(px::PathFromUtf8(path));
            suite.Require(px::progress::SaveJsonText(path, R"({"generation":1})", writer),
                          "the first generation is written");
            suite.Expect(!std::filesystem::exists(previous), "a new file has no previous generation");
            suite.Require(px::progress::SaveJsonText(path, R"({"generation":2})", writer),
                          "the second generation is written");
            suite.Expect(Generation(px::progress::LoadJsonWithFallback(path, writer)) == 2,
                         "the file holds the newest generation");
            suite.Expect(Generation(px::progress::LoadJsonPathWithFallback(previous, writer)) == 1,
                         "the previous generation holds the one before");
            suite.Expect(!HasStagingFile(temp.path), "no temporary file is left behind");
        });

        suite.Run(mode + "TruncatedFileFallsBackToThePreviousGeneration", [&] {
            px::test::TempDirectory temp("persist-truncated");
            const std::string path = px::PathToUtf8(temp.path / "save_1.pxsav");
            const auto native = px::PathFromUtf8(path);
            suite.Require(px::progress::SaveJsonText(path, R"({"generation":1})", writer) &&
                              px::progress::SaveJsonText(path, R"({"generation":2})", writer),
                          "two generations are written");
            std::filesystem::resize_file(native, std::filesystem::file_size(native) - 3);
            const auto torn = px::progress::LoadJsonWithFallback(path, writer);
            suite.Expect(Generation(torn) == 1 && torn.previousGeneration,
                         "a truncated file loads its previous generation");
            std::filesystem::resize_file(native, 0);
            const auto empty = px::progress::LoadJsonWithFallback(path, writer);
            suite.Expect(Generation(empty) == 1 && empty.previousGeneration,
                         "an emptied file loads its previous generation");

            suite.Require(px::progress::SaveJsonText(path, R"({"generation":3})", writer),
                          "a damaged file can be written over");
            const auto repaired = px::progress::LoadJsonWithFallback(path, writer);
            suite.Expect(Generation(repaired) == 3 && !repaired.previousGeneration,
                         "the new write is loaded");
            suite.Expect(Generation(px::progress::LoadJsonPathWithFallback(
                             px::progress::PreviousGenerationPath(native), writer)) == 1,
                         "the damaged file did not displace the last good generation");
        });

        suite.Run(mode + "BothGenerationsUnreadableFails", [&] {
            px::test::TempDirectory temp("persist-both-unreadable");
            const std::string path = px::PathToUtf8(temp.path / "config.dat");
            const auto native = px::PathFromUtf8(path);
            suite.Require(px::progress::SaveJsonText(path, R"({"generation":1})", writer) &&
                              px::progress::SaveJsonText(path, R"({"generation":2})", writer),
                          "two generations are written");
            std::filesystem::resize_file(native, 1);
            std::filesystem::resize_file(px::progress::PreviousGenerationPath(native), 1);
            const auto loaded = px::progress::LoadJsonWithFallback(path, writer);
            suite.Expect(loaded.status == px::progress::PersistLoadStatus::Failed,
                         "a file with no readable generation is a failure, not a missing file");
        });
    }

    suite.Run("SavingOverAnUnreadableFileKeepsItAsABackup", [&] {
        px::test::TempDirectory temp("persist-unreadable-backup");
        const std::string path = px::PathToUtf8(temp.path / "profile.dat");
        const auto native = px::PathFromUtf8(path);
        suite.Require(px::progress::SaveJsonText(path, R"({"generation":1})", &key) &&
                          px::progress::SaveJsonText(path, R"({"generation":2})", &key),
                      "two generations are written");
        std::filesystem::resize_file(native, std::filesystem::file_size(native) / 2);
        const std::string torn = ReadText(native);
        const auto loaded = px::progress::LoadJsonWithFallback(path, &key);
        suite.Require(Generation(loaded) == 1 && loaded.previousGeneration,
                      "the torn file loads its previous generation");
        suite.Require(px::progress::SaveJsonText(path, R"({"generation":3})", &key),
                      "the torn file is written over");
        auto backup = native;
        backup += ".unreadable.bak";
        suite.Expect(std::filesystem::exists(backup) && ReadText(backup) == torn,
                     "the file this build could not read was kept, byte for byte");
        suite.Expect(Generation(px::progress::LoadJsonPathWithFallback(
                         px::progress::PreviousGenerationPath(native), &key)) == 1,
                     "the previous generation is still the last good one");
        suite.Expect(Generation(px::progress::LoadJsonWithFallback(path, &key)) == 3,
                     "the new write is loaded");
    });

#if defined(_WIN32) || (!defined(__EMSCRIPTEN__) && !defined(__ANDROID__))
    suite.Run("ReadErrorDoesNotFallBack", [&] {
        px::test::TempDirectory temp("persist-read-error");
        const std::string path = px::PathToUtf8(temp.path / "config.dat");
        const auto native = px::PathFromUtf8(path);
        suite.Require(px::progress::SaveJsonText(path, R"({"generation":1})", &key) &&
                          px::progress::SaveJsonText(path, R"({"generation":2})", &key),
                      "two generations are written");
#if defined(_WIN32)
        const HANDLE held = HoldWithoutDeleteSharing(native, 0);
        suite.Require(held != INVALID_HANDLE_VALUE, "the file is held exclusively");
        const auto loaded = px::progress::LoadJsonWithFallback(path, &key);
        CloseHandle(held);
#else
        if (geteuid() == 0) return;  // root reads a file whatever its mode
        chmod(native.c_str(), 0);
        const auto loaded = px::progress::LoadJsonWithFallback(path, &key);
        chmod(native.c_str(), 0600);
#endif
        suite.Expect(loaded.status == px::progress::PersistLoadStatus::Failed && !loaded.previousGeneration,
                     "a file that cannot be opened is an error, not a reason to load an older one");
    });
#endif

#if defined(_WIN32)
    suite.Run("ReplacementWaitsForABriefReader", [&] {
        px::test::TempDirectory temp("persist-brief-reader");
        const std::string path = px::PathToUtf8(temp.path / "save_4.pxsav");
        const auto native = px::PathFromUtf8(path);
        suite.Require(px::progress::SaveJsonText(path, R"({"generation":1})", &key),
                      "the first generation is written");
        const HANDLE held = HoldWithoutDeleteSharing(native, FILE_SHARE_READ);
        suite.Require(held != INVALID_HANDLE_VALUE, "a reader holds the file");
        std::thread release([held] {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            CloseHandle(held);
        });
        const bool written = px::progress::SaveJsonText(path, R"({"generation":2})", &key);
        release.join();
        suite.Expect(written && Generation(px::progress::LoadJsonWithFallback(path, &key)) == 2,
                     "the replacement is retried until the reader lets go");
    });
#endif

    suite.Run("MoveOntoAnOccupiedSlotSwapsWithoutPreviousGenerations", [&] {
        px::test::TempDirectory temp("save-slot-swap");
        px::progress::SaveSystem saves;
        saves.Configure(px::PathToUtf8(temp.path), &key);
        suite.Require(saves.Save(1, SlotSnapshot("one-old")) && saves.Save(1, SlotSnapshot("one")) &&
                          saves.Save(2, SlotSnapshot("two-old")) && saves.Save(2, SlotSnapshot("two")),
                      "two slots with previous generations are written");
        const auto first = px::PathFromUtf8(saves.SlotPath(1));
        const auto second = px::PathFromUtf8(saves.SlotPath(2));
        suite.Require(saves.Move(1, 2), "the saves swap");
        suite.Expect(saves.Peek(1).chapter == "two" && saves.Peek(2).chapter == "one",
                     "each slot holds the other save");
        suite.Expect(!std::filesystem::exists(px::progress::PreviousGenerationPath(first)) &&
                         !std::filesystem::exists(px::progress::PreviousGenerationPath(second)),
                     "no slot keeps a previous generation of the other save");
        suite.Require(saves.Save(2, SlotSnapshot("one-later")), "slot 2 is saved again");
        std::filesystem::resize_file(second, 0);
        suite.Require(saves.Peek(2).previousGeneration, "slot 2 now reads only its previous generation");
        suite.Expect(!saves.Move(2, 1) && saves.Peek(1).chapter == "two" &&
                         std::filesystem::exists(px::progress::PreviousGenerationPath(second)),
                     "a damaged save does not swap, so its previous generation survives");
#if defined(_WIN32)
        suite.Require(saves.Save(2, SlotSnapshot("two-again")), "the damaged slot is saved over");
        const HANDLE held = HoldWithoutDeleteSharing(first, FILE_SHARE_READ | FILE_SHARE_WRITE);
        suite.Require(held != INVALID_HANDLE_VALUE, "a reader holds slot 1");
        const bool moved = saves.Move(1, 2);
        CloseHandle(held);
        suite.Expect(!moved && saves.Peek(1).chapter == "two" && saves.Peek(2).chapter == "two-again",
                     "a swap that cannot finish puts both saves back");
#endif
    });

    suite.Run("MoveToAnEmptySlotTakesThePreviousGeneration", [&] {
        px::test::TempDirectory temp("save-slot-move");
        px::progress::SaveSystem saves;
        saves.Configure(px::PathToUtf8(temp.path), &key);
        suite.Require(saves.Save(1, SlotSnapshot("older")) && saves.Save(1, SlotSnapshot("newer")),
                      "a slot with a previous generation is written");
        suite.Require(saves.Move(1, 3), "the save moves");
        const auto target = px::PathFromUtf8(saves.SlotPath(3));
        suite.Expect(std::filesystem::exists(px::progress::PreviousGenerationPath(target)) &&
                         !std::filesystem::exists(px::progress::PreviousGenerationPath(
                             px::PathFromUtf8(saves.SlotPath(1)))),
                     "the previous generation moves with it");
        std::filesystem::resize_file(target, 1);
        const auto info = saves.Peek(3);
        suite.Expect(info.chapter == "older" && info.previousGeneration,
                     "the slot reports that it shows its previous generation");
        const auto loaded = saves.Load(3);
        suite.Expect(loaded && loaded->fromPreviousGeneration, "so does the loaded save");
    });

    suite.Run("DeletedFileStaysDeleted", [&] {
        px::test::TempDirectory temp("persist-deleted");
        const std::string path = px::PathToUtf8(temp.path / "save_2.pxsav");
        const auto native = px::PathFromUtf8(path);
        const auto previous = px::progress::PreviousGenerationPath(native);
        suite.Require(px::progress::SaveJsonText(path, R"({"generation":1})", &key) &&
                          px::progress::SaveJsonText(path, R"({"generation":2})", &key),
                      "two generations are written");
        std::filesystem::remove(native);
        suite.Expect(px::progress::LoadJsonWithFallback(path, &key).status ==
                         px::progress::PersistLoadStatus::Missing,
                     "a previous generation does not bring a deleted file back");
        suite.Require(px::progress::SaveJsonText(path, R"({"generation":3})", &key),
                      "a new file is written in its place");
        suite.Expect(!std::filesystem::exists(previous),
                     "the deleted file's previous generation is not kept for the new one");
    });

    suite.Run("OtherKeyIsNotTakenForAReadableGeneration", [&] {
        px::test::TempDirectory temp("persist-other-key");
        const std::string path = px::PathToUtf8(temp.path / "save_3.pxsav");
        const auto other = px::crypto::DeriveKey("another-game");
        suite.Require(px::progress::SaveJsonText(path, R"({"generation":1})", &other),
                      "a file of another key is written");
        suite.Require(px::progress::SaveJsonText(path, R"({"generation":2})", &key),
                      "it is replaced with this key");
        suite.Expect(!std::filesystem::exists(px::progress::PreviousGenerationPath(px::PathFromUtf8(path))),
                     "a file this key cannot read is not kept as a previous generation");
    });

    return suite.Finish();
}
