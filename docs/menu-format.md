# In-game menu format

The in-game menu is a tabbed overlay. Keep each option on the page that owns
it: File, Display, Graphics, Controller, Cheats, Music or Developer. A page
may be omitted when it has no rows. Use `XBOX_MENU_ITEM.section` to group
related rows, and keep rows for each section together in their registration
order. Use `enabled()` for actions that require a particular game state; the
row stays visible with its explanation while its control is disabled.

The Switch build draws its own menu from the row tables in
`src/nv2a_dk/nv2a_dk_menu.c`, not from `XBOX_MENU_ITEM`, and Android uses the
same tables. Its pages run Display, Graphics, Controller, Touch (Android),
Music, Graffiti (Android), Achievements, Cheats, Developer and Info, and it
opens on Display. Info takes the place of File. The rules below hold for
both menus.

Android leaves some rows and sections out by their label
(`k_android_skip_rows`, `k_android_skip_sections`), so a label that changes
there changes in those lists too; `tests/menu_pages` checks it.

## Labels and values

- Use short, player-facing labels. Put a restart marker at the end as
  `(Restart)` only when the change is saved now but takes effect on the next
  game start.
- Use checkboxes for on/off settings and a choice control when exactly one
  value is active. The selected value stays visible beside its label.
- Keep page order predictable: common display, graphics and controller
  settings first; diagnostics and experimental options on Developer.
- Use section names that describe the group, such as `Presentation`,
  `Image quality`, `Camera`, `Logging` or `Push-buffer diagnostics`.

## Descriptions and confirmations

- Give each actionable row a `tip` in plain language. Say what changes, what
  the selected value does, and any performance or restart consequence. Aim
  for one or two short sentences.
- Put what a player does first and what they read last: a phone shows about
  three rows at a time. Rules that hold for a whole page go in one help row
  at its end.
- Confirm actions that restart the game, exit, or can affect progress. State
  the consequence in the confirmation text; keep ordinary reversible
  toggles confirmation-free.
- About text uses a heading on its own line, details beginning with `-`, and
  a blank line between sections. Put build or version information first in
  its section.

## Settings behavior

Rows and `options.txt` are two views of the same setting. A row callback
must use the same read and write convention as the option it represents.
Some engine switches are enabled by their presence, so writing `=0` can
turn one on; do not infer a row's state from its numeric value without
checking its parser.
