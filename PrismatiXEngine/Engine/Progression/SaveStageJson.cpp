// A save file's "stage" object: actors, layers, nodes, particle emitters,
// tweens and their running actions (SaveJsonInternal.h).
#include "Engine/Progression/SaveSystem.h"
#include "Engine/Progression/SaveJsonInternal.h"
#include "Engine/Support/Utf8Path.h"

#include "Engine/Progression/Persist.h"
#include "Engine/Diagnostics/Diagnostic.h"

#include <filesystem>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace px::progress::save_json {

namespace {

// A running relative action, replayed from its request on load.
Json ActionToJson(const std::optional<vn::ActorActionRequest>& action, const double elapsed) {
    if (!action) return nullptr;
    return { { "preset", action->preset }, { "size", action->size },
             { "time", action->timeMs }, { "loop", action->loop },
             { "ease", action->ease }, { "elapsed", elapsed } };
}

std::optional<vn::ActorActionRequest> ActionFromJson(const Json& json, const char* owner,
                                                     double& elapsed) {
    elapsed = 0.0;
    if (json.is_null()) return std::nullopt;
    if (!json.is_object())
        throw std::invalid_argument(std::string(owner) + " action must be an object");
    elapsed = json.value("elapsed", 0.0);
    return vn::ActorActionRequest{json.value("preset", std::string{}),
                                  json.value("size", 0.0f), json.value("time", 0),
                                  json.value("loop", 1), json.value("ease", std::string{})};
}

Json ActorsToJson(const std::vector<vn::Stage::SavedActor>& actors) {
    Json arr = Json::array();
    for (const auto& a : actors) {
        Json action = ActionToJson(a.action, a.actionElapsed);
        arr.push_back({ { "name", a.name },
                        { "image", a.imagePath },
                        { "slot", a.slot },
                        { "ox", a.offsetX },
                        { "oy", a.offsetY },
                        { "scale", a.scale },
                        { "previousImage", a.previousImagePath },
                        { "alpha", a.alpha },
                        { "targetAlpha", a.targetAlpha },
                        { "previousAlpha", a.previousAlpha },
                        { "x", a.x },
                        { "targetX", a.targetX },
                        { "exiting", a.exiting },
                        { "effectOffsetX", a.effectOffsetX },
                        { "effectOffsetY", a.effectOffsetY },
                        { "effectScale", a.effectScale },
                        { "effectAlpha", a.effectAlpha },
                        { "rotation", a.rotation },
                        { "action", std::move(action) } });
        // Where it stands and how it moves, written when not the default, so
        // a save without them reads the same in this format revision.
        if (a.z != 0) arr.back()["z"] = a.z;
        if (a.flip) arr.back()["flip"] = true;
        if (a.anchorX != 0.5f) arr.back()["anchor"] = a.anchorX;
        if (a.fadeSeconds > 0.0f) arr.back()["fade"] = a.fadeSeconds;
        // A move in progress resumes where it was.
        if (a.moveDuration > 0.0f)
            arr.back()["move"] = {{"from", a.moveFrom}, {"elapsed", a.moveElapsed},
                                  {"duration", a.moveDuration}, {"ease", a.moveEase}};
    }
    return arr;
}

std::vector<vn::Stage::SavedActor> ActorsFromJson(const Json& arr) {
    std::vector<vn::Stage::SavedActor> out;
    if (!arr.is_array() || arr.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument("stage actors must be a bounded array");
    for (const auto& j : arr) {
        if (!j.is_object()) throw std::invalid_argument("stage actor must be an object");
        std::optional<vn::ActorActionRequest> action;
        double actionElapsed = 0.0;
        if (const auto saved = j.find("action"); saved != j.end())
            action = ActionFromJson(*saved, "stage actor", actionElapsed);
        out.push_back(vn::Stage::SavedActor{ j.value("name", std::string{}),
                                             j.value("image", std::string{}), j.value("slot", 2),
                                             j.value("ox", 0.0f), j.value("oy", 0.0f),
                                             j.value("scale", 1.0f),
                                             j.value("previousImage", std::string{}),
                                             j.value("alpha", 255.0f),
                                             j.value("targetAlpha", 255.0f),
                                             j.value("previousAlpha", 0.0f),
                                             j.value("x", 0.0f), j.value("targetX", 0.0f),
                                             j.value("exiting", false),
                                             j.value("effectOffsetX", 0.0f),
                                             j.value("effectOffsetY", 0.0f),
                                             j.value("effectScale", 1.0f),
                                             j.value("effectAlpha", 1.0f),
                                             std::move(action), actionElapsed });
        auto& actor = out.back();
        actor.rotation = j.value("rotation", 0.0f);
        actor.z = j.value("z", 0);
        actor.flip = j.value("flip", false);
        actor.anchorX = j.value("anchor", 0.5f);
        actor.fadeSeconds = j.value("fade", 0.0f);
        if (const auto move = j.find("move"); move != j.end()) {
            if (!move->is_object()) throw std::invalid_argument("stage actor move must be an object");
            actor.moveFrom = move->value("from", 0.0f);
            actor.moveElapsed = move->value("elapsed", 0.0f);
            actor.moveDuration = move->value("duration", 0.0f);
            actor.moveEase = move->value("ease", std::string{});
        }
    }
    return out;
}

Json LayersToJson(const std::vector<vn::Stage::SavedLayer>& layers) {
    Json arr = Json::array();
    for (const auto& l : layers) {
        arr.push_back({ { "name", l.name },
                        { "image", l.imagePath },
                        { "x", l.x },
                        { "y", l.y },
                        { "scale", l.scale },
                        { "scaleY", l.scaleY },
                        { "rotation", l.rotation },
                        { "alpha", l.alpha },
                        { "z", l.z } });
        if (l.anchored)
            arr.back()["anchor"] = Json::array({l.anchorX, l.anchorY});
        if (l.action) arr.back()["action"] = ActionToJson(l.action, l.actionElapsed);
    }
    return arr;
}

Json PlacementToJson(const std::optional<vn::Stage::Placement>& placement) {
    if (!placement) return nullptr;
    Json json{{"x", placement->x}, {"y", placement->y},
              {"zoom", placement->zoom}, {"rotation", placement->rotation}};
    if (placement->anchored)
        json["anchor"] = Json::array({placement->anchorX, placement->anchorY});
    return json;
}

std::optional<vn::Stage::Placement> PlacementFromJson(const Json& json) {
    if (json.is_null()) return std::nullopt;
    if (!json.is_object()) throw std::invalid_argument("stage framing must be an object");
    vn::Stage::Placement placement;
    placement.x = json.value("x", 0.0f);
    placement.y = json.value("y", 0.0f);
    placement.zoom = json.value("zoom", 1.0f);
    placement.rotation = json.value("rotation", 0.0f);
    if (const auto anchor = json.find("anchor"); anchor != json.end()) {
        if (!anchor->is_array() || anchor->size() != 2)
            throw std::invalid_argument("stage framing anchor must be [x, y]");
        placement.anchored = true;
        placement.anchorX = anchor->at(0).get<float>();
        placement.anchorY = anchor->at(1).get<float>();
    }
    return placement;
}

std::vector<vn::Stage::SavedLayer> LayersFromJson(const Json& arr) {
    std::vector<vn::Stage::SavedLayer> out;
    if (!arr.is_array() || arr.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument("stage layers must be a bounded array");
    for (const auto& j : arr) {
        if (!j.is_object()) throw std::invalid_argument("stage layer must be an object");
        out.push_back(vn::Stage::SavedLayer{ j.value("name", std::string{}),
                                             j.value("image", std::string{}), j.value("x", 0.0f),
                                             j.value("y", 0.0f), j.value("scale", 1.0f),
                                             j.value("alpha", 255), j.value("z", 0),
                                             j.value("scaleY", j.value("scale", 1.0f)),
                                             j.value("rotation", 0.0f) });
        if (const auto anchor = j.find("anchor"); anchor != j.end()) {
            if (!anchor->is_array() || anchor->size() != 2)
                throw std::invalid_argument("stage layer anchor must be [x, y]");
            out.back().anchored = true;
            out.back().anchorX = anchor->at(0).get<float>();
            out.back().anchorY = anchor->at(1).get<float>();
        }
        if (const auto action = j.find("action"); action != j.end())
            out.back().action = ActionFromJson(*action, "stage layer",
                                               out.back().actionElapsed);
    }
    return out;
}

Json TweenSpecToJson(const vn::Stage::TweenSpec& spec) {
    return {{"hasX", spec.hasX}, {"x", spec.x}, {"hasY", spec.hasY}, {"y", spec.y},
            {"hasScale", spec.hasScale}, {"scale", spec.scale},
            {"hasAlpha", spec.hasAlpha}, {"alpha", spec.alpha},
            {"hasRotation", spec.hasRotation}, {"rotation", spec.rotation},
            {"loop", spec.loop}, {"yoyo", spec.yoyo},
            {"durationMs", spec.durationMs}, {"ease", spec.ease}};
}

vn::Stage::TweenSpec TweenSpecFromJson(const Json& json) {
    if (!json.is_object()) throw std::invalid_argument("stage tween spec must be an object");
    vn::Stage::TweenSpec spec;
    spec.hasX = json.value("hasX", false); spec.x = json.value("x", 0.0f);
    spec.hasY = json.value("hasY", false); spec.y = json.value("y", 0.0f);
    spec.hasScale = json.value("hasScale", false); spec.scale = json.value("scale", 1.0f);
    spec.hasAlpha = json.value("hasAlpha", false); spec.alpha = json.value("alpha", 255.0f);
    spec.hasRotation = json.value("hasRotation", false); spec.rotation = json.value("rotation", 0.0f);
    spec.loop = std::clamp(json.value("loop", 1), -1, 1'000'000);
    if (spec.loop == 0) spec.loop = 1;
    spec.yoyo = json.value("yoyo", false);
    spec.durationMs = json.value("durationMs", 600); spec.ease = json.value("ease", std::string("outCubic"));
    return spec;
}

std::string_view NodeKindName(const vn::Stage::NodeKind kind) {
    switch (kind) {
        case vn::Stage::NodeKind::Group: return "group";
        case vn::Stage::NodeKind::Image: return "image";
        case vn::Stage::NodeKind::Character: return "character";
    }
    return "group";
}

vn::Stage::NodeKind NodeKindFromJson(const Json& json) {
    if (!json.is_string()) throw std::invalid_argument("stage node kind must be a string");
    const auto kind = json.get<std::string>();
    if (kind == "group") return vn::Stage::NodeKind::Group;
    if (kind == "image") return vn::Stage::NodeKind::Image;
    if (kind == "character") return vn::Stage::NodeKind::Character;
    throw std::invalid_argument("stage node kind is unsupported");
}

Json NodesToJson(const std::vector<vn::Stage::SavedNode>& nodes) {
    Json values = Json::array();
    for (const auto& node : nodes) {
        values.push_back({
            {"name", node.name}, {"kind", NodeKindName(node.kind)},
            {"parent", node.parent}, {"children", node.children},
            {"transform", {{"x", node.transform.x}, {"y", node.transform.y},
                           {"scaleX", node.transform.scaleX},
                           {"scaleY", node.transform.scaleY},
                           {"rotation", node.transform.rotation},
                           {"opacity", node.transform.opacity}}},
            {"z", node.z}, {"order", node.order}, {"visible", node.visible},
            {"effect", {{"id", node.effect},
                        {"progress", node.effectProgress},
                        {"seed", node.effectSeed},
                        {"parameters", node.effectParameters}}}});
    }
    return values;
}

std::vector<vn::Stage::SavedNode> NodesFromJson(const Json& values) {
    if (!values.is_array() || values.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument("stage nodes must be a bounded array");
    std::vector<vn::Stage::SavedNode> nodes;
    for (const auto& value : values) {
        if (!value.is_object() || !value.contains("kind") ||
            !value.contains("transform") || !value.at("transform").is_object())
            throw std::invalid_argument("stage node must be an object");
        const auto& transform = value.at("transform");
        vn::Stage::SavedNode node;
        node.name = value.value("name", std::string{});
        node.kind = NodeKindFromJson(value.at("kind"));
        node.parent = value.value("parent", std::string{});
        if (!value.value("children", Json::array()).is_array())
            throw std::invalid_argument("stage node children must be an array");
        node.children = value.value("children", Json::array())
                            .get<std::vector<std::string>>();
        node.transform = {transform.value("x", 0.0f),
                          transform.value("y", 0.0f),
                          transform.value("scaleX", 1.0f),
                          transform.value("scaleY", 1.0f),
                          transform.value("rotation", 0.0f),
                          transform.value("opacity", 1.0f)};
        node.z = value.value("z", 0);
        node.order = value.value("order", 0);
        node.visible = value.value("visible", true);
        if (const auto effect = value.find("effect"); effect != value.end()) {
            if (!effect->is_object())
                throw std::invalid_argument("stage node effect must be an object");
            node.effect = effect->value("id", std::string{});
            node.effectProgress = effect->value("progress", 0.0f);
            node.effectSeed = effect->value("seed", std::uint32_t{0});
            if (effect->contains("parameters"))
                node.effectParameters =
                    effect->at("parameters")
                        .get<std::array<std::array<float, 4>, 8>>();
        }
        nodes.push_back(std::move(node));
    }
    return nodes;
}

Json ParticleRangeToJson(const vn::ParticleRange& range) {
    return Json::array({range.minimum, range.maximum});
}

vn::ParticleRange ParticleRangeFromJson(const Json& value,
                                        const vn::ParticleRange fallback) {
    if (value.is_null()) return fallback;
    if (!value.is_array() || value.size() != 2 || !value[0].is_number() ||
        !value[1].is_number())
        throw std::invalid_argument("particle range must be [minimum, maximum]");
    return {value[0].get<float>(), value[1].get<float>()};
}

Json ParticleCurveToJson(const std::vector<vn::ParticleCurvePoint>& curve) {
    Json result = Json::array();
    for (const auto& point : curve)
        result.push_back({{"time", point.time}, {"value", point.value}});
    return result;
}

std::vector<vn::ParticleCurvePoint> ParticleCurveFromJson(const Json& value) {
    if (!value.is_array() || value.size() > 8)
        throw std::invalid_argument("particle curve must be a bounded array");
    std::vector<vn::ParticleCurvePoint> result;
    for (const auto& point : value) {
        if (!point.is_object() || !point.contains("time") ||
            !point.contains("value"))
            throw std::invalid_argument("particle curve point is invalid");
        result.push_back(
            {point.at("time").get<float>(), point.at("value").get<float>()});
    }
    return result;
}

Json ParticleColorCurveToJson(
    const std::vector<vn::ParticleColorPoint>& curve) {
    Json result = Json::array();
    for (const auto& point : curve)
        result.push_back(
            {{"time", point.time},
             {"value", {point.value.r, point.value.g, point.value.b,
                        point.value.a}}});
    return result;
}

std::vector<vn::ParticleColorPoint> ParticleColorCurveFromJson(
    const Json& value) {
    if (!value.is_array() || value.size() > 8)
        throw std::invalid_argument("particle color curve must be bounded");
    std::vector<vn::ParticleColorPoint> result;
    for (const auto& point : value) {
        if (!point.is_object() || !point.contains("time") ||
            !point.contains("value") || !point.at("value").is_array() ||
            point.at("value").size() != 4)
            throw std::invalid_argument("particle color curve point is invalid");
        const auto& color = point.at("value");
        std::array<int, 4> channels{};
        for (std::size_t index = 0; index < channels.size(); ++index) {
            channels[index] = color[index].get<int>();
            if (channels[index] < 0 || channels[index] > 255)
                throw std::invalid_argument("particle color channel is invalid");
        }
        result.push_back(
            {point.at("time").get<float>(),
             {static_cast<std::uint8_t>(channels[0]),
              static_cast<std::uint8_t>(channels[1]),
              static_cast<std::uint8_t>(channels[2]),
              static_cast<std::uint8_t>(channels[3])}});
    }
    return result;
}

Json ParticleEmittersToJson(
    const std::vector<vn::ParticleEmitterState>& emitters) {
    Json values = Json::array();
    for (const auto& emitter : emitters) {
        const auto& spec = emitter.spec;
        values.push_back({{"name", emitter.name},
                          {"preset", vn::ParticlePresetName(spec.preset)},
                          {"seed", spec.seed}, {"rate", spec.rate},
                          {"maxParticles", spec.maxParticles}, {"z", spec.z},
                          {"opacity", spec.opacity}, {"wind", spec.wind},
                          {"speed", spec.speed}, {"size", spec.size},
                          {"texture", spec.texture},
                          {"atlas", {{"columns", spec.atlasColumns},
                                     {"rows", spec.atlasRows},
                                     {"firstFrame", spec.atlasFirstFrame},
                                     {"frameCount", spec.atlasFrameCount}}},
                          {"spawnShape", vn::ParticleSpawnShapeName(spec.spawnShape)},
                          {"position", {{"x", ParticleRangeToJson(spec.positionX)},
                                        {"y", ParticleRangeToJson(spec.positionY)}}},
                          {"velocity", {{"x", ParticleRangeToJson(spec.velocityX)},
                                        {"y", ParticleRangeToJson(spec.velocityY)}}},
                          {"acceleration", {{"x", ParticleRangeToJson(spec.accelerationX)},
                                            {"y", ParticleRangeToJson(spec.accelerationY)}}},
                          {"lifetime", ParticleRangeToJson(spec.lifetime)},
                          {"rotation", ParticleRangeToJson(spec.rotation)},
                          {"angularVelocity", ParticleRangeToJson(spec.angularVelocity)},
                          {"scale", ParticleRangeToJson(spec.scale)},
                          {"initialOpacity", ParticleRangeToJson(spec.initialOpacity)},
                          {"scaleOverLifetime", ParticleCurveToJson(spec.scaleOverLifetime)},
                          {"opacityOverLifetime", ParticleCurveToJson(spec.opacityOverLifetime)},
                          {"colorOverLifetime", ParticleColorCurveToJson(spec.colorOverLifetime)},
                          {"gravity", spec.gravity}, {"variation", spec.variation},
                          {"burst", spec.burst}, {"loop", spec.loop},
                          {"duration", spec.duration}, {"advanced", spec.advanced},
                          {"ticks", emitter.ticks},
                          {"tickRemainder", emitter.tickRemainder}});
        // Story [particles]: its fade, and a fade-out under way.
        if (spec.prewarm > 0.0f) values.back()["prewarm"] = spec.prewarm;
        if (spec.fade > 0.0f) values.back()["fade"] = spec.fade;
        if (emitter.stopping) values.back()["stopTick"] = emitter.stopTick;
    }
    return values;
}

std::vector<vn::ParticleEmitterState> ParticleEmittersFromJson(
    const Json& values) {
    if (!values.is_array() || values.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument("particle emitters must be a bounded array");
    std::vector<vn::ParticleEmitterState> emitters;
    for (const auto& value : values) {
        if (!value.is_object())
            throw std::invalid_argument("particle emitter must be an object");
        const auto preset = vn::ParticlePresetFromName(
            value.value("preset", std::string{}));
        if (!preset) throw std::invalid_argument("particle preset is unsupported");
        vn::ParticleEmitterSpec spec;
        spec.preset = *preset;
        spec.seed = value.value("seed", std::uint32_t{0});
        spec.rate = value.value("rate", 0.0f);
        spec.maxParticles = value.value("maxParticles", std::uint32_t{0});
        spec.z = value.value("z", 0);
        spec.opacity = value.value("opacity", 1.0f);
        spec.wind = value.value("wind", 0.0f);
        spec.speed = value.value("speed", 1.0f);
        spec.size = value.value("size", 1.0f);
        spec.texture = value.value("texture", std::string{});
        if (const auto atlas = value.find("atlas"); atlas != value.end()) {
            if (!atlas->is_object())
                throw std::invalid_argument("particle atlas must be an object");
            spec.atlasColumns = atlas->value("columns", std::uint32_t{1});
            spec.atlasRows = atlas->value("rows", std::uint32_t{1});
            spec.atlasFirstFrame = atlas->value("firstFrame", std::uint32_t{0});
            spec.atlasFrameCount = atlas->value("frameCount", std::uint32_t{1});
        }
        const auto shape = vn::ParticleSpawnShapeFromName(
            value.value("spawnShape", std::string("box")));
        if (!shape) throw std::invalid_argument("particle spawn shape is invalid");
        spec.spawnShape = *shape;
        const auto vectorRange = [&](const char* name, vn::ParticleRange& x,
                                     vn::ParticleRange& y) {
            const auto object = value.find(name);
            if (object == value.end()) return;
            if (!object->is_object())
                throw std::invalid_argument("particle vector range is invalid");
            x = ParticleRangeFromJson(object->value("x", Json{}), x);
            y = ParticleRangeFromJson(object->value("y", Json{}), y);
        };
        vectorRange("position", spec.positionX, spec.positionY);
        vectorRange("velocity", spec.velocityX, spec.velocityY);
        vectorRange("acceleration", spec.accelerationX, spec.accelerationY);
        spec.lifetime = ParticleRangeFromJson(
            value.value("lifetime", Json{}), spec.lifetime);
        spec.rotation = ParticleRangeFromJson(
            value.value("rotation", Json{}), spec.rotation);
        spec.angularVelocity = ParticleRangeFromJson(
            value.value("angularVelocity", Json{}), spec.angularVelocity);
        spec.scale = ParticleRangeFromJson(value.value("scale", Json{}), spec.scale);
        spec.initialOpacity = ParticleRangeFromJson(
            value.value("initialOpacity", Json{}), spec.initialOpacity);
        if (value.contains("scaleOverLifetime"))
            spec.scaleOverLifetime =
                ParticleCurveFromJson(value.at("scaleOverLifetime"));
        if (value.contains("opacityOverLifetime"))
            spec.opacityOverLifetime =
                ParticleCurveFromJson(value.at("opacityOverLifetime"));
        if (value.contains("colorOverLifetime"))
            spec.colorOverLifetime =
                ParticleColorCurveFromJson(value.at("colorOverLifetime"));
        spec.gravity = value.value("gravity", 0.0f);
        spec.variation = value.value("variation", 0.0f);
        spec.burst = value.value("burst", std::uint32_t{0});
        spec.loop = value.value("loop", true);
        spec.duration = value.value("duration", 0.0f);
        spec.advanced = value.value("advanced", false);
        spec.prewarm = value.value("prewarm", 0.0f);
        spec.fade = value.value("fade", 0.0f);
        vn::ParticleEmitterState state{value.value("name", std::string{}), spec,
                                       value.value("ticks", std::uint64_t{0}),
                                       value.value("tickRemainder", 0.0)};
        if (const auto stop = value.find("stopTick"); stop != value.end()) {
            state.stopping = true;
            state.stopTick = stop->get<std::uint64_t>();
        }
        emitters.push_back(std::move(state));
    }
    return emitters;
}

std::string ColorHex(const Color color) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string hex;
    for (const std::uint8_t channel : {color.r, color.g, color.b}) {
        hex += kDigits[channel >> 4];
        hex += kDigits[channel & 15];
    }
    return hex;
}

Color ColorFromHex(const Json& value) {
    if (!value.is_string() || value.get_ref<const std::string&>().size() != 6)
        throw std::invalid_argument("stage dressing colour must be RRGGBB");
    const std::string& hex = value.get_ref<const std::string&>();
    const auto channel = [&hex](const std::size_t at) {
        std::uint8_t result = 0;
        for (std::size_t index = at; index < at + 2; ++index) {
            const char c = hex[index];
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                            : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0) throw std::invalid_argument("stage dressing colour must be RRGGBB");
            result = static_cast<std::uint8_t>(result * 16 + digit);
        }
        return result;
    };
    return {channel(0), channel(2), channel(4), 255};
}

vn::Stage::RuntimeState::SavedDressing DressingFromJson(const Json& json) {
    if (!json.is_object()) throw std::invalid_argument("stage dressing must be an object");
    vn::Stage::RuntimeState::SavedDressing d;
    const auto text = [](const Json& object, const char* key) {
        const auto found = object.find(key);
        if (found == object.end()) return std::string{};
        if (!found->is_string() || found->get_ref<const std::string&>().size() > 4096)
            throw std::invalid_argument("stage dressing text is invalid");
        return found->get<std::string>();
    };
    const auto number = [](const Json& object, const char* key, const float fallback) {
        const auto found = object.find(key);
        if (found == object.end()) return fallback;
        if (!found->is_number() || !std::isfinite(found->get<double>()))
            throw std::invalid_argument("stage dressing number is invalid");
        return found->get<float>();
    };
    if (const auto tone = json.find("tone"); tone != json.end()) {
        d.tone = text(*tone, "kind");
        d.toneColor = ColorFromHex(tone->value("color", Json("ffffff")));
        d.toneAmount = number(*tone, "amount", 1.0f);
    }
    if (const auto mask = json.find("mask"); mask != json.end()) {
        d.mask = text(*mask, "kind");
        d.maskImage = text(*mask, "image");
        d.maskAmount = number(*mask, "amount", 1.0f);
    }
    if (const auto letterbox = json.find("letterbox"); letterbox != json.end()) {
        d.letterbox = number(*letterbox, "size", 0.0f);
        d.letterboxColor = ColorFromHex(letterbox->value("color", Json("000000")));
    }
    if (const auto curtain = json.find("curtain"); curtain != json.end()) {
        d.curtain = number(*curtain, "level", 0.0f);
        d.curtainColor = ColorFromHex(curtain->value("color", Json("000000")));
    }
    if (const auto caption = json.find("caption"); caption != json.end()) {
        d.caption = text(*caption, "text");
        d.captionStyle = text(*caption, "style");
        d.captionAt = text(*caption, "at");
        d.captionHold = number(*caption, "hold", -1.0f);
        d.captionOperationId = text(*caption, "operation");
    }
    return d;
}

}  // namespace

Json StageToJson(const vn::Stage::RuntimeState& state) {
    Json tweens = Json::array();
    for (const auto& tween : state.tweens) {
        tweens.push_back({{"layer", tween.layer}, {"target", tween.target},
                          {"spec", TweenSpecToJson(tween.spec)}, {"fromX", tween.fromX},
                          {"fromY", tween.fromY}, {"fromScale", tween.fromScale},
                          {"fromAlpha", tween.fromAlpha}, {"elapsed", tween.elapsed},
                          {"duration", tween.duration}});
        if (tween.removeWhenDone) tweens.back()["removeWhenDone"] = true;
    }
    const Json motion = state.motion
        ? Json{{"path", state.motion->path},
               {"position", state.motion->position},
               {"speed", state.motion->speed},
               {"playing", state.motion->playing},
               {"awaiting", state.motion->awaiting},
               {"startMarkersPending", state.motion->startMarkersPending}}
        : Json(nullptr);
    Json stage = {{"background", state.background},
            {"previousBackground", state.previousBackground},
            {"backgroundFade", state.backgroundFade},
            {"backgroundFadeSpeed", state.backgroundFadeSpeed},
            {"backgroundFraming", PlacementToJson(state.backgroundPlacement)},
            {"previousBackgroundFraming", PlacementToJson(state.previousBackgroundPlacement)},
            {"backgroundAction", ActionToJson(state.backgroundAction,
                                              state.backgroundActionElapsed)},
            {"camera", {{"x", state.cameraX}, {"y", state.cameraY}, {"zoom", state.cameraZoom}}},
            {"shake", {{"remaining", state.shakeRemaining}, {"duration", state.shakeDuration},
                        {"amplitude", state.shakeAmplitude}, {"phase", state.shakePhase},
                        {"axis", std::string(state.shakeAxis ? 1 : 0, state.shakeAxis)},
                        {"count", state.shakeCount}}},
            {"customEffect", {{"id", state.customEffect},
                              {"progress", state.customEffectProgress},
                              {"seed", state.customEffectSeed},
                              {"sequence", state.customEffectSequence},
                              {"parameters", state.customEffectParameters}}},
            {"effects", state.screenEffects}, {"actors", ActorsToJson(state.actors)},
            {"layers", LayersToJson(state.layers)},
            {"nodes", NodesToJson(state.nodes)},
            {"particleEmitters", ParticleEmittersToJson(state.particleEmitters)},
            {"tweens", std::move(tweens)}, {"motion", motion}};
    // [arrange off]; absent while characters arrange themselves (the default).
    if (!state.autoArrange) stage["arrange"] = false;
    // The 2.5D camera: each part only when it is not at rest, so a game that
    // never uses it saves exactly what it saved before.
    auto& camera = stage["camera"];
    if (state.cameraRotation != 0.0f) camera["rotation"] = state.cameraRotation;
    if (state.cameraFocus != 0.0f) camera["focus"] = state.cameraFocus;
    if (state.cameraBlur != 0.0f) camera["blur"] = state.cameraBlur;
    if (state.cameraSway != 0.0f) camera["sway"] = state.cameraSway;
    if (state.cameraSwayTime != 0.0f) camera["swayTime"] = state.cameraSwayTime;
    if (!state.cameraMoves.empty()) {
        Json moves = Json::array();
        for (const auto& move : state.cameraMoves)
            moves.push_back({{"target", move.target}, {"property", move.property}, {"from", move.from},
                             {"to", move.to}, {"elapsed", move.elapsed}, {"duration", move.duration},
                             {"ease", move.ease}});
        camera["moves"] = std::move(moves);
    }
    if (!state.depths.empty()) {
        Json depths = Json::object();
        for (const auto& [target, depth] : state.depths) depths[target] = depth;
        stage["depths"] = std::move(depths);
    }
    // [direction ...] when it is not the project's defaults, and the
    // character the focus is on; both absent otherwise.
    if (state.direction)
        stage["direction"] = {{"focus", state.direction->focus},
                              {"camera", state.direction->camera},
                              {"motion", state.direction->motion}};
    if (state.focus) stage["focus"] = *state.focus;
    // [tone], [mask], [letterbox], [curtain], [caption]: absent while none is up.
    if (!state.dressing.Empty()) {
        const auto& d = state.dressing;
        Json dressing = Json::object();
        if (!d.tone.empty())
            dressing["tone"] = {{"kind", d.tone}, {"color", ColorHex(d.toneColor)}, {"amount", d.toneAmount}};
        if (!d.mask.empty())
            dressing["mask"] = {{"kind", d.mask}, {"image", d.maskImage}, {"amount", d.maskAmount}};
        if (d.letterbox > 0.0f)
            dressing["letterbox"] = {{"size", d.letterbox}, {"color", ColorHex(d.letterboxColor)}};
        if (d.curtain > 0.0f)
            dressing["curtain"] = {{"level", d.curtain}, {"color", ColorHex(d.curtainColor)}};
        if (!d.caption.empty()) {
            dressing["caption"] = {{"text", d.caption}, {"style", d.captionStyle}, {"at", d.captionAt},
                                   {"hold", d.captionHold}};
            if (!d.captionOperationId.empty()) dressing["caption"]["operation"] = d.captionOperationId;
        }
        stage["dressing"] = std::move(dressing);
    }
    return stage;
}

vn::Stage::RuntimeState StageFromJson(const Json& json) {
    if (!json.is_object()) throw std::invalid_argument("stage must be an object");
    vn::Stage::RuntimeState state;
    state.background = json.value("background", std::string{});
    state.previousBackground = json.value("previousBackground", std::string{});
    state.backgroundFade = json.value("backgroundFade", 1.0f);
    state.backgroundFadeSpeed = json.value("backgroundFadeSpeed", 2.5f);
    if (const auto framing = json.find("backgroundFraming"); framing != json.end())
        state.backgroundPlacement = PlacementFromJson(*framing);
    if (const auto framing = json.find("previousBackgroundFraming"); framing != json.end())
        state.previousBackgroundPlacement = PlacementFromJson(*framing);
    if (const auto action = json.find("backgroundAction"); action != json.end())
        state.backgroundAction = ActionFromJson(*action, "stage background",
                                                state.backgroundActionElapsed);
    if (const auto motion = json.find("motion");
        motion != json.end() && !motion->is_null()) {
        if (!motion->is_object() || !motion->contains("path") ||
            !motion->at("path").is_string())
            throw std::invalid_argument("stage motion must have a path");
        state.motion = vn::Stage::SavedMotion{
            motion->at("path").get<std::string>(),
            motion->at("position").get<double>(),
            motion->at("speed").get<double>(),
            motion->at("playing").get<bool>(),
            motion->at("awaiting").get<bool>(),
            motion->at("startMarkersPending").get<bool>()};
    }
    const auto& camera = json.at("camera");
    const auto& shake = json.at("shake");
    if (!camera.is_object() || !shake.is_object())
        throw std::invalid_argument("stage camera/shake must be objects");
    state.cameraX = camera.value("x", 0.0f); state.cameraY = camera.value("y", 0.0f);
    state.cameraZoom = camera.value("zoom", 1.0f);
    state.cameraRotation = camera.value("rotation", 0.0f);
    state.cameraFocus = camera.value("focus", 0.0f);
    state.cameraBlur = camera.value("blur", 0.0f);
    state.cameraSway = camera.value("sway", 0.0f);
    state.cameraSwayTime = camera.value("swayTime", 0.0f);
    if (const auto moves = camera.find("moves"); moves != camera.end()) {
        if (!moves->is_array()) throw std::invalid_argument("stage camera moves must be an array");
        for (const auto& move : *moves) {
            if (!move.is_object()) throw std::invalid_argument("stage camera move must be an object");
            state.cameraMoves.push_back({move.value("target", std::string{}), move.at("property").get<std::string>(),
                                         move.at("from").get<float>(), move.at("to").get<float>(),
                                         move.at("elapsed").get<float>(), move.at("duration").get<float>(),
                                         move.value("ease", std::string{})});
        }
    }
    if (const auto depths = json.find("depths"); depths != json.end()) {
        if (!depths->is_object()) throw std::invalid_argument("stage depths must be an object");
        for (const auto& [target, depth] : depths->items())
            state.depths.emplace_back(target, depth.get<float>());
    }
    state.shakeRemaining = shake.value("remaining", 0.0f);
    state.shakeDuration = shake.value("duration", 0.0f);
    state.shakeAmplitude = shake.value("amplitude", 0.0f);
    state.shakePhase = shake.value("phase", 0.0f);
    if (const std::string axis = shake.value("axis", std::string{});
        axis == "h" || axis == "v" || axis == "r") {
        state.shakeAxis = axis.front();
        state.shakeCount = std::clamp(shake.value("count", 10), 1, 100);
    }
    if (const auto custom = json.find("customEffect"); custom != json.end()) {
        if (!custom->is_object())
            throw std::invalid_argument("stage customEffect must be an object");
        state.customEffect = custom->value("id", std::string{});
        state.customEffectProgress = custom->value("progress", 0.0f);
        state.customEffectSeed = custom->value("seed", std::uint32_t{0});
        state.customEffectSequence =
            custom->value("sequence", std::uint32_t{0});
        if (custom->contains("parameters"))
            state.customEffectParameters =
                custom->at("parameters")
                    .get<std::array<std::array<float, 4>, 8>>();
    }
    if (!json.at("effects").is_object()) throw std::invalid_argument("stage effects must be an object");
    state.screenEffects = json.at("effects").get<std::unordered_map<std::string, float>>();
    state.actors = ActorsFromJson(json.at("actors"));
    state.autoArrange = json.value("arrange", true);
    if (const auto direction = json.find("direction"); direction != json.end()) {
        if (!direction->is_object()) throw std::invalid_argument("stage direction must be an object");
        vn::Stage::DirectionSettings settings;
        settings.focus = direction->value("focus", true);
        settings.camera = direction->value("camera", true);
        settings.motion = direction->value("motion", true);
        state.direction = settings;
    }
    if (const auto dressing = json.find("dressing"); dressing != json.end())
        state.dressing = DressingFromJson(*dressing);
    if (const auto focus = json.find("focus"); focus != json.end()) {
        if (!focus->is_string() || focus->get_ref<const std::string&>().size() > 256)
            throw std::invalid_argument("stage focus must be a short string");
        state.focus = focus->get<std::string>();
    }
    state.layers = LayersFromJson(json.at("layers"));
    if (const auto nodes = json.find("nodes"); nodes != json.end())
        state.nodes = NodesFromJson(*nodes);
    if (const auto emitters = json.find("particleEmitters"); emitters != json.end())
        state.particleEmitters = ParticleEmittersFromJson(*emitters);
    const auto& tweens = json.at("tweens");
    if (!tweens.is_array() || tweens.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument("stage tweens must be a bounded array");
    for (const auto& value : tweens) {
        if (!value.is_object()) throw std::invalid_argument("stage tween must be an object");
        state.tweens.push_back(vn::Stage::SavedTween{
            value.value("layer", false), value.value("target", std::string{}),
            TweenSpecFromJson(value.at("spec")), value.value("fromX", 0.0f),
            value.value("fromY", 0.0f), value.value("fromScale", 1.0f),
            value.value("fromAlpha", 255.0f), value.value("elapsed", 0.0f),
            value.value("duration", 0.6f), value.value("removeWhenDone", false)});
    }
    return state;
}

}  // namespace px::progress::save_json
