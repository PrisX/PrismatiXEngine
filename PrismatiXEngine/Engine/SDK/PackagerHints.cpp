#include "Engine/SDK/PackagerInternal.h"

#include <charconv>

namespace px::sdk::packager {
namespace {

int HintNumber(const std::string_view code, const std::string_view prefix) {
    if (!code.starts_with(prefix)) return -1;
    int value = -1;
    const auto digits = code.substr(prefix.size());
    std::from_chars(digits.data(), digits.data() + digits.size(), value);
    return value;
}

// The compiled story or project the CLI built cannot be read by this
// Packager: they come from different PrismatiX builds, or the build output
// was changed by hand.
constexpr std::string_view kHintRebuild =
    "Build the game again (prismatix build); if it repeats, the CLI and the "
    "Player/Packager are different PrismatiX versions: run prismatix doctor.";
constexpr std::string_view kHintRequest =
    "The CLI and this Packager are different PrismatiX versions or the request was edited: run "
    "prismatix doctor, then pack again.";
constexpr std::string_view kHintFiles =
    "A file changed or disappeared while packing (a sync or backup tool, or an editor saving): "
    "wait for it to finish and pack again.";
constexpr std::string_view kHintOutput =
    "Close the game and any window showing the output folder, then pack again; if it repeats, "
    "pack into another folder with --output.";
constexpr std::string_view kHintRuntime =
    "The PrismatiX runtime looks incomplete: run prismatix doctor, which says how to reinstall it.";
constexpr std::string_view kHintDistribution =
    "This folder is not a complete package from this PrismatiX version: pack the game again.";

}  // namespace

std::string_view PackagerHint(const std::string_view code) {
    if (code.starts_with("PXSDKIR") || code.starts_with("PXSDKMAP")) return kHintRebuild;
    const int number = HintNumber(code, "PXPKG");
    switch (number) {
        case 1208: return "The build folder is missing or unreadable: build the game again (prismatix build).";
        case 1209: return kHintRuntime;
        case 1214: case 1215: case 1216: case 1305: return kHintFiles;
        case 1232: case 1233: case 1234: case 1235: case 1236:
            return "Fix the saveMigrations entry of prismatix.json named here (docs/shipping.md, save "
                   "compatibility), then pack again.";
        case 1244: return "Add the defaultLocale of prismatix.json to its supportedLocales.";
        case 1245: case 1247: case 1248: case 1249: case 1250: case 1251:
            return "Build the extension again (prismatix build), or remove it from extensions in prismatix.json.";
        case 1264: case 1265:
            return "Run prismatix add fonts to give each language its font, or list 1 to 16 font files "
                   "of the project in the locale's fontChain.";
        case 1266: return "Save the locale file named here as UTF-8 text (Content/Localization).";
        case 1267: return kHintRuntime;
        case 1268:
            return "Run prismatix add fonts to give the language its own font; if the characters are still "
                   "missing, add a font that has them to the locale's fontChain (prismatix validate lists "
                   "each character and its line).";
        case 1269: return "Use a distribution executableName of at most 64 bytes without \\ / : * ? \" < > | or an extension.";
        case 1270: return "Point distribution.icon at a .ico or .png file in the project.";
        case 1271: return "Replace the damaged font named here with a fresh copy of the file.";
        case 1306: case 1309: case 1310: case 1319: return kHintRuntime;
        case 1330:
            return "The runtime's notices do not cover a library it ships: reinstall the PrismatiX runtime "
                   "(prismatix doctor says how), or rebuild it so cmake/PrismatiXRuntimeNotices.cmake maps it.";
        case 1332:
            return "The runtime was built without its notice map: rebuild it (the PrismatiXRuntimeNotices target "
                   "writes share/PrismatiX/notice-map.json on every platform) or reinstall it (prismatix doctor "
                   "says how).";
        case 1333:
            return "The notices do not match the libraries the game ships: rebuild the runtime so "
                   "cmake/PrismatiXRuntimeNotices.cmake writes them again, and never edit notice-map.json by hand.";
        case 1331:
            return "Pack with an installed PrismatiX runtime (prismatix doctor finds it), or build the engine's "
                   "PrismatiXRuntimeNotices target so its build tree has share/PrismatiX.";
        case 1300: case 1314: return "Packing was stopped; start it again when you are ready.";
        default: break;
    }
    if (number >= 1099 && number <= 1120) return kHintRequest;
    if (number >= 1201 && number <= 1292) {
        // The request's own shape (paths, ids, options) or the compiled data.
        if (number <= 1213 || (number >= 1218 && number <= 1222) || number == 1225 ||
            number == 1226 || number == 1227 || number == 1240 || number == 1241 ||
            number == 1242 || number == 1243 || number >= 1272)
            return kHintRequest;
        return kHintRebuild;
    }
    if (number >= 1300 && number <= 1320) return kHintOutput;
    if (number >= 1400 && number <= 1427) return kHintDistribution;
    if (number >= 1500 && number <= 1511)
        return "Fix the custom effect named here (docs/shipping.md, custom effects) or remove it, then pack again.";
    return {};
}

}  // namespace px::sdk::packager
