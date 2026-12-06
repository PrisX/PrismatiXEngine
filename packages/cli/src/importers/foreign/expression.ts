/**
 * Conditions and assignments of other engines' scripts (TJS for KiriKiri,
 * Python for Ren'Py) in the PrismatiX expression language. Only the shared
 * core translates: variables, literals, comparison, arithmetic and logic.
 * Calls, indexing, attributes of engine objects and every other construct
 * are refused with a reason; the importer then keeps the source visible as
 * an untranslated block. Nothing is ever evaluated.
 *
 * PrismatiX conditions are typed (an `[if]` needs a boolean, `==` needs
 * matching types) while TJS and Python are not, so translation runs twice:
 * a first pass notes how every variable is assigned and compared
 * (VariableTable.note*), a second emits with the types that settled.
 */

import {isStoryName, isStoryVariableName} from "@prisx/prismatix-authoring-sdk";

export type Dialect = "tjs" | "python";
export type ValueType = "boolean" | "integer" | "number" | "string";
export type Literal = string | number | boolean | null;

export type ExpressionNode =
  | {readonly kind: "literal"; readonly value: Literal}
  | {readonly kind: "variable"; readonly name: string}
  | {readonly kind: "unary"; readonly op: "not" | "negate"; readonly operand: ExpressionNode}
  | {readonly kind: "binary"; readonly op: BinaryOp; readonly left: ExpressionNode; readonly right: ExpressionNode};

export type BinaryOp = "or" | "and" | "==" | "!=" | "<" | "<=" | ">" | ">=" | "+" | "-" | "*" | "/" | "%";

/** Maps a source name (`f.flag`, `persistent.seen`, `points`) to a Story variable, or refuses it. */
export type NameMapper = (name: string) => {readonly name: string} | {readonly error: string};

export class ExpressionError extends Error {}

/**
 * A name that lives in one subroutine (a label parameter): typed on its own,
 * apart from game variables and other subroutines' parameters of the same
 * name, and written as the name alone.
 */
export function scopedName(name: string, scope: string): string { return `${name}\u0001${scope}`; }

/** How a (possibly scoped) name is written in Story. */
export function writtenName(name: string): string {
  const index = name.indexOf("\u0001");
  return index < 0 ? name : name.slice(0, index);
}

interface Token {
  readonly kind: "name" | "number" | "string" | "op" | "(" | ")" | "end";
  readonly text: string;
  readonly value?: Literal;
}

const precedence: Readonly<Record<BinaryOp, number>> = {
  "or": 1, "and": 2, "==": 3, "!=": 3, "<": 4, "<=": 4, ">": 4, ">=": 4,
  "+": 5, "-": 5, "*": 6, "/": 6, "%": 6,
};

const comparisons: ReadonlySet<BinaryOp> = new Set(["==", "!=", "<", "<=", ">", ">="]);

function tokenize(source: string, dialect: Dialect): Token[] {
  const tokens: Token[] = [];
  let index = 0;
  const symbols = dialect === "tjs"
    ? ["===", "!==", "==", "!=", "<=", ">=", "&&", "||", "!", "<", ">", "+", "-", "*", "/", "%"]
    : ["==", "!=", "<=", ">=", "<", ">", "+", "-", "*", "/", "%"];
  while (index < source.length) {
    const character = source[index]!;
    if (/\s/u.test(character)) { index += 1; continue; }
    if (character === "(" || character === ")") { tokens.push({kind: character, text: character}); index += 1; continue; }
    if (character === "\"" || character === "'") {
      let value = "";
      let end = index + 1;
      for (; end < source.length && source[end] !== character; end += 1) {
        if (source[end] === "\\" && end + 1 < source.length) {
          end += 1;
          value += ({n: "\n", t: "\t", r: "\r"} as Record<string, string>)[source[end]!] ?? source[end]!;
        } else value += source[end]!;
      }
      if (end >= source.length) throw new ExpressionError("unterminated string");
      tokens.push({kind: "string", text: source.slice(index, end + 1), value});
      index = end + 1;
      continue;
    }
    const number = /^(?:0[xX][0-9a-fA-F]+|\d+(?:\.\d*)?(?:[eE][+-]?\d+)?|\.\d+)/u.exec(source.slice(index))?.[0];
    if (number !== undefined) {
      tokens.push({kind: "number", text: number, value: Number(number)});
      index += number.length;
      continue;
    }
    const name = /^[\p{L}_$][\p{L}\p{N}_$]*(?:\s*\.\s*[\p{L}_$][\p{L}\p{N}_$]*)*/u.exec(source.slice(index))?.[0];
    if (name !== undefined) {
      tokens.push({kind: "name", text: name.replace(/\s+/gu, "")});
      index += name.length;
      continue;
    }
    const symbol = symbols.find((candidate) => source.startsWith(candidate, index));
    if (symbol === undefined) throw new ExpressionError(`'${character}' has no Story equivalent`);
    tokens.push({kind: "op", text: symbol});
    index += symbol.length;
  }
  tokens.push({kind: "end", text: ""});
  return tokens;
}

