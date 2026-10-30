import {createHash} from "node:crypto";

/**
 * A name-based (version 5 layout) UUID of `namespace` and `value`: the same
 * inputs always give the same id, so recompiling an unchanged file gives
 * identical bytes.
 */
export function stableUuid(namespace: string, value: string): string {
  const bytes = createHash("sha256").update(namespace).update("\0").update(value).digest().subarray(0, 16);
  bytes[6] = (bytes[6]! & 0x0f) | 0x50;
  bytes[8] = (bytes[8]! & 0x3f) | 0x80;
  const hex = bytes.toString("hex");
  return `${hex.slice(0, 8)}-${hex.slice(8, 12)}-${hex.slice(12, 16)}-${hex.slice(16, 20)}-${hex.slice(20)}`;
}
