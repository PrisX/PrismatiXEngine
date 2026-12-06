import type {AuthoringDiagnostic, StoryDocument, StoryNode} from "./types.js";

function controlSignature(node: StoryNode): string | undefined {
  if (node.kind === "label") return `label:${node.name ?? ""}`;
  if (node.kind !== "command") return undefined;
  if (!["jump", "call", "return", "end", "choice", "choice.wait", "if", "else", "endif"].includes(node.name ?? "")) return undefined;
  // The label the line goes to: [jump end] or [jump target=end], [call aside],
  // an option's -> end or goto=end; and the scene, when it is another one.
  const args = node.arguments ?? [];
  const named = (name: string) => args.find((argument) => argument.name === name);
  const target = node.name === "choice" ? named("goto") ?? args.find((argument) => argument.name === undefined)
    : node.name === "jump" || node.name === "call" ? named("target") ?? args.find((argument) => argument.name === undefined)
    : undefined;
  const scene = named("scene");
  return `${node.name}:${scene?.value === undefined ? "" : `${String(scene.value)}/`}${
    target?.value === undefined ? "" : String(target.value)}`;
}

export function validateStoryLocalizationStructure(reference: StoryDocument, localized: StoryDocument): readonly AuthoringDiagnostic[] {
  const diagnostics: AuthoringDiagnostic[] = [...localized.diagnostics];
  const expected = reference.nodes.map(controlSignature).filter((value): value is string => value !== undefined);
  const actual = localized.nodes.map(controlSignature).filter((value): value is string => value !== undefined);
  if (expected.length !== actual.length) {
    diagnostics.push({severity: "error", code: "PXLOC1001", message: "Localized Story has a different control-flow structure", path: localized.path, details: `expected ${expected.length} structural nodes, received ${actual.length}`});
    return diagnostics;
  }
  for (let index = 0; index < expected.length; index += 1) {
    if (expected[index] === actual[index]) continue;
    diagnostics.push({severity: "error", code: "PXLOC1002", message: "Localized Story control-flow identity differs", path: localized.path, details: `at structural node ${index}: expected ${expected[index]}, received ${actual[index]}`});
  }
  return diagnostics;
}
