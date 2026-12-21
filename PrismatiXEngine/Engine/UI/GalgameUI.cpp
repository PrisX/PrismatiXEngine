// GalgameUI: the built-in screens' controller: templates and routes, UI data
// and actions, runtime state and the frame. What each screen shows (HUD,
// backlog, saves, gallery, settings) is in GalgameUIScreens.cpp.
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/TextTemplate.h"

#include <SDL3/SDL_scancode.h>
#include "Engine/UI/GalgameUIInternal.h"
#include "Engine/Text/Typography.h"
#include "Engine/UI/BuiltinUiPackage.h"
#include "Engine/UI/StockText.h"
#include "Engine/UI/Actions/BuiltInActionProvider.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Diagnostics/FrameProfiler.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/PlatformInfo.h"
#include "Engine/UI/Layout.h"
#include "Engine/UI/UiApplication.h"
#include "Engine/UI/UiSlots.h"
#include "Engine/UI/VirtualizedView.h"
#include "Engine/UI/Widgets.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <utility>

namespace px::ui {
namespace {
Status EmitStatus(const Status& status) {
    for (const auto& diagnostic : status.Diagnostics()) diag::Emit(diagnostic);
    return status;
}
std::string_view ScreenId(const GalgameUI::Screen screen) {
    switch (screen) {
        case GalgameUI::Screen::Title: return "title";
        case GalgameUI::Screen::HUD: return "hud";
        case GalgameUI::Screen::Backlog: return "backlog";
        case GalgameUI::Screen::Save: return "save";
        case GalgameUI::Screen::Load: return "load";
        case GalgameUI::Screen::Gallery: return "gallery";
        case GalgameUI::Screen::Settings: return "settings";
        case GalgameUI::Screen::Video: return "video";
        case GalgameUI::Screen::Licenses: return "licenses";
        case GalgameUI::Screen::Custom: return {};
    }
    return {};
}
std::optional<GalgameUI::Screen> ScreenFromId(const std::string_view id) {
    for (const auto screen : {GalgameUI::Screen::Title, GalgameUI::Screen::HUD,
                              GalgameUI::Screen::Backlog, GalgameUI::Screen::Save,
                              GalgameUI::Screen::Load, GalgameUI::Screen::Gallery,
                              GalgameUI::Screen::Settings, GalgameUI::Screen::Video,
                              GalgameUI::Screen::Licenses})
        if (ScreenId(screen) == id) return screen;
    return std::nullopt;
}
}  // namespace

GalgameUI::GalgameUI() {
    m_context.SetDiagnosticOverlayEnabled(true);
    (void)m_viewModel.Define("dialogue.speaker", Variant(std::string{}), true);
    (void)m_viewModel.Define("dialogue.text", Variant(std::string{}), true);
    (void)m_viewModel.Define("chapter.title", Variant(std::string{}), true);
    (void)m_viewModel.Define("music.title", Variant(std::string{}), true);
    // True when the player is using touch (Input::TouchActive), so TSX can
    // show touch-friendly variants.
    (void)m_viewModel.Define("platform.touch", Variant(false), true);
    // The device the game runs on, fixed for the session: "windows",
    // "macos", "linux", "android" or "ios", plus mobile/desktop booleans
    // for visibleWhen/enabledWhen (a phone has no windowed mode, ...).
    const PlatformInfo platform = CurrentPlatform();
    (void)m_viewModel.Define("platform.os", Variant(std::string(platform.os)), true);
    (void)m_viewModel.Define("platform.mobile", Variant(platform.mobile), true);
    (void)m_viewModel.Define("platform.desktop", Variant(!platform.mobile), true);
    // The save/load slots: an authored slot template binds this collection.
    VariantArray initialSlots;
    initialSlots.reserve(12);
    for (std::size_t slot = 0; slot < 12; ++slot) {
        initialSlots.emplace_back(VariantObject{
            {"key", Variant(std::string("slot-") + std::to_string(slot))},
            {"number", Variant(slot < 9 ? std::string("0") + std::to_string(slot + 1) : std::to_string(slot + 1))},
            {"argument", Variant(std::to_string(slot))},
            {"image", Variant(std::string{})},
            {"occupied", Variant(false)},
            {"title", Variant(std::string{})},
            {"subtitle", Variant(std::string{})},
            {"comment", Variant(std::string{})},
            {"pending", Variant(false)},
            {"enabled", Variant(false)},
        });
    }
    // A save.copy / save.move waiting for its target, and save.comment.
    for (const char* field : {"visible", "copy", "move"})
        (void)m_viewModel.Define(std::string("saveLoad.pending.") + field, Variant(false), true);
    (void)m_viewModel.Define("saveLoad.pending.slot", Variant(std::string{}), true);
    (void)m_viewModel.Define("saveLoad.comment.visible", Variant(false), true);
    (void)m_viewModel.Define("saveLoad.comment.slot", Variant(std::string{}), true);
    (void)m_viewModel.Define("saveLoad.slots", Variant(std::move(initialSlots)), true);
    (void)m_viewModel.Define("gallery.items", Variant(VariantArray{}), true);
    (void)m_viewModel.Define("dialogue.choices", Variant(VariantArray{}), true);
    (void)m_viewModel.Define("dialogue.nvl", Variant(false), true);
    (void)m_viewModel.Define("dialogue.face", Variant(std::string{}), true);
    // Booleans for authored HUDs: a name plate that hides during narration,
    // a click-wait glyph, and auto/skip indicators.
    (void)m_viewModel.Define("dialogue.hasSpeaker", Variant(false), true);
    // The speaking character's nameStyle.plate, for an Image bound to it.
    (void)m_viewModel.Define("dialogue.speakerPlate", Variant(std::string{}), true);
    (void)m_viewModel.Define("dialogue.hasSpeakerPlate", Variant(false), true);
    (void)m_viewModel.Define("dialogue.waiting", Variant(false), true);
    // A timed Story choice: up or not, the share of time left (1 to 0) and
    // the whole seconds left, for a countdown bar or number.
    (void)m_viewModel.Define("dialogue.choiceTimed", Variant(false), true);
    (void)m_viewModel.Define("dialogue.choiceTimeLeft", Variant(0.0), true);
    // The same share as 0 to 100, the range a ProgressBar shows.
    (void)m_viewModel.Define("dialogue.choiceTimePercent", Variant(0.0), true);
    (void)m_viewModel.Define("dialogue.choiceSecondsLeft", Variant(std::int64_t{0}), true);
    (void)m_viewModel.Define("settings.timedChoices", Variant(true), true);
    (void)m_viewModel.Define("hud.auto", Variant(false), true);
    (void)m_viewModel.Define("hud.skip", Variant(false), true);
    (void)m_viewModel.Define("backlog.entries", Variant(VariantArray{}), true);
    for (const char* property : {"fullscreen", "windowed", "skipReadOnly", "skipAll"})
        (void)m_viewModel.Define(std::string("settings.") + property,
                                 Variant(false), true);
    // The settings screen's sample line (see PlayerApp::UpdateSettingsPreview).
    (void)m_viewModel.Define("settings.preview", Variant(std::string{}), true);
    (void)m_viewModel.Define("settings.previewWaiting", Variant(false), true);
    (void)m_viewModel.Define("settings.duckOn", Variant(true), true);
    (void)m_viewModel.Define("settings.duckOff", Variant(false), true);
    (void)m_viewModel.Define("settings.voiceCarryOn", Variant(false), true);
    (void)m_viewModel.Define("settings.voiceCarryOff", Variant(true), true);
    for (const char* property : {"masterValue", "bgmValue", "seValue",
                                 "voiceValue", "textSpeedValue", "textScaleValue"})
        (void)m_viewModel.Define(std::string("settings.") + property,
                                 Variant(std::string{}), true);
    for (const char* property : {"visible", "save", "load", "overwrite", "delete"})
        (void)m_viewModel.Define(
            std::string("saveLoad.confirm.") + property, Variant(false), true);
    // Delete mode (saveLoad.deleteMode) and "3 / 24" for a game with many
    // save pages, which the stock screens show.
    (void)m_viewModel.Define("saveLoad.deleteMode", Variant(false), true);
    (void)m_viewModel.Define("saveLoad.pageText", Variant(std::string{}), true);
    (void)m_viewModel.Define("saveLoad.error.visible", Variant(false), true);
    // A short Player message (ShowNotice), such as a save that continues at
    // an earlier point after a game update.
    (void)m_viewModel.Define("notice.text", Variant(std::string{}), true);
    (void)m_viewModel.Define("title.confirm.visible", Variant(false), true);
    // The last text link clicked ([link tips:…] and friends), for a TIPS screen.
    for (const char* property : {"target", "kind", "value"})
        (void)m_viewModel.Define(std::string("link.") + property, Variant(std::string{}), true);
    // Story [input]: the HUD's TextInput panel and its prompt.
    (void)m_viewModel.Define("input.visible", Variant(false), true);
    (void)m_viewModel.Define("input.prompt", Variant(std::string{}), true);
    // The Stage's dressing a HUD may follow: the letterbox bars (a share of
    // the screen height each) and the caption on screen, for screen readers.
    (void)m_viewModel.Define("stage.letterbox", Variant(0.0), true);
    (void)m_viewModel.Define("stage.letterboxOn", Variant(false), true);
    (void)m_viewModel.Define("stage.caption", Variant(std::string{}), true);
    // Export logs (the stock title and settings bind them; the Player sets
    // them): the offer after a crash and what the last export said.
    (void)m_viewModel.Define("system.crashReport", Variant(false), true);
    (void)m_viewModel.Define("logs.exported", Variant(false), true);
    (void)m_viewModel.Define("logs.message", Variant(std::string{}), true);
    // The stock screens' words, in English until a host names its locale.
    for (const auto& entry : kStockTexts)
        (void)m_viewModel.Define("stockText." + std::string(entry.key), Variant(std::string{}), true);
    // The player's language, which formatted numbers and text templates follow.
    (void)m_viewModel.Define(std::string(kUiLocalePath), Variant(std::string("en")), true);
    SetStockTextLocale("en");
    for (const char* property : {"visible", "reset", "exit"})
        (void)m_viewModel.Define(
            std::string("system.confirm.") + property, Variant(false), true);
    const std::vector<std::string> commands={
        "game.start", "game.continue", "load.open", "save.open",
        "gallery.open", "settings.open", "extra.open", "flowchart.open",
        "replay.open", "music.open", "title.open", "app.quit",
        "mode.auto", "mode.skip", "backlog.open", "hud.hide",
        "overlay.close", "save.quick", "load.quick", "voice.replay",
        "choice.previous", "choice.next"};
    for(const auto& command:commands)(void)RegisterActionCommand(command);
    (void)RegisterActionCommand("save.slot", "slot");
    (void)RegisterActionCommand("load.slot", "slot");
    // An authored ChoiceList item passes its row as the index argument.
    (void)RegisterActionCommand("choice.select", "index");
    (void)RegisterActionCommand("saveLoad.page", "argument");
    (void)RegisterActionCommand("cg.view", "resource");
    // Authored backlog entries pass their key as the index argument.
    (void)RegisterActionCommand("backlog.voice", "index");
    (void)RegisterActionCommand("backlog.rollback", "index");
    (void)RegisterActionCommand("saveLoad.confirm.accept");
    (void)RegisterActionCommand("saveLoad.confirm.cancel");
    (void)RegisterActionCommand("saveLoad.error.dismiss");
    (void)RegisterActionCommand("system.confirm.accept");
    (void)RegisterActionCommand("system.confirm.cancel");
    (void)m_context.Commands().Register("hud.toolbar.pin",
                                        [this](const Variant&) { return ToggleHudToolbarPinned(); });
    (void)m_context.Commands().Register("backlog.scroll", [this](const Variant& parameter) {
        int rows = 0;
        if (const auto* values = parameter.AsObject()) {
            if (const auto found = values->find("argument"); found != values->end()) {
                if (const auto* integer = found->second.TryGet<std::int64_t>())
                    rows = static_cast<int>(*integer);
                else if (const auto* text = found->second.TryGet<std::string>())
                    (void)std::from_chars(text->data(), text->data() + text->size(), rows);
            }
        }
        return ScrollBacklog(rows);
    });
    for (auto& entry : CreateBuiltinUiPackage()) {
        const auto screen = ScreenFromId(entry.route);
        if (!screen) continue;
        Template value;
        value.document = std::move(entry.document);
        value.sourcePath = "BuiltinUI/" + std::string(entry.route) + ".pxui";
        m_templates.emplace(std::string(entry.route), std::move(value));
    }
}

void GalgameUI::SetBuiltinCanvas(const int width, const int height, const int savePages) {
    for (auto& entry : CreateBuiltinUiPackage(width, height, savePages)) {
        const auto found = m_templates.find(std::string(entry.route));
        if (found == m_templates.end() ||
            !found->second.sourcePath.starts_with("BuiltinUI/"))
            continue;
        found->second.document = std::move(entry.document);
    }
}

void GalgameUI::ResetTemplates(const int width, const int height) {
    m_templates.clear();
    for (auto& entry : CreateBuiltinUiPackage(width, height)) {
        if (!ScreenFromId(entry.route)) continue;
        Template value;
        value.document = std::move(entry.document);
        value.sourcePath = "BuiltinUI/" + std::string(entry.route) + ".pxui";
        m_templates.emplace(std::string(entry.route), std::move(value));
    }
}

GalgameUI::~GalgameUI() {
    for (const auto& sourceId : m_hostActionSourceIds)
        (void)m_context.Actions().Catalog().RemoveSource(
            ActionOrigin::BuiltIn, sourceId);
}

void GalgameUI::FinishShowTransitions() {
    const auto finish = [](const auto& self, scene::Node* node) -> void {
        if (auto* control = dynamic_cast<Control*>(node)) {
            if (control->GetVisibility() != Visibility::Visible) return;
            control->FinishShowTransition();
        }
        for (const auto& child : node->Children()) self(self, child.get());
    };
    if (auto* root = m_context.Root()) finish(finish, root);
}

Status GalgameUI::SetDefaultFont(std::string path) {
    auto style = m_context.ActiveTheme().StyleData();
    style.globalDefaults.properties["typography.font"] =
        StyleValue::Literal(Variant(std::move(path)));
    return m_context.ActiveTheme().SetStyleData(std::move(style));
}

Status GalgameUI::PublishSavePages(const int pages, const int current) {
    const int count = std::clamp(pages, 1, 100);
    const auto publish = [this](const std::string& path, Variant value) {
        return HasUiData(path) ? UpdateUiData(path, value) : DefineUiData(path, std::move(value));
    };
    for (int page = 1; page <= count; ++page)
        if (const Status written = publish("saveLoad.page" + std::to_string(page), Variant(page == current)); !written)
            return written;
    return publish("saveLoad.pageText", Variant(std::to_string(std::clamp(current, 1, count)) + " / " +
                                                std::to_string(count)));
}

Status GalgameUI::DefineUiData(std::string path, Variant value) {
    constexpr std::string_view hover = "hover.";
    if (path.starts_with(hover)) m_hoverDeclared.insert(path.substr(hover.size()));
    const Status defined = m_viewModel.Define(path, std::move(value), true);
    if (defined) m_hostData.push_back(std::move(path));
    return defined;
}

void GalgameUI::SetStockTextLocale(const std::string_view locale,
                                   const std::function<std::string(std::string_view key)>& override) {
    for (const auto& entry : kStockTexts) {
        std::string text = override ? override(entry.key) : std::string{};
        if (text.empty()) text = std::string(StockText(entry.key, locale));
        (void)m_viewModel.Write("stockText." + std::string(entry.key), Variant(std::move(text)));
    }
    (void)m_viewModel.Write(kUiLocalePath, Variant(std::string(locale)));
}

Status GalgameUI::UpdateUiData(const std::string_view path,
                               const Variant& value) {
    if (m_uiContractDocument.empty()) return m_viewModel.Write(path, value);
    const auto contract = nlohmann::json::parse(
        m_uiContractDocument, nullptr, false);
    bool declared = false;
    for (const auto& root : contract["roots"]) {
        const auto& name = root.get_ref<const std::string&>();
        if (path == name ||
            (path.size() > name.size() && path.substr(0, name.size()) == name &&
             (path[name.size()] == '.' || path[name.size()] == '['))) {
            declared = true;
            break;
        }
    }
    if (!declared) return m_viewModel.Write(path, value);

    // A scratch model has no subscribers. Replacing a collection here can
    // expose item fields that were absent when the contract was installed;
    // only the validated value is then sent to the live bindings.
    ObservableViewModel candidate;
    for (const auto& root : contract["roots"]) {
        const auto& name = root.get_ref<const std::string&>();
        auto current = m_viewModel.Read(name);
        if (!current) return Status::Fail(current.Diagnostics());
        const Status defined = candidate.Define(
            name, std::move(current.Value()), true);
        if (!defined) return defined;
    }
    const Status written = candidate.Write(path, value);
    if (!written) return written;
    const Status checked = ValidateUiContractForModel(
        m_uiContractDocument, candidate);
    if (!checked) return checked;
    return m_viewModel.Write(path, value);
}

Status GalgameUI::RegisterUiFormatter(Formatter formatter) {
    return m_context.Formatters().Register(std::move(formatter));
}

Status GalgameUI::ValidateUiContract(const std::string_view document) {
    const Status checked = ValidateUiContractForModel(document, m_viewModel);
    if (checked) m_uiContractDocument = document;
    return checked;
}

Status GalgameUI::ValidateUiContractForModel(
    const std::string_view document, const ObservableViewModel& model) const {
    const auto fail = [](std::string message, std::string detail = {}) {
        diag::Diagnostic diagnostic{
            .severity = diag::Severity::Error,
            .code = "PXUI2823",
            .category = "UI.Galgame",
            .message = std::move(message),
            .details = std::move(detail)};
        return Status::Fail(std::move(diagnostic));
    };
    const auto contract = nlohmann::json::parse(document.begin(), document.end(),
                                                nullptr, false);
    if (!contract.is_object() || !contract.contains("format") ||
        contract["format"] != "PrismatiXUiContract" ||
        !contract.contains("schemaRevision") ||
        contract["schemaRevision"] != 1 ||
        !contract.contains("roots") || !contract["roots"].is_array() ||
        (contract.contains("values") && !contract["values"].is_object()) ||
        (!contract.contains("values") && !contract.contains("formatters")))
        return fail("Invalid UI host contract envelope");
    const auto declaredValues = contract.value("values", nlohmann::json::object());
    if (contract["roots"].size() > 256 || declaredValues.size() > 1024)
        return fail("UI host contract exceeds supported limits");
    const auto registeredRoots = model.EnumerateProperties();
    std::set<std::string> seenRoots;
    const auto expectedType = [](std::string_view name)
        -> std::optional<VariantType> {
        if (name == "null") return VariantType::Null;
        if (name == "boolean") return VariantType::Bool;
        if (name == "integer") return VariantType::Integer;
        if (name == "number") return VariantType::Number;
        if (name == "string") return VariantType::String;
        if (name == "array") return VariantType::Array;
        if (name == "object") return VariantType::Object;
        return std::nullopt;
    };
    for (const auto& root : contract["roots"]) {
        if (!root.is_string() || root.get_ref<const std::string&>().size() > 512)
            return fail("Invalid UI host contract root");
        const auto& path = root.get_ref<const std::string&>();
        if (!seenRoots.insert(path).second)
            return fail("Duplicate UI host contract root", path);
        if (!declaredValues.contains(path))
            return fail("UI host contract root has no type", path);
        if (!std::ranges::any_of(registeredRoots, [&](const PropertyPathInfo& entry) {
                return entry.path == path;
            }))
            return fail("UI host contract root is not registered", path);
    }
    std::size_t expandedPaths = 0;
    std::function<Status(const std::string&, const std::string&, VariantType)>
        checkValue = [&](const std::string& prefix, const std::string& suffix,
                         VariantType expected) -> Status {
        const auto wildcard = suffix.find("[]");
        if (wildcard == std::string::npos) {
            const std::string path = prefix + suffix;
            const auto actual = model.Describe(path);
            if (!actual || actual->type != expected)
                return fail("UI host value is missing or has the wrong type", path);
            return Status::Ok();
        }
        const std::string arrayPath = prefix + suffix.substr(0, wildcard);
        const auto array = model.Read(arrayPath);
        if (!array || array.Value().Type() != VariantType::Array)
            return fail("UI host contract expects an array", arrayPath);
        const auto* items = array.Value().AsArray();
        if (!items) return fail("UI host contract expects an array", arrayPath);
        for (std::size_t index = 0; index < items->size(); ++index) {
            if (++expandedPaths > 65536)
                return fail("UI host contract expands to too many values", arrayPath);
            const Status checked = checkValue(arrayPath + "[" +
                std::to_string(index) + "]", suffix.substr(wildcard + 2), expected);
            if (!checked) return checked;
        }
        return Status::Ok();
    };
    for (auto entry = declaredValues.begin(); entry != declaredValues.end(); ++entry) {
        if (!entry.value().is_string() || entry.key().size() > 512)
            return fail("Invalid UI host value declaration", entry.key());
        const auto type = expectedType(entry.value().get_ref<const std::string&>());
        if (!type) return fail("Unknown UI host value type", entry.key());
        const Status checked = checkValue({}, entry.key(), *type);
        if (!checked) return checked;
    }
    if (const auto formatters = contract.find("formatters");
        formatters != contract.end()) {
        if (!formatters->is_object() || formatters->size() > 128)
            return fail("Invalid UI host formatter declarations");
        for (auto entry = formatters->begin(); entry != formatters->end(); ++entry) {
            if (!entry.value().is_object() ||
                !entry.value().contains("input") ||
                !entry.value().contains("output") ||
                !entry.value()["input"].is_string() ||
                !entry.value()["output"].is_string())
                return fail("Invalid UI host formatter declaration", entry.key());
            const auto input = expectedType(
                entry.value()["input"].get_ref<const std::string&>());
            const auto output = expectedType(
                entry.value()["output"].get_ref<const std::string&>());
            const auto* registered = m_context.Formatters().Find(entry.key());
            if (!input || !output || !registered || registered->input != *input ||
                registered->output != *output)
                return fail("UI host formatter is missing or has the wrong signature",
                            entry.key());
        }
    }
    return Status::Ok();
}

Status GalgameUI::RegisterActionCommand(std::string command,
                                        std::string argumentKey) {
    if (command.empty())
        return galgame::GalgameFailure("PXUI2822", "UI action command cannot be empty");
    // CommandRegistry executes the command, while authored .pxui triggers are
    // validated and dispatched through ActionCatalog. Both
    // sides must know the id or a skinned button can install successfully but
    // fail with PXUIACTION2010 only when the player clicks it.
    auto& catalog = m_context.Actions().Catalog();
    if (!catalog.Contains(command)) {
        ActionDescriptor descriptor;
        descriptor.id = command;
        descriptor.label = command;
        descriptor.displayName = command;
        descriptor.category = "Game";
        descriptor.origin = ActionOrigin::BuiltIn;
        descriptor.sourceId = "GalgameUI.Dynamic";
        descriptor.providerId = "builtin";
        // Game routes commonly carry a string under a project-selected key.
        // Keep the catalog entry idempotent across multiple GalgameUI
        // instances and let each instance choose the key it forwards.
        descriptor.allowAdditionalArguments = true;
        const Status registered = catalog.Register(std::move(descriptor));
        if (!registered) return registered;
    }
    if (m_context.Commands().Contains(command)) return Status::Ok();
    const std::string registered = command;
    return m_context.Commands().Register(
        std::move(command),
        [this, registered, argumentKey = std::move(argumentKey)](
            const Variant& parameter) {
            std::string argument;
            if (const auto* values = parameter.AsObject()) {
                if (const auto found = values->find(argumentKey);
                    found != values->end()) {
                    if (const auto* value = found->second.TryGet<std::string>())
                        argument = *value;
                    else if (const auto* integer = found->second.TryGet<std::int64_t>())
                        argument = std::to_string(*integer);
                    else if (const auto* number = found->second.TryGet<double>())
                        argument = std::to_string(std::llround(*number));
                    else if (const auto* flag = found->second.TryGet<bool>())
                        argument = *flag ? "true" : "false";
                }
            }
            Emit(registered, std::move(argument));
            return Status::Ok();
        });
}

Status GalgameUI::RegisterHostAction(
    ActionDescriptor descriptor,
    std::function<Status(const ActionInvocation&)> handler) {
    if (!handler || descriptor.id.empty())
        return galgame::GalgameFailure("PXUI2823", "Host Action needs an id and handler");
    auto provider = std::dynamic_pointer_cast<BuiltInActionProvider>(
        m_context.Actions().FindProvider("builtin"));
    if (!provider)
        return galgame::GalgameFailure("PXUI2823", "Host Action provider is unavailable");
    descriptor.origin = ActionOrigin::BuiltIn;
    descriptor.providerId = "builtin";
    descriptor.sourceId = "GalgameUI.Host:" + descriptor.id;
    descriptor.allowAdditionalArguments = false;
    const std::string id = descriptor.id;
    const std::string sourceId = descriptor.sourceId;
    const Status declared = m_context.Actions().Catalog().Register(
        std::move(descriptor));
    if (!declared) return declared;
    const Status registered = provider->Register(id, std::move(handler));
    if (!registered) {
        (void)m_context.Actions().Catalog().RemoveSource(
            ActionOrigin::BuiltIn, sourceId);
        return registered;
    }
    m_hostActionSourceIds.push_back(sourceId);
    return Status::Ok();
}

Status GalgameUI::ValidateActionContract(const std::string_view document) {
    const auto fail = [](std::string message, std::string id = {}) {
        return galgame::GalgameFailure("PXUI2824", std::move(message) +
            (id.empty() ? std::string{} : ": " + id));
    };
    if (document.empty() || document.size() > 1024 * 1024)
        return fail("Host Action contract is empty or exceeds 1 MiB");
    const auto root = nlohmann::json::parse(document, nullptr, false);
    if (!root.is_object()) return fail("Invalid host Action contract");
    try {
        if (root.value("format", std::string{}) != "PrismatiXActionContract" ||
            root.value("schemaRevision", 0) != 1 ||
            !root.contains("actions") || !root["actions"].is_array() ||
            root["actions"].size() > 256)
            return fail("Invalid host Action contract envelope");
        const auto provider = std::dynamic_pointer_cast<BuiltInActionProvider>(
            m_context.Actions().FindProvider("builtin"));
        std::set<std::string> seen;
        const auto expectedType = [](const std::string_view type)
            -> std::optional<VariantType> {
            if (type == "boolean") return VariantType::Bool;
            if (type == "integer") return VariantType::Integer;
            if (type == "number") return VariantType::Number;
            if (type == "string") return VariantType::String;
            if (type == "resource") return VariantType::ResourceRef;
            return std::nullopt;
        };
        for (const auto& action : root["actions"]) {
            if (!action.is_object() || !action.contains("id") ||
                !action["id"].is_string() || !action.contains("parameters") ||
                !action["parameters"].is_array() ||
                action["parameters"].size() > 64 ||
                !action.contains("safety") || !action["safety"].is_object())
                return fail("Invalid host Action declaration");
            const auto id = action["id"].get<std::string>();
            if (id.empty() || !seen.insert(id).second)
                return fail("Duplicate or empty host Action", id);
            const auto* descriptor = m_context.Actions().Catalog().Find(id);
            if (!descriptor || descriptor->sourceId != "GalgameUI.Host:" + id ||
                descriptor->providerId != "builtin" || !provider ||
                !provider->HasHandler(id) || descriptor->allowAdditionalArguments ||
                descriptor->arguments.size() != action["parameters"].size())
                return fail("Host Action is missing or has the wrong signature", id);
            const auto& safety = action["safety"];
            if (safety.value("previewSafe", !descriptor->previewSafe) != descriptor->previewSafe ||
                safety.value("deterministic", !descriptor->deterministic) != descriptor->deterministic ||
                safety.value("seekSafe", !descriptor->seekSafe) != descriptor->seekSafe ||
                safety.value("rollbackSafe", !descriptor->rollbackSafe) != descriptor->rollbackSafe)
                return fail("Host Action safety contract does not match", id);
            std::set<std::string> parameters;
            for (const auto& parameter : action["parameters"]) {
                if (!parameter.is_object() || !parameter.contains("name") ||
                    !parameter["name"].is_string() || !parameter.contains("type") ||
                    !parameter["type"].is_string())
                    return fail("Invalid host Action parameter", id);
                const auto name = parameter["name"].get<std::string>();
                const auto type = expectedType(parameter["type"].get<std::string>());
                if (!type || !parameters.insert(name).second ||
                    std::none_of(descriptor->arguments.begin(),
                        descriptor->arguments.end(), [&](const auto& actual) {
                            return actual.name == name && actual.type == *type &&
                                actual.required == parameter.value("required", false);
                        }))
                    return fail("Host Action parameter does not match", id + "." + name);
            }
        }
    } catch (const nlohmann::json::exception&) {
        return fail("Host Action contract has invalid field types");
    }
    return Status::Ok();
}

UIRuntimeState GalgameUI::CaptureRuntimeState() const {
    UIRuntimeState state = m_context.CaptureRuntimeState();
    state.surfaceId = m_route;
    return state;
}

UIRuntimeState GalgameUI::CaptureGameplayRuntimeState() const {
    if (m_screen == Screen::HUD) return CaptureRuntimeState();
    if (m_lastGameplayState) return *m_lastGameplayState;
    UIRuntimeState empty;
    empty.surfaceId = "hud";
    return empty;
}

void GalgameUI::RememberGameplayCheckpoint(const Screen target) {
    if (target == m_screen || m_screen != Screen::HUD || !m_context.Root()) return;
    m_lastGameplayState = CaptureRuntimeState();
    m_lastGameplayState->surfaceId = "hud";
}

Status GalgameUI::ValidateRuntimeState(const UIRuntimeState& state) {
    if (state.surfaceId.empty() ||
        (!HasRouteTemplate(state.surfaceId) && !ScreenFromId(state.surfaceId)))
        return galgame::GalgameFailure("PXUI2817",
                              "UI checkpoint references an unknown surface: " +
                                  state.surfaceId);
    if (state.surfaceId == m_route) return m_context.ValidateRuntimeState(state);
    // Build the complete target document in an isolated UI runtime.  Action
    // providers are source-owned by the live ScriptHost, so validate those
    // handles against the live dispatcher and all topology/controller state
    // against the detached candidate.
    if (const Status actions =
            m_context.Actions().ValidateState(state.behavior.actions);
        !actions)
        return actions;
    GalgameUI candidate;
    candidate.m_templates = m_templates;
    candidate.m_studioAssetResolver = m_studioAssetResolver;
    candidate.m_studioComponentLoader = m_studioComponentLoader;
    candidate.m_studioMotionLoader = m_studioMotionLoader;
    for (const auto& path : m_hostData)
        if (auto value = m_viewModel.Read(path))
            (void)candidate.DefineUiData(path, value.TakeValue());
    if (const Status installed = candidate.InstallCheckpointRoute(state.surfaceId);
        !installed)
        return installed;
    UIRuntimeState candidateState = state;
    candidateState.behavior.actions.clear();
    return candidate.m_context.ValidateRuntimeState(candidateState);
}

Status GalgameUI::RestoreRuntimeState(const UIRuntimeState& state) {
    if (const Status valid = ValidateRuntimeState(state); !valid) return valid;
    const std::string previousRoute = m_route;
    const UIRuntimeState previousState = CaptureRuntimeState();
    if (state.surfaceId != m_route) {
        if (const Status installed = InstallCheckpointRoute(state.surfaceId); !installed) return installed;
    }
    if (const Status restored = m_context.RestoreRuntimeState(state); restored) {
        if (state.surfaceId == "hud") m_lastGameplayState = state;
        return restored;
    } else {
        Status rollback = Status::Ok();
        if (previousRoute != m_route) {
            rollback = InstallCheckpointRoute(previousRoute);
        }
        if (rollback) rollback = m_context.RestoreRuntimeState(previousState);
        if (!rollback)
            diag::Emit(diag::Diagnostic{
                .severity = diag::Severity::Fatal,
                .code = "PXUI2820",
                .category = "UI.Galgame",
                .message = "UI surface restore failed and the previous surface could not be recovered"});
        return restored;
    }
}

Status GalgameUI::RegisterTemplate(Screen screen, std::string_view text, const std::string& sourcePath) {
    const std::string_view route = ScreenId(screen);
    if (route.empty())
        return galgame::GalgameFailure("PXUI2821",
                              "Custom UI templates require an explicit route id");
    return RegisterRouteTemplate(std::string(route), text, sourcePath);
}

Status GalgameUI::RegisterRouteTemplate(std::string route, std::string_view text,
                                        const std::string& sourcePath) {
    if (route.empty())
        return galgame::GalgameFailure("PXUI2821", "UI route id cannot be empty");
    auto canonical = sdk::ParseUi(text);
    if (canonical.Valid()) {
        Template value;
        value.document = std::move(canonical.document);
        value.sourcePath = sourcePath;
        m_templates[std::move(route)] = std::move(value);
        return Status::Ok();
    }
    std::vector<diag::Diagnostic> diagnostics;
    for (const auto& error : canonical.diagnostics) {
        diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                                    .code = error.code,
                                    .category = "UI.Galgame",
                                    .message = error.message};
        diagnostic.source.path = sourcePath;
        diag::Emit(diagnostic);
        diagnostics.push_back(std::move(diagnostic));
    }
    return Status::Fail(std::move(diagnostics));
}

