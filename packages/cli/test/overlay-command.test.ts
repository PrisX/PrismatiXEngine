import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {chmod, lstat, mkdir, mkdtemp, readFile, realpath, rm, writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join, sep} from "node:path";
import {fileURLToPath} from "node:url";
import test from "node:test";
import {createStarter} from "../src/starter.js";

const cli = fileURLToPath(new URL("../src/cli.js", import.meta.url));

test("overlay CLI delegates creation and verification to native Packager", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-overlay-cli-"));
  try {
    const packager = join(root, "packager.js");
    const argsFile = join(root, "native-args.json");
    await writeFile(packager,
      "const fs=require('node:fs');\n" +
      `fs.writeFileSync(${JSON.stringify(argsFile)},JSON.stringify(process.argv.slice(2)));\n` +
      "if(process.argv[2]==='--create-overlay'){\n" +
      "  fs.writeFileSync(process.argv[5],'overlay');\n" +
      "  process.stdout.write(JSON.stringify({event:'overlay-created',changedResources:2,removedResources:1,changedRawBytes:20})+'\\n');\n" +
      "}else if(process.argv[2]==='--verify-overlay'){\n" +
      "  process.stdout.write(JSON.stringify({event:'overlay-verified',changedResources:2,removedResources:1,changedRawBytes:20})+'\\n');\n" +
      "}else if(process.argv[2]==='--generate-overlay-key'){\n" +
      "  fs.writeFileSync(process.argv[3],'private'); fs.writeFileSync(process.argv[4],'public');\n" +
      "  process.stdout.write(JSON.stringify({event:'overlay-key-generated'})+'\\n');\n" +
      "}else process.exit(2);\n");
    const output = join(root, "patch.pdx");
    const created = spawnSync(process.execPath, [cli, "create-overlay",
      "--base", join(root, "base"), "--target", join(root, "target"),
      "--output", output, "--packager", packager, "--json"],
    {encoding: "utf8"});
    assert.equal(created.status, 0, created.stderr);
    assert.equal(await readFile(output, "utf8"), "overlay");
    const creation = JSON.parse(created.stdout.trim()) as {
      overlayCreated: boolean; changedResources: number; removedResources: number};
    assert.equal(creation.overlayCreated, true);
    assert.equal(creation.changedResources, 2);
    assert.equal(creation.removedResources, 1);

    const checked = spawnSync(process.execPath, [cli, "verify-overlay",
      "--base", join(root, "base"), "--patch", output,
      "--packager", packager, "--json"], {encoding: "utf8"});
    assert.equal(checked.status, 0, checked.stderr);
    const verification = JSON.parse(checked.stdout.trim()) as {
      overlayVerified: boolean; changedRawBytes: number};
    assert.equal(verification.overlayVerified, true);
    assert.equal(verification.changedRawBytes, 20);

    const signingKey = join(root, "signing-key.txt");
    await writeFile(signingKey, "a".repeat(64) + "\n");
    const signedOutput = join(root, "signed.pdx");
    const signed = spawnSync(process.execPath, [cli, "create-overlay",
      "--base", join(root, "base"), "--target", join(root, "target"),
      "--output", signedOutput, "--signing-key", signingKey,
      "--packager", packager, "--json"], {encoding: "utf8"});
    assert.equal(signed.status, 0, signed.stderr);
    assert.deepEqual(JSON.parse(await readFile(argsFile, "utf8")),
      ["--create-overlay", join(root, "base"), join(root, "target"),
        signedOutput, "--signing-key", signingKey]);
    const signedCheck = spawnSync(process.execPath, [cli, "verify-overlay",
      "--base", join(root, "base"), "--patch", signedOutput,
      "--require-signature", "--packager", packager, "--json"],
    {encoding: "utf8"});
    assert.equal(signedCheck.status, 0, signedCheck.stderr);
    assert.deepEqual(JSON.parse(await readFile(argsFile, "utf8")),
      ["--verify-overlay", join(root, "base"), signedOutput,
        "--require-signature"]);

    const optionalOutput = join(root, "adult.pdx");
    const optional = spawnSync(process.execPath, [cli, "create-overlay",
      "--base", join(root, "base"), "--target", join(root, "target"),
      "--output", optionalOutput, "--signing-key", signingKey,
      "--optional-id", "adult", "--packager", packager, "--json"],
    {encoding: "utf8"});
    assert.equal(optional.status, 0, optional.stderr);
    assert.deepEqual(JSON.parse(await readFile(argsFile, "utf8")),
      ["--create-overlay", join(root, "base"), join(root, "target"),
        optionalOutput, "--signing-key", signingKey, "--optional-id", "adult"]);
    // Signing is optional: a game packed without a publisher key takes an
    // unsigned optional pack (the native Packager refuses one for a game that
    // pins a key).
    const unsignedOptionalOutput = join(root, "voice.pdx");
    const unsignedOptional = spawnSync(process.execPath, [cli, "create-overlay",
      "--base", join(root, "base"), "--target", join(root, "target"),
      "--output", unsignedOptionalOutput, "--optional-id", "voice",
      "--packager", packager, "--json"], {encoding: "utf8"});
    assert.equal(unsignedOptional.status, 0, unsignedOptional.stderr);
    assert.deepEqual(JSON.parse(await readFile(argsFile, "utf8")),
      ["--create-overlay", join(root, "base"), join(root, "target"),
        unsignedOptionalOutput, "--optional-id", "voice"]);
    const badId = spawnSync(process.execPath, [cli, "create-overlay",
      "--base", join(root, "base"), "--target", join(root, "target"),
      "--output", join(root, "invalid.pdx"), "--optional-id", "Voice Pack",
      "--packager", packager, "--json"], {encoding: "utf8"});
    assert.notEqual(badId.status, 0);

    const generatedPrivate = join(root, "generated-private.txt");
    const generatedPublic = join(root, "generated-public.txt");
    const generated = spawnSync(process.execPath, [cli, "overlay-keygen",
      "--private", generatedPrivate, "--public", generatedPublic,
      "--packager", packager, "--json"], {encoding: "utf8"});
    assert.equal(generated.status, 0, generated.stderr);
    assert.deepEqual(JSON.parse(await readFile(argsFile, "utf8")),
      ["--generate-overlay-key", generatedPrivate, generatedPublic]);
    assert.equal(await readFile(generatedPrivate, "utf8"), "private");

    const missing = spawnSync(process.execPath, [cli, "create-overlay",
      "--base", join(root, "base"), "--packager", packager],
    {encoding: "utf8"});
    assert.equal(missing.status, 2);
    assert.match(missing.stderr, /requires --base, --output, and exactly one of --target or --artifact/u);
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});

