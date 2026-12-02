# FX view dispatcher (`core/fxview`)

The one owner of the table slots of the firmware's FX page view on the Digitakt II (OS 1.17). An effect that wants a page
of its own, with its own drawing and keys, is a **page adapter**: it provides up to three functions, and this module calls
them from the view's callbacks. Two adapters exist: `core/phrase-ui` (PRISM's page) and `core/loop-display` (Overloop's).
Either, both or neither may be in an image. The Track FX key's view has its slots here too, for `core/rattle` (below).

## Why it exists

The FX view has one draw slot, one key slot and one encoder slot. Before, `core/phrase-ui` wrote its functions into them,
so a second effect could not have a page with keys. Now this module writes the slots once and asks each adapter in turn.

| Slot (anchor) | Function here | What it does |
| --- | --- | --- |
| `cf.page.site.phrase_fx_draw` | `fxv_view_draw` | the stock draw, then every adapter's draw |
| `cf.page.site.phrase_help_draw` | `fxv_help_draw` | the stock help bubble (the title of a page for a moment, the header of a page whose values show), then RELAY's header text (`rtm_help_draw`, any view: a RELAY track's SRC page with SRC held) and CANOPY's (`ip_help_draw`: a CANOPY track's SRC page with SRC held, its sound's source after the stock `Canopy:`), then every adapter's draw with `header_only` |
| `cf.page.site.phrase_fx_key` | `fxv_view_key` | the first adapter that takes the key; else the stock function |
| `cf.page.site.phrase_fx_turn` | `fxv_view_turn` | the first adapter that takes the turn; else the stock function |
| `cf.page.site.phrase_fx_encoder` | `fxv_encoder_interface` | the view's second encoder entry, same as the turn |

The anchors keep their names from the time `core/phrase-ui` owned the slots (`ports/fw/phrase-ui.toml`); their user is
this module.

## The Track FX key's view

The FX key's view (the Track FX page, 12, and its extension page, 36, which the fx service adds: finding 64) is not an FX
view: it is a plain `ParameterPageView` with a table of its own (`0x401f879c` on 1.17; its key and turn are the shared
ParameterPageView handlers the FX view inherits). This module owns its slots too, for one adapter, core/rattle's `rattle_`
(RAT on cell H of the extension page and the RATTLE detail view, docs/plans/rattle-track-fx.md step 3):

| Slot (anchor, `ports/fw/page.toml`) | Function here | What it does |
| --- | --- | --- |
| `cf.page.site.param_page_draw_slot` | `fxv_param_draw` | the stock draw (`cf.page.site.param_page_draw`), then `rattle_fxv_draw` |
| `cf.page.site.param_page_key_slot` | `fxv_param_key` | `rattle_fxv_key`; else the stock function |
| `cf.page.site.param_page_turn_slot` | `fxv_param_turn` | `rattle_fxv_turn`; else the stock function |
| `cf.page.site.param_page_encoder_slot` | `fxv_param_encoder` | the view's second encoder entry, same as the turn |

`fxv_visible_param_view()` is that view while it is on the screen (as `fxv_visible_view()` for the FX view), and
`fxv_help_draw` calls `rattle_help_draw(help, bitmap)` after the stock help view (the detail view's title, or RAT's value
while it turns). Every other page that uses the table runs the stock handlers. The phrase and loop adapters are not called
there.

## The contract of an adapter

`sdk/include/dk/fxview.h`. For a prefix `p` (today `phrase` and `loop`, named in `src/native.c` and as `optional` symbols
in `module.toml`):

```c
int p_fxv_draw(uint8_t *view, uint8_t *bitmap, int header_only); /* 1: this is my page and I painted */
int p_fxv_key(uint8_t *view, uint8_t *event);                    /* 1: taken, the firmware does not see it */
int p_fxv_turn(uint8_t *view, uint8_t *event);                   /* 1: taken */
```

An adapter decides by itself whether the view shows its page (`fxv_page(view)` is the page code; `fxv_visible_view()` is the
FX view when no opaque view covers it) and returns 0 at once when it does not. The functions are weak references: an
adapter that is not in the image costs a test for zero. A third adapter is added by naming its prefix in `src/native.c`
and in the `optional` list.

A page that looks like the stock pages keeps the stock header, title bubble, effect tab and page indicator: it paints only
x 16 to 123 below the header (and what it puts under the tab), and nothing in its `header_only` call. PRISM's and
Overloop's pages do so.

Helpers for adapters: `fxv_key_flags` (the firmware's key flags as `FXV_PRESS`, `FXV_REPEAT`, `FXV_CHORD`, `FXV_RELEASE`),
`fxv_box` and `fxv_text` (top-left coordinates on the 128 x 64 screen, the label font), and the view's own state, as
ParameterPageView keeps it for every stock page: `fxv_values_shown` (FUNC + FX is held: show every value), `fxv_focus_touch`
and `fxv_focus_active` (the stock focus countdown of A to H: a page that takes a turn touches it, and shows that cell's value
while it runs; the anchors `cf.page.site.instrument_focus_touch` and `..._active` on the tracker at `view + 0x94`).

The view and the bitmap are borrowed for the callback only. Nothing here keeps a pointer to a firmware view.

## Checks

The dispatcher has no logic of its own to test on the host: the adapters' models have host tests
(`core/phrase-ui:test-host`, `core/loop-display:test-host`). On the emulated device both pages run through it:
`digikit/prism:test-device--ui` and `digikit/overloop:test-device`; `digikit/prism:test-device--coexistence` has both
adapters in one image. The Track FX key's view: `runtime/platform/rattle/tests/rattle-ui.device.test.ts` and
`rattle-ui-sends.device.test.ts`.