bool GalgameUI::HasRouteTemplate(const std::string_view route) const {
    return m_templates.contains(std::string(route));
}

Result<std::vector<std::string>> GalgameUI::RouteImageDependencies(
    const std::string_view route) const {
    const auto found = m_templates.find(std::string(route));
    if (found == m_templates.end() || !found->second.document)
        return Result<std::vector<std::string>>::Failure(
            galgame::GalgameFailure("PXUI2804", "Requested UI route template is not registered: " +
                std::string(route)).Diagnostics());
    return CollectUiImageDependencies(*found->second.document,
        m_studioAssetResolver, m_studioComponentLoader, m_studioMotionLoader,
        found->second.sourcePath);
}

bool GalgameUI::HasTemplate(Screen screen)const{
    return HasRouteTemplate(ScreenId(screen));
}

Status GalgameUI::InstallTemplate(Screen screen) {
    return InstallRouteTemplate(ScreenId(screen));
}

Status GalgameUI::InstallRouteTemplate(const std::string_view route) {
    const auto it = m_templates.find(std::string(route));
    if (it == m_templates.end())
        return galgame::GalgameFailure("PXUI2804",
                              "Requested UI route template is not registered: " + std::string(route));
    const Screen screen = ScreenFromId(route).value_or(Screen::Custom);
    RememberGameplayCheckpoint(screen);
    ResetUiTimelineOverrides();
    if (it->second.document) {
        m_bindings.clear();
        // The controls extensions and the project put in this screen's slots.
        const sdk::UiDocument* document = &*it->second.document;
        std::vector<UiSlotFragment> fragments;
        for (const auto& [id, value] : m_templates)
            if (const auto slot = ParseUiSlotRoute(id); slot && slot->route == route && value.document)
                fragments.push_back({*slot, &*value.document});
        std::optional<sdk::UiDocument> spliced;
        if (!fragments.empty()) {
            std::vector<diag::Diagnostic> problems;
            spliced = SpliceUiSlots(*document, std::move(fragments), &problems);
            for (const auto& problem : problems) diag::Emit(problem);
            document = &*spliced;
        }
        UiApplication application(m_context);
        auto applied =
            application.ApplyDocument(*document, {.sourcePath = it->second.sourcePath,
                                                             .resolveAsset = m_studioAssetResolver,
                                                             .loadComponent = m_studioComponentLoader,
                                                             .loadMotion = m_studioMotionLoader,
                                                             .viewModel = &m_viewModel,
                                                             .previewSafeMode = false,
                                                             .diagnosticOverlay = false});
        if (!applied) {
            for(const auto& diagnostic:applied.Diagnostics())diag::Emit(diagnostic);
            return Status::Fail(applied.Diagnostics());
        }
        if (screen != Screen::HUD) {
            m_speaker = m_dialogue = m_nvlText = m_mode = m_chapterNotice = m_musicNotice = nullptr;
            m_waitGlyph = nullptr;
            m_advPanel = m_cinemaBand = nullptr;
            m_cinemaLine = nullptr;
            m_choices = nullptr;
            m_presentedChoices.clear();
            m_noticePanel = nullptr;
            m_saveNotice = nullptr;
            m_saveNoticeText = nullptr;
        }
        m_screen = screen;
        m_route = route;
        BindOptionSliders(m_context.Root());
    } else {
        return galgame::GalgameFailure("PXUI2805","Registered UI template has no document");
    }
    if (screen == Screen::HUD) {
        m_speaker = galgame::FindNamed<Label>(m_context.Root(), "Speaker");
        m_dialogue = galgame::FindNamed<Label>(m_context.Root(), "Dialogue");
        m_dialogueReferenceMarkup.clear();
        m_nvlText = galgame::FindNamed<Label>(m_context.Root(), "NVLText");
        m_choices = galgame::FindNamed<VBoxContainer>(m_context.Root(), "Choices");
        m_presentedChoices.clear();
        m_mode = galgame::FindNamed<Label>(m_context.Root(), "ModeState");
        m_noticePanel = galgame::FindNamed<EdgeRevealContainer>(m_context.Root(), "NoticePanel");
        m_chapterNotice = galgame::FindNamed<Label>(m_context.Root(), "ChapterNotice");
        m_musicNotice = galgame::FindNamed<Label>(m_context.Root(), "MusicNotice");
        m_saveNotice = galgame::FindNamed<EdgeRevealContainer>(m_context.Root(), "SaveNotice");
        m_saveNoticeText = galgame::FindNamed<Label>(m_context.Root(), "SaveNoticeText");
        m_waitGlyph = galgame::FindNamed<Control>(m_context.Root(), "WaitGlyph");
        m_stockHud = it->second.sourcePath.starts_with("BuiltinUI/");
        m_waitBob = false;
        m_waitBobSeconds = 0.0f;
        m_waitGlyphOffset = {0.0f, 0.0f};
        m_messageWindow = galgame::FindNamed<Control>(m_context.Root(), "MessageWindow");
        m_choiceList = galgame::FindNamed<Control>(m_context.Root(), "ChoiceList");
        m_advPanel = galgame::FindNamed<Control>(m_context.Root(), "ADVPanel");
        m_cinemaBand = galgame::FindNamed<Control>(m_context.Root(), "CinemaBand");
        m_cinemaLine = galgame::FindNamed<Label>(m_context.Root(), "CinemaLine");
        if (!m_cinemaBand || !m_cinemaLine) m_cinemaBand = nullptr, m_cinemaLine = nullptr;
        if (m_cinemaLine) m_cinemaBaseFont = m_cinemaLine->FontSize() > 0 ? m_cinemaLine->FontSize() : 22;
        m_cinema = 0.0f;
        m_lastChapterTitle.clear();
        m_lastMusicTitle.clear();
        m_activeDialogueEffect.clear();
        m_dialogueEffectFinished = false;
        m_dialogueDimmed = false;
        if (m_dialogue) {
            m_dialogueBaseFontSize = m_dialogue->FontSize() > 0 ? m_dialogue->FontSize() : 30;
            m_dialogueBaseColor = m_dialogue->GetColor();
        }
        if (m_speaker) {
            m_speakerHasBaseColor = m_speaker->HasColor();
            m_speakerBaseColor = m_speaker->GetColor();
            m_speakerBaseLook = {m_speaker->FontPath(),
                                 m_speaker->OutlineSize(),
                                 m_speaker->OutlineColor(),
                                 m_speaker->TextShadowColor(),
                                 m_speaker->TextShadowOffset(),
                                 m_speaker->TextShadowBlur(),
                                 m_speaker->TextGradientFrom(),
                                 m_speaker->TextGradientTo(),
                                 m_speaker->TextGradientHorizontal(),
                                 m_speaker->FauxBold(),
                                 m_speaker->FauxItalic()};
        }
        m_speakerStyle.reset();
    }
    return Status::Ok();
}

