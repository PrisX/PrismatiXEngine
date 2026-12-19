# Changelog

## 1.1.0

- Every command declares `"preview": "run"`: the Studio's Preview runs it.
- Declares its data file (`data`) with a schema and a default, so
  `prismatix extension data --init` and the Studio can create it.
- A group's members are chosen from the contacts (`optionsFrom` on
  `groups[].members`), so an editor offers the contacts by name.
- The build ships `Content/Phone`, so `resourceIncludes` is no longer needed.
- The typing dots pulse by the pack's text tag `[phone-typing]`, drawn by
  the Player, instead of a script rewriting them every 0.3 s.
- Its words are the manifest's `strings`, translatable with `prismatix
  l10n`; declares the screen data it publishes (`uiData`). Written for API
  line 0.1 (`apiVersion`).

## 1.0.0

- First release: `[phone.open]`, `[phone.close]`, `[phone.time]`,
  `[phone.reply]`, the `phone.answer` Action and the `phone` screen.
