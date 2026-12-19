#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace px::vn {

// A line as a line filter sees it, before the message shows it and the
// backlog keeps it (an extension's Engine.FilterLines /
// ctx.session.filterLines). Choice options, a greyed-out option's reason,
// captions and [notice] texts pass through the same filter, named by kind.
struct LineFilterInput {
    // As it will be shown: translated, {…} filled in, inline markup and
    // text tags kept.
    std::string_view text;
    // The speaking character's id; empty for narration.
    std::string_view character;
    // The line's stable ID (its translation key); may be empty.
    std::string_view textId;
    // The language the line is shown in.
    std::string_view locale;
    // "line", "choice", "reason" (a greyed-out option's), "caption" or
    // "notice".
    std::string_view kind;
};

// Returns the text to show. Must give the same text for the same line and
// extension state: a load, a rollback or a language switch shows the line
// again through it.
using LineFilter = std::function<std::string(const LineFilterInput&)>;

}  // namespace px::vn
