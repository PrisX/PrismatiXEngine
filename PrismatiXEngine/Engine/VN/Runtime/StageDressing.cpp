// Stage: dressing. A colour tone over the Stage ([tone]), a mask at its edges
// or through a shape ([mask]), letterbox bars ([letterbox]), a curtain of
// colour ([curtain]) and on-screen captions ([caption]). Each is drawn with
// the 2D renderer alone (multiply and additive rectangles, vertex-coloured
// meshes, text), so it looks the same on every graphics tier and in the web
// Player; only [tone] gray, sepia and memory also desaturate through the
// GPU-effects compositor where the game has it. Every one fades in and out
// eased, finishes at once while skipping, is saved by its target and shown
// settled after loading or rollback.
#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Graphics/AssetCache.h"
#include "Engine/Support/Easing.h"
#include "Engine/Text/Typography.h"
#include "Engine/UI/Widgets.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace px::vn {

using namespace stage_detail;

namespace {

constexpr float kCaptionIn = 0.7f;
constexpr float kCaptionOut = 0.9f;

struct Rgb {
    float r = 1.0f, g = 1.0f, b = 1.0f;
};

float Channel(const std::uint8_t value) { return static_cast<float>(value) / 255.0f; }

}  // namespace

// --- Eased fades ------------------------------------------------------------

float Stage::DressingFade::Value() const {
    if (duration <= 0.0f || elapsed >= duration) return to;
    return from + (to - from) * support::EaseInOutSine(elapsed / duration);
}

void Stage::DressingFade::Start(const float target, const float seconds) {
    from = Value();
    to = target;
    elapsed = 0.0f;
    duration = std::max(0.0f, seconds);
}

void Stage::DressingFade::Advance(const float dt) {
    if (duration > 0.0f) elapsed = std::min(duration, elapsed + dt);
}

void Stage::DressingFade::Finish() {
    from = to;
    elapsed = duration = 0.0f;
}

// --- Tone -------------------------------------------------------------------

Stage::ToneLook Stage::ToneLookOf(const std::string& kind, const Color color, const float amount) const {
    ToneLook look;
    const bool gpu = m_renderer.SupportsStagePostEffects();
    if (kind == "evening") {
        // A low sun: the sky warm and bright from above, blue pulled well
        // down, the street a little deeper and amber so the light reads as
        // late. Strong enough to tell from midday at a glance, never orange.
        look.multiply = {1.0f, 0.70f, 0.48f};
        look.multiplyBottom = {0.86f, 0.62f, 0.46f};
        look.glow = {0.40f, 0.08f, 0.0f};
        look.add = {0.012f, 0.004f, 0.0f};
    } else if (kind == "night") {
        // Moonlight: darker and cool, the blacks a touch blue, the ground
        // deeper than the sky.
        look.multiply = {0.42f, 0.50f, 0.72f};
        look.multiplyBottom = {0.34f, 0.40f, 0.60f};
        look.add = {0.0f, 0.008f, 0.035f};
    } else if (kind == "sepia") {
        if (gpu) look.sepia = 1.0f;
        else {
            // Without the GPU there is no desaturating: an even brown wash
            // that lifts the blacks and flattens colour towards old paper.
            look.multiply = {0.56f, 0.44f, 0.30f};
            look.multiplyBottom = look.multiply;
            look.add = {0.31f, 0.23f, 0.12f};
        }
    } else if (kind == "memory") {
        // A remembered scene: paler, warmer, blacks lifted.
        look.gray = gpu ? 0.55f : 0.0f;
        look.multiply = gpu ? std::array<float, 3>{1.0f, 0.95f, 0.86f} : std::array<float, 3>{0.62f, 0.58f, 0.50f};
        look.multiplyBottom = look.multiply;
        look.add = gpu ? std::array<float, 3>{0.11f, 0.10f, 0.085f} : std::array<float, 3>{0.33f, 0.28f, 0.20f};
    } else if (kind == "gray") {
        look.gray = 1.0f;
    } else if (kind == "tint") {
        // A custom colour: the picture multiplied halfway towards it.
        look.multiply = {1.0f + (Channel(color.r) - 1.0f) * 0.55f, 1.0f + (Channel(color.g) - 1.0f) * 0.55f,
                         1.0f + (Channel(color.b) - 1.0f) * 0.55f};
        look.multiplyBottom = look.multiply;
    }
    const float k = std::clamp(amount, 0.0f, 1.0f);
    for (int c = 0; c < 3; ++c) {
        look.multiply[c] = 1.0f + (look.multiply[c] - 1.0f) * k;
        look.multiplyBottom[c] = 1.0f + (look.multiplyBottom[c] - 1.0f) * k;
        look.add[c] *= k;
        look.glow[c] *= k;
    }
    look.gray *= k;
    look.sepia *= k;
    return look;
}

