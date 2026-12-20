#include "Engine/Script/JavaScriptHostInternal.h"

// ctx.stage, ctx.animation and ctx.effects.

namespace px::script {

namespace {

std::optional<double> NumericVariant(const Variant& value) {
    if (const auto* number = value.TryGet<double>()) return *number;
    if (const auto* integer = value.TryGet<std::int64_t>())
        return static_cast<double>(*integer);
    return std::nullopt;
}

std::optional<vn::ParticleRange> ParticleRangeVariant(const Variant& value) {
    if (const auto number = NumericVariant(value))
        return vn::ParticleRange{static_cast<float>(*number),
                                 static_cast<float>(*number)};
    const auto* array = value.AsArray();
    if (!array || array->size() != 2) return std::nullopt;
    const auto minimum = NumericVariant(array->at(0));
    const auto maximum = NumericVariant(array->at(1));
    if (!minimum || !maximum) return std::nullopt;
    return vn::ParticleRange{static_cast<float>(*minimum),
                             static_cast<float>(*maximum)};
}

bool ParticleCurveVariant(const Variant& value,
                          std::vector<vn::ParticleCurvePoint>& result) {
    const auto* array = value.AsArray();
    if (!array || array->size() > 8) return false;
    result.clear();
    for (const auto& item : *array) {
        const auto* point = item.AsObject();
        if (!point) return false;
        const auto time = point->find("time");
        const auto sampled = point->find("value");
        if (time == point->end() || sampled == point->end()) return false;
        const auto t = NumericVariant(time->second);
        const auto v = NumericVariant(sampled->second);
        if (!t || !v) return false;
        result.push_back({static_cast<float>(*t), static_cast<float>(*v)});
    }
    return true;
}

bool ParticleColorCurveVariant(
    const Variant& value, std::vector<vn::ParticleColorPoint>& result) {
    const auto* array = value.AsArray();
    if (!array || array->size() > 8) return false;
    result.clear();
    for (const auto& item : *array) {
        const auto* point = item.AsObject();
        if (!point) return false;
        const auto time = point->find("time");
        const auto sampled = point->find("value");
        const auto* channels = sampled == point->end()
                                   ? nullptr
                                   : sampled->second.AsArray();
        const auto t = time == point->end()
                           ? std::optional<double>{}
                           : NumericVariant(time->second);
        if (!t || !channels || channels->size() != 4) return false;
        Color color;
        std::uint8_t* output[4]{&color.r, &color.g, &color.b, &color.a};
        for (std::size_t index = 0; index < 4; ++index) {
            const auto channel = NumericVariant(channels->at(index));
            if (!channel || *channel < 0.0 || *channel > 255.0 ||
                std::floor(*channel) != *channel)
                return false;
            *output[index] = static_cast<std::uint8_t>(*channel);
        }
        result.push_back({static_cast<float>(*t), color});
    }
    return true;
}

}  // namespace

// ctx.stage: backgrounds, characters, layers, nodes, particles, camera and
// screen, node and custom effects.
JSValue ScriptHost::Impl::StageOperation(
    const std::string_view operation, const int count, JSValueConst* values) {
    std::string first;
    std::string second;
    std::int64_t integer = 0;
    bool boolean = false;
    if (!services.stage)
        return JS_ThrowInternalError(context, "Stage is unavailable");
    if (operation == "stage.background") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "SetBackground requires a path");
        boolean = true;
        if (count >= 2 && !JS_IsUndefined(values[1]) &&
            !BoolArgument(count, values, 1, boolean))
            return JS_ThrowTypeError(context, "transition must be boolean");
        services.stage->SetBackground(first, boolean);
        return JS_UNDEFINED;
    }
    if (operation == "stage.backgroundWipe") {
        // The Story's [bg path transition=wipe rule=r]: the background
        // changes at once and a whole-screen rule wipe reveals it.
        if (!StringArgument(count, values, 0, first) ||
            !StringArgument(count, values, 1, second))
            return JS_ThrowTypeError(
                context, "SetBackgroundWipe requires background and rule paths");
        graphics::ScreenTransitionSpec spec;
        spec.style = "wipe";
        spec.rulePath = second;
        double seconds = spec.seconds;
        double softness = spec.softness;
        if (count >= 3 && !JS_IsUndefined(values[2]) &&
            (!NumberArgument(count, values, 2, seconds) || !std::isfinite(seconds) || seconds < 0.0))
            return JS_ThrowTypeError(context, "wipe duration must be seconds, 0 or more");
        if (count >= 4 && !JS_IsUndefined(values[3]) &&
            (!NumberArgument(count, values, 3, softness) || !(softness >= 0.0 && softness <= 1.0)))
            return JS_ThrowTypeError(context, "wipe softness must be between 0 and 1");
        if (count >= 5 && !JS_IsUndefined(values[4]) &&
            !BoolArgument(count, values, 4, spec.reverse))
            return JS_ThrowTypeError(context, "wipe reverse must be boolean");
        spec.seconds = static_cast<float>(seconds);
        spec.softness = static_cast<float>(softness);
        if (!services.playScreenTransition)
            return JS_ThrowInternalError(context, "Screen transitions are unavailable");
        services.stage->SetBackground(first, false);
        return JS_NewInt64(context, static_cast<std::int64_t>(services.playScreenTransition(spec)));
    }
    if (operation == "stage.character") {
        if (!StringArgument(count, values, 0, first) ||
            !StringArgument(count, values, 1, second))
            return JS_ThrowTypeError(context, "SetCharacter requires a name and image");
        std::int64_t slot = 2;
        bool transition = true;
        double x = 0.0, y = 0.0, scale = 1.0;
        if (count >= 3 && !JS_IsUndefined(values[2]) && !IntegerArgument(count, values, 2, slot))
            return JS_ThrowTypeError(context, "character slot must be integer");
        if (count >= 4 && !JS_IsUndefined(values[3]) && !BoolArgument(count, values, 3, transition))
            return JS_ThrowTypeError(context, "character transition must be boolean");
        if (count >= 5 && !JS_IsUndefined(values[4]) && !NumberArgument(count, values, 4, x))
            return JS_ThrowTypeError(context, "character x must be numeric");
        if (count >= 6 && !JS_IsUndefined(values[5]) && !NumberArgument(count, values, 5, y))
            return JS_ThrowTypeError(context, "character y must be numeric");
        if (count >= 7 && !JS_IsUndefined(values[6]) && !NumberArgument(count, values, 6, scale))
            return JS_ThrowTypeError(context, "character scale must be numeric");
        services.stage->SetCharacter(first, second, static_cast<int>(slot), transition,
                                     static_cast<float>(x), static_cast<float>(y),
                                     static_cast<float>(scale));
        return JS_UNDEFINED;
    }
    if (operation == "stage.clearCharacter") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "ClearCharacter requires a name");
        boolean = true;
        if (count >= 2 && !JS_IsUndefined(values[1]) && !BoolArgument(count, values, 1, boolean))
            return JS_ThrowTypeError(context, "transition must be boolean");
        services.stage->ClearCharacter(first, boolean);
        return JS_UNDEFINED;
    }
    if (operation == "stage.clearCharacters") {
        boolean = true;
        if (count >= 1 && !JS_IsUndefined(values[0]) && !BoolArgument(count, values, 0, boolean))
            return JS_ThrowTypeError(context, "transition must be boolean");
        services.stage->ClearCharacters(boolean);
        return JS_UNDEFINED;
    }
    if (operation == "stage.moveCharacter") {
        if (!StringArgument(count, values, 0, first) ||
            !IntegerArgument(count, values, 1, integer))
            return JS_ThrowTypeError(context, "MoveCharacter requires a name and slot");
        services.stage->MoveCharacter(first, static_cast<int>(integer));
        return JS_UNDEFINED;
    }
    if (operation == "stage.layer") {
        if (!StringArgument(count, values, 0, first) ||
            !StringArgument(count, values, 1, second))
            return JS_ThrowTypeError(context, "SetLayer requires a name and image");
        double x = 0.0, y = 0.0, scale = 1.0;
        std::int64_t alpha = 255, z = 0;
        if (count >= 3 && !JS_IsUndefined(values[2]) && !NumberArgument(count, values, 2, x)) return JS_ThrowTypeError(context, "layer x must be numeric");
        if (count >= 4 && !JS_IsUndefined(values[3]) && !NumberArgument(count, values, 3, y)) return JS_ThrowTypeError(context, "layer y must be numeric");
        if (count >= 5 && !JS_IsUndefined(values[4]) && !NumberArgument(count, values, 4, scale))
            return JS_ThrowTypeError(context, "layer scale must be numeric");
        if (count >= 6 && !JS_IsUndefined(values[5]) && !IntegerArgument(count, values, 5, alpha))
            return JS_ThrowTypeError(context, "layer alpha must be integer");
        if (count >= 7 && !JS_IsUndefined(values[6]) && !IntegerArgument(count, values, 6, z)) return JS_ThrowTypeError(context, "layer z must be integer");
        services.stage->SetLayer(first, second, static_cast<float>(x), static_cast<float>(y),
                                 static_cast<float>(scale),
                                 static_cast<std::uint8_t>(std::clamp<std::int64_t>(alpha, 0, 255)),
                                 static_cast<int>(z));
        return JS_UNDEFINED;
    }
    if (operation == "stage.layerTransform") {
        if (!StringArgument(count, values, 0, first) ||
            !StringArgument(count, values, 1, second))
            return JS_ThrowTypeError(
                context,
                "SetLayerTransform requires a name and image");
        double x = 0.0, y = 0.0, scaleX = 1.0, scaleY = 1.0,
               rotation = 0.0;
        std::int64_t alpha = 255, z = 0;
        if (count >= 3 && !JS_IsUndefined(values[2]) &&
            !NumberArgument(count, values, 2, x))
            return JS_ThrowTypeError(context, "layer x must be numeric");
        if (count >= 4 && !JS_IsUndefined(values[3]) &&
            !NumberArgument(count, values, 3, y))
            return JS_ThrowTypeError(context, "layer y must be numeric");
        if (count >= 5 && !JS_IsUndefined(values[4]) &&
            !NumberArgument(count, values, 4, scaleX))
            return JS_ThrowTypeError(context,
                                     "layer scaleX must be numeric");
        if (count >= 6 && !JS_IsUndefined(values[5]) &&
            !NumberArgument(count, values, 5, scaleY))
            return JS_ThrowTypeError(context,
                                     "layer scaleY must be numeric");
        if (count >= 7 && !JS_IsUndefined(values[6]) &&
            !NumberArgument(count, values, 6, rotation))
            return JS_ThrowTypeError(context,
                                     "layer rotation must be numeric");
        if (count >= 8 && !JS_IsUndefined(values[7]) &&
            !IntegerArgument(count, values, 7, alpha))
            return JS_ThrowTypeError(context,
                                     "layer alpha must be integer");
        if (count >= 9 && !JS_IsUndefined(values[8]) &&
            !IntegerArgument(count, values, 8, z))
            return JS_ThrowTypeError(context, "layer z must be integer");
        services.stage->SetLayerTransform(
            first, second, static_cast<float>(x), static_cast<float>(y),
            static_cast<float>(scaleX), static_cast<float>(scaleY),
            static_cast<float>(rotation),
            static_cast<std::uint8_t>(
                std::clamp<std::int64_t>(alpha, 0, 255)),
            static_cast<int>(z));
        return JS_UNDEFINED;
    }
    if (operation == "stage.clearLayer") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "ClearLayer requires a name");
        services.stage->ClearLayer(first);
        return JS_UNDEFINED;
    }
    if (operation == "stage.group") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context,
                                     "SetStageGroup requires a name");
        if (count >= 2 && !JS_IsUndefined(values[1]) &&
            !StringArgument(count, values, 1, second))
            return JS_ThrowTypeError(context,
                                     "stage group parent must be a string");
        return JS_NewBool(context,
                          services.stage->SetGroupNode(first, second));
    }
    if (operation == "stage.nodeParent") {
        if (!StringArgument(count, values, 0, first) ||
            !StringArgument(count, values, 1, second))
            return JS_ThrowTypeError(
                context, "SetStageNodeParent requires a name and parent");
        return JS_NewBool(context,
                          services.stage->SetNodeParent(first, second));
    }
    if (operation == "stage.nodeTransform") {
        if (!StringArgument(count, values, 0, first) || count < 2 ||
            !JS_IsObject(values[1]))
            return JS_ThrowTypeError(
                context, "SetStageNodeTransform requires a name and options");
        vn::Stage::NodeTransform transform;
        if (const auto value = NumberProperty(values[1], "x"))
            transform.x = static_cast<float>(*value);
        if (const auto value = NumberProperty(values[1], "y"))
            transform.y = static_cast<float>(*value);
        if (const auto value = NumberProperty(values[1], "scaleX"))
            transform.scaleX = static_cast<float>(*value);
        if (const auto value = NumberProperty(values[1], "scaleY"))
            transform.scaleY = static_cast<float>(*value);
        if (const auto value = NumberProperty(values[1], "rotation"))
            transform.rotation = static_cast<float>(*value);
        if (const auto value = NumberProperty(values[1], "opacity"))
            transform.opacity = static_cast<float>(*value);
        return JS_NewBool(
            context, services.stage->SetNodeTransform(first, transform));
    }
    if (operation == "stage.nodeOrder") {
        std::int64_t order = 0;
        if (!StringArgument(count, values, 0, first) ||
            !IntegerArgument(count, values, 1, integer) ||
            !IntegerArgument(count, values, 2, order) ||
            integer < std::numeric_limits<int>::min() ||
            integer > std::numeric_limits<int>::max() ||
            order < std::numeric_limits<int>::min() ||
            order > std::numeric_limits<int>::max())
            return JS_ThrowTypeError(
                context, "SetStageNodeOrder requires name, z, and order");
        return JS_NewBool(context, services.stage->SetNodeOrder(
                                       first, static_cast<int>(integer),
                                       static_cast<int>(order)));
    }
    if (operation == "stage.nodeVisibility") {
        if (!StringArgument(count, values, 0, first) ||
            !BoolArgument(count, values, 1, boolean))
            return JS_ThrowTypeError(
                context, "SetStageNodeVisibility requires name and boolean");
        return JS_NewBool(context,
                          services.stage->SetNodeVisibility(first, boolean));
    }
    if (operation == "stage.removeNode") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context,
                                     "RemoveStageNode requires a name");
        services.stage->RemoveNode(first);
        return JS_UNDEFINED;
    }
    if (operation == "stage.particles") {
        if (!StringArgument(count, values, 0, first) ||
            !StringArgument(count, values, 1, second))
            return JS_ThrowTypeError(
                context, "SetParticleEmitter requires a name and preset");
        const auto preset = vn::ParticlePresetFromName(second);
        if (!preset)
            return JS_ThrowRangeError(context,
                                      "particle preset is unsupported");
        vn::ParticleEmitterSpec spec;
        spec.preset = *preset;
        if (count >= 3 && !JS_IsUndefined(values[2])) {
            if (!JS_IsObject(values[2]))
                return JS_ThrowTypeError(
                    context, "particle options must be an object");
            if (const auto value = NumberProperty(values[2], "seed")) {
                if (*value < 1.0 ||
                    *value > std::numeric_limits<std::uint32_t>::max() ||
                    std::floor(*value) != *value)
                    return JS_ThrowRangeError(
                        context, "particle seed must be a positive uint32");
                spec.seed = static_cast<std::uint32_t>(*value);
            }
            if (const auto value = NumberProperty(values[2], "rate"))
                spec.rate = static_cast<float>(*value);
            if (const auto value = NumberProperty(values[2], "maxParticles")) {
                if (*value < 1.0 || *value > 32768.0 ||
                    std::floor(*value) != *value)
                    return JS_ThrowRangeError(
                        context, "particle maxParticles must be 1..32768");
                spec.maxParticles = static_cast<std::uint32_t>(*value);
            }
            if (const auto value = NumberProperty(values[2], "z")) {
                if (*value < std::numeric_limits<int>::min() ||
                    *value > std::numeric_limits<int>::max() ||
                    std::floor(*value) != *value)
                    return JS_ThrowRangeError(
                        context, "particle z must be an integer");
                spec.z = static_cast<int>(*value);
            }
            if (const auto value = NumberProperty(values[2], "opacity"))
                spec.opacity = static_cast<float>(*value);
            if (const auto value = NumberProperty(values[2], "wind"))
                spec.wind = static_cast<float>(*value);
            if (const auto value = NumberProperty(values[2], "speed"))
                spec.speed = static_cast<float>(*value);
            if (const auto value = NumberProperty(values[2], "size"))
                spec.size = static_cast<float>(*value);

            const auto converted = FromJavaScript(values[2]);
            const auto* options = converted ? converted->AsObject() : nullptr;
            if (!options)
                return JS_ThrowTypeError(
                    context, "particle options must be JSON-compatible");
            const auto integerOption = [&](const Variant& value,
                                           std::uint32_t& output) {
                const auto number = NumericVariant(value);
                if (!number || *number < 0.0 ||
                    *number > std::numeric_limits<std::uint32_t>::max() ||
                    std::floor(*number) != *number)
                    return false;
                output = static_cast<std::uint32_t>(*number);
                return true;
            };
            if (const auto found = options->find("texture");
                found != options->end()) {
                const auto* path = found->second.TryGet<std::string>();
                if (!path)
                    return JS_ThrowTypeError(
                        context, "particle texture must be a resource path");
                spec.texture = *path;
            }
            if (const auto found = options->find("atlas");
                found != options->end()) {
                const auto* atlas = found->second.AsObject();
                if (!atlas)
                    return JS_ThrowTypeError(
                        context, "particle atlas must be an object");
                const auto assign = [&](const char* name,
                                        std::uint32_t& output) {
                    const auto value = atlas->find(name);
                    return value == atlas->end() ||
                           integerOption(value->second, output);
                };
                if (!assign("columns", spec.atlasColumns) ||
                    !assign("rows", spec.atlasRows) ||
                    !assign("firstFrame", spec.atlasFirstFrame) ||
                    !assign("frameCount", spec.atlasFrameCount))
                    return JS_ThrowRangeError(
                        context, "particle atlas fields must be uint32 values");
            }
            if (const auto found = options->find("spawnShape");
                found != options->end()) {
                const auto* shape = found->second.TryGet<std::string>();
                if (!shape)
                    return JS_ThrowTypeError(
                        context, "particle spawnShape must be a string");
                if (*shape == "point") spec.spawnShape = vn::ParticleSpawnShape::Point;
                else if (*shape == "box") spec.spawnShape = vn::ParticleSpawnShape::Box;
                else if (*shape == "line") spec.spawnShape = vn::ParticleSpawnShape::Line;
                else if (*shape == "ellipse") spec.spawnShape = vn::ParticleSpawnShape::Ellipse;
                else return JS_ThrowRangeError(
                    context, "particle spawnShape is unsupported");
                spec.advanced = true;
            }
            const auto vectorRanges = [&](const char* name,
                                          vn::ParticleRange& x,
                                          vn::ParticleRange& y) {
                const auto found = options->find(name);
                if (found == options->end()) return true;
                const auto* object = found->second.AsObject();
                if (!object) return false;
                const auto xValue = object->find("x");
                const auto yValue = object->find("y");
                const auto parsedX = xValue == object->end()
                                         ? std::optional<vn::ParticleRange>{x}
                                         : ParticleRangeVariant(xValue->second);
                const auto parsedY = yValue == object->end()
                                         ? std::optional<vn::ParticleRange>{y}
                                         : ParticleRangeVariant(yValue->second);
                if (!parsedX || !parsedY) return false;
                x = *parsedX;
                y = *parsedY;
                spec.advanced = true;
                return true;
            };
            if (!vectorRanges("position", spec.positionX, spec.positionY) ||
                !vectorRanges("velocity", spec.velocityX, spec.velocityY) ||
                !vectorRanges("acceleration", spec.accelerationX,
                              spec.accelerationY))
                return JS_ThrowTypeError(
                    context, "particle vector ranges require numeric x/y ranges");
            const auto rangeOption = [&](const char* name,
                                         vn::ParticleRange& output) {
                const auto found = options->find(name);
                if (found == options->end()) return true;
                const auto parsed = ParticleRangeVariant(found->second);
                if (!parsed) return false;
                output = *parsed;
                spec.advanced = true;
                return true;
            };
            if (!rangeOption("lifetime", spec.lifetime) ||
                !rangeOption("rotation", spec.rotation) ||
                !rangeOption("angularVelocity", spec.angularVelocity) ||
                !rangeOption("scale", spec.scale) ||
                !rangeOption("initialOpacity", spec.initialOpacity))
                return JS_ThrowTypeError(
                    context, "particle scalar ranges must be numbers or [min,max]");
            const auto curveOption = [&](const char* name,
                                         std::vector<vn::ParticleCurvePoint>& output) {
                const auto found = options->find(name);
                if (found == options->end()) return true;
                spec.advanced = true;
                return ParticleCurveVariant(found->second, output);
            };
            if (!curveOption("scaleOverLifetime", spec.scaleOverLifetime) ||
                !curveOption("opacityOverLifetime",
                             spec.opacityOverLifetime))
                return JS_ThrowTypeError(
                    context, "particle curves require bounded time/value points");
            if (const auto found = options->find("colorOverLifetime");
                found != options->end()) {
                spec.advanced = true;
                if (!ParticleColorCurveVariant(found->second,
                                               spec.colorOverLifetime))
                    return JS_ThrowTypeError(
                        context, "particle color curve is invalid");
            }
            const auto floatOption = [&](const char* name, float& output) {
                const auto found = options->find(name);
                if (found == options->end()) return true;
                const auto number = NumericVariant(found->second);
                if (!number || !std::isfinite(*number)) return false;
                output = static_cast<float>(*number);
                spec.advanced = true;
                return true;
            };
            if (!floatOption("gravity", spec.gravity) ||
                !floatOption("variation", spec.variation) ||
                !floatOption("duration", spec.duration))
                return JS_ThrowTypeError(
                    context, "particle gravity/variation/duration must be finite");
            if (const auto found = options->find("burst");
                found != options->end()) {
                spec.advanced = true;
                if (!integerOption(found->second, spec.burst))
                    return JS_ThrowRangeError(
                        context, "particle burst must be a uint32");
            }
            if (const auto found = options->find("loop");
                found != options->end()) {
                const auto* loop = found->second.TryGet<bool>();
                if (!loop)
                    return JS_ThrowTypeError(
                        context, "particle loop must be boolean");
                spec.loop = *loop;
                spec.advanced = true;
            }
        }
        return JS_NewBool(
            context, services.stage->SetParticleEmitter(first, spec));
    }
    if (operation == "stage.clearParticles") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(
                context, "ClearParticleEmitter requires a name");
        services.stage->ClearParticleEmitter(first);
        return JS_UNDEFINED;
    }
    if (operation == "stage.shake") {
        std::int64_t milliseconds = 400;
        double amplitude = 12.0;
        if (count >= 1 && !JS_IsUndefined(values[0]) && !IntegerArgument(count, values, 0, milliseconds))
            return JS_ThrowTypeError(context, "shake duration must be integer");
        if (count >= 2 && !JS_IsUndefined(values[1]) && !NumberArgument(count, values, 1, amplitude))
            return JS_ThrowTypeError(context, "shake amplitude must be numeric");
        services.stage->Shake(static_cast<int>(milliseconds), static_cast<float>(amplitude));
        return JS_UNDEFINED;
    }
    if (operation == "stage.camera") {
        double x = 0.0, y = 0.0, zoom = 1.0;
        if (!NumberArgument(count, values, 0, x) ||
            !NumberArgument(count, values, 1, y) ||
            !NumberArgument(count, values, 2, zoom) ||
            !services.stage->SetCamera(static_cast<float>(x),
                                       static_cast<float>(y),
                                       static_cast<float>(zoom)))
            return JS_ThrowRangeError(
                context, "SetCamera requires finite x/y and positive zoom");
        return JS_UNDEFINED;
    }
    if (operation == "stage.cameraTo") {
        // The 2.5D camera by values: each channel eases on its own.
        if (count < 1 || !JS_IsObject(values[0]))
            return JS_ThrowTypeError(context, "camera options must be an object");
        const int durationMs = static_cast<int>(NumberProperty(values[0], "duration").value_or(0.0));
        const std::string ease = StringProperty(values[0], "ease").value_or("inOutCubic");
        using Channel = vn::Stage::CameraChannel;
        for (const auto& [name, channel] : {std::pair{"x", Channel::X}, std::pair{"y", Channel::Y},
                                            std::pair{"zoom", Channel::Zoom}, std::pair{"rotate", Channel::Rotate},
                                            std::pair{"focus", Channel::Focus}, std::pair{"blur", Channel::Blur},
                                            std::pair{"sway", Channel::Sway}}) {
            const auto value = NumberProperty(values[0], name);
            if (value && !services.stage->MoveCamera(channel, static_cast<float>(*value), durationMs, ease))
                return JS_ThrowRangeError(context, "camera %s is out of range", name);
        }
        return JS_UNDEFINED;
    }
    if (operation == "stage.cameraMove") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "cameraMove requires a move name");
        const bool options = count >= 2 && JS_IsObject(values[1]);
        const auto duration = options ? NumberProperty(values[1], "duration") : std::nullopt;
        const int durationMs = duration ? std::max(0, static_cast<int>(*duration))
                                        : vn::Stage::CameraMoveDefaultMs(first);
        const std::string target = options ? StringProperty(values[1], "target").value_or("") : "";
        const float amount = static_cast<float>(options ? NumberProperty(values[1], "amount").value_or(1.0) : 1.0);
        const std::string ease = options ? StringProperty(values[1], "ease").value_or("") : "";
        if (!services.stage->PlayCameraMove(first, target, amount, durationMs, ease))
            return JS_ThrowRangeError(context, "unknown camera move or amount out of 0..4");
        // The seconds to wait for it (0 when it lands at once).
        const bool still = services.stage->ReducedMotion() && first != "rack-focus";
        return JS_NewFloat64(context, still ? 0.0 : durationMs / 1000.0);
    }
    if (operation == "stage.depth") {
        double depth = 0.0;
        if (!StringArgument(count, values, 0, first) || !NumberArgument(count, values, 1, depth))
            return JS_ThrowTypeError(context, "depth requires a target and a number");
        const bool options = count >= 3 && JS_IsObject(values[2]);
        const int durationMs = options ? static_cast<int>(NumberProperty(values[2], "duration").value_or(0.0)) : 0;
        const std::string ease = options ? StringProperty(values[2], "ease").value_or("") : "";
        if (!services.stage->SetDepth(first, static_cast<float>(depth), std::max(0, durationMs), ease))
            return JS_ThrowRangeError(context, "depth must be from -0.9 to 50 and name a target");
        return JS_UNDEFINED;
    }
    if (operation == "stage.cameraView") {
        const auto camera = services.stage->Camera();
        JSValue view = JS_NewObject(context);
        for (const auto& [name, value] : {std::pair{"x", camera.x}, std::pair{"y", camera.y},
                                          std::pair{"zoom", camera.zoom}, std::pair{"rotate", camera.rotation},
                                          std::pair{"focus", camera.focus}, std::pair{"blur", camera.blur},
                                          std::pair{"sway", camera.sway}})
            JS_SetPropertyStr(context, view, name, JS_NewFloat64(context, value));
        JS_SetPropertyStr(context, view, "moving", JS_NewBool(context, camera.moving));
        JSValue depths = JS_NewObject(context);
        for (const auto& [target, depth] : services.stage->Depths())
            JS_SetPropertyStr(context, depths, target.c_str(), JS_NewFloat64(context, depth));
        JS_SetPropertyStr(context, view, "depths", depths);
        return view;
    }
    if (operation == "stage.screenEffect") {
        double amount = 0.0;
        if (!StringArgument(count, values, 0, first) ||
            !NumberArgument(count, values, 1, amount))
            return JS_ThrowTypeError(
                context, "SetScreenEffect requires an id and amount");
        if (!services.stage->SetScreenEffect(first,
                                             static_cast<float>(amount)))
            return JS_ThrowRangeError(
                context, "screen effect is unknown or unavailable");
        return JS_UNDEFINED;
    }
    if (operation == "stage.clearScreenEffect") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(
                context, "ClearScreenEffect requires an id");
        services.stage->ClearScreenEffect(first);
        return JS_UNDEFINED;
    }
    if (operation == "stage.nodeEffect") {
        std::string effect;
        double progress = 0.0;
        if (!StringArgument(count, values, 0, first) ||
            !StringArgument(count, values, 1, effect) ||
            !NumberArgument(count, values, 2, progress))
            return JS_ThrowTypeError(
                context,
                "SetStageNodeEffect requires a node, effect, and progress");
        graphics::CustomEffectNamedParameters parameters;
        if (count >= 4 && !JS_IsUndefined(values[3])) {
            const auto converted = FromJavaScript(values[3]);
            const auto* named = converted ? converted->AsObject() : nullptr;
            if (!named || named->size() > 8)
                return JS_ThrowTypeError(
                    context,
                    "node effect parameters must be a bounded named object");
            for (const auto& [name, value] : *named) {
                std::vector<float> components;
                const auto numeric = [](const Variant& item,
                                        float& output) {
                    if (const auto* number = item.TryGet<double>())
                        output = static_cast<float>(*number);
                    else if (const auto* integer =
                                 item.TryGet<std::int64_t>())
                        output = static_cast<float>(*integer);
                    else
                        return false;
                    return std::isfinite(output);
                };
                if (const auto* array = value.AsArray()) {
                    if (array->empty() || array->size() > 4)
                        return JS_ThrowTypeError(
                            context,
                            "node effect vectors must contain 1 to 4 numbers");
                    components.resize(array->size());
                    for (std::size_t index = 0; index < array->size();
                         ++index)
                        if (!numeric(array->at(index), components[index]))
                            return JS_ThrowTypeError(
                                context,
                                "node effect parameters must be finite numbers");
                } else {
                    components.resize(1);
                    if (!numeric(value, components.front()))
                        return JS_ThrowTypeError(
                            context,
                            "node effect parameters must be numeric");
                }
                parameters.emplace(name, std::move(components));
            }
        }
        if (!services.stage->SetNodeEffect(
                first, effect, static_cast<float>(progress), parameters))
            return JS_ThrowRangeError(
                context,
                "node effect, target, or parameters are unavailable");
        return JS_NewBool(context, true);
    }
    if (operation == "stage.clearNodeEffect") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(
                context, "ClearStageNodeEffect requires a node");
        services.stage->ClearNodeEffect(first);
        return JS_UNDEFINED;
    }
    if (operation == "stage.customEffect") {
        double progress = 0.0;
        if (!StringArgument(count, values, 0, first) ||
            !NumberArgument(count, values, 1, progress))
            return JS_ThrowTypeError(
                context, "SetCustomEffect requires an id and progress");
        std::array<std::array<float, 4>, 8> parameters{};
        const std::array<std::array<float, 4>, 8>* parameterPointer = nullptr;
        graphics::CustomEffectNamedParameters namedParameters;
        bool hasNamedParameters = false;
        if (count >= 3 && !JS_IsUndefined(values[2])) {
            const auto converted = FromJavaScript(values[2]);
            const auto* slots = converted ? converted->AsArray() : nullptr;
            const auto* named = converted ? converted->AsObject() : nullptr;
            const auto numeric = [](const Variant& value,
                                    float& output) {
                if (const auto* number = value.TryGet<double>()) {
                    output = static_cast<float>(*number);
                    return std::isfinite(output);
                }
                if (const auto* integer =
                        value.TryGet<std::int64_t>()) {
                    output = static_cast<float>(*integer);
                    return std::isfinite(output);
                }
                return false;
            };
            if (slots) {
                if (slots->size() > parameters.size())
                    return JS_ThrowTypeError(
                        context, "custom effect parameters must contain at most 8 vec4 slots");
                for (std::size_t slot = 0; slot < slots->size(); ++slot) {
                    const auto* components = slots->at(slot).AsArray();
                    if (!components || components->size() > 4)
                        return JS_ThrowTypeError(
                            context, "custom effect parameter slots must be vec4 arrays");
                    for (std::size_t component = 0;
                         component < components->size(); ++component) {
                        if (!numeric(components->at(component),
                                     parameters[slot][component]))
                            return JS_ThrowTypeError(
                                context, "custom effect parameters must be finite numbers");
                    }
                }
                parameterPointer = &parameters;
            } else if (named) {
                if (named->size() > parameters.size())
                    return JS_ThrowTypeError(
                        context, "custom effect parameters must contain at most 8 named values");
                for (const auto& [name, value] : *named) {
                    std::vector<float> components;
                    if (const auto* vectorValues = value.AsArray()) {
                        if (vectorValues->empty() ||
                            vectorValues->size() > 4)
                            return JS_ThrowTypeError(
                                context, "named custom effect vectors must contain 1 to 4 numbers");
                        components.resize(vectorValues->size());
                        for (std::size_t component = 0;
                             component < vectorValues->size(); ++component)
                            if (!numeric(vectorValues->at(component),
                                         components[component]))
                                return JS_ThrowTypeError(
                                    context, "custom effect parameters must be finite numbers");
                    } else {
                        components.resize(1);
                        if (!numeric(value, components.front()))
                            return JS_ThrowTypeError(
                                context, "named custom effect parameters must be numbers or numeric arrays");
                    }
                    namedParameters.emplace(name, std::move(components));
                }
                hasNamedParameters = true;
            } else {
                return JS_ThrowTypeError(
                    context, "custom effect parameters must be named values or at most 8 vec4 slots");
            }
        }
        const bool applied = hasNamedParameters
            ? services.stage->SetCustomEffect(
                  first, static_cast<float>(progress), namedParameters)
            : services.stage->SetCustomEffect(
                  first, static_cast<float>(progress), parameterPointer);
        if (!applied)
            return JS_ThrowRangeError(
                context, "custom stage effect or its named parameters are invalid or unavailable");
        return JS_UNDEFINED;
    }
    if (operation == "stage.clearCustomEffect") {
        services.stage->ClearCustomEffect();
        return JS_UNDEFINED;
    }
    if (operation == "stage.animate") {
        if (!StringArgument(count, values, 0, first) || count < 2 ||
            !JS_IsObject(values[1]))
            return JS_ThrowTypeError(context, "Animate requires a target and property object");
        vn::Stage::TweenSpec spec;
        if (const auto value = NumberProperty(values[1], "x")) { spec.hasX = true; spec.x = static_cast<float>(*value); }
        if (const auto value = NumberProperty(values[1], "y")) { spec.hasY = true; spec.y = static_cast<float>(*value); }
        if (const auto value = NumberProperty(values[1], "scale")) { spec.hasScale = true; spec.scale = static_cast<float>(*value); }
        if (const auto value = NumberProperty(values[1], "alpha")) { spec.hasAlpha = true; spec.alpha = static_cast<float>(*value); }
        if (const auto value = NumberProperty(values[1], "rotation")) { spec.hasRotation = true; spec.rotation = static_cast<float>(*value); }
        if (const auto value = NumberProperty(values[1], "loop")) {
            if (!std::isfinite(*value) || std::trunc(*value) != *value ||
                (*value < 1.0 && *value != -1.0) || *value > 1'000'000.0)
                return JS_ThrowRangeError(context, "Animate loop must be -1 or a positive integer");
            spec.loop = static_cast<int>(*value);
        }
        if (const auto yoyo = JS_GetPropertyStr(context, values[1], "yoyo"); !JS_IsUndefined(yoyo)) {
            const int flag = JS_ToBool(context, yoyo);
            JS_FreeValue(context, yoyo);
            spec.yoyo = flag > 0;
        } else {
            JS_FreeValue(context, yoyo);
        }
        if (const auto value = NumberProperty(values[1], "duration")) spec.durationMs = static_cast<int>(*value);
        if (const auto value = StringProperty(values[1], "ease")) spec.ease = *value;
        return JS_NewBool(context, services.stage->Animate(first, spec));
    }
    return JS_ThrowRangeError(context, "unknown stage operation");
}

