#pragma once

#include "Engine/Platform/TouchGestures.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <unordered_map>
#include <vector>

union SDL_Event;

namespace px {

enum class InputAction : std::uint8_t {
    NavigateUp,
    NavigateDown,
    NavigateLeft,
    NavigateRight,
    Accept,
    Cancel,
    FocusNext,
    FocusPrevious,
    Advance,
    Menu,
    Backlog,
    ToggleAuto,
    ToggleSkip,
    ToggleUi,
    QuickSave,
    QuickLoad,
    OpenSave,
    Rollback,
    Pause,
    Count,
};

// Device-neutral events are the public per-frame input primitive.  Platform
// identifiers (SDL scancodes, mouse button numbers, and gamepad button
// numbers) deliberately stay in the binding layer below this type.
enum class InputEventType : std::uint8_t {
    PointerDown,
    PointerUp,
    PointerMove,
    PointerWheel,
    TextInput,
    Text = TextInput,
    Action,
};

enum class PointerButton : std::uint8_t {
    None,
    Primary,
    Secondary,
    Middle,
};

enum class WheelDirection : std::uint8_t { None, Up, Down };

struct WheelBinding {
    WheelDirection direction = WheelDirection::None;
    float threshold = 0.0f;
};
using WheelBindingMap = std::map<std::string, WheelBinding, std::less<>>;

struct InputEvent {
    std::uint64_t id = 0;
    std::uint64_t frame = 0;
    // Logical action events reference the pointer event that produced them.
    // Zero means the action was injected or originated from a non-pointer
    // binding whose platform identity intentionally remains private.
    std::uint64_t sourceId = 0;
    InputEventType type = InputEventType::PointerMove;
    std::uint64_t pointerId = 0;
    PointerButton button = PointerButton::None;
    float x = 0.0f;
    float y = 0.0f;
    float deltaX = 0.0f;
    float deltaY = 0.0f;
    std::string text;
    std::string action;
};

enum class KeyRebindStatus : std::uint8_t {
    Applied,
    UnknownAction,
    InvalidScancode,
    MissingBinding,
    Conflict,
    LimitReached,
};

struct KeyRebindResult {
    KeyRebindStatus status = KeyRebindStatus::UnknownAction;
    std::vector<std::string> conflicts;
};

using KeyboardBindingMap = std::map<std::string, std::vector<int>, std::less<>>;

// SDL's input settings the engine's windows need, set before the window is
// made (Runtime::Init). A click that brings the window to the front also
// acts, as in any desktop application: SDL drops that click by default, so
// the first click on a title menu item after another window had the focus
// only highlighted it. An SDL_MOUSE_FOCUS_CLICKTHROUGH environment variable
// still decides.
void ApplyInputHints();

class Input {
public:
    Input();
    void NewFrame();
    void Process(const SDL_Event& event);

    void ClearBindings(InputAction action);
    void BindKey(InputAction action, int scancode);
    void BindGamepadButton(InputAction action, int button);
    [[nodiscard]] bool ActionPressed(InputAction action) const;
    [[nodiscard]] bool ActionDown(InputAction action) const;
    [[nodiscard]] bool ActionPressedWithoutKeyboard(InputAction action) const;
    // Pressed by a key, gamepad button or injection, not by a mouse button's
    // default action (the UI already receives that press as a click).
    [[nodiscard]] bool ActionPressedWithoutPointer(InputAction action) const;
    [[nodiscard]] bool ActionPressedWithoutPointer(std::string_view action) const;
    // Deterministic automation seam used by Player E2E and input conformance.
    void InjectAction(InputAction action);
    void InjectKeyPress(int scancode, bool held = false);
    // Typed text this frame, as the platform's text input (and an IME's
    // committed composition) delivers it to a focused text field.
    void InjectText(std::string_view text);
    // A primary press and release at a logical point within this frame, as
    // a touch tap arrives: the UI hit-tests it, then the game sees what the
    // UI did not consume.
    void InjectTap(float x, float y);
    // A secondary (right) click at a logical point within this frame.
    void InjectSecondaryClick(float x, float y);

