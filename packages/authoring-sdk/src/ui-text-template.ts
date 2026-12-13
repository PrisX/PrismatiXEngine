/**
 * Text templates on screens: a label's text with values in it ("日期：{日期}",
 * "{gold:,} G"), as the Player fills them in (Engine/UI/TextTemplate.h).
 *
 * - `{name}`: a Story variable as a line shows it (`vars.<name>.text`)
 * - `{a.b}`: any UI data path (`vars.hp.percent`, `item.name` in a list item)
 * - `{x:spec}`: a number; `,` groups thousands, `.N` gives N decimals, `%`
 *   shows a 0..1 share as a percent (a name with a spec reads `vars.<name>`)
 * - `{{` and `}}`: a brace shown as text
 */

export interface TextTemplatePlaceholder {
  /** As written, braces included. */
  readonly written: string;
  /** The UI data path the Player reads. */
  readonly path: string;
  /** A bare name: a Story variable. */
  readonly variable: boolean;
  readonly spec?: string;
}

const specPattern = /^,?(?:\.\d{1,2})?%?$/u;
// A UI data path: names of letters, digits and _ (any language), . and [n].
const pathPattern = /^[\p{L}\p{N}_\u0080-\uFFFF]+(?:\.[\p{L}\p{N}_\u0080-\uFFFF]+|\[(?:0|[1-9]\d*)\])*$/u;

/** The placeholders of a template, in order. Text that is not one is left out. */
export function textTemplatePlaceholders(template: string): TextTemplatePlaceholder[] {
  const placeholders: TextTemplatePlaceholder[] = [];
  for (let at = 0; at < template.length; at += 1) {
    const character = template[at]!;
    if ((character === "{" || character === "}") && template[at + 1] === character) { at += 1; continue; }
    if (character !== "{") continue;
    const close = template.indexOf("}", at + 1);
    const nested = template.indexOf("{", at + 1);
    if (close < 0 || (nested >= 0 && nested < close)) continue;
    const inside = template.slice(at + 1, close);
    const colon = inside.indexOf(":");
    const name = (colon < 0 ? inside : inside.slice(0, colon)).trim();
    const spec = colon < 0 ? undefined : inside.slice(colon + 1);
    const validSpec = spec === undefined || (spec !== "" && specPattern.test(spec) &&
      Number(/\.(\d+)/u.exec(spec)?.[1] ?? 0) <= 10);
    if (pathPattern.test(name) && validSpec) {
      const variable = !/[.[]/u.test(name);
      placeholders.push({written: template.slice(at, close + 1),
        path: variable ? `vars.${name}${spec === undefined ? ".text" : ""}` : name,
        variable, ...(spec === undefined ? {} : {spec})});
    }
    at = close;
  }
  return placeholders;
}
