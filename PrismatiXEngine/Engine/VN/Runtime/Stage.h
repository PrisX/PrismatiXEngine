#pragma once

#include "Engine/Core/JobSystem.h"
#include "Engine/Core/Variant.h"
#include "Engine/Core/Result.h"
#include "Engine/Graphics/CustomEffect.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/SDK/Motion.h"
#include "Engine/SDK/Portrait.h"
#include "Engine/VN/Runtime/ActorAction.h"
#include "Engine/VN/Runtime/ParticleSystem.h"

#include <cstdint>
#include <array>
#include <functional>
#include <memory>
#include <future>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

struct SDL_Surface;

namespace px::graphics {
class Renderer2D;
class AssetCache;
struct AffineTransform2D;
}

namespace px::vn {

class Stage {
public:
    Stage(graphics::Renderer2D& renderer, graphics::AssetCache& assets);
    ~Stage();

    // Development games and Previews: a background or character picture that
    // is not there is drawn as a neutral stand-in with its name (in `font`),
    // where the picture would stand, so staging can be rehearsed before the
    // art exists. A shipped game never needs it: build and pack refuse a
    // missing picture.
    void SetMissingPicturePlaceholders(bool enabled, std::string font) {
        m_missingPlaceholders = enabled;
        m_placeholderFont = std::move(font);
    }

    // Explicit framing of an image. `x`,`y` place its top-left corner as if
    // at zoom 1; zoom and rotation (degrees) apply about the anchor, given in
    // image pixels, or about the image centre when not anchored. This is the
    // Artemis/KiriKiri layer model: a large image framed by position and zoom.
    struct Placement {
        float x = 0.0f;
        float y = 0.0f;
        float zoom = 1.0f;
        float rotation = 0.0f;
        bool anchored = false;
        float anchorX = 0.0f;
        float anchorY = 0.0f;
    };

    // fadeMs > 0 replaces the default crossfade time of a transition.
    void SetBackground(const std::string& path, bool transition = true,
                       int fadeMs = 0);
    // Frames the current background explicitly; nullopt restores fitting it
    // to cover the stage. A positive duration eases from `from`, or from the
    // current framing, to `placement`.
    void PlaceBackground(std::optional<Placement> placement,
                         std::optional<Placement> from = std::nullopt,
                         int durationMs = 0, std::string ease = "outCubic");
    [[nodiscard]] const std::optional<Placement>& BackgroundPlacement() const {
        return m_bgPlacement;
    }
    // Free-form image layers: z < 0 renders between the background and the
    // actors, z >= 0 in front of the actors.
    void SetLayer(const std::string& name, const std::string& imagePath, float x, float y,
                  float scale, std::uint8_t alpha, int z);
    void SetLayerTransform(const std::string& name, const std::string& imagePath,
                           float x, float y, float scaleX, float scaleY,
                           float rotation, std::uint8_t alpha, int z);
    void ClearLayer(const std::string& name);
    // Scales and rotates a layer about an anchor in image pixels instead of
    // its top-left corner (scale) and centre (rotation).
    void SetLayerAnchor(const std::string& name, bool anchored, float x = 0.0f,
                        float y = 0.0f);
    // Fades a layer out, then removes it. durationMs <= 0 removes it at once.
    void FadeOutLayer(const std::string& name, int durationMs);
    [[nodiscard]] std::vector<std::string> LayerNames() const;
    [[nodiscard]] bool HasLayer(const std::string& name) const {
        return m_layers.contains(name);
    }
    // Plays a relative action preset (float, shake-head, ...) on an image
    // layer, or on the background when `name` is "$bg". Movement is in image
    // pixels, so it follows the image's zoom; scale and rotation turn about
    // its anchor, or its centre when unanchored. A new image in the layer, or
    // a new background, ends the action. False for a missing image, an
    // unknown preset, or out-of-range parameters.
    bool PlayImageAction(const std::string& name, const ActorActionRequest& request);

    enum class NodeKind : std::uint8_t { Group, Image, Character };
    struct NodeTransform {
        float x = 0.0f;
        float y = 0.0f;
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float rotation = 0.0f;
        float opacity = 1.0f;
    };
    struct SavedNode {
        std::string name;
        NodeKind kind = NodeKind::Group;
        std::string parent;
        std::vector<std::string> children;
        NodeTransform transform;
        int z = 0;
        int order = 0;
        bool visible = true;
        std::string effect;
        float effectProgress = 0.0f;
        std::uint32_t effectSeed = 0;
        std::array<std::array<float, 4>, 8> effectParameters{};
    };

    // The Stage graph: layers and characters are its leaf nodes, which
    // groups parent, place and order.
    bool SetGroupNode(const std::string& name,
                      const std::string& parent = {});
    bool SetNodeParent(const std::string& name, const std::string& parent);
    bool SetNodeTransform(const std::string& name,
                          const NodeTransform& transform);
    bool SetNodeOrder(const std::string& name, int z, int order);
    bool SetNodeVisibility(const std::string& name, bool visible);
    bool SetNodeEffect(
        const std::string& name, std::string_view effect, float progress,
        const graphics::CustomEffectNamedParameters& parameters = {});
    void ClearNodeEffect(std::string_view name);
    void RemoveNode(const std::string& name);
    [[nodiscard]] std::vector<SavedNode> SnapshotNodes() const;

    bool SetParticleEmitter(const std::string& name,
                            const ParticleEmitterSpec& spec);
    void ClearParticleEmitter(std::string_view name);
    [[nodiscard]] std::vector<ParticleSample> SampleParticles(
        std::string_view name, int width, int height) const;

