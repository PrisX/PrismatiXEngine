// The engine's sample extension: [note.show text=...] shows a note over the
// game until the player closes it. Small on purpose: a command, a screen,
// a word in four languages and a value the screen binds, enough for the
// repository's tests to pack it, install the package into a new game and
// play it. The official packs are in https://github.com/PrisX/prismatix-extensions.
import {createPrismatiXContext, defineCommand} from "@prisx/prismatix-runtime";

const ctx = createPrismatiXContext();

defineCommand("note.show", ({text}) => {
  ctx.ui.setData("ext.note.text", text);
  ctx.ui.setData("ext.note.closeText", ctx.ui.text("ext.note.close"));
  ctx.ui.showModal("note", {preset: "fade", durationSeconds: 0.2});
});

ctx.settings.observe(() => ctx.ui.setData("ext.note.closeText", ctx.ui.text("ext.note.close")));