test("overlay CLI plans an update and optional packs from a published artifact", async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-direct-overlay-cli-"));
  try {
    const starter = await createStarter(join(root, "game"), {
      name: "Direct overlay", install: async () => {},
    });
    const packagePath = join(starter.root, "package.json");
    const packageManifest = JSON.parse(await readFile(packagePath, "utf8")) as {
      devDependencies?: Record<string, string>};
    delete packageManifest.devDependencies?.["@prismatix/cli"];
    await writeFile(packagePath, JSON.stringify(packageManifest));
    const artifact = join(root, "artifact");
    const built = spawnSync(process.execPath,
      [cli, "build", starter.project, "--artifact-only", "--output", artifact,
        "--json"], {encoding: "utf8"});
    assert.equal(built.status, 0, built.stderr);
    const project = JSON.parse(await readFile(join(artifact,
      "project.pxproject"), "utf8")) as {id: string};
    // A game packed without --publisher-key: its manifest names no key.
    const base = join(root, "base");
    await mkdir(join(base, "Package"), {recursive: true});
    await writeFile(join(base, "Package", "manifest.json"), JSON.stringify({
      gameId: project.id, encryption: {enabled: false},
    }));
    await writeFile(join(base, "Package", "archive-shards.json"),
      JSON.stringify({archiveShards: 4}));
    const player = join(root, "Player.exe");
    await writeFile(player, "fixture player");
    await chmod(player, 0o755);
    const packager = join(root, "packager.js");
    // The CLI hands the Packager real paths (on macOS the temporary folder
    // is under /var, a link to /private/var).
    const realArtifact = await realpath(artifact);
    const realBase = await realpath(base);
    const argsFile = join(root, "native-args.json");
    await writeFile(packager,
      "const fs=require('node:fs');\n" +
      `fs.writeFileSync(${JSON.stringify(argsFile)},JSON.stringify(process.argv.slice(2)));\n` +
      "const args=process.argv.slice(2);\n" +
      "if(!['--create-overlay-from-request','--plan-overlay-from-request','--verify-overlay'].includes(args[0]))process.exit(40);\n" +
      "if(args[0]==='--verify-overlay'){process.stdout.write(JSON.stringify({event:'overlay-verified',changedResources:1,removedResources:0,changedRawBytes:7})+'\\n');process.exit(0);}\n" +
      "const request=JSON.parse(fs.readFileSync(args[1],'utf8'));\n" +
      `if(request.projectRoot!==${JSON.stringify(realArtifact)}||` +
      `request.cacheSourceDir!==${JSON.stringify(realBase)}||` +
      "'publisherPublicKey' in request||" +
      "request.archiveShards!==4||request.inputs.length===0)process.exit(41);\n" +
      "if(args[0].startsWith('--plan-overlay-')){process.stdout.write(JSON.stringify({event:'overlay-planned',changedResources:1,removedResources:0,changedRawBytes:7})+'\\n');process.exit(0);}\n" +
      "fs.writeFileSync(args[3],'overlay');\n" +
      "process.stdout.write(JSON.stringify({event:'overlay-created'," +
      "changedResources:1,removedResources:0,changedRawBytes:7})+'\\n');\n");
    const createOverlay = (...args: string[]) => spawnSync(process.execPath, [cli, "create-overlay",
      "--base", base, "--artifact", artifact, ...args, "--packager", packager,
      "--player", player, "--json"], {encoding: "utf8"});
    const nativeArgs = async () => JSON.parse(await readFile(argsFile, "utf8")) as string[];

    // The update: no signing key needed for a game that pins none.
    const update = join(root, "update.pdx");
    const created = createOverlay("--output", update);
    assert.equal(created.status, 0, created.stderr);
    assert.equal(await readFile(update, "utf8"), "overlay");
    assert.deepEqual((await nativeArgs()).slice(2), [realBase, update]);
    const planned = createOverlay("--check");
    assert.equal(planned.status, 0, planned.stderr);
    assert.deepEqual(JSON.parse(planned.stdout), {overlayPlanned: true,
      changedResources: 1, removedResources: 0, changedRawBytes: 7});
    const plannedArgs = await nativeArgs();
    assert.equal(plannedArgs[0], "--plan-overlay-from-request");
    await assert.rejects(readFile(plannedArgs[3]!, "utf8"));

    // An optional pack built on that update.
    const dlc = join(root, "dlc.pdx");
    const pack = createOverlay("--optional-id", "dlc", "--update", update, "--output", dlc);
    assert.equal(pack.status, 0, pack.stderr);
    assert.deepEqual((await nativeArgs()).slice(2),
      [realBase, dlc, "--update", update, "--optional-id", "dlc"]);
    const verified = spawnSync(process.execPath, [cli, "verify-overlay", "--base", base,
      "--patch", dlc, "--update", update, "--packager", packager, "--json"], {encoding: "utf8"});
    assert.equal(verified.status, 0, verified.stderr);
    assert.deepEqual(await nativeArgs(), ["--verify-overlay", base, dlc, "--update", update]);

    // A game update is never built on another update; chains are gone.
    const mainOnUpdate = createOverlay("--update", update, "--output", join(root, "invalid.pdx"));
    assert.equal(mainOnUpdate.status, 2);
    assert.match(mainOnUpdate.stderr, /--update names the update an optional pack sits on/u);
    for (const command of ["create-overlay", "verify-overlay"]) {
      const chained = spawnSync(process.execPath, [cli, command, "--base", base,
        "--updates-dir", root, "--patch", update, "--packager", packager], {encoding: "utf8"});
      assert.equal(chained.status, 2);
      assert.match(chained.stderr, /--updates-dir was removed/u);
    }
    const ambiguous = spawnSync(process.execPath, [cli, "create-overlay",
      "--base", base, "--artifact", artifact, "--target", root,
      "--output", join(root, "invalid.pdx"), "--packager", packager,
      "--player", player], {encoding: "utf8"});
    assert.equal(ambiguous.status, 2);
    const unsupportedCheck = spawnSync(process.execPath, [cli, "create-overlay",
      "--base", base, "--target", root, "--check", "--packager", packager],
    {encoding: "utf8"});
    assert.equal(unsupportedCheck.status, 2);
  } finally {
    await rm(root, {recursive: true, force: true});
  }
});