Stage::ToneLook Stage::CurrentToneLook() const {
    const float t = m_toneFade.duration <= 0.0f || m_toneFade.elapsed >= m_toneFade.duration
        ? 1.0f : support::EaseInOutSine(m_toneFade.elapsed / m_toneFade.duration);
    ToneLook look;
    for (int c = 0; c < 3; ++c) {
        look.multiply[c] = m_toneFrom.multiply[c] + (m_toneTo.multiply[c] - m_toneFrom.multiply[c]) * t;
        look.multiplyBottom[c] =
            m_toneFrom.multiplyBottom[c] + (m_toneTo.multiplyBottom[c] - m_toneFrom.multiplyBottom[c]) * t;
        look.add[c] = m_toneFrom.add[c] + (m_toneTo.add[c] - m_toneFrom.add[c]) * t;
        look.glow[c] = m_toneFrom.glow[c] + (m_toneTo.glow[c] - m_toneFrom.glow[c]) * t;
    }
    look.gray = m_toneFrom.gray + (m_toneTo.gray - m_toneFrom.gray) * t;
    look.sepia = m_toneFrom.sepia + (m_toneTo.sepia - m_toneFrom.sepia) * t;
    return look;
}

void Stage::SetTone(const std::string& kind, const Color color, const float amount, const int durationMs) {
    m_toneFrom = CurrentToneLook();
    m_tone = {kind == "none" ? std::string{} : kind, color, std::clamp(amount, 0.0f, 1.0f)};
    m_toneTo = ToneLookOf(m_tone.kind, m_tone.color, m_tone.amount);
    m_toneFade = {};
    m_toneFade.duration = SecondsOf(durationMs);
    if (m_toneFade.duration <= 0.0f) m_toneFrom = m_toneTo;
}

// --- Mask -------------------------------------------------------------------

void Stage::SetMask(const std::string& kind, const std::string& image, const float amount,
                    const int durationMs) {
    const float seconds = SecondsOf(durationMs);
    if (kind == "none" || kind.empty()) {
        // Fade the one there out; it is forgotten once gone.
        if (m_mask.kind.empty()) return;
        m_maskFade.Start(0.0f, seconds);
        m_mask.leaving = true;
        if (seconds <= 0.0f) {
            m_mask = {};
            m_maskFade = {};
        }
        return;
    }
    if (m_mask.kind == kind && m_mask.image == image && !m_mask.leaving) {
        m_maskFade.Start(std::clamp(amount, 0.0f, 1.0f), seconds);
        m_mask.amount = std::clamp(amount, 0.0f, 1.0f);
        return;
    }
    // Another mask: it comes in from nothing (masks never blend shapes).
    m_mask = {kind, image, std::clamp(amount, 0.0f, 1.0f), false};
    if (!image.empty()) m_assets.PreloadTexture(image, graphics::AssetPreloadPriority::High);
    m_maskFade = {};
    m_maskFade.Start(m_mask.amount, seconds);
}