    // String actions are intentionally open-ended. Built-in action names use
    // the same kebab-case spelling as the scripting surface ("accept",
    // "navigate-up", ...). Registering a built-in is harmless and idempotent.
    [[nodiscard]] bool RegisterAction(std::string action);
    [[nodiscard]] bool HasAction(std::string_view action) const;
    [[nodiscard]] bool UnregisterAction(std::string_view action);
    [[nodiscard]] bool ClearBindings(std::string_view action);
    // Clears keyboard keys only, retaining this action's context, wheel and gamepad.
    [[nodiscard]] bool ClearKeyboardBindings(std::string_view action);
    [[nodiscard]] bool BindKey(std::string_view action, int scancode);
    [[nodiscard]] bool BindGamepadButton(std::string_view action, int button);
    // Wheel gestures are transient actions. Threshold is accumulated within
    // one frame; zero means any nonzero delta in the chosen direction.
    [[nodiscard]] bool SetWheelBinding(std::string_view action,
                                       WheelDirection direction,
                                       float threshold = 0.0f);
    [[nodiscard]] std::optional<WheelBinding> GetWheelBinding(
        std::string_view action) const;
    [[nodiscard]] WheelBindingMap CaptureWheelBindings() const;
    [[nodiscard]] bool RestoreWheelBindings(const WheelBindingMap& bindings);
    // Host-authored wheel defaults survive user rebinds and are restored by Reset.
    // This does not alter the current binding until the host applies it.
    [[nodiscard]] bool SetDefaultWheelBinding(std::string_view action,
                                              WheelDirection direction,
                                              float threshold = 0.0f);
    void ResetWheelBindings();
    // Named actions default to the global context. The host selects a base
    // context; scripts may push temporary overlays for nested screens.
    [[nodiscard]] bool SetActionContext(std::string_view action,
                                        std::string context);
    [[nodiscard]] bool SetBaseContext(std::string context);
    [[nodiscard]] bool PushContext(std::string context);
    [[nodiscard]] bool PopContext();
    [[nodiscard]] std::vector<std::string> ActiveContexts() const;
    [[nodiscard]] static std::optional<int> KeyCode(std::string_view name);
    [[nodiscard]] static std::string KeyName(int scancode);
    [[nodiscard]] std::vector<int> KeyBindings(std::string_view action) const;
    // Host-authored defaults survive user rebinds and are restored by Reset.
    // This does not alter the current binding until the host applies it.
    [[nodiscard]] bool SetDefaultKeyboardBindings(std::string_view action,
                                                   const std::vector<int>& keys);
    // Atomically replaces keyboard bindings only; gamepad bindings are kept.
    // Existing shared defaults remain valid, but a new collision is reported
    // unless the caller explicitly allows it.
    [[nodiscard]] KeyRebindResult RebindKey(std::string_view action,
                                            int scancode,
                                            bool allowConflict = false);
    // Atomically adds one keyboard key while retaining the action's other
    // keys and device bindings. The persisted map supports at most 32 keys.
    [[nodiscard]] KeyRebindResult AddKeyBinding(std::string_view action,
                                                int scancode,
                                                bool allowConflict = false);
    // Atomically replaces one existing keyboard key at its current position.
    // Other keys, gamepad and wheel bindings are preserved.
    [[nodiscard]] KeyRebindResult ReplaceKeyBinding(
        std::string_view action, int oldScancode, int newScancode,
        bool allowConflict = false);
    // Removes only one keyboard key, retaining this action's other keys and
    // its gamepad and wheel bindings. Returns false when the key is absent.
    [[nodiscard]] bool RemoveKeyBinding(std::string_view action, int scancode);
    // One-shot physical keyboard capture for rebind UIs. The captured key is
    // suppressed from normal actions and text input, then remains available
    // until taken or cancelled. Escape is reported like any other key; the
    // author decides whether it cancels or becomes a binding.
    [[nodiscard]] bool BeginKeyCapture();
    [[nodiscard]] bool KeyCaptureActive() const { return m_keyCaptureActive; }
    [[nodiscard]] std::optional<int> TakeCapturedKey();
    void CancelKeyCapture();
    // One-shot physical wheel capture for settings UIs. Captured motion does
    // not emit a scroll/action event or reach the existing wheel binding.
    [[nodiscard]] bool BeginWheelCapture();
    [[nodiscard]] bool WheelCaptureActive() const { return m_wheelCaptureActive; }
    [[nodiscard]] std::optional<WheelDirection> TakeCapturedWheel();
    void CancelWheelCapture();
    [[nodiscard]] KeyboardBindingMap CaptureKeyboardBindings() const;
    // Validates the entire map before applying it. Actions registered later
    // receive their saved keys when RegisterAction is called.
    [[nodiscard]] bool RestoreKeyboardBindings(const KeyboardBindingMap& bindings);
    // Replace both saved device maps as one transaction. Missing overrides
    // restore the host-authored defaults; invalid data changes neither map.
    [[nodiscard]] bool RestoreUserBindings(const KeyboardBindingMap& keyboard,
                                           const WheelBindingMap& wheel);
    void ResetKeyboardBindings();
    [[nodiscard]] bool ActionPressed(std::string_view action) const;
    [[nodiscard]] bool ActionDown(std::string_view action) const;
    [[nodiscard]] bool InjectAction(std::string_view action);
    [[nodiscard]] static std::string_view ActionName(InputAction action);