test("native CLI builds cumulative updates and optional packs from artifacts", {
  skip: !process.env.PRISMATIX_NATIVE_PACKAGER || !process.env.PRISMATIX_NATIVE_PLAYER,
}, async () => {
  const root = await mkdtemp(join(tmpdir(), "prismatix-direct-overlay-native-"));
  try {
    const starter = await createStarter(join(root, "game"), {
      name: "Direct overlay native", install: async () => {},
    });
    const packagePath = join(starter.root, "package.json");
    const packageManifest = JSON.parse(await readFile(packagePath, "utf8")) as {
      devDependencies?: Record<string, string>};
    delete packageManifest.devDependencies?.["@prismatix/cli"];
    await writeFile(packagePath, JSON.stringify(packageManifest));
    const run = (args: string[]): Record<string, unknown> => {
      const result = spawnSync(process.execPath, [cli, ...args, "--json"], {
        encoding: "utf8", maxBuffer: 8 * 1024 * 1024,
      });
      assert.equal(result.status, 0, result.stderr);
      return JSON.parse(result.stdout.trim().split(/\r?\n/u).at(-1)!) as Record<string, unknown>;
    };
    const packager = process.env.PRISMATIX_NATIVE_PACKAGER!;
    const player = process.env.PRISMATIX_NATIVE_PLAYER!;
    const firstArtifact = join(root, "artifact-v1");
    const nextArtifact = join(root, "artifact-v2");
    const base = join(root, "base");
    const patch = join(root, "patch.pdx");
    const privateKey = join(root, "private.txt");
    const publicKey = join(root, "public.txt");
    run(["build", starter.project, "--artifact-only", "--output", firstArtifact]);
    run(["overlay-keygen", "--private", privateKey, "--public", publicKey,
      "--packager", packager]);
    run(["pack", starter.project, "--artifact", firstArtifact, "--output", base,
      "--publisher-key", publicKey, "--packager", packager, "--player", player]);
    run(["build", starter.project, "--artifact-only", "--output", nextArtifact]);
    await writeFile(join(starter.root, "bonus.bin"), "direct overlay payload");
    const augmentation = join(starter.root, "augmentation.json");
    await writeFile(augmentation, JSON.stringify({
      format: "PrismatiXArtifactAugmentation", schemaRevision: 1,
      owner: "direct-overlay", files: [{source: "bonus.bin",
        target: "Content/Overlay/bonus.bin", mode: "add"}],
    }));
    run(["augment", starter.project, "--artifact", nextArtifact,
      "--manifest", augmentation]);
    const planned = run(["create-overlay", "--base", base, "--artifact", nextArtifact,
      "--check", "--signing-key", privateKey,
      "--packager", packager, "--player", player]);
    assert.equal(planned.overlayPlanned, true);
    await assert.rejects(readFile(patch));
    const created = run(["create-overlay", "--base", base, "--artifact", nextArtifact,
      "--output", patch, "--signing-key", privateKey,
      "--packager", packager, "--player", player]);
    const verified = run(["verify-overlay", "--base", base, "--patch", patch,
      "--require-signature", "--packager", packager]);
    assert.equal(created.overlayCreated, true);
    assert.equal(verified.overlayVerified, true);
    assert.equal(planned.changedResources, created.changedResources);
    assert.equal(planned.changedRawBytes, created.changedRawBytes);
    assert.ok(Number(created.changedResources) > 0);
    // A Windows game keeps its runtime and data in Engine/ beside a branded
    // executable by default; the overlay compares the runtime it recorded.
    if (process.platform === "win32")
      assert.ok((await lstat(join(base, "Engine", "Package", "runtime-identity.json"))).isFile());
    // The same update as a second complete distribution in that layout:
    // a distribution-to-distribution overlay.
    const target = join(root, "target");
    run(["pack", starter.project, "--artifact", nextArtifact, "--output", target,
      "--publisher-key", publicKey,
      "--packager", packager, "--player", player]);
    const distributionPatch = join(root, "distribution-patch.pdx");
    const fromDistributions = run(["create-overlay", "--base", base, "--target", target,
      "--output", distributionPatch, "--signing-key", privateKey, "--packager", packager]);
    assert.equal(fromDistributions.overlayCreated, true);
    assert.equal(fromDistributions.changedResources, created.changedResources);
    assert.equal(run(["verify-overlay", "--base", base, "--patch", distributionPatch,
      "--require-signature", "--packager", packager]).overlayVerified, true);
    const targetCheck = run(["verify-package", target, "--packager", packager]);
    assert.ok(Number(targetCheck.resources) > 0);
    // Update 2 is cumulative: built against the released base again, it
    // carries every change since v1 and replaces update 1 as update.pdx.
    const thirdArtifact = join(root, "artifact-v3");
    run(["build", starter.project, "--artifact-only", "--output", thirdArtifact]);
    await writeFile(join(starter.root, "second.bin"), "second direct overlay payload");
    const secondAugmentation = join(starter.root, "second-augmentation.json");
    await writeFile(secondAugmentation, JSON.stringify({
      format: "PrismatiXArtifactAugmentation", schemaRevision: 1,
      owner: "direct-overlay", files: [
        {source: "bonus.bin", target: "Content/Overlay/bonus.bin", mode: "add"},
        {source: "second.bin", target: "Content/Overlay/second.bin", mode: "add"},
      ],
    }));
    run(["augment", starter.project, "--artifact", thirdArtifact,
      "--manifest", secondAugmentation]);
    const update2 = join(root, "update2.pdx");
    const secondCreated = run(["create-overlay", "--base", base, "--artifact", thirdArtifact,
      "--output", update2, "--signing-key", privateKey,
      "--packager", packager, "--player", player]);
    assert.equal(secondCreated.overlayCreated, true);
    assert.ok(Number(secondCreated.changedResources) > Number(created.changedResources),
      "the cumulative update carries update 1's changes as well");
    assert.equal(run(["verify-overlay", "--base", base, "--patch", update2,
      "--require-signature", "--packager", packager]).overlayVerified, true);
    // An optional pack built on update 2.
    const packArtifact = join(root, "artifact-dlc");
    run(["build", starter.project, "--artifact-only", "--output", packArtifact]);
    await writeFile(join(starter.root, "dlc.bin"), "optional pack payload");
    const packAugmentation = join(starter.root, "dlc-augmentation.json");
    await writeFile(packAugmentation, JSON.stringify({
      format: "PrismatiXArtifactAugmentation", schemaRevision: 1,
      owner: "direct-overlay", files: [
        {source: "bonus.bin", target: "Content/Overlay/bonus.bin", mode: "add"},
        {source: "second.bin", target: "Content/Overlay/second.bin", mode: "add"},
        {source: "dlc.bin", target: "Content/Overlay/dlc.bin", mode: "add"},
      ],
    }));
    run(["augment", starter.project, "--artifact", packArtifact, "--manifest", packAugmentation]);
    const dlc = join(root, "dlc.pdx");
    const dlcCreated = run(["create-overlay", "--base", base, "--artifact", packArtifact,
      "--optional-id", "dlc", "--update", update2, "--output", dlc,
      "--signing-key", privateKey, "--packager", packager, "--player", player]);
    assert.equal(dlcCreated.overlayCreated, true);
    // dlc.bin and the augmentation's record: not update 2's changes again.
    assert.ok(Number(dlcCreated.changedResources) > 0 &&
      Number(dlcCreated.changedResources) < Number(secondCreated.changedResources),
    "the pack holds only what it adds to update 2");
    assert.equal(run(["verify-overlay", "--base", base, "--patch", dlc, "--update", update2,
      "--packager", packager]).overlayVerified, true);
    const unsignedPack = spawnSync(process.execPath, [cli, "create-overlay", "--base", base,
      "--artifact", packArtifact, "--optional-id", "dlc", "--update", update2,
      "--output", join(root, "unsigned-dlc.pdx"), "--packager", packager, "--player", player,
      "--json"], {encoding: "utf8"});
    assert.notEqual(unsignedPack.status, 0, "a game packed with a publisher key needs signed packs");
    assert.match(unsignedPack.stderr, /publisher key/u);

    // A game packed without --publisher-key takes unsigned overlays.
    const openBase = join(root, "open-base");
    run(["pack", starter.project, "--artifact", firstArtifact, "--output", openBase,
      "--packager", packager, "--player", player]);
    const openUpdate = join(root, "open-update.pdx");
    assert.equal(run(["create-overlay", "--base", openBase, "--artifact", thirdArtifact,
      "--output", openUpdate, "--packager", packager, "--player", player]).overlayCreated, true);
    assert.equal(run(["verify-overlay", "--base", openBase, "--patch", openUpdate,
      "--packager", packager]).overlayVerified, true);
    const strict = spawnSync(process.execPath, [cli, "verify-overlay", "--base", openBase,
      "--patch", openUpdate, "--require-signature", "--packager", packager, "--json"],
    {encoding: "utf8"});
    assert.notEqual(strict.status, 0, "--require-signature still refuses an unsigned overlay");
  } finally {
    const realRoot = await realpath(root);
    const tempRoot = await realpath(tmpdir());
    assert.ok(realRoot.startsWith(tempRoot + sep));
    await rm(realRoot, {recursive: true, force: true});
  }
});
