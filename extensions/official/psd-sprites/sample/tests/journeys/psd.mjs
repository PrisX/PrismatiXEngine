// PSD import sample: 由紀 is made from Art/yuki.psd by `prismatix import
// psd`; her outfits and faces are layered portraits, [face] changes only the
// face, and the right one comes back after rollback and after a load.
export const timeoutMs = 180_000;

export default async function psd(px) {
  const shot = (name) => px.screenshot(`psd-${name}.png`);
  const expect = (condition, message, value) => {
    if (!condition) throw new Error(`${message}: ${JSON.stringify(value)}`);
  };
  const image = async () => {
    // The one character on stage.
    const actors = (await px.state()).stage?.actors ?? [];
    if (actors.length !== 1) throw new Error(`one character on stage: ${JSON.stringify(actors)}`);
    return actors[0].image ?? "";
  };
  const advanceTo = async (text) => {
    await px.advanceUntil({textContains: text}, {timeoutMs: 30_000, maxLines: 8});
    await px.waitFor({frames: 30});
  };

  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 60_000});
  await px.action("game.start");
  await px.waitFor({appState: "game", textContains: "早安"}, {timeoutMs: 30_000});
  await px.waitFor({frames: 40});
  await shot("school-normal");
  expect((await image()).endsWith("/school_normal.pxportrait"), "the PSD's default: school uniform, normal face", (await px.state()).stage);
  await advanceTo("放學後");
  expect((await image()).endsWith("/school_smile.pxportrait"), "[face yuki smile] keeps the uniform", await image());
  await shot("school-smile");
  await px.save(5);
  await advanceTo("這麼晚");
  expect((await image()).endsWith("/school_surprised.pxportrait"), "[face yuki surprised]", await image());
  await shot("school-surprised");
  // Rollback gives the face of that line back.
  await px.input("rollback");
  await px.waitFor({textContains: "放學後"}, {timeoutMs: 20_000});
  await px.waitFor({frames: 30});
  expect((await image()).endsWith("/school_smile.pxportrait"), "rollback brings the smile back", await image());
  await advanceTo("久等了");
  expect((await image()).endsWith("/casual_smile.pxportrait"), "the other outfit from the same PSD", await image());
  await shot("casual-smile");
  // A load shows the saved line's portrait.
  await px.load(5);
  await px.waitFor({textContains: "放學後"}, {timeoutMs: 20_000});
  await px.waitFor({frames: 30});
  expect((await image()).endsWith("/school_smile.pxportrait"), "the save's portrait comes back", await image());
}
