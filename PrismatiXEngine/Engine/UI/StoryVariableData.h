#pragma once

// Story variables as screen data, so any screen (the HUD included) shows
// them without script, and player.variableNotices: a HUD notice when one
// changes. Used by the Player and both Previews.
//
// For each variable the game declares ([var], Content/game.pxgame):
//   vars.<name>        number (a Number, also for whole numbers), text
//                      (a String) or flag (a Bool); not for a list or table
//   vars.<name>.text   the value as the Story's {name} shows it (String)
//   vars.<name>.items  list or table: one item each {key, text, value}; a
//                      list or table of a catalogue's ids ([var bag=[]
//                      catalog=items]) also carries each record's id, name,
//                      description, picture, hasPicture, known and fields,
//                      in the player's language (text is the name)
//   vars.<name>.count  list or table: how many items (Integer)
//   vars.<name>.empty  list, table or text: whether it holds nothing (Bool)
//   vars.<name>.percent, .minimum, .maximum
//                      a number declared with a range (min= max=): where
//                      the value sits, 0 at the minimum to 1 at the maximum
//                      (kept inside), and the range's ends (Numbers)

#include "Engine/Core/Variant.h"

#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace px::vn {
struct CatalogVariable;
class VariableStore;
}  // namespace px::vn

namespace px::ui {

class GalgameUI;
class ObservableViewModel;

class StoryVariableData {
public:
    // Reads player.variableNotices from the project's settings: for each
    // variable a text (a string, or one per locale) and when to show it
    // ("change", "increase" or "decrease"). False with `error` set when the
    // setting is malformed.
    bool ConfigureNotices(const nlohmann::json& settings, std::string& error);

    // Defines every path (`define`) or updates the ones whose variable
    // changed. A change shows its notice unless `quiet` (a load, a rollback,
    // a new game, a language switch: the player did not cause it). Without
    // a store (no game running yet) every variable has its default.
    void Publish(GalgameUI& ui, const std::vector<vn::CatalogVariable>& variables,
                 const vn::VariableStore* store, const std::string& locale, bool define, bool quiet);
    // The same paths in a view model of their own (the native Preview Host's
    // one-screen preview); no notices.
    void Publish(ObservableViewModel& model, const std::vector<vn::CatalogVariable>& variables,
                 const vn::VariableStore* store, const std::string& locale, bool define);

private:
    using Put = std::function<void(const std::string& path, const Variant& value)>;
    void PublishTo(const Put& put, const std::function<void(const std::string& text)>& notify,
                   const std::vector<vn::CatalogVariable>& variables, const vn::VariableStore* store,
                   const std::string& locale, bool define, bool quiet);

    struct Notice {
        std::unordered_map<std::string, std::string> text;  // locale ("" = any) -> text
        enum class When { Change, Increase, Decrease } when = When::Change;
    };
    std::unordered_map<std::string, Notice> m_notices;
    std::unordered_map<std::string, Variant> m_published;
    std::string m_locale;
};

}  // namespace px::ui
