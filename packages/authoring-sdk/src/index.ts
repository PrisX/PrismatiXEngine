import {fileURLToPath} from "node:url";
import {assertLocalBuildFresh} from "./build-freshness.js";

assertLocalBuildFresh(fileURLToPath(new URL("../..", import.meta.url)), "@prisx/prismatix-authoring-sdk");

export {assertLocalBuildFresh, localSourceFingerprint, writeLocalBuildStamp} from "./build-freshness.js";
export * from "./bounded-utf8.js";
export * from "./canonical-json.js";
export * from "./stock-text.js";
export * from "./ui-slots.js";
export * from "./contracts.js";
export * from "./extension-typescript.js";
export * from "./extension-api.js";
export * from "./extension-data-options.js";
export * from "./extension-package.js";
export * from "./input-keys.js";
export * from "./import-resources.js";
export * from "./localization.js";
export * from "./translation.js";
export * from "./text-tags.js";
export * from "./motion.js";
export * from "./jsx-ui.js";
export * from "./ui-actions.js";
export * from "./ui-animation.js";
export * from "./player-actions.js";
export * from "./player-builtins.js";
export * from "./project-resources.js";
export * from "./project-actions.js";
export * from "./project-normalization.js";
export * from "./project.js";
export * from "./version.js";
export * from "./version-range.js";
export * from "./player-ui-contract.js";
export * from "./portrait.js";
export * from "./psd.js";
export * from "./psd-portrait.js";
export * from "./preview-compatibility.js";
export * from "./resources.js";
export * from "./runtime-binary.js";
export * from "./save-migration-authoring.js";
export * from "./semantic.js";
export * from "./story.js";
export * from "./story-assets.js";
export * from "./story-command-schema.js";
export {storyExpressionFunctions, type StoryExpressionFunction} from "./story-expression.js";
export * from "./story-identity.js";
export * from "./story-external-identity.js";
export * from "./story-import.js";
export * from "./story-import-project.js";
export * from "./story-macros.js";
export * from "./story-performances.js";
export * from "./story-macro-types.js";
export * from "./story-command-extract.js";
export * from "./story-debug-protocol.js";
export * from "./story-music.js";
export * from "./audio-loop-points.js";
export * from "./story-stage-placement.js";
export {isStoryTransitionStyle, readStoryTransition, storyDurationMs,
  storyPositionCode, storyPositionFractions, storyPositionSuggestion, storyTransitionArguments, storyTransitionIr,
  storyTransitionSuggestion, storyToneLooks, storyParticleKinds, storyParticleAmounts, storyMaskKinds,
  storyCaptionPlaces,
  type StoryCharacterPosition, type StoryTransitionEdit, type StoryTransitionProblem, type StoryTransitionSpec,
  type StoryTransitionStyle} from "./story-staging.js";
export {storyLineWith, storyWordText, type StoryLineEdit} from "./story-line-hint.js";
export * from "./story-variables.js";
export * from "./story-project.js";
export * from "./diagnostic-hints.js";
export * from "./story-project-node.js";
export * from "./story-syntax.js";
export type * from "./types.js";
export * from "./ui-text-template.js";
