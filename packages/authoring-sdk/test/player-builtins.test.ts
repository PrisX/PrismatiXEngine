import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import test from "node:test";

import {builtInInputActions, builtInPlayerRoutes, playerActions} from "../src/index.js";

async function engineSource(path: string): Promise<string | undefined> {
  try {
    return await readFile(new URL(`../../../../PrismatiXEngine/${path}`, import.meta.url), "utf8");
  } catch {
    return undefined;
  }
}

test("the SDK's built-in input actions are the ones the Player binds", async (t) => {
  const source = await engineSource("Engine/Platform/Input.cpp");
  if (source === undefined) return t.skip("engine sources are not beside this package");
  const body = source.slice(source.indexOf("std::string_view Input::ActionName("));
  const names = [...body.slice(0, body.indexOf("\n}\n")).matchAll(/case InputAction::\w+: return "([^"]+)";/gu)]
    .map((match) => match[1]!);
  assert.ok(names.length > 10);
  assert.deepEqual([...builtInInputActions], names);
});

test("the SDK's built-in routes are the ones the Player registers", async (t) => {
  const source = await engineSource("Applications/Player/PlayerInit.cpp");
  if (source === undefined) return t.skip("engine sources are not beside this package");
  const body = source.slice(source.indexOf("bool PlayerApp::RegisterRuntimeRoutes()"));
  const list = /for \(const std::string_view route :\s*\{([^}]*)\}\)/u.exec(body);
  assert.ok(list, "RegisterRuntimeRoutes lists its built-in routes");
  assert.deepEqual([...builtInPlayerRoutes], [...list[1]!.matchAll(/"([^"]+)"/gu)].map((match) => match[1]!));
});

test("the built-in names an editor offers are exported, each once", () => {
  for (const names of [builtInInputActions, builtInPlayerRoutes, Object.keys(playerActions)])
    assert.equal(new Set(names).size, names.length);
});
