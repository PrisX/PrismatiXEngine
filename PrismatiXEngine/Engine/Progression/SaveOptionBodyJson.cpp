// A save file's "vm.optionBody" object: where a save inside an option's lines
// goes on when a game update removed its line (SaveJsonInternal.h).
#include "Engine/Progression/SaveJsonInternal.h"

#include <stdexcept>
#include <string>

namespace px::progress::save_json {

Json OptionBodyToJson(const vn::OptionBodyResume& body) {
    Json following = Json::array();
    for (const auto& line : body.following) following.push_back(Json::array({line.sourceId, line.operationId}));
    return {{"option", body.optionSourceId}, {"following", std::move(following)},
            {"effectsBefore", body.effectsBefore}, {"after", body.after}};
}

vn::OptionBodyResume OptionBodyFromJson(const Json& json) {
    const Json& following = json.is_object() ? json.value("following", Json::array()) : Json();
    if (!json.is_object() || !following.is_array() || following.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument("vm.optionBody is not valid");
    vn::OptionBodyResume body;
    body.optionSourceId = json.value("option", std::string{});
    body.effectsBefore = json.value("effectsBefore", true);
    body.after = json.value("after", std::string{});
    for (const auto& line : following) {
        if (!line.is_array() || line.size() != 2 || !line[0].is_string() || !line[1].is_string())
            throw std::invalid_argument("vm.optionBody line is not valid");
        body.following.push_back({line[0].get<std::string>(), line[1].get<std::string>()});
    }
    return body;
}

}  // namespace px::progress::save_json