// ctx.animation: timeline clips.
JSValue ScriptHost::Impl::AnimationOperation(
    const std::string_view operation, const int count, JSValueConst* values) {
    std::string first;
    std::int64_t integer = 0;
    if (!services.timeline)
        return JS_ThrowInternalError(context, "TimelinePlayer is unavailable");
    if (operation == "animation.load") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "LoadAnimation requires a path");
        if (!services.loadAnimationAsset)
            return JS_ThrowInternalError(
                context, "canonical animation loader is unavailable");
        auto loaded = services.loadAnimationAsset(first);
        if (!loaded) return JS_ThrowTypeError(
            context, "%s", loaded.Diagnostics().empty()
                ? "animation asset could not be loaded"
                : diag::Describe(loaded.Diagnostics().front()).c_str());
        return JS_NewString(context, loaded.Value().c_str());
    }
    if (operation == "animation.play") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "PlayAnimation requires a ResourceId");
        const auto id = Uuid::Parse(first);
        if (!id) return JS_ThrowTypeError(context, "animation ResourceId is invalid");
        bool await = false;
        double speed = 1.0;
        if (count >= 2 && !JS_IsUndefined(values[1]) && !BoolArgument(count, values, 1, await))
            return JS_ThrowTypeError(context, "animation await must be boolean");
        if (count >= 3 && !JS_IsUndefined(values[2]) && !NumberArgument(count, values, 2, speed))
            return JS_ThrowTypeError(context, "animation speed must be numeric");
        auto played = services.timeline->PlayChecked(
            *id, await, static_cast<float>(speed));
        if (!played)
            return JS_ThrowInternalError(
                context, "%s", played.Diagnostics().empty()
                    ? "animation playback could not start"
                    : diag::Describe(played.Diagnostics().front()).c_str());
        return JS_NewInt64(
            context, static_cast<std::int64_t>(played.Value()));
    }
    if (operation == "animation.cancel") {
        if (!IntegerArgument(count, values, 0, integer))
            return JS_ThrowTypeError(context, "CancelAnimation requires a handle");
        return JS_NewBool(context, static_cast<bool>(services.timeline->Cancel(
            static_cast<animation::PlaybackHandle>(integer))));
    }
    if (operation == "animation.pause" ||
        operation == "animation.resume" ||
        operation == "animation.finish") {
        if (!IntegerArgument(count, values, 0, integer))
            return JS_ThrowTypeError(
                context, "animation control requires a handle");
        const auto handle =
            static_cast<animation::PlaybackHandle>(integer);
        bool apply = true;
        if (operation == "animation.finish" && count >= 2 &&
            !JS_IsUndefined(values[1]) &&
            !BoolArgument(count, values, 1, apply))
            return JS_ThrowTypeError(
                context, "FinishAnimation apply must be boolean");
        const Status status = operation == "animation.pause"
                                  ? services.timeline->Pause(handle)
                              : operation == "animation.resume"
                                  ? services.timeline->Resume(handle)
                                  : services.timeline->Finish(handle,
                                                              apply);
        return JS_NewBool(context, static_cast<bool>(status));
    }
    if (operation == "animation.seek") {
        double position = 0.0;
        if (!IntegerArgument(count, values, 0, integer) ||
            !NumberArgument(count, values, 1, position))
            return JS_ThrowTypeError(
                context, "SeekAnimation requires a handle and position");
        bool apply = true;
        if (count >= 3 && !JS_IsUndefined(values[2]) &&
            !BoolArgument(count, values, 2, apply))
            return JS_ThrowTypeError(
                context, "SeekAnimation apply must be boolean");
        return JS_NewBool(
            context, static_cast<bool>(services.timeline->Seek(
                         static_cast<animation::PlaybackHandle>(integer),
                         static_cast<float>(position), apply)));
    }
    if (operation == "animation.status") {
        if (!IntegerArgument(count, values, 0, integer))
            return JS_ThrowTypeError(
                context, "GetAnimationStatus requires a handle");
        const auto status = services.timeline->GetStatus(
            static_cast<animation::PlaybackHandle>(integer));
        const char* name = "unknown";
        if (status == animation::PlaybackStatus::Playing)
            name = "playing";
        else if (status == animation::PlaybackStatus::Paused)
            name = "paused";
        else if (status == animation::PlaybackStatus::Completed)
            name = "completed";
        else if (status == animation::PlaybackStatus::Cancelled)
            name = "cancelled";
        else if (status == animation::PlaybackStatus::Failed)
            name = "failed";
        return JS_NewString(context, name);
    }
    if (operation == "animation.error") {
        if (!IntegerArgument(count, values, 0, integer))
            return JS_ThrowTypeError(
                context, "GetAnimationError requires a handle");
        const auto* errors = services.timeline->GetError(
            static_cast<animation::PlaybackHandle>(integer));
        return JS_NewString(
            context, !errors || errors->empty()
                         ? ""
                         : diag::Describe(errors->front()).c_str());
    }
    return JS_ThrowRangeError(context, "unknown animation operation");
}

