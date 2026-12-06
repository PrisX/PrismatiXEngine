#include "Engine/Progression/SnapshotSections.h"

#include "Engine/Progression/SaveJsonInternal.h"
#include "Engine/Progression/SaveSystem.h"

#include <exception>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace px::progress {
namespace {

// What a container holds besides the text: a map node or a string object.
constexpr std::size_t kEntryOverhead = 64;
constexpr std::size_t kLineOverhead = sizeof(std::string);

constexpr std::string_view kStatePrefix = "state.";

template <class Map>
void DiffMap(const Map& from, const Map& to, std::map<std::string, std::optional<std::string>>& out) {
    for (const auto& [key, value] : to)
        if (const auto found = from.find(key); found == from.end() || found->second != value) out[key] = value;
    for (const auto& [key, value] : from)
        if (!to.contains(key)) out[key] = std::nullopt;
}

void ApplyMap(std::map<std::string, std::string>& state,
              const std::map<std::string, std::optional<std::string>>& changes) {
    for (const auto& [key, value] : changes) {
        if (value) state[key] = *value;
        else state.erase(key);
    }
}

}  // namespace

std::size_t SnapshotSections::Bytes() const {
    std::size_t bytes = 0;
    for (const auto& [key, value] : whole) bytes += key.size() + value.size() + kEntryOverhead;
    for (const auto& [key, value] : values) bytes += key.size() + value.size() + kEntryOverhead;
    for (const auto& [key, lines] : lists) {
        bytes += key.size() + kEntryOverhead;
        for (const auto& line : lines) bytes += line.size() + kLineOverhead;
    }
    return bytes;
}

std::size_t SectionDelta::Bytes() const {
    std::size_t bytes = 0;
    for (const auto& [key, value] : whole) bytes += key.size() + (value ? value->size() : 0) + kEntryOverhead;
    for (const auto& [key, value] : values) bytes += key.size() + (value ? value->size() : 0) + kEntryOverhead;
    for (const auto& [key, change] : lists) {
        bytes += key.size() + kEntryOverhead;
        for (const auto& line : change.append) bytes += line.size() + kLineOverhead;
    }
    return bytes;
}

SectionDelta DiffSections(const SnapshotSections& from, const SnapshotSections& to) {
    SectionDelta delta;
    DiffMap(from.whole, to.whole, delta.whole);
    DiffMap(from.values, to.values, delta.values);
    for (const auto& [key, lines] : to.lists) {
        const auto found = from.lists.find(key);
        std::size_t keep = 0;
        if (found != from.lists.end()) {
            const auto& before = found->second;
            while (keep < before.size() && keep < lines.size() && before[keep] == lines[keep]) ++keep;
            if (keep == before.size() && keep == lines.size()) continue;
        }
        delta.lists[key] = {keep, {lines.begin() + static_cast<std::ptrdiff_t>(keep), lines.end()}};
    }
    return delta;
}

SectionDelta KeyframeOf(const SnapshotSections& state) {
    SectionDelta delta = DiffSections({}, state);
    delta.keyframe = true;
    return delta;
}

bool ApplyDelta(SnapshotSections& state, const SectionDelta& delta) {
    if (delta.keyframe) state = {};
    ApplyMap(state.whole, delta.whole);
    ApplyMap(state.values, delta.values);
    for (const auto& [key, change] : delta.lists) {
        auto& lines = state.lists[key];
        if (change.keep > lines.size()) return false;
        lines.resize(change.keep);
        lines.insert(lines.end(), change.append.begin(), change.append.end());
    }
    return true;
}