std::string GalgameUI::NvlPageMarkup(const std::vector<std::string>& lines) {
    std::string text;
    for (std::size_t index = 0; index < lines.size(); ++index)
        text += (index == 0 ? "" : "[br][br]") + lines[index];
    return text;
}

std::string GalgameUI::TextLinkAt(const Vec2 point) const {
    for (Label* label : {m_dialogue, m_nvlText}) {
        const auto* rich = dynamic_cast<const RichTextLabel*>(label);
        if (rich && rich->IsVisibleInTree()) {
            std::string link = rich->LinkAt(point);
            if (!link.empty()) return link;
        }
    }
    return {};
}

std::string GalgameUI::HoverTextLink(const Vec2 point) {
    std::string hovered;
    for (Label* label : {m_dialogue, m_nvlText}) {
        auto* rich = dynamic_cast<RichTextLabel*>(label);
        if (!rich) continue;
        const std::string link = rich->IsVisibleInTree() && hovered.empty() ? rich->LinkAt(point) : std::string{};
        rich->SetHoveredLink(link);
        if (!link.empty()) hovered = link;
    }
    return hovered;
}

bool GalgameUI::NvlPageFits(const std::vector<std::string>& lines) const {
    if (!m_nvlText || lines.empty()) return true;
    const Rect bounds = m_nvlText->LayoutRect();
    if (bounds.w <= 0.0f || bounds.h <= 0.0f) return true;
    const int size = m_nvlText->FontSize() > 0 ? m_nvlText->FontSize() : 30;
    return m_nvlText->FontSizeToFit(NvlPageMarkup(lines), size, bounds.w, bounds.h) == size;
}