// ctx.effects: registered screen effects.
JSValue ScriptHost::Impl::EffectOperation(
    const std::string_view operation, const int count, JSValueConst* values) {
    std::string first;
    std::int64_t integer = 0;
    if (!services.renderer)
        return JS_ThrowInternalError(context, "Renderer2D is unavailable");
    if (operation == "effect.register") {
        if (!StringArgument(count, values, 0, first) || count < 2 ||
            !JS_IsObject(values[1]))
            return JS_ThrowTypeError(
                context, "RegisterScreenEffect requires an id and render plan");
        graphics::ScreenEffectDefinition definition;
        definition.id = first;
        definition.operation =
            StringProperty(values[1], "operator")
                .value_or(StringProperty(values[1], "operation")
                              .value_or(std::string{}));
        if (const auto columns = NumberProperty(values[1], "columns"))
            definition.columns = static_cast<int>(*columns);
        if (const auto rows = NumberProperty(values[1], "rows"))
            definition.rows = static_cast<int>(*rows);
        if (const auto stagger = NumberProperty(values[1], "stagger"))
            definition.stagger = static_cast<float>(*stagger);
        if (const auto order = StringProperty(values[1], "order"))
            definition.order = *order;
        const Status status =
            services.renderer->RegisterScreenEffect(std::move(definition));
        if (!status)
            return JS_ThrowTypeError(
                context, "%s",
                diag::Describe(status.Diagnostics().front()).c_str());
        return JS_TRUE;
    }
    if (operation == "effect.play") {
        double duration = 0.5;
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(
                context, "PlayScreenEffect requires an id");
        if (count >= 2 && !JS_IsUndefined(values[1]) &&
            !NumberArgument(count, values, 1, duration))
            return JS_ThrowTypeError(
                context, "screen effect duration must be seconds");
        graphics::CustomEffectNamedParameters parameters;
        const graphics::CustomEffectNamedParameters* parameterPointer =
            nullptr;
        if (count >= 3 && !JS_IsUndefined(values[2])) {
            const auto converted = FromJavaScript(values[2]);
            const auto* named = converted ? converted->AsObject() : nullptr;
            if (!named || named->size() > 8)
                return JS_ThrowTypeError(
                    context,
                    "custom transition parameters must be a bounded named object");
            for (const auto& [name, value] : *named) {
                const auto numeric = [](const Variant& item,
                                        float& output) {
                    if (const auto* number = item.TryGet<double>())
                        output = static_cast<float>(*number);
                    else if (const auto* integer =
                                 item.TryGet<std::int64_t>())
                        output = static_cast<float>(*integer);
                    else
                        return false;
                    return std::isfinite(output);
                };
                std::vector<float> components;
                if (const auto* array = value.AsArray()) {
                    if (array->empty() || array->size() > 4)
                        return JS_ThrowTypeError(
                            context,
                            "custom transition vectors must contain 1 to 4 numbers");
                    components.resize(array->size());
                    for (std::size_t index = 0; index < array->size();
                         ++index)
                        if (!numeric(array->at(index), components[index]))
                            return JS_ThrowTypeError(
                                context,
                                "custom transition parameters must be finite numbers");
                } else {
                    components.resize(1);
                    if (!numeric(value, components.front()))
                        return JS_ThrowTypeError(
                            context,
                            "custom transition parameters must be numeric");
                }
                parameters.emplace(name, std::move(components));
            }
            parameterPointer = &parameters;
        }
        return JS_NewInt64(context, static_cast<std::int64_t>(
            services.renderer->PlayScreenEffect(
                first, static_cast<float>(duration), parameterPointer)));
    }
    if (!IntegerArgument(count, values, 0, integer) || integer < 0)
        return JS_ThrowTypeError(context,
                                 "screen effect handle is invalid");
    const auto handle =
        static_cast<graphics::ScreenEffectHandle>(integer);
    if (operation == "effect.stop")
        return JS_NewBool(
            context, services.renderer->StopScreenEffect(handle));
    if (operation == "effect.cancel")
        return JS_NewBool(
            context, services.renderer->CancelScreenEffect(handle));
    if (operation == "effect.playing")
        return JS_NewBool(
            context, services.renderer->ScreenEffectPlaying(handle));
    if (operation == "effect.status") {
        const auto status = services.renderer->ScreenEffectState(handle);
        const char* name = "unknown";
        if (status == graphics::ScreenEffectStatus::Playing) name = "playing";
        else if (status == graphics::ScreenEffectStatus::Completed) name = "completed";
        else if (status == graphics::ScreenEffectStatus::Stopped) name = "stopped";
        else if (status == graphics::ScreenEffectStatus::Cancelled) name = "cancelled";
        return JS_NewString(context, name);
    }
    return JS_ThrowRangeError(context, "unknown screen effect operation");
}

}  // namespace px::script
