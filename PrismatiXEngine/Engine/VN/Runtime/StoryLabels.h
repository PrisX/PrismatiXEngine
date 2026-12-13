#pragma once

// Where a Story project's scene or `scene:label` starts in its compiled
// program. The compiler names scene `s` pxscene.entry.<hash> and its label
// `*name` pxscene.label.<hash> (packages/authoring-sdk/src/fnv1a64.ts); a
// plain Story keeps its labels as written, and Runtime IR may store either
// with a leading `@`.

#include "Engine/VN/Runtime/VM.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace px::vn {

inline std::string StoryFnv1a64(const std::string_view text) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= 0x100000001b3ull;
    }
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out(16, '0');
    for (int index = 15; index >= 0; --index, hash >>= 4) out[static_cast<std::size_t>(index)] = kDigits[hash & 0xF];
    return out;
}

inline std::vector<std::string> StoryLabelCandidates(const std::string& target) {
    std::vector<std::string> candidates{target, target + ":top"};
    if (const auto colon = target.rfind(':'); colon != std::string::npos) {
        const std::string scene = target.substr(0, colon);
        const std::string label = target.substr(colon + 1);
        candidates.push_back("pxscene.label." + StoryFnv1a64("scene-label:" + scene + ":" + label));
    } else {
        candidates.push_back("pxscene.entry." + StoryFnv1a64("scene-entry:" + target));
        candidates.push_back("pxscene.label." + StoryFnv1a64("scene-label:" + target + ":top"));
    }
    return candidates;
}

// The program's label for `target` (a label, a scene, or scene:label), if any.
inline std::optional<std::string> ResolveStoryLabel(const Program& program, const std::string& target) {
    for (const auto& candidate : StoryLabelCandidates(target)) {
        if (program.LabelIndex(candidate) >= 0) return candidate;
        if (program.LabelIndex("@" + candidate) >= 0) return "@" + candidate;
    }
    return std::nullopt;
}

}  // namespace px::vn