    // Tweened pose animation for an actor, a layer, or $camera. Only the
    // properties with has* set are animated. For actors x/y animate the
    // slot-relative offset; for $camera scale means zoom.
    struct TweenSpec {
        bool hasX = false;
        float x = 0.0f;
        bool hasY = false;
        float y = 0.0f;
        bool hasScale = false;
        float scale = 1.0f;
        bool hasAlpha = false;
        float alpha = 255.0f;
        bool hasRotation = false;
        float rotation = 0.0f;  // degrees; characters and image layers
        int durationMs = 600;
        // Plays this many times (-1 forever); yoyo runs every other pass back.
        int loop = 1;
        bool yoyo = false;
        std::string ease = "outCubic";  // see px::support::Ease for names
    };
    bool Animate(const std::string& target, const TweenSpec& spec);
    // Timeline binding endpoint. Applies an already-sampled value immediately
    // to an actor/layer or to the camera target.
    bool ApplyAnimationProperty(const std::string& target, const std::string& property,
                                const Variant& value);
    // offsetX/offsetY shift the sprite from its slot anchor; scale resizes it.
    void SetCharacter(const std::string& name, const std::string& imagePath, int slot,
                      bool transition = true, float offsetX = 0.0f, float offsetY = 0.0f,
                      float scale = 1.0f);
    // Portrait roles limit automatic replacement fades to facial
    // expression layers; new actors retain the ordinary entrance transition.
    void SetCharacterAuto(const std::string& name, const std::string& imagePath, int slot,
                          float offsetX = 0.0f, float offsetY = 0.0f,
                          float scale = 1.0f);
    // Current slot and authored placement of a visible (non-exiting) actor,
    // so an expression-only [show] can keep the character where it stands.
    struct CharacterPlacement {
        int slot = 2;
        float offsetX = 0.0f;
        float offsetY = 0.0f;
        float scale = 1.0f;
        float rotation = 0.0f;
    };
    // Story stage positions. Slots 1-3 are left, center and right; 4-7 the
    // far and centre-side positions; 8 and 9 just outside the screen; 0 is
    // arranged: spread evenly with the other arranged characters.
    static constexpr int kSlotArranged = 0;
    static constexpr int kSlotOffstageLeft = 8;
    static constexpr int kSlotOffstageRight = 9;
    [[nodiscard]] static bool ValidSlot(int slot) { return slot >= 0 && slot <= 9; }
    // The fraction of the stage width a slot stands at (offstage and
    // arranged slots have none: -1).
    [[nodiscard]] static float SlotFraction(int slot);
    // How a character stands, kept across expression changes until written:
    // z (higher in front), facing flipped, and the point across the picture
    // (0 left edge .. 1 right edge) that stands on its position.
    struct CharacterLook {
        std::optional<int> z;
        std::optional<bool> flip;
        std::optional<float> anchor;
    };
    void SetCharacterLook(const std::string& name, const CharacterLook& look);
    // The character's own fade in/out takes this long (0: the default ease).
    void SetCharacterFade(const std::string& name, int durationMs);
    // Characters shown without a position are spread evenly (on by default);
    // off, they stand at the centre and nobody is moved for them.
    void SetAutoArrange(bool enabled);
    [[nodiscard]] bool AutoArrange() const { return m_autoArrange; }

    // Automatic direction (Story [direction], project player.direction):
    // `focus` keeps the speaking character bright and the others a little
    // dimmer and smaller; `camera` settles a new background in and leans
    // the camera gently towards a character's first entrance in a scene;
    // `motion` slides characters in and out by the side they stand on.
    // Explicit staging always wins: a framed background, a [camera] move or
    // transition=none leave the automatic part out.
    struct DirectionSettings {
        bool focus = true;
        bool camera = true;
        bool motion = true;
        bool operator==(const DirectionSettings&) const = default;
    };
    // The project's defaults: what a new game starts with and what [direction
    // on] returns to. Not saved; the current settings are.
    void SetDirectionDefaults(const DirectionSettings& defaults);
    [[nodiscard]] const DirectionSettings& DirectionDefaults() const { return m_directionDefaults; }
    void SetDirection(const DirectionSettings& settings);
    [[nodiscard]] const DirectionSettings& Direction() const { return m_direction; }
    // The player's reduced-motion preference: no camera moves and no slides,
    // fades only. Not saved (it belongs to the player, not the game).
    void SetReducedMotion(bool reduced) { m_reducedMotion = reduced; }
    [[nodiscard]] bool ReducedMotion() const { return m_reducedMotion; }
    // The character who speaks the line on screen ("" for narration). With
    // `hold` the line leaves the focus where it is (@name[direction=off]).
    void SetSpeaker(const std::string& character, bool hold = false);
    [[nodiscard]] const std::string& FocusedCharacter() const { return m_focus; }
    // How focused a visible character is drawn now, 0 (dimmed) to 1, and
    // the extra zoom and pan the automatic camera adds; for QA and tests.
    [[nodiscard]] std::optional<float> CharacterFocus(const std::string& name) const;
    struct AutoCameraView {
        float zoom = 1.0f;
        float panX = 0.0f;
        float backgroundZoom = 1.0f;
    };
    [[nodiscard]] AutoCameraView AutoCamera() const;
    // True while automatic direction is still moving something (a focus
    // change, a rise, the settle or a lean); QA waits for it as for a fade.
    [[nodiscard]] bool DirectionMoving() const;