bool GalgameUI::HasControlNamed(const std::string_view name) const {
    return galgame::FindNamed<Control>(const_cast<Control*>(m_context.Root()), name) != nullptr;
}

void GalgameUI::BindOptionSliders(Control* root) {
    if (!root || !m_optionSource) return;
    if (auto* slider = dynamic_cast<Slider*>(root); slider && !slider->OptionKey().empty()) {
        if (const auto range = m_optionSource(slider->OptionKey())) {
            slider->SetRange(range->minimum, range->maximum, 1);
            slider->SetValueSilently(range->value);
            slider->SetOnChanged([this, key = slider->OptionKey()](double changed) {
                Emit("option.set", key + "=" + std::to_string(static_cast<int>(std::lround(changed))));
            });
        }
    }
    for (const auto& child : root->Children())
        if (auto* control = dynamic_cast<Control*>(child.get())) BindOptionSliders(control);
}

Status GalgameUI::InstallCheckpointSurface(const Screen screen) {
    if (HasTemplate(screen)) return InstallTemplate(screen);
    switch (screen) {
        case Screen::Title: return ShowTitle();
        case Screen::HUD: return ShowHUD({});
        case Screen::Backlog: return ShowBacklog({}, {});
        case Screen::Save: return ShowSaveLoad(true, {});
        case Screen::Load: return ShowSaveLoad(false, {});
        case Screen::Gallery: return ShowGallery({});
        case Screen::Settings: return ShowSettings({});
        case Screen::Video: return ShowVideoOverlay(false);
        case Screen::Licenses: return ShowLicenses({});
        case Screen::Custom: break;
    }
    return galgame::GalgameFailure("PXUI2818", "UI checkpoint surface is unsupported");
}

