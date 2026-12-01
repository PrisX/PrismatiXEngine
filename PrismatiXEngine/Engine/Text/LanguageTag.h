#pragma once

// The language of a BCP 47 locale tag, for the engine's own wording (Player
// notices, the stock screens) and for language lists.

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace px::language {

// The languages the engine's own wording ships in.
enum Language : std::size_t { kEnglish, kTraditionalChinese, kSimplifiedChinese, kJapanese, kLanguages };

inline std::string Lower(std::string_view value) {
    std::string result(value);
    std::ranges::transform(result, result.begin(),
                           [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::ranges::replace(result, '_', '-');
    return result;
}

// The language of a BCP 47 tag, as CLDR reads Chinese: the script subtag
// wins (zh-Hant-*, Traditional; zh-Hans-*, Simplified, even zh-Hans-TW),
// then the region (TW, HK, MO Traditional; CN, SG and the rest Simplified),
// and the old Windows names zh-CHT and zh-CHS. Plain zh is Simplified, ja is
// Japanese, and anything else reads English.
inline Language LanguageOf(const std::string_view locale) {
    const std::string tag = Lower(locale);
    std::vector<std::string_view> parts;
    for (std::size_t start = 0; start <= tag.size();) {
        const std::size_t end = std::min(tag.find('-', start), tag.size());
        parts.emplace_back(std::string_view(tag).substr(start, end - start));
        start = end + 1;
    }
    if (parts.empty()) return kEnglish;
    if (parts.front() == "ja") return kJapanese;
    if (parts.front() != "zh") return kEnglish;
    for (std::size_t index = 1; index < parts.size(); ++index) {
        if (parts[index] == "hant" || parts[index] == "cht") return kTraditionalChinese;
        if (parts[index] == "hans" || parts[index] == "chs") return kSimplifiedChinese;
    }
    for (std::size_t index = 1; index < parts.size(); ++index)
        if (parts[index] == "tw" || parts[index] == "hk" || parts[index] == "mo") return kTraditionalChinese;
    return kSimplifiedChinese;
}

// A language's own name, for a language list.
struct LanguageName {
    std::string_view language;
    std::string_view name;
};
inline constexpr LanguageName kLanguageNames[] = {
    {"en", "English"}, {"ja", "日本語"}, {"ko", "한국어"}, {"fr", "Français"}, {"de", "Deutsch"},
    {"es", "Español"}, {"pt", "Português"}, {"it", "Italiano"}, {"ru", "Русский"}, {"th", "ไทย"},
    {"vi", "Tiếng Việt"}, {"id", "Bahasa Indonesia"}, {"pl", "Polski"}, {"tr", "Türkçe"},
    {"uk", "Українська"}, {"ar", "العربية"}, {"he", "עברית"}, {"nl", "Nederlands"}};

// What a language list shows for `locale`: 繁體中文, 简体中文, 日本語,
// English, ... by the language's own name; the tag itself when unknown.
inline std::string DisplayName(const std::string_view locale) {
    const std::string tag = Lower(locale);
    const std::string_view language = std::string_view(tag).substr(0, tag.find('-'));
    if (language == "zh") return LanguageOf(locale) == kTraditionalChinese ? "繁體中文" : "简体中文";
    for (const auto& entry : kLanguageNames)
        if (entry.language == language) return std::string(entry.name);
    return std::string(locale);
}

}  // namespace px::language