    // Stage dressing (StageDressing.cpp). Each fades over `durationMs`
    // (eased), finishes at once while skipping, and is saved by its target.
    // [tone]: evening, night, sepia, memory, gray, tint (with `color`) or
    // none; `amount` 0..1.
    void SetTone(const std::string& kind, Color color, float amount, int durationMs);
    // [mask]: vignette, memory, scope, keyhole, image (with `image`, whose
    // dark parts cover) or none.
    void SetMask(const std::string& kind, const std::string& image, float amount, int durationMs);
    // [letterbox]: bars `size` (0..0.4 of the height) each, top and bottom.
    void SetLetterbox(bool on, float size, Color color, int durationMs);
    // [curtain]: the Stage under one colour.
    void SetCurtain(bool on, Color color, int durationMs);
    // [caption]: a place or time card ("place") or a subtitle ("subtitle")
    // at `at`; it leaves by itself after `holdMs` (<= 0: when replaced or
    // cleared). Empty text clears it.
    // `operationId` is the [caption] that showed it, so a language switch can
    // show the caption on screen in the new language.
    void ShowCaption(std::string text, std::string style, std::string at, int holdMs,
                     std::string operationId = {});
    // [particles]: weather on the layer in front of ("front") or behind
    // ("back") the characters; Clear fades one layer (or both) out.
    bool SetWeather(const std::string& layer, ParticlePreset preset, float amount, float wind,
                    int durationMs);
    void ClearWeather(const std::string& layer, int durationMs);
    // What dressing is up, for QA and tests.
    struct DressingView {
        std::string tone;
        float toneLevel = 0.0f;  // how far in the current tone is, 0..1
        std::string mask;
        float maskAmount = 0.0f;
        float letterbox = 0.0f;   // bar height, a fraction of the stage height
        Color letterboxColor{0, 0, 0, 255};
        float curtain = 0.0f;
        std::string caption;
        float captionShown = 0.0f;
    };
    [[nodiscard]] DressingView Dressing() const;
    // Where captions may go without meeting the HUD (its message window or
    // subtitle band): logical pixels from the top; bottom <= 0 is the full
    // height. Hosts set it each frame from GalgameUI::CaptionSafeArea.
    // Where a caption `measured` big stands for `at` (top-left .. bottom-right,
    // center) on a width x height Stage, kept within [safeTop, safeBottom]
    // (safeBottom <= 0: the full height).
    // `keepClear` is where the HUD shows its notices: a caption that would
    // stand on it moves below it (above it at the bottom), so the two never
    // draw over each other.
    [[nodiscard]] static Vec2 PlaceCaption(std::string_view at, bool subtitle, Vec2 measured, float width,
                                           float height, float safeTop, float safeBottom,
                                           const Rect& keepClear = {});
    void SetCaptionSafeArea(float top, float bottom, const Rect& keepClear = {}) {
        m_captionSafeTop = top;
        m_captionSafeBottom = bottom;
        m_captionKeepClear = keepClear;
    }
    // True while a dressing fades in or out (QA waits for it).
    [[nodiscard]] bool DressingMoving() const;
    // Snapshot of where a visible actor stands, for QA and previews.
    struct ActorView {
        std::string name;
        int slot = 2;
        float x = 0.0f;
        float targetX = 0.0f;
        float alpha = 0.0f;
        int z = 0;
        bool flip = false;
        bool moving = false;
    };
    [[nodiscard]] std::vector<ActorView> ActorViews() const;
    // Ends every fade (backgrounds, characters coming and going, expression
    // crossfades) as if its time had passed; moves and tweens keep running.
    // A loaded save shows the end of the transition it was made during.
    void FinishFades();
    // Turns a shown character about its centre (Artemis fg rotate=).
    bool SetCharacterRotation(const std::string& name, float degrees);
    [[nodiscard]] std::optional<CharacterPlacement> FindCharacterPlacement(
        const std::string& name) const;
    // The image a visible (not exiting) character shows, if any.
    [[nodiscard]] std::optional<std::string> CharacterImage(const std::string& name) const;
    // Lip sync: the character whose voice line is playing and its loudness
    // (0..1). Expression layers with mouth frames open with the level;
    // other actors keep their expression's own mouth. Not saved.
    void SetLipSync(std::string character, float level);
    // The blink and mouth frame a visible actor draws now (-1: none).
    struct FaceFrames {
        int blink = -1;
        int mouth = -1;
    };
    [[nodiscard]] std::optional<FaceFrames> CharacterFaceFrames(
        const std::string& name) const;
    // The `base` layer paths (one per line) of the layered
    // portrait a visible character shows; Story [face] matches its body.
    [[nodiscard]] std::optional<std::string> CharacterPortraitBase(const std::string& name);
    // Story [credits]: a staff roll that scrolls from below the screen to
    // above it over durationMs, drawn over the Stage (not the HUD). Items
    // are centred text lines (headings larger, empty text a gap) or images.
    struct CreditsItem {
        std::string text;
        std::string image;
        bool heading = false;
    };
    struct CreditsRoll {
        std::vector<CreditsItem> items;
        int durationMs = 30000;
        int size = 32;
        Color color{255, 255, 255, 255};
        std::string font;
    };
    void StartCredits(CreditsRoll roll);
    void StopCredits() { m_credits.reset(); }
    [[nodiscard]] bool CreditsActive() const { return m_credits.has_value(); }
    // Prefetches a plain sprite or the image layers referenced by a portrait
    // descriptor. Descriptors themselves are not image textures.
    void PreloadCharacter(const std::string& imagePath);
    // Plays a relative action preset (hop, nod, bow, ...) on a visible actor;
    // "stop" eases an active action back to rest. False for an unknown
    // actor, preset, or out-of-range parameters.
    bool PlayActorAction(const std::string& name, const ActorActionRequest& request);
    void ClearCharacter(const std::string& name, bool transition = true);
    // Clears character actors without resetting the rest of the stage.
    void ClearCharacters(bool transition = true);
    // Moves an existing actor to another slot without changing its image,
    // over durationMs with `ease` (at once while skipping).
    void MoveCharacter(const std::string& name, int slot, int durationMs = 400,
                       const std::string& ease = "outCubic");
    void ClearAll();
    // A single full-canvas motion is composited above Stage actors and below
    // dialogue/UI. Replacing or stopping it retires its preload batch.
    Status PlayMotion(std::string path, double speed = 1.0,
                      bool awaiting = false);
    void StopMotion();
    void SetMotionCallbacks(
        std::function<void(const sdk::MotionAudioMarker&)> marker,
        std::function<void()> finished);
    [[nodiscard]] bool MotionPlaying() const;
    // True once every picture on the Stage (background, characters and
    // their portrait layers, image layers) is decoded and resident, or has
    // failed; requests the ones that are not. A whole-screen transition
    // starts only then, so it never reveals an image partway through.
    [[nodiscard]] bool IncomingImagesSettled();
    // True while the background fades or wipes, or a character moves or
    // fades: work that would stall the frame should wait for it.
    [[nodiscard]] bool Animating() const;
    // Camera shake (KAG [quake]-style): durationMs of decaying jitter.
    void Shake(int durationMs, float amplitude);
    // Artemis quake along 'h', 'v' or 'r' with `count` decaying swings.
    void Quake(int durationMs, float amplitude, char axis, int count);
    // Washes the whole screen with `color`: it rises to `peak` (0..1) and back
    // `cycles` times, each half taking `halfMs`. Artemis `flash`.
    void Flash(Color color, float peak, int halfMs, int cycles);
    bool SetCamera(float x, float y, float zoom);
    bool SetScreenEffect(std::string_view effect, float amount);
    void ClearScreenEffect(std::string_view effect);
    bool SetCustomEffect(
        std::string_view effect, float progress,
        const std::array<std::array<float, 4>, 8>* parameters = nullptr);
    bool SetCustomEffect(std::string_view effect, float progress,
                         const graphics::CustomEffectNamedParameters& parameters);
    void ClearCustomEffect();

