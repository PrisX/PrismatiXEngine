// Loop points of an audio file on disk, read through the Authoring SDK's
// reader (the Player's rules) without loading the whole file.
import {open} from "node:fs/promises";

import {readAudioLoopPoints, type AudioLoopPoints, type AuthoredAudioLoop} from "@prisx/prismatix-authoring-sdk";

export async function readFileLoopPoints(path: string, authored: AuthoredAudioLoop = {}): Promise<AudioLoopPoints> {
  const file = await open(path, "r");
  try {
    const {size} = await file.stat();
    return await readAudioLoopPoints({size, read: async (offset, length) => {
      const bytes = Buffer.alloc(Math.max(0, Math.min(length, size - offset)));
      const {bytesRead} = await file.read(bytes, 0, bytes.length, offset);
      return bytes.subarray(0, bytesRead);
    }}, authored);
  } finally {
    await file.close();
  }
}
