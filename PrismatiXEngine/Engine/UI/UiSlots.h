#pragma once

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/SDK/Ui.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace px::ui {

// UI slots: named places on a screen where an extension or the project adds
// controls (docs/ui-reference.md, UI slots). A slot's controls are a
// compiled screen of their own, registered as the route
// "slot.<route>.<place>.<n>": the controls on its root go into the node named
// "slot:<place>" on <route>'s screen (the stock screens have one for each
// stock slot; any screen may name its own), or, on a screen without such a
// node, onto the screen's root where they are laid out.
struct UiSlotRoute {
    std::string route;  // the screen, "hud"
    std::string place;  // "quick-menu"
    int sequence = 0;   // the declaration order the build gave it
};

// "slot.hud.quick-menu.3" is {hud, quick-menu, 3}; anything else is nothing.
[[nodiscard]] std::optional<UiSlotRoute> ParseUiSlotRoute(std::string_view id);

// The name of the node a slot's controls go into: "slot:<place>".
[[nodiscard]] std::string UiSlotContainerName(std::string_view place);

struct UiSlotFragment {
    UiSlotRoute slot;
    const sdk::UiDocument* document = nullptr;
};

// `host` with every fragment's controls added, in sequence order, after the
// container's own children: their bindings, Actions, focus (after the
// container's) and accessibility as they were written. A fragment whose node
// ids collide with the host's is left out and reported in `problems`.
[[nodiscard]] sdk::UiDocument SpliceUiSlots(const sdk::UiDocument& host, std::vector<UiSlotFragment> fragments,
                                            std::vector<diag::Diagnostic>* problems = nullptr);

}  // namespace px::ui