    // The 2.5D camera and depth (StageCamera.cpp). Any Stage target stands
    // at a depth: 0, the default, is the plane the characters stand on and
    // draws exactly as a Stage without depth; positive is farther away and
    // negative nearer, in camera distances (depth 1 is twice as far as the
    // characters). Moving the camera moves farther targets less (parallax);
    // zoom moves the camera in, so nearer targets grow faster than far ones
    // and a near one passes out of view; rotate rolls the picture. With depth
    // of field on (blur > 0) a target blurs with its distance from the focus
    // plane. Targets: "$bg" (the background), a character, an image layer,
    // "$particles.front" and "$particles.back" (the [particles] layers).
    enum class CameraChannel : std::uint8_t { X, Y, Zoom, Rotate, Focus, Blur, Sway };
    struct CameraView {
        float x = 0.0f;
        float y = 0.0f;
        float zoom = 1.0f;
        float rotation = 0.0f;  // degrees, clockwise
        float focus = 0.0f;     // the depth that is sharp
        float blur = 0.0f;      // depth of field 0 (off) .. 1
        float sway = 0.0f;      // handheld sway 0 (still) .. 1
        bool moving = false;    // a camera channel or a depth is easing
    };
    [[nodiscard]] CameraView Camera() const;
    static constexpr float kMinDepth = -0.9f;
    static constexpr float kMaxDepth = 50.0f;
    // Eases a channel to `value` over durationMs (0: at once). Other channels
    // keep moving. While skipping, it lands at once; under reduced motion the
    // channels that move the picture (all but focus and blur) land at once.
    // False for a value out of range.
    bool MoveCamera(CameraChannel channel, float value, int durationMs, const std::string& ease = "inOutCubic");
    // A target's depth, eased the same way (it moves the picture).
    bool SetDepth(const std::string& target, float depth, int durationMs, const std::string& ease = "inOutCubic");
    [[nodiscard]] float DepthOf(std::string_view target) const;
    // Every depth set, by target (QA and tests).
    [[nodiscard]] std::vector<std::pair<std::string, float>> Depths() const;
    // The named moves a Story [camera] plays: push-in (closer, towards
    // `target` when given), pull-back (back to rest), pan-left/right/up/down,
    // rack-focus (the focus onto `target`'s depth, depth of field on),
    // sway / still (handheld sway on and off) and reset (everything to rest).
    // `amount` scales the move (1: the stock size). Towards a target not on
    // the Stage, push-in goes straight in. False for an unknown move.
    bool PlayCameraMove(std::string_view move, const std::string& target, float amount, int durationMs,
                        const std::string& ease);
    // How long PlayCameraMove takes when durationMs < 0.
    [[nodiscard]] static int CameraMoveDefaultMs(std::string_view move);
    // The blur radius, in logical pixels, a target at `depth` draws with now.
    [[nodiscard]] float DepthBlurRadius(float depth) const;
    // How a target at `depth` draws under a camera zoom: its scale about the
    // centre, how far it follows a camera pan (1 at depth 0), and its opacity
    // (a target the camera has come up to fades out).
    struct DepthProjection {
        float scale = 1.0f;
        float pan = 1.0f;
        float opacity = 1.0f;
    };
    [[nodiscard]] static DepthProjection ProjectDepth(float depth, float zoom);

