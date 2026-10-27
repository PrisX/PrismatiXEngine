#!/usr/bin/env node
// The `prismatix` binary. It stays small so help, version and the handoff
// to a project's pinned CLI start fast; src/cli/main.ts parses the command
// line and loads only the command that runs.
import {fileURLToPath} from "node:url";

// A workspace build must match its sources; published packages carry no src
// and skip this. Older authoring SDKs only export it from their main entry.
const freshness = await import("@prismatix/authoring-sdk/build-freshness").catch(() => import("@prismatix/authoring-sdk"));
freshness.assertLocalBuildFresh(fileURLToPath(new URL("../..", import.meta.url)), "@prismatix/cli");

const {launcher, runCli} = await import("./cli/main.js");

// A CLI the global launcher started must not outlive it. IPC closure works on
// Windows too, where child.kill does not deliver JS SIGTERM.
const launcherDisconnected = (): void => {
  if (launcher.stopRequested) return;
  launcher.stopRequested = true;
  process.emit("SIGTERM");
};
const launcherMessage = (message: unknown): void => {
  if (message !== null && typeof message === "object" &&
      (message as {type?: unknown}).type === "prismatix-launcher-shutdown") launcherDisconnected();
};
if (process.send !== undefined) {
  process.once("disconnect", launcherDisconnected);
  process.on("message", launcherMessage);
  if (!process.connected) launcherDisconnected();
}
process.exitCode = await runCli(process.argv.slice(2));
process.removeListener("disconnect", launcherDisconnected);
process.removeListener("message", launcherMessage);
if (process.connected) process.disconnect?.();
