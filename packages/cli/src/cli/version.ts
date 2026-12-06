// `prismatix --version`: this CLI, the authoring SDK (the engine line) and the
// native runtime it would use, found without loading the SDK.
import {readFileSync} from "node:fs";
import {dirname, join} from "node:path";
import {fileURLToPath} from "node:url";

export const cliPackageRoot = fileURLToPath(new URL("../../../", import.meta.url));

function packageVersion(root: string): string | undefined {
  try {
    const value = (JSON.parse(readFileSync(join(root, "package.json"), "utf8")) as {version?: unknown}).version;
    return typeof value === "string" ? value : undefined;
  } catch { return undefined; }
}

export const cliVersion = packageVersion(cliPackageRoot) ?? "0.0.0";

/** The root of the authoring SDK this CLI resolves, without loading it. */
export function sdkPackageRoot(): string | undefined {
  try {
    // dist/src/index.js -> the package root.
    return dirname(dirname(dirname(fileURLToPath(import.meta.resolve("@prisx/prismatix-authoring-sdk")))));
  } catch { return undefined; }
}

export interface VersionReport {
  readonly cli: {readonly version: string; readonly path: string};
  readonly engine: {readonly version?: string; readonly path?: string};
  readonly runtime: {readonly version?: string; readonly path?: string; readonly source?: string; readonly problem?: string};
  readonly node: string;
  readonly platform: string;
}

export async function versionReport(): Promise<VersionReport> {
  const sdk = sdkPackageRoot();
  const engineVersion = sdk === undefined ? undefined : packageVersion(sdk);
  let runtime: VersionReport["runtime"];
  try {
    const {discoverRuntimeTool} = await import("../runtime-discovery.js");
    const player = await discoverRuntimeTool("player");
    runtime = {path: player.path, source: player.source, ...(player.version === undefined ? {} : {version: player.version})};
  } catch (error) {
    runtime = {problem: error instanceof Error ? error.message : String(error)};
  }
  return {
    cli: {version: cliVersion, path: cliPackageRoot},
    engine: {...(engineVersion === undefined ? {} : {version: engineVersion}), ...(sdk === undefined ? {} : {path: sdk})},
    runtime, node: process.version, platform: `${process.platform}-${process.arch}`,
  };
}

export function formatVersionReport(report: VersionReport): string {
  return [
    `prismatix ${report.cli.version}`,
    `engine    ${report.engine.version ?? "not found"}${report.engine.path === undefined ? "" : `  (@prisx/prismatix-authoring-sdk, ${report.engine.path})`}`,
    `runtime   ${report.runtime.version ?? (report.runtime.path !== undefined ? "unversioned" : "not found")}` +
      (report.runtime.path === undefined ? "  (run prismatix doctor)" : `  (${report.runtime.source}: ${report.runtime.path})`),
    `node      ${report.node} ${report.platform}`,
    "",
  ].join("\n");
}
