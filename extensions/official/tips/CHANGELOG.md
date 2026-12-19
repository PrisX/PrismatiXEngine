# Changelog

## 1.1.0

- Every command declares `"preview": "run"`: the Studio's Preview runs it.
- Declares its data file (`data`) with a schema and a default, so
  `prismatix extension data --init` and the Studio can create it; the
  build ships its folder, so `resourceIncludes` is no longer needed.
- A TIPS button in the HUD's quick menu (slot `hud.quick-menu`) once
  something is unlocked.
- Its words are the manifest's `strings`, translatable with `prismatix
  l10n`; notices keep `{names}` where the names go.
- Declares the screen data it publishes (`uiData`), so `validate` checks a
  replacement screen's bindings; adds `ext.tips.page`, `ext.tips.pages`,
  `ext.tips.unlockedCount` and each category's `open` and `total` for text
  templates.
- An entry's and a profile's `category` are chosen from the categories
  (`optionsFrom`). Written for API line 0.1 (`apiVersion`).

## 1.0.0

- First release: `[tips.unlock]`, `[profile.reveal]`, `[tips.open]`, the
  `tips.browse` Action and the `tips` screen.
