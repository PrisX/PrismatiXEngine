// Every diagnostic code the SDK and the CLI can report (PXSTORY, PXBUILD,
// PXCLI) reaches an author with a hint that says what to type: read from the
// sources, so a new code without a hint fails here.
import assert from "node:assert/strict";
import {readdirSync, readFileSync} from "node:fs";
import test from "node:test";

import {diagnosticHints, holdsInternalName, parseStory, storyBracketLength} from "@prisx/prismatix-authoring-sdk";
import {cliDiagnosticHints, cliInformationCodes} from "../src/cli/diagnostic-hints.js";
import {catalogueHint, forAuthors} from "../src/cli/diagnostics.js";

const roots = [new URL("../../../authoring-sdk/src/", import.meta.url), new URL("../../src/", import.meta.url)];

/** Each code, with the source lines around every place that names it. */
function sourceCodes(): Map<string, string[]> {
  const codes = new Map<string, string[]>();
  const walk = (root: URL): void => {
    for (const entry of readdirSync(root, {withFileTypes: true})) {
      if (entry.isDirectory()) { walk(new URL(`${entry.name}/`, root)); continue; }
      // The catalogues list codes; they report none.
      if (!entry.name.endsWith(".ts") || entry.name === "diagnostic-hints.ts") continue;
      const lines = readFileSync(new URL(entry.name, root), "utf8").split("\n");
      lines.forEach((line, index) => {
        for (const match of line.matchAll(/"(PX(?:STORY|BUILD|CLI)\d{4})"/gu)) {
          const around = lines.slice(Math.max(0, index - 2), index + 3).join("\n");
          codes.set(match[1]!, [...codes.get(match[1]!) ?? [], `${entry.name}:${index + 1}\n${around}`]);
        }
      });
    }
  };
  for (const root of roots) walk(root);
  return codes;
}

/** The `[command ...]` lines a hint shows, without templates (<...>, ...). */
function shownStoryLines(hint: string): string[] {
  const lines: string[] = [];
  for (let index = hint.indexOf("["); index >= 0; index = hint.indexOf("[", index + 1)) {
    if (hint[index + 1] === "[" || hint[index - 1] === "[") continue;
    const length = storyBracketLength(hint, index);
    if (length === undefined) continue;
    const shown = hint.slice(index, index + length);
    if (/^\[\S/u.test(shown) && !/<|\.\.\.|…/u.test(shown)) lines.push(shown);
    index += length - 1;
  }
  return lines;
}

test("every PXSTORY, PXBUILD and PXCLI code has a hint, unless it only reports progress", () => {
  const codes = sourceCodes();
  assert.ok(codes.size > 350, `only ${codes.size} codes found`);
  const missing: string[] = [];
  for (const code of codes.keys())
    if (catalogueHint(code) === undefined && !cliInformationCodes.has(code)) missing.push(code);
  assert.deepEqual(missing.sort(), [], "codes without a hint (SDK diagnostic-hints.ts or CLI cli/diagnostic-hints.ts)");
  // A code listed as information is only ever reported as progress.
  for (const code of cliInformationCodes) {
    assert.ok(codes.has(code), `${code} is listed as information but nothing reports it`);
    for (const place of codes.get(code)!)
      assert.match(place, /"information"|lifecycle\(|event: "run\.|PXJS7001/u, `${code} looks like a warning or error:\n${place}`);
  }
  for (const code of Object.keys(cliDiagnosticHints)) assert.ok(codes.has(code), `${code} has a hint but nothing reports it`);
});

test("no hint holds a stack trace or an internal name, and a line a hint shows parses", () => {
  for (const [code, hint] of Object.entries({...diagnosticHints, ...cliDiagnosticHints})) {
    assert.ok(hint.trim().length > 0, code);
    assert.doesNotMatch(hint, /^\s+at\s|\n\s+at\s|\b[A-Za-z]*Error: |\.[jt]s:\d+/mu, `${code}: ${hint}`);
    assert.equal(holdsInternalName(hint), false, `${code}: ${hint}`);
    for (const line of shownStoryLines(hint)) {
      const syntax = parseStory(`${line}\n`).diagnostics.filter((item) =>
        ["PXSTORY1011", "PXSTORY1012", "PXSTORY1013", "PXSTORY1015"].includes(item.code));
      assert.deepEqual(syntax, [], `${code}: the hint shows ${line}, which does not parse`);
    }
  }
});

test("a diagnostic the CLI prints carries its code's hint and no internal name or stack", () => {
  const printed = forAuthors({severity: "error", code: "PXCLI1503", message: "verify-package requires a distribution path"});
  assert.equal(printed.hint, cliDiagnosticHints.PXCLI1503);
  const story = forAuthors({severity: "error", code: "PXSTORY1101",
    message: "Duplicate label: pxscene.label.b0b25c0123456789"});
  assert.equal(story.message, "Duplicate label: a label of another scene");
  assert.equal(story.hint, diagnosticHints.PXSTORY1101);
  const thrown = forAuthors({severity: "error", code: "PXCLI1101", message: "Build failed",
    hint: "Error: disk full\n    at write (file.js:1:1)"});
  assert.equal(thrown.hint, "disk full");
});
