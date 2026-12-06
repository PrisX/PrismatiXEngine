// `@prisx/prismatix-authoring-sdk/story-syntax`: the lossless Story syntax for
// editors. It parses a `.pxstory` source into blocks that keep every byte,
// writes them back, re-parses only the lines around an edit, and edits one
// block or argument while keeping the author's spelling. parseStory reads its
// nodes from the same blocks. Browser-safe: no Node.js imports or globals.

export * from "./story-syntax-parse.js";
export * from "./story-syntax-edit.js";
export * from "./story-names.js";
export * from "./story-syntax-format.js";

/** The version of the Authoring SDK this syntax comes from (package.json; a test keeps them equal). */
export const storySyntaxSdkVersion = "0.1.0-rc.2";

/**
 * Bumped whenever a source can read into other blocks or nodes. An editor
 * that bundles this module compares it with the project's SDK.
 */
export const storySyntaxRevision = 4;
