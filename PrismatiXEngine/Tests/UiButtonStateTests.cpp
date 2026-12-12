// Plain Button pressed and disabled looks (appearance pressed*/disabled*
// colours, read, written and handed to the control's panel; the stock pressed
// shade) and screens that bind engine words this engine lacks.
#include <algorithm>
#include <string_view>
#include <cstdlib>
#include <iostream>
#include <string>

#include "Engine/SDK/Ui.h"
#include "Engine/SDK/UiJson.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/Widgets.h"

namespace {

void Check(const bool condition, const char* message) {
    if (condition) return;
    std::cerr << message << '\n';
    std::exit(1);
}
// Plain Button pressed and disabled looks, and words from a newer engine.
void TestButtonStatesAndUnknownWords() {
    px::sdk::UiDocument scene;
    scene.id = "13000000-0000-4000-8000-000000000001";
    scene.rootId = "13000000-0000-4000-8000-000000000002";
    scene.name = "Button states";
    scene.width = 640;
    scene.height = 360;
    px::sdk::UiNode root;
    root.id = scene.rootId;
    root.kind = px::sdk::UiNodeKind::Group;
    root.runtimeType = "Control";
    root.name = "Root";
    root.layout.mode = px::sdk::UiLayoutMode::Free;
    root.layout.alignment = "start";
    root.layout.sizeRule = "fixed";
    root.layout.width = 640;
    root.layout.height = 360;
    scene.nodes.push_back(root);
    const auto button = [&](const char* id, const char* name, const int order) {
        px::sdk::UiNode node;
        node.id = id;
        node.parentId = scene.rootId;
        node.order = order;
        node.kind = px::sdk::UiNodeKind::Button;
        node.name = name;
        node.text = name;
        node.layout.mode = px::sdk::UiLayoutMode::Free;
        node.layout.alignment = "start";
        node.layout.sizeRule = "fixed";
        node.layout.y = static_cast<float>(order) * 40.0f;
        node.layout.width = 200;
        node.layout.height = 36;
        return node;
    };
    auto styled = button("13000000-0000-4000-8000-000000000003", "Styled", 1);
    styled.appearance.cornerRadius = 4.0f;
    styled.appearance.backgroundColor = "#202020FF";
    styled.appearance.hoverBackgroundColor = "#404040FF";
    styled.appearance.pressedBackgroundColor = "#101010FF";
    styled.appearance.pressedBorderColor = "#FFCC00FF";
    styled.appearance.pressedTextColor = "#FFCC00FF";
    styled.appearance.disabledBackgroundColor = "#00000055";
    styled.appearance.disabledBorderColor = "#FFFFFF22";
    styled.appearance.disabledTextColor = "#FFFFFF66";
    scene.nodes.push_back(styled);
    auto derived = button("13000000-0000-4000-8000-000000000004", "Derived", 2);
    derived.appearance.cornerRadius = 4.0f;
    derived.appearance.hoverBackgroundColor = "#FFFFFF14";
    scene.nodes.push_back(derived);
    auto future = button("13000000-0000-4000-8000-000000000005", "Start", 3);
    future.bindings.emplace("text", px::sdk::UiPropertyBinding{"stockText.title.fromANewerEngine", {}});
    scene.nodes.push_back(future);
    auto missing = button("13000000-0000-4000-8000-000000000006", "Missing", 4);
    missing.bindings.emplace("text", px::sdk::UiPropertyBinding{"strings.notInThisLocale", {}});
    scene.nodes.push_back(missing);
    auto known = button("13000000-0000-4000-8000-000000000007", "Known", 5);
    known.bindings.emplace("text", px::sdk::UiPropertyBinding{"stockText.title.start", {}});
    scene.nodes.push_back(known);

    const auto written = px::sdk::WriteUiSceneJson(scene);
    Check(written.has_value(), "a scene with pressed and disabled colours is written");
    for (const char* field : {"pressedBackgroundColor", "pressedBorderColor", "pressedTextColor",
                              "disabledBackgroundColor", "disabledBorderColor", "disabledTextColor"})
        Check(written->find(field) != std::string::npos, "pressed and disabled colours are written");
    const auto parsed = px::sdk::ParseUi(*written);
    for (const auto& diagnostic : parsed.diagnostics)
        std::cerr << diagnostic.code << ' ' << diagnostic.message << " node=" << diagnostic.nodeIndex << '\n';
    Check(parsed.Valid() && px::sdk::WriteUiSceneJson(parsed.document) == written,
          "pressed and disabled colours read back as written");

    px::ui::GalgameUI galgame;
    Check(galgame.RegisterTemplate(px::ui::GalgameUI::Screen::Title, *written, "button-states.pxui").IsOk(),
          "the scene registers");
    const auto shown = galgame.ShowTitle();
    if (!shown)
        for (const auto& diagnostic : shown.Diagnostics()) std::cerr << diagnostic.code << ' ' << diagnostic.message << '\n';
    Check(shown.IsOk(), "a stockText or strings key this engine lacks does not stop the screen");
    const auto find = [&](const char* id) {
        return dynamic_cast<px::ui::Button*>(galgame.Root()->Find(*px::Uuid::Parse(id)));
    };
    auto* styledButton = find("13000000-0000-4000-8000-000000000003");
    Check(styledButton && styledButton->GetBoxDecoration(), "a styled button has its panel");
    const auto& box = *styledButton->GetBoxDecoration();
    Check(box.pressedFill && box.pressedFill->r == 0x10 && box.pressedBorder && box.pressedBorder->g == 0xCC &&
              box.pressedText && box.disabledFill && box.disabledFill->a == 0x55 && box.disabledBorder &&
              box.disabledText && box.disabledText->a == 0x66,
          "pressed and disabled colours reach the button's panel");
    auto* derivedButton = find("13000000-0000-4000-8000-000000000004");
    Check(derivedButton && derivedButton->GetBoxDecoration() && !derivedButton->GetBoxDecoration()->pressedFill,
          "a button without a pressed colour derives one");
    const auto shade = px::ui::BoxDecoration::PressedShade({255, 255, 255, 20});
    Check(shade.a > 20 && shade.a < 60 && shade.r < 255, "a light hover wash presses a little denser");
    const auto solid = px::ui::BoxDecoration::PressedShade({200, 100, 50, 255});
    Check(solid.a == 255 && solid.r < 200 && solid.g < 100, "a solid hover colour presses darker");
    auto* futureButton = find("13000000-0000-4000-8000-000000000005");
    Check(futureButton && futureButton->Text() == "Start", "an unknown stockText key keeps the button's own text");
    auto* missingButton = find("13000000-0000-4000-8000-000000000006");
    Check(missingButton && missingButton->Text() == "Missing", "an unknown strings key keeps the button's own text");
    auto* knownButton = find("13000000-0000-4000-8000-000000000007");
    Check(knownButton && knownButton->Text() == "New Game", "a known stockText key still shows the engine's words");

    // Any other unknown path is still a mistake in the screen.
    auto broken = scene;
    broken.nodes.back().bindings["text"] = px::sdk::UiPropertyBinding{"dialogue.noSuchField", {}};
    px::ui::GalgameUI strict;
    Check(strict.RegisterTemplate(px::ui::GalgameUI::Screen::Title, *px::sdk::WriteUiSceneJson(broken),
                                  "broken.pxui").IsOk(),
          "the broken scene registers");
    const auto refused = strict.ShowTitle();
    Check(!refused && std::ranges::any_of(refused.Diagnostics(),
                                          [](const auto& diagnostic) { return diagnostic.code == "PXUI2116"; }),
          "an unknown data path that is not engine words is still refused");
}


}  // namespace

int main() {
    TestButtonStatesAndUnknownWords();
    std::cout << "Button states and unknown engine words passed\n";
    return 0;
}