class Parser {
  private index = 0;
  constructor(private readonly tokens: readonly Token[], private readonly dialect: Dialect,
    private readonly names: NameMapper) {}

  parse(): ExpressionNode {
    const node = this.binary(1);
    const rest = this.tokens[this.index]!;
    if (rest.kind !== "end") throw new ExpressionError(rest.kind === "(" || rest.text === "."
      ? "calls have no Story equivalent" : `unexpected '${rest.text}'`);
    return node;
  }

  private operator(token: Token): BinaryOp | undefined {
    if (token.kind === "op") {
      const text = token.text;
      if (text === "===" ) return "==";
      if (text === "!==") return "!=";
      if (text === "&&") return "and";
      if (text === "||") return "or";
      if (text in precedence) return text as BinaryOp;
      return undefined;
    }
    if (this.dialect === "python" && token.kind === "name") {
      if (token.text === "and" || token.text === "or") return token.text;
      if (token.text === "is") return "==";
    }
    return undefined;
  }

  /** Python's comparisons share one precedence (and chain); TJS's follow C. */
  private rank(op: BinaryOp): number {
    return this.dialect === "python" && comparisons.has(op) ? precedence["=="] : precedence[op];
  }

  /** The operator at the current token (consumed), with Python's `is not` read as one. */
  private take(token: Token, op: BinaryOp): BinaryOp {
    this.index += 1;
    if (this.dialect === "python" && token.text === "is" && this.tokens[this.index]?.text === "not") {
      this.index += 1;
      return "!=";
    }
    return op;
  }

  private node(op: BinaryOp, left: ExpressionNode, right: ExpressionNode, strict = false): ExpressionNode {
    const empty = [left, right].some((side) => side.kind === "literal" && side.value === null);
    // Python's None is no value Story has: `x is None` would become `x == 0`.
    if (this.dialect === "python" && empty) throw new ExpressionError("uses None, which has no Story equivalent");
    // TJS `=== void` asks whether a variable was ever set, which Story cannot
    // tell; `== void` is true for 0 and "" as well, which Story can.
    if (strict && empty) throw new ExpressionError("asks with === whether a variable was ever set (void or null), which Story cannot tell");
    return {kind: "binary", op, left, right};
  }

  private binary(minimum: number): ExpressionNode {
    let left = this.unary();
    for (;;) {
      const token = this.tokens[this.index]!;
      const found = this.operator(token);
      if (found === undefined || this.rank(found) < minimum) return left;
      const strict = token.text === "===" || token.text === "!==";
      const op = this.take(token, found);
      const right = this.binary(this.rank(op) + 1);
      if (this.dialect !== "python" || !comparisons.has(op)) { left = this.node(op, left, right, strict); continue; }
      // Python chains comparisons: `1 < x < 5` is `1 < x and x < 5` (the
      // middle operand is read once there; here it has no side effects,
      // since calls are refused).
      let chain = this.node(op, left, right);
      let middle = right;
      for (;;) {
        const next = this.tokens[this.index]!;
        const nextFound = this.operator(next);
        if (nextFound === undefined || !comparisons.has(nextFound)) break;
        const nextOp = this.take(next, nextFound);
        const operand = this.binary(this.rank(nextOp) + 1);
        chain = this.node("and", chain, this.node(nextOp, middle, operand));
        middle = operand;
      }
      left = chain;
    }
  }

