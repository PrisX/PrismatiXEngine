#include "Engine/UI/TextTemplate.h"

#include "Engine/Text/LanguageTag.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace px::ui {
namespace {

// A UI data path: letters (any language), digits and _, with . and [n].
bool IsPath(const std::string_view name) {
    if (name.empty() || name.front() == '.' || name.back() == '.') return false;
    for (const char character : name) {
        const auto byte = static_cast<unsigned char>(character);
        if (!(byte >= 0x80 || std::isalnum(byte) || character == '_' || character == '.' || character == '[' ||
              character == ']'))
            return false;
    }
    return name.find("..") == std::string_view::npos;
}

bool IsVariableName(const std::string_view name) {
    return IsPath(name) && name.find_first_of(".[") == std::string_view::npos;
}

std::optional<double> NumberOf(const Variant& value) {
    if (const auto* number = value.TryGet<double>()) return *number;
    if (const auto* integer = value.TryGet<std::int64_t>()) return static_cast<double>(*integer);
    return std::nullopt;
}

std::string Plain(const Variant& value, const std::string_view locale) {
    if (const auto* text = value.TryGet<std::string>()) return *text;
    if (const auto* flag = value.TryGet<bool>()) return *flag ? "true" : "false";
    if (const auto number = NumberOf(value)) return FormatNumber(*number, {}, locale);
    return {};
}

}  // namespace

NumberSeparators SeparatorsFor(const std::string_view locale) {
    const std::string tag = language::Lower(locale);
    const std::string base = tag.substr(0, tag.find('-'));
    // A comma for decimals and a point between thousands.
    for (const char* code : {"de", "es", "it", "nl", "pt", "id", "tr", "da", "el", "vi", "ro", "hr", "sl", "sr"})
        if (base == code) return {".", ","};
    // A comma for decimals and a space between thousands (no-break; a
    // narrow one in French).
    if (base == "fr") return {" ", ","};
    for (const char* code : {"ru", "uk", "pl", "cs", "sk", "sv", "fi", "nb", "no", "nn", "hu", "bg", "lt", "lv", "et"})
        if (base == code) return {" ", ","};
    // English, Chinese, Japanese, Korean and the rest.
    return {",", "."};
}

std::string FormatNumber(double value, const NumberFormat& format, const std::string_view locale) {
    if (!std::isfinite(value)) return {};
    value *= format.scale;
    char buffer[128];
    const int decimals = format.decimals ? std::clamp(*format.decimals, 0, 10) : 6;
    std::snprintf(buffer, sizeof buffer, "%.*f", decimals, value);
    std::string digits(buffer);
    if (!format.decimals && digits.find('.') != std::string::npos) {
        while (digits.back() == '0') digits.pop_back();
        if (digits.back() == '.') digits.pop_back();
    }
    // No "-0" for a value that rounds to zero.
    if (!digits.empty() && digits.front() == '-' && digits.find_first_not_of("-0.") == std::string::npos)
        digits.erase(0, 1);
    const NumberSeparators separators = SeparatorsFor(locale);
    const std::size_t sign = !digits.empty() && digits.front() == '-' ? 1 : 0;
    const std::size_t point = digits.find('.');
    std::string whole = digits.substr(sign, point == std::string::npos ? std::string::npos : point - sign);
    const std::string fraction = point == std::string::npos ? std::string{} : digits.substr(point + 1);
    if (format.grouping)
        for (std::size_t at = whole.size(); at > 3; at -= 3) whole.insert(at - 3, separators.group);
    std::string text = format.prefix;
    if (sign) text += '-';
    text += whole;
    if (!fraction.empty()) text += separators.decimal + fraction;
    return text + format.suffix;
}

std::optional<NumberFormat> ParseNumberSpec(const std::string_view spec) {
    NumberFormat format;
    std::size_t at = 0;
    if (at < spec.size() && spec[at] == ',') {
        format.grouping = true;
        ++at;
    }
    if (at < spec.size() && spec[at] == '.') {
        ++at;
        int decimals = 0;
        std::size_t digits = 0;
        while (at < spec.size() && spec[at] >= '0' && spec[at] <= '9' && digits < 2) {
            decimals = decimals * 10 + (spec[at] - '0');
            ++at;
            ++digits;
        }
        if (digits == 0 || decimals > 10) return std::nullopt;
        format.decimals = decimals;
    }
    if (at < spec.size() && spec[at] == '%') {
        format.scale = 100.0;
        format.suffix = "%";
        ++at;
    }
    if (at != spec.size() || spec.empty()) return std::nullopt;
    return format;
}

TextTemplate ParseTextTemplate(const std::string_view text) {
    TextTemplate parsed;
    std::string literal;
    const auto flush = [&] {
        if (literal.empty()) return;
        parsed.parts.push_back({.literal = std::move(literal)});
        literal.clear();
    };
    for (std::size_t at = 0; at < text.size(); ++at) {
        const char character = text[at];
        if ((character == '{' || character == '}') && at + 1 < text.size() && text[at + 1] == character) {
            literal += character;
            ++at;
            continue;
        }
        const std::size_t close = character == '{' ? text.find('}', at + 1) : std::string_view::npos;
        const std::size_t nested = character == '{' ? text.find('{', at + 1) : std::string_view::npos;
        if (close == std::string_view::npos || (nested != std::string_view::npos && nested < close)) {
            literal += character;
            continue;
        }
        const std::string_view inside = text.substr(at + 1, close - at - 1);
        const std::size_t colon = inside.find(':');
        std::string_view name = inside.substr(0, colon);
        while (!name.empty() && name.front() == ' ') name.remove_prefix(1);
        while (!name.empty() && name.back() == ' ') name.remove_suffix(1);
        std::optional<NumberFormat> format;
        if (colon != std::string_view::npos) format = ParseNumberSpec(inside.substr(colon + 1));
        if (!IsPath(name) || (colon != std::string_view::npos && !format)) {
            literal += std::string(text.substr(at, close - at + 1));
            at = close;
            continue;
        }
        flush();
        TextTemplate::Part part;
        part.written = std::string(text.substr(at, close - at + 1));
        part.format = format;
        part.variable = IsVariableName(name);
        // {name} reads as the Story shows it; with a format, its number.
        part.path = part.variable ? "vars." + std::string(name) + (format ? "" : ".text") : std::string(name);
        parsed.parts.push_back(std::move(part));
        at = close;
    }
    flush();
    return parsed;
}

std::vector<std::string> TemplatePaths(const TextTemplate& parsed) {
    std::vector<std::string> paths;
    for (const auto& part : parsed.parts)
        if (!part.path.empty() && std::find(paths.begin(), paths.end(), part.path) == paths.end())
            paths.push_back(part.path);
    return paths;
}

std::string RenderTextTemplate(const TextTemplate& parsed, const TemplateValue& value, const std::string_view locale) {
    std::string text;
    for (const auto& part : parsed.parts) {
        if (part.path.empty()) {
            text += part.literal;
            continue;
        }
        const auto found = value ? value(part.path) : std::nullopt;
        if (!found || found->Type() == VariantType::Null) {
            text += part.written;
            continue;
        }
        if (part.format) {
            if (const auto number = NumberOf(*found)) {
                text += FormatNumber(*number, *part.format, locale);
                continue;
            }
        }
        text += Plain(*found, locale);
    }
    return text;
}

}  // namespace px::ui
