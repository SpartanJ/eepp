# CSS Specification

## Introduction

eepp CSS custom implementation is heavily based on the official [CSS standard](https://www.w3.org/TR/CSS/#css).
This document will try to explain the shared features and the current differences with the CSS
specification. Since CSS is widely used and documented, every feature that it's shared with the CSS
standard will be directly linked to the Mozilla CSS documentation. If you are totally new to CSS
please go the [Mozilla CSS portal](https://developer.mozilla.org/en-US/docs/Web/CSS).

## Relevant differences with the CSS standard

eepp uses the same CSS engine for native application widgets and for the HTML compatibility layer,
but the layout model depends on the type of UI being styled.

* Browser layout properties such as `display`, `float`, Flexbox, CSS Grid, and CSS positioning are
  supported by the HTML compatibility layer. They do not define the layout of ordinary native eepp
  application widgets. Native application UI uses eepp layout containers and properties such as
  `layout-width`, `layout-height`, `layout-weight`, and `layout-gravity`. See
  [`ui_authoring.md`](ui_authoring.md) and
  [`ui_html_compatibility.md`](ui_html_compatibility.md).

* CSS inheritance is supported for properties explicitly defined by eepp as inheritable. CSS custom
  properties also inherit through the widget hierarchy. Not every property necessarily has the same
  inheritance semantics as a browser implementation.

* Attribute selectors are supported. For native widgets they operate on properties exposed by the
  widget property system. HTML `data-*` attributes are also available to selectors on HTML widgets.

* When a pseudo-class or other volatile selector stops matching, eepp restores the current
  underlying local or stylesheet declaration. If there is no such declaration, it restores the
  current inherited value or a saved native widget value. Native fallback requires the widget to
  serialize that property through `getPropertyString()`; properties without a serializable native
  value may not roll back. Application changes to a property while a state-dependent declaration
  overrides it have no defined rollback behavior.

* Relative resource URLs are resolved against the relevant stylesheet/document base URI when one is
  available. eepp also supports resource locators for resources already loaded by the application.

* eepp CSS supports the `dp` device-independent pixel unit, together with the eepp-specific rounded
  variants `dpr`, `dprd`, and `dpru`.

* A size is limited by `min-width`, `max-width`, `min-height` and `max-height` when it is set, and
  eepp keeps the limited size, not the one requested: a widget given 500px under `max-width: 300px`
  is 300px wide, and stays 300px wide when the `max-width` goes away. Layout containers size their
  children again whenever they lay them out, so this only shows for sizes set directly, from code
  or by a property such as `width` that nothing sets again. Keeping the requested size is planned.

* A value the application sets on a property that a theme declares is the theme's to replace:
  when the theme changes, the widget gets back the value it had before that theme declared the
  property, not the one set while it did.

* The `:dir()` pseudo-class is not supported yet (planned). Background and foreground positions
  take the `start` and `end` keywords, resolved against the element's direction, for layers that
  must follow it, such as a selection mark at the start of a list row.

* CSS files should always be UTF-8 encoded.

### Flow-relative box properties

`margin-inline-start`, `margin-inline-end`, `padding-inline-start` and `padding-inline-end` stay
distinct declarations until they are resolved against the element direction. When a logical and a
physical declaration resolve to the same physical edge (for example `margin-left` and
`margin-inline-start` in `ltr`), the normal cascade decides: higher specificity wins and, with equal
specificity, the declaration that appears later wins. When the direction changes, the logical value
moves to the opposite edge and the edge it leaves returns to its physical declaration. The
`margin` and `padding` shorthands remain physical.

## CSS Selectors

CSS selectors define the elements to which a set of CSS rules apply.

---

### Basic selectors

#### Universal Selector

[Universal selector](https://developer.mozilla.org/en-US/docs/Web/CSS/Universal_selectors)
selects all elements. Optionally, it may be restricted to a specific namespace or to all namespaces.

Syntax: `* ns|* *|*`

Example: `*` will match all the elements of the document.

---

#### Type Selector

[Type selector](https://developer.mozilla.org/en-US/docs/Web/CSS/Type_selectors) selects all
elements that have the given node name.

Syntax: `elementname`

Example: `widget` will match any `<widget>` element.

---

#### Class Selector

[Class selector](https://developer.mozilla.org/en-US/docs/Web/CSS/Class_selectors) selects all
elements that have the given class attribute.

Syntax: `.classname`

Example: `.index` will match any element that has a class of "index".

---

#### ID Selector

[ID selector](https://developer.mozilla.org/en-US/docs/Web/CSS/ID_selectors) selects an element
based on the value of its id attribute. There should be only one element with a given ID in a
document.

Syntax: `#idname`

Example: `#toc` will match the element that has the ID "toc".

---

### Grouping selectors

#### Selector List

The [selector list](https://developer.mozilla.org/en-US/docs/Web/CSS/Selector_list) `,` is a
grouping method, it selects all the matching nodes.

Syntax: `A, B`

Example: `widget, image` will match both `<widget>` and `<image>` elements.

---

### Combinators

#### Descendant combinator

The [descendant combinator](https://developer.mozilla.org/en-US/docs/Web/CSS/Descendant_combinator)
" " (space) combinator selects nodes that are descendants of the first element.

Syntax: `A B`

Example: `LinearLayout image` will match all `<image>` elements that are inside a `<LinearLayout>`
element.

#### Child combinator

The [child combinator](https://developer.mozilla.org/en-US/docs/Web/CSS/Child_combinator) `>`
selects nodes that are direct children of the first element.

Syntax: `A > B`

Example: `LinearLayout > listbox` will match all `<listbox>` elements that are nested directly
inside a `<LinearLayout>` element.

#### General sibling combinator

The [general sibling combinator](https://developer.mozilla.org/en-US/docs/Web/CSS/General_sibling_combinator)
`~` selects siblings. This means that the second element follows the first (though not necessarily
immediately), and both share the same parent.

Syntax: `A ~ B`

Example: `TextView ~ image` will match all `<image>` elements that follow a `<TextView>`,
immediately or not.

#### Adjacent sibling combinator

The [adjacent sibling combinator](https://developer.mozilla.org/en-US/docs/Web/CSS/Adjacent_sibling_combinator)
`+` selects adjacent siblings. This means that the second element directly follows the first, and
both share the same parent.

Syntax: `A + B`

Example: `TextView + image` will match all `<image>` elements that directly follow an `<TextView>`.

---

## Date/time control styling

Native tags are `DateTimeEdit`, `DatePicker`, `TimePicker`, `DateTimePicker`, and `Calendar`.
Picker button tags are `DatePicker::button` and `DateTimePicker::button`. Calendar subparts
are `Calendar::header`, `::previous`, `::next`, `::title`, `::weekdays`, `::weekday`, `::grid`,
`::day`, and `::today` (each uses the `Calendar` prefix). Day-cell classes are `selected`,
`today`, `outside-month`, and `focused`; unavailable dates use `:disabled`.

The combined popup exposes `DateTimePicker::popup`, `DateTimePicker::time`,
`DateTimePicker::time-up`, and `DateTimePicker::time-down`. Time buttons have segment classes
`hour`, `minute`, `second`, `millisecond`, or `am-pm`. Standard foreground image/size/tint,
font, padding, border, and color properties style these parts:

```css
DateTimePicker { show-seconds: true; minute-step: 15; }
Calendar { font-size: 12dp; min-width: 160dp; min-height: 160dp; }
DateTimePicker::button { foreground-size: 12dp 12dp; cursor: arrow; }
DateTimePicker[allow-editing=false] > DateTimePicker::button { foreground-tint: gray; }
Calendar::day.selected { background-color: #0078d7; color: white; }
```

Calendars fit their text metrics automatically unless an explicit fixed size overrides them.
Seconds and milliseconds default to hidden; changing display settings also updates an open
native date-time popup. Theme icons are CSS-defined inline SVG images sized in `dp`.

In HTML documents, style the `input` host. Anonymous control parts use private light defaults
from the document's user-agent CSS and ignore author rules. HTML temporal constraints use
`min`, `max`, `step`, `required`, `readonly`, and `disabled`, rather than the native bound and
editing properties. See [date/time pickers](ui_date_time_pickers.md) for interactions and APIs,
and [HTML compatibility](ui_html_compatibility.md) for the supported form behavior.

## CSS Properties

eepp CSS properties can be categorized in two big groups: CSS standard properties and eepp CSS
properties.

**Definitions:**

* Property names are *case insensitive*.
* Some properties have aliases.
* All property names that contain dashes (`-`), have aliases without those dashes.
  * For example: `animation-delay` also is `animationDelay`.
  * Other aliases will be clarified in the properties documentation.
* All properties can be used as attributes of the XML node.
  * XML attributes are treated as inline CSS styling.
  * For example:
	* Something like:
	* `LinearLayout {  layout-width: match_parent; layout_height: match_parent; orientation: vertical; }`
	* is similar to (but not equivalent, since specificity of inline CSS is higher):
	* `<LinearLayout layout_width="match_parent" layout_height="match_parent" orientation="vertical"></LinearLayout>`
* CSS standard properties directly linked to the Mozilla docs are fully supported, otherwise a clarification will appear.
* _Applicable to_ will link to the EE::UI::UIWidget that can use that property, and between parenthesis is the CSS element name.

---

### active-section

Selects the active segment of a date/time editor. Values: `none`, `day`, `month`, `year`,
`hour`, `minute`, `second`, `millisecond`, and `am-pm`. The segment must exist in the current
display format; `none` clears segment selection.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [string](#string-data-type)
* Default value: `none`

---

### animation-delay

Read [animation-delay](https://developer.mozilla.org/en-US/docs/Web/CSS/animation-delay) docs.

---

### animation-direction

Read [animation-direction](https://developer.mozilla.org/en-US/docs/Web/CSS/animation-direction) documentation.

---

### animation-duration

Read [animation-duration](https://developer.mozilla.org/en-US/docs/Web/CSS/animation-duration) documentation.

---

### animation-fill-mode

Read [animation-fill-mode](https://developer.mozilla.org/en-US/docs/Web/CSS/animation-fill-mode) documentation.

---

### animation-iteration-count

Read [animation-iteration-count](https://developer.mozilla.org/en-US/docs/Web/CSS/animation-iteration-count) documentation.

---

### animation-name

Read [animation-name](https://developer.mozilla.org/en-US/docs/Web/CSS/animation-name) documentation.

### animation-play-state

Read [animation-play-state](https://developer.mozilla.org/en-US/docs/Web/CSS/animation-play-state) documentation.

---

### animation-timing-function

Read [animation-timing-function](https://developer.mozilla.org/en-US/docs/Web/CSS/animation-timing-function) documentation.

Timing function names are custom, and not the same as the standard. `cubic-bezier()` and `steps()`
follow the standard, including `step-start`, `step-end` and the `start`, `end`, `jump-start`,
`jump-end`, `jump-none` and `jump-both` positions. A `steps()` animation only redraws when it reaches
a new step, and not while its element is hidden, so it suits low frame rate animations. Current
timing functions supported: linear, quadratic-in, quadratic-out, quadratic-in-out,
sine-in, sine-out, sine-in-out, exponential-in, exponential-out, exponential-in-out, quartic-in,
quartic-out, quartic-in-out, circular-in, circular-out, circular-in-out, cubic-in, cubic-out,
cubic-in-out, back-in, back-out, back-in-out, bounce-in, bounce-out, bounce-in-out, elastic-in,
elastic-out, elastic-in-out, none.

---

### allow-editing

Enable or disable editing on input elements. Read-only date/time controls retain text
selection, close an open popup, and mute their calendar button using theme CSS.

* Applicable to: EE::UI::UITextEdit (TextEdit), EE::UI::UITextInput (TextInput),
  EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [boolean](#boolean-data-type)
* Default value: `true`

---

### allow-empty

Allows a date/time editor to have no value. Setting this to `false` initializes an empty
editor from the current date/time, subject to its bounds, and prevents clearing it.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [boolean](#boolean-data-type)
* Default value: `true`

---

### allow-float

On a input that only accept numbers, enables floating point numbers.

* Applicable to: EE::UI::UITextInput (TextInput), EE::UI::UISpinBox (SpinBox::input)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### animation-speed

Sets the loader speed animation.

* Applicable to: EE::UI::UILoader (Loader)
* Data Type: [number](#number-data-type)
* Default value: `0.5`

---

### arc-start-angle

The angle value where a loader progress starts rendering.

* Applicable to: EE::UI::UILoader (Loader)
* Data Type: [number](#number-data-type)
* Default value: `0`

---

### background-color

Read [background-color](https://developer.mozilla.org/en-US/docs/Web/CSS/background-color) documentation.

---

### background-expand

Sets if the element skin background should be expanded to the element dimensions.

* Applicable to: EE::UI::UISlider (Slider), EE::UI::UIScrollBar (ScrollBar)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### background-image

Read [background-image](https://developer.mozilla.org/en-US/docs/Web/CSS/background-image) documentation.

* Applicable to: Any element
* Data Type: [resource-path](#resource-path-data-type)
* Default value: `none`

---

### background-position-x

Read [background-position-x](https://developer.mozilla.org/en-US/docs/Web/CSS/background-position-x) documentation.

**Differences with documentation:**

* eepp adds the `start` and `end` keywords: the left edge in a left-to-right element and the right
  one in a right-to-left element, and the opposite for `end`. An offset after them is measured from
  that edge (`end 2dp`), and the layer moves when the direction changes. They are also accepted in
  the `background-position` and `background` shorthands.

---

### background-position-y

Read [background-position-y](https://developer.mozilla.org/en-US/docs/Web/CSS/background-position-y) documentation.

---

### backtround-repeat

Read [background-repeat](https://developer.mozilla.org/en-US/docs/Web/CSS/background-repeat) documentation.
`space` and `round` values are not supported yet.

* Default value: `no-repeat` (this is different from the CSS standard)

---

### background-tint

Sets the tint color of the background image.

* Applicable to: Any element
* Data Type: [color](#color-data-type)
* Default value: `white`

---

### background-size

Read [background-size](https://developer.mozilla.org/en-US/docs/Web/CSS/background-size) documentation.

---

### blend-mode

Sets the blend mode to the widget.

* Applicable to: Any element
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `add`
  * `alpha`
  * `multiply`
  * `none`
* Default value: `alpha`

### border-bottom-color

Read [border-bottom-color](https://developer.mozilla.org/en-US/docs/Web/CSS/border-bottom-color) documentation.

---

### border-bottom-left-radius

Read [border-bottom-left-radius](https://developer.mozilla.org/en-US/docs/Web/CSS/border-bottom-left-radius) documentation.

---

### border-bottom-right-radius

Read [border-bottom-right-radius](https://developer.mozilla.org/en-US/docs/Web/CSS/border-bottom-right-radius) documentation.

---

### border-bottom-width

Read [border-bottom-width](https://developer.mozilla.org/en-US/docs/Web/CSS/border-bottom-width) documentation.

---

### border-left-color

Read [border-left-color](https://developer.mozilla.org/en-US/docs/Web/CSS/border-left-color) documentation.

---

### border-left-width

Read [border-left-width](https://developer.mozilla.org/en-US/docs/Web/CSS/border-left-width) documentation.

---

### border-right-color

Read [border-right-color](https://developer.mozilla.org/en-US/docs/Web/CSS/border-right-color) documentation.

---

### border-right-width

Read [border-right-width](https://developer.mozilla.org/en-US/docs/Web/CSS/border-right-width) documentation.

---

### border-top-color

Read [border-top-color](https://developer.mozilla.org/en-US/docs/Web/CSS/border-top-color) documentation.

---

### border-top-left-radius

Read [border-top-left-radius](https://developer.mozilla.org/en-US/docs/Web/CSS/border-top-left-radius) documentation.

---

### border-top-right-radius

Read [border-top-right-radius](https://developer.mozilla.org/en-US/docs/Web/CSS/border-top-right-radius) documentation.

---

### border-top-width

Read [border-top-width](https://developer.mozilla.org/en-US/docs/Web/CSS/border-top-width) documentation.

---

### border-type

Defines where the border box is drawn.

* Applicable to: Any element
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `inside`: The border will be drawn inside the content box.
  * `outside`: The border will be drawn outside the content box.
  * `outline`: The border will be drawn in the middle point between the content box and the border width.
* Default value: `inside`

---

### calendar-view

Selects the calendar view: `days`, `months`, or `years`. Changing the view does not select
a date.

* Applicable to: EE::UI::UICalendar (Calendar)
* Data Type: [string](#string-data-type)
* Default value: `days`

---

### change-page-percent

Sets the percentage of scroll of a page that triggers a page change in a ViewPager.

* Applicable to: EE::UI::UIViewPager (ViewPager).
* Data Type: [number](#number-data-type) (normalized between `0` and `1`)
* Default value: `0.33`

---

### checked

Sets as checkbox as checked

* Applicable to: EE::UI::UICheckBox (CheckBox), EE::UI::UIToggleSwitch (ToggleSwitch).
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### check-mode

Checkboxs have two possible interaction modes for changing its checked state.

* Applicable to: EE::UI::UICheckBox (CheckBox).
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `element`: Checked state will change by clicking anywhere in the widget (clicking over text or icon)
  * `button`: Checked state will only change by clicking over the icon
* Default value: `element`

---

### click-step

For any element that has a stepped value change, this sets the step variation for a click to the
element.

* Applicable to: EE::UI::UIScrollBar (ScrollBar), EE::UI::UISlider (Slider), EE::UI::UISpinBox (SpinBox).
* Data Type: [number](#number-data-type)
* Default value:
  * ScrollBar: `0.1`
  * Slider: `0.1`
  * SpinBox: `1`

---

### clip

Specifies how the clipping is applied to the element if clip is enabled.

* Applicable to: Any element
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `none`: No clipping is applied.
  * `content-box`: Clips the content box of the element (means the whole box).
  * `padding-box`: Clips the padding box of the element (the whole box minus the padding).
  * `border-box`: Clips the border box of the element (the content box plus the border).
* Default Value: Varies for each widget/element.

---

### color

Read [color](https://developer.mozilla.org/en-US/docs/Web/CSS/color) documentation.

---

### column-mode

Sets the column mode of a grid layout.
The column mode defines how the size of the column of a grid layout is measured.

* Applicable to: EE::UI::UIGridLayout (GridLayout)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `size`: The column width of each grid child will be defined with a fixed width based on the value of the [column-width](#column-width) length.
  * `weight`: The column width of each grid child will be calculated as a normalized percentage of the total grid width using the [column-weight](#column-weight) value.
* Default value: `weight`

---

### column-margin

Sets the horizontal separation between each element in the grid layout.

* Applicable to: EE::UI::UIGridLayout (GridLayout)
* Data Type: [length](#length-data-type)
* Default value: `0dp`

---

### column-weight

Sets the percentage width of the child elements of a grid layout.
[column-mode](#column-mode) must be `weight` in order to work.

* Applicable to: EE::UI::UIGridLayout (GridLayout)
* Data Type: [number](#number-data-type) (normalized between `0` and `1`)
* Default value: `0.25`

---

### column-width

Sets the width of the child elements of a grid layout.

* Applicable to: EE::UI::UIGridLayout (GridLayout)
* Data Type: [length](#length-data-type)
* Default value: `0`

---

### column-width-mode

Selects how table and tree view column widths are represented and resized.

* Applicable to: EE::UI::UIAbstractTableView (TableView, TreeView)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `pixels`: Column widths are stored as fixed pixel lengths and can extend beyond the available content width.
  * `percentage`: Visible column widths are stored as normalized percentages of the available content width. Resizing a column adjusts an adjacent visible column to preserve the total.
* Default value: `pixels`

---

### column-width-mode-menu

Enables a context menu on table and tree view column headers for switching between pixel and
percentage column width modes.

* Applicable to: EE::UI::UIAbstractTableView (TableView, TreeView)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### cursor

Read [cursor](https://developer.mozilla.org/en-US/docs/Web/CSS/cursor) documentation.

Custom cursors not yet supported (but supported by the engine, only not implemented in the CSS side).

---

### date-format

Sets the date display pattern, or `locale` to use the editor locale. Supported tokens are
`d`/`dd`, `M`/`MM`, and `yy`/`yyyy`; all three date components are required. Single quotes
escape literal text. For example: `date-format: "dd/MM/yyyy";`. This changes display and
editing, while [value](#value) retains ISO serialization.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [string](#string-data-type)
* Default value: `locale`

---

### direction

Sets the UI direction of an element and of every descendant that does not set its own direction.
The direction decides how logical values resolve: `start`/`end` alignments and gravities,
`margin-inline-*`/`padding-inline-*`, `layout-to-start-of`/`layout-to-end-of`, the progression of
horizontal LinearLayout, FlowLayout, Flexbox rows and CSS Grid columns, and the side of
directional parts of standard controls (check box indicators, menu shortcuts and submenu arrows,
tabs, tree indentation). Physical properties such as `margin-left`, `left` or `right` never change
meaning. The element direction is also the default base direction of its text. The HTML `dir`
attribute maps to this property; `dir="auto"` is currently treated as `inherit`.

eepp implements inheritance in the widget tree: the effective direction also follows directions
set from C++ (`UIWidget::setDirection`, `UISceneNode::setDirection`) and changes at runtime without
reloading styles. Directions do not cross document scenes: a `UIWebView` document starts as `ltr`.

* Applicable to: Any element
* Data Type: [string](#string-data-type)
* Value List:
  * `ltr`: Left-to-right.
  * `rtl`: Right-to-left.
  * `inherit`: Use the parent's direction (default).
* Default value: `inherit` (scene roots are `ltr`)
* Aliases: `dir`

---

### disabled

Disables an HTML input when the attribute/property is present, including an empty value.
Disabled temporal inputs are excluded from constraint validation and form submission. This
HTML presence attribute is distinct from the native [enabled](#enabled) boolean property.

* Applicable to: EE::UI::UIHTMLInput (input)
* Data Type: HTML presence attribute
* Default value: _Absent_

---

### disable-editor-flags

Allows disabling specific behavior flags for the code editor component.
Flags set here take precedence over [enable-editor-flags](#enable-editor-flags).
Multiple flags are separated by `|`.

* Applicable to: Any element child of a EE::UI::UICodeEditor (CodeEditor)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * All flags listed in [enable-editor-flags](#enable-editor-flags) can be used here to disable their respective features.
  * `editorfeatures`: Macro Flag - Disables line numbers, whitespace display, folding regions, current line highlight, matching bracket highlight, selection match highlight, color picker, minimap, and find/replace. Resets line breaking and forces the editor to use the default style.
* Default value: _No value_

---

### displayed-month

Sets the calendar month to display using an ISO date (`yyyy-MM-dd`). The day component is
normalized to the first day of that month. Navigation does not change the selected value.

* Applicable to: EE::UI::UICalendar (Calendar)
* Data Type: [string](#string-data-type)
* Default value: Current month for a standalone calendar; picker popups synchronize on opening

---

### display-options

Allows to set what information should be displayed of the current image.
Multiple flags can be set, flags are separated by `|`.

* Applicable to: Any child of a EE::UI::UIImageViewer (ImageViewer)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `name`: Displays the file name
  * `dimensions`: Displays the image dimensions
  * `path`: Displays the file path
  * `gallery_position`: Displays the gallery position of the current image (ex: `4 / 15`)
  * `size`: Displays the file size
  * `type`: Displays the image type
* Default value: _No value_

---

### display-percent

Enables/disables displaying the percentage of progress in the progress bar.

* Applicable to: EE::UI::UIProgressBar (ProgressBar)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### drag-resistance

Sets the amount of drag that is needed to start dragging an element.

* Applicable to: EE::UI::UIViewPager (ViewPager)
* Data Type: [length](#length-data-type)
* Default value: `8dp`

---

### droppable-hovering-color

Sets the foreground color to highlight the current dragged element that its is hovering
an element that accepts a drop of the dragged element.

* Applicable to: EE::UI::UITabWidget (TabWidget), EE::UI::UIRoot (:root)
* Data Type: [color](#color-data-type)
* Default value: `#FFFFFF20`

---

### editable

Enable or disable editing on table and tree view cells.

* Applicable to: EE::UI::UIAbstractView (TableView, TreeView)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### enabled

Sets if the element is enabled

* Applicable to: Any element
* Data Type: [boolean](#boolean-data-type)
* Default value: `true`

---

### enable-editor-flags

Allows enabling specific behavior flags for the code editor component. Multiple flags can be specified, separated by `|`.

* Applicable to: Any element child of a EE::UI::UICodeEditor (CodeEditor)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `linenumber`: Displays line numbers in the gutter.
  * `foldingregion`: Shows code folding regions for collapsing/expanding blocks.
  * `whitespaces`: Renders whitespace characters (spaces, tabs) as visible symbols.
  * `lineendings`: Displays line ending characters (e.g., CR, LF).
  * `highlightcurrentline`: Highlights the background of the current line containing the cursor.
  * `highlightmatchingbracket`: Highlights the bracket matching the one under the cursor.
  * `highlightselectionmatch`: Highlights all occurrences of the selected text in the document.
  * `colorpickeronselection`: Opens a color picker dialog when a color value is selected.
  * `verticalscrollbar`: Enables the vertical scrollbar for scrolling through content.
  * `horizontalscrollbar`: Enables the horizontal scrollbar for scrolling through content.
  * `colorpreview`: Shows a color preview on mouse hover.
  * `interactivelinks`: Enables interaction with clickable hyperlinks within the editor.
  * `displayloader`: Displays a loading indicator while the document is loading.
  * `defaultcontextmenu`: Provides a default context menu with standard editing options.
  * `minimap`: Shows a minimap (overview) of the document on the right side.
  * `autoclosexmltags`: Automatically inserts closing tags in XML/HTML documents.
  * `findreplace`: Enables the find and replace functionality.
  * `showindentationguides`: Displays vertical guides to indicate indentation levels.
  * `linesrelativeposition`: Shows the relative position of lines (e.g., in a diff view).
  * `lockedicon`: Displays a lock icon when the editor is in a locked state.
  * `foldsalwaysvisible`: Keeps fold markers visible even when not hovered.
  * `foldsvisible`: Makes folded code regions visible.
  * `flashcursor`: Enables a flashing animation for the text cursor.
  * `defaultstyle`: Applies the default styling and theme to the editor.
* Default value: _No value_

---

### expand-text

If `true` the inner element for text is expanded to occupy as much horizontal space as possible.

* Applicable to: EE::UI::UIPushButton (PushButton) and any element that extends it: UIMenuItem, UISelectButton (SelectButton), UITableCell , UITableHeaderColumn.
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### first-day-of-week

Sets the first weekday of the calendar: Sunday `0` through Saturday `6`. This controls
the weekday header and day-grid ordering.

* Applicable to: EE::UI::UICalendar (Calendar)
* Data Type: [integer](#integer-data-type)
* Default value: The calendar locale's first weekday

---

### focused-date

Sets the calendar keyboard-focus date using ISO format (`yyyy-MM-dd`). It is clamped to
the calendar bounds and brings its month into view without selecting it.

* Applicable to: EE::UI::UICalendar (Calendar)
* Data Type: [string](#string-data-type)
* Default value: Today for a standalone calendar; picker popups synchronize on opening

---

### font-family

Read [font-family](https://developer.mozilla.org/en-US/docs/Web/CSS/font-family) documentation.

---

### font-size

Read [font-size](https://developer.mozilla.org/en-US/docs/Web/CSS/font-size) documentation.

---

### font-style

Read [font-style](https://developer.mozilla.org/en-US/docs/Web/CSS/font-style) documentation.

---

### font-weight

Read [font-weight](https://developer.mozilla.org/en-US/docs/Web/CSS/font-weight) documentation.

Supported values: `normal`, `bold`, `bolder`, `lighter`, `100`, `200`, `300`, `400`, `500`, `600`,
`700`, `800`, `900`, plus named weights `thin` (100), `extra-light` / `extralight` (200),
`light` (300), `medium` (500), `semi-bold` / `semibold` (600), `extra-bold` / `extrabold` (800),
`black` / `heavy` (900).

Weights >= 600 (SemiBold) set the `Text::Bold` style flag and will resolve to the nearest matching
system font variant when available. The `font` shorthand property also supports the weight token.

---

### fill-color

Sets the fill color of a element.

* Applicable to: EE::UI::UILoader (Loader)
* Data Type: [color](#color-data-type)
* Default value: `white`

---

### flags

Allows to set some very specific flags to the element.
Multiple flags can be set, flags are separated by `|`.

* Applicable to: Any element
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `autosize`: This flag allows the widget/element to resize itself to a minimum size that allows the widget to be fully visible.
  * `clip`: Enables clipping of the element box.
  * `multiselect`: Enables multiple selection on elements that support selection. EE::UI::UIListBox (ListBox) for the moment.
  * `autopadding`: Enables the element to calculate the padding based on the skin size.
  * `reportsizechangetochildren`: When enabled the element will emit a event (`OnParentSizeChange`) to its children reporting the size change of the parent.
* Default value: _No value_

---

### foreground-bottom-left-radius

Same as [border-bottom-left-radius](#border-bottom-left-radius) but for the foreground of the node.

---

### foreground-bottom-right-radius

Same as [border-bottom-right-radius](#border-bottom-right-radius) but for the foreground of the node.

---

### foreground-color

Same as [background-color](#background-color) but for the foreground.

---

### foreground-image

Same as [background-image](#background-image) but for the foreground.

* Applicable to: Any element
* Data Type: [resource-path](#resource-path-data-type)
* Default value: `none`

---

### foreground-position-x

Same as [background-position-x](#background-position-x) but for the foreground.

---

### foreground-position-y

Same as [background-position-y](#background-position-y) but for the foreground.

---

### foreground-repeat

Same as [background-repeat](#background-repeat) but for the foreground.

---

### foreground-size

Same as [background-size](#background-size) but for the foreground.

---

### foreground-tint

Sets the tint color of the foreground image.

* Applicable to: Any element
* Data Type: [color](#color-data-type)
* Default value: `white`

---

### foreground-top-left-radius

Same as [border-top-left-radius](#border-top-left-radius) but for the foreground of the node.

---

### foreground-top-right-radius

Same as [border-top-right-radius](#border-top-right-radius) but for the foreground of the node.

---

### gravity

Sets the horizontal and vertical align of the inner elements/contents of a widget (for example the
text on a TextView). Vertical and horizontal can be set by using `|` as a separator of each rule.

* Applicable to: Any element. This applies at the EE::UI::UIWidget (Widget) level, the base element
  of all widgets. But every widget has it's own behaviour, based on it's own content. Some may not
  do anything.
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `left`: Physical left in every direction.
  * `right`: Physical right in every direction.
  * `start`: Inline-start edge: left in `ltr`, right in `rtl` (see [direction](#direction)).
  * `end`: Inline-end edge: right in `ltr`, left in `rtl`.
  * `center_horizontal`
  * `top`
  * `bottom`
  * `center_vertical`
  * `center`: shorthand of `center_horizontal|center_vertical`
* Default value: Varies on each widget implementation. Widgets that do not set an explicit
  alignment default to `start`, which is `left` in left-to-right contexts.
* Syntax:

```CSS
gravity: center;
gravity: left;
gravity: start|center_vertical;
gravity: left|top;
gravity: center_horizontal|bottom;
```

---

### gravity-owner

Widgets elements can inform that own children position using a special flag on its implementation
(UI_OWNS_CHILDREN_POSITION). Sometimes some layouts may need to override the parent behavior that uses
that flag. This flag will let the layout manage his gravity against its parent in all cases.

* Applicable to: Any layout element.
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### half-slider

Defines how the slider widget should set its movement limits against the slider.
With `half-slider` enabled the button will start and end from its center (and not its border).

The parts of a slider are its track (`Slider::hback`, `Slider::vback`), the part of the track from its
start to the button (`Slider::hfill`, `Slider::vfill`), which shows nothing unless it is styled, and
the button (`Slider::hbutton`, `Slider::vbutton`).

* Applicable to: EE::UI::UISlider (Slider)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### hint

Sets the hint text of an input. This is the equivalen of `placeholder` in HTML.
Usually this property will not be set in the CSS file but in the XML as an attribute or from the
code implementation, but it's available as an option.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: [string](#string-data-type)
* Default value: _No value_

---

### hint-color

Sets the hint font color.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: [color](#color-data-type)
* Default value: `white`

---

### hint-display

Sets the hint display mode.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `always`: Always visible
  * `focus`: Visible on focus
* Default value: `always`

---

### hint-font-family

Sets the hint font family.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: [string](#string-data-type)
* Default value: _No value_

---

### hint-font-size

Sets the hint font size.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: [length](#length-data-type)
* Default value: `12px`

---

### hint-font-style

Sets the hint font style.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `underline`
  * `bold`
  * `italic`
  * `strikethrough`
  * `shadow`: Drops a shadow to the text.
* Default value: _No value_

---

### hint-shadow-color

Sets the hint font shadow color.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: [color](#color-data-type)
* Default value: `#323232E6`

---

### hint-stroke-color

Sets the hint font stroke (the outline) color.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: [color](#color-data-type)
* Default value: `black`

---

### hint-shadow-offset

Sets the hint font shadow offset.

* Applicable to: EE::UI::UITextView (TextView) and any element that holds inside text or extends from a
  TextView. EE::UI::UICheckBox (CheckBox), EE::UI::UIRadioButton (RadioButton), EE::UI::UITextInput
  (TextInput), EE::UI::UIListBoxItem (ListBox::item), EE::UI::UIDropDownList (DropDownList),
  EE::UI::UIPushButton (PushButton), EE::UI::UIToolti
  (Tooltip)
* Data Type: [vector2-length](#vector2-length-data-type)
* Default offset: `1dp 1dp`

---

### hint-stroke-width

Sets the hint font stroke (the outline) width.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: [length](#length-data-type)
* Default value: `0dp`

---

### hour-cycle

Sets the hour cycle for locale-derived time patterns: `locale`, `12`, or `24`. Aliases
`h12` and `h24` are accepted as values. An explicit [time-format](#time-format) defines its
own hour tokens and takes precedence.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [string](#string-data-type)
* Default value: `locale`

---

### hour-step

Sets the positive integer hour increment for stepping the active hour segment, including
date-time popup steppers. Time-only stepping wraps within the day; date-time stepping
carries across date boundaries.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [integer](#integer-data-type)
* Default value: `1`

---

### href

Specifies the link destination of an Anchor element

* Applicable to: EE::UI::UIAnchor (Anchor)
* Data Type: [string](#string-data-type)
* Default value: `0dp`

---

### hscroll-mode

Sets the horizontal scroll mode to any scrollable element.
The mode defines the visibility of the horizontal scroll.

* Applicable to: EE::UI::DropDownList (DropDownList), EE::UI::UIListBox (ListBox),
  EE::UI::UIScrollView (ScrollView), EE::UI::UIWidgetTable (WidgetTable), EE::UI::UITextEdit (TextEdit).
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `auto`: The horizontal scrollbar will be visible only when needed.
  * `on`: The horizontal scrollbar will be always visible.
  * `off`: The horizontal scrollbar will be always hidden.
* Default value: `auto`

---

### icon

Sets an icon to an element that support icons.

* Applicable to: EE::UI::UIImage (Image), EE::UI::UIPushButton (PushButton), EE::UI::UITab (Tab)
* Data Type: [resource-path](#resource-path-data-type)
* Default value: _No value_

---

### icon-size

Sets the cell icon size in table and tree views.

* Applicable to: EE::UI::UIAbstractTableView (TableView, TreeView)
* Data Type: [length](#length-data-type)
* Default value: `12dp`

---

### indent-width

Sets the indentation width for each nesting level in a tree view.

* Applicable to: EE::UI::UITreeView (TreeView)
* Data Type: [length](#length-data-type)
* Default value: `6dp`

---

### indeterminate

Enables/disables indeterminate mode for a loader. Indeterminate mode is used when the progress of
the load can't be determined.

* Applicable to: EE::UI::UILoader (Loader)
* Data Type: [boolean](#boolean-data-type)
* Default value: `true`

---

### inner-widget-orientation

PushButton can contain 3 widgets: the text (textbox), the icon, and a custom extra
item. And with these 3 items does its own layouting. This property allows configuring the order
in which these items are displayed/sorted inside the button.

* Applicable to: EE::UI::UIPushButton (PushButton) and any element that extends it: UIMenuItem, UISelectButton (SelectButton), UITableCell , UITableHeaderColumn.
* Data Type: [string-list](#string-list-data-type)
* Value List (Widget is the custom widget):
  * `widgeticontextbox`: Widget | Icon | TextBox
  * `widgettextboxicon`: Widget | TextBox | Icon
  * `icontextboxwidget`: Icon | TextBox | Widget
  * `iconwidgettextbox`: Icon | Widget | TextBox
  * `textboxiconwidget`: TextBox | Icon | Widget
  * `textboxwidgeticon`: TextBox | Widget | Icon

* Default value: `widgeticontextbox`

---

### input-mode

Sets the input mode of the element.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `normal`: Normal text input.
  * `password`: Password text input (bullets).
* Default value: `normal`

---

### layout-gravity

The layout gravity defines how the element gravitates against its parent (when possible). Gravity
specifies how a component should be placed in its group of cells. Must be one or more (separated by
`|`) of the _value list_ values. This behaves as the [android:layout_gravity](https://developer.android.com/reference/android/widget/LinearLayout.LayoutParams#attr_android:layout_gravity)
XML attribute (for those who are familiar with).

* Applicable to: Any element child of a layout element
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `left`: Push element to the left of its container.
  * `right`: Push element to the right of its container.
  * `start`: Push element to the inline-start edge of its container (left in `ltr`, right in
    `rtl`).
  * `end`: Push element to the inline-end edge of its container (right in `ltr`, left in `rtl`).
  * `center_horizontal`: Push element to the horizontal center of its container.
  * `top`: Push element to the top of its container.
  * `bottom`: Push element to the bottom of its container.
  * `center_vertical`: Place element in the vertical center of its container.
  * `center`: shorthand of `center_horizontal|center_vertical`
* Default value: `start|top` (equivalent to `left|top` in left-to-right contexts). An omitted
  horizontal component is `start`.
* Aliases: `layout_gravity`, `lg`

---

### layout-height

Specifies the basic height of the element. This is a required attribute for any element inside of a
containing layout element that doesn't use any fixed size for its children (ej: EE::UI::UILinearLayout,
EE::UI::UIRelativeLayout). Its value may be a length/dimension (such as `12dp`) for a constant height
or one of the special constants.

* Applicable to: Any element child of a EE::UI::UILinearLayout (LinearLayout) or
  EE::UI::UIRelativeLayout (RelativeLayout)
* Data Type: [length](#length-data-type) or string-list
* Value List: (for the constant values)
  * `match_parent`: The element must be as big as its parent.
  * `wrap_content`: The element should be only big enough to enclose its content (plus padding).
* Default value: `wrap_content`
* Aliases: `layout_height`, `lh`

---

### layout-to-bottom-of

Positions the top edge of this element below the given anchor element ID.
Accommodates top margin of this element and bottom margin of anchor view.

* Applicable to: Any child of a EE::UI::UIRelativeLayout (RelativeLayout)
* Data Type: [string](#string-data-type) (anchor element ID)
* Default value: _No value_
* Aliases: `layout_to_bottom_of`

---

### layout-to-left-of

Positions the right edge of this element to the left of the given anchor element ID.
Accommodates right margin of this element and left margin of anchor element.

* Applicable to: Any child of a EE::UI::UIRelativeLayout (RelativeLayout)
* Data Type: [string](#string-data-type) (anchor element ID)
* Default value: _No value_
* Aliases: `layout_to_left_of`

---

### layout-to-right-of

Positions the left edge of this element to the right of the given anchor element ID. Accommodates
left margin of this element and right margin of anchor element.

* Applicable to: Any child of a EE::UI::UIRelativeLayout (RelativeLayout)
* Data Type: [string](#string-data-type) (anchor element ID)
* Default value: _No value_
* Aliases: `layout_to_right_of`

---

### layout-to-start-of

Logical counterpart of [layout-to-left-of](#layout-to-left-of)/[layout-to-right-of](#layout-to-right-of):
positions this element on the inline-start side of the given anchor element ID. It resolves to
`layout-to-left-of` in `ltr` and to `layout-to-right-of` in `rtl`, using the element's
[direction](#direction), and follows runtime direction changes.

* Applicable to: Any child of a EE::UI::UIRelativeLayout (RelativeLayout)
* Data Type: [string](#string-data-type) (anchor element ID)
* Default value: _No value_
* Aliases: `layout_to_start_of`

---

### layout-to-end-of

Positions this element on the inline-end side of the given anchor element ID. It resolves to
`layout-to-right-of` in `ltr` and to `layout-to-left-of` in `rtl`.

* Applicable to: Any child of a EE::UI::UIRelativeLayout (RelativeLayout)
* Data Type: [string](#string-data-type) (anchor element ID)
* Default value: _No value_
* Aliases: `layout_to_end_of`

---

### layout-to-top-of

Positions the bottom edge of this element above the given anchor element ID.
Accommodates bottom margin of this element and top margin of anchor view.

* Applicable to: Any child of a EE::UI::UIRelativeLayout (RelativeLayout)
* Data Type: [string](#string-data-type) (anchor element ID)
* Default value: _No value_
* Aliases: `layout_to_top_of`

---

### layout-weight

Indicates how much of the remaining space in a `EE::UI::UILinearLayout` (LinearLayout) is allocated
to the element along the layout orientation.

A value of `0` means that the element does not participate in weighted space distribution.
Positive values are treated as **relative weights**. The remaining space is distributed among all
visible children with a positive weight proportionally to each child's weight:

```text
childSize = remainingSpace * childWeight / totalWeight
```

where `totalWeight` is the sum of all positive child weights.

Weights do **not** need to be normalized or sum to `1`. For example, the following weight pairs are
equivalent:

```text
1 / 3
0.25 / 0.75
25 / 75
```

The weight is applied to the axis corresponding to the `LinearLayout` orientation.

For a horizontal `LinearLayout`, the weighted child should normally use:

```text
layout-width: 0;
```

For a vertical `LinearLayout`, the weighted child should normally use:

```text
layout-height: 0;
```

This allows the layout to assign the weighted dimension entirely from the available remaining
space.

* Applicable to: Any element child of a `EE::UI::UILinearLayout` (LinearLayout)
* Data Type: [number](#number-data-type)
* Default value: `0`
* Aliases: `layout_weight`, `lw8`

---

### layout-width

Specifies the basic width of the element. This is a required attribute for any element inside of a
containing layout element that doesn't use any fixed size for its children (ej: EE::UI::UILinearLayout,
EE::UI::UIRelativeLayout). Its value may be a length/dimension (such as `12dp`) for a constant width
or one of the special constants.

* Applicable to: Any element child of a EE::UI::UILinearLayout (LinearLayout) or
  EE::UI::UIRelativeLayout (RelativeLayout)
* Data Type: [length](#length-data-type) or string-list
* Value List: (for the constant values)
  * `match_parent`: The element must be as big as its parent.
  * `wrap_content`: The element should be only big enough to enclose its content (plus padding).
* Default value: `wrap_content`
* Aliases: `layout_width`, `lw`

---

### light-dark

Read [light-dark](https://developer.mozilla.org/en-US/docs/Web/CSS/color_value/light-dark) documentation.

---

### line-spacing

Sets a extra line spacing to the line box.

* Applicable to: Any element child of a EE::UI::UICodeEditor (CodeEditor)
* Data Type: [length](#length-data-type)
* Default value: `0dp`

---

### line-wrap-mode

Specifies the line wrap mode of the element.

* Applicable to: Any element child of a EE::UI::UICodeEditor (CodeEditor)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `word`: Wraps against words.
  * `letter`: Wraps against letters.
  * `nowrap`: Does not wrap.
* Default value: `nowrap`

---

### line-wrap-type

Specifies if line must wrap against its viewport or the defined line breaking column.

* Applicable to: Any element child of a EE::UI::UICodeEditor (CodeEditor)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `viewport`: Wrap against the element viewport.
  * `line_breaking_column`: Wraps against the line breaking column.
* Default value: `viewport`

---

### locked

Enable or disable editing on code editor elements.

* Applicable to: EE::UI::UICodeEditor (TextEdit)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### main-column

Sets the column index that should be prioritized to occupy as much space as possible when auto-columns or auto-expand is enabled.

* Applicable to: EE::UI::UIAbstractTableView (TableView, TreeView)
* Data Type: integer
* Default value: `0`

---

### margin-bottom

Read [margin-bottom](https://developer.mozilla.org/en-US/docs/Web/CSS/margin-bottom) documentation.

* Aliases: `layout_marginBottom`

---

### margin-inline

Shorthand of [margin-inline-start](#margin-inline-start) and [margin-inline-end](#margin-inline-end).
One value sets both edges; two values set start and end. Read
[margin-inline](https://developer.mozilla.org/en-US/docs/Web/CSS/margin-inline) documentation.

---

### margin-inline-end

Flow-relative margin of the inline-end edge: the right margin in `ltr`, the left margin in `rtl`.
Read [margin-inline-end](https://developer.mozilla.org/en-US/docs/Web/CSS/margin-inline-end)
documentation. See [Flow-relative box properties](#flow-relative-box-properties).

* Aliases: `margin-end`, `margin_end`, `layout_marginEnd`

---

### margin-inline-start

Flow-relative margin of the inline-start edge: the left margin in `ltr`, the right margin in `rtl`.
Read [margin-inline-start](https://developer.mozilla.org/en-US/docs/Web/CSS/margin-inline-start)
documentation. See [Flow-relative box properties](#flow-relative-box-properties).

* Aliases: `margin-start`, `margin_start`, `layout_marginStart`

---

### margin-left

Read [margin-left](https://developer.mozilla.org/en-US/docs/Web/CSS/margin-left) documentation.

* Aliases: `layout_marginLeft`

---

### margin-right

Read [margin-right](https://developer.mozilla.org/en-US/docs/Web/CSS/margin-right) documentation.

* Aliases: `layout_marginRight`

---

### margin-top

Read [margin-top](https://developer.mozilla.org/en-US/docs/Web/CSS/margin-top) documentation.

* Aliases: `layout_marginTop`

---

### max

Sets the maximum valid value for HTML `date`, `time`, and `datetime-local` inputs.
Use the input type's ISO value syntax (see [value](#value)). Invalid bounds are ignored.
Out-of-range values report a validation error rather than being silently clamped. Time
ranges with `min` later than `max` wrap across midnight.

* Applicable to: EE::UI::UIHTMLInput (input)
* Data Type: [string](#string-data-type)
* Default value: _No bound_

---

### max-date

Sets the inclusive maximum for native `date` mode using ISO syntax
(`yyyy-MM-dd`). Native editors clamp values to their active mode's bounds. Calendar bounds
also disable unavailable dates.
An empty string removes the bound. If the bounds cross, the opposite bound moves to the
new bound. HTML inputs use [min](#min) and [max](#max) instead.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker),
  EE::UI::UICalendar (Calendar)
* Data Type: [string](#string-data-type)
* Default value: _No bound_

---

### max-datetime

Sets the inclusive maximum for native `datetime` mode using ISO syntax
(`yyyy-MM-ddTHH:mm:ss[.SSS]`). Native editors clamp values to their active mode's bounds.
An empty string removes the bound. If the bounds cross, the opposite bound moves to the
new bound. HTML inputs use [min](#min) and [max](#max) instead.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [string](#string-data-type)
* Default value: _No bound_

---

### max-time

Sets the inclusive maximum for native `time` mode using ISO syntax
(`HH:mm:ss[.SSS]`). Native editors clamp values to their active mode's bounds.
An empty string removes the bound. If the bounds cross, the opposite bound moves to the
new bound. HTML inputs use [min](#min) and [max](#max) instead.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [string](#string-data-type)
* Default value: _No bound_

---

### max-height

Read [max-height](https://developer.mozilla.org/en-US/docs/Web/CSS/max-height) documentation.

---

### max-width

Read [max-width](https://developer.mozilla.org/en-US/docs/Web/CSS/max-width) documentation.

---

### max-edge-resistance

On a view pager the max edge resistance allows to scroll outside the edge limits by a percentage of
the element width/height (depending on the view pager orientation) and automatically go back to the
final position when released.

* Applicable to: EE::UI::UIViewPager (ViewPager)
* Data Type: [number](#number-data-type) (normalized between `0` and `1`)
* Default value: `0`

---

### max-length

Sets the maximum length of an input.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: integer
* Default value: _No value_

---

### max-progress

Sets the maximum number of progress that a loader can have.

* Applicable to: EE::UI::UILoader (Loader)
* Data Type: [number](#number-data-type)
* Default value: `100`

---

### max-tab-width

Sets the maximum tab width accepted in a tab widget.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [length](#length-data-type)
* Default value: `300dp`

---

### max-text-length

Sets the maximum text length in a tab.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: integer
* Default value: `100`

---

### max-value

Sets the maximum value that a range element will hold.

* Applicable to: EE::UI::UISlider (Slider), EE::UI::UIScrollBar (ScrollBar), EE::UI::UISpinBox (SpinBox)
* Data Type: [number](#number-data-type)
* Default value: `1` for Slider and ScrollBar. Float numeric limits for SpinBox.

---

### max-visible-items

Sets the maximum visible items for the list shown by a drop down list or combo box.

* Applicable to: EE::UI::UIDropDownList (DropDownList)
* Data Type: integer
* Default value: `10`

---

### menu-width-mode

Sets how is the dropdown-menu width calculated.

* Applicable to: EE::UI::UIDropDownList (DropDownList), EE::UI::UIComboBox (ComboBox)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `dropdown`: Same width as the dropdown button.
  * `contents`: The length of its contents.
  * `contents-center`: The length of its contents but centered against the dropdown button.
  * `expand-if-needed`: Same width as the dropdown button unless its contents are larger than the dropdown button, in that case it will expand to its contents.
  * `expand-if-needed-center`: Same as `expand-if-needed` but centered against the dropdown button.
* Default value: `dropdown`

---

### min

Sets the minimum valid value for HTML `date`, `time`, and `datetime-local` inputs.
Use the input type's ISO value syntax (see [value](#value)). Invalid bounds are ignored.
Out-of-range values report a validation error rather than being silently clamped. Time
ranges with `min` later than `max` wrap across midnight.

* Applicable to: EE::UI::UIHTMLInput (input)
* Data Type: [string](#string-data-type)
* Default value: _No bound_

---

### min-date

Sets the inclusive minimum for native `date` mode using ISO syntax
(`yyyy-MM-dd`). Native editors clamp values to their active mode's bounds. Calendar bounds
also disable unavailable dates.
An empty string removes the bound. If the bounds cross, the opposite bound moves to the
new bound. HTML inputs use [min](#min) and [max](#max) instead.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker),
  EE::UI::UICalendar (Calendar)
* Data Type: [string](#string-data-type)
* Default value: _No bound_

---

### min-datetime

Sets the inclusive minimum for native `datetime` mode using ISO syntax
(`yyyy-MM-ddTHH:mm:ss[.SSS]`). Native editors clamp values to their active mode's bounds.
An empty string removes the bound. If the bounds cross, the opposite bound moves to the
new bound. HTML inputs use [min](#min) and [max](#max) instead.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [string](#string-data-type)
* Default value: _No bound_

---

### min-time

Sets the inclusive minimum for native `time` mode using ISO syntax
(`HH:mm:ss[.SSS]`). Native editors clamp values to their active mode's bounds.
An empty string removes the bound. If the bounds cross, the opposite bound moves to the
new bound. HTML inputs use [min](#min) and [max](#max) instead.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [string](#string-data-type)
* Default value: _No bound_

---

### min-height

Read [min-height](https://developer.mozilla.org/en-US/docs/Web/CSS/min-height) documentation.

---

### min-icon-size

Sets the minimum size of the icon inside a push button (or any widget that extends from it, for
example a menu item or a tab). It's usually required for the EE::UI::UIMenu (Menu) since the icon
box must have a size if the menu contains items with icons and others without, otherwise the menu
items will be misaligned.

* Applicable to: EE::UI::UIPushButton (PushButton), EE::UI::UIMenuItem (Menu::item),
  EE::UI::UITab (Tab), EE::UI::UISelectButton (SelectButton), EE::UI::UIMenuCheckBox (Menu::checkbox),
  EE::UI::UIMenuSubMenu (Menu::SubMenu)
* Data Type: [vector2-length](#vector2-length-data-type)
* Default value: _No value_

---

### min-tab-width

Sets the minimum width that a tab can have inside a EE::UI::UITabWidget (TabWidget).

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [length](#length-data-type)
* Default value: `32dp`

---

### min-value

Sets the minimum value that a range element will hold.

* Applicable to: EE::UI::UISlider (Slider), EE::UI::UIScrollBar (ScrollBar), EE::UI::UISpinBox (SpinBox)
* Data Type: [number](#number-data-type)
* Default value: `0`

---

### minute-step

Sets the positive integer minute increment when stepping the active minute segment or
using the date-time popup's minute buttons. For example, `minute-step: 15;` advances by
fifteen minutes. This controls the increment, not validation or snapping to multiples.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [integer](#integer-data-type)
* Default value: `1`

---

### min-width

Read [min-width](https://developer.mozilla.org/en-US/docs/Web/CSS/min-width) documentation.

---

### movement-speed

Sets the movement speed in displaced length per second of the progress bar filler.

* Applicable to: EE::UI::UIProgressBar (ProgressBar)
* Data Type: [vector2-length](#vector2-length-data-type)
* Default value: `0dp 0dp`

---

### mirror-on-rtl

Mirrors the element rendering horizontally while its effective [direction](#direction) is `rtl`.
Use it for semantic directional affordances such as back/forward or "next" chevrons. Mirroring is
opt-in so arbitrary images never mirror. It is implemented as a negative horizontal scale around
the element center (hit testing follows it); do not combine it with `scale` on the same element.

* Applicable to: Any element
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### mode

Sets the shared editor mode: `date`, `time`, or `datetime`. The picker classes initialize
their corresponding mode automatically. Values and display formats follow the active mode.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [string](#string-data-type)
* Default value: `date` for DateTimeEdit and DatePicker; `time` for TimePicker; `datetime` for DateTimePicker

---

### numeric

Sets the text input as a numeric input, this means that only numbers will be accepted and
if [allow-float](#allow-float) also is enabled it will allow numeric float numbers.

* Applicable to: EE::UI::UITextInput (TextInput)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### opacity

Read [opacity](https://developer.mozilla.org/en-US/docs/Web/CSS/opacity) documentation.

---

### orientation

Sets the orientation to any element that allows vertical and horizontal orientation.

* Applicable to: EE::UI::UILinearLayout (LinearLayout), EE::UI::UISlider (Slider), EE::UI::UIScrollBar
  (ScrollBar), EE::UI::UIViewPager (ViewPager)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `horizontal`
  * `vertical`
* Default value: `vertical` for LinearLayout, Slider and ScrollBar, `horizontal` for ViewPager

---

### outline-thickness

Sets the outline thickness of the loader spinner.

* Applicable to: EE::UI::UILoader (Loader)
* Data Type: [length](#length-data-type)
* Default value: `8dp`

---

### owns

Indicates the element ID that the Tab element owns. The ownership indicates that the element ID
is going to be shown when the Tab element is selected, and will be closed if the Tab is closed.
The owned element will be automatically resized to the tab widget container size.

* Applicable to: EE::UI::UITab (Tab)
* Data Type: [string](#string-data-type) (element ID)
* Default value: _No value_

---

### padding-bottom

Read [padding-bottom](https://developer.mozilla.org/en-US/docs/Web/CSS/padding-bottom) documentation.

---

### padding-inline

Shorthand of [padding-inline-start](#padding-inline-start) and
[padding-inline-end](#padding-inline-end). One value sets both edges; two values set start and end.

---

### padding-inline-end

Flow-relative padding of the inline-end edge: the right padding in `ltr`, the left padding in
`rtl`. Read [padding-inline-end](https://developer.mozilla.org/en-US/docs/Web/CSS/padding-inline-end)
documentation. See [Flow-relative box properties](#flow-relative-box-properties).

* Aliases: `padding-end`, `padding_end`

---

### padding-inline-start

Flow-relative padding of the inline-start edge: the left padding in `ltr`, the right padding in
`rtl`. Read [padding-inline-start](https://developer.mozilla.org/en-US/docs/Web/CSS/padding-inline-start)
documentation. See [Flow-relative box properties](#flow-relative-box-properties).

* Aliases: `padding-start`, `padding_start`

---

### padding-left

Read [padding-left](https://developer.mozilla.org/en-US/docs/Web/CSS/padding-left) documentation.

---

### padding-right

Read [padding-right](https://developer.mozilla.org/en-US/docs/Web/CSS/padding-right) documentation.

---

### padding-top

Read [padding-top](https://developer.mozilla.org/en-US/docs/Web/CSS/padding-top) documentation.

---

### page-locked

Locks/unlocks the current page in a view pager (locking means that the page cannot be changed and it's
not scrollable).

* Applicable to: EE::UI::UIViewPager (ViewPager)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### page-step

Sets the length value that needs the element to scroll a page. Currently the page step it's not used
by any element but it's a value that can be fetched to implement a page up and down in a scrollable
component.

* Applicable to: EE::UI::UISlider (Slider), EE::UI::UIProgressBar (ProgressBar)
* Data Type: [number](#number-data-type)
* Default value: `0`

---

### popup-open

Exposes whether the calendar popup is currently open as `true` or `false`, for inspection,
binding and attribute selectors. This property is read-only; a declaration does not open
or close the popup. Use the picker API or normal keyboard/mouse interaction.

* Applicable to: EE::UI::UIDatePicker (DatePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### popup-to-root

Sets whether a dropdown or picker popup is parented to the scene root instead of its
parent window container. Popup placement is clamped to the scene's visible viewport.

* Applicable to: EE::UI::UIDropDownList (DropDownList), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### progress

Sets the current progress of any type of progress bar or loader.

* Applicable to: EE::UI::UIProgressBar (ProgressBar), EE::UI::UILoader (Loader)
* Data Type: [number](#number-data-type)
* Default value: `0`

---

### radius

Sets the radius of a loader. This will not change the size of the loader,
only the loader internal size.

* Applicable to: EE::UI::UILoader (Loader)
* Data Type: [length](#length-data-type)
* Default value: `0` (but it will change with the loader layout size)

---

### reverse-draw

Enables/disables the reverse draw order for the element. When enabled the element will draw from
the last child to the first.

* Applicable to: Any element
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### readonly

Makes an HTML input read-only when the attribute/property is present, including an empty
value. Temporal inputs retain text selection but prevent value edits and opening their
popup, and are excluded from constraint validation. Use [allow-editing](#allow-editing)
for native date/time controls.

* Applicable to: EE::UI::UIHTMLInput (input)
* Data Type: HTML presence attribute
* Default value: _Absent_

---

### required

Requires a nonempty value for HTML `date`, `time`, and `datetime-local` inputs during
constraint validation when the attribute/property is present, including an empty value.
Read-only and disabled inputs are excluded from validation. Unlike native
[allow-empty](#allow-empty), this does not initialize or prevent an empty value.

* Applicable to: EE::UI::UIHTMLInput (input)
* Data Type: HTML presence attribute
* Default value: _Absent_

---

### rotation

Sets the element rotation in degrees.

* Applicable to: Any element
* Data Type: [number](#number-data-type)
* Default value: `0`
* Aliases: `rotate`

---

### rotation-origin-point-x

Sets the x-axis rotation origin point relative to the element expressed as a length or a percentage.

* Applicable to: Any element
* Data Type: [length-percentage](#length-percentage-data-type)
* Default value: `center`
* Aliases: `rotate-origin-point-x`

Syntax:

```CSS
rotation-origin-point-x: 50dp;
rotation-origin-point-x: center;
rotation-origin-point-x: 100%;
```

---

### rotation-origin-point-y

Sets the y-axis rotation origin point relative to the element expressed as a length or a percentage.

* Applicable to: Any element
* Data Type: [length-percentage](#length-percentage-data-type)
* Default value: `center`
* Aliases: `rotate-origin-point-y`

Syntax:

```CSS
rotation-origin-point-y: 50dp;
rotation-origin-point-y: center;
rotation-origin-point-y: 100%;
```

---

### row-height

Sets the row height in any element that contains fixed size rows.

* Applicable to: EE::UI::UIListBox (ListBox), EE::UI::UIDropDownList (DropDownList), EE::UI::UIWidgetTable (WidgetTable), EE::UI::UIGridLayout (GridLayout), EE::UI::TableView (TableView), EE::UI::TreeView (TreeView), EE::UI::ListView (ListView)
* Data Type: [length](#length-data-type)
* Default value: Varies on each case. ListBox and DropDownList will guess the value based on the [font-size](#font-size). WidgetTable requires this value to be manually set in order to work. GridLayout
will require the value only if [row-mode](#row-mode) is `size`.

TableView and TreeView use automatic, uniform row heights when this property is unset or `0`.
Automatic rows fit one line in the cell font, including vertical padding and the theme's
column-header spacing. Font and padding changes update the height and scroll range automatically.
Line breaks and wrapping in cell content have no effect on the row height. Header fonts, sort
indicators, skins and header size constraints affect the header height separately. Before metrics
are available, or when every column is hidden, the fallback is `16dp`. A nonzero `row-height`
sets the exact height and can be used to give all rows room for multiple lines.

---

### row-header-width

Sets the width of the row header (line number column) in table and tree views. When set to `0` the row header is hidden.

* Applicable to: EE::UI::UIAbstractTableView (TableView, TreeView)
* Data Type: [length](#length-data-type)
* Default value: `0dp`

---

### row-mode

Sets the row mode of a grid layout.
The row mode defines how the size of the row of a grid layout is measured.

* Applicable to: EE::UI::UIGridLayout (GridLayout)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `size`: The row width of each grid child will be defined with a fixed width based on the value of the [row-width](#row-width) length.
  * `weight`: The row width of each grid child will be calculated as a normalized percentage of the total grid width using the [row-weight](#row-weight) value.
* Default value: `weight`

---

### row-margin

Sets the vertical separation between each element in the grid layout.

* Applicable to: EE::UI::UIGridLayout (GridLayout)
* Data Type: [length](#length-data-type)
* Default value: `0dp`

---

### row-valign

Sets the vertical alignment of the elements in a flow layout. Elements in the same row will align
based on the maximum element height in that row.

* Applicable to: EE::UI::UIFlowLayout (FlowLayout)
* Data Type: [string-list](#string-list-data-type)

* Value List:
  * `top`: Aligns to the top of the row.
  * `bottom`: Aligns to the bottom of the row.
  * `center`: Aligns to the center of the row.
* Default value: `bottom`

---

### row-weight

Sets the percentage height of the child elements of a grid layout.
[row-mode](#row-mode) must be `weight` in order to work.

* Applicable to: EE::UI::UIGridLayout (GridLayout)
* Data Type: [number](#number-data-type) (normalized between `0` and `1`)
* Default value: `0.25`

---

### scale

Sets the scale of the element.

* Applicable to: Any element
* Data Type: [vector2-number](#vector2-number-data-type)
* Default value: `1 1`

---

### scale-origin-point-x

Sets the x-axis scale origin point relative to the element expressed as a length or a percentage.

* Applicable to: Any element
* Data Type: [length-percentage](#length-percentage-data-type)
* Default value: `center`

Syntax:

```CSS
scale-origin-point-x: 50dp;
scale-origin-point-x: center;
scale-origin-point-x: 100%;
```

---

### scale-origin-point-y

Sets the y-axis scale origin point relative to the element expressed as a length or a percentage.

* Applicable to: Any element
* Data Type: [length-percentage](#length-percentage-data-type)
* Default value: `center`

Syntax:

```CSS
scale-origin-point-y: 50dp;
scale-origin-point-y: center;
scale-origin-point-y: 100%;
```

---

### scale-type

Sets a method to scale the image inside an element.

* Applicable to: EE::UI::UIImage (Image), EE::UI::UITextureRegion (TextureRegion)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `fit-inside`: Fits the image inside the element maintaining its ratio.
  * `expand`: Expands the image to cover the whole element without maintaining its ratio.
  * `none`: Keeps the image as it is.

---

### scrollbar-mode

Defines how the scrollbar should fit inside an scrollable element.

* Applicable to: EE::UI::UIScrollView (ScrollView)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `overlay`: The scrollbar is part of the scrollable element container, this means that it will
	be on top of the content (scrollbars on mobile usually behave like this).
  * `outside`: The scrollbar is outside the scrollable element container, this means that it will not
	be on top of the content (scrollbars on desktop usually behave like this).
* Default value: `outside`

---

### scrollbar-style

Sets the scrollbar style (for the moment defines if it contains buttons at its edge or it's simply a bar).

* Applicable to: EE::UI::UIScrollBar (ScrollBar), EE::UI::UIListBox (ListBox), EE::UI::UIDropDownList
  (DropDownList), EE::UI::UIWidgetTable (WidgetTable), EE::UI::UIScrollView (ScrollView)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `no-buttons`: It's just a scroll bar.
  * `two-buttons`: Adds to buttons at its edge.
* Default value: `two-buttons` for desktop platforms, `no-button` for mobile.

---

### second-step

Sets the positive integer second increment when stepping the active second segment or
using the date-time popup's second buttons. Show the segment with [show-seconds](#show-seconds)
or an explicit [time-format](#time-format).

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [integer](#integer-data-type)
* Default value: `1`

---

### shadow-color

Sets the color of the shadow the widget casts around it. The shadow is drawn outside of the widget,
so a parent that clips its children clips it too, and it follows the border radius of the widget.
`window-shadow-color` is the same property.

* Applicable to: EE::UI::UIWidget (any element)
* Data Type: [color](#color-data-type)
* Default value: `transparent` (no shadow), except in a window, which has one

---

### shadow-offset

Sets how far the shadow is moved from the widget. `window-shadow-offset` is the same property.

* Applicable to: EE::UI::UIWidget (any element)
* Data Type: [vector2-length](#vector2-length-data-type)
* Default value: `0dp 0dp`

---

### shadow-size

Sets the distance over which the shadow fades out. `window-shadow-size` is the same property.

* Applicable to: EE::UI::UIWidget (any element)
* Data Type: [length](#length-data-type)
* Default value: `16dp`

---

### show-milliseconds

Includes milliseconds and seconds in locale-derived time patterns. Enabling this also
enables [show-seconds](#show-seconds); disabling it leaves seconds enabled. Hidden
precision remains in the stored value. Explicit [time-format](#time-format) patterns
control their own segments.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### show-seconds

Includes seconds in locale-derived time patterns, independently of milliseconds.
Disabling seconds also disables [show-milliseconds](#show-milliseconds). Hidden precision
remains in the stored value. Explicit [time-format](#time-format) patterns control their
own segments. The date-time popup follows the editor's current display precision.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### selected

Sets the element state as selected when supported by the specific widget.

* Applicable to: EE::UI::UICheckBox (CheckBox), EE::UI::UIRadioButton (RadioButton), EE::UI::SelectButton (SelectButton)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`
* Aliases: `active`

---

### selected-index

Selects an item inside an element containing a list of items from the item index in the list
(starting from `0`).

* Applicable to: EE::UI::UIListBox (ListBox), EE::UI::UIDropDownList (DropDownList)
* Data Type: integer
* Default value: _No value_

---

### selectex-text

Selects an item inside an element containing a list of items from its item text.

* Applicable to: EE::UI::UIListBox (ListBox), EE::UI::UIDropDownList (DropDownList)
* Data Type: [string](#string-data-type)
* Default value: _No value_

---

### selection-back-color

Sets the text selection background color on a text element that supports text selection.

* Applicable to: EE::UI::UIRichText (RichText), EE::UI::UITextSpan (TextSpan),
  EE::UI::UITextView (TextView), and any element that holds inside or extends from a
  TextView. EE::UI::UICheckBox (CheckBox), EE::UI::UIRadioButton (RadioButton), EE::UI::UITextInput
  (TextInput), EE::UI::UIListBoxItem (ListBox::item), EE::UI::UIDropDownList (DropDownList)
* Data Type: [color](#color-data-type)
* Default color: `#323232`

---

### selection-color

Sets the text selection color on a text element that supports text selection.

* Applicable to: EE::UI::UITextView (TextView) and any element that holds inside text or extends from a
  TextView. EE::UI::UICheckBox (CheckBox), EE::UI::UIRadioButton (RadioButton), EE::UI::UITextInput
  (TextInput), EE::UI::UIListBoxItem (ListBox::item), EE::UI::UIDropDownList (DropDownList),
  EE::UI::UIPushButton (PushButton)
* Data Type: [color](#color-data-type)
* Default color: `white`

---

### select-on-click

Enables the selection state toggle on element click.

* Applicable to: EE::UI::SelectButton (SelectButton)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### selection-kind

Sets the selection kind for table and tree views.

* Applicable to: EE::UI::UIAbstractView (TableView, TreeView)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `single`: Only one item can be selected at a time.
  * `multiple`: Multiple items can be selected.
* Default value: `single`

---

### selection-type

Sets the selection type for table and tree views.

* Applicable to: EE::UI::UIAbstractView (TableView, TreeView)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `row`: Selects entire rows.
  * `cell`: Selects individual cells.
* Default value: `row`

---

### sort-icon-size

Sets the sort arrow icon size in table view column headers.

* Applicable to: EE::UI::UIAbstractTableView (TableView, TreeView)
* Data Type: [length](#length-data-type)
* Default value: `20dp`

---

### skin

Sets the skin (a.k.a. decoration) to an element. Element skins are automatically applied if there's a specific skin for the element
loaded in the current theme, but new skins can be used and loaded with this property. Skins are a way
to decorate the widgets, they are loaded from a list of textures or from a texture atlas. Skins are stateful,
this means that a skin can contain all the possible states that a widget can have for decoration, these are: `normal`, `focus`, `selected`, `hover`, `pressed`, `selectedhover`, `selectedpressed`, `disabled`, `checked`.
Current UI skin documentation is lacking.

* Applicable to: Any element
* Data Type: [string](#string-data-type) (skin name or `none` to disable skinning)
* Default value: The skin corresponding to the widget.

---

### skin-color

Sets the [skin](#skin) tint color.

* Applicable to: Any element
* Data Type: [color](#color-data-type)
* Default value: `white` (no tint)

---

### splitter-always-show

Sets whether the splitter divisor remains visible whenever two views are attached. This property
overrides `splitter-hide-on-edge`.

* Applicable to: EE::UI::UISplitter (Splitter)
* Data Type: [boolean](#boolean-data-type)
* Default value: `true`

---

### splitter-hide-on-edge

Hides the splitter divisor when its partition is at an edge, allowing one view to consume the
complete splitter: a percentage of `0%` or `100%`, an absolute size of `0`, or an absolute size that
exceeds the splitter when the other view has no minimum size. This has no effect when
`splitter-always-show` is `true`.

* Applicable to: EE::UI::UISplitter (Splitter)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### splitter-partition

Sets the space occupied by the first view contained by the splitter, or by the last view when
[splitter-partition-origin](#splitter-partition-origin) is `end`. Dragging the separator keeps
percentage, `dp` and `px` values in their unit; any other unit becomes `dp`.

* Applicable to: EE::UI::UISplitter (Splitter)
* Data Type: [length-percentage](#length-percentage-data-type)
* Default value: `50%`

---

### splitter-partition-origin

Sets the physical edge that `splitter-partition` is measured from. `end` is the right view of a
horizontal splitter and the bottom view of a vertical one, regardless of the text direction.

* Applicable to: EE::UI::UISplitter (Splitter)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `start`
  * `end`
* Default value: `start`

---

### splitter-resizable

Enables/disables dragging the separator. A non resizable splitter keeps a visible separator as a
divider.

* Applicable to: EE::UI::UISplitter (Splitter)
* Data Type: [boolean](#boolean-data-type)
* Default value: `true`

---

### src

Sets the source of a resource in an element that supports source.

* Applicable to: EE::UI::UIImage (Image), EE::UI::UISprite (Sprite), EE::UI::UITextureRegion (TextureRegion)
* Data Type: [resource-path](#resource-path-data-type)
* Default value: _No value_

---

### tabbar-hide-on-single-tab

Enables/disables the tab bar hiding when only one tab is contained in the tab widget.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### tabbar-allow-rearrange

Enables/disables manually rearraging the tabs in the tab bar.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### tabbar-allow-drag-and-drop-tabs

Enables/disables the ability to move any tab from a TabWidget to another.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### tabbar-allow-switch-tabs-in-empty-spaces

Enables/disables switching tabs from empty/blank spaces in the tab widget.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### tab-closable

Enables/disables tabs to be closable with the middle mouse button click or by clicking on the close
button.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### tabs-edges-diff-skin

Enable/disable the tabs edges (most left and right) to use a different skin/decoration from the other tabs.
The most left tab will use the skin: `tab_left` and the most right tab will use `tab_right`. instead of using
the normal `tab` skin. This is to be able to achieve more "closed" tab widgets.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### tab-height

Sets the tab widget tabs container height. If not set it will try to get the height from the tab
skin height.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [length](#length-data-type)
* Default value: `0dp`

### tab-position

Sets the edge of the tab widget that holds the tab bar. `left` and `right` stack the tabs in
horizontal-text rows inside a side pane, and scroll them vertically when they overflow. They are
physical edges: they don't follow the text direction. The tab widget has the class `tabs-top`,
`tabs-bottom`, `tabs-left` or `tabs-right`, according to its position, and `tabs-horizontal` or
`tabs-vertical`, according to its orientation.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `top`
  * `bottom`
  * `left`
  * `right`
* Default value: `top`

---

### tab-bar-width

Sets the initial width of a `left` or `right` tab bar, which the user can resize with its separator.
`tab-height` remains the height of its rows.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [length](#length-data-type)
* Default value: `200dp`

---

### tab-expand

Divides the width of a `top` or `bottom` tab bar evenly between its tabs, instead of making each tab
as wide as its text. Tabs are never narrower than `min-tab-width`, and `max-tab-width` is ignored. The
horizontal padding of `TabWidget::TabBar` is left free around the tabs. A theme can expand only the
tabs of documents with the class `tabs-closable`, which the widget holds while its tabs can be closed.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### tab-separation

Sets the tabs separation/distance between each other. Negative values are accepted.

* Applicable to: EE::UI::UITabWidget (TabWidget)
* Data Type: [length](#length-data-type)
* Default value: `0dp`

---

### table-model

Sets a predefined model for table and tree views. The value is the model name optionally followed by parameters in parentheses.

* Applicable to: EE::UI::UIAbstractView (TableView, TreeView)
* Data Type: [string](#string-data-type)
* Value List:
  * `filesystem(rootPath)`: Creates a file system model with the given root path. If no path is provided, the current working directory is used.
  * `widgettree`: Creates a widget tree model of the current scene node.
  * `diskdrives`: Creates a disk drives model listing available system drives.
  * `cssproperties`: Creates a CSS properties model for the widget.
* Default value: _No value_
* Examples:
  ```CSS
  table-model: "filesystem(/home/user)";
  table-model: "widgettree";
  table-model: "diskdrives";
  table-model: "cssproperties";
  ```

---

### table-flags

Sets boolean flags for table and tree views. Multiple flags can be set, separated by `|`.

* Applicable to: EE::UI::UIAbstractTableView (TableView), EE::UI::UITreeView (TreeView)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `default`: Same as `headers|row-search|focus-on-selection`
  * `headers`: Show column headers.
  * `auto-expand`: Auto-expand single column to fill the widget width.
  * `auto-columns`: Auto-size columns to content width.
  * `fit-columns`: Fits all columns visible in the widget.
  * `single-click`: Navigate on single click instead of double-click.
  * `row-search`: Enables keyboard search by typing.
  * `row-header`: Show row header (line numbers) column.
  * `expanders-as-icons`: Use tree expander icons as the cell icon.
  * `focus-on-selection`: Auto-focus the cell on selection.
  * `disable-clipping`: Disable cell content clipping in tree views.
* Default value: `default`

---

### step

Sets the allowed interval for HTML `date`, `time`, and `datetime-local` input validation.
Date steps use days; time and date-time steps use seconds and accept fractional seconds.
`any` disables step-mismatch validation. The base is a valid `min`, otherwise the initial
`value` attribute, otherwise the Unix civil epoch. This HTML constraint is distinct from
native [hour-step](#hour-step), [minute-step](#minute-step), and [second-step](#second-step).

* Applicable to: EE::UI::UIHTMLInput (input)
* Data Type: Positive [number](#number-data-type) or `any`
* Default value: `1` for date; `60` for time and datetime-local

---

### text

Sets the text to any element that holds or contains text.
Usually this property will not be set in the CSS file but in the XML as an attribute or from the
code implementation, but it's available as an option.

* Applicable to: EE::UI::UITextView (TextView) and any element that holds inside or extends from a
  TextView. EE::UI::UICheckBox (CheckBox), EE::UI::UIRadioButton (RadioButton), EE::UI::UITextInput
  (TextInput), EE::UI::UIListBoxItem (ListBox::item), EE::UI::UIDropDownList (DropDownList),
  EE::UI::UITooltip (Tooltip), EE::UI::UITab (Tab), EE::UI::UITextEdit (TextEdit)
* Data Type: [string](#string-data-type)
* Default value: _No value_

---

### text-align

Read [text-align](https://developer.mozilla.org/en-US/docs/Web/CSS/text-align) documentation.
Supported values are `left`, `right`, `center`, `start` and `end`. `left` and `right` are
physical; `start` and `end` follow the element [direction](#direction). Text widgets default to
`start`.

---

### text-as-fallback

When enabled will only display text if the icon is not set/found.

* Applicable to: EE::UI::UIPushButton (PushButton)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### text-overflow

Read [text-overflow](https://developer.mozilla.org/en-US/docs/Web/CSS/text-overflow) documentation.

---

### text-selection

eepp-specific widget capability for interactive text selection. `UIRichText` and `UITextSpan`
enable it by default; `text-selection: false` disables their local capability. HTML document
selection also applies the separate CSS `user-select` policy.

* Applicable to: EE::UI::UITextView (TextView) and any element that holds inside or extends from a
  TextView. EE::UI::UICheckBox (CheckBox), EE::UI::UIRadioButton (RadioButton), EE::UI::UITextInput
  (TextInput), EE::UI::UIListBoxItem (ListBox::item), EE::UI::UIDropDownList (DropDownList),
  EE::UI::UITooltip (Tooltip), EE::UI::UITab (Tab), EE::UI::UITextEdit (TextEdit)
* Data Type: [boolean](#boolean-data-type)
* Default value: `true` for RichText, TextSpan, TextEdit, and TextInput.

---

### user-select

Controls HTML document selection with `auto`, `text`, `none`, `all`, and `contain`.
`-webkit-user-select` is an alias. The property is not inherited: `auto` resolves from the
parent's used value. `UIWebView` and `UIMarkdownView` support selection across paragraphs and
other independent text formatting contexts automatically. Dragging near the top or bottom of a
scrollable view extends the selection as the view scrolls. Their right-click menu includes Copy
and Select All; listen for `Event::OnCreateContextMenu` on the view to add menu items.

---

### text-shadow-color

Sets the text shadow color.

* Applicable to: EE::UI::UITextView (TextView) and any element that holds inside text or extends from a
  TextView. EE::UI::UICheckBox (CheckBox), EE::UI::UIRadioButton (RadioButton), EE::UI::UITextInput
  (TextInput), EE::UI::UIListBoxItem (ListBox::item), EE::UI::UIDropDownList (DropDownList),
  EE::UI::UIPushButton (PushButton), EE::UI::UITooltip (Tooltip)
* Data Type: [color](#color-data-type)
* Default color: `#323232E6`

---

### text-shadow-offset

Sets the text shadow offset.

* Applicable to: EE::UI::UITextView (TextView) and any element that holds inside text or extends from a
  TextView. EE::UI::UICheckBox (CheckBox), EE::UI::UIRadioButton (RadioButton), EE::UI::UITextInput
  (TextInput), EE::UI::UIListBoxItem (ListBox::item), EE::UI::UIDropDownList (DropDownList),
  EE::UI::UIPushButton (PushButton), EE::UI::UITooltip (Tooltip)
* Data Type: [vector2-length](#vector2-length-data-type)
* Default offset: `1dp 1dp`

---

### text-stroke-color

Sets the text stroke (also known as text outline) color.

* Applicable to: EE::UI::UITextView (TextView) and any element that holds inside or extends from a
  TextView.
* Data Type: [color](#color-data-type)
* Default color: `black`
* Aliases: `fontOutlineColor`

---

### text-stroke-width

Sets the text stroke (also known as text outline) width/thickness.

* Applicable to: EE::UI::UITextView (TextView) and any element that holds inside or extends from a
  TextView.
* Data Type: [length](#length-data-type)
* Default value: `0dp`
* Aliases: `fontOutlineThickness`

---

### text-transform

The text-transform CSS property specifies how to capitalize an element's text. It can be used to
make text appear in all-uppercase or all-lowercase, or with each word capitalized.

* Applicable to: EE::UI::UITextView (TextView) and any element that holds inside or extends from a
  TextView, EE::UI::UITooltip (Tooltip).
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `lowercase`
  * `uppercase`
  * `capitalize`
  * `none`
* Default value: `none`

---

### theme

Sets a theme to the element. Changing the theme will not have any effect unless [skin](#skin) is also set.

* Applicable to: Any element
* Data Type: [string](#string-data-type)
* Default value: _No value_

---

### timing-function

Sets the timing function (easing function) of a view pager.

* Applicable to: EE::UI::UIViewPager (ViewPager)
* Data Type: [string](#string-data-type)
* Value List:
  * Current timing functions supported: linear, quadratic-in, quadratic-out, quadratic-in-out,
  sine-in, sine-out, sine-in-out, exponential-in, exponential-out, exponential-in-out, quartic-in,
  quartic-out, quartic-in-out, circular-in, circular-out, circular-in-out, cubic-in, cubic-out,
  cubic-in-out, back-in, back-out, back-in-out, bounce-in, bounce-out, bounce-in-out, elastic-in,
  elastic-out, elastic-in-out, none.
* Default value: `sine-in`

---

### time-format

Sets the time display pattern, or `locale` to use the editor locale. Tokens: `H`/`HH`
(24-hour), `h`/`hh` (12-hour), `m`/`mm`, `s`/`ss`, `S`/`SS`/`SSS`, and `a` (AM/PM).
An hour and minutes are required; 12-hour patterns also require `a`. Single quotes escape
literal text. For example: `time-format: "HH:mm:ss";`. Explicit patterns control their own
precision and hour cycle; [value](#value) retains ISO serialization.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [string](#string-data-type)
* Default value: `locale`

---

### tint

Sets the tint color of an image.

* Applicable to: EE::UI::UIImage (Image), EE::UI::UITextureRegion (TextureRegion)
* Data Type: [color](#color-data-type)
* Default value: `white` (no tint)

---

### tooltip

Sets the tooltip text and enables the tooltip to the element.
Usually this property will not be set in the CSS file but in the XML as an attribute or from the
code implementation, but it's available as an option.

* Applicable to: Any element
* Data Type: [string](#string-data-type)
* Default value: _No value_

---

### total-steps

Sets the total steps required to complete a progress bar (the maximum value a progress bar will hold).

* Applicable to: EE::UI::UIProgressBar (ProgressBar)
* Data Type: [number](#number-data-type)
* Default value: `100`

---

### touch-drag

Enables/disables the element as draggable. When enabled the element will be able to be dragged.

* Applicable to: EE::UI::UITouchDraggable (TouchDraggable), (EE::UI::UIListBox (ListBox),
  EE::UI::UIScrollView (ScrollView), EE::UI::UIWidgetTable (WidgetTable)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### touch-drag-deceleration

Sets a acceleration value that defines how much will accelerate the drag when the mouse or touch is released.

* Applicable to: EE::UI::UITouchDraggable (TouchDraggable), (EE::UI::UIListBox (ListBox),
  EE::UI::UIScrollView (ScrollView), EE::UI::UIWidgetTable (WidgetTable)
* Data Type: [vector2-number](#vector2-number-data-type)
* Default value: `5 5`

---

### transition-delay

Read [transition-delay](https://developer.mozilla.org/en-US/docs/Web/CSS/transition-delay) documentation.

---

### transition-duration

Read [transition-duration](https://developer.mozilla.org/en-US/docs/Web/CSS/transition-duration) documentation.

---

### transition-property

Read [transition-property](https://developer.mozilla.org/en-US/docs/Web/CSS/transition-property) documentation.

---

### transition-timing-function

Read [transition-timing-function](https://developer.mozilla.org/en-US/docs/Web/CSS/transition-timing-function) documentation.

Timing function names are custom, and not the same as the standard, but `cubic-bezier()` and
`steps()` are supported, as in [animation-timing-function](#animation-timing-function).
Current timing functions supported: linear, quadratic-in, quadratic-out, quadratic-in-out,
sine-in, sine-out, sine-in-out, exponential-in, exponential-out, exponential-in-out, quartic-in,
quartic-out, quartic-in-out, circular-in, circular-out, circular-in-out, cubic-in, cubic-out,
cubic-in-out, back-in, back-out, back-in-out, bounce-in, bounce-out, bounce-in-out, elastic-in,
elastic-out, elastic-in-out, cubic-bezier, none.

### value

Sets the current value to an element that accepts values. Numeric controls use numbers.
Date/time controls use locale-independent ISO strings:

| Control or mode | Value syntax | Example |
| --- | --- | --- |
| Calendar, native date mode, HTML `date` | `yyyy-MM-dd` | `2026-09-28` |
| Native time mode | `HH:mm:ss[.SSS]` | `20:14:32.125` |
| Native datetime mode | `yyyy-MM-ddTHH:mm:ss[.SSS]` | `2026-09-28T20:14:32.125` |
| HTML `time` | `HH:mm[:ss[.SSS]]` | `20:14` |
| HTML `datetime-local` | `yyyy-MM-ddTHH:mm[:ss[.SSS]]` | `2026-09-28T20:14` |

An empty string clears a native editor when [allow-empty](#allow-empty) permits it, or clears
calendar selection. Display formats and hidden precision do not change ISO serialization.
HTML temporal inputs sanitize invalid strings to empty and validate constraints without
clamping their supplied value. Local date-time values carry no timezone.

* Applicable to: EE::UI::UIScrollBar (ScrollBar), EE::UI::UISlider (Slider), EE::UI::UISpinBox (SpinBox),
  EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker),
  EE::UI::UICalendar (Calendar), EE::UI::UIHTMLInput (input)
* Data Type: [number](#number-data-type) or ISO [string](#string-data-type), depending on the control
* Default value: _Not set_

---

### var

Read [var](https://developer.mozilla.org/en-US/docs/Web/CSS/var) documentation.

---

### vertical-expand

In a progress bar enables/disables if the progress bar filler should be expanded vertically to the element
height. Whend disabled the filler height will be defined by the filler skin height.

* Applicable to: EE::UI::UIScrollBar (ScrollBar)
* Data Type: [boolean](#boolean-data-type)
* Default value: `true`

---

### visible

Enables/disables the element visibility.

* Applicable to: Any element
* Data Type: [boolean](#boolean-data-type)
* Default value: `true`

---

### vscroll-mode

Sets the vertical scroll mode to any scrollable element.
The mode defines the visibility of the vertical scroll.

* Applicable to: EE::UI::DropDownList (DropDownList), EE::UI::UIListBox (ListBox),
  EE::UI::UIScrollView (ScrollView), EE::UI::UIWidgetTable (WidgetTable), EE::UI::UITextEdit (TextEdit).
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `auto`: The vertical scrollbar will be visible only when needed.
  * `on`: The vertical scrollbar will be always visible.
  * `off`: The vertical scrollbar will be always hidden.
* Default value: `auto`

---

### wheel-editing

Allows mouse-wheel stepping of the active date/time segment while the editor has focus.
The selected segment uses its configured step and bounds. [allow-editing](#allow-editing)
must also be enabled.

* Applicable to: EE::UI::UIDateTimeEdit (DateTimeEdit), EE::UI::UIDatePicker (DatePicker),
  EE::UI::UITimePicker (TimePicker), EE::UI::UIDateTimePicker (DateTimePicker)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### window-border-auto-size

Sets if the window border size should be automatically calculated based on the skin size.

* Applicable to: EE::UI::UIWindow (Window)
* Data Type: [boolean](#boolean-data-type)
* Default value: `true`

---

### window-border-size

Manually sets the size of the window border.

* Applicable to: EE::UI::UIWindow (Window)
* Data Type: [vector2-length](#vector2-length-data-type)
* Default value: _No value_

---

### window-buttons-offset

Sets the window titlebar buttons position offset.

* Applicable to: EE::UI::UIWindow (Window)
* Data Type: [vector2-length](#vector2-length-data-type)
* Default Value: `0dp 0dp`

---

### window-buttons-position

Sets the side of the title bar that holds the buttons, in the direction of the interface: in a
right-to-left one, `start` is the right side. The close button is always the outermost, so `start`
orders them close, minimize, maximize, and `end` minimize, maximize, close. A negative horizontal
`window-buttons-offset` moves them inwards from either side. The title uses the space that they leave,
and a centered title is centered in the window while it fits. It has no effect on a title bar with
`window-titlebar-compact`.

* Applicable to: EE::UI::UIWindow (Window)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `start`: The buttons are at the start of the title bar.
  * `end`: The buttons are at the end of the title bar.
* Default value: `end`

---

### window-buttons-separation

Sets the separation between the window titlebar buttons.

* Applicable to: EE::UI::UIWindow (Window)
* Data Type: [length](#length-data-type)
* Default value: `4dp`

---

### window-corner-distance

Sets the minimum distance where the hovering cursor detects an edge of the window to enable edge
resizing.

* Applicable to: EE::UI::UIWindow (Window)
* Data Type: [length](#length-data-type)
* Default value: `24dp`

---

### window-flags

Sets the window flags. Window flags activate a set of different boolean options of the window.
Multiple values are separated with a `|` (as a logical or).

* Applicable to: EE::UI::UIWindow (Window)
* Data Type: [string-list](#string-list-data-type)
* Value List:
  * `default`: same as `close|buttonactions|resizeable|shareopacity`
  * `close`: Adds a close button to the titlebar.
  * `maximize`: Adds a maximize button to the titlebar.
  * `minimize`: Adds a minimize button to the titlebar.
  * `draggable`: Makes the window background draggable.
  * `shadow`: The window will project a shadow.
  * `modal`: Makes the window modal (blocks interacting any element outside the window).
  * `undecorated`: Creates an undecorated window (no borders and titlebar).
  * `resizeable`: Makes the window resizeable.
  * `shareopacity`: Children will inherit the window opacity (otherwise if you change the opacity of the window will only affect its borders, background and titlebar).
  * `buttonactions`: Implements the window minimize, maximize and close buttons default actions. This means that close button click will close, minimize will hide (but not close) and maximize will maximize.
  * `framebuffer`: Creates the window on its own frame buffer.
  * `colorbuffer`: Enables the color buffer to the frame buffer (if active).
* Default value: `default`

---

### window-min-size

Sets the window minimum size.

* Applicable to: EE::UI::Window (Window)
* Data Type: [vector2-length](#vector2-length-data-type)
* Default value: _No value_

---

### window-opacity

Sets the base opacity of a window, this is the maximum opacity that the window will be able to have.
And the opacity property applied to the window will be multiplied by this value.

* Applicable to: EE::UI::UIWindow (window)
* Data Type: [number](#number-data-type)
* Default value: `1`

---

### window-shadow-color, window-shadow-offset, window-shadow-size

The same properties as [shadow-color](#shadow-color), [shadow-offset](#shadow-offset) and
[shadow-size](#shadow-size).

---

### window-title

Sets the window title.

* Applicable to: EE::UI::UIWindow (Window)
* Data Type: [string](#string-data-type)
* Default value: _No value_

---

### window-titlebar-auto-size

Sets if the window titlebar size should be automatically calculated based on the skin size.

* Applicable to: EE::UI::UIWindow (Window)
* Data Type: [boolean](#boolean-data-type)
* Default value: `true`

---

### window-titlebar-compact

Fits the decorated window's title bar to its title and controls instead of stretching it across
the whole window. The close button goes on the leading edge. A separate `Window::border::top`
joins the tab with a one-dp overlap and uses the same height as the bottom border.

* Applicable to: EE::UI::UIWindow (Window)
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

### window-titlebar-size

Manually sets the size of the window titlebar.

* Applicable to: EE::UI::UIWindow (Window)
* Data Type: [vector2-length](#vector2-length-data-type)
* Default value: _No value_.

---

### word-wrap

Enables/disables word-wrap in the text view element.

* Applicable to: EE::UI::UITextVIew (TextView), EE::UI::UITextInput (TextInput),
  EE::UI::UICheckBox (CheckBox), EE::UI::UIRadioButton (RadioButton),
  EE::UI::UIListBoxItem (ListBox::item), EE::UI::UIDropDownList (DropDownList).
* Data Type: [boolean](#boolean-data-type)
* Default value: `false`

---

## CSS Shorthands

[Shorthand properties](https://developer.mozilla.org/en-US/docs/Web/CSS/Shorthand_properties) are
CSS properties that let you set the values of multiple other CSS properties simultaneously.
Using a shorthand property, you can write more concise (and often more readable) style sheets,
saving time and energy.

---

### animation

Read [animation](https://developer.mozilla.org/en-US/docs/Web/CSS/animation) documentation.

---

### background

Read [background](https://developer.mozilla.org/en-US/docs/Web/CSS/background) documentation.
Only eepp CSS properties supported are valid in the shorthand.

---

### background-position

Read [background-position](https://developer.mozilla.org/en-US/docs/Web/CSS/background-position) documentation.

---

### border

Read [border](https://developer.mozilla.org/en-US/docs/Web/CSS/border) documentation.
`border-style` is not implemented yet.

---

### border-bottom

Read [border](https://developer.mozilla.org/en-US/docs/Web/CSS/border-bottom) documentation.
`border-style` is not implemented yet.

---

### border-color

Read [border-color](https://developer.mozilla.org/en-US/docs/Web/CSS/border-color) documentation.

---

### border-left

Read [border](https://developer.mozilla.org/en-US/docs/Web/CSS/border-left) documentation.
`border-style` is not implemented yet.

---

### border-radius

Read [border-radius](https://developer.mozilla.org/en-US/docs/Web/CSS/border-radius) documentation.

---

### border-right

Read [border](https://developer.mozilla.org/en-US/docs/Web/CSS/border-right) documentation.
`border-style` is not implemented yet.

---

### border-width

Read [border-width](https://developer.mozilla.org/en-US/docs/Web/CSS/border-width) documentation.

---

### border-top

Read [border](https://developer.mozilla.org/en-US/docs/Web/CSS/border-top) documentation.
`border-style` is not implemented yet.

---

### box-margin

Shorthand for [column-margin](#column-margin) and [row-margin](#row-margin) (in that order).

The syntax consists in two lengths separated by a space.

Syntax:

```CSS
box-margin: 10dp 10dp;
```

---

### focusable

Set / unset the widget as focusable to navigate with tab / tab + shift navigation

---

### foreground

Same as the [background](#background) but for the foreground of the node.
The foreground is rendered on the top of the element.

---

### foreground-position

Same as the [background-position](#background-position) but for the foreground of the node.

---

### foreground-radius

Same as the [border-radius](#border-radius) but for the foreground of the node.

This is a shorthand for setting [foreground-top-left-radius](#foreground-top-left-radius), [foreground-top-right-radius](#foreground-top-right-radius), [foreground-bottom-right-radius](#foreground-bottom-right-radius), and [foreground-bottom-left-radius](#foreground-bottom-left-radius) in a single declaration.

---

### hint-shadow

The hint text shadow, same as text-shadow but for hints.

Read [text-shadow](https://developer.mozilla.org/en-US/docs/Web/CSS/text-shadow) documentation.

blur-radius is not supported.

---

### margin

Read [margin](https://developer.mozilla.org/en-US/docs/Web/CSS/margin) documentation.

---

### min-size

Shorthand for [min-width](#min-width) and [min-height](#min-height)

---

### max-size

Shorthand for [max-width](#max-width) and [max-height](#max-height)

---

### padding

Read [padding](https://developer.mozilla.org/en-US/docs/Web/CSS/padding) documentation.

---

### rotation-origin-point

The origin point of the rotation expressed as a [position](#position-data-type).

Default value: `center center`.
Aliases: `rotate-origin-point`

Syntax:

```CSS
rotation-origin-point: 50dp 10dp;
rotation-origin-point: center top;
rotation-origin-point: 100% 0%;
```

---

### scale-origin-point

The origin point of the node scale expressed as [position](#position-data-type).

Default value: `center center`.

Syntax:

```CSS
scale-origin-point: 50dp 10dp;
scale-origin-point: center top;
scale-origin-point: 100% 0%;
```

---

### transition

Read [transition](https://developer.mozilla.org/en-US/docs/Web/CSS/transition) documentation.

### text-shadow

Read [text-shadow](https://developer.mozilla.org/en-US/docs/Web/CSS/text-shadow) documentation.

blur-radius is not supported.

---

## At-rules

[At-rules](https://developer.mozilla.org/en-US/docs/Web/CSS/At-rule) are CSS statements that
instructs CSS how to behave. They begin with an at sign, '@' (U+0040 COMMERCIAL AT), followed by an
identifier and includes everything up to the next semicolon, ';' (U+003B SEMICOLON), or the next CSS
block, whichever comes first.

The following at-rules are currently supported:

* [@import](https://developer.mozilla.org/en-US/docs/Web/CSS/@import) —
  Tells the CSS engine to include an external style sheet.

* [@media](https://developer.mozilla.org/en-US/docs/Web/CSS/@media) — A conditional group rule that
  will apply its content if the device meets the criteria of the condition defined using a media
  query. Media features currently supported:
  [width](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/width),
  [height](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/height),
  [device-width](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/device-width),
  [device-height](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/device-height),
  [orientation](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/orientation),
  [aspect-ratio](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/aspect-ratio),
  [device-aspect-ratio](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/device-aspect-ratio),
  [color](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/color),
  [color-index](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/color-index),
  [monochrome](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/monochrome),
  [resolution](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/resolution),
  [prefers-color-scheme](https://developer.mozilla.org/en-US/docs/Web/CSS/@media/prefers-color-scheme).
  Note: eepp prefers dark as default.

  non-standard media features:
  *pixel-density*:
  The `pixel-density` feature is specified as a `float` value representing the current pixel density
  used by the application. It is a range feature, meaning that you can also use the prefixed
  min-pixel-density and max-pixel-density variants to query minimum and maximum values, respectively.
  The `resolution` feature uses the same scene density, with `1dppx` equivalent to `96dpi`.

  Also, eepp only uses `screen` media type.

* [@font-face](https://developer.mozilla.org/en-US/docs/Web/CSS/@font-face) —
  Describes the aspect of an external font to be downloaded.
  Only [font-family](https://developer.mozilla.org/en-US/docs/Web/CSS/@font-face/font-family) and
  [src](https://developer.mozilla.org/en-US/docs/Web/CSS/@font-face/src) properties are supported at
  the moment.

* [@keyframes](https://developer.mozilla.org/en-US/docs/Web/CSS/@keyframes) — Describes the aspect
  of intermediate steps in a CSS animation sequence.

## Pseudo-class selectors

A [CSS pseudo-class](https://developer.mozilla.org/en-US/docs/Web/CSS/Pseudo-classes) is a keyword
added to a selector that specifies a special state of the selected element(s). For example, :hover
can be used to change a button's color when the user's pointer hovers over it.

Most common pseudo-class selectors are supported. The list is:

* [:hover](https://developer.mozilla.org/en-US/docs/Web/CSS/:hover)

* [:focus](https://developer.mozilla.org/en-US/docs/Web/CSS/:focus)

* [:focus-visible](https://developer.mozilla.org/en-US/docs/Web/CSS/:focus-visible) matches a focused
  widget that got the focus with the keyboard, or from code after a key was the last thing pressed.
  Widgets that take text match it however they are focused.

* [:focus-within](https://developer.mozilla.org/en-US/docs/Web/CSS/:focus-within)

* [:checked](https://developer.mozilla.org/en-US/docs/Web/CSS/:checked)

* [:disabled](https://developer.mozilla.org/en-US/docs/Web/CSS/:disabled)

* `:dir(ltr)`, `:dir(rtl)` match a widget's [document direction](ui_rtl.md) from markup or C++,
  including inherited direction. CSS `direction` declarations affect rendering independently.

* [:empty](https://developer.mozilla.org/en-US/docs/Web/CSS/:empty)

* [:enabled](https://developer.mozilla.org/en-US/docs/Web/CSS/:enabled)

* [:active or :pressed](https://developer.mozilla.org/en-US/docs/Web/CSS/:active)

* [:first-child](https://developer.mozilla.org/en-US/docs/Web/CSS/:first-child)

* [:first-of-type](https://developer.mozilla.org/en-US/docs/Web/CSS/:first-of-type)

* [:last-child](https://developer.mozilla.org/en-US/docs/Web/CSS/:last-child)

* [:last-of-type](https://developer.mozilla.org/en-US/docs/Web/CSS/:last-of-type)

* [:not()](https://developer.mozilla.org/en-US/docs/Web/CSS/:not)

* [:nth-child()](https://developer.mozilla.org/en-US/docs/Web/CSS/:nth-child)

* [:nth-last-child()](https://developer.mozilla.org/en-US/docs/Web/CSS/:nth-last-child)

* [:nth-last-of-type()](https://developer.mozilla.org/en-US/docs/Web/CSS/:nth-last-of-type)

* [:nth-of-type()](https://developer.mozilla.org/en-US/docs/Web/CSS/:nth-of-type)

* [:only-child](https://developer.mozilla.org/en-US/docs/Web/CSS/:only-child)

* [:only-of-type](https://developer.mozilla.org/en-US/docs/Web/CSS/:only-of-type)

* [:root](https://developer.mozilla.org/en-US/docs/Web/CSS/:root)

* :selected Matches when elements are selectable and currently selected.

## CSS Data Types

CSS data types define typical values (including keywords and units) accepted by CSS properties and functions.

For more details regarding this topic please read the
[CSS values and units Mozilla docs](https://developer.mozilla.org/en-US/docs/Web/CSS/CSS_Types).

**Types:**

### boolean (data-type)

Binary state with two possible values:

* `true`
  * Aliases: `1`, `t`, `T`, `y`, `Y`
* `false`
  * Aliases: `0`, `f`, `F`, `n`, `N`

---

### integer (data-type)

Read [integer](https://developer.mozilla.org/en-US/docs/Web/CSS/integer) documentation.

---

### color (data-type)

Read [color](https://developer.mozilla.org/en-US/docs/Web/CSS/color_value) documentation.

**Differences with documentation:**

* The CSS Color Level 3 named colors and `transparent` are supported; `rebeccapurple` is not.
* eepp adds hsv and hsva functions with the same syntax that hsl and hsla.
* [`color-mix()`](https://developer.mozilla.org/en-US/docs/Web/CSS/color_value/color-mix) supports
  the `srgb` and `hsl` color spaces. `hsl` accepts the `shorter` (default), `longer`, `increasing`
  and `decreasing` hue interpolation methods. A mix in any other color space produces
  `transparent`. The colors may come from `var()`:

  ```css
  /* The theme's list background, 10% darker. */
  background-color: color-mix(in srgb, var(--list-back), black 10%);
  /* Halfway between red and blue along the longer hue arc: green. */
  color: color-mix(in hsl longer hue, red, blue);
  ```
* System colors not support.
* New global color keywords can be registered to eepp by calling the static function:
  EE::System::Color::registerColor.

---

### length (data-type)

Read [length](https://developer.mozilla.org/en-US/docs/Web/CSS/length) documentation.

**Differences with documentation:**

* Supported lengths: `em`, `rem`, `pt`, `pc`, `in`, `cm`, `mm`, `vw`, `vh`, `vmin`, `vmax`.

* Also adds: `dp` as [Device-independent pixel](https://en.wikipedia.org/wiki/Device-independent_pixel). Plus `dpr` (dp rounded), `dprd` (dp rounded down) and `dpru` (dp rounded up).

---

### length-percentage (data-type)

Read [length-percentage](https://developer.mozilla.org/en-US/docs/Web/CSS/length-percentage) documentation.

**Differences with documentation:**

* `calc` currently not supported

---

### number (data-type)

Read [number](https://developer.mozilla.org/en-US/docs/Web/CSS/number) documentation.

---

### position (data-type)

Read [position](https://developer.mozilla.org/en-US/docs/Web/CSS/position_value) documentation.

---

### resource-path (data-type)

For EE::UI::UIImage (Image), background-image, foreground-image (all the examples are valid).

For a EE::UI::UITextureRegion (TextureRegion) only the examples with: @textureregion, @drawable,
drawable_resource_name from a texture region resource are valid.

For a EE::UI::UISprite (Sprite) only the examples with: all the examples are valid except for @9p
and http/s resources.

Valid resources path:
```CSS
file://assets/icon/ee.png; /** relative path to the current working directory */
"file://assets/icon/ee.png";
https://raw.githubusercontent.com/SpartanJ/eepp/develop/bin/assets/icon/ee.png;
"https://raw.githubusercontent.com/SpartanJ/eepp/develop/bin/assets/icon/ee.png";
url(file://assets/icon/ee.png);
url(https://raw.githubusercontent.com/SpartanJ/eepp/develop/bin/assets/icon/ee.png);
url("file://assets/icon/ee.png");
url(data:image/format;base64,data);
url(data:image/format,url-encoded-data);
pixel-grid(#f3f3f3 #e0e0e0, #cfcfcf #9d9d9d);
@image/image_name_already_in_texture_factory;
@texture/image_name_already_in_texture_factory;
@textureregion/region_name_already_in_any_texture_atlas;
@sprite/sprite_name_already_in_any_texture_atlas; /* sprite pattern name **/
@drawable/drawable_name_already_in_any_drawable_manager; /* drawable managers are any holder of image resources. This includes: texture atlases, textures, nine patches. */
@9p/nine_patch_resource_name_already_in_the_nine_path_manager;
drawable_resource_name; /** same as doing: @drawable/drawable_resource_name */
linear-gradient(from_color, to_color);
linear-gradient(direction, from_color, to_color); /** valid directions are (without quotes): "to bottom", "to left", "to right", "to top". */
radial-gradient(shape size at position, color_stops); /** the first parameter is optional, and so is each of its parts. See radial-gradient() below. */
circle(radius, color, type); /** type (optional) can be (without quotes): "fill" or "solid" (filled), or "line" (lined). */
rectangle(type, color, rotation, radius); /** type (optional) can be (without quotes): "fill" or "solid" (filled), or "line" (lined). rotation (optional) is a number in degrees: "0º" (without quotes). radius (optional), must be the last parameter. */
triangle(type, color, "point_1.x point1.y, point_2.x point2.y, point_3.x point3.y", lineWidth) /** type can be (without quotes): "fill" or "solid" (filled), or "line" (lined). lineWidth (optional, default 1dp): the length or width of the lines when type is "fill"- */
poly(type, color, "point_1.x point1.y, point_2.x point2.y, ...", lineWidth) /** polygon. type (optional) can be (without quotes): "fill" or "solid" (filled), or "line" (lined). lineWidth (optional, default 1dp): the length or width of the lines when type is "fill"- */
icon(name, size) /** icons usually come from font glyphs, size is the font glyph size. For example: icon("quit", 24dp) */
glyph(font_family, font_size, codepoint) /** codepoint can be an integer value, an hex value (hex values start with 0x), or a 1 codepoint string representing glyph character. For example: glyph("monospace", 24dp, "@") */
```

#### `radial-gradient()`

`radial-gradient()` and `repeating-radial-gradient()` take an optional first parameter that describes
the gradient's ending shape, followed by the color stops:

```css
background-image: radial-gradient(red, blue);
background-image: radial-gradient(circle closest-side, red, blue);
background-image: radial-gradient(20dp at 25% 10dp, red, blue);
background-image: radial-gradient(ellipse 50% 20dp at right 10dp bottom 5dp, red, blue);
```

- **Shape:** `circle` or `ellipse`. The default is `ellipse`, or `circle` when the size is one length.
- **Size:** `closest-side`, `farthest-side`, `closest-corner` or `farthest-corner` (the default);
  one length for a circle's radius; or two lengths or percentages for an ellipse's horizontal and
  vertical radii.
- **Position:** `at` followed by one, two or four values, as `at top`, `at 25% 10dp` or
  `at right 10dp bottom 5dp`. The default is the center.

Percentages in `min()`, `max()` and `clamp()` are not supported in the size and position; use them
in `calc()`. An invalid first parameter, as `circle 50%`, makes the whole gradient invalid.

In any gradient, a percentage or length alone between two color stops is a transition hint: the
point where the two colors are mixed in half, as `linear-gradient(red, 20dp, blue)`.

#### `pixel-grid()`

`pixel-grid()` is an eepp CSS image function for small, hard-edged patterns such as frame corners
and bevel strips. Each color is one cell. Rows run top to bottom, with colors listed left to
right. Separate rows with commas and colors with whitespace. All rows must have the same
number of colors. A grid can be 1–32 cells wide and 1–32 cells high; a single row or column
works for an edge strip.

The grid has the aspect ratio of its cell layout. When you scale it with
`background-size`, nearest-neighbor sampling keeps neighboring colors from blending. At
fractional scales, some cells can occupy one more screen pixel than others. Use whole-pixel
bounds and the same band order and direction on adjoining pieces to keep their seams aligned.

This widget stretches a 2 × 2 grid over its full background:

```xml
<widget layout_width="24dp" layout_height="24dp"
    style="background-image: pixel-grid(
        #f3f3f3 #e0e0e0,
        #cfcfcf #9d9d9d
    ); background-size: 100% 100%;" />
```

For a square corner tile on a horizontal strip, use `background-size: auto 100%` to keep
the tile square as the strip height changes, then use `background-position` to anchor it
to either end.

---

### string (data-type)

Read [string](https://developer.mozilla.org/en-US/docs/Web/CSS/string) documentation.

**Differences with documentation:**

* Only supports `"` (double quote)

---

### string-list (data-type)

A set of predefined string value types. Each CSS property will have its own string set specified in
the documentation.

---

### vector2-number (data-type)

A set of two [number](#number-data-type)s separated by a " " (space), usually representing `x` and `y` axis
in that order.

---

### vector2-length (data-type)

A set of two [length](#number-data-type)s separated by a " " (space), usually representing `x` and `y` axis
in that order or also representing `width` and `height`.

---