Status GalgameUI::InstallCheckpointRoute(const std::string_view route) {
    if (HasRouteTemplate(route)) return InstallRouteTemplate(route);
    const auto screen = ScreenFromId(route);
    return screen ? InstallCheckpointSurface(*screen)
                  : galgame::GalgameFailure("PXUI2818",
                                   "UI checkpoint route is unsupported: " +
                                       std::string(route));
}

Status GalgameUI::ShowRoute(const std::string_view route) {
    return InstallCheckpointRoute(route);
}
void GalgameUI::Emit(std::string command, std::string argument) {
    m_pendingActions.push_back({std::move(command), std::move(argument)});
}

Status GalgameUI::Add(Control& parent, std::unique_ptr<Control> child) {
    const Status status = parent.AddChild(std::move(child));
    return status ? status : EmitStatus(status);
}

std::unique_ptr<Control> GalgameUI::MakeMenuButton(std::string text, std::string command, std::string argument) {
    auto button = std::make_unique<Button>(std::move(text));
    button->SetOnActivated(
        [this, command = std::move(command), argument = std::move(argument)] { Emit(command, argument); });
    return button;
}

Status GalgameUI::Install(std::unique_ptr<Control> root, Screen screen,
                          std::string route) {
    RememberGameplayCheckpoint(screen);
    ResetUiTimelineOverrides();
    m_bindings.clear();
    if (screen != Screen::HUD) {
        m_speaker = m_dialogue = m_nvlText = m_mode = nullptr;
        m_choices = nullptr;
        m_advPanel = m_cinemaBand = nullptr;
        m_cinemaLine = nullptr;
        m_presentedChoices.clear();
    }
    const Status status = m_context.SetRoot(std::move(root));
    if (!status) return status;
    m_screen = screen;
    m_route = route.empty() ? std::string(ScreenId(screen)) : std::move(route);
    return Status::Ok();
}

