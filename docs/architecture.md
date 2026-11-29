# libwebvis architecture

How the engine turns bytes into pixels, as the code stands. [AGENTS.md](../AGENTS.md) has the boundary rules,
the test modes and the conventions; this page follows one document through the pipeline and names the file that
does each step.

## The pipeline

```
bytes ─► decode_to_utf8 ─► html_scanner ─► parser ─► element tree (DOM) ─┐
                                    <style>, <link> ─► css (rules)       ─┤
                                                                          ▼
 document::render(width)
   update_styles_if_needed ─► cascade ─► computed_style per element (shared)
   build_layout_tree       ─► layout_box tree (anonymous boxes, markers, text runs)
   layout_box::render      ─► geometry on the boxes (memoised, laid out again only where dirty)
 document::draw
   record_display_list     ─► display_list (once per layout or restyle)
   display_list::replay    ─► renderer ─► host device_context (every paint, culled, at the scroll offset)
```

Four trees, each built from the one before and owning nothing of it:

| Stage | Type | Built by | Holds |
|---|---|---|---|
| DOM | `element` (`element.h`) | `parser` | Tag, attributes, children, pseudo-class state, the declarations that won the cascade, the computed style, generated `::before`/`::after` |
| Computed style | `computed_style` (`computed_style.h`) | `element::compute_style` | Every property the engine reads, typed and resolved; shared by elements styled alike |
| Box tree | `layout_box` (`layout_box.h`) | `layout_box::build` | Boxes and their geometry, line boxes, floats, the table grid |
| Display list | `display_list` (`display_list.h`) | the paint walk (`paint.cpp`) | What paint draws, in paint order |

`document::create_from_bytes` decodes the page, scans and parses it into a tree of `element`s and loads the
user-agent sheet compiled in from `res/master.css`. Nothing is styled yet: `set_root` only marks the styles dirty.
Each `<style>` and `<link rel=stylesheet>` takes the next number from `document::next_sheet` as the parser meets
it, so a sheet that arrives late from the network still cascades in its document position.

`document::render(max_width)` restyles if it must, builds the box tree if it must, and lays the boxes out.
`document::draw` replays the display list, recording it first if layout or a restyle changed what paint would
draw. Layout needs no surface, only the host's text measurement, which is why the headless modes work.

## Style

**Parsing** (`style.cpp`). A stylesheet becomes `css_selector`s, each holding its declarations (`style`: a vector
of `declaration`s sorted by `prop_id`, plus custom properties). Every declaration is parsed once, as its sheet is,
into a `css_value` — a keyword index, a length, a colour, a number, `inherit`/`initial`/`unset`, or text for the
few properties read as text — by `parse_css_value`; a value using `var()` waits as text until an element is
styled. Selectors are parsed once too: their pseudo-classes are read into an index and `An+B` pair, `:not()` into
a compound and `:is()`/`:where()` into a list of compounds, attribute selectors into one of the CSS operators.
Shorthands are expanded at parse time; a property the engine never reads is discarded there, so `prop_id` is the
list of everything that can affect a page. An `@media` block gives the selectors inside it its media list, and
they are evaluated when the document restyles; `@supports` is decided as the sheet is parsed.

**Media queries** (`style.cpp`, `media_reader`). A query is parsed into a `media_condition` tree: `and`, `or`,
`not`, `only`, ranges, `min-`/`max-` prefixes as ranges, `calc()` lengths and the discrete features. An unknown
feature is false. `document::get_media_features` answers from the layout viewport set with `client_pos`, in CSS
pixels at 96 to the inch.

**When the cascade runs** (`document.cpp`). A whole-document cascade runs lazily: `m_styles_dirty` is set when the
tree is set and when a stylesheet arrives (`request_restyle`, so a burst of arrivals costs one cascade), and
`update_styles_if_needed` also restyles when the viewport moves a media list across a breakpoint. It runs
`parse_attributes`, `apply_stylesheet` and `parse_styles` from the root, then builds the box tree again. A change
of pseudo-class state (hover, active) restyles only the elements whose rules it changes; see *Restyle* below.

**Matching** (`element::apply_stylesheet`). Selectors are bucketed by the key of their rightmost compound: id,
class, tag, or universal. An element probes the buckets of its own id, classes and tag, merges them by cascade
rank and drops duplicates. A Bloom filter of the ancestors' tags, ids and classes (`ancestor_filter`) skips any
selector naming an ancestor none of them has. A match adds its declarations to the element's `declared_values`
(`style.h`), or to its `::before`/`::after` when the selector names one; `declared_values` keeps the winning
declaration per property, by origin, importance, specificity, sheet and rule order. After all matches,
`generate_pseudo_content` drops a `::before`/`::after` whose `content` is `none` or `normal` and builds the
others' children from their content.