    // The span is immutable and remains valid until Process(), NewFrame(), or
    // Inject*() is called. Event ids are process-lifetime monotonic and never
    // reused, including across frame boundaries.
    [[nodiscard]] std::span<const InputEvent> FrameEvents() const {
        return m_events;
    }
    [[nodiscard]] std::uint64_t FrameSequence() const { return m_frameSequence; }

    // Consumption controls propagation between extension/UI listeners.
    // Default suppression is separate: a listener may continue propagation
    // while asking the host not to perform its stock action.
    [[nodiscard]] bool ConsumeEvent(std::uint64_t eventId);
    [[nodiscard]] bool SuppressDefault(std::uint64_t eventId);
    [[nodiscard]] bool EventConsumed(std::uint64_t eventId) const;
    [[nodiscard]] bool DefaultSuppressed(std::uint64_t eventId) const;

    [[nodiscard]] float MouseX() const { return m_mouseX; }
    [[nodiscard]] float MouseY() const { return m_mouseY; }
    [[nodiscard]] float WheelY() const {
        return m_suppressWheel ? 0.0f : m_wheelY;
    }
    [[nodiscard]] const std::string& TextInput() const {
        if (m_suppressText) {
            static const std::string empty;
            return empty;
        }
        return m_textInput;
    }
    [[nodiscard]] const std::set<int>& PressedKeys() const { return m_keysPressed; }

    [[nodiscard]] bool LeftClick() const {
        return m_leftClick && !m_suppressLeftPointer;
    }
    [[nodiscard]] bool LeftReleased() const {
        return m_leftReleased && !m_suppressLeftPointer;
    }
    [[nodiscard]] bool RightClick() const {
        return m_rightClick && !m_suppressRightPointer;
    }
    [[nodiscard]] bool LeftDown() const {
        return m_leftDown && !m_suppressLeftPointer;
    }
    [[nodiscard]] bool RightDown() const {
        return m_rightDown && !m_suppressRightPointer;
    }

    [[nodiscard]] bool QuitRequested() const { return m_quit; }

    [[nodiscard]] bool KeyPressed(int scancode) const {
        return m_keysPressed.count(scancode) != 0 &&
               !m_suppressedKeys.contains(scancode);
    }
    [[nodiscard]] bool KeyDown(int scancode) const {
        return m_keysDown.count(scancode) != 0 &&
               !m_suppressedKeys.contains(scancode);
    }

    void InjectFrame(float mouseX, float mouseY, bool leftClick);

    // Touch interaction profile. Under Auto and On, fingers are recognized as
    // gestures: tap = primary click (advance / activate), long press =
    // toggle-ui, two-finger tap = menu, swipe up = backlog, and a moving
    // finger drives the pointer like a held mouse button. Off keeps the
    // first finger as a plain pointer. Mouse, keyboard and gamepad behave
    // the same under every profile.
    void SetTouchProfile(TouchProfile profile);
    [[nodiscard]] TouchProfile GetTouchProfile() const { return m_touchProfile; }
    // Whether UIs should show touch-friendly variants (UI data
    // platform.touch): always under On, never under Off, and under Auto
    // whenever the last pointer input came from a finger.
    [[nodiscard]] bool TouchActive() const;
    // TouchActive() when it differs from the value last returned here; the
    // first call always reports.
    [[nodiscard]] std::optional<bool> TakeTouchActiveChange();
    // Maps SDL's normalized finger position (0..1 in the window) to pointer
    // coordinates. Without a mapper, fingers use window pixels.
    using TouchCoordinateMapper =
        std::function<bool(float normalizedX, float normalizedY, float& x, float& y)>;
    void SetTouchCoordinateMapper(TouchCoordinateMapper mapper) {
        m_touchMapper = std::move(mapper);
    }
    // Fires time-based gestures such as long press. The Runtime calls this
    // once per frame after pumping events, with SDL_GetTicksNS().
    void UpdateTouch(std::uint64_t nowNs);

private:
    static constexpr std::size_t kActionCount =
        static_cast<std::size_t>(InputAction::Count);
    static constexpr std::size_t ActionIndex(InputAction action) {
        return static_cast<std::size_t>(action);
    }
    struct NamedBindings {
        std::set<int> keys;
        std::vector<int> keyOrder;
        std::set<int> gamepadButtons;
        std::string context = "global";
        WheelDirection wheelDirection = WheelDirection::None;
        float wheelThreshold = 0.0f;
    };
    enum class EventSourceKind : std::uint8_t {
        None,
        Key,
        GamepadButton,
        Pointer,
        Wheel,
        Gesture,
    };
    struct EventSource {
        EventSourceKind kind = EventSourceKind::None;
        int code = 0;
        PointerButton pointerButton = PointerButton::None;
    };

