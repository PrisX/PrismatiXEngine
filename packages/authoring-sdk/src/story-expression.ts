import {normalizeStoryName, storyExpressionNameSource} from "./story-names.js";
import type {GameVariable, JsonPrimitive, JsonValue} from "./types.js";

/** `$name` or a name in any script (story-names.ts); ASCII names read as before. */
const identifierToken = new RegExp(`^\\$?${storyExpressionNameSource}`, "u");

type ExpressionType = GameVariable["type"] | "unknown";

interface ExpressionNodeBase {
  readonly valueType: ExpressionType;
}

interface LiteralNode extends ExpressionNodeBase {
  readonly kind: "literal";
  readonly value: JsonPrimitive;
}

interface VariableNode extends ExpressionNodeBase {
  readonly kind: "variable";
  readonly name: string;
  readonly unresolved: boolean;
}

interface UnaryNode extends ExpressionNodeBase {
  readonly kind: "unary";
  readonly op: "not" | "negate";
  readonly operand: ExpressionNode;
}

interface BinaryNode extends ExpressionNodeBase {
  readonly kind: "binary";
  readonly op: "add" | "subtract" | "multiply" | "divide" | "modulo" |
    "equal" | "not-equal" | "less" | "less-equal" | "greater" |
    "greater-equal" | "and" | "or";
  readonly left: ExpressionNode;
  readonly right: ExpressionNode;
}

interface CallNode extends ExpressionNodeBase {
  readonly kind: "call";
  readonly name: StoryExpressionFunction;
  readonly arguments: readonly ExpressionNode[];
}

type ExpressionNode = LiteralNode | VariableNode | UnaryNode | BinaryNode | CallNode;

/**
 * The functions a Story expression may call. random() and chance() draw from
 * the game's saved random generator, so a load or rollback repeats a draw.
 */
export const storyExpressionFunctions = ["random", "chance", "min", "max", "abs", "floor", "ceil", "round",
  "count", "has", "item", "get", "keys", "pick"] as const;
export type StoryExpressionFunction = (typeof storyExpressionFunctions)[number];

interface Token {
  readonly kind: "identifier" | "literal" | "operator" | "left" | "right" | "comma" | "end";
  readonly text: string;
  readonly value?: JsonPrimitive;
  readonly prefixed?: boolean;
  readonly offset: number;
}

export interface StoryExpressionResult {
  readonly encoded?: string;
  readonly error?: string;
}

const binaryOperators: Readonly<Record<string, {readonly precedence: number; readonly name: BinaryNode["op"]}>> = {
  "||": {precedence: 1, name: "or"},
  or: {precedence: 1, name: "or"},
  "&&": {precedence: 2, name: "and"},
  and: {precedence: 2, name: "and"},
  "==": {precedence: 3, name: "equal"},
  "!=": {precedence: 3, name: "not-equal"},
  "<": {precedence: 4, name: "less"},
  "<=": {precedence: 4, name: "less-equal"},
  ">": {precedence: 4, name: "greater"},
  ">=": {precedence: 4, name: "greater-equal"},
  "+": {precedence: 5, name: "add"},
  "-": {precedence: 5, name: "subtract"},
  "*": {precedence: 6, name: "multiply"},
  "/": {precedence: 6, name: "divide"},
  "%": {precedence: 6, name: "modulo"},
};

