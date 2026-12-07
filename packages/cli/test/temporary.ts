// Removing a test's temporary folder. On Windows a file in it can still be
// open for a moment after the code that wrote it is done (an antivirus scan,
// the search indexer, a child process that has just exited): deleting it is
// only pending, and the folder above reports ENOTEMPTY (or EBUSY, EPERM)
// until the handle closes. removeTemporary retries those for a few seconds
// and then throws the last error, so a folder that really cannot go (a
// process left running in it) still fails the test; any other error is
// thrown at once.
import {rm} from "node:fs/promises";
import {setTimeout as delay} from "node:timers/promises";

/** The errors a handle that is about to close gives; anything else is a real failure. */
export const transientRemovalCodes: ReadonlySet<string> = new Set(["ENOTEMPTY", "EBUSY", "EPERM", "EACCES", "EMFILE", "ENFILE"]);

export interface RemoveTemporaryOptions {
  /** Tries in all, the first included (default 10). */
  readonly attempts?: number;
  /** The wait before the second try; each later one waits that much longer (default 50 ms: about 2 s in all). */
  readonly delayMs?: number;
  /** Test seam: what removes the folder (default a recursive, forced fs.rm). */
  readonly remove?: (path: string) => Promise<void>;
}

/** Removes `path` and everything in it, retrying while Windows still holds a handle in it. */
export async function removeTemporary(path: string, options: RemoveTemporaryOptions = {}): Promise<void> {
  const attempts = Math.max(1, options.attempts ?? 10);
  const delayMs = options.delayMs ?? 50;
  const remove = options.remove ?? ((target: string) => rm(target, {recursive: true, force: true}));
  for (let attempt = 1; ; attempt++) {
    try {
      await remove(path);
      return;
    } catch (error) {
      const code = (error as NodeJS.ErrnoException).code;
      if (attempt >= attempts || code === undefined || !transientRemovalCodes.has(code)) throw error;
      await delay(delayMs * attempt);
    }
  }
}