    [[nodiscard]] bool HasCurrentEvent(std::uint64_t eventId) const;
    [[nodiscard]] bool ActionActive(std::string_view action) const;
    [[nodiscard]] bool EventDefaultSuppressed(const InputEvent& event) const;
    // Two overloads instead of `EventSource source = {}`: Clang rejects a
    // default argument that needs a nested class's member initializers
    // inside the enclosing class definition (CWG 1397).
    [[nodiscard]] std::uint64_t AppendEvent(InputEvent event);
    [[nodiscard]] std::uint64_t AppendEvent(InputEvent event, EventSource source);
    void AppendActionEventsForKey(int scancode);
    void AppendActionEventsForGamepadButton(int button);
    void AppendPointerDefaultActions(PointerButton button,
                                     std::uint64_t sourceId);
    void AppendWheelActions(std::uint64_t sourceId);
    [[nodiscard]] std::pair<float, float> FingerPosition(float normalizedX,
                                                         float normalizedY,
                                                         std::uint32_t windowId) const;
    void ProcessGestureFinger(const SDL_Event& event);
    void ApplyGestures();
    void AppendGestureAction(std::string_view action);
    void AppendPrimaryPress(float x, float y, std::uint64_t pointerId);
    void AppendPrimaryRelease(float x, float y, std::uint64_t pointerId);
    void AppendSecondaryClick(float x, float y);
    std::set<int> m_keysPressed;
    bool m_keyCaptureActive = false;
    std::optional<int> m_capturedKey;
    bool m_wheelCaptureActive = false;
    std::optional<WheelDirection> m_capturedWheel;
    std::set<int> m_keysDown;
    std::set<int> m_gamepadButtonsPressed;
    std::set<int> m_gamepadButtonsDown;
    std::array<std::set<int>,kActionCount> m_keyBindings;
    std::array<std::set<int>,kActionCount> m_gamepadBindings;
    std::set<InputAction> m_injectedActions;
    std::map<std::string,NamedBindings,std::less<>> m_namedBindings;
    std::string m_baseContext = "global";
    std::vector<std::string> m_contextStack;
    KeyboardBindingMap m_pendingKeyBindings;
    WheelBindingMap m_pendingWheelBindings;
    KeyboardBindingMap m_defaultKeyboardBindings;
    WheelBindingMap m_defaultWheelBindings;
    std::set<std::string,std::less<>> m_injectedNamedActions;
    std::vector<InputEvent> m_events;
    std::unordered_set<std::uint64_t> m_consumedEvents;
    std::unordered_set<std::uint64_t> m_suppressedDefaults;
    std::unordered_map<std::uint64_t,EventSource> m_eventSources;
    std::set<int> m_suppressedKeys;
    std::set<int> m_suppressedGamepadButtons;
    std::uint64_t m_nextEventId = 1;
    std::uint64_t m_frameSequence = 0;
    float m_mouseX = -1000.0f;
    float m_mouseY = -1000.0f;
    float m_wheelY = 0.0f;
    float m_wheelUp = 0.0f;
    float m_wheelDown = 0.0f;
    std::set<std::string, std::less<>> m_wheelTriggeredActions;
    bool m_leftDown = false;
    bool m_rightDown = false;
    bool m_leftClick = false;
    bool m_leftReleased = false;
    bool m_rightClick = false;
    bool m_quit = false;
    bool m_suppressLeftPointer = false;
    bool m_suppressRightPointer = false;
    bool m_suppressWheel = false;
    bool m_suppressText = false;
    std::optional<std::uint64_t> m_primaryFinger;
    std::string m_textInput;
    TouchProfile m_touchProfile = TouchProfile::Auto;
    TouchGestureRecognizer m_gestures;
    TouchCoordinateMapper m_touchMapper;
    bool m_lastPointerWasTouch = false;
    std::optional<bool> m_reportedTouch;
};

}
