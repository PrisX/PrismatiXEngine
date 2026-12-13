#pragma once

// Text with values in it, for a screen's label: "日期：{日期}", "{gold:,} G",
// "{vars.體力.percent:.0%}". A binding with a `template` shows it filled in
// and updates it whenever a value it names changes; a binding's `format`
// formats one bound number. Numbers follow the player's language (its
// thousands and decimal separators).
//
// In a template:
//   {name}        a Story variable as the Story shows it ({name} in a line:
//                 vars.<name>.text)
//   {a.b}         any UI data path (vars.gold.percent, ext.phone.unread,
//                 item.name in a list item)
//   {name:spec}   a number formatted: `,` groups thousands, `.N` gives N
//                 decimals, `%` shows a 0..1 share as a percent
//                 ({vars.hp.percent:.0%} -> "75%")
//   {{ and }}     a brace shown as text
// A name nothing publishes stays as written, as in a Story line.

#include "Engine/Core/Variant.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace px::ui {

struct NumberFormat {
    std::optional<int> decimals;  // fixed decimals; unset: as many as needed (at most 6)
    bool grouping = false;        // thousands separator of the language
    double scale = 1.0;           // multiplied first (100 with suffix "%" for a share)
    std::string prefix;
    std::string suffix;           // a unit: " G", "円", "%"
};

// The thousands and decimal separators of a language (BCP 47 tag).
struct NumberSeparators {
    std::string group;
    std::string decimal;
};
[[nodiscard]] NumberSeparators SeparatorsFor(std::string_view locale);

[[nodiscard]] std::string FormatNumber(double value, const NumberFormat& format, std::string_view locale);

// `spec` as written after `:` in a placeholder (",.2", ".0%"); nullopt when
// it is not one.
[[nodiscard]] std::optional<NumberFormat> ParseNumberSpec(std::string_view spec);

struct TextTemplate {
    struct Part {
        std::string literal;              // text shown as it is
        std::string path;                 // a placeholder's UI data path (empty for a literal)
        std::string written;              // the placeholder as written, shown when nothing is there
        std::optional<NumberFormat> format;
        bool variable = false;            // {name}: a Story variable
    };
    std::vector<Part> parts;
};

[[nodiscard]] TextTemplate ParseTextTemplate(std::string_view text);

// The UI data paths a template reads (what a binding listens to).
[[nodiscard]] std::vector<std::string> TemplatePaths(const TextTemplate& parsed);

using TemplateValue = std::function<std::optional<Variant>(std::string_view path)>;
[[nodiscard]] std::string RenderTextTemplate(const TextTemplate& parsed, const TemplateValue& value,
                                             std::string_view locale);

// The UI data path a host writes the player's language to, which formatted
// and templated text follows.
inline constexpr std::string_view kUiLocalePath = "ui.locale";

}  // namespace px::ui