std::optional<SnapshotSections> SnapshotToSections(const SaveSnapshot& snapshot) {
    try {
        SaveSnapshot withoutSteps;
        const SaveSnapshot* source = &snapshot;
        if (!snapshot.rollback.empty()) {
            withoutSteps = snapshot;
            withoutSteps.rollback.clear();
            source = &withoutSteps;
        }
        const Json envelope = save_json::SnapshotToJson(*source);
        SnapshotSections sections;
        for (auto field = envelope.begin(); field != envelope.end(); ++field) {
            if (field.key() != "state") {
                sections.whole[field.key()] = field->dump();
                continue;
            }
            for (auto part = field->begin(); part != field->end(); ++part) {
                const std::string name = std::string(kStatePrefix) + part.key();
                if (part.key() == "values") {
                    for (auto value = part->begin(); value != part->end(); ++value)
                        sections.values[value.key()] = value->dump();
                } else if (part.key() == "backlog" || part.key() == "nvlLines") {
                    auto& lines = sections.lists[name];
                    for (const auto& line : *part) lines.push_back(line.dump());
                } else {
                    sections.whole[name] = part->dump();
                }
            }
        }
        return sections;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<SaveSnapshot> SnapshotFromSections(const SnapshotSections& sections) {
    try {
        Json envelope = Json::object();
        Json state = Json::object();
        for (const auto& [key, text] : sections.whole) {
            if (key.starts_with(kStatePrefix)) state[key.substr(kStatePrefix.size())] = Json::parse(text);
            else envelope[key] = Json::parse(text);
        }
        Json values = Json::object();
        for (const auto& [name, text] : sections.values) values[name] = Json::parse(text);
        state["values"] = std::move(values);
        for (const auto& [key, lines] : sections.lists) {
            if (!key.starts_with(kStatePrefix)) throw std::invalid_argument("unknown list section " + key);
            Json array = Json::array();
            for (const auto& line : lines) array.push_back(Json::parse(line));
            state[key.substr(kStatePrefix.size())] = std::move(array);
        }
        envelope["state"] = std::move(state);
        return save_json::SnapshotFromJson(envelope);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

namespace save_json {
namespace {

Json ChangesToJson(const std::map<std::string, std::optional<std::string>>& changes) {
    Json out = Json::object();
    for (const auto& [key, value] : changes) out[key] = value ? Json::parse(*value) : Json(nullptr);
    return out;
}

void ChangesFromJson(const Json& json, std::map<std::string, std::optional<std::string>>& out) {
    if (!json.is_object() || json.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument("rollback step changes must be a bounded object");
    for (auto item = json.begin(); item != json.end(); ++item)
        out[item.key()] = item->is_null() ? std::nullopt : std::optional<std::string>(item->dump());
}

}  // namespace

// A step: {"first", "last", "flowsOn"?, "keyframe"?, "sections", "values",
// "lists": {name: {"keep", "append": [...]}}}. Section texts are written as
// the JSON they hold, so a save stays one readable document.
Json RollbackStepsToJson(const std::vector<SavedRollbackStep>& steps) {
    Json out = Json::array();
    for (const auto& step : steps) {
        Json saved = {{"first", step.firstBacklogSequence}, {"last", step.backlogSequence},
                      {"sections", ChangesToJson(step.delta.whole)},
                      {"values", ChangesToJson(step.delta.values)}};
        if (step.flowsOn) saved["flowsOn"] = true;
        if (step.delta.keyframe) saved["keyframe"] = true;
        Json lists = Json::object();
        for (const auto& [key, change] : step.delta.lists) {
            Json append = Json::array();
            for (const auto& line : change.append) append.push_back(Json::parse(line));
            lists[key] = {{"keep", change.keep}, {"append", std::move(append)}};
        }
        saved["lists"] = std::move(lists);
        out.push_back(std::move(saved));
    }
    return out;
}

std::vector<SavedRollbackStep> RollbackStepsFromJson(const Json& json) {
    if (!json.is_array() || json.size() > 4096) throw std::invalid_argument("rollback must be a bounded array");
    std::vector<SavedRollbackStep> steps;
    for (const auto& saved : json) {
        if (!saved.is_object()) throw std::invalid_argument("rollback step must be an object");
        SavedRollbackStep step;
        step.firstBacklogSequence = saved.at("first").get<std::uint64_t>();
        step.backlogSequence = saved.at("last").get<std::uint64_t>();
        step.flowsOn = saved.value("flowsOn", false);
        step.delta.keyframe = saved.value("keyframe", false);
        ChangesFromJson(saved.at("sections"), step.delta.whole);
        ChangesFromJson(saved.at("values"), step.delta.values);
        const Json& lists = saved.at("lists");
        if (!lists.is_object()) throw std::invalid_argument("rollback step lists must be an object");
        for (auto list = lists.begin(); list != lists.end(); ++list) {
            auto& change = step.delta.lists[list.key()];
            change.keep = list->at("keep").get<std::size_t>();
            const Json& append = list->at("append");
            if (!append.is_array() || append.size() > kMaxSaveCollectionItems)
                throw std::invalid_argument("rollback step lines must be a bounded array");
            for (const auto& line : append) change.append.push_back(line.dump());
        }
        steps.push_back(std::move(step));
    }
    return steps;
}

}  // namespace save_json
}  // namespace px::progress
