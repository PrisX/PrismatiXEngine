// The built-in UI types: the containers and Panel.
#include "Engine/UI/UITypeRegistry.h"
#include "Engine/UI/UITypeRegistryInternal.h"

#include "Engine/Core/TypeRegistry.h"
#include "Engine/UI/Control.h"
#include "Engine/UI/Layout.h"
#include "Engine/UI/VirtualizedView.h"
#include "Engine/UI/Widgets.h"
#include "Engine/Text/Typography.h"

#include <cmath>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace px::ui::builtin_types {

void RegisterLayoutTypes(const AddType& add) {
    add({"Container", "Control", "UI/Layout", [] { return std::make_unique<Container>(); }});
    TypeInfo edgeReveal{"EdgeRevealContainer", "Container", "UI/Layout",
                        [] { return std::make_unique<EdgeRevealContainer>(); }};
    auto edge = StringProperty(
        "edge", "Behavior",
        [](const Object& o) {
            switch (As<EdgeRevealContainer>(o)->Edge()) {
                case RevealEdge::Bottom:
                    return std::string("Bottom");
                case RevealEdge::Left:
                    return std::string("Left");
                case RevealEdge::Right:
                    return std::string("Right");
                default:
                    return std::string("Top");
            }
        },
        [](Object& o, std::string v) {
            if (v == "Top")
                As<EdgeRevealContainer>(o)->SetEdge(RevealEdge::Top);
            else if (v == "Bottom")
                As<EdgeRevealContainer>(o)->SetEdge(RevealEdge::Bottom);
            else if (v == "Left")
                As<EdgeRevealContainer>(o)->SetEdge(RevealEdge::Left);
            else if (v == "Right")
                As<EdgeRevealContainer>(o)->SetEdge(RevealEdge::Right);
            else
                return TypeError("edge expects Top, Bottom, Left, or Right");
            return Status::Ok();
        });
    edge.editor.displayName = "Reveal edge";
    edge.editor.enumChoices = {"Top", "Bottom", "Left", "Right"};
    edgeReveal.properties.push_back(std::move(edge));
    auto revealSpeed = NumberProperty(
        "revealSpeed", "Behavior",
        [](const Object& o) { return static_cast<double>(As<EdgeRevealContainer>(o)->Speed()); },
        [](Object& o, double v) {
            As<EdgeRevealContainer>(o)->SetSpeed(static_cast<float>(v));
            return Status::Ok();
        });
    revealSpeed.editor.hasRange = true;
    revealSpeed.editor.minimum = .1;
    revealSpeed.editor.maximum = 30;
    revealSpeed.editor.step = .1;
    edgeReveal.properties.push_back(std::move(revealSpeed));
    auto triggerSize = NumberProperty(
        "triggerSize", "Behavior",
        [](const Object& o) { return static_cast<double>(As<EdgeRevealContainer>(o)->TriggerSize()); },
        [](Object& o, double v) {
            As<EdgeRevealContainer>(o)->SetTriggerSize(static_cast<float>(v));
            return Status::Ok();
        });
    triggerSize.editor.hasRange = true;
    triggerSize.editor.minimum = 1;
    triggerSize.editor.maximum = 64;
    triggerSize.editor.step = 1;
    edgeReveal.properties.push_back(std::move(triggerSize));
    auto revealDistance = NumberProperty(
        "revealDistance", "Behavior",
        [](const Object& o) { return static_cast<double>(As<EdgeRevealContainer>(o)->RevealDistance()); },
        [](Object& o, double v) {
            As<EdgeRevealContainer>(o)->SetRevealDistance(static_cast<float>(v));
            return Status::Ok();
        });
    revealDistance.editor.hasRange = true;
    revealDistance.editor.minimum = 0;
    revealDistance.editor.maximum = 1920;
    revealDistance.editor.step = 1;
    edgeReveal.properties.push_back(std::move(revealDistance));
    edgeReveal.properties.push_back(BoolProperty(
        "fadeWithReveal", "Behavior",
        [](const Object& o) { return As<EdgeRevealContainer>(o)->FadeWithReveal(); },
        [](Object& o, bool v) {
            As<EdgeRevealContainer>(o)->SetFadeWithReveal(v);
            return Status::Ok();
        }));
    auto revealTrigger = StringProperty(
        "revealTrigger", "Behavior",
        [](const Object& o) {
            return As<EdgeRevealContainer>(o)->Trigger() == RevealTrigger::Manual ? std::string("Manual")
                                                                                  : std::string("Hover");
        },
        [](Object& o, std::string v) {
            if (v == "Hover")
                As<EdgeRevealContainer>(o)->SetTrigger(RevealTrigger::Hover);
            else if (v == "Manual")
                As<EdgeRevealContainer>(o)->SetTrigger(RevealTrigger::Manual);
            else
                return TypeError("revealTrigger expects Hover or Manual");
            return Status::Ok();
        });
    revealTrigger.editor.displayName = "Reveal trigger";
    revealTrigger.editor.enumChoices = {"Hover", "Manual"};
    edgeReveal.properties.push_back(std::move(revealTrigger));
    auto revealEasing = StringProperty(
        "revealEasing", "Behavior",
        [](const Object& o) {
            switch (As<EdgeRevealContainer>(o)->Easing()) {
                case RevealEasing::Linear:
                    return std::string("Linear");
                case RevealEasing::EaseInOut:
                    return std::string("EaseInOut");
                default:
                    return std::string("EaseOut");
            }
        },
        [](Object& o, std::string v) {
            if (v == "Linear")
                As<EdgeRevealContainer>(o)->SetEasing(RevealEasing::Linear);
            else if (v == "EaseOut")
                As<EdgeRevealContainer>(o)->SetEasing(RevealEasing::EaseOut);
            else if (v == "EaseInOut")
                As<EdgeRevealContainer>(o)->SetEasing(RevealEasing::EaseInOut);
            else
                return TypeError("revealEasing expects Linear, EaseOut, or EaseInOut");
            return Status::Ok();
        });
    revealEasing.editor.displayName = "Reveal easing";
    revealEasing.editor.enumChoices = {"Linear", "EaseOut", "EaseInOut"};
    edgeReveal.properties.push_back(std::move(revealEasing));
    edgeReveal.properties.push_back(BoolProperty(
        "pinned", "Behavior", [](const Object& o) { return As<EdgeRevealContainer>(o)->Pinned(); },
        [](Object& o, bool v) {
            As<EdgeRevealContainer>(o)->SetPinned(v);
            return Status::Ok();
        }));
    add(std::move(edgeReveal));
    TypeInfo box{"BoxContainer", "Container", "UI/Layout",
                 [] { return std::make_unique<BoxContainer>(Orientation::Horizontal); }};
    box.properties.push_back(NumberProperty(
        "separation", "Layout", [](const Object& o) { return As<BoxContainer>(o)->Separation(); },
        [](Object& o, double v) {
            As<BoxContainer>(o)->SetSeparation(static_cast<float>(v));
            return Status::Ok();
        }));
    auto contentAlignment = StringProperty(
        "contentAlignment", "Layout",
        [](const Object& o) {
            const float value = As<BoxContainer>(o)->ContentAlignment();
            return std::string(value >= 1.0f ? "End" : value > 0.0f ? "Center" : "Start");
        },
        [](Object& o, std::string v) {
            if (v != "Start" && v != "Center" && v != "End") return TypeError("contentAlignment is Start, Center or End");
            As<BoxContainer>(o)->SetContentAlignment(v == "End" ? 1.0f : v == "Center" ? 0.5f : 0.0f);
            return Status::Ok();
        });
    contentAlignment.editor.displayName = "Content alignment";
    contentAlignment.editor.enumChoices = {"Start", "Center", "End"};
    box.properties.push_back(std::move(contentAlignment));
    add(std::move(box));
    add({"HBoxContainer", "BoxContainer", "UI/Layout", [] { return std::make_unique<HBoxContainer>(); }});
    add({"VBoxContainer", "BoxContainer", "UI/Layout", [] { return std::make_unique<VBoxContainer>(); }});
    TypeInfo margin{"MarginContainer", "Container", "UI/Layout",
                    [] { return std::make_unique<MarginContainer>(); }};
    margin.properties.push_back({"margins", "Layout", VariantType::Rect,
                                 PropertyFlags::Editable | PropertyFlags::Serializable, Variant(Rect{}),
                                 [](const Object& o) { return Variant(As<MarginContainer>(o)->Margins()); },
                                 [](Object& o, const Variant& v) {
                                     if (const auto* r = v.TryGet<Rect>()) {
                                         As<MarginContainer>(o)->SetMargins(r->x, r->y, r->w, r->h);
                                         return Status::Ok();
                                     }
                                     return TypeError("margins expects Rect");
                                 }});
    add(std::move(margin));
    add({"CenterContainer", "Container", "UI/Layout", [] { return std::make_unique<CenterContainer>(); }});
    TypeInfo grid{"GridContainer", "Container", "UI/Layout",
                  [] { return std::make_unique<GridContainer>(); }};
    grid.properties.push_back(NumberProperty(
        "columns", "Layout",
        [](const Object& o) { return static_cast<double>(As<GridContainer>(o)->Columns()); },
        [](Object& o, double v) {
            As<GridContainer>(o)->SetColumns(static_cast<std::size_t>(std::max(1.0, v)));
            return Status::Ok();
        }));
    grid.properties.push_back(Vec2Property(
        "gaps", "Layout", [](const Object& o) { return As<GridContainer>(o)->Gaps(); },
        [](Object& o, Vec2 v) {
            As<GridContainer>(o)->SetGaps(v);
            return Status::Ok();
        }));
    add(std::move(grid));
    add({"StackContainer", "Container", "UI/Layout", [] { return std::make_unique<StackContainer>(); }});
    add({"ScrollContainer", "Container", "UI/Layout", [] { return std::make_unique<ScrollContainer>(); }});
    TypeInfo aspect{"AspectRatioContainer", "Container", "UI/Layout",
                    [] { return std::make_unique<AspectRatioContainer>(); }};
    aspect.properties.push_back(NumberProperty(
        "ratio", "Layout", [](const Object& o) { return As<AspectRatioContainer>(o)->Ratio(); },
        [](Object& o, double v) {
            As<AspectRatioContainer>(o)->SetRatio(static_cast<float>(v));
            return Status::Ok();
        }));
    add(std::move(aspect));
    TypeInfo flow{"FlowContainer", "Container", "UI/Layout",
                  [] { return std::make_unique<FlowContainer>(); }};
    flow.properties.push_back(Vec2Property(
        "gaps", "Layout", [](const Object& o) { return As<FlowContainer>(o)->Gaps(); },
        [](Object& o, Vec2 v) {
            As<FlowContainer>(o)->SetGaps(v);
            return Status::Ok();
        }));
    add(std::move(flow));
    TypeInfo tabs{"TabContainer", "Container", "UI/Layout", [] { return std::make_unique<TabContainer>(); }};
    tabs.properties.push_back(NumberProperty(
        "current", "Behavior",
        [](const Object& o) { return static_cast<double>(As<TabContainer>(o)->Current()); },
        [](Object& o, double v) {
            As<TabContainer>(o)->SetCurrent(static_cast<std::size_t>(std::max(0.0, v)));
            return Status::Ok();
        }));
    add(std::move(tabs));
    add({"Panel", "Control", "UI/Display", [] { return std::make_unique<Panel>(); }});
}

}  // namespace px::ui::builtin_types
