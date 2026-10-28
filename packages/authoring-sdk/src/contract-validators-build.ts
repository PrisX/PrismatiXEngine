// Build step (after tsc): compiles each contract's JSON schema with ajv once
// and writes it as standalone validator code, dist/src/generated/validators/
// <contract id>.cjs. contracts.ts loads only the validators a command uses,
// so `prismatix validate` no longer loads ajv and compiles schemas at
// startup (ajv's import, adding every schema and compiling the project
// contract took about 270 of a tiny project's 350 ms). The code is what
// ajv.compile generates, so the errors it reports are the same.

import {mkdirSync, rmSync, writeFileSync} from "node:fs";
import {join, resolve} from "node:path";
import {fileURLToPath} from "node:url";

import {Ajv2020} from "ajv/dist/2020.js";
import standaloneCode from "ajv/dist/standalone/index.js";

import {contractAjvOptions} from "./contract-ajv-options.js";
import {contractManifest, contractSchemas} from "./generated/contracts.js";

export const contractValidatorDirectory = "generated/validators";

export function writeContractValidators(packageRoot: string): number {
  const directory = join(resolve(packageRoot), "dist", "src", ...contractValidatorDirectory.split("/"));
  rmSync(directory, {recursive: true, force: true});
  mkdirSync(directory, {recursive: true});
  const ajv = new Ajv2020({...contractAjvOptions, code: {source: true}});
  for (const schema of Object.values(contractSchemas)) ajv.addSchema(schema);
  let written = 0;
  for (const value of contractManifest.contracts as readonly unknown[]) {
    const {id, schema} = value as {id: string; schema: string};
    const source = contractSchemas[schema];
    if (!source) throw new Error(`Missing generated schema: ${schema}`);
    const code = standaloneCode.default(ajv, ajv.compile(source));
    writeFileSync(join(directory, `${id}.cjs`), `// Generated from ${schema} by contract-validators-build. Do not edit.\n${code}\n`, "utf8");
    written += 1;
  }
  return written;
}

const invokedPath = process.argv[1] === undefined ? undefined : resolve(process.argv[1]);
if (invokedPath === fileURLToPath(import.meta.url)) {
  if (process.argv.length !== 3) throw new Error("Usage: contract-validators-build <package-root>");
  writeContractValidators(process.argv[2]!);
}