// The cover a mask draws at a point (0 clear .. 1 covered), x and y in
// stage pixels.
float Stage::MaskCover(const float x, const float y, const float width, const float height) const {
    const auto smooth = [](const float edge0, const float edge1, const float value) {
        const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    const float nx = (x / width) * 2.0f - 1.0f;
    const float ny = (y / height) * 2.0f - 1.0f;
    if (m_mask.kind == "vignette" || m_mask.kind == "memory") {
        // An ellipse fitted to the screen; the corners darken most.
        const float r = std::sqrt(nx * nx * 0.78f + ny * ny);
        return m_mask.kind == "vignette" ? 0.7f * smooth(0.7f, 1.45f, r) : 0.66f * smooth(0.55f, 1.35f, r);
    }
    const float soft = height * 0.022f;
    if (m_mask.kind == "scope") {
        // Binoculars: two overlapping circles.
        const float radius = height * 0.36f;
        const float cy = height * 0.5f;
        const float d1 = std::hypot(x - width * 0.5f + radius * 0.62f, y - cy);
        const float d2 = std::hypot(x - width * 0.5f - radius * 0.62f, y - cy);
        return smooth(-soft, soft, std::min(d1, d2) - radius);
    }
    if (m_mask.kind == "keyhole") {
        // A round head over a tapering slot.
        const float cx = width * 0.5f;
        const float headY = height * 0.40f;
        const float radius = height * 0.15f;
        const float head = std::hypot(x - cx, y - headY) - radius;
        const float top = headY + radius * 0.4f;
        const float bottom = height * 0.80f;
        float slot = 1e9f;
        if (y >= top - soft && y <= bottom + soft) {
            const float t = std::clamp((y - top) / (bottom - top), 0.0f, 1.0f);
            const float half = radius * (0.42f + 0.38f * t);
            slot = std::max(std::abs(x - cx) - half, std::max(top - y, y - bottom));
        }
        return smooth(-soft, soft, std::min(head, slot));
    }
    return 0.0f;
}

void Stage::RenderMask(const float width, const float height) {
    const float amount = std::clamp(m_maskFade.Value(), 0.0f, 1.0f);
    if (m_mask.kind.empty() || amount <= 0.0f) return;
    if (m_mask.kind == "image") {
        // A picture over the stage: its dark parts cover, its white parts
        // show the Stage (a multiply, faded by amount).
        const graphics::TextureHandle texture = ReadyTexture(m_mask.image);
        if (!texture) return;
        const float a = amount;
        const graphics::RawVertex quad[4] = {
            {0.0f, 0.0f, 0.0f, 0.0f, a, a, a, a}, {width, 0.0f, 1.0f, 0.0f, a, a, a, a},
            {width, height, 1.0f, 1.0f, a, a, a, a}, {0.0f, height, 0.0f, 1.0f, a, a, a, a}};
        const int indices[6] = {0, 1, 2, 0, 2, 3};
        m_renderer.DrawRawGeometry(texture, quad, 4, indices, 6, graphics::RawBlendMode::Multiply, {});
        return;
    }
    // A shape: a grid of vertex-coloured cells, fine enough that the soft
    // edge (2.2% of the height) is smooth.
    const bool memory = m_mask.kind == "memory";
    const Rgb tint = memory ? Rgb{1.0f, 0.985f, 0.95f} : Rgb{0.0f, 0.0f, 0.0f};
    constexpr int kColumns = 96;
    constexpr int kRows = 54;
    std::vector<graphics::RawVertex> vertices;
    vertices.reserve((kColumns + 1) * (kRows + 1));
    for (int row = 0; row <= kRows; ++row) {
        for (int column = 0; column <= kColumns; ++column) {
            const float x = width * static_cast<float>(column) / kColumns;
            const float y = height * static_cast<float>(row) / kRows;
            const float cover = MaskCover(x, y, width, height) * amount;
            vertices.push_back({x, y, 0.0f, 0.0f, tint.r, tint.g, tint.b, cover});
        }
    }
    std::vector<int> indices;
    indices.reserve(kColumns * kRows * 6);
    for (int row = 0; row < kRows; ++row) {
        for (int column = 0; column < kColumns; ++column) {
            const int a = row * (kColumns + 1) + column;
            const int b = a + 1;
            const int c = a + kColumns + 1;
            const int d = c + 1;
            // Cells wholly clear draw nothing.
            if (vertices[a].a <= 0.0f && vertices[b].a <= 0.0f && vertices[c].a <= 0.0f && vertices[d].a <= 0.0f)
                continue;
            indices.insert(indices.end(), {a, b, d, a, d, c});
        }
    }
    if (indices.empty()) return;
    m_renderer.DrawRawGeometry({}, vertices.data(), static_cast<int>(vertices.size()), indices.data(),
                               static_cast<int>(indices.size()), graphics::RawBlendMode::Normal, {});
}

// --- Letterbox, curtain -----------------------------------------------------

void Stage::SetLetterbox(const bool on, const float size, const Color color, const int durationMs) {
    const float seconds = SecondsOf(durationMs);
    if (on) m_letterboxColor = color;
    m_letterboxSize = on ? std::clamp(size, 0.0f, 0.4f) : 0.0f;
    m_letterbox.Start(m_letterboxSize, seconds);
}

void Stage::SetCurtain(const bool on, const Color color, const int durationMs) {
    const float seconds = SecondsOf(durationMs);
    if (on) m_curtainColor = color;
    m_curtain.Start(on ? 1.0f : 0.0f, seconds);
}

// --- Captions ---------------------------------------------------------------

void Stage::ShowCaption(std::string text, std::string style, std::string at, const int holdMs,
                        std::string operationId) {
    if (text.empty()) {
        if (m_caption.text.empty()) return;
        m_caption.leaving = true;
        m_caption.fade.Start(0.0f, m_fastForward ? 0.0f : kCaptionOut);
        return;
    }
    // A new caption replaces the one on screen at once (subtitles follow one
    // another); it fades in.
    m_caption = {};
    m_caption.text = std::move(text);
    m_caption.style = style.empty() ? std::string("place") : std::move(style);
    m_caption.at = std::move(at);
    m_caption.operationId = std::move(operationId);
    m_caption.hold = holdMs > 0 ? static_cast<float>(holdMs) / 1000.0f : -1.0f;
    m_caption.fade.Start(1.0f, m_fastForward ? 0.0f : kCaptionIn);
}

void Stage::UpdateDressing(const float dt) {
    if (m_fastForward) {
        m_toneFade.Finish();
        m_toneFrom = m_toneTo;
        m_maskFade.Finish();
        m_letterbox.Finish();
        m_curtain.Finish();
    }
    m_toneFade.Advance(dt);
    if (m_toneFade.duration > 0.0f && m_toneFade.elapsed >= m_toneFade.duration) {
        m_toneFrom = m_toneTo;
        m_toneFade = {};
    }
    m_maskFade.Advance(dt);
    if (m_mask.leaving && m_maskFade.Value() <= 0.0f) {
        m_mask = {};
        m_maskFade = {};
    }
    m_letterbox.Advance(dt);
    m_curtain.Advance(dt);
    if (!m_caption.text.empty()) {
        m_caption.fade.Advance(m_fastForward ? 1e6f : dt);
        if (!m_caption.leaving && m_caption.hold >= 0.0f && m_caption.fade.Value() >= 1.0f) {
            m_caption.hold -= m_fastForward ? 1e6f : dt;
            if (m_caption.hold <= 0.0f) {
                m_caption.leaving = true;
                m_caption.fade.Start(0.0f, m_fastForward ? 0.0f : kCaptionOut);
            }
        }
        if (m_caption.leaving && m_caption.fade.Value() <= 0.0f) m_caption = {};
    }
}

void Stage::SettleDressing() {
    m_toneFade = {};
    m_toneFrom = m_toneTo;
    m_maskFade.Finish();
    if (m_mask.leaving) m_mask = {};
    m_letterbox.Finish();
    m_curtain.Finish();
    if (!m_caption.text.empty()) {
        m_caption.fade.Finish();
        if (m_caption.leaving) m_caption = {};
    }
}

void Stage::RenderDressing() {
    int logicalW = 0, logicalH = 0;
    m_renderer.GetLogicalSize(logicalW, logicalH);
    const float width = static_cast<float>(logicalW);
    const float height = static_cast<float>(logicalH);
    if (width <= 0.0f || height <= 0.0f) return;
    const int quad[6] = {0, 1, 2, 0, 2, 3};
    const auto fill = [&](const Rect& rect, const float r, const float g, const float b, const float a,
                          const graphics::RawBlendMode blend) {
        const graphics::RawVertex vertices[4] = {
            {rect.x, rect.y, 0.0f, 0.0f, r, g, b, a}, {rect.x + rect.w, rect.y, 0.0f, 0.0f, r, g, b, a},
            {rect.x + rect.w, rect.y + rect.h, 0.0f, 0.0f, r, g, b, a},
            {rect.x, rect.y + rect.h, 0.0f, 0.0f, r, g, b, a}};
        m_renderer.DrawRawGeometry({}, vertices, 4, quad, 6, blend, {});
    };
    // Tone: the Stage multiplied by a colour shading from top to bottom, then
    // light added evenly and as a glow from the top.
    const auto vertical = [&](const std::array<float, 3>& top, const std::array<float, 3>& bottom, const float bottomY,
                              const graphics::RawBlendMode blend) {
        const graphics::RawVertex vertices[4] = {
            {0.0f, 0.0f, 0.0f, 0.0f, top[0], top[1], top[2], 1.0f},
            {width, 0.0f, 0.0f, 0.0f, top[0], top[1], top[2], 1.0f},
            {width, bottomY, 0.0f, 0.0f, bottom[0], bottom[1], bottom[2], 1.0f},
            {0.0f, bottomY, 0.0f, 0.0f, bottom[0], bottom[1], bottom[2], 1.0f}};
        m_renderer.DrawRawGeometry({}, vertices, 4, quad, 6, blend, {});
    };
    const ToneLook tone = CurrentToneLook();
    const auto below = [](const std::array<float, 3>& value, const float limit) {
        return value[0] < limit || value[1] < limit || value[2] < limit;
    };
    const auto above = [](const std::array<float, 3>& value, const float limit) {
        return value[0] > limit || value[1] > limit || value[2] > limit;
    };
    if (below(tone.multiply, 0.999f) || below(tone.multiplyBottom, 0.999f))
        vertical(tone.multiply, tone.multiplyBottom, height, graphics::RawBlendMode::Multiply);
    const auto& add = tone.add;
    if (above(add, 0.001f))
        fill({0.0f, 0.0f, width, height}, add[0], add[1], add[2], 1.0f, graphics::RawBlendMode::Additive);
    if (above(tone.glow, 0.001f))
        vertical(tone.glow, {0.0f, 0.0f, 0.0f}, height * 0.62f, graphics::RawBlendMode::Additive);
    RenderMask(width, height);
    // Letterbox: bars from the top and bottom edges.
    if (const float bar = m_letterbox.Value() * height; bar > 0.25f) {
        const float r = Channel(m_letterboxColor.r), g = Channel(m_letterboxColor.g), b = Channel(m_letterboxColor.b);
        fill({0.0f, 0.0f, width, bar}, r, g, b, 1.0f, graphics::RawBlendMode::Normal);
        fill({0.0f, height - bar, width, bar}, r, g, b, 1.0f, graphics::RawBlendMode::Normal);
    }
    // Curtain: the whole Stage under one colour.
    if (const float curtain = m_curtain.Value(); curtain > 0.0f)
        fill({0.0f, 0.0f, width, height}, Channel(m_curtainColor.r), Channel(m_curtainColor.g),
             Channel(m_curtainColor.b), curtain, graphics::RawBlendMode::Normal);
    RenderCaption(width, height);
}

Vec2 Stage::PlaceCaption(const std::string_view at, const bool subtitle, const Vec2 measured, const float width,
                         const float height, const float safeTopIn, const float safeBottomIn,
                         const Rect& keepClear) {
    const float marginX = width * 0.055f;
    const float marginY = height * 0.075f;
    // Never on the HUD: the room between the top and the message window (or
    // the subtitle band) the host reports.
    const float safeTop = std::clamp(safeTopIn, 0.0f, height);
    const float safeBottom = safeBottomIn > 0.0f ? std::clamp(safeBottomIn, safeTop, height) : height;
    float x = marginX;
    float y = safeTop + marginY;
    if (at == "top" || at == "bottom" || at == "center") x = (width - measured.x) * 0.5f;
    if (at == "top-right" || at == "bottom-right") x = width - marginX - measured.x;
    if (at.starts_with("bottom")) {
        // As far down as the screen allows, or above the window with the same
        // breathing room a top caption has under the screen's edge.
        const float room = safeBottom < height ? height * 0.045f : marginY + (subtitle ? 0.0f : height * 0.02f);
        y = safeBottom - room - measured.y;
    }
    if (at == "center") y = safeTop + (safeBottom - safeTop - measured.y) * 0.5f;
    const float least = safeTop + height * 0.02f;
    y = std::clamp(y, least, std::max(least, safeBottom - measured.y - height * 0.02f));
    // Off the HUD's notices: a caption with the room its band or rule takes
    // around it that would meet them goes just below them (a bottom one just
    // above). A notice area taller than a quarter of the screen is not one.
    if (keepClear.w > 0.0f && keepClear.h > 0.0f && keepClear.h <= height * 0.25f) {
        const float pad = height * 0.02f;
        const bool meets = x - pad < keepClear.x + keepClear.w && x + measured.x + pad > keepClear.x &&
                           y - pad < keepClear.y + keepClear.h && y + measured.y + pad > keepClear.y;
        if (meets) {
            const float below = keepClear.y + keepClear.h + pad * 1.5f;
            const float above = keepClear.y - pad * 1.5f - measured.y;
            const bool fitsBelow = below + measured.y <= safeBottom - pad;
            y = at.starts_with("bottom") && above >= safeTop ? above : fitsBelow ? below : std::max(safeTop, above);
        }
    }
    return {x, y};
}

void Stage::RenderCaption(const float width, const float height) {
    if (m_caption.text.empty()) return;
    const float shown = std::clamp(m_caption.fade.Value(), 0.0f, 1.0f);
    if (shown <= 0.0f) return;
    std::string font;
    if (!m_assets.FontFallbackChain().empty()) font = m_assets.FontFallbackChain().front();
    if (font.empty()) font = m_placeholderFont;
    if (font.empty()) return;
    const bool subtitle = m_caption.style == "subtitle";
    const int size = std::max(12, static_cast<int>(std::lround(height * (subtitle ? 0.034f : 0.036f))));
    // Inline tags ([b], [color], [size], [ruby]) as in dialogue: measured
    // without them, drawn styled.
    const bool styled = m_caption.text.find('[') != std::string::npos;
    const std::string plain = styled ? text::ParseRubyMarkup(m_caption.text).plain : m_caption.text;
    const Vec2 measured = m_renderer.MeasureText(plain, font, size);
    std::string at = m_caption.at;
    // Above the message window: a subtitle at the top, a card at the top left.
    if (at.empty()) at = subtitle ? "top" : "top-left";
    const Vec2 placed = PlaceCaption(at, subtitle, measured, width, height, m_captionSafeTop, m_captionSafeBottom,
                                      m_captionKeepClear);
    float x = placed.x;
    float y = placed.y;
    // In: a short rise into place; out: a fade where it stands.
    const float rise = m_caption.leaving ? 0.0f : (1.0f - support::EaseOutCubic(shown)) * height * 0.008f;
    y += rise;
    const auto alpha = static_cast<std::uint8_t>(std::lround(shown * 255.0f));
    if (subtitle) {
        // A soft dark band behind the words, wider than them.
        const float padX = size * 1.4f;
        const float padY = size * 0.45f;
        const Rect band{x - padX, y - padY, measured.x + padX * 2.0f, measured.y + padY * 2.0f};
        const float a = 0.42f * shown;
        const graphics::RawVertex vertices[8] = {
            {band.x, band.y, 0, 0, 0, 0, 0, 0}, {band.x + padX, band.y, 0, 0, 0, 0, 0, a},
            {band.x + band.w - padX, band.y, 0, 0, 0, 0, 0, a}, {band.x + band.w, band.y, 0, 0, 0, 0, 0, 0},
            {band.x, band.y + band.h, 0, 0, 0, 0, 0, 0}, {band.x + padX, band.y + band.h, 0, 0, 0, 0, 0, a},
            {band.x + band.w - padX, band.y + band.h, 0, 0, 0, 0, 0, a},
            {band.x + band.w, band.y + band.h, 0, 0, 0, 0, 0, 0}};
        const int indices[18] = {0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6};
        m_renderer.DrawRawGeometry({}, vertices, 8, indices, 18, graphics::RawBlendMode::Normal, {});
    } else {
        // A place or time card: the words over a soft shadow, with a thin
        // rule under them that draws out from the left as they come in.
        const float rule = std::max(1.0f, height * 0.0016f);
        const float ruleWidth = (measured.x + size * 1.2f) * support::EaseOutCubic(shown);
        const float ruleY = y + measured.y + size * 0.32f;
        const float ruleX = at == "top" || at == "bottom" || at == "center"
            ? x + (measured.x - ruleWidth) * 0.5f
            : (at.ends_with("right") ? x + measured.x - ruleWidth : x);
        // Brightest where the words start (both ends faded when centred).
        const float a = 0.85f * shown;
        const bool centred = at == "top" || at == "bottom" || at == "center";
        const bool fromRight = at.ends_with("right");
        const float left = centred || fromRight ? a * 0.1f : a;
        const float right = centred || !fromRight ? a * 0.1f : a;
        const float middle = centred ? a : (left + right) * 0.5f;
        const float midX = ruleX + ruleWidth * 0.5f;
        const graphics::RawVertex vertices[6] = {
            {ruleX, ruleY, 0, 0, 1, 1, 1, left}, {midX, ruleY, 0, 0, 1, 1, 1, middle},
            {ruleX + ruleWidth, ruleY, 0, 0, 1, 1, 1, right}, {ruleX, ruleY + rule, 0, 0, 1, 1, 1, left},
            {midX, ruleY + rule, 0, 0, 1, 1, 1, middle}, {ruleX + ruleWidth, ruleY + rule, 0, 0, 1, 1, 1, right}};
        const int indices[12] = {0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4};
        m_renderer.DrawRawGeometry({}, vertices, 6, indices, 12, graphics::RawBlendMode::Normal, {});
    }
    // A soft shadow keeps the words readable on any picture.
    const Color shadow{0, 0, 0, 255};
    const auto shadowAlpha = static_cast<std::uint8_t>(std::lround(shown * 150.0f));
    const float offset = std::max(1.0f, size * 0.06f);
    if (styled) {
        const Rect area{x, y, measured.x + static_cast<float>(size), measured.y};
        ui::DrawStyledText(m_renderer, m_caption.text, {area.x + offset, area.y + offset, area.w, area.h}, font, size,
                           {0, 0, 0, shadowAlpha}, false, true);
        ui::DrawStyledText(m_renderer, m_caption.text, area, font, size, {255, 255, 255, alpha}, false);
        return;
    }
    m_renderer.DrawText(m_caption.text, x + offset, y + offset, font, size, shadow, shadowAlpha);
    m_renderer.DrawText(m_caption.text, x, y, font, size, {255, 255, 255, 255}, alpha);
}

// --- Weather ----------------------------------------------------------------

namespace {
// Per preset at amount 1: particles a second, and the cap, enough for every
// particle to live out its life (so none vanishes mid-screen), and the
// seconds a field starts in, so it is already full.
struct WeatherPreset {
    float rate;
    std::uint32_t cap;
    float prewarm;
};
WeatherPreset WeatherOf(const ParticlePreset preset) {
    switch (preset) {
        case ParticlePreset::Rain: return {380.0f, 460, 1.2f};
        case ParticlePreset::Snow: return {13.0f, 450, 33.0f};
        case ParticlePreset::Sakura: return {5.0f, 165, 31.0f};
        case ParticlePreset::Dust: return {4.0f, 60, 14.0f};
        case ParticlePreset::Embers: return {14.0f, 110, 7.5f};
    }
    return {8.0f, 280, 33.0f};
}
}  // namespace

bool Stage::SetWeather(const std::string& layer, const ParticlePreset preset, const float amount,
                       const float wind, const int durationMs) {
    const bool back = layer == "back";
    const WeatherPreset weather = WeatherOf(preset);
    const float scale = std::clamp(amount, 0.25f, 2.0f);
    ParticleEmitterSpec spec;
    spec.preset = preset;
    // The same field every time it is played: rollback and replays agree.
    spec.seed = 0x5eedu + static_cast<std::uint32_t>(preset) * 7919u + (back ? 104729u : 0u);
    spec.rate = weather.rate * scale;
    spec.maxParticles = static_cast<std::uint32_t>(std::ceil(static_cast<float>(weather.cap) * scale));
    spec.z = back ? -1 : 10000;
    spec.wind = std::clamp(wind, -3.0f, 3.0f);
    spec.prewarm = weather.prewarm;
    spec.fade = SecondsOf(durationMs);
    return m_particles.Set(back ? "$particles.back" : "$particles.front", spec);
}

void Stage::ClearWeather(const std::string& layer, const int durationMs) {
    const float seconds = SecondsOf(durationMs);
    if (layer.empty() || layer == "front") m_particles.Stop("$particles.front", seconds);
    if (layer.empty() || layer == "back") m_particles.Stop("$particles.back", seconds);
}

Stage::SavedDressing Stage::CaptureDressing() const {
    SavedDressing saved;
    saved.tone = m_tone.kind;
    saved.toneColor = m_tone.color;
    saved.toneAmount = m_tone.amount;
    if (!m_mask.leaving) {
        saved.mask = m_mask.kind;
        saved.maskImage = m_mask.image;
        saved.maskAmount = m_mask.amount;
    }
    saved.letterbox = m_letterboxSize;
    saved.letterboxColor = m_letterboxColor;
    saved.curtain = m_curtain.to;
    saved.curtainColor = m_curtainColor;
    if (!m_caption.text.empty() && !m_caption.leaving) {
        saved.caption = m_caption.text;
        saved.captionStyle = m_caption.style;
        saved.captionAt = m_caption.at;
        saved.captionHold = m_caption.hold;
        saved.captionOperationId = m_caption.operationId;
    }
    return saved;
}

void Stage::RestoreDressing(const SavedDressing& saved) {
    // A loaded save or a rolled-back line shows its dressing settled.
    m_tone = {saved.tone, saved.toneColor, std::clamp(saved.toneAmount, 0.0f, 1.0f)};
    m_toneTo = m_toneFrom = ToneLookOf(m_tone.kind, m_tone.color, m_tone.amount);
    m_toneFade = {};
    m_mask = {saved.mask, saved.maskImage, std::clamp(saved.maskAmount, 0.0f, 1.0f), false};
    m_maskFade = {};
    m_maskFade.from = m_maskFade.to = saved.mask.empty() ? 0.0f : m_mask.amount;
    if (!saved.maskImage.empty()) m_assets.PreloadTexture(saved.maskImage, graphics::AssetPreloadPriority::High);
    m_letterboxSize = std::clamp(saved.letterbox, 0.0f, 0.4f);
    m_letterboxColor = saved.letterboxColor;
    m_letterbox = {};
    m_letterbox.from = m_letterbox.to = m_letterboxSize;
    m_curtainColor = saved.curtainColor;
    m_curtain = {};
    m_curtain.from = m_curtain.to = std::clamp(saved.curtain, 0.0f, 1.0f);
    m_caption = {};
    if (!saved.caption.empty()) {
        m_caption.text = saved.caption;
        m_caption.style = saved.captionStyle;
        m_caption.at = saved.captionAt;
        m_caption.hold = saved.captionHold;
        m_caption.operationId = saved.captionOperationId;
        m_caption.fade.from = m_caption.fade.to = 1.0f;
    }
}

bool Stage::DressingMoving() const {
    const auto moving = [](const DressingFade& fade) { return fade.duration > 0.0f && fade.elapsed < fade.duration; };
    return moving(m_toneFade) || moving(m_maskFade) || moving(m_letterbox) || moving(m_curtain) ||
           (!m_caption.text.empty() && moving(m_caption.fade));
}

Stage::DressingView Stage::Dressing() const {
    DressingView view;
    view.tone = m_tone.kind;
    view.toneLevel = m_toneFade.duration <= 0.0f ? 1.0f
        : std::clamp(m_toneFade.elapsed / m_toneFade.duration, 0.0f, 1.0f);
    view.mask = m_mask.kind;
    view.maskAmount = m_maskFade.Value();
    view.letterbox = m_letterbox.Value();
    view.letterboxColor = m_letterboxColor;
    view.curtain = m_curtain.Value();
    view.caption = m_caption.text;
    view.captionShown = m_caption.text.empty() ? 0.0f : m_caption.fade.Value();
    return view;
}

}  // namespace px::vn
