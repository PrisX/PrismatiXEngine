// Loaded before every test file (package.json: node --import). A test that
// starts a native tool (the PreviewHost of a source checkout's build, a Player
// or a QA Player) must not open a window or touch the GPU: SDL's dummy video
// and audio drivers, the software renderer and no SDL_GPU device, unless the
// caller already chose drivers (CI under Xvfb, for example).
const headless: Record<string, string> = {
  SDL_VIDEO_DRIVER: "dummy",
  SDL_RENDER_DRIVER: "software",
  SDL_AUDIO_DRIVER: "dummy",
  SDL_GPU_DRIVER: "none",
};
for (const [name, value] of Object.entries(headless)) process.env[name] ??= value;
