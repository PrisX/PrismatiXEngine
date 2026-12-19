// TIPS sample: entries unlock with a notice, profiles grow, the TIPS screen
// lists both in zh-TW, ja and en with unread marks and keyboard focus, the
// quick menu's TIPS button is reached with the keyboard and d-pad, a
// [link=tips:…] opens its entry, and the unlocks belong to the player:
// rollback, loading an older save and a new game keep them.
export const timeoutMs = 240_000;

export default async function tips(px) {
  const shot = (name) => px.screenshot(`tips-${name}.png`);
  const expect = (condition, message, value) => {
    if (!condition) throw new Error(`${message}: ${JSON.stringify(value)}`);
  };
  const category = async (key) => ((await px.uiData("ext.tips.categories")) ?? []).find((item) => item.key === key);
  const tap = async (prefix, text) => {
    const control = (await px.controls(prefix)).find((item) => item.text === text && item.visible && item.rect);
    expect(control, `no visible ${prefix} reading ${text}`, await px.controls(prefix));
    await px.tap(control.rect.x + control.rect.width / 2, control.rect.y + control.rect.height / 2);
    await px.waitFor({frames: 12});
  };
  const advanceTo = async (text) => {
    await px.advanceUntil({textContains: text}, {timeoutMs: 30_000, maxLines: 12});
    await px.waitFor({frames: 4});
  };

  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 60_000});
  await px.action("game.start");
  await px.waitFor({appState: "game", textContains: "歡迎光臨"}, {timeoutMs: 30_000});
  expect((await category("people"))?.count === "1 / 2", "白音's page opened with the scene", await category("people"));

  // 月燈, 蒼月 and 星見坂 unlock; the HUD says so where chapter titles appear.
  await advanceTo("今晚是");
  const notice = await px.uiData("notice.text");
  expect(typeof notice === "string" && notice.includes("蒼月"), "the newest unlock is announced", notice);
  await shot("notice");
  expect((await category("places"))?.count === "1 / 2", "月燈 is unlocked", await category("places"));
  await px.save(2);

  // Rollback: the unlocks are the player's, not the line's.
  await px.input("rollback");
  await px.waitFor({textContains: "歡迎光臨"}, {timeoutMs: 20_000});
  expect((await category("terms"))?.count === "1 / 2", "蒼月 stays unlocked after rollback", await category("terms"));
  expect((await category("places"))?.count === "1 / 2", "and 月燈", await category("places"));

  await advanceTo("把剛烤好的瑪德蓮");
  expect(String(await px.uiData("notice.text")).includes("白音"), "a profile update is announced",
    await px.uiData("notice.text"));
  expect((await category("places"))?.count === "2 / 2", "星見坂 too", await category("places"));
  await advanceTo("我也要去");
  // [tips.open entry=蒼月]: the screen opens at the entry.
  await px.advanceUntil({modal: "tips"}, {timeoutMs: 20_000, maxLines: 4});
  await px.waitFor({frames: 40});
  expect(await px.uiData("ext.tips.title") === "蒼月" && await px.uiData("ext.tips.hasPicture") === true,
    "the screen shows 蒼月 with its picture", await px.uiData("ext.tips.title"));
  await shot("entry-zh-TW");
  for (const language of ["ja", "en"]) {
    await px.setting("language", language);
    await px.waitFor({frames: 30});
    await shot(`entry-${language}`);
  }
  expect(await px.uiData("ext.tips.title") === "Blue Moon", "the screen follows the language",
    await px.uiData("ext.tips.title"));
  await px.setting("language", "zh-TW");
  await px.waitFor({frames: 20});

  // The people: 小春 is new (NEW), 白音's page has grown by one fact.
  await tap("Category", "人物");
  const people = (await px.uiData("ext.tips.entries")) ?? [];
  expect(people.find((item) => item.key === "koharu")?.unread === true, "小春 is unread", people);
  await tap("Entry", "白音");
  const facts = (await px.uiData("ext.tips.facts")) ?? [];
  expect(facts.length === 3 && facts[0].known && facts[1].known && !facts[2].known,
    "白音: age and likes known, the secret not yet", facts);
  await shot("profile-zh-TW");
  await px.setting("language", "ja");
  await px.waitFor({frames: 30});
  await shot("profile-ja");
  await px.setting("language", "zh-TW");
  // Keyboard and gamepad: focus moves through the list.
  await px.input("navigate-down");
  await px.waitFor({frames: 12});
  await px.input("accept");
  await px.waitFor({frames: 20});
  expect(await px.uiData("ext.tips.title") === "小春", "the next entry is reached and opened with the keyboard",
    await px.uiData("ext.tips.title"));
  await shot("keyboard");
  await px.action("overlay.close");
  await px.waitFor({frames: 20});
  expect(!((await px.state()).modals ?? []).includes("tips"), "the screen closes", (await px.state()).modals);

  await advanceTo("白音望著月亮");
  // Loading the save from before: the secret stays revealed.
  await px.load(2);
  await px.waitFor({textContains: "今晚是"}, {timeoutMs: 20_000});
  // Keyboard and gamepad reach the TIPS button the slot put in the HUD's
  // quick menu: Tab moves focus along the HUD onto it, the d-pad's
  // navigate-right leaves it for the quick menu's next word and
  // navigate-left comes back, and accept opens the screen.
  const focused = async () => (await px.controls()).find((control) => control.focused)?.name;
  const visited = [];
  for (let presses = 0; presses < 40 && visited.at(-1) !== "TipsOpen"; presses++) {
    await px.key("Tab");
    await px.waitFor({frames: 3});
    visited.push(await focused());
  }
  expect(visited.at(-1) === "TipsOpen", "Tab reaches the TIPS button in the quick menu", visited);
  await px.input("navigate-right");
  await px.waitFor({frames: 3});
  const beside = await focused();
  expect(beside !== undefined && beside !== "TipsOpen", "navigate-right moves on to the next quick-menu word", beside);
  await px.input("navigate-left");
  await px.waitFor({frames: 3});
  expect(await focused() === "TipsOpen", "navigate-left comes back to TIPS", await focused());
  await shot("quick-menu-focus");
  await px.input("accept");
  await px.waitFor({modal: "tips"}, {timeoutMs: 10_000});
  await px.waitFor({frames: 20});
  await tap("Category", "人物");
  await tap("Entry", "白音");
  const after = (await px.uiData("ext.tips.facts")) ?? [];
  expect(after.length === 3 && after.every((fact) => fact.known), "a load keeps what the player has seen", after);
  await shot("profile-after-load");
  await px.action("overlay.close");
  await px.waitFor({frames: 20});

  // A new game: still unlocked, and the link opens the screen at its entry.
  await px.action("title.open");
  await px.waitFor({frames: 10});
  if ((await px.state()).dialog) await px.action("dialog.accept");
  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 30_000});
  await px.action("game.start");
  await px.waitFor({appState: "game", textContains: "歡迎光臨"}, {timeoutMs: 30_000});
  expect((await category("terms"))?.count === "1 / 2" && (await category("places"))?.count === "2 / 2",
    "a new game keeps the unlocks", await px.uiData("ext.tips.categories"));
}
