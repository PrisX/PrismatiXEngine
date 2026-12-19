// Note sample: the command shows its screen with the text it was given, the
// close button speaks the player's language, and closing it goes back to
// the Story.
export const timeoutMs = 120_000;

export default async function note(px) {
  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 60_000});
  await px.action("game.start");
  await px.waitFor({appState: "game", textContains: "便條", idle: true}, {timeoutMs: 30_000});
  await px.advance();
  await px.waitFor({modal: "note"}, {timeoutMs: 20_000});
  await px.waitFor({frames: 20});
  const text = await px.uiData("ext.note.text");
  if (text !== "放學後在屋頂等你。") throw new Error(`the note shows the command's text: ${JSON.stringify(text)}`);
  await px.screenshot("note-zh-TW.png");
  await px.setting("language", "en");
  await px.waitFor({frames: 10});
  const close = await px.uiData("ext.note.closeText");
  if (close !== "Close") throw new Error(`the close button follows the language: ${JSON.stringify(close)}`);
  await px.setting("language", "zh-TW");
  await px.click("Close");
  await px.waitFor({textContains: "是誰寫的", idle: true}, {timeoutMs: 20_000});
  const state = await px.state();
  if ((state.modals ?? []).includes("note")) throw new Error("the note closes with its button");
  await px.screenshot("note-closed.png");
}
