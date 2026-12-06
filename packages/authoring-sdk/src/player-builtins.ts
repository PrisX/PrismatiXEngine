/**
 * Names the stock Player knows without a game declaring them, for editors and
 * checks to offer and accept instead of keeping their own copies. A test
 * keeps each list in step with the engine source it mirrors.
 *
 * The UI actions a button or an input action's `uiAction.command` can run
 * are `playerActions` (player-actions.ts).
 */

/**
 * Input actions the Player binds by default (`Input::ActionName` in
 * PrismatiXEngine/Engine/Platform/Input.cpp). A game's `inputActions` may
 * rebind them; other hosts may register more at runtime.
 */
export const builtInInputActions: readonly string[] = [
  "navigate-up", "navigate-down", "navigate-left", "navigate-right",
  "accept", "cancel", "focus-next", "focus-previous", "advance", "menu",
  "backlog", "toggle-auto", "toggle-skip", "toggle-ui", "quick-save",
  "quick-load", "save.open", "rollback", "pause",
];

/**
 * Routes the Player registers whatever screens a project declares
 * (`PlayerApp::RegisterRuntimeRoutes` in
 * PrismatiXEngine/Applications/Player/PlayerInit.cpp). A project's
 * `uiEntryPoints` add their own names to these.
 */
export const builtInPlayerRoutes: readonly string[] = [
  "title", "hud", "backlog", "save", "load", "gallery", "settings", "video", "licenses",
];