Status GalgameUI::ApplyAnimationProperty(
    const animation::TrackBinding& binding, const Variant& value) {
    return m_context.ApplyAnimationProperty(binding, value);
}

Status GalgameUI::ValidateAnimationProperty(
    const animation::TrackBinding& binding, const Variant& value,
    const UIRuntimeState& state) {
    if (state.surfaceId.empty() ||
        (!HasRouteTemplate(state.surfaceId) && !ScreenFromId(state.surfaceId)))
        return galgame::GalgameFailure("PXUI2817",
                              "Animation checkpoint references an unknown UI surface");
    GalgameUI candidate;
    candidate.m_templates = m_templates;
    candidate.m_studioAssetResolver = m_studioAssetResolver;
    candidate.m_studioComponentLoader = m_studioComponentLoader;
    candidate.m_studioMotionLoader = m_studioMotionLoader;
    if (const Status installed = candidate.InstallCheckpointRoute(state.surfaceId);
        !installed)
        return installed;
    return candidate.ApplyAnimationProperty(binding, value);
}

Status GalgameUI::ShowTitle() {
    return InstallTemplate(Screen::Title);
}

Status GalgameUI::ActivateUiControl(const std::string_view nodeId) {
    const auto id = Uuid::Parse(nodeId);
    if (!id)
        return galgame::GalgameFailure("PXUI2812",
                              "UI document activation requires a canonical node UUID");
    auto* button = m_context.Root()
                       ? dynamic_cast<Button*>(m_context.Root()->Find(*id))
                       : nullptr;
    if (!button)
        return galgame::GalgameFailure(
            "PXUI2813",
            "UI document activation target is not a Button-compatible control");
    const UIContext::RetiredHold hold(m_context);
    button->Activate();
    return Status::Ok();
}

