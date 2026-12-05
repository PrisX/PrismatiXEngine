// The story `create --empty` starts with, by the language of its locale.
// Importers recognize it, untouched, as a placeholder they may replace.

export const emptyStory: Readonly<Record<string, string>> = {
  zh: "; 在這裡寫故事。直接打字就是旁白，@名字 讓角色說話。\n*start\n故事從這裡開始。\n[end]\n",
  ja: "; ここに物語を書きます。そのまま書けば地の文、@名前 でキャラクターの台詞です。\n*start\n物語はここから始まる。\n[end]\n",
  en: "; Write the story here. Plain lines are narration; @name makes a character speak.\n*start\nThe story begins here.\n[end]\n",
};

/** Whether `text` (a `.pxstory`) is the untouched `create --empty` story, in any language. */
export function isEmptyStarterStory(text: string): boolean {
  const body = text.replace(/^﻿/u, "").replace(/\r\n/gu, "\n").split("\n")
    .filter((line) => !/^;\s*@prismatix-ids\b/u.test(line)).join("\n").trim();
  return Object.values(emptyStory).some((story) => story.trim() === body);
}
