# Mouse interaction investigation

Bytr uses the mouse wheel to select fields and scroll reviews. The picker ignores the wheel, while its reorder and reload buttons still accept left clicks. The [terminal module](../src/terminal.cppm) converts SGR mouse reports on macOS and Linux and console input records on Windows to the same zero-based terminal coordinates. The current [session](../src/main.cpp) only checks clicks on the last row.

## Recommended extension

Have the renderer record each clickable span alongside the displayed [frame](../src/view.cppm). A span stores a row, starting column, width, action and value. Record the span after clipping or scrolling. This keeps mouse coordinates aligned with text even when labels shrink, the terminal resizes or the field colors change. It also avoids allocating an action for every cell in a large object.

| Click target | Prototype behavior |
|---|---|
| Search result | Open the result. Esc restores the query and selected row. |
| Field in either map | Select the original field ID in both maps. Keep the scroll position if the same field is clicked again. |
| Field in a facts-only record | Select the row. |
| SIMD, cache line or page column | Cycle the setting with the same action as `v`, `c` or `p`. |
| Padding, separators, picker preview and help | Ignore the click. |

The prototype refreshes the displayed frame before processing a click queued behind navigation. A review exposes only its own buttons, so a click cannot pass through to an underlying map. Mouse release events do nothing. The existing preview and confirmation steps still apply.

## Validation

The isolated macOS prototype passed pseudo-terminal checks with color enabled and with `NO_COLOR`. Coverage included both maps, a scrolled result list, search restoration, compact terminals, long arrays, facts-only records, ignored clicks, and review controls. The existing terminal regression suite also passed.

Before enabling the extra bindings by default, test native Windows console coordinates after a resize and Linux terminals with mouse forwarding enabled. Check rapid repeated presses on the reorder buttons, since the confirmation view can place Apply under the previous button.
