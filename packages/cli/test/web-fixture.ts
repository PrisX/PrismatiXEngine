// A Web Player package and a packed desktop distribution as the web export
// tests use them: no engine build, no network.
import {createHash} from "node:crypto";
import {mkdir, readFile, writeFile} from "node:fs/promises";
import {dirname, join} from "node:path";

const version = (JSON.parse(await readFile(new URL("../../package.json", import.meta.url), "utf8")) as {version: string}).version;
const sha256 = (bytes: Buffer | string) => createHash("sha256").update(bytes).digest("hex");

/** A schema revision 2 Web Player package with both renderers, as scripts/build-wasm-player.mjs lays it out. */
export async function writePlayer(player: string, {engineVersion = version} = {}) {
  const write = async (path: string, bytes: Buffer | string) => {
    await mkdir(dirname(join(player, path)), {recursive: true});
    await writeFile(join(player, path), bytes);
    return sha256(bytes);
  };
  const artifacts: Record<string, string> = {};
  for (const [path, bytes] of [["web-shaders.json", "{}"], ["Notices/license.txt", "Runtime license"],
    ["RuntimeSource.tar.gz", "Corresponding source archive"]] as const) artifacts[path] = await write(path, bytes);
  const renderers: Record<string, unknown> = {};
  for (const renderer of ["webgl2", "webgpu"]) {
    const own: Record<string, string> = {};
    own[`${renderer}/prismatix-player.mjs`] = await write(`${renderer}/prismatix-player.mjs`, `export default()=>"${renderer}"`);
    own[`${renderer}/prismatix-player.wasm`] = await write(`${renderer}/prismatix-player.wasm`,
      Buffer.from([0, 97, 115, 109, 1, 0, 0, 0, renderer === "webgpu" ? 2 : 1]));
    own[`${renderer}/Notices/SDL/LICENSE.txt`] = await write(`${renderer}/Notices/SDL/LICENSE.txt`, `SDL for ${renderer}`);
    const notices = [`${renderer}/Notices/SDL/LICENSE.txt`];
    if (renderer === "webgpu") {
      own["webgpu/Notices/Dawn/LICENSE"] = await write("webgpu/Notices/Dawn/LICENSE", "Dawn");
      notices.push("webgpu/Notices/Dawn/LICENSE");
    }
    renderers[renderer] = {directory: renderer, artifacts: own, notices, suspend: "asyncify",
      sdl: {repository: `https://example.invalid/${renderer}`, commit: "0".repeat(40)}};
  }
  await writeFile(join(player, "web-player.json"), JSON.stringify({format: "PrismatiXWebPlayer", schemaRevision: 2,
    variant: "shipped", status: "experimental", engineVersion, defaultRenderer: "webgl2", renderers, artifacts,
    notices: ["Notices/license.txt"], sources: ["RuntimeSource.tar.gz"]}));
}

/** `entries`: the content index (what the game is made of); `defaultLocale`: the game's language. */
export async function writeDistribution(distribution: string, {entries = [], defaultLocale}:
  {entries?: readonly {uri: string; size: number}[]; defaultLocale?: string} = {}) {
  await mkdir(join(distribution, "Package"), {recursive: true});
  const original = {format: "PrismatiXPackageManifest", schemaRevision: 1, gameId: "fixture", title: "Fixture",
    packageFingerprint: "a".repeat(64), archives: [{file: "Content.pdx"}], resolution: {width: 1920, height: 1080},
    ...(defaultLocale === undefined ? {} : {defaultLocale})};
  await writeFile(join(distribution, "Package", "manifest.json"), JSON.stringify(original));
  await writeFile(join(distribution, "Package", "content-index.json"), JSON.stringify({entries}));
  const bytes = Buffer.alloc(1024 * 1024 + 15, 42);
  await writeFile(join(distribution, "Content.pdx"), bytes);
  await writeFile(join(distribution, "native.exe"), "desktop");
  return {original, bytes};
}

