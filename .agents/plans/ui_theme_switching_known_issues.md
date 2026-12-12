# UI theme switching: known issues

Status: deferred, recorded 2026-12-12 at the end of the Haiku theme and runtime theme switching
work. This note does not authorize implementation. Each item names the observable behaviour, so
a fix can start from a failing test.

## Style cascade

- [ ] A value set from code on a property a theme declares does not survive a theme switch: the
  new theme's declaration replaces it. Decide whether code-set values should act as an inline
  layer above the stylesheet, as in CSS.
- [ ] There is no `:dir()` selector. Themes that need direction-specific rules use the logical
  properties (`*-inline-start`, `start`/`end` positions) instead.

## Layout and sizes

- [ ] A size set from code is clamped to min/max when set, and only the clamped size is kept: if a
  later theme relaxes the limit, the widget does not grow back to the size originally asked for.
- [ ] Widgets inside hidden tabs or closed popups keep a stale layout until shown: a theme switch
  that changes their metrics is only laid out once they become visible.
- [ ] The ecode and eefm tools (`src/tools`) still resize one axis by passing the other axis's
  current size back to the public two-axis setters (`setSize` / `setPixelsSize`). Since those
  setters now set the unit of both axes, the passed-back axis takes the setter's unit. Convert
  them to per-axis resizes where the passed-back axis must keep its unit.
- [ ] The scene actions in `src/eepp/scene/actions/resize*` set both axes; check whether an action
  resizing one axis should keep the other axis's unit.
- [ ] `UILinearLayout` sets its own match-parent size with `setInternalPixelsSize( size )`, which
  marks both axes as pixels even when only one is matched: a linear layout with a match-parent
  width and a fixed 20dp height keeps a 20px height when the density doubles
  (`uilinearlayout.cpp`, the `sizeChanged` block of the horizontal pack). Same as before this
  work; found by the final review.
- [ ] `UIHTMLWidget::updateCSSContentBoxFixedSize` sets the CSS box with `UINode::setPixelsSize`
  on both axes, even when only the width comes from CSS: a code-set dp height turns into pixels
  when `box-sizing` changes, and stays at its old pixel value when the density doubles. Same as
  before this work; found by the final review.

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