  private unary(): ExpressionNode {
    const token = this.tokens[this.index]!;
    if (token.kind === "op" && token.text === "!") {
      this.index += 1;
      return {kind: "unary", op: "not", operand: this.unary()};
    }
    // Python's `not` binds looser than comparisons: `not a == b` is `not (a == b)`
    // (and tighter than `and`/`or`: `not a and b` is `(not a) and b`).
    if (this.dialect === "python" && token.kind === "name" && token.text === "not") {
      this.index += 1;
      return {kind: "unary", op: "not", operand: this.binary(precedence["=="])};
    }
    if (token.kind === "op" && (token.text === "-" || token.text === "+")) {
      this.index += 1;
      const operand = this.unary();
      if (token.text === "+") return operand;
      if (operand.kind === "literal" && typeof operand.value === "number") return {kind: "literal", value: -operand.value};
      return {kind: "unary", op: "negate", operand};
    }
    return this.primary();
  }

  private primary(): ExpressionNode {
    const token = this.tokens[this.index]!;
    this.index += 1;
    if (token.kind === "number" || token.kind === "string") return {kind: "literal", value: token.value!};
    if (token.kind === "(") {
      const inner = this.binary(1);
      if (this.tokens[this.index]?.kind !== ")") throw new ExpressionError("missing ')'");
      this.index += 1;
      return inner;
    }
    if (token.kind === "name") {
      const literal = this.dialect === "tjs"
        ? ({true: true, false: false, void: null, null: null} as Record<string, Literal>)[token.text]
        : ({True: true, False: false, None: null} as Record<string, Literal>)[token.text];
      if (literal !== undefined) return {kind: "literal", value: literal};
      if (this.tokens[this.index]?.kind === "(") throw new ExpressionError(`${token.text}(...) is a call; calls have no Story equivalent`);
      const mapped = this.names(token.text);
      if ("error" in mapped) throw new ExpressionError(mapped.error);
      return {kind: "variable", name: mapped.name};
    }
    throw new ExpressionError(token.kind === "end" ? "the expression ends early" : `unexpected '${token.text}'`);
  }
}

export function parseForeignExpression(source: string, dialect: Dialect, names: NameMapper): ExpressionNode {
  const trimmed = source.trim();
  if (trimmed === "") throw new ExpressionError("the expression is empty");
  return new Parser(tokenize(trimmed, dialect), dialect, names).parse();
}

/** One assignment statement (`f.a = 1`, `x += 2`, `f.n++`). */
export interface ForeignAssignment {
  readonly name: string;
  readonly op: "=" | "+=" | "-=";
  readonly value: ExpressionNode;
}

export function parseForeignAssignment(source: string, dialect: Dialect, names: NameMapper): ForeignAssignment {
  const text = source.trim().replace(/;$/u, "").trim();
  const increment = /^(?:(\+\+|--)\s*([\p{L}_$][\p{L}\p{N}_$.]*)|([\p{L}_$][\p{L}\p{N}_$.]*)\s*(\+\+|--))$/u.exec(text);
  if (increment !== null && dialect === "tjs") {
    const target = names((increment[2] ?? increment[3])!);
    if ("error" in target) throw new ExpressionError(target.error);
    return {name: target.name, op: (increment[1] ?? increment[4]) === "++" ? "+=" : "-=", value: {kind: "literal", value: 1}};
  }
  const match = /^([\p{L}_$][\p{L}\p{N}_$]*(?:\s*\.\s*[\p{L}_$][\p{L}\p{N}_$]*)*)\s*(\+=|-=|=)(?!=)\s*(.+)$/su.exec(text);
  if (match === null) throw new ExpressionError("not a simple assignment");
  const target = names(match[1]!.replace(/\s+/gu, ""));
  if ("error" in target) throw new ExpressionError(target.error);
  return {name: target.name, op: match[2] as "=" | "+=" | "-=", value: parseForeignExpression(match[3]!, dialect, names)};
}

function literalType(value: Literal): ValueType | undefined {
  if (typeof value === "boolean") return "boolean";
  if (typeof value === "string") return "string";
  if (typeof value === "number") return Number.isInteger(value) ? "integer" : "number";
  return undefined;
}

interface VariableUse {
  scope: "session" | "profile";
  readonly assigned: Set<ValueType>;
  readonly compared: Set<ValueType>;
  explicitDefault?: Literal;
  note?: string;
}

/** What the importer learned about each Story variable, and the types it settles on. */
export class VariableTable {
  private readonly uses = new Map<string, VariableUse>();
  private frozen = false;

  private use(name: string): VariableUse {
    let use = this.uses.get(name);
    if (use === undefined) this.uses.set(name, use = {scope: "session", assigned: new Set(), compared: new Set()});
    return use;
  }