    // `dt` is the frame's animation step (Clock::DeltaSeconds, capped);
    // `realDt` its real elapsed time (Clock::RealDeltaSeconds), which the
    // background's own dissolve follows like a whole-screen transition does,
    // so a long frame never makes it end late. A caller driving a synthetic
    // clock passes one step for both.
    void Update(float dt, float realDt);
    void Update(float dt) { Update(dt, dt); }
    // While skipping, transitions complete at once; nothing the player
    // cannot see is decoded or animated.
    void SetFastForward(bool enabled) { m_fastForward = enabled; }
    [[nodiscard]] bool FastForward() const { return m_fastForward; }
    // Completes every in-flight transition (background fades and dissolves,
    // tweens, shakes) as if enough time had passed. Used when the story lands
    // somewhere by seeking instead of playing, so nothing is left half-faded
    // while a paused Preview does not tick the Stage.
    void SettleTransitions();
    void Render();
    // Drawn inside Render, under the camera, [shake] and the Stage's
    // effects: with false over the background, with true over the
    // characters (extensions' "stage-back" and "stage-front" drawing).
    void SetScriptDraw(std::function<void(bool front)> draw) { m_scriptDraw = std::move(draw); }

    struct SavedActor {
        std::string name;
        std::string imagePath;
        int slot = 2;
        float offsetX = 0.0f;
        float offsetY = 0.0f;
        float scale = 1.0f;
        std::string previousImagePath;
        float alpha = 255.0f;
        float targetAlpha = 255.0f;
        float previousAlpha = 0.0f;
        float x = 0.0f;
        float targetX = 0.0f;
        bool exiting = false;
        float effectOffsetX = 0.0f;
        float effectOffsetY = 0.0f;
        float effectScale = 1.0f;
        float effectAlpha = 1.0f;
        // Active action, restored by replaying the request to this time.
        std::optional<ActorActionRequest> action;
        double actionElapsed = 0.0;
        float rotation = 0.0f;
        int z = 0;
        bool flip = false;
        float anchorX = 0.5f;
        // A move in progress from moveFrom to targetX.
        float moveFrom = 0.0f;
        float moveElapsed = 0.0f;
        float moveDuration = 0.0f;
        std::string moveEase;
        float fadeSeconds = 0.0f;
    };
    [[nodiscard]] std::vector<SavedActor> Snapshot() const;
    void Restore(const std::vector<SavedActor>& actors);

    struct SavedLayer {
        std::string name;
        std::string imagePath;
        float x = 0.0f;
        float y = 0.0f;
        float scale = 1.0f;
        int alpha = 255;
        int z = 0;
        float scaleY = 1.0f;
        float rotation = 0.0f;
        bool anchored = false;
        float anchorX = 0.0f;
        float anchorY = 0.0f;
        // Active action, restored by replaying the request to this time.
        std::optional<ActorActionRequest> action;
        double actionElapsed = 0.0;
    };
    [[nodiscard]] std::vector<SavedLayer> SnapshotLayers() const;
    void RestoreLayers(const std::vector<SavedLayer>& layers);

    struct SavedTween {
        bool layer = false;
        std::string target;
        TweenSpec spec;
        float fromX = 0.0f;
        float fromY = 0.0f;
        float fromScale = 1.0f;
        float fromAlpha = 255.0f;
        float elapsed = 0.0f;
        float duration = 0.6f;
        bool removeWhenDone = false;
        float fromRotation = 0.0f;
        int passes = 0;  // completed passes of a looping tween
    };

    // A camera channel ("x", "y", "zoom", "rotate", "focus", "blur",
    // "sway") or a target's "depth" easing from `from` to `to`.
    struct SavedCameraMove {
        std::string target;  // empty for the camera
        std::string property;
        float from = 0.0f;
        float to = 0.0f;
        float elapsed = 0.0f;
        float duration = 0.0f;
        std::string ease;
    };

    struct SavedMotion {
        std::string path;
        double position = 0.0;
        double speed = 1.0;
        bool playing = false;
        bool awaiting = false;
        bool startMarkersPending = false;
    };

    // Serializable state of every visual value that affects the next rendered
    // frame. GPU textures are reconstructed from resource ids during restore.
    struct RuntimeState {
        std::string background;
        std::string previousBackground;
        float backgroundFade = 1.0f;
        float backgroundFadeSpeed = 2.5f;
        std::optional<Placement> backgroundPlacement;
        std::optional<Placement> previousBackgroundPlacement;
        std::optional<ActorActionRequest> backgroundAction;
        double backgroundActionElapsed = 0.0;
        float cameraX = 0.0f;
        float cameraY = 0.0f;
        float cameraZoom = 1.0f;
        // The 2.5D camera; all at rest in a save made before it.
        float cameraRotation = 0.0f;
        float cameraFocus = 0.0f;
        float cameraBlur = 0.0f;
        float cameraSway = 0.0f;
        float cameraSwayTime = 0.0f;
        std::vector<std::pair<std::string, float>> depths;
        std::vector<SavedCameraMove> cameraMoves;
        float shakeRemaining = 0.0f;
        float shakeDuration = 0.0f;
        float shakeAmplitude = 0.0f;
        float shakePhase = 0.0f;
        // 0 for the plain shake; 'h', 'v' or 'r' for a quake.
        char shakeAxis = 0;
        int shakeCount = 0;
        std::unordered_map<std::string, float> screenEffects;
        std::string customEffect;
        float customEffectProgress = 0.0f;
        std::uint32_t customEffectSeed = 0;
        std::uint32_t customEffectSequence = 0;
        std::array<std::array<float, 4>, 8> customEffectParameters{};
        std::vector<SavedActor> actors;
        std::vector<SavedLayer> layers;
        std::vector<SavedTween> tweens;
        std::vector<SavedNode> nodes;
        std::vector<ParticleEmitterState> particleEmitters;
        std::optional<SavedMotion> motion;
        bool autoArrange = true;
        // Left out while they are the project's defaults (saves made before
        // automatic direction load with the defaults).
        std::optional<DirectionSettings> direction;
        // Stage dressing, by target; left out while none is up.
        struct SavedDressing {
            std::string tone;
            Color toneColor{255, 255, 255, 255};
            float toneAmount = 1.0f;
            std::string mask;
            std::string maskImage;
            float maskAmount = 1.0f;
            float letterbox = 0.0f;
            Color letterboxColor{0, 0, 0, 255};
            float curtain = 0.0f;
            Color curtainColor{0, 0, 0, 255};
            std::string caption;
            std::string captionStyle;
            std::string captionAt;
            float captionHold = -1.0f;  // seconds left; < 0 until cleared
            // The [caption] that showed it (empty: none known, e.g. an older save).
            std::string captionOperationId;
            [[nodiscard]] bool Empty() const {
                return tone.empty() && mask.empty() && letterbox <= 0.0f && curtain <= 0.0f && caption.empty();
            }
        };
        SavedDressing dressing;
        // The character the focus is on ("" for none). A session leaves it
        // out while it is the speaker of the line on screen, which a saved
        // dialogue already names.
        std::optional<std::string> focus;
    };
    [[nodiscard]] RuntimeState CaptureState() const;
    Status RestoreState(const RuntimeState& state);

