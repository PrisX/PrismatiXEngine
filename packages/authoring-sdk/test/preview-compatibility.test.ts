import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import test from "node:test";
import {checkPreviewContract, previewCompatibility} from "../src/preview-compatibility.js";

interface Case {
  readonly preview: string;
  readonly project: string;
  readonly compatible: boolean;
  readonly code: string;
  readonly older: string;
}

// The same cases the native preview is tested with
// (PrismatiX.Preview.UiSampleContract), so both sides keep one rule.
const cases = (JSON.parse(readFileSync(new URL("../../../../Contracts/fixtures/preview-compatibility.json",
  import.meta.url), "utf8")) as {cases: Case[]}).cases;

test("the preview version rule: the same major.minor draws, another line is refused", () => {
  assert.ok(cases.length >= 10);
  for (const item of cases) {
    const result = previewCompatibility(item.preview, item.project);
    const name = `${item.preview} / ${item.project}`;
    assert.equal(result.compatible, item.compatible, name);
    assert.equal(result.code, item.code, name);
    assert.equal(result.older, item.older, name);
    if (result.code !== "") assert.ok(result.message !== "" && result.fix !== "", `${name} says what to do`);
  }
  // The report that started this: a local build (0.1.0) and an rc project.
  const local = previewCompatibility("0.1.0", "0.1.0-rc.2");
  assert.equal(local.compatible, true);
  assert.match(local.message, /same 0\.1 line/u);
  const older = previewCompatibility("0.1.0", "0.2.1");
  assert.match(older.message, /older than this project's 0\.2\.1/u);
  assert.match(older.fix, /engine 0\.2/u);
  assert.equal(previewCompatibility("0.1.0", null).code, "");
});

test("a preview contract is checked for format, protocol and surface before versions", () => {
  const contract = {format: "PrismatiXPreviewContract", schemaRevision: 1, protocolVersion: 1, engineVersion: "0.1.0",
    surfaces: ["canvas", "memory"]};
  const studio = {protocolVersion: 1, schemaRevision: 1, surface: "memory"};
  assert.equal(checkPreviewContract(contract, {...studio, projectEngineVersion: "0.1.0-rc.2"}).compatible, true);
  assert.equal(checkPreviewContract(contract, {...studio, projectEngineVersion: "0.2.0"}).older, "preview");
  const protocol = checkPreviewContract({...contract, protocolVersion: 2}, studio);
  assert.equal(protocol.problem, "protocol");
  assert.equal(protocol.older, "studio");
  assert.equal(checkPreviewContract({...contract, surfaces: ["canvas"]}, studio).problem, "surface");
  assert.equal(checkPreviewContract({...contract, format: "Other"}, studio).problem, "format");
});
