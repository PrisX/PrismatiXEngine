#include "Engine/VN/Runtime/ParticleSystem.h"

#include "Engine/Graphics/Renderer2D.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>
#include <unordered_set>

namespace px::vn {
namespace {

constexpr double kTicksPerSecond = 60.0;
constexpr std::uint64_t kMaxEmitterTicks =
    60ull * 60ull * 60ull * 24ull * 366ull * 100ull;

std::uint32_t Hash(std::uint32_t value) {
    value ^= value >> 16u;
    value *= 0x7feb352du;
    value ^= value >> 15u;
    value *= 0x846ca68bu;
    return value ^ (value >> 16u);
}

float Unit(const std::uint32_t seed, const std::uint64_t id,
           const std::uint32_t channel) {
    const auto folded = static_cast<std::uint32_t>(id) ^
                        static_cast<std::uint32_t>(id >> 32u);
    return static_cast<float>(Hash(seed ^ Hash(folded + channel * 0x9e3779b9u))) /
           static_cast<float>((std::numeric_limits<std::uint32_t>::max)());
}

Color PresetColor(const ParticlePreset preset, const float opacity) {
    const auto alpha = static_cast<std::uint8_t>(
        std::clamp(opacity, 0.0f, 1.0f) * 255.0f);
    switch (preset) {
        case ParticlePreset::Rain: return {174, 208, 255, alpha};
        case ParticlePreset::Snow: return {245, 250, 255, alpha};
        case ParticlePreset::Sakura: return {255, 174, 201, alpha};
        case ParticlePreset::Dust: return {255, 239, 184, alpha};
        case ParticlePreset::Embers: return {255, 170, 80, alpha};
    }
    return {255, 255, 255, alpha};
}

bool SafeTexturePath(const std::string_view path) {
    if (path.empty()) return true;
    if (path.size() > 4096 || path.front() == '/' ||
        path.find('\\') != std::string_view::npos ||
        path.find(':') != std::string_view::npos)
        return false;
    std::size_t start = 0;
    while (start < path.size()) {
        const auto end = path.find('/', start);
        const auto part = path.substr(
            start, end == std::string_view::npos ? path.size() - start
                                                  : end - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    return true;
}

bool ValidRange(const ParticleRange& range, const float minimum,
                const float maximum) {
    return std::isfinite(range.minimum) && std::isfinite(range.maximum) &&
           range.minimum >= minimum && range.maximum <= maximum &&
           range.minimum <= range.maximum;
}

bool ValidCurve(const std::vector<ParticleCurvePoint>& curve,
                const float minimum, const float maximum) {
    if (curve.size() > 8) return false;
    float previous = -1.0f;
    for (const auto& point : curve) {
        if (!std::isfinite(point.time) || !std::isfinite(point.value) ||
            point.time < 0.0f || point.time > 1.0f ||
            point.time <= previous || point.value < minimum ||
            point.value > maximum)
            return false;
        previous = point.time;
    }
    return true;
}

bool ValidColorCurve(const std::vector<ParticleColorPoint>& curve) {
    if (curve.size() > 8) return false;
    float previous = -1.0f;
    for (const auto& point : curve) {
        if (!std::isfinite(point.time) || point.time < 0.0f ||
            point.time > 1.0f || point.time <= previous)
            return false;
        previous = point.time;
    }
    return true;
}

float SampleRange(const ParticleRange& range, const std::uint32_t seed,
                  const std::uint64_t id, const std::uint32_t channel) {
    return range.minimum +
           (range.maximum - range.minimum) * Unit(seed, id, channel);
}

float SampleCurve(const std::vector<ParticleCurvePoint>& curve,
                  const float time, const float fallback) {
    if (curve.empty()) return fallback;
    if (time <= curve.front().time) return curve.front().value;
    for (std::size_t index = 1; index < curve.size(); ++index) {
        if (time > curve[index].time) continue;
        const float span = curve[index].time - curve[index - 1].time;
        const float local = span > 0.0f
                                ? (time - curve[index - 1].time) / span
                                : 0.0f;
        return curve[index - 1].value +
               (curve[index].value - curve[index - 1].value) * local;
    }
    return curve.back().value;
}

Color SampleColor(const std::vector<ParticleColorPoint>& curve,
                  const float time, const Color fallback) {
    if (curve.empty()) return fallback;
    if (time <= curve.front().time) return curve.front().value;
    for (std::size_t index = 1; index < curve.size(); ++index) {
        if (time > curve[index].time) continue;
        const float span = curve[index].time - curve[index - 1].time;
        const float local = span > 0.0f
                                ? (time - curve[index - 1].time) / span
                                : 0.0f;
        const auto channel = [local](const std::uint8_t from,
                                     const std::uint8_t to) {
            return static_cast<std::uint8_t>(std::clamp(
                std::lround(static_cast<float>(from) +
                            (static_cast<float>(to) - from) * local),
                0l, 255l));
        };
        return {channel(curve[index - 1].value.r, curve[index].value.r),
                channel(curve[index - 1].value.g, curve[index].value.g),
                channel(curve[index - 1].value.b, curve[index].value.b),
                channel(curve[index - 1].value.a, curve[index].value.a)};
    }
    return curve.back().value;
}

// A built-in preset's particle `age` seconds after it was born, or nothing
// once it has gone. Every particle has a depth (0 far .. 1 near) that sets its
// size, speed and opacity together, so a field reads as deep; sizes and speeds
// follow the stage height (1080 is the reference). Cells of the built-in
// sprite sheet: 0 soft dot, 1 rain streak, 2 petal, 3 glow.
std::optional<ParticleSample> PresetSample(const ParticleEmitterSpec& spec, const std::uint64_t id,
                                           const float age, const int width, const int height,
                                           const float emitterFade) {
    if (age < 0.0f) return std::nullopt;
    const float W = static_cast<float>(width);
    const float H = static_cast<float>(height);
    const float hs = H / 1080.0f;
    const std::uint32_t seed = spec.seed;
    const float u = Unit(seed, id, 0);
    const float phase = Unit(seed, id, 1) * 6.2831853f;
    const float r2 = Unit(seed, id, 2);
    const float depth = Unit(seed, id, 5);
    const float r6 = Unit(seed, id, 6);
    const float r7 = Unit(seed, id, 7);
    const auto smooth = [](const float edge0, const float edge1, const float value) {
        const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    float x = 0.0f, y = 0.0f, w = 1.0f, h = 1.0f, rotation = 0.0f, alpha = 1.0f;
    float red = 255.0f, green = 255.0f, blue = 255.0f;
    int frame = 0;
    bool additive = false;
    switch (spec.preset) {
        case ParticlePreset::Rain: {
            const float fall = (1250.0f + 650.0f * depth) * spec.speed * hs;
            const float lean = 0.04f + spec.wind * 0.12f;
            if (age > 1.3f * H / fall) return std::nullopt;
            y = -0.12f * H + fall * age;
            x = (u * 1.12f - 0.06f - lean * 0.6f) * W + lean * fall * age;
            h = (42.0f + 58.0f * depth) * hs * spec.size;
            w = std::max(1.5f, (2.2f + 2.6f * depth) * hs * spec.size);
            rotation = -std::atan(lean) * 57.29578f;
            red = 214.0f; green = 226.0f; blue = 242.0f;
            alpha = 0.3f + 0.4f * depth;
            frame = 1;
            break;
        }
        case ParticlePreset::Snow: {
            const float fall = (38.0f + 82.0f * depth) * spec.speed * hs;
            if (age > 1.15f * H / fall) return std::nullopt;
            y = -0.05f * H + fall * age;
            x = (u * 1.3f - 0.15f - spec.wind * 0.1f) * W +
                std::sin(age * (0.5f + 0.7f * r6) + phase) * (8.0f + 24.0f * depth) * hs +
                spec.wind * (12.0f + 30.0f * depth) * hs * age;
            w = h = (4.0f + 15.0f * std::pow(depth, 1.4f)) * hs * spec.size;
            red = 248.0f; green = 251.0f; blue = 255.0f;
            alpha = 0.62f + 0.38f * depth;
            frame = 0;
            break;
        }
        case ParticlePreset::Sakura: {
            const float fall = (42.0f + 58.0f * depth) * spec.speed * hs;
            if (age > 1.2f * H / fall) return std::nullopt;
            y = -0.06f * H + fall * age;
            const float drift = (20.0f + spec.wind * 24.0f) * hs * (0.6f + 0.8f * depth);
            x = (u * 1.4f - 0.25f) * W + drift * age + std::sin(age * 1.1f + phase) * (18.0f + 30.0f * depth) * hs;
            const float base = (22.0f + 18.0f * depth) * hs * spec.size;
            // A petal turns over as it falls: it narrows and darkens edge-on.
            const float flutter = std::abs(std::cos(age * (1.8f + 1.6f * r6) + phase));
            w = base * (0.3f + 0.7f * flutter);
            h = base * 0.78f;
            rotation = phase * 57.29578f + age * (35.0f + 55.0f * r7) * (r2 > 0.5f ? 1.0f : -1.0f);
            const float shade = 0.86f + 0.14f * flutter;
            red = 255.0f * shade;
            green = (186.0f + 42.0f * r7) * shade;
            blue = (204.0f + 30.0f * r7) * shade;
            alpha = 0.78f + 0.22f * depth;
            frame = 2;
            break;
        }
        case ParticlePreset::Dust: {
            const float lifetime = 9.0f + 5.0f * r7;
            if (age > lifetime) return std::nullopt;
            x = u * W + std::sin(age * 0.33f + phase) * 30.0f * hs + spec.wind * age * 6.0f * hs;
            y = Unit(seed, id, 4) * H * 0.95f + std::sin(age * 0.27f + phase * 1.3f) * 22.0f * hs - age * 5.0f * hs;
            w = h = (5.0f + 9.0f * depth) * hs * spec.size;
            const float twinkle = 0.7f + 0.3f * std::sin(age * 1.6f + phase * 2.0f);
            alpha = (0.25f + 0.45f * depth) * twinkle * std::min(1.0f, age / 1.5f) *
                    std::min(1.0f, (lifetime - age) / 1.5f);
            red = 255.0f; green = 238.0f; blue = 205.0f;
            frame = 3;
            additive = true;
            break;
        }
        case ParticlePreset::Embers: {
            const float lifetime = 3.5f + 4.0f * r7;
            if (age > lifetime) return std::nullopt;
            const float rise = (70.0f + 90.0f * depth) * spec.speed * hs;
            y = H * 1.03f - rise * age;
            x = (u * 1.2f - 0.1f) * W + std::sin(age * 1.3f + phase) * (12.0f + 20.0f * depth) * hs +
                spec.wind * age * 16.0f * hs;
            w = h = (5.0f + 8.0f * depth) * hs * spec.size;
            const float t = age / lifetime;
            red = 255.0f;
            green = 205.0f - 115.0f * t;
            blue = 120.0f - 85.0f * t;
            const float flicker = 0.7f + 0.3f * std::sin(age * 9.0f + phase * 3.0f);
            alpha = (0.55f + 0.45f * depth) * flicker * std::min(1.0f, age / 0.3f) * (1.0f - smooth(0.55f, 1.0f, t));
            frame = 3;
            additive = true;
            break;
        }
    }
    ParticleSample sample;
    sample.id = id;
    sample.position = {x - w * 0.5f, y - h * 0.5f};
    sample.extent = {w, h};
    sample.rotation = rotation;
    const float a = std::clamp(alpha * spec.opacity * emitterFade, 0.0f, 1.0f);
    sample.color = {static_cast<std::uint8_t>(std::clamp(red, 0.0f, 255.0f)),
                    static_cast<std::uint8_t>(std::clamp(green, 0.0f, 255.0f)),
                    static_cast<std::uint8_t>(std::clamp(blue, 0.0f, 255.0f)),
                    static_cast<std::uint8_t>(std::lround(a * 255.0f))};
    sample.source = {static_cast<float>(frame) * 0.25f, 0.0f, 0.25f, 1.0f};
    sample.builtinFrame = frame;
    sample.additive = additive;
    return sample;
}

}  // namespace

std::string_view ParticlePresetName(const ParticlePreset preset) {
    switch (preset) {
        case ParticlePreset::Rain: return "rain";
        case ParticlePreset::Snow: return "snow";
        case ParticlePreset::Sakura: return "sakura";
        case ParticlePreset::Dust: return "dust";
        case ParticlePreset::Embers: return "embers";
    }
    return "rain";
}

std::optional<ParticlePreset> ParticlePresetFromName(
    const std::string_view name) {
    if (name == "rain") return ParticlePreset::Rain;
    if (name == "snow") return ParticlePreset::Snow;
    if (name == "sakura" || name == "petals") return ParticlePreset::Sakura;
    if (name == "embers") return ParticlePreset::Embers;
    if (name == "dust" || name == "light" || name == "motes")
        return ParticlePreset::Dust;
    return std::nullopt;
}

std::string_view ParticleSpawnShapeName(const ParticleSpawnShape shape) {
    switch (shape) {
        case ParticleSpawnShape::Point: return "point";
        case ParticleSpawnShape::Box: return "box";
        case ParticleSpawnShape::Line: return "line";
        case ParticleSpawnShape::Ellipse: return "ellipse";
    }
    return "box";
}

std::optional<ParticleSpawnShape> ParticleSpawnShapeFromName(
    const std::string_view name) {
    if (name == "point") return ParticleSpawnShape::Point;
    if (name == "box") return ParticleSpawnShape::Box;
    if (name == "line") return ParticleSpawnShape::Line;
    if (name == "ellipse") return ParticleSpawnShape::Ellipse;
    return std::nullopt;
}

bool ParticleSystem::Valid(const ParticleEmitterSpec& spec) {
    return spec.seed != 0 && std::isfinite(spec.rate) && spec.rate > 0.0f &&
           spec.rate <= 10'000.0f && spec.maxParticles > 0 &&
           spec.maxParticles <= 32'768 && std::isfinite(spec.opacity) &&
           spec.opacity >= 0.0f && spec.opacity <= 1.0f &&
           std::isfinite(spec.wind) && std::abs(spec.wind) <= 20.0f &&
           std::isfinite(spec.speed) && spec.speed > 0.0f &&
           spec.speed <= 20.0f && std::isfinite(spec.size) &&
           spec.size > 0.0f && spec.size <= 20.0f &&
           SafeTexturePath(spec.texture) && spec.atlasColumns > 0 &&
           spec.atlasColumns <= 64 && spec.atlasRows > 0 &&
           spec.atlasRows <= 64 && spec.atlasFirstFrame <
               spec.atlasColumns * spec.atlasRows &&
           spec.atlasFrameCount > 0 && spec.atlasFrameCount <=
               spec.atlasColumns * spec.atlasRows - spec.atlasFirstFrame &&
           ValidRange(spec.positionX, -16.0f, 16.0f) &&
           ValidRange(spec.positionY, -16.0f, 16.0f) &&
           ValidRange(spec.velocityX, -100'000.0f, 100'000.0f) &&
           ValidRange(spec.velocityY, -100'000.0f, 100'000.0f) &&
           ValidRange(spec.accelerationX, -100'000.0f, 100'000.0f) &&
           ValidRange(spec.accelerationY, -100'000.0f, 100'000.0f) &&
           ValidRange(spec.lifetime, 0.01f, 3'600.0f) &&
           ValidRange(spec.rotation, -1'000'000.0f, 1'000'000.0f) &&
           ValidRange(spec.angularVelocity, -100'000.0f, 100'000.0f) &&
           ValidRange(spec.scale, 0.001f, 1'000.0f) &&
           ValidRange(spec.initialOpacity, 0.0f, 1.0f) &&
           ValidCurve(spec.scaleOverLifetime, 0.0f, 1'000.0f) &&
           ValidCurve(spec.opacityOverLifetime, 0.0f, 1.0f) &&
           ValidColorCurve(spec.colorOverLifetime) &&
           std::isfinite(spec.gravity) && std::abs(spec.gravity) <= 100'000.0f &&
           std::isfinite(spec.variation) && spec.variation >= 0.0f &&
           spec.variation <= 1.0f && spec.burst <= spec.maxParticles &&
           std::isfinite(spec.duration) && spec.duration >= 0.0f &&
           spec.duration <= 86'400.0f && std::isfinite(spec.prewarm) &&
           spec.prewarm >= 0.0f && spec.prewarm <= 120.0f &&
           std::isfinite(spec.fade) && spec.fade >= 0.0f && spec.fade <= 60.0f;
}

bool ParticleSystem::Set(std::string name, const ParticleEmitterSpec& spec) {
    if (name.empty() || name.size() > 128 || !Valid(spec)) return false;
    // A prewarmed field starts that far in, already full.
    const auto start = static_cast<std::uint64_t>(std::llround(spec.prewarm * kTicksPerSecond));
    auto found = m_emitters.find(name);
    if (found == m_emitters.end()) {
        m_emitters.emplace(name, ParticleEmitterState{name, spec, start, 0.0});
    } else {
        // Changing an emitter is an authored reset, not a nondeterministic
        // mutation of the existing particle stream.
        found->second.spec = spec;
        found->second.ticks = start;
        found->second.tickRemainder = 0.0;
        found->second.stopping = false;
        found->second.stopTick = 0;
    }
    return true;
}

void ParticleSystem::Clear(const std::string_view name) {
    m_emitters.erase(std::string(name));
}

void ParticleSystem::Stop(const std::string_view name, const float fadeSeconds) {
    const auto found = m_emitters.find(std::string(name));
    if (found == m_emitters.end()) return;
    if (!std::isfinite(fadeSeconds) || fadeSeconds <= 0.0f) {
        m_emitters.erase(found);
        return;
    }
    if (found->second.stopping) return;
    found->second.spec.fade = std::min(fadeSeconds, 60.0f);
    found->second.stopping = true;
    found->second.stopTick = found->second.ticks;
}

void ParticleSystem::ClearAll() { m_emitters.clear(); }

void ParticleSystem::Update(const float deltaSeconds) {
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f) return;
    const double ticks =
        std::clamp(static_cast<double>(deltaSeconds), 0.0, 0.25) *
        kTicksPerSecond;
    for (auto& [_, emitter] : m_emitters) {
        emitter.tickRemainder += ticks;
        const auto whole =
            static_cast<std::uint64_t>(std::floor(emitter.tickRemainder));
        if (whole > kMaxEmitterTicks - emitter.ticks) {
            emitter.ticks = whole - (kMaxEmitterTicks - emitter.ticks) - 1;
        } else {
            emitter.ticks += whole;
        }
        emitter.tickRemainder -= static_cast<double>(whole);
    }
    // A field that has faded out is gone.
    std::erase_if(m_emitters, [](const auto& entry) {
        const auto& emitter = entry.second;
        return emitter.stopping &&
               static_cast<double>(emitter.ticks - emitter.stopTick) >= emitter.spec.fade * kTicksPerSecond;
    });
}

std::vector<ParticleSample> ParticleSystem::Samples(
    const std::string_view name, const int width, const int height) const {
    const auto found = m_emitters.find(std::string(name));
    if (found == m_emitters.end() || width <= 0 || height <= 0) return {};
    const auto& emitter = found->second;
    const auto& spec = emitter.spec;
    const double now = static_cast<double>(emitter.ticks) +
                       emitter.tickRemainder;
    const double seconds = now / kTicksPerSecond;
    const double interval = 1.0 / spec.rate;
    const std::uint64_t regularPerCycle = spec.duration > 0.0f
        ? static_cast<std::uint64_t>(
              std::floor(static_cast<double>(spec.duration) * spec.rate))
        : 0;
    const std::uint64_t eventsPerCycle =
        static_cast<std::uint64_t>(spec.burst) + regularPerCycle;
    std::uint64_t totalSpawned = 0;
    if (spec.advanced && !spec.loop && spec.duration <= 0.0f) {
        totalSpawned = spec.burst;
    } else if (spec.advanced && spec.duration > 0.0f) {
        const auto completedCycles = spec.loop
            ? static_cast<std::uint64_t>(std::floor(seconds / spec.duration))
            : 0u;
        const double cycleTime = spec.loop
            ? seconds - static_cast<double>(completedCycles) * spec.duration
            : std::min<double>(seconds, spec.duration);
        const std::uint64_t currentRegular = std::min<std::uint64_t>(
            regularPerCycle,
            static_cast<std::uint64_t>(std::floor(cycleTime * spec.rate)));
        totalSpawned = completedCycles * eventsPerCycle + spec.burst +
                       currentRegular;
    } else {
        totalSpawned = (spec.advanced ? spec.burst : 0u) +
                       static_cast<std::uint64_t>(
                           std::floor(seconds * spec.rate));
    }
    const std::uint64_t first =
        totalSpawned > spec.maxParticles ? totalSpawned - spec.maxParticles : 0;
    // The field fades in from where it started, and out once stopped.
    float emitterFade = 1.0f;
    if (spec.fade > 0.0f) {
        const double fadeTicks = spec.fade * kTicksPerSecond;
        const double started = static_cast<double>(std::llround(spec.prewarm * kTicksPerSecond));
        const auto ease = [](const double t) {
            const double x = std::clamp(t, 0.0, 1.0);
            return static_cast<float>(x * x * (3.0 - 2.0 * x));
        };
        emitterFade = ease((now - started) / fadeTicks);
        if (emitter.stopping)
            emitterFade *= 1.0f - ease((now - static_cast<double>(emitter.stopTick)) / fadeTicks);
    }
    std::vector<ParticleSample> samples;
    samples.reserve(static_cast<std::size_t>(totalSpawned - first));
    for (std::uint64_t id = first; id < totalSpawned; ++id) {
        double born = 0.0;
        if (spec.advanced && spec.duration > 0.0f && eventsPerCycle > 0) {
            const std::uint64_t cycle = id / eventsPerCycle;
            const std::uint64_t local = id % eventsPerCycle;
            born = static_cast<double>(cycle) * spec.duration;
            if (local >= spec.burst)
                born += static_cast<double>(local - spec.burst + 1u) * interval;
        } else if (spec.advanced) {
            born = id < spec.burst
                       ? 0.0
                       : static_cast<double>(id - spec.burst + 1u) * interval;
        } else {
            born = static_cast<double>(id + 1u) * interval;
        }
        const float age = static_cast<float>(seconds - born);
        // A built-in preset without a texture of its own: the Player's look.
        if (!spec.advanced && spec.texture.empty()) {
            if (auto sample = PresetSample(spec, id, age, width, height, emitterFade))
                samples.push_back(std::move(*sample));
            continue;
        }
        const float variation = Unit(spec.seed, id, 3);
        float lifetime = spec.advanced
                             ? SampleRange(spec.lifetime, spec.seed, id, 3)
                             : 2.0f;
        if (!spec.advanced) {
            switch (spec.preset) {
                case ParticlePreset::Rain: lifetime = 1.1f + variation * 1.1f; break;
                case ParticlePreset::Snow: lifetime = 5.0f + variation * 3.0f; break;
                case ParticlePreset::Sakura: lifetime = 5.5f + variation * 3.5f; break;
                case ParticlePreset::Dust: lifetime = 7.0f + variation * 4.0f; break;
                case ParticlePreset::Embers: lifetime = 3.5f + variation * 4.0f; break;
            }
        }
        if (age < 0.0f || age > lifetime) continue;
        const float u = Unit(spec.seed, id, 0);
        const float phase = Unit(spec.seed, id, 1) * 6.2831853f;
        float particleScale = (0.6f + Unit(spec.seed, id, 2) * 0.8f) * spec.size;
        float x = u * static_cast<float>(width);
        float y = 0.0f;
        Vec2 extent{particleScale * 3.0f, particleScale * 3.0f};
        float rotation = 0.0f;
        if (spec.advanced) {
            float normalizedX = SampleRange(spec.positionX, spec.seed, id, 4);
            float normalizedY = SampleRange(spec.positionY, spec.seed, id, 5);
            if (spec.spawnShape == ParticleSpawnShape::Line) {
                const float point = Unit(spec.seed, id, 4);
                normalizedX = spec.positionX.minimum +
                    (spec.positionX.maximum - spec.positionX.minimum) * point;
                normalizedY = spec.positionY.minimum +
                    (spec.positionY.maximum - spec.positionY.minimum) * point;
            } else if (spec.spawnShape == ParticleSpawnShape::Ellipse) {
                const float angle = Unit(spec.seed, id, 4) * 6.2831853f;
                const float radius = std::sqrt(Unit(spec.seed, id, 5));
                normalizedX = (spec.positionX.minimum + spec.positionX.maximum) * 0.5f +
                    std::cos(angle) * radius *
                    (spec.positionX.maximum - spec.positionX.minimum) * 0.5f;
                normalizedY = (spec.positionY.minimum + spec.positionY.maximum) * 0.5f +
                    std::sin(angle) * radius *
                    (spec.positionY.maximum - spec.positionY.minimum) * 0.5f;
            } else if (spec.spawnShape == ParticleSpawnShape::Point) {
                normalizedX = spec.positionX.minimum;
                normalizedY = spec.positionY.minimum;
            }
            const float randomized = 1.0f +
                (Unit(spec.seed, id, 6) * 2.0f - 1.0f) * spec.variation;
            const float velocityX =
                SampleRange(spec.velocityX, spec.seed, id, 7) * randomized;
            const float velocityY =
                SampleRange(spec.velocityY, spec.seed, id, 8) * randomized;
            const float accelerationX =
                SampleRange(spec.accelerationX, spec.seed, id, 9) + spec.wind;
            const float accelerationY =
                SampleRange(spec.accelerationY, spec.seed, id, 10) + spec.gravity;
            x = normalizedX * static_cast<float>(width) + velocityX * age +
                accelerationX * age * age * 0.5f;
            y = normalizedY * static_cast<float>(height) + velocityY * age +
                accelerationY * age * age * 0.5f;
            particleScale = SampleRange(spec.scale, spec.seed, id, 11) *
                SampleCurve(spec.scaleOverLifetime,
                            std::clamp(age / lifetime, 0.0f, 1.0f), 1.0f) *
                spec.size * randomized;
            extent = {std::max(0.01f, 16.0f * particleScale),
                      std::max(0.01f, 16.0f * particleScale)};
            rotation = SampleRange(spec.rotation, spec.seed, id, 12) +
                SampleRange(spec.angularVelocity, spec.seed, id, 13) * age;
        } else {
            switch (spec.preset) {
                case ParticlePreset::Rain:
                    x += age * (spec.wind * 28.0f + 18.0f);
                    y = age * 620.0f * spec.speed - 28.0f;
                    extent = {std::max(1.0f, particleScale), 11.0f * particleScale};
                    break;
                case ParticlePreset::Snow:
                    x += std::sin(age * 1.8f + phase) * 28.0f + age * spec.wind * 12.0f;
                    y = age * 72.0f * spec.speed - 10.0f;
                    break;
                case ParticlePreset::Sakura:
                    x += std::sin(age * 2.3f + phase) * 44.0f +
                         age * (22.0f + spec.wind * 18.0f);
                    y = age * 86.0f * spec.speed - 12.0f;
                    extent = {5.0f * particleScale, 3.0f * particleScale};
                    rotation = age * 90.0f + phase * 57.2958f;
                    break;
                case ParticlePreset::Dust:
                    x += std::sin(age * 0.8f + phase) * 18.0f + age * spec.wind * 4.0f;
                    y = static_cast<float>(height) * Unit(spec.seed, id, 4) +
                        std::sin(age * 0.7f + phase) * 14.0f;
                    extent = {2.2f * particleScale, 2.2f * particleScale};
                    break;
                case ParticlePreset::Embers:
                    x += std::sin(age * 1.3f + phase) * 16.0f + age * spec.wind * 16.0f;
                    y = static_cast<float>(height) - age * 110.0f * spec.speed;
                    extent = {2.0f * particleScale, 2.0f * particleScale};
                    break;
            }
        }
        const float normalized = std::clamp(age / lifetime, 0.0f, 1.0f);
        const float fade =
            std::min(1.0f, age * 5.0f) * std::min(1.0f, (1.0f - normalized) * 5.0f);
        const float opacityCurve = spec.advanced
            ? SampleCurve(spec.opacityOverLifetime, normalized, fade)
            : fade;
        const float initialOpacity = spec.advanced
            ? SampleRange(spec.initialOpacity, spec.seed, id, 14)
            : 1.0f;
        Color color = SampleColor(spec.colorOverLifetime, normalized,
                                  PresetColor(spec.preset, 1.0f));
        color.a = static_cast<std::uint8_t>(std::clamp(
            static_cast<float>(color.a) * spec.opacity * initialOpacity *
                opacityCurve,
            0.0f, 255.0f));
        Rect source{};
        if (!spec.texture.empty()) {
            const std::uint32_t frame = spec.atlasFirstFrame +
                static_cast<std::uint32_t>(id % spec.atlasFrameCount);
            const std::uint32_t column = frame % spec.atlasColumns;
            const std::uint32_t row = frame / spec.atlasColumns;
            source = {static_cast<float>(column) / spec.atlasColumns,
                      static_cast<float>(row) / spec.atlasRows,
                      1.0f / spec.atlasColumns, 1.0f / spec.atlasRows};
        }
        ParticleSample sample;
        sample.id = id;
        sample.position = {x, y};
        sample.extent = extent;
        sample.color = color;
        sample.rotation = rotation;
        sample.source = source;
        sample.texture = spec.texture;
        samples.push_back(std::move(sample));
    }
    return samples;
}

void ParticleSystem::Render(const bool front) const {
    if (!front) m_lastRenderStats = {};
    int width = 0;
    int height = 0;
    m_renderer.GetLogicalSize(width, height);
    std::vector<const ParticleEmitterState*> ordered;
    for (const auto& [_, emitter] : m_emitters) {
        if ((front && emitter.spec.z >= 0) ||
            (!front && emitter.spec.z < 0))
            ordered.push_back(&emitter);
    }
    std::ranges::sort(ordered, [](const auto* left, const auto* right) {
        if (left->spec.z != right->spec.z)
            return left->spec.z < right->spec.z;
        return left->name < right->name;
    });
    for (const auto* emitter : ordered) {
        const auto particles = Samples(emitter->name, width, height);
        std::vector<graphics::SpriteBatchItem> batch;
        batch.reserve(particles.size());
        for (const auto& particle : particles) {
            graphics::SpriteBatchItem item;
            item.source = particle.source;
            item.destination = {particle.position.x, particle.position.y,
                                particle.extent.x, particle.extent.y};
            item.color = particle.color;
            item.rotation = particle.rotation;
            item.sourceNormalized = !particle.texture.empty();
            batch.push_back(item);
        }
        const auto before = m_renderer.GeometryBatchCount();
        if (!particles.empty() && particles.front().builtinFrame >= 0)
            m_renderer.DrawSpriteBatch(m_renderer.BuiltinParticleAtlas(), batch,
                                       particles.front().additive ? graphics::RawBlendMode::Additive
                                                                  : graphics::RawBlendMode::Normal);
        else
            m_renderer.DrawSpriteBatch(emitter->spec.texture, batch);
        if (m_renderer.GeometryBatchCount() != before) {
            ++m_lastRenderStats.batches;
            m_lastRenderStats.particles += batch.size();
        }
    }
}

std::vector<ParticleEmitterState> ParticleSystem::Capture() const {
    std::vector<ParticleEmitterState> state;
    state.reserve(m_emitters.size());
    for (const auto& [_, emitter] : m_emitters) state.push_back(emitter);
    std::ranges::sort(state, {}, &ParticleEmitterState::name);
    return state;
}

Status ParticleSystem::Restore(
    const std::vector<ParticleEmitterState>& state) {
    std::unordered_map<std::string, ParticleEmitterState> candidate;
    for (const auto& emitter : state) {
        if (emitter.name.empty() || emitter.name.size() > 128 ||
            !Valid(emitter.spec) || !std::isfinite(emitter.tickRemainder) ||
            emitter.ticks > kMaxEmitterTicks ||
            emitter.tickRemainder < 0.0 || emitter.tickRemainder >= 1.0 ||
            (emitter.stopping && emitter.stopTick > emitter.ticks) ||
            !candidate.emplace(emitter.name, emitter).second)
            return Status::Fail(diag::Diagnostic{
                .severity = diag::Severity::Error,
                .code = "PXSTAGE7520",
                .category = "Runtime.Stage",
                .message = "Saved particle emitter state is invalid",
                .details = emitter.name});
    }
    m_emitters = std::move(candidate);
    return Status::Ok();
}

}  // namespace px::vn
