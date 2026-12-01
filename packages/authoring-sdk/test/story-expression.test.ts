import assert from "node:assert/strict";
import test from "node:test";

import {parseStoryExpression} from "../src/story-expression.js";
import type {GameVariable} from "../src/types.js";

const variables: readonly GameVariable[] = [
  {name: "affection", type: "integer", default: 0, scope: "profile"},
  {name: "route", type: "string", default: "common", scope: "session"},
  {name: "unlocked", type: "boolean", default: false, scope: "profile"},
];

test("Story expressions lower precedence and parentheses to typed runtime AST", () => {
  const parsed = parseStoryExpression(
    '(affection + 2 >= 5 && route == "rin") || unlocked',
    variables,
  );
  assert.equal(parsed.error, undefined);
  assert.deepEqual(JSON.parse(parsed.encoded!), {
    kind: "binary",
    op: "or",
    left: {
      kind: "binary",
      op: "and",
      left: {
        kind: "binary",
        op: "greater-equal",
        left: {
          kind: "binary",
          op: "add",
          left: {kind: "variable", name: "affection"},
          right: {kind: "literal", value: 2},
        },
        right: {kind: "literal", value: 5},
      },
      right: {
        kind: "binary",
        op: "equal",
        left: {kind: "variable", name: "route"},
        right: {kind: "literal", value: "rin"},
      },
    },
    right: {kind: "variable", name: "unlocked"},
  });
});

test("Story expressions read a bare word as a variable, never as text (L4)", () => {
  assert.equal(parseStoryExpression("route == rin", variables).error, "Unknown game variable 'rin'");
  const parsed = parseStoryExpression("route == \"rin\"", variables);
  assert.equal(parsed.error, undefined);
  assert.deepEqual(JSON.parse(parsed.encoded!), {
    kind: "binary",
    op: "equal",
    left: {kind: "variable", name: "route"},
    right: {kind: "literal", value: "rin"},
  });
});

test("Story expressions fail during authoring for invalid variables, syntax, and types", () => {
  assert.match(parseStoryExpression("missing > 1", variables).error ?? "", /Unknown game variable/u);
  assert.match(parseStoryExpression("affection && unlocked", variables).error ?? "", /boolean operands/u);
  assert.match(parseStoryExpression("(unlocked", variables).error ?? "", /Expected '\)'/u);
  assert.match(parseStoryExpression("route + 1 == 2", variables).error ?? "", /numeric operands/u);
});

test("function calls encode as call nodes with their arguments in order", () => {
  const parsed = parseStoryExpression("chance(25) || random(1, affection + 1) > max(2, 3, 4)", variables);
  assert.equal(parsed.error, undefined);
  const encoded = JSON.parse(parsed.encoded!);
  assert.deepEqual(encoded.left, {kind: "call", name: "chance", arguments: [{kind: "literal", value: 25}]});
  assert.deepEqual(encoded.right.left.arguments[1], {kind: "binary", op: "add",
    left: {kind: "variable", name: "affection"}, right: {kind: "literal", value: 1}});
  assert.equal(encoded.right.right.arguments.length, 3);
  // A $-prefixed name before parentheses is not a call.
  assert.match(parseStoryExpression("$random(1, 2)", variables).error!, /Unexpected/u);
});
