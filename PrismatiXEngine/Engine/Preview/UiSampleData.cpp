#include "Engine/Preview/UiSampleData.h"

#include "Engine/Text/LanguageTag.h"
#include "Engine/UI/Binding.h"
#include "Engine/VN/GameCatalog.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>

namespace px::preview {
namespace {

using Json = nlohmann::json;
using language::kLanguages;

// One sample in English, Traditional Chinese, Simplified Chinese, Japanese.
using Words = std::array<std::string_view, kLanguages>;

std::string Pick(const Words& words, const std::string_view locale) {
    return std::string(words[language::LanguageOf(locale)]);
}

// The Player's own words for the screens it fills (PlayerBuiltinText.h).
constexpr Words kChoiceMark{"▶ Choice", "▶ 選擇", "▶ 选择", "▶ 選択肢"};
constexpr Words kReplayVoice{"♪ Replay voice", "♪ 點擊重播語音", "♪ 点击重播语音", "♪ ボイスを再生"};
constexpr Words kLockedTitle{"???", "？？？", "？？？", "？？？"};
constexpr Words kUnlocked{"Unlocked", "已解鎖", "已解锁", "解放済み"};
constexpr Words kLocked{"Locked", "尚未解鎖", "尚未解锁", "未解放"};
constexpr Words kUntitled{"Saved game", "存檔", "存档", "セーブデータ"};

constexpr Words kShirone{"Shirone", "白音", "白音", "白音"};
constexpr Words kKoharu{"Koharu", "小春", "小春", "小春"};
constexpr Words kLine{
    "The rain stopped just as the bell rang. If we run now, we can still make the last train.",
    "鐘聲響起的時候，雨剛好停了。現在跑過去的話，應該還趕得上末班車。",
    "钟声响起的时候，雨刚好停了。现在跑过去的话，应该还赶得上末班车。",
    "鐘が鳴ったちょうどその時、雨が上がった。今から走れば、まだ終電に間に合うはず。"};
constexpr std::array<Words, 3> kChoices{{
    {"Run for the station", "跑向車站", "跑向车站", "駅まで走る"},
    {"Wait for the rain to pass", "等雨停", "等雨停", "雨が止むのを待つ"},
    {"Call Koharu", "打電話給小春", "打电话给小春", "小春に電話する"},
}};
constexpr Words kInputPrompt{"What is your name?", "請輸入你的名字", "请输入你的名字", "名前を入力してください"};
constexpr Words kMinato{"Minato", "湊", "湊", "湊"};
constexpr Words kChoiceReason{"Not brave enough yet", "還沒有足夠的勇氣", "还没有足够的勇气", "まだ勇気が足りない"};
constexpr std::array<Words, 4> kChapters{{
    {"Chapter 1  Spring Rain", "第一章　春雨", "第一章　春雨", "第一章　春の雨"},
    {"Chapter 2  The Last Train", "第二章　末班車", "第二章　末班车", "第二章　終電"},
    {"Chapter 3  A Promise", "第三章　約定", "第三章　约定", "第三章　約束"},
    {"Prologue", "序章", "序章", "プロローグ"},
}};
constexpr Words kComment{"Before the choice at the station", "車站的選擇之前", "车站的选择之前", "駅での選択の前"};
constexpr std::array<Words, 6> kBacklog{{
    {"It had been raining since morning.", "從早上開始就一直在下雨。", "从早上开始就一直在下雨。", "朝からずっと雨が降っていた。"},
    {"Did you bring an umbrella?", "你有帶傘嗎？", "你有带伞吗？", "傘、持ってきた？"},
    {"No... I thought it would stop by now.", "沒有……我以為雨早就停了。", "没有……我以为雨早就停了。", "ううん……もう止むと思ってた。"},
    {"Then let's share mine. It's big enough for two.", "那就一起撐我的吧，兩個人也撐得下。", "那就一起撑我的吧，两个人也撑得下。", "じゃあ、私のに入って。二人でも大丈夫だから。"},
    {"Wait for the rain to pass", "等雨停", "等雨停", "雨が止むのを待つ"},
    {"The rain stopped just as the bell rang.", "鐘聲響起的時候，雨剛好停了。", "钟声响起的时候，雨刚好停了。", "鐘が鳴ったちょうどその時、雨が上がった。"},
}};
constexpr std::array<Words, 6> kGallery{{
    {"Under one umbrella", "同一把傘下", "同一把伞下", "相合傘"},
    {"The last train", "末班車", "末班车", "終電"},
    {"Cherry blossoms at dusk", "黃昏的櫻花", "黄昏的樱花", "夕暮れの桜"},
    {"A promise", "約定", "约定", "約束"},
    {"Summer festival", "夏日祭典", "夏日祭典", "夏祭り"},
    {"Snow on the platform", "月台上的雪", "月台上的雪", "ホームの雪"},
}};

// When each built-in save was made, as the Player shows it.
constexpr std::array<std::string_view, 5> kSaveTimes{"  04/03 21:14", "  04/02 23:51", "  03/30 19:02",
                                                     "  03/28 08:37", "  04/03 21:20"};

std::string PictureAt(const UiSampleContext& context, const std::size_t index) {
    if (context.pictures.empty()) return {};
    return context.pictures[index % context.pictures.size()];
}

diag::Diagnostic Problem(const diag::Severity severity, std::string code, std::string message,
                         std::string field, std::string quickFix = {}) {
    diag::Diagnostic diagnostic;
    diagnostic.severity = severity;
    diagnostic.code = std::move(code);
    diagnostic.category = "Preview.SampleData";
    diagnostic.message = std::move(message);
    diagnostic.source.property = std::move(field);
    diagnostic.quickFix = std::move(quickFix);
    return diagnostic;
}

// "2026-04-03T21:14" (seconds and a zone are allowed and ignored) as the
// Player writes a save's time: "  04/03 21:14".
std::optional<std::string> SaveTime(const std::string& iso, std::string* full = nullptr) {
    static const std::regex pattern(R"(^(\d{4})-(\d{2})-(\d{2})[T ](\d{2}):(\d{2})(?::\d{2}(?:\.\d+)?)?(?:Z|[+-]\d{2}:?\d{2})?$)");
    std::smatch match;
    if (!std::regex_match(iso, match, pattern)) return std::nullopt;
    // The full date as saveLoad.slots' `date` carries it: "2026/04/03 21:14".
    if (full) *full = match[1].str() + "/" + match[2].str() + "/" + match[3].str() + " " + match[4].str() + ":" + match[5].str();
    return "  " + match[2].str() + "/" + match[3].str() + " " + match[4].str() + ":" + match[5].str();
}

class Reader {
public:
    Reader(UiSampleData& data, const UiSampleContext& context) : m_data(data), m_context(context) {}

