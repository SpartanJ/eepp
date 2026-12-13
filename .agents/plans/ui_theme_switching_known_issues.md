# UI theme switching: known issues

Status: deferred, recorded 2026-12-12 at the end of the Haiku theme and runtime theme switching
work. This note does not authorize implementation. Each item names the observable behaviour, so
a fix can start from a failing test.

## Style cascade

- [x] Decided how code-set values behave on theme switches. A direct setter changes the
  current value, which a later theme declaration can replace. Inline declarations set with
  `setStyleSheetInlineProperty()` stay on the widget across switches and follow the cascade.
  See the [UI runtime rules](../../docs/articles/ui_runtime_rules.md).
- [x] Added `:dir(ltr)` and `:dir(rtl)` to match the document direction set by markup or
  C++, including inherited direction. The CSS `direction` property controls rendering
  independently. Direction changes refresh affected rules, including ancestor and sibling
  selectors. See [UI direction](../../docs/articles/ui_rtl.md).

## Layout and sizes

- [ ] A size set from code is clamped to min/max when set, and only the clamped size is kept: if a
  later theme relaxes the limit, the widget does not grow back to the size originally asked for.
- [ ] Widgets inside hidden tabs or closed popups keep a stale layout until shown: a theme switch
  that changes their metrics is only laid out once they become visible.
- [x] The ecode and eefm tools (`src/tools`) still resize one axis by passing the other axis's
  current size back to the public two-axis setters (`setSize` / `setPixelsSize`). Done: `UINode`
  has public `setWidth`, `setHeight`, `setPixelsWidth` and `setPixelsHeight`, which replace the
  internal `UISizeAxis`; the tools and eterm's scroll bar use them.
- [x] The scene actions in `src/eepp/scene/actions/resize*` set both axes. Done: `ResizeWidth` and
  `ResizeHeight` resize one axis of a UI node, keeping the other's unit.
- [x] `UILinearLayout` set its own match-parent size with `setInternalPixelsSize( size )`, marking
  both axes as pixels even when only one is matched. Done: layouts that compute some axes (linear,
  relative, flow, grid, `UILayout`, `UIScrollView`, `UIImage` auto-size) keep in pixels only the
  axes they compute (`UIWidget::getMatchParentAxes`), whether or not their value changes; the
  others keep their size and unit, also when a limit as max-width changes them. A density change
  stays silent until its layout pass decides sizes; after it, `UINode::onAfterPixelDensityLayout`
  repairs the live tree level by level from the top, each level followed by a layout pass,
  through the normal setters, what depends on final sizes: anchors (once, from their logical
  distances, which the change does not re-record), dp sizes against their limits, and a scroll
  view matching a parent that is not a layout. A rebind into another scene keeps resolving
  anchors in its density hook.
- [ ] A layout that sizes itself in `updateLayout` (as `UIRelativeLayout` and `UILinearLayout` do,
  through `setInternalPixelsSize`) does not send `OnParentSizeChange` to children that ask for it
  (`enableReportSizeChangeToChildren`). Reading a dirty layout's size through `getSize()` runs that
  pass, so a resize that reads it first sees no change left to report. The one-axis setters read
  the stored size for this reason (`UISceneDensity.OneAxisResizeReachesTheChildrenOfAPendingLayout`);
  the first size event of a dirty layout then shows the other axis as it was before the pending
  layout pass, which follows. Same as before this work.
- [x] `UIHTMLWidget::updateCSSContentBoxFixedSize` set the CSS box on both axes. Done: only the
  axes the CSS sets are set and kept in pixels; the block and table layouters do the same.
- [x] A density change rebuilt a size in dp without its min/max limits: a 200dp height under a
  300px max-height reached 400px at 2× until something resized it. Done: the repair after the
  layout pass fits it, against final parent sizes.
- [x] `UIImage` used the parent's pre-layout size to resolve percentage limits on a density
  change. It now re-fits its auto size against the parent's settled size during the post-layout
  repair.
- [x] A vertical `UILinearLayout` matching its parent's height sized itself twice per pass, with
  two values under a plain parent with padding. Done: its packing uses `getMatchParentHeight()`
  as its growth step does.

## Gradients

- [ ] `radial-gradient()` does not parse extent keywords (`closest-side`, `farthest-corner`, ...),
  `at <position>` or explicit sizes (documented in `docs/articles/css_specification.md`).
- [ ] A gradient hint between stops whose distance is only known when drawn shapes its curve from
  estimated positions, so the transition midpoint can be slightly off.

## Builds

- [ ] The ASan build reports an ODR violation for zlib symbols. Unrelated to this work; the
  source of the duplicate definition was not investigated.

## Windows

- [ ] Widgets are not moved between native windows; a debug assert catches it. Moving one needs
  its per-window density and scene to be reset.