  /** Freeze after the first pass: types no longer change. */
  freeze(): void { this.frozen = true; }

  declare(name: string, scope: "session" | "profile", note?: string): void {
    const use = this.use(name);
    if (scope === "profile") use.scope = "profile";
    if (note !== undefined) use.note = note;
  }

  setDefault(name: string, value: Literal): void {
    const use = this.use(name);
    use.explicitDefault ??= value;
    const type = literalType(value);
    if (!this.frozen && type !== undefined) use.assigned.add(type);
  }

  noteAssignment(assignment: ForeignAssignment): void {
    const use = this.use(assignment.name);
    if (this.frozen) return;
    if (assignment.op !== "=") { use.assigned.add("integer"); return; }
    const type = this.typeOfNode(assignment.value);
    if (type !== undefined) use.assigned.add(type);
  }

  /** Records variables an expression reads and what they are compared with. */
  noteExpression(node: ExpressionNode): void {
    if (node.kind === "variable") { this.use(node.name); return; }
    if (node.kind === "unary") { this.noteExpression(node.operand); return; }
    if (node.kind === "literal") return;
    this.noteExpression(node.left);
    this.noteExpression(node.right);
    if (this.frozen) return;
    const pairs: [ExpressionNode, ExpressionNode][] = [[node.left, node.right], [node.right, node.left]];
    for (const [side, other] of pairs) {
      if (side.kind !== "variable") continue;
      const type = other.kind === "literal" ? literalType(other.value) : undefined;
      if (type !== undefined) this.use(side.name).compared.add(type);
      else if (["+", "-", "*", "/", "%", "<", "<=", ">", ">="].includes(node.op)) this.use(side.name).compared.add("integer");
    }
  }

  has(name: string): boolean { return this.uses.has(name); }

  /** The game variables (not the names scoped to a subroutine). */
  names(): string[] { return [...this.uses.keys()].filter((name) => !name.includes("\u0001")).sort(); }

  scope(name: string): "session" | "profile" { return this.uses.get(name)?.scope ?? "session"; }

  note(name: string): string | undefined { return this.uses.get(name)?.note; }

  /** The settled type: strings win, then fractions, numbers over booleans (true = 1). */
  type(name: string): ValueType {
    const use = this.uses.get(name);
    if (use === undefined) return "integer";
    const all = new Set([...use.assigned, ...use.compared]);
    if (all.has("string")) return "string";
    if (all.has("number")) return "number";
    if (all.has("integer")) return "integer";
    if (all.has("boolean")) return "boolean";
    return "integer";
  }

  /** The default, converted to the settled type. */
  defaultValue(name: string): Literal {
    const type = this.type(name);
    const value = this.uses.get(name)?.explicitDefault;
    return convertLiteral(value ?? null, type);
  }

  /** `[var name=default ...]`, with type and scope only where they differ from what the default implies. */
  declaration(name: string): string {
    const type = this.type(name);
    const value = this.defaultValue(name);
    const implied = literalType(value) ?? "string";
    return `[var ${name}=${literalText(value)}${implied === type ? "" : ` type=${type}`}${
      this.scope(name) === "profile" ? " scope=profile" : ""}]`;
  }

  typeOfNode(node: ExpressionNode): ValueType | undefined {
    switch (node.kind) {
      case "literal": return literalType(node.value);
      case "variable": return this.frozen || this.uses.get(node.name)?.assigned.size ? this.type(node.name) : undefined;
      case "unary": return node.op === "not" ? "boolean" : this.typeOfNode(node.operand);
      case "binary":
        if (["==", "!=", "<", "<=", ">", ">="].includes(node.op)) return "boolean";
        if (node.op === "or" || node.op === "and") {
          // Python and TJS give one of the two values, true/false only for true/false ones.
          const left = this.typeOfNode(node.left), right = this.typeOfNode(node.right);
          return left === right ? left : left === undefined || right === undefined ? undefined : "boolean";
        }
        {
          const left = this.typeOfNode(node.left), right = this.typeOfNode(node.right);
          if (node.op === "+" && (left === "string" || right === "string")) return "string";
          if (left === "number" || right === "number" || node.op === "/") return "number";
          return "integer";
        }
    }
  }
}

