// Precompiled header shared by the Runtime, SDK, Player and test targets
// (cmake/PrismatiXBuildSpeed.cmake, PRISMATIX_PRECOMPILED_HEADERS).
//
// Only headers that are large, included by dozens of translation units and
// rarely edited belong here: a change to any of them rebuilds everything.
// Keep out of it: <windows.h> (translation units define NOMINMAX and
// WIN32_LEAN_AND_MEAN before they include it), <cassert> (the tests build with
// assert() enabled and the libraries without, and <cassert> must see the
// translation unit's NDEBUG), Engine/Support/Logger.h (its PX_LOG_* macros
// collide with those of Engine/Native/PxPluginAbi.h, the C ABI of native
// extensions) and anything that reads a per-target definition.
#pragma once

#if defined(__cplusplus)

// The C++ standard library headers most translation units include.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

// Third-party headers with the largest parse cost.
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <SDL3/SDL.h>

// Small, long-stable engine headers every layer includes.
#include "Engine/Core/Result.h"
#include "Engine/Core/Types.h"
#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Support/Utf8Path.h"

#endif