    [[nodiscard]] const std::string& BackgroundPath() const { return m_bgPath; }

private:
    using PortraitLayer = sdk::PortraitLayer;
    using LayeredPortrait = sdk::LayeredPortrait;
    [[nodiscard]] const LayeredPortrait* ResolveLayeredPortrait(
        const std::string& path);

    struct Actor {
        std::string imagePath;
        std::string prevImagePath;  // old expression fading out under the new one
        int slot = 2;
        float alpha = 0.0f;
        float targetAlpha = 255.0f;
        float prevAlpha = 0.0f;
        float x = 0.0f;
        float targetX = 0.0f;
        float offsetX = 0.0f;
        float offsetY = 0.0f;
        float scale = 1.0f;
        float effectOffsetX = 0.0f;
        float effectOffsetY = 0.0f;
        float effectScale = 1.0f;
        float effectAlpha = 1.0f;
        bool exiting = false;
        ActorActionState action;
        float rotation = 0.0f;  // placement turn about the sprite centre
        int z = 0;              // characters with a higher z stand in front
        bool flip = false;      // faces the other way
        float anchorX = 0.5f;   // the point across the picture on the position
        // A move in progress: x eases from moveFrom to targetX.
        float moveFrom = 0.0f;
        float moveElapsed = 0.0f;
        float moveDuration = 0.0f;  // seconds; 0 when standing still
        std::string moveEase = "outCubic";
        float fadeSeconds = 0.0f;   // its own fade time; 0 eases at the default rate
        // Automatic direction, not saved (a loaded game shows it settled):
        // how focused it is drawn (0 dimmed .. 1) and the rise of an
        // entrance at the centre, in pixels, easing to 0.
        float focus = 1.0f;
        float rise = 0.0f;
        float riseElapsed = 0.0f;
        // Face animation is not saved; a loaded game blinks on a new timer.
        float blinkWait = -1.0f;  // seconds until the next blink, <0 unset
        float blinkTime = -1.0f;  // seconds into the current blink, <0 none
        int mouthFrame = -1;
        float mouthHold = 0.0f;   // a mouth frame shows at least this long
    };

    struct Layer {
        std::string imagePath;
        float x = 0.0f;
        float y = 0.0f;
        float scale = 1.0f;
        float scaleY = 1.0f;
        float rotation = 0.0f;
        std::uint8_t alpha = 255;
        int z = 0;
        bool anchored = false;
        float anchorX = 0.0f;
        float anchorY = 0.0f;
        ActorActionState action;
    };

    struct Tween {
        bool isLayer = false;
        std::string name;
        TweenSpec spec;
        float fromX = 0.0f;
        float fromY = 0.0f;
        float fromScale = 1.0f;
        float fromAlpha = 255.0f;
        float elapsed = 0.0f;
        float duration = 0.6f;
        // A fade-out that removes its layer when it completes.
        bool removeWhenDone = false;
        float fromRotation = 0.0f;
        int passes = 0;
    };

    struct MotionPlayback {
        std::string path;
        sdk::MotionClip clip;
        sdk::MotionSampler sampler;
        std::uint64_t preloadBatch = 0;
        double position = 0.0;
        double speed = 1.0;
        bool playing = true;
        bool awaiting = false;
        bool ready = false;
        bool startMarkersPending = true;
        MotionPlayback(std::string source, sdk::MotionClip value)
            : path(std::move(source)), clip(std::move(value)), sampler(clip) {}
    };

    struct Node {
        NodeKind kind = NodeKind::Group;
        std::string parent;
        std::vector<std::string> children;
        NodeTransform transform;
        int z = 0;
        int order = 0;
        bool visible = true;
        std::string effect;
        float effectProgress = 0.0f;
        std::uint32_t effectSeed = 0;
        std::array<std::array<float, 4>, 8> effectParameters{};
    };

    struct WorldNodeTransform {
        float a = 1.0f;
        float b = 0.0f;
        float c = 0.0f;
        float d = 1.0f;
        float tx = 0.0f;
        float ty = 0.0f;
        float opacity = 1.0f;
        bool visible = true;
    };

    struct NodeSortKey {
        std::int64_t z = 0;
        std::vector<std::tuple<int, int, std::string>> path;
    };