**Computed style** (`computed_style.cpp`). `element::compute_style` turns the declared values into a
`computed_style`, parent first:

1. The font size, from `font-size` and the parent's size.
2. Custom properties: the parent's, with the element's own on top, shared until an element declares one; `var()`
   in the element's declarations resolves against them.
3. One pass over the declared values, in property order. An inherited property starts from the parent's value in
   `inherited_style` and changes only if declared; a non-inherited one starts from its initial value. `inherit`
   takes the parent's computed value. Lengths are `css_length`s with font and viewport units resolved, so only
   percentages wait for layout; `calc()` keeps its percentage apart.
4. What follows from the values: border colours default to the text colour, a border styled `none` or `hidden`
   is no width, display is blockified for floats, positioned boxes and the items of a flex or grid container
   (whose parent box is the nearest ancestor that generates one), the host font for the family list, size,
   weight, style and decoration (the parent's handle when they match), the line height in pixels, a table's
   border spacing.

A computed style never changes once made. Elements decided by the same — the parent's style, the element type and
the declarations that won — share one: `document::m_style_cache` finds it, so most elements of a page cost a hash
lookup (`-v` prints how many styles were computed and how many shared). Text nodes and elements not yet styled
point at `computed_style::shared_initial()`.

## The box tree

`layout_box::build` (`layout_box.cpp`) turns the styled DOM into boxes after every cascade. Layout and paint walk
boxes, never elements: a box points at the element it was generated for (`m_element`, null for an anonymous box)
and an element at its principal box (`element::box()`), for hit testing, events and the tests.

- An element with `display: none` generates nothing, nor does anything inside it; `display: contents` generates no
  box but its children's, in its parent's.
- A text node generates a text box with the text node's text (a view, not a copy) and an anonymous style
  inheriting from the text node's element (`anonymous_style`), measured word by word through
  `document::text_width`. A space that collapses into the one before it generates nothing.
- A list item with a marker owns a marker box (`m_marker`), numbered as the builder counts the list's items.
- Table parts get the boxes CSS 2.1 17.2.1 says they lack (`fix_table_children`): a table's, row group's or row's
  stray children go in anonymous rows and cells, cells outside a row get an anonymous row, and rows, row groups
  and captions outside a table get an anonymous table. Spaces between table parts are dropped. A table with a
  caption becomes two boxes (`wrap_captions`, CSS 2.1 17.4): a block-level wrapper, the principal box, holding the
  captions above or below as `caption-side` says, which takes the table's margins, float, clear and position; and
  the table box, which keeps the rest.

Anonymous boxes, text runs and the wrapper's two halves get their styles from `anonymous_style`,
`table_wrapper_style` and `table_box_style`, made once per parent style for each tree.

## Layout

`layout_box::render(x, y, max_width)` lays a box and its subtree out and returns the width it takes, its margin
box's. Geometry lives on the box: `m_pos` is the content box, relative to the parent's content box, with
`m_margins`, `m_padding` and `m_borders` around it. `render` chooses the formatting context by display:

| Path | Where | What |
|---|---|---|
| Block and inline flow | `layout_block.cpp` (`layout_block`, `place_element`), `layout_inline.cpp` (`line_box`) | Block boxes stacked with margin collapsing; inline content in line boxes; floats and clearance; list markers placed beside the first line |
| Replaced | `layout_block.cpp` (`layout_image`, `layout_svg`) | Images sized from the bitmap, the width and height attributes or CSS; SVG as a frame |
| Table | `layout_table.cpp` (`layout_table`, `table_grid`) | The grid from the box tree in `init`; min/max column widths, fixed and percentage columns, spans, separate and collapsed borders, vertical alignment in cells |
| Flex | `layout_flex.cpp` | Row and column, reversed, wrapping, grow and shrink, `gap`, alignment |
| Grid | `layout_grid.cpp` | Templates, named areas, line and span placement, auto-placement, `fr`, `minmax`, `min-content`, `max-content`, `repeat`, gaps, stretch and self-alignment |

Positioned boxes are collected after the flow (`fetch_positioned`) and laid out against their containing block
(`render_positioned`).

A float, an inline block, a table, a cell, a caption, an absolutely positioned box, `display: flow-root`, an
`overflow` other than `visible`, and a flex or grid item each start a block formatting context: they hold their
own floats and do not collapse margins through their edges (`is_floats_holder`). Such a box is laid out from what
it is given and its own subtree alone, which is what the layout caches rely on:

- **The layout memo.** A box that holds its floats remembers its last layout (`layout_cache::memo`): the
  `max_width` it was given, the width it returned, and the place and edges it was left with before its parent
  placed it. Asked again for the same width, `render` puts them back, moved to the new place, instead of laying
  the subtree out. Parents may move or stretch a laid-out child; they do so from the remembered state, and the one
  change they made inside a child — a cell's vertical alignment — undoes itself before it is made again
  (`m_valign_shift`).
- **Measured widths.** The min-content width tables, grids and captions ask for (`measure(1)`) is kept too, so a
  table laid out several times measures each cell once.
- **What invalidates them.** `mark_dirty` clears both on a box and every box around it: a restyle that changes
  layout, or an image that arrived (`image_arrived`). A new layout epoch clears them everywhere:
  `document::client_pos` starts one when the viewport changes, since a percentage height may be of the viewport.
  `-v` prints how many boxes each layout laid out and how many it put back.

**Line boxes** (`line_box`, `layout_inline.cpp`). `place_element` places each inline item — a word, a space, an
inline block or a replaced element — into the current line, or starts a new one when it does not fit. A line may
break only after a space whose `white-space` wraps, beside an ideograph (the scanner splits CJK runs into one word
per ideograph for this) or after a dash; words glued to the one that does not fit move to the next line with it
(`line_box::glued_tail`). An inline box's left and right padding, border and margin go before its first word and
after its last.

## Restyle

Pointer events go to the element under the pointer (`document::element_at` hit-tests the boxes, `event_target`
names the element). A change of `:hover` or `:active` restyles only the elements whose matched rules change
(`element::find_styles_changes`), then `document::restyled` lets the boxes catch up (`layout_box::apply_restyle`),
comparing each box's style with its element's new one (`compare_styles`):

- a change only paint sees (colour, background, decoration that measures the same) re-records the display list;
- a change to the box model, the font or anything else layout reads updates the boxes' styles in place, measures
  their text again if the font changed, and marks them dirty: the next draw lays the page out again, and only
  the dirty boxes and those around them are laid out, every other formatting context being put back from its
  memo;
- a change to what boxes there are — display, generated content, list markers, white-space, text-transform —
  builds the box tree again.

## Paint

The paint walk (`paint.cpp`) visits the boxes layer by layer — block backgrounds and borders, floats, inline
content, then positioned descendants in `z-index` order — and records what it would draw into a `display_list`:
text, backgrounds, borders, list markers and clips, in document coordinates, those of fixed boxes in the
viewport's. `document::draw` records it once after each layout or restyle and replays it on every paint at the
scroll offset, skipping the items outside the area being drawn, through `renderer` (`style.cpp`), which clips
and forwards every call to the host's stateless `device_context`. A text item views the box tree's text, so the
list is dropped with the tree. Hit testing walks the boxes in the same order (`get_element_by_point`).

## The host side

`src/potato/webvis_host.cpp` implements `webvis::host` and `device_context` over libdesktop: fonts are made from
the first family in a `font-family` list that the system has, as libdesktop's `render::resolve_font_family` finds it
(`platform_font_families` adds the names a browser takes for one another, such as Courier New for Courier, the
generic names only CSS has, and serif, a page's default font, last), text is measured through libdesktop's measure
context and cached by font and word across documents, images are decoded by libdesktop (an SVG is a stand-in, the
frame of its size, which sizes an `<img>` and is not painted as a background), a `data:` URL is read in place by
libdesktop's web client, so it loads offline too, and every resource completes on the UI thread. A page's address
is where the server's redirects led (`on_url`), so its links resolve against that. `capture.cpp` is the `--render:`
mode: a page laid out at a given width, painted through libdesktop's software render context and written as an opaque
PNG by libdesktop's `platform::encode_png`.

## What is not there yet

- Only boxes that hold their floats are memoised: a plain block's layout depends on the floats around it, so the
  blocks on the way from a restyled box to its formatting context's root, and their inline content, are laid out
  again.
- Text is placed word by word: each word and space is a box of its own, measured alone and rounded up to a whole
  pixel, so a line comes out wider than its text measured as one run - by most of a pixel a word - and wraps a little
  sooner than a browser's; a line breaks between the boxes, and there are no text runs, shaping across words or a
  Unicode line breaker.
- Generated content lives in the DOM as `::before`/`::after` elements, made again when their element restyles.
- `min()`, `max()`, `clamp()` and CSS counters are not computed.
