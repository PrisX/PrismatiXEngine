// The cross-pack launch check (scripts/cross-pack-launch.mjs): a game packed
// on another system starts on its own system and reaches an idle title
// screen. Runs with `prismatix test` against the packed QA Player.
export const timeoutMs = 180_000;

export default async (px, context) => {
  const state = await px.waitFor({route: "title", idle: true}, {timeoutMs: 150_000});
  context.note(`title screen idle (${state.ui.screen})`);
  const frame = await px.screenshot("title.png");
  if (frame.sampledColors < 2) throw new Error("the title screen rendered a single flat color");
};
