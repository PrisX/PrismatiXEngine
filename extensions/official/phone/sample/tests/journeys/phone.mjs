// Phone sample: lines become messages after a typing indicator, narration
// stays beside the phone, a choice is offered as replies whose number goes
// into a variable, a group thread names its senders, and the history is
// exactly the line's after rollback, after loading a save and in a new game.
export const timeoutMs = 240_000;

export default async function phone(px) {
  const shot = (name) => px.screenshot(`phone-${name}.png`);
  const expect = (condition, message, value) => {
    if (!condition) throw new Error(`${message}: ${JSON.stringify(value)}`);
  };
  const messages = async () => (await px.uiData("ext.phone.messages")) ?? [];
  const kinds = async () => (await messages()).map((item) => item.outgoing ? "out" : "in").join(",");
  // The thread as it settles: a few frames for the extension to publish.
  const settled = async (expected) => {
    for (let tries = 0; tries < 30; tries += 1) {
      if (await kinds() === expected) return expected;
      await px.waitFor({frames: 4});
    }
    return kinds();
  };
  // To a line, once it is shown in full: a contact's line is a message only
  // then (before, the typing indicator), however slowly the runner draws.
  const advanceTo = async (condition) => {
    await px.advanceUntil(condition, {timeoutMs: 30_000, maxLines: 12});
    await px.waitUntil((state) => state.dialogue.finished || !state.dialogue.active, {timeoutMs: 20_000});
    await px.waitFor({frames: 6});
  };

  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 60_000});
  await px.action("game.start");
  await px.waitFor({appState: "game", textContains: "晚上九點多"}, {timeoutMs: 30_000});
  // Slow text, so the typing indicator can be seen while a message arrives.
  const speed = await px.setting("textSpeedMs");
  await px.setting("textSpeedMs", 120);
  await px.advance();
  await px.waitFor({modal: "phone"}, {timeoutMs: 20_000});
  await px.waitFor({frames: 8});
  const typing = (await px.uiData("ext.phone.typing")) ?? [];
  expect(typing.length === 1, "a contact's line arrives as the typing indicator", typing);
  await shot("typing");
  await px.setting("textSpeedMs", speed);
  await px.waitUntil((state) => state.dialogue.finished, {timeoutMs: 10_000});
  await px.waitFor({frames: 10});
  expect((await messages()).length === 1 && (await px.uiData("ext.phone.typing"))?.length === 0,
    "then as a message", await messages());
  expect(await px.uiData("ext.phone.name") === "白音", "the thread is 白音's", await px.uiData("ext.phone.name"));

  await advanceTo({textContains: "從窗戶看到了"});
  expect(await settled("in,in,out") === "in,in,out", "the player's own line is sent", await messages());
  expect((await messages())[2].time === "21:40" && (await messages())[2].readMark === "已讀",
    "sent with its time and read mark", (await messages())[2]);
  await advanceTo({textContains: "看著螢幕"});
  expect(await px.uiData("ext.phone.hasCaption") === true && await settled("in,in,out") === "in,in,out",
    "narration is beside the phone, not in the thread", await px.uiData("ext.phone.caption"));
  await shot("zh-TW");
  await px.save(4);

  // Rollback: the thread is what it was at that line, twice back and forward again.
  await px.input("rollback");
  await px.waitFor({textContains: "從窗戶看到了"}, {timeoutMs: 20_000});
  await px.waitFor({frames: 10});
  expect(await settled("in,in,out") === "in,in,out", "rolled back to the sent line", await messages());
  await px.input("rollback");
  await px.waitFor({textContains: "月亮好漂亮"}, {timeoutMs: 20_000});
  await px.waitFor({frames: 10});
  expect(await settled("in,in") === "in,in", "one more line back, the sent message is gone", await messages());
  await advanceTo({textContains: "看著螢幕"});
  expect(await settled("in,in,out") === "in,in,out", "forward again without doubles", await messages());

  // The choice is offered as replies.
  await advanceTo({choices: 2});
  await px.waitFor({frames: 10});
  const replies = (await px.uiData("ext.phone.replies")) ?? [];
  expect(replies.length === 2 && replies[0].text === "好啊，現在就出門", "the options are the replies", replies);
  await shot("replies-zh-TW");
  for (const language of ["ja", "en"]) {
    await px.setting("language", language);
    await px.waitFor({frames: 30});
    await shot(`replies-${language}`);
  }
  expect(await px.uiData("ext.phone.status") === "Online", "the phone's words follow the language",
    await px.uiData("ext.phone.status"));
  await px.setting("language", "zh-TW");
  await px.waitFor({frames: 20});
  // Keyboard and gamepad: focus the first reply and send it.
  await px.input("navigate-down");
  await px.waitFor({frames: 10});
  await shot("reply-focus");
  await px.input("accept");
  await px.waitFor({textContains: "坡道下等你", }, {timeoutMs: 20_000});
  // Her answer types out behind the typing indicator first (slowly on a
  // software-rendered CI runner): it is a message once the line is shown.
  await px.waitUntil((state) => state.dialogue.finished, {timeoutMs: 20_000});
  expect(await settled("in,in,out,in,out,in") === "in,in,out,in,out,in", "her answer arrives after the reply",
    await messages());
  expect(await px.variable("回覆") === 1, "the reply's number is in the variable", await px.variable("回覆"));
  const afterReply = await messages();
  expect(afterReply.at(-2)?.outgoing && afterReply.at(-2)?.text === "好啊，現在就出門" && afterReply.at(-1)?.incoming,
    "the reply is sent before her answer", afterReply);

  // A group thread names who sent each message.
  await advanceTo({textContains: "我也去"});
  expect(await px.uiData("ext.phone.name") === "天文社", "the group thread", await px.uiData("ext.phone.name"));
  const group = await messages();
  expect(group.length === 3 && group[0].showSender && group[0].sender === "小春" && group[1].sender === "白音",
    "senders are named", group);
  await shot("group");
  await advanceTo({textContains: "畫面暗了下來"});
  expect(!((await px.state()).modals ?? []).includes("phone"), "the phone is put away", (await px.state()).modals);

  // The save from before the reply: its history, and the other reply this time.
  await px.load(4);
  await px.waitFor({modal: "phone", textContains: "看著螢幕"}, {timeoutMs: 20_000});
  await px.waitFor({frames: 10});
  expect(await settled("in,in,out") === "in,in,out", "the save's history comes back", await messages());
  await advanceTo({choices: 2});
  await px.waitFor({frames: 10});
  const second = (await px.controls("Reply")).find((control) => control.text === "今天有點晚了……" && control.rect);
  expect(second, "the second reply is on screen", await px.controls("Reply"));
  await px.tap(second.rect.x + second.rect.width / 2, second.rect.y + second.rect.height / 2);
  await px.waitFor({textContains: "下次吧"}, {timeoutMs: 20_000});
  expect(await px.variable("回覆") === 2, "the second reply's number", await px.variable("回覆"));

  // A new game starts with an empty phone.
  await px.action("title.open");
  await px.waitFor({frames: 10});
  if ((await px.state()).dialog) await px.action("dialog.accept");
  await px.waitFor({appState: "title", scriptIdle: true}, {timeoutMs: 30_000});
  await px.action("game.start");
  await px.waitFor({appState: "game", textContains: "晚上九點多"}, {timeoutMs: 30_000});
  await advanceTo({textContains: "還醒著嗎"});
  await px.advance();
  await px.waitFor({frames: 10});
  expect((await messages()).length === 1, "a new game's thread starts empty", await messages());
}