    void Warn(std::string field, std::string message) {
        m_data.diagnostics.push_back(Problem(diag::Severity::Warning, "PXPREVIEW-SAMPLE-003",
                                             std::move(message), field,
                                             "Fix or remove " + field + "; the built-in sample is shown meanwhile."));
    }

    // A project picture: kept when it exists, else reported and left out.
    std::string Picture(const Json& value, const std::string& field) {
        if (!value.is_string()) {
            Warn(field, field + " must be a project-relative picture path.");
            return {};
        }
        std::string path = value.get<std::string>();
        if (path.empty() || !m_context.exists || m_context.exists(path)) return path;
        m_data.diagnostics.push_back(Problem(diag::Severity::Warning, "PXPREVIEW-SAMPLE-004",
                                             "Sample picture is not in the project: " + path, field,
                                             "Use a picture the build includes, or leave the field out."));
        return {};
    }

    std::optional<std::string> Text(const Json& object, const char* key, const std::string& field) {
        const auto found = object.find(key);
        if (found == object.end() || found->is_null()) return std::nullopt;
        if (!found->is_string()) {
            Warn(field + "." + key, field + "." + key + " must be text.");
            return std::nullopt;
        }
        return found->get<std::string>();
    }

    std::optional<bool> Flag(const Json& object, const char* key, const std::string& field) {
        const auto found = object.find(key);
        if (found == object.end() || found->is_null()) return std::nullopt;
        if (!found->is_boolean()) {
            Warn(field + "." + key, field + "." + key + " must be true or false.");
            return std::nullopt;
        }
        return found->get<bool>();
    }

    std::optional<double> Number(const Json& object, const char* key, const std::string& field,
                                 const double minimum, const double maximum) {
        const auto found = object.find(key);
        if (found == object.end() || found->is_null()) return std::nullopt;
        if (!found->is_number() || !std::isfinite(found->get<double>())) {
            Warn(field + "." + key, field + "." + key + " must be a number.");
            return std::nullopt;
        }
        const double value = found->get<double>();
        if (value < minimum || value > maximum) {
            char range[96];
            std::snprintf(range, sizeof range, " must be from %g to %g.", minimum, maximum);
            Warn(field + "." + key, field + "." + key + range);
            return std::clamp(value, minimum, maximum);
        }
        return value;
    }

