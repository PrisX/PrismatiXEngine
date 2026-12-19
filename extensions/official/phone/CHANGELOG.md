# Changelog

## Unreleased

- Every command declares `"preview": "run"`: the Studio's Preview runs it.
- Declares its data file (`data`) with a schema and a default, so
  `prismatix extension data --init` and the Studio can create it.
- A group's members are chosen from the contacts (`optionsFrom` on
  `groups[].members`), so an editor offers the contacts by name.

## 1.0.0

- First release: `[phone.open]`, `[phone.close]`, `[phone.time]`,
  `[phone.reply]`, the `phone.answer` Action and the `phone` screen.
