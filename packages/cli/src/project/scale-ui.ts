// A screen an extension brings is drawn at its own design size (the
// Scene's width and height, 1920 x 1080 for the official packs); a game may
// have any resolution. The build scales such a screen to the game's, the
// way the Player scales its stock screens (BuiltinUiPackage ScaleDocument):
// positions and sizes by each axis, font sizes, letter spacing, radii,
// borders, shadows and padding by the smaller factor.

type Json = Record<string, unknown>;

const isObject = (value: unknown): value is Json => value !== null && typeof value === "object" && !Array.isArray(value);

/** A copy of a PrismatiXUIScene document laid out for `width` x `height`; the document itself when it already is. */
export function scaleUiDocument(document: unknown, width: number, height: number): unknown {
  if (!isObject(document) || !Number.isFinite(width) || !Number.isFinite(height) || width <= 0 || height <= 0)
    return document;
  const designWidth = Number(document.width);
  const designHeight = Number(document.height);
  if (!(designWidth > 0) || !(designHeight > 0) || (designWidth === width && designHeight === height)) return document;
  const sx = width / designWidth;
  const sy = height / designHeight;
  const sf = Math.min(sx, sy);
  const round = (value: number) => Math.round(value * 1000) / 1000;
  const scaled = structuredClone(document) as Json;
  scaled.width = width;
  scaled.height = height;
  for (const node of Array.isArray(scaled.nodes) ? scaled.nodes : []) {
    if (!isObject(node)) continue;
    const layout = node.layout;
    if (isObject(layout)) {
      for (const [field, factor] of [["x", sx], ["y", sy], ["width", sx], ["height", sy]] as const) {
        const value = layout[field];
        if (typeof value !== "number") continue;
        // A hairline stays a pixel wide.
        layout[field] = (field === "width" || field === "height") && value >= 1
          ? Math.max(1, round(value * factor)) : round(value * factor);
      }
      if (typeof layout.margin === "number") layout.margin = round(layout.margin * sf);
    }
    const appearance = node.appearance;
    if (isObject(appearance)) {
      for (const field of ["cornerRadius", "shadowBlur", "shadowOffsetX", "shadowOffsetY"])
        if (typeof appearance[field] === "number") appearance[field] = round((appearance[field] as number) * sf);
      if (typeof appearance.borderWidth === "number" && appearance.borderWidth > 0)
        appearance.borderWidth = Math.max(1, round(appearance.borderWidth * sf));
    }
    const properties = node.runtimeProperties;
    if (!isObject(properties)) continue;
    for (const [name, value] of Object.entries(properties)) {
      if ((name === "fontSize" || name === "separation") && typeof value === "number")
        properties[name] = Math.max(1, Math.round(value * sf));
      else if (["letterSpacing", "showOffsetY", "revealDistance", "textShadowOffsetX", "textShadowOffsetY",
        "textShadowBlur"].includes(name) && typeof value === "number")
        properties[name] = round(value * sf);
      else if ((name === "itemExtent" || name === "gap") && isObject(value) && typeof value.x === "number" &&
          typeof value.y === "number")
        properties[name] = {...value, x: round(value.x * sx), y: round(value.y * sy)};
      else if (name === "contentPadding" && Array.isArray(value))
        properties[name] = value.map((item) => typeof item === "number" ? round(item * sf) : item);
      else if (name === "contentPadding" && isObject(value))
        properties[name] = Object.fromEntries(Object.entries(value).map(([key, item]) =>
          [key, typeof item === "number" ? round(item * sf) : item]));
    }
  }
  return scaled;
}
