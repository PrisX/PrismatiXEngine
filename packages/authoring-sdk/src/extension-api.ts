// Which extension API lines (a manifest's apiVersion, "0.1") this engine runs.
import {ENGINE_VERSION} from "./version.js";

/** The first extension API line; nothing was written for an earlier one. */
export const oldestExtensionApiLine = "0.1";

/**
 * Whether this engine runs an extension written for `apiVersion`:
 * "accepted" (this engine's line or an earlier one, from 0.1), "tooNew" (a
 * later line: the Player refuses it, validate reports PXBUILD1015), "tooOld"
 * (before 0.1), "invalid" (not a line such as "0.1"), "unspecified" (no
 * apiVersion: accepted, read as the line it was installed for).
 * @experimental
 */
export type ExtensionApiStatus = "accepted" | "tooNew" | "tooOld" | "invalid" | "unspecified";

/** @experimental */
export interface ExtensionApiAcceptance {
  readonly apiVersion?: string;
  readonly status: ExtensionApiStatus;
  /** The lines this engine runs, oldest to newest ("0.1", "0.1"). */
  readonly oldest: string;
  readonly newest: string;
  readonly engineVersion: string;
}

const line = (value: string): readonly [number, number] | undefined => {
  const match = /^(0|[1-9][0-9]{0,3})\.(0|[1-9][0-9]{0,3})$/u.exec(value);
  return match === null ? undefined : [Number(match[1]), Number(match[2])];
};
const compare = (left: readonly [number, number], right: readonly [number, number]): number =>
  left[0] !== right[0] ? left[0] - right[0] : left[1] - right[1];

/** @experimental */
export function extensionApiAcceptance(apiVersion: string | undefined, engineVersion = ENGINE_VERSION): ExtensionApiAcceptance {
  const engine = /^[vV]?(\d+)\.(\d+)\./u.exec(engineVersion);
  const newest = engine === null ? oldestExtensionApiLine : `${Number(engine[1])}.${Number(engine[2])}`;
  const range = {oldest: oldestExtensionApiLine, newest, engineVersion};
  if (apiVersion === undefined) return {status: "unspecified", ...range};
  const parsed = line(apiVersion);
  const status: ExtensionApiStatus = parsed === undefined ? "invalid"
    : compare(parsed, line(newest)!) > 0 ? "tooNew"
      : compare(parsed, line(oldestExtensionApiLine)!) < 0 ? "tooOld" : "accepted";
  return {apiVersion, status, ...range};
}
