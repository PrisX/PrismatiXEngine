// Map select sample: the choice shows on the town map, the locked place
// says why, a gamepad/keyboard moves between places, the map follows the
// language, survives a save and load, and picking a place goes on there.
export const timeoutMs = 150_000;

export default async function map(px) {
  const shot = (name) => px.screenshot(`map-${name}.png`);
  const spots = async () => (await px.uiData("ext.map.spots")) ?? [];
  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 60_000});
  await px.action("game.start");
  await px.waitFor({appState: "game", textContains: "放學了", idle: true}, {timeoutMs: 30_000});
  await px.advance();
  await px.waitFor({modal: "map", choices: 4}, {timeoutMs: 20_000});
  await px.waitFor({frames: 40});
  const placed = await spots();
  if (placed.length !== 3) throw new Error(`expected 3 places on the map, got ${JSON.stringify(placed)}`);
  const locked = placed.find((spot) => spot.disabled);
  if (!locked || locked.reason !== "今天公休") throw new Error(`the shops should be locked with their reason: ${JSON.stringify(placed)}`);
  const others = (await px.uiData("ext.map.others")) ?? [];
  if (others.length !== 1 || others[0].text !== "直接回家") throw new Error(`the option without a place goes beside the map: ${JSON.stringify(others)}`);
  await shot("zh-TW");
  // Keyboard / gamepad: focus moves to a place, which shows its name.
  await px.input("navigate-right");
  await px.waitFor({frames: 20});
  await shot("focus");
  for (const language of ["ja", "en"]) {
    await px.setting("language", language);
    await px.waitFor({frames: 30});
    await shot(language);
  }
  const hint = await px.uiData("ext.map.hint");
  if (hint !== "Choose where to go") throw new Error(`the map's words follow the language: ${hint}`);
  await px.setting("language", "zh-TW");
  // A save at the map loads at the map.
  await px.save(3);
  await px.load(3);
  await px.waitFor({modal: "map", choices: 4}, {timeoutMs: 20_000});
  await px.waitFor({frames: 20});
  if ((await spots()).length !== 3) throw new Error("the map is back after loading");
  // Picking the school goes to the school.
  const school = (await spots()).find((spot) => spot.text === "學校");
  await px.action("choice.select", school.key);
  await px.waitFor({textContains: "回到教室", idle: true}, {timeoutMs: 20_000});
  const state = await px.state();
  if ((state.modals ?? []).includes("map")) throw new Error("the map closes once a place is picked");
  await shot("picked");
}