export function convertLiteral(value: Literal, type: ValueType): Literal {
  switch (type) {
    case "boolean": return value === null ? false : typeof value === "boolean" ? value
      : typeof value === "number" ? value !== 0 : value !== "";
    case "integer": return value === null ? 0 : typeof value === "boolean" ? (value ? 1 : 0)
      : typeof value === "number" ? Math.trunc(value) : Number.isInteger(Number(value)) ? Number(value) : 0;
    case "number": return value === null ? 0 : typeof value === "boolean" ? (value ? 1 : 0)
      : typeof value === "number" ? value : Number.isFinite(Number(value)) ? Number(value) : 0;
    case "string": return value === null ? "" : String(value);
  }
}

export function literalText(value: Literal): string {
  if (typeof value === "string") return JSON.stringify(value);
  if (value === null) return "null";
  return String(value);
}

const binaryText: Readonly<Record<BinaryOp, string>> = {
  or: "||", and: "&&", "==": "==", "!=": "!=", "<": "<", "<=": "<=", ">": ">", ">=": ">=",
  "+": "+", "-": "-", "*": "*", "/": "/", "%": "%",
};

function fits(wanted: ValueType, given: ValueType): boolean {
  return wanted === given || (wanted === "number" && given === "integer");
}

/** Python's and TJS's `a or b` / `a and b` on values that are not true/false: it picks one of them. */
function picksValue(node: ExpressionNode, table: VariableTable): boolean {
  if (node.kind === "unary") return picksValue(node.operand, table);
  if (node.kind !== "binary") return false;
  if ((node.op === "or" || node.op === "and") &&
      (table.typeOfNode(node.left) !== "boolean" || table.typeOfNode(node.right) !== "boolean")) return true;
  return picksValue(node.left, table) || picksValue(node.right, table);
}

/**
 * The Story line for one assignment: `[set x=1]`, `[add x 2]`, or `[set x =
 * ...]` for any calculation the expression language has. Throws an
 * ExpressionError (the line is then left untranslated and reported) for
 * what would compile but mean something else: `a or b` choosing a value,
 * and a value of another type than the variable's.
 */
export function assignmentLine(table: VariableTable, writer: ExpressionWriter, assignment: ForeignAssignment): string {
  table.noteAssignment(assignment);
  const {op, value} = assignment;
  const type = table.type(assignment.name);
  const name = writtenName(assignment.name);
  if (picksValue(value, table))
    throw new ExpressionError("uses or/and to pick one of two values; a Story calculation's || and && only give true or false");
  if (op !== "=") {
    if (type !== "integer" && type !== "number")
      throw new ExpressionError(`adds to ${name}, which holds ${type === "string" ? "text" : "true/false"}`);
    if (value.kind === "literal" && typeof value.value === "number" && Number.isInteger(value.value) && type === "integer")
      return `[add ${name} ${op === "+=" ? value.value : -value.value}]`;
    const given = table.typeOfNode(value);
    if (given !== undefined && !fits(type, given)) throw new ExpressionError(`adds a ${given} value to ${name} (${type})`);
    return `[set ${name} = ${name} ${op === "+=" ? "+" : "-"} ${writer.value(value, precedence["+"] + 1)}]`;
  }
  if (value.kind === "literal") return `[set ${name}=${writer.value(value, 0, type)}]`;
  const given = table.typeOfNode(value);
  if (given !== undefined && !fits(type, given))
    throw new ExpressionError(`gives a ${given} value, but ${name} holds ${type === "string" ? "text" : type}`);
  if (value.kind === "binary" && (value.op === "+" || value.op === "-") && value.left.kind === "variable" &&
      value.left.name === assignment.name && value.right.kind === "literal" && typeof value.right.value === "number" &&
      Number.isInteger(value.right.value) && type === "integer")
    return `[add ${name} ${value.op === "+" ? value.right.value : -value.right.value}]`;
  // Any other calculation, a copy of another variable included: [set x = y].
  return `[set ${name} = ${writer.value(value, 0, type)}]`;
}

/** Writes expressions with the settled variable types. */
export class ExpressionWriter {
  constructor(private readonly table: VariableTable) {}

  private type(node: ExpressionNode): ValueType {
    if (node.kind === "literal") return literalType(node.value) ?? "integer";
    return this.table.typeOfNode(node) ?? "integer";
  }

  /** A Story condition: always boolean. */
  condition(node: ExpressionNode): string {
    return this.boolean(node, 0);
  }

