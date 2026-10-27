#pragma once

#include "Engine/SDK/RuntimeIr.h"
#include "Engine/VN/Commands/CommandRegistry.h"
#include "Engine/VN/Runtime/Program.h"

namespace px {

// Converts public Runtime IR into the same VM Program consumed by Player.
// Preview-specific behavior belongs around RuntimeSession, not in this adapter.
// Custom nodes map typed against `registry` (CommandRegistry::Global() when
// not given). The returned program is not linked: the Runtime asset
// resolver may still rewrite its arguments (vn::LinkProgram).
[[nodiscard]] vn::Program CompileRuntimeIr(const sdk::RuntimeIrDocument& document);
[[nodiscard]] vn::Program CompileRuntimeIr(const sdk::RuntimeIrDocument& document,
                                           const vn::CommandRegistry& registry);
// Moves the document's strings into the program instead of copying them.
[[nodiscard]] vn::Program CompileRuntimeIr(sdk::RuntimeIrDocument&& document,
                                           const vn::CommandRegistry& registry);

}  // namespace px
