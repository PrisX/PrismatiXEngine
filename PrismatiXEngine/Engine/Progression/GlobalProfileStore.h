#pragma once

#include "Engine/IO/Crypto.h"
#include "Engine/Progression/GlobalProfile.h"
#include "Engine/Progression/Persist.h"

#include <span>
#include <string>

namespace px::progress {

bool LoadGlobalProfile(GlobalProfile& profile, const std::string& path,
                       const crypto::Key* key);
// `previousGeneration`, when given, is set when the profile file was damaged
// and its previous generation was read (Persist.h).
[[nodiscard]] PersistLoadStatus LoadGlobalProfileWithFallback(
    GlobalProfile& profile, const std::string& path,
    const crypto::Key* primaryKey,
    std::span<const crypto::Key> fallbackKeys = {},
    bool* previousGeneration = nullptr);
bool SaveGlobalProfile(const GlobalProfile& profile, const std::string& path,
                       const crypto::Key* key);
bool SaveGlobalProfilePreservingExisting(
    const GlobalProfile& profile, const std::string& path,
    const crypto::Key* primaryKey,
    std::span<const crypto::Key> fallbackKeys = {});

}  // namespace px::progress
