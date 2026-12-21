#include "Engine/Preview/HudStatePreview.h"

#include "Engine/IO/VFS.h"
#include "Engine/UI/Widgets.h"

#include <algorithm>
#include <nlohmann/json.hpp>

namespace px::preview {
namespace {

ui::Control* FindNamed(ui::Control* root, const std::string_view name) {
    if (!root) return nullptr;
    if (root->Name() == name) return root;
    for (const auto& child : root->Children())
        if (auto* control = dynamic_cast<ui::Control*>(child.get()))
            if (auto* found = FindNamed(control, name)) return found;
    return nullptr;
}

// Writes a UI data path, defining it the first time.
void Publish(ui::GalgameUI& hud, const std::string& path, const Variant& value) {
    if (!hud.UpdateUiData(path, value)) (void)hud.DefineUiData(path, value);
}

diag::Diagnostic Note(std::string code, std::string message, std::string quickFix) {
    diag::Diagnostic note;
    note.severity = diag::Severity::Info;
    note.code = std::move(code);
    note.category = "Preview.HudState";
    note.message = std::move(message);
    note.source.property = "uiScreen";
    note.quickFix = std::move(quickFix);
    return note;
}

}  // namespace

const std::vector<std::string_view>& HudStates() {
    static const std::vector<std::string_view> states{"input", "confirm", "auto", "skip", "hidden"};
    return states;
}

bool IsHudState(const std::string_view screen) {
    return std::ranges::find(HudStates(), screen) != HudStates().end();
}

std::string ProjectUiFont(const std::string_view projectSettingsJson, const std::vector<std::string>& localeFonts,
                          const std::function<bool(const std::string&)>& exists) {
    const auto settings = nlohmann::json::parse(projectSettingsJson, nullptr, false);
    if (settings.is_object())
        if (const auto font = settings.find("player.uiFont"); font != settings.end() && font->is_string())
            if (const auto safe = io::VFS::NormalizeVirtualPath(font->get<std::string>()); safe && exists(*safe))
                return *safe;
    if (!localeFonts.empty()) return localeFonts.front();
    return "Content/Fonts/NotoSansTC-Bold.ttf";
}

ConfirmKinds ReadConfirmKinds(const std::string_view projectSettingsJson) {
    ConfirmKinds kinds;
    const auto settings = nlohmann::json::parse(projectSettingsJson, nullptr, false);
    if (!settings.is_object()) return kinds;
    const auto confirmations = settings.find("player.confirmations");
    if (confirmations == settings.end() || !confirmations->is_object()) return kinds;
    for (auto entry = confirmations->begin(); entry != confirmations->end(); ++entry) {
        std::string kind = entry.key();
        if (entry->is_object())
            if (const auto named = entry->find("kind"); named != entry->end() && named->is_string() &&
                                                         !named->get<std::string>().empty())
                kind = named->get<std::string>();
        kinds.emplace(entry.key(), std::move(kind));
    }
    return kinds;
}

void ResetHudStates(ui::GalgameUI& hud, const ConfirmKinds& kinds) {
    Publish(hud, "dialog.visible", Variant(false));
    Publish(hud, "dialog.skipNext", Variant(false));
    for (const auto& [operation, kind] : kinds) Publish(hud, "dialog.kind." + kind, Variant(false));
    (void)hud.UpdateUiData("input.visible", Variant(false));
    (void)hud.SetSystemConfirmation(ui::GalgameUI::SystemPrompt::None);
    (void)hud.SetTitleConfirmation(false);
}

Result<HudStatePresentation> PresentHudState(ui::GalgameUI& hud, const std::string_view state,
                                             const UiSampleData& sample, ui::DialoguePresentation view,
                                             const ConfirmKinds& kinds) {
    HudStatePresentation result;
    ResetHudStates(hud, kinds);
    view.autoMode = state == "auto";
    view.skipMode = state == "skip";
    // While auto or skip runs, or the [input] panel is up, nothing waits for
    // a click.
    if (state == "auto" || state == "skip" || state == "input") view.waiting = false;
    result.hidden = state == "hidden";
    if (const Status shown = hud.ShowHUD(view); !shown) return Result<HudStatePresentation>::Failure(shown.Diagnostics());

    if (state == "input") {
        // As the Player's [input]: the prompt, the field holding the default
        // (selected, so typing replaces it) and focus in the field.
        auto* field = dynamic_cast<ui::LineEdit*>(FindNamed(hud.Root(), "TextInput"));
        if (!field) {
            result.notes.push_back(Note("PXPREVIEW-HUD-001",
                                        "This HUD has no LineEdit named TextInput: [input] stores its default "
                                        "without asking",
                                        "Add the text input panel (prismatix eject ui hud has one), with a "
                                        "TextField named TextInput."));
            return Result<HudStatePresentation>::Success(std::move(result));
        }
        field->SetText(sample.inputValue);
        field->SetSelectionBytes(0, sample.inputValue.size());
        (void)hud.UpdateUiData("input.prompt", Variant(sample.inputPrompt));
        (void)hud.UpdateUiData("input.visible", Variant(true));
        hud.FocusControl(field);
    } else if (state == "confirm") {
        // What the Player asks before the operation: the project's own
        // dialog when it lists the operation, else the screen's
        // confirmation for it.
        const std::string& operation = sample.confirmOperation;
        const auto kind = kinds.find(operation);
        if (kind != kinds.end() && hud.HasControlNamed("ConfirmDialog")) {
            (void)hud.UpdateUiData("dialog.kind." + kind->second, Variant(true));
            (void)hud.UpdateUiData("dialog.visible", Variant(true));
        } else if ((operation == "exit" || operation == "resetSettings") && hud.SupportsSystemConfirmation()) {
            (void)hud.SetSystemConfirmation(operation == "exit" ? ui::GalgameUI::SystemPrompt::Exit
                                                                : ui::GalgameUI::SystemPrompt::Reset);
        } else if (operation == "returnToTitle" && hud.SupportsTitleConfirmation()) {
            (void)hud.SetTitleConfirmation(true);
        } else {
            result.notes.push_back(Note(
                "PXPREVIEW-HUD-002",
                "This HUD asks nothing before " + operation + ": the Player does it at once",
                "Add a ConfirmDialog and list " + operation + " in player.confirmations (docs/ui-reference.md, "
                "Confirmation dialogs)."));
        }
    }
    return Result<HudStatePresentation>::Success(std::move(result));
}

}  // namespace px::preview