    // An array section: nullopt (and a warning) when it is not one.
    const Json* Array(const Json& root, const char* key) {
        const auto found = root.find(key);
        if (found == root.end() || found->is_null()) return nullptr;
        if (!found->is_array()) {
            Warn(key, std::string(key) + " must be a list.");
            return nullptr;
        }
        return &*found;
    }

    const Json* Object(const Json& root, const char* key) {
        const auto found = root.find(key);
        if (found == root.end() || found->is_null()) return nullptr;
        if (!found->is_object()) {
            Warn(key, std::string(key) + " must be an object.");
            return nullptr;
        }
        return &*found;
    }

    void Saves(const Json& root) {
        const Json* saves = Object(root, "saves");
        if (!saves) return;
        if (const auto page = Number(*saves, "page", "saves", 1, 999)) m_data.savePage = static_cast<int>(*page);
        if (const auto pages = Number(*saves, "pages", "saves", 1, 999)) m_data.savePages = static_cast<int>(*pages);
        m_data.savePage = std::min(m_data.savePage, m_data.savePages);
        const Json* slots = Array(*saves, "slots");
        if (!slots) return;
        std::vector<SampleSaveSlot> read;
        for (std::size_t index = 0; index < slots->size() && index < 64; ++index) {
            const Json& entry = (*slots)[index];
            const std::string field = "saves.slots[" + std::to_string(index) + "]";
            if (!entry.is_object()) {
                Warn(field, field + " must be an object.");
                continue;
            }
            SampleSaveSlot slot;
            slot.slot = static_cast<int>(index);
            if (const auto number = Number(entry, "slot", field, -1, 9999)) slot.slot = static_cast<int>(*number);
            if (Flag(entry, "auto", field).value_or(false)) slot.slot = -1;
            slot.chapter = Text(entry, "chapter", field).value_or("");
            slot.comment = Text(entry, "comment", field).value_or("");
            slot.line = Text(entry, "line", field).value_or("");
            slot.speaker = Text(entry, "speaker", field).value_or("");
            if (const auto group = Text(entry, "group", field)) {
                if (*group == "quick" || *group == "auto" || group->empty()) slot.group = *group;
                else Warn(field + ".group", field + ".group must be \"quick\", \"auto\" or \"\".");
            }
            if (slot.slot < 0 && slot.group.empty()) slot.group = "auto";
            if (const auto date = Text(entry, "date", field)) {
                std::string full;
                if (const auto shown = SaveTime(*date, &full)) {
                    slot.date = full;
                    slot.subtitle = *shown;
                } else Warn(field + ".date", field + ".date must read like 2026-04-03T21:14.");
            }
            if (const auto subtitle = Text(entry, "subtitle", field)) slot.subtitle = *subtitle;
            if (entry.contains("image") && !entry["image"].is_null())
                slot.image = Picture(entry["image"], field + ".image");
            const bool empty = Flag(entry, "empty", field).value_or(false);
            slot.occupied = !empty;
            if (empty) slot = {slot.slot, false, {}, {}, {}, {}, {}, {}, {}, {}};
            read.push_back(std::move(slot));
        }
        m_data.saves = std::move(read);
    }

    void Backlog(const Json& root) {
        const Json* lines = Array(root, "backlog");
        if (!lines) return;
        m_data.backlog = Lines(*lines, "backlog");
    }

    std::vector<SampleBacklogLine> Lines(const Json& lines, const std::string& section) {
        std::vector<SampleBacklogLine> read;
        for (std::size_t index = 0; index < lines.size() && index < 500; ++index) {
            const Json& entry = lines[index];
            const std::string field = section + "[" + std::to_string(index) + "]";
            if (!entry.is_object()) {
                Warn(field, field + " must be an object.");
                continue;
            }
            SampleBacklogLine line;
            line.speaker = Text(entry, "speaker", field).value_or("");
            line.text = Text(entry, "text", field).value_or("");
            line.voice = Flag(entry, "voice", field).value_or(false);
            line.choice = Flag(entry, "choice", field).value_or(false);
            read.push_back(std::move(line));
        }
        return read;
    }

