// The stock HUD under letterbox bars (the window gives way to a subtitle band
// in the bottom bar) and around Stage captions (UI data for screen readers, a
// safe area that ends at the window or the band), and the stock screens' UI
// slots.
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

#include "Engine/Platform/Input.h"
#include "Engine/UI/BuiltinUiPackage.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/Layout.h"
#include "Engine/UI/UiSlots.h"
#include "Engine/UI/Widgets.h"

#include <algorithm>
#include <memory>

namespace {

void Check(const bool condition, const char* message) {
    if (condition) return;
    std::cerr << message << '\n';
    std::exit(1);
}
px::ui::Control* Named(px::ui::Control* root, const std::string_view name) {
    if (!root) return nullptr;
    if (root->Name() == name) return root;
    for (const auto& child : root->Children())
        if (auto* control = dynamic_cast<px::ui::Control*>(child.get()))
            if (auto* found = Named(control, name)) return found;
    return nullptr;
}

// Letterbox with the stock HUD: the window gives way to a subtitle band in the
// bottom bar; a HUD reads the bars and the caption as UI data; a caption's
// safe area ends at the window (or the band).
void TestStockHudLetterbox() {
    px::ui::GalgameUI ui;
    px::Input input;
    px::ui::DialoguePresentation view;
    view.speaker = "白音";
    view.text = view.fullText = "那是很久以前的事了。";
    view.caption = "遠い日の歌";
    Check(ui.ShowHUD(view).IsOk(), "the stock HUD shows a line");
    (void)ui.Update(input, 1280, 720);
    (void)ui.RefreshHUD(view);
    (void)ui.Update(input, 1280, 720);
    auto* window = Named(ui.Root(), "ADVPanel");
    auto* band = Named(ui.Root(), "CinemaBand");
    Check(window && band, "the stock HUD has a window and a subtitle band");
    Check(window->IsVisibleInTree() && !band->IsVisibleInTree(), "without bars the window shows");
    const auto open = ui.CaptionSafeArea();
    // The window starts where its fade from the picture begins.
    Check(std::abs(open.bottom - 474.0f) < 1.0f, "a caption stays above the stock window");
    const auto caption = ui.ReadUiData("stage.caption");
    const auto* captionText = caption ? caption.Value().TryGet<std::string>() : nullptr;
    Check(captionText && *captionText == "遠い日の歌", "the caption is UI data for screen readers");
    auto* announcer = dynamic_cast<px::ui::Label*>(Named(ui.Root(), "CaptionAnnouncer"));
    Check(announcer && announcer->Text() == "遠い日の歌", "the stock HUD's status label carries the caption");

    view.letterbox = 0.12f;
    view.letterboxColor = {10, 10, 20, 255};
    (void)ui.RefreshHUD(view);
    (void)ui.Update(input, 1280, 720);
    Check(band->IsVisibleInTree() && window->GetVisibility() == px::ui::Visibility::Hidden,
          "with the bars up the window gives way to the subtitle band");
    auto* line = dynamic_cast<px::ui::Label*>(Named(ui.Root(), "CinemaLine"));
    Check(line && line->Text().find("白音") != std::string::npos &&
              line->Text().find("那是很久以前的事了。") != std::string::npos,
          "the subtitle has the speaker and the line");
    Check(band->GetBoxDecoration() && band->GetBoxDecoration()->fill.b == 20, "the band is the bars' colour");
    const auto on = ui.ReadUiData("stage.letterboxOn");
    const auto* isOn = on ? on.Value().TryGet<bool>() : nullptr;
    Check(isOn && *isOn, "a HUD can follow the bars (stage.letterboxOn)");
    const auto cinema = ui.CaptionSafeArea();
    Check(cinema.bottom > 600.0f && cinema.bottom <= 634.5f, "a caption stays above the subtitle band");

    // Taller bars: the band is centred in the bottom bar.
    view.letterbox = 0.2f;
    (void)ui.RefreshHUD(view);
    (void)ui.Update(input, 1280, 720);
    Check(band->Translation().y < -20.0f, "a taller bar centres the subtitle in it");

    view.letterbox = 0.0f;
    (void)ui.RefreshHUD(view);
    (void)ui.Update(input, 1280, 720);
    Check(window->IsVisibleInTree() && !band->IsVisibleInTree(), "the window returns with the bars gone");
}
// UI slots: a fragment's controls go into the stock screen's slot:<place>
// row with their Action, binding and accessibility, after its neighbours in
// focus order; a screen without the place takes them on its root; ids that
// collide are refused; a row aligned to its end grows to the left.
void TestStockSlots() {
    using px::ui::ParseUiSlotRoute;
    const auto parsed = ParseUiSlotRoute("slot.hud.quick-menu.12");
    Check(parsed && parsed->route == "hud" && parsed->place == "quick-menu" && parsed->sequence == 12,
          "slot.<route>.<place>.<n> names a slot");
    Check(!ParseUiSlotRoute("hud") && !ParseUiSlotRoute("slot.hud.3") && !ParseUiSlotRoute("slot.hud.menu.x"),
          "other routes are not slots");
    std::optional<px::sdk::UiDocument> hud, settings;
    for (auto& entry : px::ui::CreateBuiltinUiPackage()) {
        if (entry.route == "hud") hud = std::move(entry.document);
        if (entry.route == "settings") settings = std::move(entry.document);
    }
    Check(hud && settings, "the stock HUD and settings documents");
    for (const auto* name : {"slot:quick-menu", "slot:corner"})
        Check(std::ranges::any_of(hud->nodes, [name](const auto& node) { return node.name == name; }),
              "the stock HUD has its slots");
    px::sdk::UiDocument fragment;
    fragment.rootId = "90000000-0000-4000-8000-000000000001";
    px::sdk::UiNode root;
    root.id = fragment.rootId;
    px::sdk::UiNode button;
    button.id = "90000000-0000-4000-8000-000000000002";
    button.parentId = fragment.rootId;
    button.kind = px::sdk::UiNodeKind::Button;
    button.name = "Phone";
    button.onClick = px::sdk::UiAction{.id = "phone.open"};
    button.accessibilityLabel = "Open the phone";
    button.accessibilityFocusOrder = 1;
    button.bindings.emplace("visible", px::sdk::UiPropertyBinding{"ext.phone.ready", {}});
    fragment.nodes = {root, button};
    std::vector<px::diag::Diagnostic> problems;
    const auto spliced = px::ui::SpliceUiSlots(*hud, {{{"hud", "quick-menu", 0}, &fragment}}, &problems);
    const auto find = [&spliced](const std::string_view name) {
        return std::ranges::find_if(spliced.nodes, [name](const auto& node) { return node.name == name; });
    };
    const auto container = find("slot:quick-menu");
    const auto phone = find("Phone");
    Check(problems.empty() && phone != spliced.nodes.end() && phone->parentId == container->id,
          "the controls go into the slot's row");
    Check(phone->onClick && phone->onClick->id == "phone.open" && phone->accessibilityLabel == "Open the phone" &&
              phone->bindings.contains("visible"),
          "with their Action, accessibility and bindings");
    Check(phone->accessibilityFocusOrder > container->accessibilityFocusOrder - 1 &&
              phone->accessibilityFocusOrder >= find("Quick8")->accessibilityFocusOrder,
          "after the quick menu in focus order");
    Check(std::ranges::none_of(spliced.nodes, [&](const auto& node) { return node.id == fragment.rootId; }),
          "the fragment's root stands for the row");
    // A second fragment in the same place: after the first, in layout and focus.
    auto second = fragment;
    second.rootId = second.nodes[0].id = "90000000-0000-4000-8000-000000000011";
    second.nodes[1].id = "90000000-0000-4000-8000-000000000012";
    second.nodes[1].parentId = second.rootId;
    second.nodes[1].name = "Map";
    const auto both =
        px::ui::SpliceUiSlots(*hud, {{{"hud", "quick-menu", 1}, &second}, {{"hud", "quick-menu", 0}, &fragment}}, &problems);
    const auto named = [&both](const std::string_view name) {
        return *std::ranges::find_if(both.nodes, [name](const auto& node) { return node.name == name; });
    };
    Check(named("Map").order > named("Phone").order &&
              named("Map").accessibilityFocusOrder > named("Phone").accessibilityFocusOrder,
          "fragments follow their sequence, in layout and in focus");
    // A screen without the place: on its root, at the controls' own positions.
    const auto loose = px::ui::SpliceUiSlots(*settings, {{{"settings", "nowhere", 0}, &fragment}}, &problems);
    const auto placed = std::ranges::find_if(loose.nodes, [](const auto& node) { return node.name == "Phone"; });
    Check(placed != loose.nodes.end() && placed->parentId == loose.rootId, "no such place: on the screen's root");
    // Ids the screen already has: refused, said why.
    auto clash = fragment;
    clash.nodes[1].id = hud->nodes[3].id;
    const auto refused = px::ui::SpliceUiSlots(*hud, {{{"hud", "corner", 0}, &clash}}, &problems);
    Check(refused.nodes.size() == hud->nodes.size() && !problems.empty() && problems.back().code == "PXUI2830",
          "colliding ids are left out (PXUI2830)");
    // A row aligned to its end: one 70-pixel control at the right of 144.
    px::ui::HBoxContainer row;
    row.SetContentAlignment(1.0f);
    auto child = std::make_unique<px::ui::Control>("Child");
    child->SetCustomMinimumSize({70.0f, 32.0f});
    auto* placedChild = child.get();
    (void)row.AddChild(std::move(child));
    (void)row.Measure({144.0f, 32.0f});
    row.Arrange({100.0f, 0.0f, 144.0f, 32.0f});
    Check(std::abs(placedChild->LayoutRect().x - 174.0f) < 0.5f, "an end-aligned row grows to the left");
}
}  // namespace

int main() {
    TestStockHudLetterbox();
    TestStockSlots();
    std::cout << "Stock HUD letterbox and captions passed\n";
    return 0;
}