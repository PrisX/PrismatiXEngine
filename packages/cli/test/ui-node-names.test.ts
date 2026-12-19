import assert from "node:assert/strict";
import test from "node:test";

import {withUiNodeNames} from "../src/project/jsx.js";

// A UI check that names a node by its id says which element: its name in the
// message, and for a TSX screen the element's line; details keep the id.
test("a UI diagnostic about a node names the element and points at its TSX line", () => {
  const id = "ec73e35e-ad2d-559b-971c-0b2e0936ca78";
  const documents = {"Content/UI/Corner.pxui": {nodes: [{id: "root", name: "Root"}, {id, name: "Gold"}]},
    "Content/UI/Menu.pxui": {nodes: [{id, name: "Start"}]}};
  const span = {path: "Content/UI/Corner.tsx", start: {line: 7, column: 5, offset: 120}, end: {line: 7, column: 40, offset: 155}};
  const spans = new Map([["Content/UI/Corner.pxui", new Map([[1, span]])]]);
  const [tsx, studio, other] = withUiNodeNames([
    {severity: "error", code: "PXSDKSEM1320", message: "UI property bogus is not writable",
      path: "Content/UI/Corner.pxui", details: `${id}.bogus`},
    {severity: "error", code: "PXSDKSEM1321", message: "UI property nonsense is not bindable",
      path: "Content/UI/Menu.pxui", details: `${id}.nonsense`},
    {severity: "error", code: "PXBUILD1100", message: "No data", path: "Story/main.pxstory", details: id},
  ], documents, spans);
  assert.deepEqual([tsx!.message, tsx!.span, tsx!.details],
    ['UI property bogus is not writable ("Gold")', span, `${id}.bogus`]);
  assert.deepEqual([studio!.message, studio!.span], ['UI property nonsense is not bindable ("Start")', undefined],
    "a screen made in the Studio: the element's name");
  assert.equal(other!.message, "No data", "only UI documents' nodes");
});
