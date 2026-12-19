#pragma once

// Sample data for previewing one UI screen (a Screens editor): save
// slots, backlog lines, a choice menu, a dialogue line, settings values and
// gallery entries, as the Player would fill them. The editor sends a small,
// versioned JSON document (format "PrismatiXUiSampleData", version 1; see
// docs/studio-preview.md); every section or field it leaves out is filled
// from the built-in samples, written in the preview's UI language. Reading
// never fails: a section that cannot be read is reported and replaced by its
// built-in sample, so the screen is always drawn.

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/UI/GalgameUI.h"

#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace px::vn {
struct CatalogVariable;
class VariableStore;
}  // namespace px::vn

namespace px::ui {
class ObservableViewModel;
}  // namespace px::ui

namespace px::preview {

inline constexpr std::string_view kUiSampleDataFormat = "PrismatiXUiSampleData";
inline constexpr int kUiSampleDataVersion = 1;

struct SampleSaveSlot {
    // 0-based slot number; -1 is the auto save.
    int slot = 0;
    bool occupied = false;
    std::string chapter;
    // What the slot shows under its title: the save's date and time as the
    // Player writes it ("  04/03 21:14"), or the editor's own words.
    std::string subtitle;
    std::string comment;
    // A project picture shown as the save's thumbnail; empty for none.
    std::string image;
    // As the Player publishes them (saveLoad.slots): the full date
    // ("2026/04/03 21:14"), the line on screen and its speaker, and the
    // group ("quick", "auto" or empty).
    std::string date;
    std::string line;
    std::string speaker;
    std::string group;
};

struct SampleBacklogLine {
    std::string speaker;
    std::string text;
    bool voice = false;
    bool choice = false;
};

struct SampleChoice {
    std::string text;
    bool disabled = false;
    std::string reason;
};

struct SampleGalleryEntry {
    std::string title;
    std::string image;
    bool locked = false;
};

struct UiSampleData {
    // The language the built-in samples are written in.
    std::string locale;
    // A project picture drawn on the Stage behind HUD, dialogue and choice
    // previews; empty keeps whatever the story shows.
    std::string background;
    std::vector<SampleSaveSlot> saves;
    int savePage = 1;
    int savePages = 1;
    std::vector<SampleBacklogLine> backlog;
    std::vector<SampleChoice> choices;
    bool choiceTimed = false;
    // Share of a timed choice's time left (1 to 0) and its whole seconds.
    float choiceTimeLeft = 1.0f;
    int choiceSeconds = 0;
    std::string speaker;
    std::string text;
    bool nvl = false;
    std::vector<SampleBacklogLine> nvlLines;
    std::string face;
    // The HUD states (uiScreen input, confirm): the [input] prompt and the
    // text in its field; the operation the Player asks about (a
    // player.confirmations key: exit, returnToTitle, resetSettings, ...).
    std::string inputPrompt;
    std::string inputValue;
    std::string confirmOperation = "exit";
    ui::SettingsPresentation settings;
    std::vector<SampleGalleryEntry> gallery;
    // The editor sent the gallery (else a project's own may be shown).
    bool galleryGiven = false;
    // Story variables by name, shown before the Story has run to a line (a
    // number, text, flag, list or table, like the variable).
    std::vector<std::pair<std::string, Variant>> variables;
    // Extension data by path (ext.<extension>.<name>), shown where no loaded
    // extension has published that path.
    std::vector<std::pair<std::string, Variant>> data;
    // Warnings (and the error of a document that is not sample data at all),
    // each naming the field it is about; the built-in samples are used there.
    std::vector<diag::Diagnostic> diagnostics;
};

// What the built-in samples may use from the project: pictures for save
// thumbnails, gallery entries and the background, and whether a path exists.
struct UiSampleContext {
    std::string locale;
    std::vector<std::string> pictures;
    std::function<bool(std::string_view)> exists;
};

// The built-in samples in the language of `context.locale` (English,
// Traditional or Simplified Chinese, Japanese).
[[nodiscard]] UiSampleData BuiltinUiSampleData(const UiSampleContext& context);

// The editor's sample data over the built-in ones. An empty `json` is "no
// sample data": the built-in samples, without diagnostics.
[[nodiscard]] UiSampleData ReadUiSampleData(std::string_view json, const UiSampleContext& context);

// The sample's Story variables in `store`, over the running Story's values
// when `story` is given (the Preview has played lines: the sample still
// wins for the variables it names), else over nothing (the rest keep their
// declared defaults when published). A sample for a variable the game does
// not declare, or of another kind (text for a number), is left out with a
// warning (PXPREVIEW-SAMPLE-005, -003), each named in source.property.
void FillSampleVariables(const UiSampleData& data, const std::vector<vn::CatalogVariable>& variables,
                         vn::VariableStore& store, std::vector<diag::Diagnostic>* problems,
                         const vn::VariableStore* story = nullptr);

// The sample's extension data on `ui` where no extension has published the
// path: defined once, then kept up to date (`owned` remembers the paths the
// sample holds; one an extension has since written is left to it).
void PublishSampleExtensionData(const UiSampleData& data, ui::GalgameUI& ui,
                                std::unordered_map<std::string, Variant>& owned);

// For a screen previewed in a view model of its own (the native Preview
// Host): every ext. path the running extensions published on `from`, then
// the sample's extension data for paths still missing (`sample` may be null).
void CopyExtensionData(const ui::GalgameUI& from, ui::ObservableViewModel& to, const UiSampleData* sample);

// The samples as the Player hands them to its screens.
[[nodiscard]] std::vector<ui::GalgameItem> SampleSaveItems(const UiSampleData& data, bool saveMode);
[[nodiscard]] std::vector<ui::BacklogEntryPresentation> SampleBacklogEntries(const UiSampleData& data);
[[nodiscard]] std::vector<ui::GalgameItem> SampleBacklogItems(const UiSampleData& data);
[[nodiscard]] std::vector<ui::GalgameItem> SampleGalleryItems(const UiSampleData& data);
// The dialogue line, with the choice menu when `withChoices`.
[[nodiscard]] ui::DialoguePresentation SampleDialogue(const UiSampleData& data, bool withChoices);

}  // namespace px::preview