    // Where an actor's anchor stands in a slot, in stage pixels; offstage
    // slots put the whole picture just outside the screen.
    [[nodiscard]] float SlotX(int slot, const Actor& actor) const;
    [[nodiscard]] float ActorWidth(const Actor& actor) const;
    // Eases the actor from where it is to `target` (at once while skipping).
    void StartMove(Actor& actor, float target, float seconds, const std::string& ease);
    // Spreads the arranged (slot 0) actors evenly, moving those whose place
    // changed; `entering` is placed without a move (it fades in there).
    void Arrange(const std::string& entering = {});
    void UpdateMoves(float dt);
    bool m_autoArrange = true;

    // Automatic direction (StageDirection.cpp).
    [[nodiscard]] bool DirectionMotion() const {
        return m_direction.motion && !m_reducedMotion;
    }
    [[nodiscard]] bool DirectionCamera() const {
        return m_direction.camera && !m_reducedMotion;
    }
    [[nodiscard]] float FocusTarget(const std::string& name) const;
    // A newcomer's entrance: a short slide in from the side it stands on
    // (a rise at the centre), or a plain fade without automatic motion.
    void StartEntrance(Actor& actor);
    // A leaving character drifts a little towards the nearer edge.
    void StartExit(Actor& actor);
    // A character's first entrance in this scene: the camera leans in.
    void LeanCameraTowards(float x);
    // A new background settles in from slightly closer.
    void SettleBackgroundIn();
    void UpdateDirection(float dt);
    // Ends every automatic movement and focus change as if its time had passed.
    void SettleDirection();
    // The automatic camera on top of the authored one; at rest while the
    // author moves the camera.
    [[nodiscard]] bool AuthoredCameraActive() const;
    DirectionSettings m_directionDefaults;
    DirectionSettings m_direction;
    bool m_reducedMotion = false;
    std::string m_focus;
    std::vector<std::string> m_appearedInScene;
    struct CameraLean {
        float fromZoom = 1.0f;
        float fromPan = 0.0f;
        float peakZoom = 1.0f;
        float peakPan = 0.0f;
        float elapsed = 0.0f;
        bool active = false;
    } m_lean;
    float m_leanZoom = 1.0f;
    float m_leanPan = 0.0f;
    float m_bgSettle = 0.0f;        // seconds into the settle; < 0: none
    bool m_bgSettling = false;

    // Stage dressing (StageDressing.cpp).
    struct DressingFade {
        float from = 0.0f;
        float to = 0.0f;
        float elapsed = 0.0f;
        float duration = 0.0f;
        [[nodiscard]] float Value() const;
        void Start(float target, float seconds);
        void Advance(float dt);
        void Finish();
    };
    struct ToneLook {
        // The Stage multiplied by `multiply` at the top, shading to
        // `multiplyBottom` at the bottom; light added evenly (`add`) and as a
        // glow from the top that fades out by mid-height (`glow`, a low sun).
        std::array<float, 3> multiply{1.0f, 1.0f, 1.0f};
        std::array<float, 3> multiplyBottom{1.0f, 1.0f, 1.0f};
        std::array<float, 3> add{0.0f, 0.0f, 0.0f};
        std::array<float, 3> glow{0.0f, 0.0f, 0.0f};
        float gray = 0.0f;
        float sepia = 0.0f;
    };
    struct ToneState {
        std::string kind;
        Color color{255, 255, 255, 255};
        float amount = 1.0f;
    };
    struct MaskState {
        std::string kind;
        std::string image;
        float amount = 1.0f;
        bool leaving = false;
    };
    struct CaptionState {
        std::string text;
        std::string style;
        std::string at;
        std::string operationId;
        float hold = -1.0f;
        bool leaving = false;
        DressingFade fade;
    };
    [[nodiscard]] ToneLook ToneLookOf(const std::string& kind, Color color, float amount) const;
    [[nodiscard]] ToneLook CurrentToneLook() const;
    [[nodiscard]] float MaskCover(float x, float y, float width, float height) const;
    [[nodiscard]] float SecondsOf(int durationMs) const {
        return m_fastForward ? 0.0f : static_cast<float>(std::max(0, durationMs)) / 1000.0f;
    }
    void UpdateDressing(float dt);
    void SettleDressing();
    void RenderDressing();
    void RenderMask(float width, float height);
    void RenderCaption(float width, float height);
    using SavedDressing = RuntimeState::SavedDressing;
    [[nodiscard]] SavedDressing CaptureDressing() const;
    void RestoreDressing(const SavedDressing& saved);
    ToneState m_tone;
    ToneLook m_toneFrom;
    ToneLook m_toneTo;
    DressingFade m_toneFade;
    MaskState m_mask;
    DressingFade m_maskFade;
    DressingFade m_letterbox;
    float m_letterboxSize = 0.0f;
    Color m_letterboxColor{0, 0, 0, 255};
    DressingFade m_curtain;
    Color m_curtainColor{0, 0, 0, 255};
    CaptionState m_caption;
    float m_captionSafeTop = 0.0f;
    float m_captionSafeBottom = 0.0f;
    Rect m_captionKeepClear;
    bool m_restoringActors = false;
    // A picture missing while the author writes (a `PrismatiX-missing/<name>`
    // reference the compiler kept, or any file that is not there when
    // placeholders are on): drawn as a stand-in labelled with its name.
    [[nodiscard]] bool MissingPicture(const std::string& path) const;
    void DrawMissingPicture(const Rect& area, const std::string& path, std::uint8_t alpha);
    bool m_missingPlaceholders = false;
    std::string m_placeholderFont;
    void DrawBackgroundImage(const std::string& path,
                             const std::optional<Placement>& placement,
                             std::uint8_t alpha, const ActorPose* action = nullptr);
    void RenderScreenEffects();
    void RenderCredits();
    struct CreditsState {
        CreditsRoll roll;
        float elapsedMs = 0.0f;
    };
    std::optional<CreditsState> m_credits;
    // True once the texture has a decode outcome; requests it otherwise.
    bool BackgroundSettled(const std::string& path);
    // While skipping, never decodes on the frame thread: an image that is not
    // ready is queued and skipped for this frame. Otherwise it loads now, so
    // a [transition] never reveals a frame that is missing a new image.
    [[nodiscard]] graphics::TextureHandle ReadyTexture(const std::string& path);
    void UpdateTweens(float dt);
    void UpdateMotion(float dt);
    void UpdateFace(const std::string& name, Actor& actor, float dt);
    [[nodiscard]] float NextBlinkWait();
    // Parses descriptors that finished reading and preloads their layers.
    void HarvestPortraitReads();
    void EmitMotionMarkers(double from, double to, bool includeStart);
    Node& EnsureNode(const std::string& name, NodeKind kind);
    [[nodiscard]] WorldNodeTransform ResolveNodeTransform(
        const std::string& name, Vec2 leafPivot = {}) const;
    [[nodiscard]] NodeSortKey ResolveNodeSortKey(
        const std::string& name) const;
    [[nodiscard]] std::vector<std::string> ResolveNodeEffectPath(
        const std::string& name) const;
    [[nodiscard]] bool WouldCreateNodeCycle(
        const std::string& name, const std::string& parent) const;
    Status RestoreNodes(const std::vector<SavedNode>& nodes);