    void Choices(const Json& root) {
        const Json* choices = Object(root, "choices");
        if (!choices) return;
        if (const Json* options = Array(*choices, "options")) {
            std::vector<SampleChoice> read;
            for (std::size_t index = 0; index < options->size() && index < 16; ++index) {
                const Json& entry = (*options)[index];
                const std::string field = "choices.options[" + std::to_string(index) + "]";
                SampleChoice choice;
                if (entry.is_string()) choice.text = entry.get<std::string>();
                else if (entry.is_object()) {
                    choice.text = Text(entry, "text", field).value_or("");
                    choice.disabled = Flag(entry, "disabled", field).value_or(false);
                    choice.reason = Text(entry, "reason", field).value_or("");
                } else {
                    Warn(field, field + " must be text or an object.");
                    continue;
                }
                read.push_back(std::move(choice));
            }
            m_data.choices = std::move(read);
        }
        if (const auto timed = Flag(*choices, "timed", "choices")) m_data.choiceTimed = *timed;
        if (const auto left = Number(*choices, "timeLeft", "choices", 0, 1))
            m_data.choiceTimeLeft = static_cast<float>(*left);
        if (const auto seconds = Number(*choices, "seconds", "choices", 0, 3600))
            m_data.choiceSeconds = static_cast<int>(*seconds);
    }

    void Dialogue(const Json& root) {
        const Json* dialogue = Object(root, "dialogue");
        if (!dialogue) return;
        if (const auto speaker = Text(*dialogue, "speaker", "dialogue")) m_data.speaker = *speaker;
        if (const auto text = Text(*dialogue, "text", "dialogue")) m_data.text = *text;
        if (const auto nvl = Flag(*dialogue, "nvl", "dialogue")) m_data.nvl = *nvl;
        if (const Json* page = Array(*dialogue, "nvlLines")) m_data.nvlLines = Lines(*page, "dialogue.nvlLines");
        if (dialogue->contains("face") && !(*dialogue)["face"].is_null())
            m_data.face = Picture((*dialogue)["face"], "dialogue.face");
    }

    void Input(const Json& root) {
        const Json* input = Object(root, "input");
        if (!input) return;
        if (const auto prompt = Text(*input, "prompt", "input")) m_data.inputPrompt = *prompt;
        if (const auto value = Text(*input, "value", "input")) m_data.inputValue = *value;
    }

    void Confirm(const Json& root) {
        const Json* confirm = Object(root, "confirm");
        if (!confirm) return;
        if (const auto operation = Text(*confirm, "operation", "confirm"); operation && !operation->empty())
            m_data.confirmOperation = *operation;
    }

    void Settings(const Json& root) {
        const Json* settings = Object(root, "settings");
        if (!settings) return;
        auto& s = m_data.settings;
        // Volumes in percent, as the settings screen shows them.
        const auto volume = [&](const char* key, int& target) {
            if (const auto value = Number(*settings, key, "settings", 0, 100))
                target = static_cast<int>(std::lround(*value * 128.0 / 100.0));
        };
        volume("master", s.master);
        volume("bgm", s.bgm);
        volume("se", s.se);
        volume("voice", s.voice);
        if (const auto speed = Number(*settings, "textSpeed", "settings", 0, 120)) s.textSpeedMs = static_cast<int>(*speed);
        if (const auto scale = Number(*settings, "textScale", "settings", 0.75, 2.0)) s.textScale = static_cast<float>(*scale);
        const auto flag = [&](const char* key, bool& target) {
            if (const auto value = Flag(*settings, key, "settings")) target = *value;
        };
        flag("skipReadOnly", s.skipReadOnly);
        flag("fullscreen", s.fullscreen);
        flag("highContrast", s.highContrast);
        flag("reducedMotion", s.reducedMotion);
        flag("selfVoicing", s.selfVoicing);
        flag("timedChoices", s.timedChoices);
        flag("masterMuted", s.masterMuted);
        flag("bgmMuted", s.bgmMuted);
        flag("seMuted", s.seMuted);
        flag("voiceMuted", s.voiceMuted);
        if (const Json* languages = Array(*settings, "languages")) {
            std::vector<std::string> read;
            for (const auto& value : *languages)
                if (value.is_string() && !value.get<std::string>().empty()) read.push_back(value.get<std::string>());
            if (!read.empty()) {
                s.languages = std::move(read);
                s.languageNames.clear();
                for (const auto& tag : s.languages) s.languageNames.push_back(language::DisplayName(tag));
            }
        }
        if (const auto chosen = Text(*settings, "language", "settings")) s.language = *chosen;
    }

