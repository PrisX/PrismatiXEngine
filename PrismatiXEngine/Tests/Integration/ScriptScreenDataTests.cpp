// ctx.ui.setData: an extension publishes data the project's screens bind
// to, under "ext." only, live (never journaled), defining a path on its
// first write and updating it after. The paths its manifest declares
// (uiData) hold their type's empty value until it does, and a declared data
// file the game lacks reads as its default, with one warning (PXJS7002).
#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/IO/VFS.h"
#include "Engine/Script/ScriptHost.h"
#include "Engine/UI/GalgameUI.h"
#include "Tests/TestSupport/TestHarness.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace {

px::script::ScriptServices ScreenServices(px::ui::GalgameUI& screens) {
    px::script::ScriptServices services;
    services.setUiData = [&screens](const std::string& path, const px::Variant& value) {
        if (screens.HasUiData(path)) return screens.UpdateUiData(path, value);
        return screens.DefineUiData(path, value.Clone());
    };
    services.readUiData = [&screens](const std::string& path) -> std::optional<px::Variant> {
        if (!screens.HasUiData(path)) return std::nullopt;
        auto value = screens.ReadUiData(path);
        if (!value) return std::nullopt;
        return value.Value().Clone();
    };
    return services;
}

std::string Text(const px::ui::GalgameUI& screens, const std::string& path) {
    const auto value = screens.ReadUiData(path);
    const auto* text = value ? value.Value().TryGet<std::string>() : nullptr;
    return text ? *text : std::string("<missing>");
}

}  // namespace

