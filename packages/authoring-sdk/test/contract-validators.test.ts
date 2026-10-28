import assert from "node:assert/strict";
import {readdirSync, readFileSync} from "node:fs";
import {createRequire} from "node:module";
import test from "node:test";

import {Ajv2020, type ValidateFunction} from "ajv/dist/2020.js";

import {contractAjvOptions} from "../src/contract-ajv-options.js";
import {contractManifest, contractSchemas} from "../src/generated/contracts.js";

// The build writes each contract's validator as standalone code
// (contract-validators-build.ts) and contracts.ts loads it instead of
// compiling the schema. It must report exactly what ajv.compile reports.

const load = createRequire(new URL("../src/contracts.js", import.meta.url));
const repository = new URL("../../../../", import.meta.url);

interface Descriptor {
  readonly id: string;
  readonly schema: string;
  readonly extension: string;
}
const descriptors = contractManifest.contracts as readonly Descriptor[];

/** Engine files whose name ends with `suffix` (samples, templates, fixtures). */
function documentsEndingWith(suffix: string): unknown[] {
  const found: unknown[] = [];
  const visit = (directory: URL, depth: number): void => {
    if (depth > 6) return;
    for (const entry of readdirSync(directory, {withFileTypes: true})) {
      if (entry.name === "node_modules" || entry.name.startsWith(".")) continue;
      if (entry.isDirectory()) visit(new URL(`${entry.name}/`, directory), depth + 1);
      else if (entry.isFile() && entry.name.endsWith(suffix) && found.length < 6) {
        try {
          found.push(JSON.parse(readFileSync(new URL(entry.name, directory), "utf8")));
        } catch { /* not JSON */ }
      }
    }
  };
  for (const root of ["Samples/", "packages/cli/templates/", "Contracts/fixtures/", "PrismatiXEngine/Tests/Fixtures/"])
    visit(new URL(root, repository), 0);
  return found;
}

/** Each document, and each with one top-level field removed or of the wrong type. */
function variants(documents: readonly unknown[]): unknown[] {
  const result: unknown[] = [null, 0, "text", [], {}, {format: "Wrong", schemaRevision: 99}];
  for (const document of documents) {
    result.push(document);
    if (document === null || typeof document !== "object" || Array.isArray(document)) continue;
    for (const key of Object.keys(document)) {
      const removed: Record<string, unknown> = {...document as Record<string, unknown>};
      delete removed[key];
      result.push(removed, {...document as Record<string, unknown>, [key]: {unexpected: [1, "two"]}});
    }
    result.push({...document as Record<string, unknown>, unexpectedField: true});
  }
  return result;
}

test("every contract has a precompiled validator that reports what ajv.compile reports", () => {
  const ajv = new Ajv2020(contractAjvOptions);
  for (const schema of Object.values(contractSchemas)) ajv.addSchema(schema);
  for (const descriptor of descriptors) {
    const precompiled = load(`./generated/validators/${descriptor.id}.cjs`) as ValidateFunction;
    const compiled = ajv.compile(contractSchemas[descriptor.schema]!);
    for (const value of variants(documentsEndingWith(descriptor.extension))) {
      const expected = compiled(value);
      const errors = JSON.stringify(compiled.errors ?? null);
      assert.equal(precompiled(value), expected, `${descriptor.id}: ${JSON.stringify(value).slice(0, 120)}`);
      assert.equal(JSON.stringify(precompiled.errors ?? null), errors, `${descriptor.id} errors`);
    }
  }
});