    void Gallery(const Json& root) {
        const Json* gallery = Array(root, "gallery");
        if (!gallery) return;
        std::vector<SampleGalleryEntry> read;
        for (std::size_t index = 0; index < gallery->size() && index < 200; ++index) {
            const Json& entry = (*gallery)[index];
            const std::string field = "gallery[" + std::to_string(index) + "]";
            if (!entry.is_object()) {
                Warn(field, field + " must be an object.");
                continue;
            }
            SampleGalleryEntry item;
            item.title = Text(entry, "title", field).value_or("");
            item.locked = Flag(entry, "locked", field).value_or(false);
            if (entry.contains("image") && !entry["image"].is_null()) item.image = Picture(entry["image"], field + ".image");
            read.push_back(std::move(item));
        }
        m_data.gallery = std::move(read);
        m_data.galleryGiven = true;
    }

    // Story variables by name, and extension data by its ext. path.
    void Values(const Json& root) {
        if (const auto variables = root.find("variables"); variables != root.end() && !variables->is_null()) {
            if (!variables->is_object()) {
                Warn("variables", "variables must map Story variable names to values.");
            } else {
                for (auto item = variables->begin(); item != variables->end(); ++item) {
                    const std::string field = "variables." + item.key();
                    auto value = JsonValue(item.value());
                    if (!value || value->Type() == VariantType::Null) {
                        Warn(field, field + " must be a number, text, true or false, a list or a table.");
                        continue;
                    }
                    m_data.variables.emplace_back(item.key(), std::move(*value));
                }
            }
        }
        if (const auto data = root.find("data"); data != root.end() && !data->is_null()) {
            if (!data->is_object()) {
                Warn("data", "data must map extension data paths (ext.<extension>.<name>) to values.");
                return;
            }
            for (auto item = data->begin(); item != data->end(); ++item) {
                const std::string field = "data." + item.key();
                if (!item.key().starts_with("ext.") || !ui::IsValidPropertyPath(item.key())) {
                    Warn(field, "data takes extension data paths (ext.<extension>.<name>), not " + item.key() + ".");
                    continue;
                }
                auto value = JsonValue(item.value());
                if (!value || value->Type() == VariantType::Null) {
                    Warn(field, field + " must be a number, text, true or false, a list or an object.");
                    continue;
                }
                m_data.data.emplace_back(item.key(), std::move(*value));
            }
        }
    }

private:
    static std::optional<Variant> JsonValue(const Json& value, const int depth = 0) {
        if (depth > 32) return std::nullopt;
        if (value.is_null()) return Variant{};
        if (value.is_boolean()) return Variant(value.get<bool>());
        if (value.is_number_integer()) return Variant(value.get<std::int64_t>());
        if (value.is_number()) return std::isfinite(value.get<double>()) ? std::optional<Variant>(Variant(value.get<double>()))
                                                                       : std::nullopt;
        if (value.is_string()) return Variant(value.get<std::string>());
        if (value.is_array()) {
            VariantArray items;
            for (const auto& item : value) {
                auto converted = JsonValue(item, depth + 1);
                if (!converted) return std::nullopt;
                items.push_back(std::move(*converted));
            }
            return Variant(std::move(items));
        }
        if (value.is_object()) {
            VariantObject fields;
            for (auto item = value.begin(); item != value.end(); ++item) {
                auto converted = JsonValue(item.value(), depth + 1);
                if (!converted) return std::nullopt;
                fields.emplace(item.key(), std::move(*converted));
            }
            return Variant(std::move(fields));
        }
        return std::nullopt;
    }

