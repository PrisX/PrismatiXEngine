// ctx.state.defineGlobal: an extension's player-global values live in the
// profile under the extension's own id (never another's), survive the
// profile's own round trip, tell the host to write the profile, need the
// "persistence" capability and are absent in a host without a profile.
#include "Engine/IO/VFS.h"
#include "Engine/Progression/GlobalProfile.h"
#include "Engine/Script/ScriptHost.h"
#include "Tests/TestSupport/TestHarness.h"

#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

namespace {

void WriteExtension(const std::filesystem::path& folder, const std::string& id,
                    const std::string& capabilities, const std::string& script) {
    std::ofstream(folder / (id + ".js")) << script;
    std::ofstream(folder / (id + ".pxextension"))
        << R"({"format":"PrismatiXExtension","schemaRevision":1,"language":"javascript","id":")" << id
        << R"(","version":"1.0.0","requiredEngineVersion":"^0.1.0","entry":")" << id
        << R"(.js","capabilities":)" << capabilities
        << R"(,"safety":{"previewSafe":true,"deterministic":true,"seekSafe":true,"rollbackSafe":true},)"
        << R"("commands":[],"actions":[]})";
}

}  // namespace

int main() {
    px::test::Suite suite("ScriptGlobalData");
    px::test::TempDirectory temp("script-global-data");
    const auto extensions = temp.path / "Content" / "Extensions";
    std::filesystem::create_directories(extensions);
    WriteExtension(extensions, "tips", R"(["runtime","persistence"])", R"js(
        if (Engine.GetProfileData("unlocked") !== null) throw new Error("nothing is kept yet");
        if (Engine.SetProfileData("unlocked", {version: 1, value: ["蒼月"]}) !== true)
            throw new Error("the profile keeps it");
        const back = Engine.GetProfileData("unlocked");
        if (back.version !== 1 || back.value[0] !== "蒼月") throw new Error("read back");
    )js");
    WriteExtension(extensions, "other", R"(["runtime","persistence"])", R"js(
        if (Engine.GetProfileData("unlocked") !== null) throw new Error("another extension's value leaked");
        Engine.SetProfileData("unlocked", {version: 1, value: []});
    )js");
    WriteExtension(extensions, "denied", R"(["runtime"])", R"js(
        let refused = false;
        try { Engine.SetProfileData("x", 1); } catch (error) { refused = true; }
        if (!refused) throw new Error("persistence was not required");
    )js");
    WriteExtension(extensions, "preview", R"(["runtime","persistence"])", R"js(
        if (Engine.SetProfileData("x", 1) !== false) throw new Error("a host without a profile keeps nothing");
        if (Engine.GetProfileData("x") !== null) throw new Error("and reads nothing");
    )js");
    px::io::VFS vfs;
    vfs.MountDirectory(temp.path.string());

    suite.Run("each extension keeps its own values in the profile", [&] {
        px::progress::GlobalProfile profile;
        int changed = 0;
        px::script::ScriptServices services;
        services.vfs = &vfs;
        services.profile = &profile;
        services.profileChanged = [&changed] { ++changed; };
        px::script::ScriptHost host(services);
        suite.Require(host.LoadExtensionManifest("Content/Extensions/tips.pxextension"), "tips loads and writes");
        suite.Require(host.LoadExtensionManifest("Content/Extensions/other.pxextension"),
                      "another extension does not see it");
        suite.Expect(changed == 2, "each write asks the host to write the profile", std::to_string(changed));
        const auto* tips = profile.ExtensionData("tips/unlocked");
        const auto* other = profile.ExtensionData("other/unlocked");
        suite.Expect(tips && other && tips->AsObject() && other->AsObject(),
                     "the values are kept under <extension>/<id>", "");

        // The profile file keeps them; an older profile without them still reads.
        const nlohmann::json encoded = profile.ToJson();
        suite.Expect(encoded.contains("extensions") && encoded["extensions"].contains("tips/unlocked"),
                     "profile JSON has an extensions object", encoded.dump());
        px::progress::GlobalProfile reread;
        suite.Require(reread.ApplyJson(encoded), "the profile reads back");
        const auto* kept = reread.ExtensionData("tips/unlocked");
        const auto* object = kept ? kept->AsObject() : nullptr;
        const auto value = object ? object->find("value") : decltype(object->find("value")){};
        const auto* list = object && value != object->end() ? value->second.AsArray() : nullptr;
        suite.Expect(list && list->size() == 1 && list->front().TryGet<std::string>() &&
                         *list->front().TryGet<std::string>() == "蒼月",
                     "the value survives the profile round trip", "");
        nlohmann::json older = encoded;
        older.erase("extensions");
        px::progress::GlobalProfile old;
        suite.Expect(old.ApplyJson(older) && old.ExtensionDataEntries().empty(),
                     "a profile written before extensions kept values still reads", "");
        suite.Expect(reread.SetExtensionData("tips/unlocked", px::Variant{}) &&
                         reread.ExtensionData("tips/unlocked") == nullptr,
                     "null removes a value", "");
    });

    suite.Run("global values need the persistence capability", [&] {
        px::progress::GlobalProfile profile;
        px::script::ScriptServices services;
        services.vfs = &vfs;
        services.profile = &profile;
        px::script::ScriptHost host(services);
        suite.Require(host.LoadExtensionManifest("Content/Extensions/denied.pxextension"),
                      "the call is refused without persistence");
        suite.Expect(profile.ExtensionDataEntries().empty(), "nothing was written", "");
    });

    suite.Run("a host without a profile keeps nothing", [&] {
        px::script::ScriptServices services;
        services.vfs = &vfs;
        px::script::ScriptHost host(services);
        suite.Require(host.LoadExtensionManifest("Content/Extensions/preview.pxextension"),
                      "set answers false and get null");
    });

    return suite.Finish();
}
