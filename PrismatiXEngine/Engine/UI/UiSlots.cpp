#include "Engine/UI/UiSlots.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace px::ui {

std::optional<UiSlotRoute> ParseUiSlotRoute(std::string_view id) {
    constexpr std::string_view prefix = "slot.";
    if (!id.starts_with(prefix)) return std::nullopt;
    id.remove_prefix(prefix.size());
    const auto last = id.rfind('.');
    if (last == std::string_view::npos || last + 1 >= id.size()) return std::nullopt;
    int sequence = 0;
    for (const char digit : id.substr(last + 1)) {
        if (digit < '0' || digit > '9' || sequence > 99999) return std::nullopt;
        sequence = sequence * 10 + (digit - '0');
    }
    const std::string_view slot = id.substr(0, last);
    const auto dot = slot.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 >= slot.size()) return std::nullopt;
    return UiSlotRoute{std::string(slot.substr(0, dot)), std::string(slot.substr(dot + 1)), sequence};
}

std::string UiSlotContainerName(const std::string_view place) { return "slot:" + std::string(place); }

sdk::UiDocument SpliceUiSlots(const sdk::UiDocument& host, std::vector<UiSlotFragment> fragments,
                              std::vector<diag::Diagnostic>* problems) {
    std::ranges::stable_sort(fragments, {}, [](const UiSlotFragment& fragment) { return fragment.slot.sequence; });
    sdk::UiDocument result = host;
    std::unordered_set<std::string> ids;
    for (const auto& node : result.nodes) ids.insert(node.id);
    const auto report = [problems](const std::string& code, const std::string& message) {
        if (problems)
            problems->push_back({.severity = diag::Severity::Warning, .code = code, .category = "UI.Slots",
                                 .message = message});
    };
    for (const auto& fragment : fragments) {
        if (!fragment.document) continue;
        const auto& source = *fragment.document;
        const std::string slotName = fragment.slot.route + "." + fragment.slot.place;
        if (std::ranges::any_of(source.nodes, [&](const sdk::UiNode& node) {
                return node.id != source.rootId && ids.contains(node.id);
            })) {
            report("PXUI2830", "The controls for the UI slot " + slotName + " (" + source.name +
                                   ") share node ids with the screen; they are left out");
            continue;
        }
        // The container, or the screen's root where the screen has none.
        const std::string containerName = UiSlotContainerName(fragment.slot.place);
        const auto container = std::ranges::find_if(result.nodes, [&](const sdk::UiNode& node) {
            return node.name == containerName;
        });
        const std::string parent = container != result.nodes.end() ? container->id : result.rootId;
        std::uint32_t order = 0;
        std::int32_t focus = container != result.nodes.end() ? container->accessibilityFocusOrder : 0;
        // After what the place holds already (an earlier fragment's controls too).
        for (const auto& node : result.nodes) {
            if (node.parentId == parent) {
                order = std::max(order, node.order);
                focus = std::max(focus, node.accessibilityFocusOrder);
            }
            if (container == result.nodes.end()) focus = std::max(focus, node.accessibilityFocusOrder);
        }
        // The fragment's root stands for the container: its children move
        // under it, the rest of the tree as it was.
        std::vector<const sdk::UiNode*> children;
        for (const auto& node : source.nodes)
            if (node.parentId && *node.parentId == source.rootId) children.push_back(&node);
        std::ranges::stable_sort(children, {}, [](const sdk::UiNode* node) { return node->order; });
        std::unordered_map<std::string, std::uint32_t> childOrder;
        for (const auto* child : children) childOrder[child->id] = ++order;
        for (const auto& node : source.nodes) {
            if (node.id == source.rootId) continue;
            sdk::UiNode copy = node;
            if (const auto found = childOrder.find(node.id); found != childOrder.end()) {
                copy.parentId = parent;
                copy.order = found->second;
            }
            // After the slot's neighbours in focus order, in the fragment's own order.
            copy.accessibilityFocusOrder = focus + std::max(0, node.accessibilityFocusOrder);
            ids.insert(copy.id);
            result.nodes.push_back(std::move(copy));
        }
        // Its visual states and theme tokens, where the screen has none of the same id.
        for (const auto& group : source.visualStateGroups)
            if (std::ranges::none_of(result.visualStateGroups,
                                     [&group](const auto& existing) { return existing.id == group.id; }))
                result.visualStateGroups.push_back(group);
        for (const auto& token : source.theme)
            if (std::ranges::none_of(result.theme, [&token](const auto& existing) { return existing.id == token.id; }))
                result.theme.push_back(token);
        if (!source.behaviorGraph.nodes.empty() || !source.behaviorTriggers.empty())
            report("PXUI2831", "The controls for the UI slot " + slotName +
                                   " have behaviour rules, which a slot does not bring; use Actions");
    }
    return result;
}

}  // namespace px::ui