    graphics::Renderer2D& m_renderer;
    graphics::AssetCache& m_assets;

    std::unordered_map<std::string, Layer> m_layers;
    std::unordered_map<std::string, Node> m_nodes;
    int m_nextNodeOrder = 1;
    ParticleSystem m_particles;
    std::vector<Tween> m_tweens;
    std::unique_ptr<MotionPlayback> m_motion;
    std::function<void(const sdk::MotionAudioMarker&)> m_motionMarker;
    std::function<void()> m_motionFinished;
    // Seconds a background change has waited for its texture decode.
    float m_bgWait = 0.0f;
    // A non-transition change waiting behind the old image for its decode.
    bool m_bgInstant = false;
    bool m_fastForward = false;

    std::function<void(bool front)> m_scriptDraw;
    std::string m_bgPath;
    std::string m_prevBgPath;
    float m_bgFade = 1.0f;
    float m_bgFadeSpeed = 2.5f;
    std::optional<Placement> m_bgPlacement;
    std::optional<Placement> m_prevBgPlacement;
    ActorActionState m_bgAction;

    float m_shakeRemaining = 0.0f;
    struct FlashState {
        Color color{255, 255, 255, 255};
        float peak = 0.0f;
        float halfSeconds = 0.0f;
        float elapsed = 0.0f;
        float total = 0.0f;
    } m_flash;
    float m_shakeDuration = 0.0f;
    float m_shakeAmplitude = 0.0f;
    float m_shakePhase = 0.0f;
    char m_shakeAxis = 0;
    int m_shakeCount = 0;
    float m_cameraX = 0.0f;
    float m_cameraY = 0.0f;
    float m_cameraZoom = 1.0f;
    // The 2.5D camera (StageCamera.cpp).
    struct CameraMove {
        std::string target;
        std::string property;
        float from = 0.0f;
        float to = 0.0f;
        float elapsed = 0.0f;
        float duration = 0.0f;
        std::string ease;
    };
    float m_cameraRotation = 0.0f;
    float m_cameraFocus = 0.0f;
    float m_cameraBlur = 0.0f;
    float m_cameraSway = 0.0f;
    float m_cameraSwayTime = 0.0f;
    std::unordered_map<std::string, float> m_depths;
    std::vector<CameraMove> m_cameraMoves;
    [[nodiscard]] float* CameraValue(std::string_view property);
    void StartCameraMove(std::string target, std::string property, float from, float to, int durationMs,
                         const std::string& ease);
    void UpdateCameraMoves(float dt);
    // Where a target's middle stands on the Stage (before the camera).
    [[nodiscard]] std::optional<Vec2> TargetCentre(const std::string& target) const;
    // The camera's transform of a target at `depth` (with the automatic lean
    // and the handheld sway); the renderer adds the pan and the shake.
    // `cover` (the background): scaled up as far as it takes for its edges to
    // stay off screen when the camera is not zoomed out.
    [[nodiscard]] graphics::AffineTransform2D CameraTransform(float depth, float width, float height,
                                                              float* opacity = nullptr, bool cover = false) const;
    void CaptureCamera(RuntimeState& state) const;
    [[nodiscard]] Status RestoreCamera(const RuntimeState& state);
    std::unordered_map<std::string,float> m_screenEffects;
    std::string m_customEffect;
    float m_customEffectProgress = 0.0f;
    std::uint32_t m_customEffectSeed = 0x6d2b79f5u;
    std::uint32_t m_customEffectSequence = 0;
    std::array<std::array<float, 4>, 8> m_customEffectParameters{};

    std::unordered_map<std::string, Actor> m_actors;
    std::unordered_map<std::string, LayeredPortrait> m_layeredPortraits;
    std::unordered_map<std::string, bool> m_invalidLayeredPortraits;
    // Descriptors lookahead is reading on a worker thread.
    std::unordered_map<std::string, jobs::Job<std::optional<std::string>>> m_portraitReads;
    std::uint64_t m_portraitAssetSession = 0;
    std::string m_lipSyncCharacter;
    float m_lipSyncLevel = 0.0f;
    std::uint32_t m_blinkRandom = 0x9e3779b9u;
};

}