Status GalgameUI::SetUiControlVisibility(const std::string_view nodeId,
                                             const bool visible) {
    const auto id = Uuid::Parse(nodeId);
    if (!id)
        return galgame::GalgameFailure(
            "PXUI2816",
            "UI document visibility requires a canonical node UUID");
    auto* control = m_context.Root()
                        ? dynamic_cast<Control*>(m_context.Root()->Find(*id))
                        : nullptr;
    if (!control)
        return galgame::GalgameFailure(
            "PXUI2817",
            "UI document visibility target is not present in the active scene");
    m_timelineVisibilityBase.try_emplace(std::string(nodeId),
                                         control->GetVisibility());
    control->SetVisibility(visible ? Visibility::Visible : Visibility::Hidden);
    return Status::Ok();
}

Status GalgameUI::PreviewUiAnimation(const std::string_view clipId,
                                         const float time,
                                         const bool playing) {
    const auto id = Uuid::Parse(clipId);
    if (!id)
        return galgame::GalgameFailure(
            "PXUI2818",
            "UI document animation requires a canonical clip UUID");
    return m_context.PreviewAnimation(*id, time, playing);
}

Status GalgameUI::StopUiAnimation(const bool restoreDesignState) {
    return m_context.StopAnimation(restoreDesignState);
}

