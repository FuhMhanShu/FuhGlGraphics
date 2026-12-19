# Effect looks

A **look** is a ready-made combination of renderer effects and values, for example *Comic* or *Rainy day*. One click in the
editor (Effects tab, row **Look (preset)**) or one MCP call (`scene_apply_look {"look":"comic"}`) sets it, as **one undo
step**.

| Look (`name`) | What you see |
|---|---|
| `clean` | neutral picture: colors and soft contact shadows only |
| `cinematic` | film look: soft glow, dark corners, a little grain and color fringing |
| `comic` | flat colors with black ink lines |
| `dreamy` | bright, hazy, glowing, lens flare |
| `rainy` | wet ground with puddles and reflections, grey fog, slightly darker |
| `foggy` | thick drifting fog, soft light |
| `sunset` | warm low sun, glow, lens flare (title *Golden hour*) |
| `horror` | dark, grainy, heavy fog, strong dark corners |
| `retro` | few colors, grain, dark corners |

## How a look works

- The **look set** is every effect switch and every parameter that at least one look names (`lookEffectSet()`,
  `lookParamSet()` in `scene/looks.hpp`). Applying a look first switches the whole look set off and puts its parameters
  back to their defaults, then sets the look's own values. So `comic` followed by `rainy` leaves no comic ink behind.
- Everything outside the look set stays as it is: shadow quality and strength, TAA, water, particles, weathering and so on.
- The look is written into the effect stack of the node (default: root). The command stores the whole stack before the
  change; `Ctrl+Z` restores it.
- A value that was changed by hand after the look stays changed until you apply a look again (fine-tuning is normal).

## Tools

```text
render_list_looks {}                    all looks with title, description, effects and values
scene_apply_look {"look":"rainy"}       apply to the root stack (optional "name": node name)
scene_apply_look {"look":"nope"}        -> error: applyLook: unknown look 'nope'
```

The names are case-insensitive. The replay record of the command is `{"cmd":"applyLook","path":"/","look":"comic"}`.

## Add your own look

Add one entry to the table in `src/scene/looks.cpp` (name, title, one sentence, effect list, parameter values). It shows
up in the editor and in `render_list_looks` without further changes; the unit test applies every look of the table.

## Related

[Editor: Effects tab](../editor/user-guide.md#effects-tab), [Console cookbook](../editor/console-cookbook.md),
[Editor automation](../editor/automation.md).