    UiSampleData& m_data;
    const UiSampleContext& m_context;
};

}  // namespace

UiSampleData BuiltinUiSampleData(const UiSampleContext& context) {
    UiSampleData data;
    const std::string locale = context.locale.empty() ? std::string("en") : context.locale;
    data.locale = locale;
    // Saves: three with a picture, one without, two empty (the auto save is
    // shown on the load screen only, as the Player does).
    data.saves.push_back({-1, true, Pick(kChapters[1], locale), std::string(kSaveTimes[4]), {}, PictureAt(context, 1)});
    data.saves.back().group = "auto";
    // The full date of a built-in sample: "  04/03 21:14" as "2026/04/03 21:14".
    const auto fullDate = [](const std::string_view shown) { return "2026/" + std::string(shown.substr(2)); };
    data.saves.back().date = fullDate(kSaveTimes[4]);
    for (int slot = 0; slot < 6; ++slot) {
        SampleSaveSlot entry{slot, slot < 4, {}, {}, {}, {}};
        if (entry.occupied) {
            entry.chapter = Pick(kChapters[static_cast<std::size_t>(slot) % kChapters.size()], locale);
            entry.subtitle = std::string(kSaveTimes[static_cast<std::size_t>(slot)]);
            entry.date = fullDate(kSaveTimes[static_cast<std::size_t>(slot)]);
            if (slot == 0) entry.group = "quick";
            if (slot < 3) entry.image = PictureAt(context, static_cast<std::size_t>(slot));
            if (slot == 1) entry.comment = Pick(kComment, locale);
        }
        data.saves.push_back(std::move(entry));
    }
    data.savePages = 5;
    // Backlog: narration, two speakers, a voiced line and a choice.
    const std::array<std::pair<const Words*, bool>, 6> speakers{{
        {nullptr, false}, {&kKoharu, true}, {&kShirone, false}, {&kKoharu, true}, {nullptr, false}, {nullptr, false}}};
    for (std::size_t index = 0; index < kBacklog.size(); ++index) {
        SampleBacklogLine line;
        line.text = Pick(kBacklog[index], locale);
        if (speakers[index].first) line.speaker = Pick(*speakers[index].first, locale);
        line.voice = speakers[index].second;
        line.choice = index == 4;
        data.backlog.push_back(std::move(line));
    }
    // Three options, the last one greyed out with its reason, on a timer.
    for (std::size_t index = 0; index < kChoices.size(); ++index)
        data.choices.push_back({Pick(kChoices[index], locale), index == 2,
                                index == 2 ? Pick(kChoiceReason, locale) : std::string{}});
    data.choiceTimed = true;
    data.choiceTimeLeft = 0.65f;
    data.choiceSeconds = 7;
    data.speaker = Pick(kShirone, locale);
    data.text = Pick(kLine, locale);
    data.inputPrompt = Pick(kInputPrompt, locale);
    data.inputValue = Pick(kMinato, locale);
    for (std::size_t index = 0; index < 4; ++index) {
        SampleBacklogLine line;
        line.text = Pick(kBacklog[index], locale);
        if (speakers[index].first) line.speaker = Pick(*speakers[index].first, locale);
        data.nvlLines.push_back(std::move(line));
    }
    // Settings: a game's first run, in this language.
    data.settings.master = 128;
    data.settings.bgm = 102;
    data.settings.se = 115;
    data.settings.voice = 128;
    data.settings.language = locale;
    data.settings.languages = {locale};
    data.settings.languageNames = {language::DisplayName(locale)};
    // Gallery: four unlocked pictures and two still locked.
    for (std::size_t index = 0; index < kGallery.size(); ++index)
        data.gallery.push_back({Pick(kGallery[index], locale), index < 4 ? PictureAt(context, index) : std::string{},
                                index >= 4});
    return data;
}

UiSampleData ReadUiSampleData(const std::string_view json, const UiSampleContext& context) {
    if (json.empty()) return BuiltinUiSampleData(context);
    const Json root = Json::parse(json, nullptr, false);
    UiSampleContext localized = context;
    if (root.is_object())
        if (const auto locale = root.find("locale"); locale != root.end() && locale->is_string() &&
                                                      !locale->get<std::string>().empty())
            localized.locale = locale->get<std::string>();
    UiSampleData data = BuiltinUiSampleData(localized);
    if (!root.is_object() ||
        (root.contains("format") && root["format"] != std::string(kUiSampleDataFormat))) {
        data.diagnostics.push_back(Problem(
            diag::Severity::Error, "PXPREVIEW-SAMPLE-001",
            "uiSampleData is not PrismatiX UI sample data", "uiSampleData",
            "Send an object with \"format\": \"PrismatiXUiSampleData\" and \"version\": 1; the built-in samples are shown meanwhile."));
        return data;
    }
    if (const auto version = root.find("version"); version != root.end()) {
        if (!version->is_number_integer() || version->get<std::int64_t>() < 1) {
            data.diagnostics.push_back(Problem(diag::Severity::Warning, "PXPREVIEW-SAMPLE-003",
                                               "uiSampleData.version must be a whole number from 1", "version",
                                               "Write \"version\": 1."));
        } else if (version->get<std::int64_t>() > kUiSampleDataVersion) {
            // Newer sample data: what this preview knows is read, the rest
            // left out, so an older preview still draws the screen.
            data.diagnostics.push_back(Problem(
                diag::Severity::Info, "PXPREVIEW-SAMPLE-002",
                "uiSampleData version " + std::to_string(version->get<std::int64_t>()) +
                    " is newer than this preview reads (" + std::to_string(kUiSampleDataVersion) +
                    "): fields it does not know are left out",
                "version", "Update the engine the preview comes from to show every field."));
        }
    }
    Reader reader(data, localized);
    if (const auto background = root.find("background"); background != root.end() && !background->is_null())
        data.background = reader.Picture(*background, "background");
    reader.Saves(root);
    reader.Backlog(root);
    reader.Choices(root);
    reader.Dialogue(root);
    reader.Input(root);
    reader.Confirm(root);
    reader.Settings(root);
    reader.Gallery(root);
    reader.Values(root);
    return data;
}

void FillSampleVariables(const UiSampleData& data, const std::vector<vn::CatalogVariable>& variables,
                         vn::VariableStore& store, std::vector<diag::Diagnostic>* problems,
                         const vn::VariableStore* story) {
    store.Reset(false);
    store.SetTextLocale(data.locale);
    if (story)
        for (const auto& variable : variables)
            if (const auto* value = story->GetValue(variable.name)) store.SetValue(variable.name, value->Clone());
    const auto numeric = [](const VariantType type) {
        return type == VariantType::Integer || type == VariantType::Number;
    };
    for (const auto& [name, value] : data.variables) {
        const std::string field = "variables." + name;
        const auto declared = std::ranges::find(variables, name, &vn::CatalogVariable::name);
        if (declared == variables.end()) {
            if (problems)
                problems->push_back(Problem(diag::Severity::Warning, "PXPREVIEW-SAMPLE-005",
                                            "The game declares no Story variable named " + name, field,
                                            "Declare it ([var " + name + "=...]) or remove the sample."));
            continue;
        }
        const VariantType want = declared->typedDefault.Type();
        const VariantType have = value.Type();
        if (want != have && !(numeric(want) && numeric(have))) {
            if (problems)
                problems->push_back(Problem(diag::Severity::Warning, "PXPREVIEW-SAMPLE-003",
                                            field + " is not the kind of value " + name + " holds", field,
                                            "Give " + name + " a value like its declared one."));
            continue;
        }
        // A whole-number variable keeps whole numbers, as the Story does.
        if (want == VariantType::Integer && have == VariantType::Number)
            store.SetValue(name, Variant(static_cast<std::int64_t>(std::llround(*value.TryGet<double>()))));
        else
            store.SetValue(name, value.Clone());
    }
}

void PublishSampleExtensionData(const UiSampleData& data, ui::GalgameUI& ui,
                                std::unordered_map<std::string, Variant>& owned) {
    for (const auto& [path, value] : data.data) {
        if (const auto held = owned.find(path); held != owned.end()) {
            // An extension wrote it since: its value, not the sample's.
            const auto current = ui.ReadUiData(path);
            if (!current || !(current.Value() == held->second)) {
                owned.erase(held);
                continue;
            }
            if (ui.UpdateUiData(path, value)) held->second = value.Clone();
        } else if (!ui.HasUiData(path)) {
            if (ui.DefineUiData(path, value.Clone())) owned.emplace(path, value.Clone());
        }
    }
}

void CopyExtensionData(const ui::GalgameUI& from, ui::ObservableViewModel& to, const UiSampleData* sample) {
    const auto put = [&to](const std::string& path, const Variant& value) {
        if (to.Describe(path)) (void)to.Write(path, value);
        else (void)to.Define(path, value.Clone(), true);
    };
    std::set<std::string, std::less<>> published;
    for (const auto& path : from.HostDataPaths()) {
        if (!path.starts_with("ext.")) continue;
        const auto value = from.ReadUiData(path);
        if (!value) continue;
        put(path, value.Value());
        published.insert(path);
    }
    if (!sample) return;
    for (const auto& [path, value] : sample->data)
        if (!published.contains(path)) put(path, value);
}

std::vector<ui::GalgameItem> SampleSaveItems(const UiSampleData& data, const bool saveMode) {
    std::vector<ui::GalgameItem> items;
    for (const auto& slot : data.saves) {
        // The save screen has no auto save to write to.
        if (saveMode && slot.slot < 0) continue;
        ui::GalgameItem item;
        item.key = "slot-" + std::to_string(slot.slot);
        item.argument = std::to_string(slot.slot);
        item.command = saveMode ? "save.slot" : "load.slot";
        if (slot.occupied) {
            item.title = slot.chapter;
            item.subtitle = slot.subtitle;
            // As the Player: a save without a chapter shows when it was made.
            if (item.title.empty() && !item.subtitle.empty()) {
                item.title = item.subtitle.substr(std::min<std::size_t>(2, item.subtitle.size()));
                item.subtitle.clear();
            }
            if (item.title.empty()) item.title = Pick(kUntitled, data.locale);
            item.image = slot.image;
            item.comment = slot.comment;
            item.date = slot.date;
            item.chapter = slot.chapter;
            item.line = slot.line;
            item.speaker = slot.speaker;
            item.group = slot.group;
        }
        item.disabled = !saveMode && !slot.occupied;
        items.push_back(std::move(item));
    }
    return items;
}

std::vector<ui::BacklogEntryPresentation> SampleBacklogEntries(const UiSampleData& data) {
    std::vector<ui::BacklogEntryPresentation> entries;
    std::uint64_t sequence = 0;
    for (const auto& line : data.backlog)
        entries.push_back({++sequence, line.choice ? Pick(kChoiceMark, data.locale) : line.speaker, line.text,
                           line.voice, line.choice});
    return entries;
}

std::vector<ui::GalgameItem> SampleBacklogItems(const UiSampleData& data) {
    std::vector<ui::GalgameItem> items;
    std::uint64_t sequence = 0;
    for (const auto& line : data.backlog) {
        ++sequence;
        const std::string speaker = line.choice ? Pick(kChoiceMark, data.locale) : line.speaker;
        ui::GalgameItem item;
        item.key = "backlog-" + std::to_string(sequence);
        item.title = speaker.empty() ? line.text : speaker + "　" + line.text;
        item.subtitle = line.voice ? Pick(kReplayVoice, data.locale) : std::string{};
        item.command = line.voice ? "backlog.voice" : "backlog.rollback";
        item.argument = std::to_string(sequence);
        items.push_back(std::move(item));
    }
    return items;
}

std::vector<ui::GalgameItem> SampleGalleryItems(const UiSampleData& data) {
    std::vector<ui::GalgameItem> items;
    for (std::size_t index = 0; index < data.gallery.size(); ++index) {
        const auto& entry = data.gallery[index];
        ui::GalgameItem item;
        item.key = "sample-cg-" + std::to_string(index + 1);
        item.title = entry.locked ? Pick(kLockedTitle, data.locale) : entry.title;
        item.subtitle = entry.locked ? Pick(kLocked, data.locale) : Pick(kUnlocked, data.locale);
        item.image = entry.locked ? std::string{} : entry.image;
        item.disabled = entry.locked;
        item.command = "cg.view";
        item.argument = entry.image;
        items.push_back(std::move(item));
    }
    return items;
}

ui::DialoguePresentation SampleDialogue(const UiSampleData& data, const bool withChoices) {
    ui::DialoguePresentation view;
    view.speaker = data.nvl ? std::string{} : data.speaker;
    view.text = data.text;
    view.fullText = data.text;
    view.face = data.face;
    view.waiting = !withChoices;
    view.nvlMode = data.nvl;
    if (data.nvl)
        for (const auto& line : data.nvlLines)
            view.nvlLines.push_back(line.speaker.empty() ? line.text : "【" + line.speaker + "】" + line.text);
    view.textScale = data.settings.textScale;
    view.reducedMotion = data.settings.reducedMotion;
    if (withChoices) {
        for (const auto& choice : data.choices) {
            view.choices.push_back(choice.text);
            view.choiceDisabled.push_back(choice.disabled);
            view.choiceReasons.push_back(choice.reason);
        }
        view.choiceTimed = data.choiceTimed && data.settings.timedChoices;
        view.choiceTimeLeft = view.choiceTimed ? data.choiceTimeLeft : 0.0f;
        view.choiceSecondsLeft = view.choiceTimed ? data.choiceSeconds : 0;
    }
    return view;
}

}  // namespace px::preview
