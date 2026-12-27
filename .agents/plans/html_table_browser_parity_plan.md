# HTML Table Browser Parity Plan

Status: proposed follow-up to "Use the browser defaults for HTML table spacing", 2026-12-27.

## Goal

Close three remaining differences between `UIHTMLTable` and browsers:

1. A table without a width fills its parent. Browsers shrink it to its content.
2. `border-collapse: collapse` removes the spacing, but does not merge adjacent borders.
3. Row and row group backgrounds cover the spacing between cells. Browsers leave it unpainted.

Each phase is independent, has its own tests, and can be committed on its own. The order is by how
visible the difference is on real pages.

## Current State

- `getHTMLBasicDefaultsCSS()` sets `border-spacing: 2dp`, `border-collapse: separate`, and
  `padding: 1dp` for cells.
- `UIHTMLTable::updateCellSpacing()` resolves the spacing: document styles, then the `cellspacing`
  attribute, then the defaults. Collapsed tables use zero.
- `TableLayouter` computes column widths, places cells in rows, and makes row groups enclose their
  rows.
- `UIHTMLTable.spacingMatchesBrowsers` compares boxes with the ones that Chromium reports. New tests
  should follow it.

## Reference Measurements

Chromium, device scale factor 1, `body { margin: 0; width: 400px }`. `i` is a 30x10 block and `b` a
500x10 block. Default spacing and padding apply unless stated.

| Case | Result |
| --- | --- |
| Two `i` cells, no width | 70 wide |
| Long text, no width | 400 wide, text wraps |
| One `b` cell, no width | 506 wide, overflows the body |
| One `i` cell, `margin: 0 auto` | 36 wide at x = 182 |
| One `i` cell, `width: 50%` | 200 wide |
| `i` and `b` cells, `table-layout: fixed`, no width | 540 wide: the auto algorithm applies |
| Two `i` cells, `width: 20px` | 70 wide: the content minimum wins |
| 2px borders on table and cells, separate, two cells | table 82x24, cells 36x16 at x = 4 and 42 |
| Same, collapsed, two rows | table 70x30, cells 34x14 at x = 1 and 35, y = 1 and 15 |
| Collapsed, first cell with `border-right-width: 6px` | table 74x16, both cells 36 wide |
| Collapsed, table with `padding: 20px`, one cell | table 36x16: the padding is ignored |

## Phase 1: Shrink-to-Fit Table Width

Rule (CSS Tables 3, section 3.9.1): with `width: auto`, the used width is
`max( min( available, max-content ), min-content )`. With a definite width, it is
`max( width, min-content )`.

The cause is that the `UIHTMLTable` constructor sets `SizePolicy::MatchParent`, and
`TableLayouter::updateLayout()` then distributes the whole container width.

Work:

1. Resolve the used width in `TableLayouter::updateLayout()`, after `computeIntrinsicWidths()`. The
   available width is the content width of the containing block minus the used margins.
2. Decide how to represent an auto width. `setCSSFloat()` uses `WrapContent` for shrink-to-fit
   floats, and `UIRichText` has a shrink-to-fit branch for floats that computes the same formula.
   Prefer sharing that formula over adding a second one. Check first that `WrapContent` does not
   make parents measure the table with an unlimited width.
3. Keep `MatchParent` when an application sets it explicitly with `layout_width`.
4. Apply the content minimum to definite widths. Today the columns are scaled below their minimum
   (`tableUsedWidth <= totalMin`) and the content is cut.
5. Use the auto column algorithm for `table-layout: fixed` with an auto width.
6. Resolve `margin: auto`, `center` and `align` against the shrunk width.
7. In flex and grid containers, keep the size that the container assigns.

Risks:

- Percentage widths inside the table depend on the table width, which now depends on the content.
  Percentages must contribute nothing to the intrinsic widths, or the layout can loop.
- Nested tables: a cell measured during packing must not change the outer table's width again in
  the same pass. `UIHTMLTable.nestedPerformance` and `assignedCellSizesDoNotReenterMeasurement`
  cover this.
- Markdown tables use the same widgets and will become narrower. Decide whether `MarkdownView`
  should keep full-width tables through its style.

Tests: every "no width" and "width" case of the reference table, a table in a float, in a flex
item, in an auto-width cell, and in RTL.

## Phase 2: Unpainted Spacing

Rule (CSS Tables 3, section 3.7): row and row group backgrounds are positioned on the row or group
box, but painted only behind the cells. The spacing shows the table background.

The rows also span the full table width, while in browsers they start and end at the outer cells.

Work:

1. Give rows and row groups the box of their cells: from the first column's start to the last
   column's end. Update the cell offsets, and the row group exception in
   `spacingMatchesBrowsers`.
2. When the horizontal spacing is not zero, override `drawBackground()` in `UIHTMLTableRow` and the
   row groups to clip the background to each cell's rectangle. Backgrounds must still be positioned
   on the whole row, so gradients and images continue across cells.
3. With zero spacing, keep the current single draw. Collapsed tables are the common case and must
   not pay for this.

Risks: clipping per cell breaks batching. Draw plain colors as one rectangle per cell instead, and
clip only for images and gradients. Check hit testing in the spacing, since the row box shrinks.

Tests: row boxes against Chromium, a golden image with colored rows, groups, a gradient row and a
spanning cell.

## Phase 3: Merged Collapsed Borders

Rule (CSS 2.2, section 17.6.2): adjacent cells share one border, centered on the grid line between
them. When they differ, `hidden` wins, then the wider border, then the style (double, solid, dashed,
dotted, ridge, outset, groove, inset), then the element: cell, row, row group, table.

Work:

1. After collecting the cells, resolve one border for each edge segment of the grid. Store them in
   `TableLayouter`, only for collapsed tables.
2. Layout: each cell gets half of the resolved border at each side as its border width. The table
   gets half of its outer borders, and ignores its own padding.
3. Paint: the table draws the resolved segments once, over the cell backgrounds. Cells, rows and
   groups do not draw their own borders.
4. Resolve again when a border property, the direction, or the row and cell structure changes.
   A change of border color or style only needs a repaint.

Risks:

- The used border width of a cell differs from its computed one. `getPixelsContentOffset()` must
  return the used one without changing what `getPropertyString()` returns.
- Halves of odd widths need one rounding rule at every pixel density, or lines get gaps. Chromium's
  results at a scale factor of 1 and 1.5 should decide it.
- `border-radius` does not apply to collapsed tables.

Decide before starting: whether to support every border style, or only the ones that
`UIBorderDrawable` draws today.

Tests: the collapsed cases of the reference table, conflicts of width, style and element, `hidden`,
spanning cells, RTL, a border color change on hover, and a golden image.

## Out of Scope

- **`rowspan` is not implemented.** Cells with it are laid out as if it were 1, which shifts the
  columns of the following rows. It affects real pages more than Phase 2 or 3 and needs its own
  plan. Phase 3 should index borders by grid position, so that `rowspan` can be added later.
- `caption`, `colgroup`, `col`, `empty-cells`, `visibility: collapse`, and vertical alignment of
  cells.
- The order of a `tfoot` that comes before the `tbody` in the document.

## Verification

For each phase:

1. Get the expected boxes from Chromium with the same HTML, and record them in the test.
2. Run the full unit suite, at the default density and at 1.5.
3. Review every changed golden image next to Chromium before updating it. The Hacker News, old
   Reddit and Markdown fixtures contain tables.
4. Compare the layout time of `UIHTMLTable.nestedPerformance` and the Hacker News fixtures before
   and after.
5. Update section 13 of `docs/articles/ui_html_compatibility.md`.
