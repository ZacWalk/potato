# Potato design

Potato is two programs in one repository: webvis, an HTML and CSS engine on `dd.h` alone, and a browser on libdesktop
that hosts it in a window, in console modes that open none, and in agent sessions. The engine reaches fonts, drawing,
resources and its window only through three tables the browser fills, `wv_host`, `wv_device` and `wv_view` in `wv.h`,
so one engine serves the window, the console modes and the tests. The browser follows
[apps.md](../../dd/docs/apps.md), [memory.md](../../dd/docs/memory.md) and [threads.md](../../dd/docs/threads.md);
its agent tools are in [mcp.md](mcp.md), its commands and rules in [AGENTS.md](../AGENTS.md). The sources are in
`src/`, the tests in `tests/`.

## The parts

| Part | What it does |
| --- | --- |
| `wv.h` | the engine's interface: documents, and the host, device and view tables |
| `wv_document.c` | parsing, the cascade's driver, render and draw, pointer events, requests, headless layout |
| `wv_element.c`, `wv_style.c` | elements and selector matching; declarations, media queries and stylesheets |
| `wv_computed.c` | computed styles and their sharing, the document's fonts, lengths |
| `wv_box.c` | the box tree, built from the styled elements, and its restyles |
| `wv_block.c` | the formatting contexts' dispatch, block layout and the layout memo |
| `wv_inline.c`, `wv_flex.c`, `wv_grid.c`, `wv_table.c` | the other formatting contexts |
| `wv_paint.c` | the paint order, the display list, hit testing |
| `wv_draw.c` | backgrounds, masks, gradients, borders, rounded corners and list markers, on the device's few calls |
| `wv_field.c` | form controls: their sizes and how they are drawn |
| `wv_core.c` | vectors, maps and strings in arenas, lengths, colours, charsets, the host global |
| `res/master.css` | the user-agent stylesheet, compiled into webvis |
| `pt_main.c` | `main`: a console mode, or the run |
| `pt_app.c` | the one state, navigation, history, the page's download, `--eval:`, the self-test |
| `pt_views.c` | commands, menus, appearance, views, and the handler of every post |
| `pt_page.c` | the page: layout at the window's width and zoom, paint, find, scrolling, hit testing |
| `pt_host.c` | `wv_host` and `wv_device`: fonts, the word cache, images, `data:` URLs, resource downloads |
| `pt_svg.c` | SVG pictures, rasterised to images |
| `pt_capture.c` | `--layout:`, `--render:` and PNG files |
| `pt_agent.c` | the MCP tools |
| `pt_url.c` | URLs and paths, zoom levels, bookmarks, address suggestions |
| `pt_text_*.c` | the system's text engine, for the console modes |
| `tests/` | `webvis_tests`, the engine's suites; `potato_tests`, the browser's |

## Data

