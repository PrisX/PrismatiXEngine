// The stock HUD under letterbox bars (the window gives way to a subtitle band
// in the bottom bar) and around Stage captions (UI data for screen readers, a
// safe area that ends at the window or the band).
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

#include "Engine/Platform/Input.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/Widgets.h"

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
}  // namespace

int main() {
    TestStockHudLetterbox();
    std::cout << "Stock HUD letterbox and captions passed\n";
    return 0;
}