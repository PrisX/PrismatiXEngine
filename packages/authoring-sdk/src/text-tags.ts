import type {ExtensionManifest, ExtensionTextTag} from "./types.js";

/**
 * Text tags that move or fade each glyph of their run in a line of text:
 * `[wave]...[/wave]`, `[wave amp=6]...[/wave]`. The engine's own [wave] and
 * [shake] are written the way an extension declares one in its manifest
 * (`textTags`): numeric expressions of `i` (the glyph's index in the run),
 * `n` (the run's glyph count), `t` (seconds since the text appeared), `pi` and the parameters,
 * with + - * / %, parentheses and sin, cos, tan, abs, min, max, floor, ceil,
 * round, fract, sqrt, pow, clamp, mix and noise. The Player evaluates them
 * natively for every glyph, in the stock message window and in any
 * RichTextLabel, and draws the text plain under reduced motion.
 */
export const builtinTextTags: readonly ExtensionTextTag[] = Object.freeze([
  {name: "wave", description: "Glyphs rise and fall in a wave",
    parameters: [{name: "amp", default: 4, range: {minimum: 0, maximum: 64}},
      {name: "speed", default: 1, range: {minimum: 0, maximum: 20}},
      {name: "spread", default: 0.5, range: {minimum: 0, maximum: 6.3}}],
    y: "-amp * sin(2 * pi * speed * t - i * spread)"},
  {name: "shake", description: "Glyphs tremble in place",
    parameters: [{name: "amp", default: 2, range: {minimum: 0, maximum: 64}},
      {name: "speed", default: 18, range: {minimum: 0, maximum: 120}}],
    x: "amp * noise(i * 7.31 + t * speed)", y: "amp * noise(i * 3.17 + t * speed + 101)"},
]);

/** Names of the Story's own text and reveal tags; a text tag cannot take one. */
export const reservedTextTagNames: ReadonlySet<string> = new Set(["b", "i", "u", "s", "br", "font", "size", "color",
  "ruby", "link", "w", "nw", "extend", "speed", "nowait", "if", "else"]);

const functions: Readonly<Record<string, number>> = {sin: 1, cos: 1, tan: 1, abs: 1, min: 2, max: 2, floor: 1,
  ceil: 1, round: 1, fract: 1, sqrt: 1, pow: 2, clamp: 3, mix: 3, noise: 1};

/**
 * Checks a text tag expression the way the Player compiles it; the problem,
 * or undefined when it is valid.
 */
export function checkTextTagExpression(expression: string, parameters: readonly string[]): string | undefined {
  if (expression.length > 512) return "an expression is at most 512 characters";
  let position = 0;
  let error: string | undefined;
  const fail = (message: string): false => {
    error ??= `${message} at character ${position + 1}`;
    return false;
  };
  const skip = (): void => { while (position < expression.length && /\s/u.test(expression[position]!)) position += 1; };
  const sum = (depth: number): boolean => {
    if (depth > 32) return fail("too deeply nested");
    if (!product(depth)) return false;
    for (skip(); position < expression.length && "+-".includes(expression[position]!); skip()) {
      position += 1;
      if (!product(depth)) return false;
    }
    return true;
  };
  const product = (depth: number): boolean => {
    if (!unary(depth)) return false;
    for (skip(); position < expression.length && "*/%".includes(expression[position]!); skip()) {
      position += 1;
      if (!unary(depth)) return false;
    }
    return true;
  };
  const unary = (depth: number): boolean => {
    skip();
    if (position < expression.length && "+-".includes(expression[position]!)) {
      position += 1;
      return unary(depth + 1);
    }
    return primary(depth);
  };
  const primary = (depth: number): boolean => {
    skip();
    if (position >= expression.length) return fail("an expression ends too early");
    const first = expression[position]!;
    if (first === "(") {
      position += 1;
      if (!sum(depth + 1)) return false;
      skip();
      if (expression[position] !== ")") return fail("missing ')'");
      position += 1;
      return true;
    }
    const number = /^[0-9.]+/u.exec(expression.slice(position));
    if (number !== null) {
      if (!/^(?:\d+\.?\d*|\.\d+)$/u.test(number[0])) return fail(`'${number[0]}' is not a number`);
      position += number[0].length;
      return true;
    }
    const word = /^[A-Za-z_][A-Za-z0-9_]*/u.exec(expression.slice(position));
    if (word === null) return fail(`unexpected '${first}'`);
    const name = word[0];
    position += name.length;
    skip();
    if (expression[position] === "(") {
      const arity = functions[name];
      if (arity === undefined) return fail(`unknown function ${name}`);
      position += 1;
      let count = 0;
      skip();
      if (expression[position] === ")") position += 1;
      else for (;;) {
        if (!sum(depth + 1)) return false;
        count += 1;
        skip();
        if (expression[position] === ",") { position += 1; continue; }
        if (expression[position] === ")") { position += 1; break; }
        return fail(`missing ')' after the arguments of ${name}`);
      }
      return count === arity ? true : fail(`${name} takes ${arity} argument${arity === 1 ? "" : "s"}`);
    }
    if (["i", "n", "t", "pi"].includes(name) || parameters.includes(name)) return true;
    return fail(`unknown name ${name}`);
  };
  const valid = sum(0);
  skip();
  if (valid && position !== expression.length) fail(`unexpected '${expression[position]}'`);
  return error;
}

/** Problems of a manifest's `textTags`, as [pointer, message] pairs. */
export function textTagProblems(tags: readonly ExtensionTextTag[]): readonly (readonly [string, string])[] {
  const problems: (readonly [string, string])[] = [];
  const seen = new Set<string>();
  tags.forEach((tag, index) => {
    const at = `/textTags/${index}`;
    if (reservedTextTagNames.has(tag.name)) problems.push([`${at}/name`, `[${tag.name}] is a Story text tag already`]);
    else if (builtinTextTags.some((builtin) => builtin.name === tag.name))
      problems.push([`${at}/name`, `[${tag.name}] is a text tag of the engine already`]);
    if (seen.has(tag.name)) problems.push([`${at}/name`, `[${tag.name}] is declared twice`]);
    seen.add(tag.name);
    const names: string[] = [];
    (tag.parameters ?? []).forEach((parameter, parameterIndex) => {
      if (["i", "n", "t", "pi"].includes(parameter.name) || names.includes(parameter.name))
        problems.push([`${at}/parameters/${parameterIndex}/name`,
          `[${tag.name}] parameter ${parameter.name} is repeated or a name expressions already have (i, n, t, pi)`]);
      if (parameter.range?.minimum !== undefined && parameter.range.maximum !== undefined &&
          parameter.range.minimum > parameter.range.maximum)
        problems.push([`${at}/parameters/${parameterIndex}/range`, `[${tag.name}] parameter ${parameter.name}: minimum exceeds maximum`]);
      names.push(parameter.name);
    });
    for (const field of ["x", "y", "alpha"] as const) {
      const expression = tag[field];
      if (expression === undefined) continue;
      const problem = checkTextTagExpression(expression, names);
      if (problem !== undefined) problems.push([`${at}/${field}`, `[${tag.name}] ${field}: ${problem}`]);
    }
  });
  return problems;
}

/**
 * The text tags a Story may use with these extensions: the engine's own,
 * then each extension's `textTags`. Editors complete and check with it.
 */
export function textTagDeclarations(extensions: readonly ExtensionManifest[] = []): readonly ExtensionTextTag[] {
  return [...builtinTextTags, ...extensions.flatMap((extension) => extension.textTags ?? [])];
}
