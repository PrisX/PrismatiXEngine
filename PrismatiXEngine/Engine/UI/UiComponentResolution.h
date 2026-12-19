#pragma once

#include <string>

#include "Engine/Core/Result.h"
#include "Engine/SDK/Ui.h"
#include "Engine/UI/UiApplication.h"

namespace px::ui {

// A scene with every component instance replaced by the component's nodes,
// its public properties applied: the first step of UiApplication. `loader`
// reads a component by id; a missing or invalid one is a diagnostic.
Result<sdk::UiDocument> ResolveComponents(const sdk::UiDocument& source, const UiComponentLoader& loader,
                                          const std::string& scenePath);

}  // namespace px::ui