void GalgameUI::ResetUiTimelineOverrides() {
    m_context.ResetAnimationPropertyOverrides();
    for (const auto& [nodeId, visibility] : m_timelineVisibilityBase) {
        const auto id = Uuid::Parse(nodeId);
        auto* control = id && m_context.Root()
                            ? dynamic_cast<Control*>(m_context.Root()->Find(*id))
                            : nullptr;
        if (control) control->SetVisibility(visibility);
    }
    m_timelineVisibilityBase.clear();
}

Status GalgameUI::ToggleHudToolbarPinned() {
    auto* toolbar = galgame::FindNamed<EdgeRevealContainer>(m_context.Root(), "EdgeToolbar");
    if (!toolbar)
        return galgame::GalgameFailure(
            "PXUI2814",
            "HUD toolbar pinning requires an EdgeToolbar control on the active screen");
    toolbar->TogglePinned();
    return Status::Ok();
}

Status GalgameUI::ActivateChoice(const std::size_t index) {
    if (!m_choices || index >= m_presentedChoices.size() ||
        index >= m_choices->Children().size())
        return galgame::GalgameFailure("PXUI2815",
                              "Choice activation index is outside the active HUD choices");
    auto* button = dynamic_cast<Button*>(m_choices->Children()[index].get());
    if (!button)
        return galgame::GalgameFailure("PXUI2816",
                              "Generated HUD choice is not Button-compatible");
    const UIContext::RetiredHold hold(m_context);
    button->Activate();
    return Status::Ok();
}

Status GalgameUI::ShowVideoOverlay(bool /*skippable*/) {
    const Status installed = InstallTemplate(Screen::Video);
    if (!installed) return installed;
    auto* hint = galgame::FindNamed<Label>(m_context.Root(), "SkipHint");
    if (!hint) return galgame::GalgameFailure("PXUI2808", "Video template requires a Label named SkipHint");
    hint->SetText("");
    return Status::Ok();
}

void GalgameUI::PublishHover() {
    const auto* router = m_context.InputRouting();
    const Control* hovered = router ? router->Hovered() : nullptr;
    const std::string name = hovered ? std::string(hovered->Name()) : std::string{};
    if (name == m_hoverName) return;
    // Only names the author declared have data; writing another would fail.
    const auto declared = [this](const std::string& control) {
        return m_hoverDeclared.contains(control);
    };
    if (declared(m_hoverName))
        (void)m_viewModel.Write("hover." + m_hoverName, Variant(false));
    m_hoverName = name;
    if (declared(m_hoverName))
        (void)m_viewModel.Write("hover." + m_hoverName, Variant(true));
}

bool GalgameUI::Update(const Input& input, int width, int height, float deltaSeconds) {
    const diag::ScopedFramePhase profiled(diag::FramePhase::UiUpdate);
    // The Licenses screen is running text: up and down (keys, d-pad, stick)
    // scroll it a line, Page Up/Down and the shoulder-mapped focus keys a
    // page; the wheel and touch drag scroll the list itself.
    if (m_screen == Screen::Licenses)
        if (auto* list = galgame::FindNamed<ListView>(m_context.Root(), "Entries")) {
            const int page = std::max(1, static_cast<int>(list->LayoutRect().h /
                                                          std::max(1.0f, list->ItemExtent().y)) - 1);
            int rows = 0;
            if (input.ActionPressed(InputAction::NavigateDown)) rows += 1;
            if (input.ActionPressed(InputAction::NavigateUp)) rows -= 1;
            if (input.KeyPressed(SDL_SCANCODE_PAGEDOWN) || input.ActionPressed(InputAction::FocusNext)) rows += page;
            if (input.KeyPressed(SDL_SCANCODE_PAGEUP) || input.ActionPressed(InputAction::FocusPrevious)) rows -= page;
            if (rows != 0) list->ScrollByRows(rows);
        }
    if (m_waitBob && m_screen == Screen::HUD && m_waitGlyph) {
        m_waitBobSeconds += std::max(0.0f, deltaSeconds);
        PlaceWaitGlyph();
    }
    const bool consumed = m_context.Update(input, width, height, deltaSeconds);
    if (m_revealedSlots && --m_revealFrames <= 0) {
        (void)m_viewModel.Write("saveLoad.slots", *std::exchange(m_revealedSlots, std::nullopt));
    }
    PublishHover();
    auto actions = std::move(m_pendingActions);
    m_pendingActions.clear();
    for (const auto& action : actions)
        if (m_sink) m_sink(action);
    return consumed;
}
// The click-wait mark where RefreshHUD put it, raised a few pixels and back
// every 1.2 seconds while the stock HUD waits.
void GalgameUI::PlaceWaitGlyph() {
    if (!m_waitGlyph) return;
    Vec2 offset = m_waitGlyphOffset;
    if (m_waitBob) {
        constexpr float period = 1.2f;
        const float phase = std::fmod(m_waitBobSeconds, period) / period;
        const float lift = 0.5f - 0.5f * std::cos(phase * 6.2831853f);
        offset.y -= lift * std::max(2.0f, m_waitGlyph->LayoutRect().h * 0.2f);
    }
    m_waitGlyph->SetTranslation(offset);
}

void GalgameUI::Render(graphics::Renderer2D& renderer) {
    m_context.Render(renderer);
}

}  // namespace px::ui