- **Three statics**: `g_app` (`pt_app_state`) holds the options, the embedded views, the page, the address and
  title, the history, the page's web session and the `--eval:` state; `g_host` (`pt_host_state`) the resources'
  session and jobs, the font table and the word cache; `g_page_dl` the page download's callback context. They live as
  long as the process, so every callback's `ctx` outlives its request
  ([web.md](../../libdesktop/docs/web.md#asynchronous-requests)).
- **One allocator**: `main` gives `pt_app_init` `sys_heap_allocator()`; `pf_config.alloc` hands it to the platform,
  whose `pf_post_block` blocks must come from it, and `wv_host.alloc` to every document
  ([memory.md](../../dd/docs/memory.md#the-allocator)).
- **One host**: `pt_app_init` installs the engine's host (`pt_host_install`, `wv_set_host`) before any document is
  made, and it outlives the last; the engine's tests install their own.
- **One document**: `pt_page_state.doc` is the page shown, and `pt_page_load_html` destroys it before making the
  next. There is no page cache: going back or forward to another page loads it again and restores the `scroll_y` its
  history entry kept.
- **A document's arenas**, from the host's allocator, one for each lifetime:

| Arena | Holds | Given back |
| --- | --- | --- |
| `arena` | elements, stylesheets, fonts, image URLs, requests, generated content | with the document |
| `styles` | computed styles | before each cascade |
| `boxes` | the box tree, the layout memo, fixed boxes | before each build of the tree |
| `paint` | the display list | before each recording |
| `scratch` | a call's temporaries | by the call, which restores its mark |

- **Styles are forgotten with their arena**: when a cascade gives `styles` back, `forget_styles` points every element
  at the initial style, so nothing reads the last cascade's values. A hover restyle computes the changed elements
  again without a cascade, adding to `styles` and `arena`: `styles` comes back at the next cascade, `arena` only with
  the document.
- **Requests**: each stylesheet or image a document asks for is a request in `arena`, named by its index and
  answered once; a second answer, or one for an index the document never made, is dropped and its image released.
  An answer names where it came from after redirects, and a stylesheet's own URLs and imports resolve against that.
  The `images` map holds null for an image on its way, so each URL is asked for once.
- **Images**: a `wv_image` is a record from the allocator that owns its pixels, a decoded `pf_image_block`, or an SVG's
  source, drawn by `pt_svg_draw` at the size it is shown. A drawing, and a picture tinted for a mask, keeps its last 8
  sizes and tints as textures (`image_variant`), at most 2048 a side: a larger one is stretched. One used in the
  current recording is never dropped, since the frame still draws it, so a page showing more keeps up to 32; past that,
  the nearest size of the same tint is drawn instead. An SVG that cannot be drawn is a stand-in, a grey box crossed at
  the size it names (300 by 150 if none, at most 2048 a side). Each picture is put in a texture table when it is made,
  `pf_textures()` in a run or the standalone table in a console mode, remembers which, and `release_image` takes it
  out of that table and frees it ([draw.md](../../libdesktop/docs/draw.md#surfaces-and-textures)).
- **Fonts**: `host_create_font` keeps one entry for each family, size, weight and style, and answers its index plus one;
  with all 1024 taken, a further font shows in the entry nearest in size, then weight. `destroy_font` does nothing, so a
  handle holds across documents and the word cache can key on it. An entry keeps up to 16 faces made for other device
  scales; past that, each draw asks the text cache for one.
- **The word cache**: an open-addressing table of widths keyed on the text, the font and the text cache, its words in
  `word_arena`, emptied once it counts 200000 words or 16 MB of them. A run over 1024 bytes is measured each time and
  not kept. Text is measured with the unscaled face.
- **Scratch files**: a resource download writes into a file in the system's temporary folder (`pt_scratch_file`),
  counted by reference: the job holds one, a callback writing to it holds its own while it writes, and the last
  release deletes it.
- **What persists**: the appearance alone. The bookmarks are a constant table (`pt_bookmarks`), and the history
  lasts as long as the run.

## Threads

The UI thread parses, styles, lays out and paints each document. Two `web_async_session`s download, and their callbacks
run on the session's threads ([web.md](../../libdesktop/docs/web.md#asynchronous-requests)):

| Session | Made | Requests | Carries |
| --- | --- | --- | --- |
| `g_app.http` | by `load_url`, for the first web page | 16 | the page, packed into one block |
| `g_host.session` | at start, unless an agent lacks the network | 64 | stylesheets and images, in files |

The resources are read and decoded on one strand, `g_host.decode_strand`, over a one-thread `sys_tasks` of the host's
own: `app_start` starts it (`pt_host_start_decoder`) and `app_stop` stops it. The console modes and the tests that do
not start it have the UI thread decode instead.

What crosses ([platform.md](../../libdesktop/docs/platform.md#posted-work)):

- **The page**: `dl_finish` packs the address asked, the address landed on, the content type, the body and any error
  into one block (`pt_page_done_header`) and hands it to the page view with `pf_post_block`
  ([memory.md](../../dd/docs/memory.md#packed-blocks)). `handle_page_done_post` checks the block and drops it unless
  its token is the current `load_token`, which changes whenever the previous download is stopped
  ([threads.md](../../dd/docs/threads.md#currency)). A body past `PT_MAX_DOCUMENT_BYTES` (64 MiB) or a response whose address, type or body
  could not be kept comes as an error instead. A block that cannot be made becomes a `PT_POST_PAGE_FAILED` post of
  the token alone, which ends the load as a failed page. A block or token the platform refuses is parked in
  `g_page_parked`, under its own lock, and
  the page view's resource sweep, which runs while the page loads, takes it (`take_parked_page`) and hears it as its
  post would be; `stop_page_download` discards what a stopped load left there. `dl_headers` posts a
  `pt_page_headers_msg`, the status and length, which fit `PF_POST_PAYLOAD`.
  `g_page_dl` is reused only after `stop_page_download` has called `web_async_stop`, which waits for the callbacks to
  end.
- **A resource** is a job in one of `g_host.jobs`' 512 slots, named by a ticket: its slot and the generation the
  slot was taken with. `host_load_resource` gives the job its own copy of the address; a web address is fetched by the
  resources' session, whose callbacks keep the address its redirects led to, write the response into the job's
  scratch file and hand a whole response under
  400 to the decode strand, while a local file or a `data:` URL goes to the strand at once. The strand takes the
  job's address and file under the lock, reads and decodes outside it into memory of its own (a stylesheet's text,
  or an image with no texture), and gives the job what it made only while the ticket still names a job being
  decoded; otherwise it frees it. A ready job's ticket is posted to the page view (`PT_POST_RESOURCE`), and
  `pt_host_handle_resource_post` retires the job under the lock, gives an image its texture, since the texture table
  is the UI thread's, and answers its document. A job answered, or cancelled with its document, leaves its ticket
  naming nothing, so a late callback, decode or post finds no job; the slot's generation must still match the
  ticket's.
- **Local files and `data:` URLs** are answered from a post too, never from inside `load_resource`: `wv.h` forbids
  that, since the cascade asks for stylesheets as it walks and an answer would change the sheets under it.
  `host_load_resource` refuses a local path from a web document, and one `PT_URL_CAP` bytes or more, as a failed
  resource: a web page reads no file of this machine.
- **Nothing waits on a post**: a post refused, as with no run, or dropped leaves its job ready. While any request is
  outstanding the page view's timer (`PT_TIMER_RESOURCES`, every 250 ms) answers up to 16 ready jobs a sweep
  (`pt_host_deliver_resources`). A request made while every slot is taken waits, in order, in `g_host.deferred` for
  one to free, and a fetch past the session's 64 waits in its slot. If the deferred queue cannot grow, the host
  frees its address copy and refuses admission; Webvis reports one failed resource after the callback returns.
  A job the strand refuses (not started, stopped, or its queue full) is made ready undecoded, and the UI thread
  decodes it as it answers it.
- **Without a run**, in the console modes, `pt_host_drain_headless` answers the ready jobs on the calling thread,
  sweep after sweep, until a sweep finds nothing to do.
- **The open-file dialog** answers with `PT_POST_OPEN_FILE`, whose paths block is checked with `pf_paths_check`; a
  dropped file comes as a drop event, on the UI thread.

**Cancelling and stopping**: destroying a document calls `cancel_resources`, which retires its jobs under the lock,
cancels their fetches and discards their files outside it, and drops its waiting requests; a decode in hand for one
of them is freed by the strand when it finds the ticket dead. `app_stop` cancels the page's download, stops both
sessions and closes the page (`pt_page_close`), so the last document's images leave the texture table before the
platform destroys it, then stops the decode strand (`pt_host_stop_decoder`): it closes the strand's queue, waits for
the decode in hand, and makes ready the jobs the strand had not begun. `pt_app_fini` destroys the sessions and the
strand's tasks after the run, and `pt_host_shutdown` frees what no document took. No callback stops its own session.

| Lock | Guards |
| --- | --- |
| `g_host.jobs_lock` | the jobs' slots, for the UI thread, the sessions' callbacks and the decode strand; never held across file I/O, a post, decoding or an allocation |
| `g_page_parked.lock` | a page's ending whose post was refused |
| a scratch file's `sys_mutex` | its writes, its closing and its deletion |

**Traps**:

- A local page, unlike its resources, is read on the UI thread (`pt_read_local_file` in `load_url`, at most
  `PT_MAX_DOCUMENT_BYTES`), so a large one holds the loop up.
- The strand's queue holds 512 decodes; a stale one, for a job already cancelled, still takes a place until the
  strand reaches it, and a decode the full queue refuses is done on the UI thread.

## The engine

- **Work is lazy**: a change sets what it invalidates (`styles_dirty`, `layout_tree_dirty`, `layout_needed`,
  `display_list_dirty`), and the next `wv_document_render` or `wv_document_draw` does it. Drawing replays the display
  list at the scroll offset, so scrolling records nothing.
- **One cascade for a burst**: an arriving stylesheet marks the styles dirty and asks the view for a layout
  (`request_restyle`), so the sheets that land before the next paint share one cascade. If copying its text fails,
  it is reported as a failed resource instead.
- **Every cascade builds the box tree again**: `update_styles` gives `styles` back, has every element forget its
  styles (`forget_styles`), styles them again and builds the tree again in `boxes`, so no box outlives the styles it
  is built from.
- **Sheets are found as the cascade walks**: its first step, `wv_el_parse_attributes`, reads each `<style>` and
  `<link>` it reaches, each taking its place in document order from `wv_doc_next_sheet`. A place
  (`wv_sheet_place`) is the top-level sheet's number above four levels of import numbers, and an `@import` takes the
  next free level below its importer's (`wv_sheet_import_place`), so its rules, added when it lands, rank before the
  importer's own, as CSS ranks them; an import five levels deep, or past the 4095th of one sheet, is dropped. An import
  applies where both its own media query and its importer's hold, and one that names a sheet among its importers is
  not fetched again (`wv_sheet_holds`). `@charset`, `@import`, `@namespace` and a statement `@layer` end at their
  semicolon (`atrule_end`), so they never take the next rule with them. An `@import` after any other rule, or inside
  a block, is ignored, as CSS ignores it (`parsing_past_imports`).
- **Media**: the features are the client's width and height, 96 dpi and the host's `screen_size`. When they change,
  `wv_document_update_styles` evaluates the media lists again and cascades only if a result changed. A query the
  engine cannot read, such as a length in an unknown unit or without one, matches nothing (`media_length`).
- **Restyles**: a change of `:hover` or `:active` restyles only the elements it touches
  (`wv_el_find_styles_changes`), and `wv_box_apply_restyle` decides what that costs: a new tree, a layout or a paint.
- **The layout memo**: a box that holds its floats keeps its last layout in `boxes`, keyed on the width, the pass and
  the document's `layout_epoch`, and reuses it when asked the same. `wv_document_set_client` moves the epoch whenever
  the client rectangle changes, and `wv_box_mark_dirty` voids a box's memo and its ancestors'.
  A flex row's item also keeps the two widths its row measured it at (`measure_row_item`): its own layout replaces its
  memo, and measuring it again each time would double the work at every level of nested rows.
  A box also keeps its width at the last few widths it was measured at (`wv_box_measure`), for tables within tables.
- **Text in a flex or grid container**: each run of text becomes one item, in an anonymous block (`wrap_item_text`).
- **Images**: an arrival puts the image in the map, releasing any it replaces, marks the boxes that show it
  (`wv_box_image_arrived`) and asks the view for a layout. `wv_renderer_draw_background` tiles
  a background image over its box as `background-repeat` says.
- **A clicked link**: `wv_doc_on_anchor_click` calls `wv_view.open` inside the pointer event, and `wv.h` asks the
  host to navigate later. `page_wv_open` keeps the address (`open_url`), and the canvas follows it once the
  document's call has returned (`follow_open_link`), since a page that loads at once (a local file,
  `res://test.htm`, an error page) destroys the document.
- **Headless layout**: `wv_layout_html_headless` lays a page out with a silent view at `https://example.invalid/` and
  destroys it before it returns. Nothing handles posts meanwhile, so nothing it asks for lands, and the same input
  gives the same output. The self-test, `--layout:` and the `layout` suite use it.

## Laying out and painting

- **Units**: the page lays out in CSS pixels, the window's DIPs divided by the zoom, and the device draws at the zoom
  times the display's scale, so the display list holds CSS pixels and the device alone scales them.
- **The gutter**: `pt_page_do_layout` lays the page out at the full width and, if it is taller than the viewport,
  again at the width less the scrollbar's gutter: the scrollbar's 24 DIPs (`PT_BASE_SCROLLBAR_W`) over the zoom. The
  client rectangle differs between the two, so each relayout of a tall page moves the epoch twice and reuses no layout
  from the one before; a media query between the two widths costs a second cascade.
- **What lays out again**: an arriving resource (`page_wv_layout` clears `last_layout_width`), a zoom, and a change of
  the window's width or height, since the height decides height media queries, `vh` lengths and the scrollbar.
- **Positions survive layouts**: a restored scroll position (`restore_scroll`) or a fragment's anchor is applied after
  every layout, since arriving stylesheets and images move the content, until the reader scrolls
  (`pt_page_scroll_by_reader` clears both).
- **Find** runs again after every layout, into `find_arena`, since its matches are box positions.
- **Line wrapping** keeps words together on the current line if scratch cannot hold them for the next line.
- **The paint** fills the canvas white, then draws the document at the scroll offset, the find highlights over it and
  the scrollbar. If recording runs out of memory, the incomplete display list is not drawn and the next paint tries
  to record it again. If replay cannot retain a clip, it stops rather than drawing outside it.
- **Clips** nest: a box draws within every box around it that hides its overflow. An absolutely placed box escapes the
  clips between it and its containing block, a fixed one all of them, and what is clipped away is not hit either. The
  root's overflow is the window's, and the body's too when the root sets none.
- **Limits on a page's work**: a page's spans add at most 1000000 empty table cells (`WV_TABLE_MAX_EMPTY`), and a
  drawing stops at its budget of steps, which its shapes and its stylesheet's selectors both spend (`pt_svg.c`).
- **Traps**: text is measured with the unscaled face and drawn with a face made for the device's scale, so a drawn
  run need not be its measured width times the scale. A restyle that needs layout is laid out by `wv_document_draw`
  at the last width, without the gutter's decision, the anchor or find.

## Navigation and history

- **`load_url`** starts every load. It moves `load_token` on and stops the page's download, then:
  - `res://test.htm` and `about:blank` show the start page embedded in the executable;
  - a path or `file:` address is read on the UI thread (`pt_read_local_file`, at most `PT_MAX_DOCUMENT_BYTES`) and
    shown at once, a `.txt` file as plain text; a file that cannot be read shows an error page;
  - a web address starts the page's download, unless an agent session lacks the network permission;
  - anything else, and a folder, shows an error page, made in place and shown at once.
- **A page that lands** takes the address it landed on, after redirects, as the current address and the history
  entry's, and the address bar follows (`pt_page_landed`). A redirect whose address is `PT_URL_CAP` bytes or more fails
  the load as the address it asked for, which stays both. A failed load keeps the address it asked for in both too, so
  Back and Forward still go to the pages beside it. An error or an empty body shows the error as plain text; a
  plain-text type is shown as plain text. The HTTP status is not read, so an error status shows the server's body.
- **History**: `pt_navigate` resolves a link's address against the page's and copies it into the scratch arena before
  anything moves, since the address may be one of the history's own entries. It keeps the scroll position in the current
  entry (`remember_scroll`), unless that entry's page is still loading, drops the entries ahead, and adds one unless it
  repeats the current; at 256 the oldest goes. An address of `PT_URL_CAP` bytes or more is refused before the history
  changes. Back, forward and reload copy their entry's address the same way (`move_in_history`), and back and forward
  keep the position too.
- **Addresses** are kept whole or not at all: `pt_url_copy` is the one copy into a `PT_URL_CAP` buffer, and it leaves
  its destination as it was when the address does not fit. The current address is set by `set_current_url`, which
  empties it rather than cutting it short. A typed `host:8080` is a host and its port (`pt_has_scheme`); in a link,
  whatever comes before the colon is a scheme (`pt_is_absolute_url`).
- **File URLs** decode once. `file_url_to_path` cuts the query and fragment before it decodes, so `%23` is a `#` in a
  name and only a literal `#` starts the fragment. A local target that has a `#`, a `?` or a query is written as a
  file URL with those escaped (`local_target`), so its delimiters stay its own; any other is a plain path.
- **Policy**: a web page follows only web addresses, from a link or `click_link` (`pt_page_may_open`), and reads no
  local file as a resource (`host_load_resource`).
- **`show_url`** follows each of them. While a document is shown and no page is loading, an address in the same
  document scrolls in place when it has a fragment or comes from back or forward: to the entry's position, or else to
  the anchor. Anything else loads, and back and forward restore the entry's position once it lands. `pt_reload`
  loads the entry again and keeps the position.
- **Agent sessions** navigate through the same calls ([mcp.md](mcp.md)).

## Console modes

`main` reads the switches (`pt_parse_options`); when one names a console mode it runs it, with no window and no
loop, prints to the console and returns its exit code, 0 for success.

| Mode | Switches | Exit codes |
| --- | --- | --- |
| self-test | `--test`, or `--test-offline` without the web | 10 start page; 4 fetch, 5 status, 6 empty body |
| layout | `--layout:<file>` or `--layout <file>` | 11 unreadable; 12 zero height |
| render | `--render:<file-or-url> --png:<file>` | 11 the input; 12 the layout; 13 the drawing or the PNG |

- **The self-test** lays the start page out at 1280 by 800; `--test` then fetches `http://example.com/`,
  `https://example.com/`, `https://www.google.com/` and `https://en.wikipedia.org/wiki/Main_Page` with `web_fetch`,
  30 s each, and the first failure decides the code. `/test` and `-test` work too.
- **`--layout:`** lays the file out at `--width:` (1902 by default) with a viewport 896 high, and prints its size with
  the parse-and-style and layout times, the node statistics, the anomalies or `anomalies: none`, and the box tree to
  `--dump:N` levels (`--dump`: 64). `--repeat:N` runs it N times, `--verbose` prints the engine's diagnostics, and
  `--dump-json` prints the layout as JSON alone.
- **`--render:`** draws with the standalone text host (`pt_text_*.c`) at a scale of 1, `--width:` wide (1280 by
  default). A web page is fetched with `web_fetch`, takes the address it landed on as its base, and opens the
  resources' session; a file is its own base, as in the window, so its relative stylesheets and images load, and with
  no network its web addresses fail. Every 50 ms it answers what is ready (`pt_host_drain_headless`) and lays the
  page out again, since what lands can ask for more, until none is pending and 1.5 s pass quietly (at once for a
  file), or 60 s in all; then it draws `--height:` pixels, or the page's height up to 32000, with a viewport of
  `--height:` or 896. `--preview:<width>` also writes a scaled copy to `<name>-preview.png`.
- **`--eval:<address>`** opens the window out of sight, loads the address and prints a timed log of navigation,
  layouts and resources. Every 100 ms (`PT_TIMER_EVAL`) it checks whether the page has settled, loaded with nothing
  pending: after 2 s with nothing logged it runs the next `--then:` step (`click:<text>`, `back`, `forward`,
  `scroll:<y>`, `open:<text>`; at most 64), and with the steps done, after 5 s quiet, or at 60 s plus 30 s a step in
  all, it logs the state, writes the window to `--png:` if given, and closes it.
- **CTest** runs `potato_selftest` (`--test-offline`) and, labelled `network`, `potato_network` (`--test`), each with
  `SDL_VIDEODRIVER=offscreen` off Windows. The `layout` suite lays the saved pages in `test-files/` out at 1902 by 896
  with the system's fonts and holds each to its recorded size, skipping where the fonts measure otherwise.

## Where this lives

| Subject | File and symbol |
| --- | --- |
| The engine's tables | `wv.h`: `wv_host`, `wv_device`, `wv_view`, `wv_set_host` |
| A document | `wv_internal.h`: `wv_document`; `wv_document.c`: `wv_document_create`, `wv_document_destroy` |
| The cascade | `wv_document.c`: `wv_document_update_styles`, `update_styles`, `forget_styles` |
| Requests and answers | `wv_document.c`: `request`, `wv_document_resource_arrived`, `wv_doc_load_image` |
| Render, restyle | `wv_document.c`: `wv_document_render`, `wv_document_draw`; `wv_box.c`: `wv_box_apply_restyle` |
| The layout memo | `wv_block.c`: `wv_box_render`; `wv_box.c`: `wv_box_mark_dirty` |
| Headless layout | `wv_document.c`: `wv_layout_html_headless` |
| The state | `pt.h`: `pt_app_state`, `pt_page_state`; `pt_app.c`: `g_app`, `pt_app_init`, `pt_app_fini` |
| The run | `pt_main.c`: `main`, `app_start`, `app_stop` |
| The download | `pt_app.c`: `load_url`, `dl_finish`, `stop_page_download`; `pt_views.c`: `handle_page_done_post`, `handle_page_failed_post` |
| Posts | `pt_views.c`: `page_heard`, `UI_EV_POSTED` |
| Resources | `pt_host.c`: `host_load_resource`, `deliver_job`, `deliver_batch`, `pt_host_handle_resource_post`, `pt_host_deliver_resources` |
| The network | `pt_host.c`: `pt_host_open_network`, `host_cancel_resources`, `pt_host_stop_network`, `pt_host_shutdown` |
| Fonts and text | `pt_host.c`: `host_create_font`, `zoomed_face`, `host_text_width`, `dev_draw_text` |
| Images | `pt_host.c`: `struct wv_image`, `make_image_from_block`, `pt_release_image` |
| Page layout and paint | `pt_page.c`: `pt_page_do_layout`, `pt_page_paint`, `apply_anchor`, `page_wv_callbacks` |
| Navigation | `pt_app.c`: `pt_navigate`, `show_url`, `move_in_history`, `pt_go_back`, `pt_reload`, `pt_page_landed`, `set_current_url` |
| URLs and local files | `pt_url.c`: `pt_url_copy`, `pt_resolve_url`, `file_url_to_path`, `local_target`, `pt_read_local_file`; `pt_page.c`: `pt_page_may_open`, `follow_open_link` |
| Console modes | `pt_capture.c`: `pt_run_layout`, `pt_run_capture`; `pt_app.c`: `pt_run_self_test`, `pt_eval_tick` |
| Switches | `pt_app.c`: `pt_parse_options` |