function tokenize(source: string): Token[] {
  const tokens: Token[] = [];
  let offset = 0;
  while (offset < source.length) {
    if (/\s/u.test(source[offset]!)) {
      offset += 1;
      continue;
    }
    const start = offset;
    const character = source[offset]!;
    if (character === "(") {
      tokens.push({kind: "left", text: character, offset});
      offset += 1;
      continue;
    }
    if (character === ")") {
      tokens.push({kind: "right", text: character, offset});
      offset += 1;
      continue;
    }
    if (character === ",") {
      tokens.push({kind: "comma", text: character, offset});
      offset += 1;
      continue;
    }
    const pair = source.slice(offset, offset + 2);
    if (["&&", "||", "==", "!=", "<=", ">="].includes(pair)) {
      tokens.push({kind: "operator", text: pair, offset});
      offset += 2;
      continue;
    }
    if (["!", "-", "+", "*", "/", "%", "<", ">"].includes(character)) {
      tokens.push({kind: "operator", text: character, offset});
      offset += 1;
      continue;
    }
    if (character === "\"" || character === "'") {
      const quote = character;
      offset += 1;
      let value = "";
      let closed = false;
      while (offset < source.length) {
        const current = source[offset]!;
        if (current === quote) {
          offset += 1;
          closed = true;
          break;
        }
        if (current === "\\") {
          offset += 1;
          if (offset >= source.length) break;
          const escaped = source[offset]!;
          const escapes: Readonly<Record<string, string>> = {
            n: "\n", r: "\r", t: "\t", "\\": "\\", "\"": "\"", "'": "'",
          };
          value += escapes[escaped] ?? escaped;
          offset += 1;
          continue;
        }
        value += current;
        offset += 1;
      }
      if (!closed) throw new Error(`Unterminated string literal at column ${start + 1}`);
      tokens.push({kind: "literal", text: source.slice(start, offset), value, offset: start});
      continue;
    }
    const number = source.slice(offset).match(/^(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?/u)?.[0];
    if (number !== undefined) {
      const value = Number(number);
      if (!Number.isFinite(value)) throw new Error(`Number is not finite at column ${start + 1}`);
      // A whole number past 2^53 would change on its way to the Player.
      if (/^\d+$/u.test(number) && !Number.isSafeInteger(value))
        throw new Error(`Whole number ${number} is too large at column ${start + 1}; the largest is ${Number.MAX_SAFE_INTEGER}`);
      tokens.push({kind: "literal", text: number, value, offset});
      offset += number.length;
      continue;
    }
    const identifier = source.slice(offset).match(identifierToken)?.[0];
    if (identifier !== undefined) {
      const normalized = identifier.startsWith("$") ? identifier.slice(1) : identifier;
      if (normalized === "true" || normalized === "false") {
        tokens.push({kind: "literal", text: identifier, value: normalized === "true", offset});
      } else if (normalized === "null") {
        tokens.push({kind: "literal", text: identifier, value: null, offset});
      } else if (["and", "or", "not"].includes(normalized)) {
        tokens.push({kind: "operator", text: normalized, offset});
      } else {
        tokens.push({kind: "identifier", text: normalizeStoryName(normalized), prefixed: identifier.startsWith("$"), offset});
      }
      offset += identifier.length;
      continue;
    }
    throw new Error(`Unexpected '${character}' at column ${start + 1}`);
  }
  tokens.push({kind: "end", text: "", offset: source.length});
  return tokens;
}

class Parser {
  private index = 0;

  public constructor(
    private readonly tokens: readonly Token[],
    private readonly variables: ReadonlyMap<string, GameVariable> | undefined,
  ) {}

  public parse(): ExpressionNode {
    const expression = this.parseBinary(1);
    const trailing = this.current();
    if (trailing.kind !== "end") {
      throw new Error(`Unexpected '${trailing.text}' at column ${trailing.offset + 1}`);
    }
    return this.resolveLegacyStringLiterals(expression);
  }

  private current(): Token {
    return this.tokens[this.index] ?? {kind: "end", text: "", offset: 0};
  }

  private consume(): Token {
    const token = this.current();
    this.index += 1;
    return token;
  }

  private parseBinary(minimumPrecedence: number): ExpressionNode {
    let left = this.parseUnary();
    while (true) {
      const token = this.current();
      const operator = token.kind === "operator" ? binaryOperators[token.text] : undefined;
      if (operator === undefined || operator.precedence < minimumPrecedence) break;
      this.consume();
      const right = this.parseBinary(operator.precedence + 1);
      left = this.binary(operator.name, left, right, token);
    }
    return left;
  }

  private parseUnary(): ExpressionNode {
    const token = this.current();
    if (token.kind === "operator" && ["!", "not", "-"].includes(token.text)) {
      this.consume();
      const operand = this.parseUnary();
      const op: UnaryNode["op"] = token.text === "-" ? "negate" : "not";
      if (op === "not" && operand.valueType !== "boolean" && operand.valueType !== "unknown") {
        throw new Error(`Operator '${token.text}' requires a boolean operand`);
      }
      if (op === "negate" && !this.numeric(operand.valueType) && operand.valueType !== "unknown") {
        throw new Error("Unary '-' requires a numeric operand");
      }
      return {kind: "unary", op, operand, valueType: op === "not" ? "boolean" : operand.valueType};
    }
    return this.parsePrimary();
  }

  private parsePrimary(): ExpressionNode {
    const token = this.consume();
    if (token.kind === "literal") {
      const value = token.value ?? null;
      const valueType: ExpressionType = value === null ? "unknown" :
        typeof value === "number" ? (Number.isInteger(value) ? "integer" : "number") :
        typeof value === "boolean" ? "boolean" : "string";
      return {kind: "literal", value, valueType};
    }
    if (token.kind === "identifier" && this.current().kind === "left" && token.prefixed !== true) {
      return this.parseCall(token);
    }
    if (token.kind === "identifier") {
      const descriptor = this.variables?.get(token.text);
      return {
        kind: "variable",
        name: token.text,
        valueType: descriptor?.type ?? "unknown",
        unresolved: this.variables !== undefined && descriptor === undefined && token.prefixed !== true,
      };
    }
    if (token.kind === "left") {
      const expression = this.parseBinary(1);
      const right = this.consume();
      if (right.kind !== "right") throw new Error(`Expected ')' at column ${right.offset + 1}`);
      return expression;
    }
    throw new Error(`Expected an expression at column ${token.offset + 1}`);
  }

  private parseCall(token: Token): CallNode {
    const name = token.text;
    if (!(storyExpressionFunctions as readonly string[]).includes(name)) {
      throw new Error(`Unknown function '${name}'; Story expressions can call ${storyExpressionFunctions.join(", ")}`);
    }
    this.consume();
    const args: ExpressionNode[] = [];
    if (this.current().kind !== "right") {
      while (true) {
        args.push(this.parseBinary(1));
        if (this.current().kind !== "comma") break;
        this.consume();
      }
    }
    const right = this.consume();
    if (right.kind !== "right") throw new Error(`Expected ')' or ',' at column ${right.offset + 1}`);
    return this.call(name as StoryExpressionFunction, args);
  }

  private call(name: StoryExpressionFunction, args: readonly ExpressionNode[]): CallNode {
    const count = name === "random" || name === "has" || name === "item" ? [2, 2]
      : name === "get" ? [2, 3] : name === "min" || name === "max" ? [2, 16] : [1, 1];
    if (args.length < count[0]! || args.length > count[1]!) {
      throw new Error(`${name}() takes ${count[0] === count[1] ? count[0] : `${count[0]} or more`} ${
        count[0] === 1 && count[1] === 1 ? "value" : "values"}, separated by commas`);
    }
    const numericArguments = (): void => {
      for (const argument of args)
        if (!this.numeric(argument.valueType) && argument.valueType !== "unknown")
          throw new Error(`${name}() needs numbers`);
    };
    const literalNumber = (node: ExpressionNode): number | undefined =>
      node.kind === "literal" && typeof node.value === "number" ? node.value
        : node.kind === "unary" && node.op === "negate" && node.operand.kind === "literal" &&
          typeof node.operand.value === "number" ? -node.operand.value : undefined;
    // Lists and tables: count(x), has(x, item or key), item(list, n) (n from
    // 1), get(table, key[, default]) and pick(list), which draws like random().
    const collection = (node: ExpressionNode, kinds: readonly string[]): void => {
      if (node.valueType !== "unknown" && !kinds.includes(node.valueType))
        throw new Error(`${name}() needs a ${kinds.join(" or a ")}`);
    };
    switch (name) {
      case "count":
        collection(args[0]!, ["list", "table"]);
        return {kind: "call", name, arguments: args, valueType: "integer"};
      case "has":
        collection(args[0]!, ["list", "table"]);
        return {kind: "call", name, arguments: args, valueType: "boolean"};
      case "item":
        collection(args[0]!, ["list"]);
        if (args[1]!.valueType !== "integer" && args[1]!.valueType !== "unknown")
          throw new Error("item() needs a whole number: item(list, 1) is the first item");
        return {kind: "call", name, arguments: args, valueType: "unknown"};
      case "get":
        collection(args[0]!, ["table"]);
        return {kind: "call", name, arguments: args, valueType: args[2]?.valueType ?? "unknown"};
      case "keys":
        collection(args[0]!, ["table"]);
        return {kind: "call", name, arguments: args, valueType: "list"};
      case "pick":
        collection(args[0]!, ["list"]);
        return {kind: "call", name, arguments: args, valueType: "unknown"};
      case "random": {
        for (const argument of args)
          if (argument.valueType !== "integer" && argument.valueType !== "unknown")
            throw new Error("random() needs two whole numbers: random(1, 6)");
        const [low, high] = args.map(literalNumber);
        if (low !== undefined && high !== undefined && low > high)
          throw new Error("random() needs the smaller number first: random(1, 6)");
        return {kind: "call", name, arguments: args, valueType: "integer"};
      }
      case "chance": {
        numericArguments();
        const percent = literalNumber(args[0]!);
        if (percent !== undefined && (percent < 0 || percent > 100))
          throw new Error("chance() takes a percentage from 0 to 100");
        return {kind: "call", name, arguments: args, valueType: "boolean"};
      }
      case "min":
      case "max": {
        numericArguments();
        const types = args.map((argument) => argument.valueType);
        return {kind: "call", name, arguments: args, valueType: types.includes("unknown") ? "unknown"
          : types.includes("number") ? "number" : "integer"};
      }
      case "abs":
        numericArguments();
        return {kind: "call", name, arguments: args, valueType: args[0]!.valueType};
      default:
        numericArguments();
        return {kind: "call", name, arguments: args, valueType: "integer"};
    }
  }

  private binary(op: BinaryNode["op"], left: ExpressionNode, right: ExpressionNode, token: Token): BinaryNode {
    if (op === "and" || op === "or") {
      this.require(left, "boolean", token);
      this.require(right, "boolean", token);
      return {kind: "binary", op, left, right, valueType: "boolean"};
    }
    if (["equal", "not-equal"].includes(op)) {
      if (left.valueType !== "unknown" && right.valueType !== "unknown" &&
          left.valueType !== right.valueType && !(this.numeric(left.valueType) && this.numeric(right.valueType))) {
        throw new Error(`Operator '${token.text}' compares incompatible values`);
      }
      return {kind: "binary", op, left, right, valueType: "boolean"};
    }
    if (["less", "less-equal", "greater", "greater-equal"].includes(op)) {
      const comparable = (this.numeric(left.valueType) && this.numeric(right.valueType)) ||
        (left.valueType === "string" && right.valueType === "string") ||
        left.valueType === "unknown" || right.valueType === "unknown";
      if (!comparable) throw new Error(`Operator '${token.text}' requires numeric or string operands`);
      return {kind: "binary", op, left, right, valueType: "boolean"};
    }
    if (op === "add" && left.valueType === "string" && right.valueType === "string") {
      return {kind: "binary", op, left, right, valueType: "string"};
    }
    if ((!this.numeric(left.valueType) && left.valueType !== "unknown") ||
        (!this.numeric(right.valueType) && right.valueType !== "unknown")) {
      throw new Error(`Operator '${token.text}' requires numeric operands`);
    }
    if (op === "modulo" && ((left.valueType !== "integer" && left.valueType !== "unknown") ||
        (right.valueType !== "integer" && right.valueType !== "unknown"))) {
      throw new Error("Operator '%' requires integer operands");
    }
    // Two whole literals: the Player's checked arithmetic would fail, so
    // the compiler reports it (as for a literal division by 0).
    if (left.kind === "literal" && right.kind === "literal" && typeof left.value === "number" &&
        typeof right.value === "number" && Number.isInteger(left.value) && Number.isInteger(right.value) &&
        (op === "add" || op === "subtract" || op === "multiply")) {
      const a = BigInt(left.value);
      const b = BigInt(right.value);
      const result = op === "add" ? a + b : op === "subtract" ? a - b : a * b;
      if (result > 9223372036854775807n || result < -9223372036854775808n)
        throw new Error("Whole number is too large (integer overflow)");
    }
    return {kind: "binary", op, left, right,
      valueType: op === "divide" || left.valueType === "number" || right.valueType === "number" ? "number" : "integer"};
  }

  private require(node: ExpressionNode, type: ExpressionType, token: Token): void {
    if (node.valueType !== type && node.valueType !== "unknown") {
      throw new Error(`Operator '${token.text}' requires ${type} operands`);
    }
  }

  private numeric(type: ExpressionType): boolean {
    return type === "integer" || type === "number";
  }

  private resolveLegacyStringLiterals(node: ExpressionNode): ExpressionNode {
    if (node.kind === "unary") {
      return {...node, operand: this.resolveLegacyStringLiterals(node.operand)};
    }
    if (node.kind === "call") {
      return {...node, arguments: node.arguments.map((argument) => this.resolveLegacyStringLiterals(argument))};
    }
    if (node.kind !== "binary") {
      if (node.kind === "variable" && node.unresolved) {
        throw new Error(`Unknown game variable '${node.name}'`);
      }
      return node;
    }
    let left = this.resolveChild(node.left, node.right, node.op);
    let right = this.resolveChild(node.right, left, node.op);
    left = this.resolveLegacyStringLiterals(left);
    right = this.resolveLegacyStringLiterals(right);
    return {...node, left, right};
  }

  private resolveChild(candidate: ExpressionNode, peer: ExpressionNode, op: BinaryNode["op"]): ExpressionNode {
    if (candidate.kind !== "variable" || !candidate.unresolved ||
        !["equal", "not-equal", "less", "less-equal", "greater", "greater-equal"].includes(op) ||
        peer.valueType !== "string") return candidate;
    return {kind: "literal", value: candidate.name, valueType: "string"};
  }
}

function runtimeExpression(node: ExpressionNode): JsonValue {
  switch (node.kind) {
    case "literal": return {kind: "literal", value: node.value};
    case "variable": return {kind: "variable", name: node.name};
    case "unary": return {kind: "unary", op: node.op, operand: runtimeExpression(node.operand)};
    case "binary": return {
      kind: "binary", op: node.op,
      left: runtimeExpression(node.left), right: runtimeExpression(node.right),
    };
    case "call": return {kind: "call", name: node.name, arguments: node.arguments.map(runtimeExpression)};
  }
}

export function parseStoryExpression(
  source: string,
  variables?: readonly GameVariable[],
): StoryExpressionResult {
  if (source.trim() === "") return {error: "Condition expression is empty"};
  try {
    const index = variables === undefined ? undefined : new Map(variables.map((value) => [value.name, value]));
    const parsed = new Parser(tokenize(source), index).parse();
    if (parsed.valueType !== "boolean" && parsed.valueType !== "unknown") {
      return {error: "Condition expression must produce a boolean value"};
    }
    return {encoded: JSON.stringify(runtimeExpression(parsed))};
  } catch (caught) {
    return {error: caught instanceof Error ? caught.message : "Invalid condition expression"};
  }
}

export interface StoryValueExpressionResult extends StoryExpressionResult {
  /** What the expression produces; `unknown` when a name or `null` hides it. */
  readonly valueType?: GameVariable["type"] | "unknown";
  /** Every variable the expression reads. */
  readonly variables?: readonly string[];
}

/** A literal 0 divisor (`x / 0`, `x % 0`) can never work. */
function literalZeroDivisor(node: ExpressionNode): boolean {
  if (node.kind === "unary") return literalZeroDivisor(node.operand);
  if (node.kind === "call") return node.arguments.some(literalZeroDivisor);
  if (node.kind !== "binary") return false;
  if ((node.op === "divide" || node.op === "modulo") && node.right.kind === "literal" && node.right.value === 0)
    return true;
  return literalZeroDivisor(node.left) || literalZeroDivisor(node.right);
}

function readVariables(node: ExpressionNode, into: Set<string>): void {
  if (node.kind === "variable") into.add(node.name);
  else if (node.kind === "call") for (const argument of node.arguments) readVariables(argument, into);
  else if (node.kind === "unary") readVariables(node.operand, into);
  else if (node.kind === "binary") {
    readVariables(node.left, into);
    readVariables(node.right, into);
  }
}

/**
 * An expression that computes a value (the right-hand side of `[set]`): the
 * same grammar as conditions, any result type.
 */
export function parseStoryValueExpression(
  source: string,
  variables?: readonly GameVariable[],
): StoryValueExpressionResult {
  if (source.trim() === "") return {error: "Expression is empty"};
  try {
    const index = variables === undefined ? undefined : new Map(variables.map((value) => [value.name, value]));
    const parsed = new Parser(tokenize(source), index).parse();
    if (literalZeroDivisor(parsed)) return {error: "Division by zero"};
    const read = new Set<string>();
    readVariables(parsed, read);
    return {encoded: JSON.stringify(runtimeExpression(parsed)), valueType: parsed.valueType,
      variables: [...read]};
  } catch (caught) {
    return {error: caught instanceof Error ? caught.message : "Invalid expression"};
  }
}
