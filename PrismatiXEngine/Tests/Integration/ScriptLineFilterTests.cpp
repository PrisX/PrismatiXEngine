// Engine.FilterLines (ctx.session.filterLines): the extensions' filters run
// in load order on each line; one that throws, answers with something other
// than a string or reaches for the engine leaves lines as they were and is
// reported once; without the runtime capability there is none.
#include "Engine/IO/VFS.h"
#include "Engine/Script/ScriptHost.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Tests/TestSupport/TestHarness.h"

#include <fstream>
#include <string>
#include <vector>

namespace {

void WriteExtension(const std::filesystem::path& folder, const std::string& id, const std::string& capabilities,
                    const std::string& script) {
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
    px::test::Suite suite("ScriptLineFilter");
    px::test::TempDirectory temp("script-line-filter");
    const auto extensions = temp.path / "Content" / "Extensions";
    std::filesystem::create_directories(extensions);
    // A glossary that spells a name out, and one that marks a speaker's lines.
    WriteExtension(extensions, "glossary", R"(["runtime"])", R"js(
        Engine.FilterLines((line) => line.text.includes("Aoi") ? line.text.replace("Aoi", "Aoi Kirishima") : undefined);
    )js");
    WriteExtension(extensions, "marker", R"(["runtime"])", R"js(
        Engine.FilterLines((line) => line.character === "mika" ? "[b]" + line.text + "[/b] (" + line.locale + ")" : line.text);
    )js");
    WriteExtension(extensions, "thrower", R"(["runtime"])", R"js(
        let calls = 0;
        Engine.FilterLines((line) => { calls++; if (line.text.includes("boom")) throw new Error("no"); return line.text; });
    )js");
    WriteExtension(extensions, "meddler", R"(["runtime"])", R"js(
        Engine.FilterLines((line) => { Engine.SetVariable("meddled", true, "session"); return "changed"; });
    )js");
    WriteExtension(extensions, "number", R"(["runtime"])", R"js(
        Engine.FilterLines(() => 42);
    )js");
    WriteExtension(extensions, "nocap", R"(["ui"])", R"js(
        try { Engine.FilterLines((line) => "x"); } catch (error) { Engine.log("refused " + error.message); }
    )js");
    px::io::VFS vfs;
    vfs.MountDirectory(temp.path.string());

    const auto host = [&](px::vn::VariableStore& variables, std::vector<std::string>& console,
                          const std::vector<std::string>& ids) {
        px::script::ScriptServices services;
        services.vfs = &vfs;
        services.variables = &variables;
        services.console = [&console](const px::script::ConsoleMessage& message) { console.push_back(message.text); };
        auto made = std::make_unique<px::script::ScriptHost>(services);
        for (const auto& id : ids)
            suite.Require(made->LoadExtensionManifest("Content/Extensions/" + id + ".pxextension"), id + " loads");
        return made;
    };
    const auto line = [](const std::string& text, const std::string& character = {}) {
        return px::vn::LineFilterInput{text, character, "line-1", "en-US", "line"};
    };

    suite.Run("the filters run in load order, each on what the one before gave", [&] {
        px::vn::VariableStore variables;
        std::vector<std::string> console;
        auto filters = host(variables, console, {"glossary", "marker"});
        suite.Expect(filters->HasLineFilter(), "it has filters", "");
        const auto spoken = filters->FilterLine(line("Hello, Aoi.", "mika"));
        suite.Expect(spoken == "[b]Hello, Aoi Kirishima.[/b] (en-US)", "both, glossary first", spoken);
        const auto narration = filters->FilterLine(line("Rain."));
        suite.Expect(narration == "Rain.", "undefined and the same text leave a line as it is", narration);
        suite.Expect(filters->FilterLine(line("Hello, Aoi.", "mika")) == spoken, "the same line, the same answer", "");
    });

    suite.Run("a filter that throws leaves that line as it was and is reported once", [&] {
        px::vn::VariableStore variables;
        std::vector<std::string> console;
        auto filters = host(variables, console, {"thrower", "marker"});
        const auto first = filters->FilterLine(line("boom", "mika"));
        const auto second = filters->FilterLine(line("boom again", "mika"));
        suite.Expect(first == "[b]boom[/b] (en-US)" && second == "[b]boom again[/b] (en-US)",
                     "the next filter still runs", first + " / " + second);
        std::size_t reports = 0;
        for (const auto& text : console) reports += text.find("PXJS7120") != std::string::npos ? 1 : 0;
        suite.Expect(reports == 1, "one report", std::to_string(reports));
        suite.Expect(filters->FilterLine(line("fine")) == "fine", "lines that do not throw still pass", "");
    });

    suite.Run("a filter may not reach the engine, nor answer with a number", [&] {
        px::vn::VariableStore variables;
        std::vector<std::string> console;
        auto filters = host(variables, console, {"meddler", "number"});
        const auto text = filters->FilterLine(line("Hello."));
        suite.Expect(text == "Hello." && variables.GetValue("meddled") == nullptr, "nothing changed", text);
        std::size_t reports = 0;
        for (const auto& message : console) reports += message.find("PXJS7120") != std::string::npos ? 1 : 0;
        suite.Expect(reports == 2, "both reported", std::to_string(reports));
    });

    suite.Run("without the runtime capability there is no filter", [&] {
        px::vn::VariableStore variables;
        std::vector<std::string> console;
        auto filters = host(variables, console, {"nocap"});
        bool refused = false;
        for (const auto& text : console) refused = refused || text.find("refused") != std::string::npos;
        suite.Expect(!filters->HasLineFilter() && refused && filters->FilterLine(line("Hi")) == "Hi",
                     "refused, lines unchanged", "");
    });
    return suite.Finish();
}
