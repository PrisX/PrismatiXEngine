# Phone messages (`prisx/phone`)

A chat app on the player's phone, written as ordinary Story lines. While the
phone is out, a contact's lines arrive as message bubbles after a typing
indicator, the player's own lines and the replies they pick are sent, each
with its time and read mark, and narration stays beside the phone. A
`[choice]` is offered as replies and can store which one was picked in a
Story variable. Each thread keeps its history in saves; rollback, loading
and a new game give back exactly the messages of that moment.

```sh
prismatix extension add prisx/phone
```

PrismatiX Studio installs it from Extensions > Explore (手機訊息).

## How it works

The contacts are one file, `Content/Phone/phone.json`
(`prismatix extension data --init` writes an empty one). The build ships
its folder with the game.

- `[phone.open thread=shirone time=21:40]` takes the phone out at a
  thread (a contact or a group) and sets its clock. Until `[phone.close]`:
  - a line by a member of the thread (its speaker is one of the contact's
    names) is a received message; while its text is still appearing, the
    thread shows the typing indicator instead, so the player's text speed
    is the typing speed;
  - a line by the player (a name in `me.speakers`) is a sent message;
  - any other line (narration, someone in the room) is shown beside the
    phone, not in the thread;
  - a `[choice]` is offered as reply buttons at the bottom of the phone;
    the picked reply is sent.
- `[phone.time time=21:42]` sets the time the next messages carry.
- `[phone.reply var=返事]` before a choice stores the picked reply's number
  (1, 2, ...) in the variable `返事`, for `[if 返事 == 1]` after it.
- `[phone.open thread=club]` while the phone is out switches threads.

The lines stay lines: they have voices, appear in the backlog, are skipped
and read by auto mode, and roll back one at a time. The phone is a story
overlay (`ctx.ui.defineOverlay`): it takes the HUD's place while the Story
goes on beneath it, so a click, Enter or a gamepad's A advances the Story as
on the HUD, the menus and the backlog open as usual, and a right click
hides the phone as it hides the HUD. At a choice, the arrow keys, the stick
or D-pad and Tab move between the replies; Enter or A sends one.

Each thread's messages (at most 300) are saved state of the pack: a save
holds the history it was made with, and rollback goes back message by
message with the lines.

## Worked example

`Content/Phone/phone.json`:

```json
{
  "format": "PrismatiXPhone",
  "me": {"speakers": ["我", "Me"]},
  "contacts": [
    {"id": "shirone", "name": {"zh-TW": "白音", "ja": "白音", "en": "Shirone"},
      "status": {"zh-TW": "線上", "ja": "オンライン", "en": "Online"}},
    {"id": "koharu", "name": {"zh-TW": "小春", "ja": "小春", "en": "Koharu"}}
  ],
  "groups": [
    {"id": "club", "name": {"zh-TW": "天文社", "ja": "天文部", "en": "Astronomy Club"},
      "members": ["shirone", "koharu"]}
  ]
}
```

A contact's messages are the lines whose speaker is one of its
`speakers`; without `speakers`, its `name` in every language. In a group
thread each message is headed by its sender's name.

The scene:

```pxstory
[var 回覆=0]
晚上九點多，口袋裡的手機震了一下。
[phone.open thread=shirone time=21:40]
@白音 還醒著嗎？
@白音 今晚的月亮好漂亮，是蒼月喔。
@我 真的耶，我也從窗戶看到了。
[phone.time time=21:42]
看著螢幕，不知道下一句該怎麼回。
@白音 要不要一起去星見坂看看？
[phone.reply var=回覆]
[choice]
- 好啊，現在就出門
- 今天有點晚了……
[endchoice]
[if 回覆 == 1]
@白音 那我在坡道下等你！
[else]
@白音 好吧，那下次吧。晚安。
[endif]
[phone.open thread=club time=22:05]
@小春 明天的觀星會，有人要來嗎～
@白音 我會去！
@我 我也去。
[phone.close]
手機的畫面暗了下來。
```

The pack's sample (`extensions/official/phone/sample/`) plays this scene
with a journey that checks the typing indicator, the sent and received
messages, the caption, rollback, the replies in zh-TW, ja and en, the
keyboard, the variable, the group thread, loading a save and a new game.

## The screen

The phone screen is the route `phone`. To restyle it, copy
`Extensions/prisx/phone/ui/phone.pxui` into your project (or write your
own TSX) and name it in `prismatix.json`:
`"uiEntryPoints": {"phone": "Content/UI/Phone.tsx"}`. Keep every control
that is not a button at `mouseFilter="Ignore"`, so clicks reach the Story.
The pack publishes, under `ext.phone`:

| Path | |
|---|---|
| `ext.phone.name`, `ext.phone.initial`, `ext.phone.status`, `ext.phone.clock` | the thread's header and the status bar |
| `ext.phone.messages` | the newest messages that fit, laid out: `key`, `text` (broken into lines), `incoming`, `outgoing`, `time`, `readMark`, `sender`, `showSender`, `rect` |
| `ext.phone.typing` | the typing indicator (none or one item): `rect`, `dots` |
| `ext.phone.replies`, `ext.phone.hasReplies`, `ext.phone.noReplies`, `ext.phone.replyHeadingItems` | the replies: `key` (for `{id: "phone.answer", arguments: {index: "$key"}}`), `text`, `enabled`, `reason`, `rect` |
| `ext.phone.caption`, `ext.phone.captionName`, `ext.phone.hasCaption`, `ext.phone.hasCaptionName` | a line that is no message |
| `ext.phone.composer` | the composer's hint in the player's language |

`rect`s are in the game's pixels for a screen designed at 1920 × 1080, the
messages' relative to the phone's screen (`PhoneScreen`, at 714, 38).

## Commands and Actions

| Command | | Parameters |
|---|---|---|
| `[phone.open thread=… time=…]` | 開啟手機聊天 / 打开手机聊天 / スマホのトークを開く / Open phone chat | `thread`; `time` (optional) |
| `[phone.close]` | 收起手機 / 收起手机 / スマホをしまう / Close phone | |
| `[phone.time time=…]` | 手機時間 / 手机时间 / スマホの時刻 / Phone time | `time` |
| `[phone.reply var=…]` | 記錄回覆 / 记录回复 / 返信を記録 / Store reply | `var` |

| Action | |
|---|---|
| `phone.answer` | the reply buttons: picks the option `index` of the choice |