int main() {
    px::test::Suite suite("ScriptScreenData");

    suite.Run("an extension publishes and updates screen data under ext.", [&] {
        px::ui::GalgameUI screens;
        px::script::ScriptHost host(ScreenServices(screens));
        suite.Require(host.RunString(R"js(
            if (Engine.SetUiData("ext.map.title", "桜丘町") !== true) throw new Error("first write");
            if (Engine.GetUiData("ext.map.title") !== "桜丘町") throw new Error("read back");
            Engine.SetUiData("ext.map.spots", [{key: 0, text: "学校", rect: {x: 1, y: 2, width: 3, height: 4}}]);
            Engine.SetUiData("ext.map.title", "Sakuragaoka");
            if (Engine.GetUiData("ext.map.none") !== null) throw new Error("absent path");
        )js", "screen-data.js"), "ui data round-trips through the host");
        suite.Expect(Text(screens, "ext.map.title") == "Sakuragaoka", "a later write updates the screen data", "");
        const auto spots = screens.ReadUiData("ext.map.spots");
        const auto* list = spots ? spots.Value().AsArray() : nullptr;
        suite.Expect(list && list->size() == 1, "arrays reach the screens as arrays (ItemsPlaced sources)", "");
    });

    suite.Run("a whole JavaScript number is a Number, so a later fraction replaces it", [&] {
        px::ui::GalgameUI screens;
        px::script::ScriptHost host(ScreenServices(screens));
        suite.Require(host.RunString(R"js(
            if (Engine.SetUiData("ext.mini.timePercent", 100) !== true) throw new Error("whole");
            if (Engine.SetUiData("ext.mini.timePercent", 66.5) !== true) throw new Error("fraction");
            if (Engine.GetUiData("ext.mini.timePercent") !== 66.5) throw new Error("read back");
        )js", "screen-data-numbers.js"), "a whole number then a fraction at one path are both written");
        const auto value = screens.ReadUiData("ext.mini.timePercent");
        suite.Expect(value && value.Value().Type() == px::VariantType::Number,
                     "the path holds a Number, the type a ProgressBar takes", "");
    });

    suite.Run("the Player's own data is not an extension's to write", [&] {
        px::ui::GalgameUI screens;
        px::script::ScriptHost host(ScreenServices(screens));
        suite.Require(host.RunString(R"js(
            for (const path of ["dialogue.speaker", "ext.", "extension.x", "settings.textScale"]) {
                let refused = false;
                try { Engine.SetUiData(path, "x"); } catch (error) { refused = error instanceof RangeError; }
                if (!refused) throw new Error("not refused: " + path);
            }
        )js", "screen-data-refused.js"), "paths outside ext.<name> are refused with a RangeError");
        suite.Expect(!screens.HasUiData("dialogue.speaker") || Text(screens, "dialogue.speaker") != "x",
                     "nothing was written", "");
    });

    suite.Run("an extension shows a short notice in the HUD", [&] {
        std::string shown;
        float seconds = 0.0f;
        px::script::ScriptServices services;
        services.showNotice = [&](const std::string& text, const float duration) {
            shown = text;
            seconds = duration;
            return true;
        };
        px::script::ScriptHost host(services);
        suite.Require(host.RunString(R"js(
            if (Engine.ShowNotice("新的 TIPS：蒼月", 2.5) !== true) throw new Error("shown");
            for (const bad of [[""], ["x", 0], ["x", 61]]) {
                let refused = false;
                try { Engine.ShowNotice(...bad); } catch (error) { refused = true; }
                if (!refused) throw new Error("not refused: " + JSON.stringify(bad));
            }
        )js", "screen-notice.js"), "notify reaches the host and checks its arguments");
        suite.Expect(shown == "新的 TIPS：蒼月" && seconds == 2.5f, "the text and duration reach the HUD", shown);
    });

    suite.Run("an extension declares a story overlay route", [&] {
        std::string declared;
        px::script::ScriptServices services;
        services.defineStoryOverlay = [&](const std::string& route) {
            declared = route;
            return true;
        };
        px::script::ScriptHost host(services);
        suite.Require(host.RunString(R"js(
            if (Engine.DefineOverlay("phone") !== true) throw new Error("declared");
            let refused = false;
            try { Engine.DefineOverlay(""); } catch (error) { refused = true; }
            if (!refused) throw new Error("an empty route is refused");
        )js", "screen-overlay.js"), "defineOverlay reaches the host");
        suite.Expect(declared == "phone", "the route reaches the Player", declared);
    });

    suite.Run("declared ui data is empty until published; a missing data file reads as its default", [&] {
        px::test::TempDirectory temp("script-screen-data-defaults");
        const auto folder = temp.path / "Extensions" / "glossary";
        std::filesystem::create_directories(folder);
        std::ofstream(folder / "main.js") << R"js(
            const text = Engine.ResourceExists("Content/Glossary/glossary.json")
                ? Engine.ReadResourceText("Content/Glossary/glossary.json") : "absent";
            Engine.SetUiData("ext.glossary.read", text);
            Engine.SetUiData("ext.glossary.heading", "用語集");
        )js";
        std::ofstream(folder / "glossary.pxextension")
            << R"({"format":"PrismatiXExtension","schemaRevision":1,"language":"javascript","id":"glossary",)"
            << R"("version":"1.0.0","requiredEngineVersion":"^0.1.0","entry":"main.js","capabilities":["runtime","ui"],)"
            << R"("commands":[],"actions":[],"uiData":{"ext.glossary.heading":{"type":"string"},)"
            << R"("ext.glossary.count":{"type":"integer"},"ext.glossary.share":{"type":"number"},)"
            << R"("ext.glossary.open":{"type":"boolean"},"ext.glossary.entries":{"type":"list"},)"
            << R"("ext.glossary.entry":{"type":"object"},"ext.glossary.read":{"type":"string"},)"
            << R"("other.path":{"type":"string"}},"data":[{"path":"Content/Glossary/glossary.json",)"
            << R"("default":{"entries":[]}},{"path":"Content/Glossary/present.json","default":{}}]})";
        std::filesystem::create_directories(temp.path / "Content" / "Glossary");
        std::ofstream(temp.path / "Content" / "Glossary" / "present.json") << "{}";
        px::io::VFS vfs;
        vfs.MountDirectory(temp.path.string());
        px::ui::GalgameUI screens;
        auto services = ScreenServices(screens);
        services.vfs = &vfs;
        // Its count is published before it loads (a save restored, a reload):
        // the declared empty value never replaces it.
        (void)screens.DefineUiData("ext.glossary.count", px::Variant(std::int64_t{7}));
        std::vector<px::diag::Diagnostic> emitted;
        px::diag::Global().SetListener([&emitted](const px::diag::Diagnostic& item) { emitted.push_back(item); });
        px::script::ScriptHost host(services);
        const bool loaded = host.LoadExtensionManifest("Extensions/glossary/glossary.pxextension");
        px::diag::Global().SetListener({});
        suite.Require(loaded, "the extension loads without its data file");
        suite.Expect(Text(screens, "ext.glossary.read") == R"({"entries":[]})",
                     "the missing file exists and reads as its declared default", Text(screens, "ext.glossary.read"));
        const auto count = screens.ReadUiData("ext.glossary.count");
        const auto* counted = count ? count.Value().TryGet<std::int64_t>() : nullptr;
        suite.Expect(Text(screens, "ext.glossary.heading") == "用語集" && counted && *counted == 7,
                     "what it publishes, and what was there before it loaded, are kept", "");
        const auto type = [&](const std::string& path) {
            const auto value = screens.ReadUiData(path);
            return value ? value.Value().Type() : px::VariantType::Null;
        };
        suite.Expect(type("ext.glossary.share") == px::VariantType::Number &&
                         type("ext.glossary.open") == px::VariantType::Bool &&
                         type("ext.glossary.entries") == px::VariantType::Array &&
                         type("ext.glossary.entry") == px::VariantType::Object,
                     "each declared path it has not published holds its type's empty value", "");
        suite.Expect(!screens.HasUiData("other.path"), "a declaration outside ext. defines nothing", "");
        const auto warnings = std::ranges::count_if(emitted, [](const px::diag::Diagnostic& item) {
            return item.code == "PXJS7002";
        });
        const auto warning = std::ranges::find_if(emitted, [](const px::diag::Diagnostic& item) {
            return item.code == "PXJS7002";
        });
        suite.Expect(warnings == 1 && warning->severity == px::diag::Severity::Warning &&
                         warning->message.find("Content/Glossary/glossary.json") != std::string::npos,
                     "one warning names the missing file; the present one is not reported",
                     std::to_string(warnings));
    });

    suite.Run("a host without screens answers false", [&] {
        px::script::ScriptHost host(px::script::ScriptServices{});
        suite.Require(host.RunString(R"js(
            if (Engine.SetUiData("ext.map.title", "x") !== false) throw new Error("expected false");
            if (Engine.GetUiData("ext.map.title") !== null) throw new Error("expected null");
            if (Engine.ShowNotice("x") !== false) throw new Error("no HUD, no notice");
            if (Engine.DefineOverlay("phone") !== false) throw new Error("no overlays here");
        )js", "screen-data-none.js"), "setData is false and getData null without screens");
    });

    return suite.Finish();
}