  private boolean(node: ExpressionNode, parent: number): string {
    if (node.kind === "unary" && node.op === "not") {
      const operand = node.operand;
      const type = this.type(operand);
      if (type === "boolean") return `!${this.wrapUnary(this.boolean(operand, 7), operand)}`;
      return this.wrap(`${this.value(operand, 3)} == ${this.zero(type)}`, 3, parent);
    }
    if (node.kind === "binary" && (node.op === "and" || node.op === "or")) {
      const own = precedence[node.op];
      return this.wrap(`${this.boolean(node.left, own)} ${binaryText[node.op]} ${this.boolean(node.right, own + 1)}`, own, parent);
    }
    const type = this.type(node);
    if (type === "boolean") return this.value(node, parent);
    if (node.kind === "literal") return String(convertLiteral(node.value, "boolean"));
    return this.wrap(`${this.value(node, 3)} != ${this.zero(type)}`, 3, parent);
  }

  private zero(type: ValueType): string { return type === "string" ? "\"\"" : type === "boolean" ? "false" : "0"; }

  private wrap(text: string, own: number, parent: number): string {
    return own < parent ? `(${text})` : text;
  }

  private wrapUnary(text: string, node: ExpressionNode): string {
    return node.kind === "binary" && !text.startsWith("(") ? `(${text})` : text;
  }

  /** A value expression (compared, computed). */
  value(node: ExpressionNode, parent = 0, expected?: ValueType): string {
    switch (node.kind) {
      case "literal": return literalText(expected === undefined ? (node.value ?? 0) : convertLiteral(node.value, expected));
      case "variable": return writtenName(node.name);
      case "unary":
        if (node.op === "not") return this.boolean(node, parent);
        return `-${this.wrapUnary(this.value(node.operand, 7), node.operand)}`;
      case "binary": {
        if (node.op === "and" || node.op === "or") return this.boolean(node, parent);
        const own = precedence[node.op];
        let left = node.left, right = node.right;
        let leftExpected: ValueType | undefined, rightExpected: ValueType | undefined;
        if (["==", "!=", "<", "<=", ">", ">="].includes(node.op)) {
          // A literal takes the type of the variable it is compared with.
          if (left.kind === "literal" && right.kind !== "literal") leftExpected = this.type(right);
          if (right.kind === "literal" && left.kind !== "literal") rightExpected = this.type(left);
        } else {
          // Story calculates with numbers and joins text with +; Python and TJS
          // also multiply text and count true as 1, which would not compile.
          const types = [this.table.typeOfNode(left), this.table.typeOfNode(right)];
          const joins = node.op === "+" && types.includes("string") && types.every((type) => type === undefined || type === "string");
          if (!joins && types.some((type) => type === "string" || type === "boolean"))
            throw new ExpressionError(`calculates (${binaryText[node.op]}) with text or true/false, which a Story calculation cannot`);
        }
        return this.wrap(`${this.value(left, own, leftExpected)} ${binaryText[node.op]} ${this.value(right, own + 1, rightExpected)}`, own, parent);
      }
    }
  }
}

/**
 * The letters of a foreign name as a Story variable spells them: read in
 * NFKC as Story reads names (full-width `ＨＰ` is `HP`); letters, marks
 * and digits of every script and `_` are kept; anything else is spelled
 * `_uXXXX`. It may start with a digit (put it after a prefix).
 */
export function storyNameSpelling(value: string): string {
  return Array.from(value.normalize("NFKC"), (character) =>
    character !== "." && character !== "-" && isStoryName(`a${character}`) ? character
      : `_u${character.codePointAt(0)!.toString(16).toUpperCase().padStart(4, "0")}`).join("");
}

/**
 * A Story variable or character alias for a foreign name (storyNameSpelling),
 * `v`-prefixed when it would not be a variable name (a leading digit).
 * ASCII names come out exactly as `safeIdentifier` spells them.
 */
export function storyNameOf(value: string): string {
  const spelled = storyNameSpelling(value);
  return isStoryVariableName(spelled) ? spelled : `v${spelled}`;
}

/** Stable identifier spelling of any name: ASCII letters, digits and `_` kept, the rest as `_uXXXX`. */
export function safeIdentifier(value: string): string {
  const spelled = Array.from(value, (character) => /^[A-Za-z0-9_]$/u.test(character) ? character
    : `_u${character.codePointAt(0)!.toString(16).toUpperCase().padStart(4, "0")}`).join("");
  return /^[A-Za-z0-9]/u.test(spelled) ? spelled : `v${spelled}`;
}
