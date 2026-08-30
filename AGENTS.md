# Potato - Simple Web Browser

Potato is a web browser for Windows and Linux written in C++ with its own HTML/CSS engine: no webview or embedded browser component; parsing, styling, layout and painting are all done here. [README.md](README.md) says what it supports and how to build it. The repository holds two targets:

- **libwebvis** (`src/libwebvis`) — a standalone HTML/CSS layout and rendering engine, built as a static library. It owns parsing, the cascade, layout and the decision of what to paint where. It owns no window, no socket and no drawing surface, and it does **not** link libdesktop, so other applications can reuse it.
- **potato** (`src/potato`) — the browser itself: window, toolbar, address bar, navigation history, and the libdesktop-backed implementations of the two interfaces libwebvis needs.

## Architecture

- **The engine's pipeline** ([docs/architecture.md](docs/architecture.md) follows one page through it): a tokenizer (`html_scanner`) and parser (`parser`) build a DOM of `element`s owned by a `document`; stylesheets are parsed once into selectors (`css`) and typed declaration values (`style`, `css_value`), matched through id, class and tag buckets and an ancestor Bloom filter; the cascade runs lazily (`document::update_styles_if_needed`) and gives every element an immutable `computed_style`, shared by elements styled alike; the styled DOM builds a `layout_box` tree (`layout_box.cpp`) that layout and paint walk, never elements, laid out by one module per formatting context - `layout_block.cpp` and `layout_inline.cpp`'s line boxes, `layout_table.cpp`, `layout_flex.cpp`, `layout_grid.cpp` - with a box holding its floats remembered and put back at the same width, so a restyle lays out only what it changed; and the paint walk (`paint.cpp`) records a `display_list` once per layout, which `document::draw` replays at the scroll offset through `renderer` and `webvis::device_context`. `document::render(max_width)` needs no window, so layout runs headless.
- **Networking**: libwebvis never opens a socket. It asks for a URL through `webvis::host::load_resource` and is handed back text or a decoded image. Potato downloads each resource to a temp file with libdesktop's asynchronous HTTP services and completes the request on the UI thread; a page opened from disk has its resources read straight from disk, still completing on the UI thread. The page itself is fetched through its own HTTP session.
- **UI**: `main.cpp` builds a `ui::shell`, libdesktop's one-window application, whose content is an element tree: the title bar, with history before the address bar and the main menu (`...`, in `title_bar_parts::menu`) beside it, over the find bar (shown while finding) and a scrolling page element.
  - The main menu (`potato_app::main_menu`) is laid out as Chrome's, as far as Potato goes: Open file, History (Back, Forward and the pages visited, by their titles), Bookmarks, a row of Cut, Copy and Paste that works the address bar or the find bar's box, whichever has the keyboard, the Zoom row (Zoom out, the zoom, Zoom in, Full screen), Find, About Potato and Exit, each with its symbol and keys, a dimmed one saying why (`disabled_reason`) when the pointer rests on it. It is a button on the title bar rather than the shell's menu bar, so `potato_app::key` opens it on `Alt+F` (`ui::toolbar::open_menu`, or from the window's corner in full screen), and `build_ui` adds it to the shell's `ui::command_set` (`commands().add_menus`): `ui::shell::key_down`, which is final, runs its accelerators, the rows' buttons' among them, and hands `key` the keys they leave - from the address bar and the find box too, which pass on the keys they have no use for.
  - Page zoom is `page_element`'s: it lays the page out at the window's width divided by the zoom, keeps every position in CSS pixels, and draws through a `potato_device_context` that scales what it draws, with fonts made at the zoomed size (`webvis_host.cpp`). Find in page is `document::find_text`, the boxes of each match's words - none of the text a box hiding its overflow has no room to show, as a screen reader's labels are hidden - which the page lights and keeps the current one of in view, and looks for again whenever it is laid out.
  - The address bar is a `ui::completion_box` whose provider, `url_provider`, suggests the pages visited and the bookmarks that hold what was typed; Enter opens the suggestion the arrows chose, or else the text, read as a URL, a local path or a bare host name (`example.com` opens `https://example.com`). A link to a fragment of the page on screen scrolls rather than reloads, and a `text/plain` response or a local `.txt` file is shown as text.
  - The page's `<title>` (`view_host::title_changed`) names the window, the title bar - laid out again once the window is idle (`potato_app::idle`), as the page names itself while it is laid out or drawn - and the page's history entry, which keeps the scroll position it was left at, for Back, Forward and Reload to return to. Chrome's keys go back and forward (`Alt+Left`, `Alt+Right`), reload (`F5`, `Ctrl+R`) and home to the start page, from the address bar too.
- **Platform layer**: libdesktop's four libraries provide core values, platform services, render contexts and the drawn UI. CMake pulls libdesktop in with `FetchContent`, at the pin in `cmake/dd-dependencies.json`, building a sibling `../libdesktop` checkout in its place when one exists (`DD_SIBLINGS`, on). Only the **potato** target links it.

## The libwebvis boundary

Everything platform-specific reaches the engine through `src/libwebvis/webvis.h`:

- **`webvis::device_context`** — a *stateless* drawing surface. Every call carries its own coordinates and colours; there is no current pen, brush or transform to set up first. Only painting goes through it, which is what keeps layout headless. `push_clip`/`pop_clip` are the one piece of state and nest strictly.
- **`webvis::host`** — text measurement, resource loading and environment queries (screen size and DPI, URL resolution, charset decoding). Text measurement lives here rather than on the device context *precisely so that layout needs no surface*. A font is asked for with the element's whole `font-family` list (`font_desc::face`); the host draws with the first family it has. An image the host can only stand in for (an SVG, drawn as a frame of its size) says so (`image::stand_in`): it sizes an `<img>`, and is not painted as a CSS background.

`webvis::set_host()` installs the host before any document is created. The engine also calls `webvis::dispatch_to_ui()`, which the app forwards to the platform task queue.

Two rules keep the split honest:

- `src/libwebvis` contains no libdesktop include and no Windows SDK header. If the engine needs something from the machine, add it to `webvis::host` or `webvis::device_context` and implement it in `src/potato/webvis_host.cpp`.
- The user-agent stylesheet is compiled *into* the library from `src/libwebvis/res/master.css` by `cmake/embed_master_css.cmake`, so a consumer needs no data file alongside it.

Engine code lives in `namespace webvis`. `main.cpp` pulls it in with a using-directive; other consumers should qualify instead.

## Where things live

| Path | What it holds |
|---|---|
| `src/libwebvis/webvis.h` | The public API: the device context and host interfaces, shared value types, font and image handles, `view_host` |
| `src/libwebvis/` | The engine: `core` (CSS enums, `css_length`, string helpers, colour parsing, charset decoding, the unit-test harness), `style` (the CSS engine: declarations and their parsed values, selectors, media queries, the renderer), `element` (DOM nodes, attributes and hints, matching, generated content, pointer events), `computed_style` (the computed style, its cache and the styles of anonymous boxes), `layout_box` (the box tree and its builder), `layout_block`, `layout_inline`, `layout_table`, `layout_flex`, `layout_grid` (the formatting contexts), `paint` (the paint walk and hit testing), `display_list` (what paint records and replays), `document` (scanner, parser, document model, restyle and relayout, the headless layout harness and its tests); `pch.h` is the standard library only, by design |
| `src/potato/` | The browser: `main.cpp` (the app, its element tree, the command-line modes, `dispatch_to_ui`), `webvis_host.*` (fonts, images, HTTP and `data:` URLs, screen metrics over libdesktop; the SVG stand-in), `capture.*` (the `--render:` mode, its pictures encoded as opaque PNGs by libdesktop's `platform::encode_png`), `res/` (icon and the built-in test page) |
| `tests/` | `portable.cpp` (the engine's platform-free checks) and `smoke.cpp` (a build-only placeholder) |
| `test-files/` | Saved real pages, for `--layout:` and the fixture tests |
| `tools/` | `save_page.py`, which saves a page into `test-files/` with its stylesheets inlined; the icon generator |
| `docs/` | `architecture.md`, the engine's pipeline in depth |
| `cmake/` | `embed_master_css.cmake`, and `project-command.ps1`, which backs the project commands in `dd.psd1` |

## Build

```pwsh
.\dd.ps1 build                     # both configurations
.\dd.ps1 build debug
.\dd.ps1 test --label potato       # both configurations, each with the offline suite
.\dd.ps1 clean --dry-run           # dd removes only build trees it can verify
```

The vendored dd driver sets up the x64 MSVC environment itself, so no developer prompt is needed; `.\dd.ps1 doctor` reports anything missing. To drive CMake directly, from an x64 Developer PowerShell: `cmake --preset release`, then `cmake --build --preset release`.

On Linux, with GCC 13 or later, the `linux-debug` and `linux-release` presets do the same, and `pwsh ./dd.ps1 build` and `test --label headless` drive them; dd starts no GUI target there, so the browser runs from `Exe/`:

```bash
cmake --preset linux-debug && cmake --build --preset linux-debug
ctest --preset linux-debug -L headless
```

Each preset has its own build tree (`build/debug`, `build/release`, `build/linux-debug`, `build/linux-release`), and all link into `Exe/`, which is safe only because the file names differ (`potato-64d.exe`, `potato-64.exe`, and on Linux `potato-64d`, `potato-64`). Never point them at a shared name. A running copy makes the link fail with LNK1168, and dd does not close it; close it first: `Get-Process potato-64,potato-64d -EA SilentlyContinue | Stop-Process -Force`.

`POTATO_BUILD_APP=OFF` builds libwebvis and its portable checks without fetching libdesktop: the engine alone, which builds wherever there is a C++20 compiler. The browser needs Windows or Linux, the systems libdesktop has backends for.

`dd.ps1` and `.dd/` are the [dd](https://github.com/ZacWalk/dd) driver, vendored unmodified with its hashes in [docs/dd-upstream.json](docs/dd-upstream.json); never edit them. Potato's settings are in `dd.psd1`; libdesktop, the one dependency, is pinned in `cmake/dd-dependencies.json` as an `application` dependency — the browser's own `CMakeLists.txt` fetches it through `dd_dependency_arguments`, only when `POTATO_BUILD_APP` is on — with `"sibling": "../libdesktop"`, which [dd's sibling checkouts](https://github.com/ZacWalk/dd/blob/main/docs/dependencies.md#sibling-checkouts) builds in place of the pin where that folder exists. Move the pin there, never in `CMakeLists.txt`. `.\dd.ps1 commands --json` lists the project commands, `layout` and `analyze-wiki-css`, both `effects = 'read'`. dd documents its [CLI and MCP modes](https://github.com/ZacWalk/dd/blob/main/docs/mcp.md#two-modes) and [built-in commands](https://github.com/ZacWalk/dd/blob/main/docs/cli.md#commands).

## Testing

**Never launch a visible window to verify a change** — a popping UI steals focus and disrupts other work on the machine. `.\dd.ps1 run` does exactly that, and so does an unfiltered `.\dd.ps1 test`, whose smoke check opens the browser for a second; use `--label headless` (`potato` remains supported). Every mode below is windowless or offscreen and writes to the console, so an agent can read the result directly.

The executable is a GUI-subsystem binary, so PowerShell does not wait for it — force the wait with `| Out-String`, or use `Start-Process -NoNewWindow -Wait`. Piping to `Select-String` without `| Out-String` first can appear to hang. Redirect **stderr** too when chasing a crash: CRT and STL debug assertions report there and are otherwise invisible. On Linux it is an ordinary program (`./Exe/potato-64 --test-offline`); the windowless modes need no display, and `--eval:` runs where there is none on SDL's offscreen driver, `SDL_VIDEODRIVER=offscreen`, which CTest sets for the browser's tests.

### `--layout:<path>` — deterministic layout, no window, no message loop

```
Exe\potato-64.exe "--layout:test-files\x.html" -v --repeat:3 --width:1902 --dump:4
```

Reach for this first; `.\dd.ps1 layout --file <path>` runs it too. It lays a local file out through `layout_html_headless` and prints `<path>: <w>x<h> (parse+style N us, layout N us)` per repeat, then a `nodes:` line (the box tree's element, text and image boxes, its depth, the right-most edge, the `display:none` subtrees that generate no boxes) and an `anomalies:` line. Exit `0`, `11` for an unreadable file, `12` for zero height.

The anomaly scan is the fastest way to find a layout or cascade bug. It reports boxes that overflow the viewport, start left of the origin, have a negative size, are text with no height, or are an `<img>` with no width — and names the offending element, so the cause is usually obvious from the sample lines. It is ancestor-aware: a hidden subtree is not judged, and only the outermost overflowing box is reported. On the saved pages it reports nothing but a few negative-size boxes on the two Vector-styled articles, `wikipedia-potato.html` and `wikipedia-alan-turing.html`: the skin's visually hidden labels, one-pixel clipped boxes with negative margins, which a browser draws nothing of either. Anything else is new.

`--dump:N` prints the box tree to depth N as `{label} [x,y WxH] {display}`. Pair it with a hand-written probe file that bisects a suspect declaration list into numbered variants — that turns "the page looks wrong" into a one-line answer far faster than reading layout code.

The UI queue is never drained, so no asynchronous stylesheet or image is ever applied and **dimensions are exactly reproducible** — the only sound basis for judging a layout change. It also means a fault in how a late stylesheet is applied cannot be reproduced here: save the page's HTML and its stylesheets apart, lay it out, add the sheets with `document::add_stylesheet` and lay it out again, as the live window does. `-v`/`--verbose` adds `view_host::diagnostic` (including the phase split: `HTML parse`, then `ATTRIBUTES`/`MATCH`/`PARSE_STYLES` for the cascade, `BOXES` for building the box tree, `RENDER` for layout with the boxes laid out and put back, and `PAINT LIST` for recording the display list when a page is drawn), `resource_started` and `resource_finished`; without it the headless view swallows them, because the base `view_host` methods are empty.

The Wikipedia articles in `test-files/` were saved two ways. `wikipedia-web-browser.html`, `wikipedia-comparison-of-web-browsers.html` and `wikipedia-main-page.html` are the HTML as served, so offline they lay out without the skin's stylesheets, which `load.php` serves; `wikipedia-potato.html` and `wikipedia-alan-turing.html` were saved by `python tools/save_page.py <url> <file>`, which inlines each `<link rel=stylesheet>` as a `<style>`, so they lay out as a reader sees them, in Vector 2022. Save a new page that way.

Headless is offline. `potato_app::start` opens the HTTP sessions only once the window is made, so in `--layout:` and the self-test every external stylesheet or image request fails at once: nothing is fetched, no scratch file is left in the temp folder, and timings do not depend on the network. A single timing is still noisy; trust the dimensions.

### `--render:<file-or-url>` — the page as a picture

```
Exe\potato-64.exe "--render:test-files\wikipedia-potato.html" "--png:tmp\potato.png" --width:1280 --preview:512
Exe\potato-64.exe "--render:https://en.wikipedia.org/wiki/Potato" "--png:tmp\live.png" --width:1280 --height:900
```

Lays a page out at `--width:` and paints it through libdesktop's software renderer into a PNG: the whole page, up to 32,000 pixels tall, or the top `--height:N` of it. A file renders offline, as `--layout:` lays it out, so the picture is as reproducible as the dimensions; a URL is fetched with everything it names and painted once the requests have been quiet for a second and a half. `--preview:W` also writes `<name>-preview.png`, scaled to W pixels wide. **Look at the preview or a crop, never the full capture**: a whole article at 1280 pixels is tens of megapixels. It prints the size and the anomaly line as `--layout:` does; `-v` adds the samples and every resource. Exit `0`, `11` for a bad argument or an unreadable page, `12` when it lays out to nothing, `13` when the PNG cannot be written.

### `--test` — the regression gate

```
Exe\potato-64.exe --test-offline
Exe\potato-64.exe --test
```

Runs the unit suite — libwebvis's tests plus the browser's own, which `register_shell_tests` in `main.cpp` adds to the same table — prints every case, failure detail and actual pass/fail totals, and writes a supplementary HTML report to a file in the temp folder, whose path it prints. `--test-offline` stops there; it is what `dd test --label headless` and `--label potato` run. `--test` then fetches four live URLs, so it also fails when the network is down, for reasons unrelated to a change; CTest runs it as `potato_network` under the `network` label. Exit `0`, `10` on a unit failure or empty run, or `1`–`6` for a failed fetch.

Two kinds of layout test live in the suite. The **fixture** tests assert the exact size of the pages in `test-files/`, and skip when that folder is absent. They are a change detector, not a statement that the page is correct — a recorded size can just as easily encode a bug, so never treat one as proof; when a deliberate fix moves them, re-record them. The sizes hold only where text measures as it did when they were recorded, in Windows' fonts: a line in each family the pages fall back on (`measures_as_recorded` in `document.cpp`) tells, and a host whose fonts measure otherwise — Linux, where fontconfig chooses other faces — reports them `SKIP` and counts them as skipped. The **behavioural** tests use `layout_html_headless_probe(html, width, id)`, which lays out an inline snippet and returns the box of one element by id. Add one for every cascade or layout bug fixed: they are tiny, hermetic, and state the actual contract rather than a number that drifts.

### `-mcp` — an agent's session

```
python ..\libdesktop\tools\mcp_client.py --exe Exe\potato-64.exe --args https://en.wikipedia.org/wiki/Potato --allow network,capture --size 1280x860 --call screenshot path=tmp\page.png
```

Potato is a `ui::shell`, so `parse_command_line` hands its command line to `serve_agent`: `-mcp` serves libdesktop's [agent mode](https://github.com/ZacWalk/libdesktop/blob/main/docs/agent.md) on stdin and stdout, the window out of sight unless `-mcp-ui:visible`, and `-tool:<name>` calls one tool and prints its result. A plain argument is the page to open, as it is for the browser. The tools are the shared session's - the window's elements, input, the main menu's commands, screenshots - and `wait_until_idle` and a screenshot wait while the page and what it names are coming (`potato_app::agent_busy`); `ui_state` says what the window shows: the address, the title, Back and Forward, the zoom, full screen and what the find bar looks for (`potato_app::agent_view`). The commands are the main menu's (`potato_app::agent_commands`, through `ui::agent_commands_of`), each named by its `id` - `find`, `zoom_in`, `history_back`, and `reset_zoom` and `full_screen`, which hold whatever the Zoom row shows - and the pages History and Bookmarks list by their text after their menu's id, `bookmarks_wikipedia`; Cut, Copy and Paste need `write`, a bookmark `network`, and Exit, which would end the session, is refused. The network is a tier of its own: without `-mcp-allow:network` (the client's `--allow network`) Potato opens no HTTP session, and a web address shows a page saying the network is not allowed; files on disk and the built-in page still open. libdesktop's `tools/mcp_client.py` is the client to drive it with, and `potato-agent`, a CTest test under the `headless` label, drives a session as an agent does, through libdesktop's `tools/agent_smoke.py`. `README.md` says how `potato.png` is made through it.

### `--eval:<url>` — the live pipeline, offscreen

```
Exe\potato-64.exe "--eval:https://example.com/"
```

Runs the real UI path — window, message loop, asynchronous resource loading — with the window created offscreen and never activated, so it paints and lays out without appearing or taking focus. It logs `[  N ms] message` and closes after 5 s of quiet or a cap of 60 s, and 30 s more for each step below, ending with `Evaluation complete: pending=, failed=, timed_out=` and a `State:` line: the URL, the address bar, the title, the scroll position and whether Back and Forward are available.

Navigation is scripted with `--then:` steps, each run once the page before it has been quiet for two seconds: `click:<text>` scrolls the first link whose text holds `<text>` into view and clicks it through the pointer, as a reader would; `back`, `forward`, `scroll:<y>` and `open:<url>` do what they say. Each step logs the state before it. `--png:<file>`, with `--width:` and `--height:`, draws the whole window — title bar and page — into a PNG as the run ends.

```
Exe\potato-64.exe "--eval:https://en.wikipedia.org/wiki/Potato" "--then:click:Great Famine" --then:back --png:tmp\window.png
```

Use it only when a bug genuinely needs the network or the UI path. Results are **not reproducible**: asynchronous arrival order varies, so the number of layout passes and the final height change from run to run. Never treat an `--eval:` delta as evidence of a regression — save the page into `test-files/` and use `--layout:` instead.

## Threading model

One thread of our own, plus whatever libdesktop's asynchronous HTTP services use internally:

- **UI thread** — all DOM, style, layout and painting. It runs the message loop in `platform::run`, which drains the `platform::run_ui` tasks.
- **HTTP worker threads** — run the HTTP callbacks. They never touch the DOM; every result reaches the UI thread through `platform::run_ui`, which always queues, never runs the task inline and never waits for it.

The locks are short leaf-level guards around a container: `document::m_fonts_mutex`, and the HTTP client's request list and per-request mutexes in `webvis_host.cpp`. The invariant to preserve:

> No lock is ever held across a callout, a queued task, or another lock.

Font creation and the HTTP completion path both release their lock before calling out; keep it that way. With no lock held while waiting, a lock-ordering deadlock is not possible — so if the app freezes, suspect an infinite loop or memory corruption. A corrupted container walked by a tree or list traversal can spin forever, and a use-after-free presents as either a hang or an access violation.

## Performance notes

Release keeps the optimisation flags in `CMakeLists.txt` because these measurements were taken against them. Measure before optimising — `--layout:<file> -v --repeat:3` prints the phase split — rather than guessing:

- Styling, not layout, is the cost. On the comparison fixture, 2.6 MB of HTML, at 1902 pixels and after the first pass: `ATTRIBUTES` 9 ms, `MATCH` 24 ms, `PARSE_STYLES` 19 ms and `BOXES` (building the box tree, which measures every word) 26 ms, against 25 ms of layout (`RENDER`). The first pass takes far longer: it creates the fonts and measures every word through the text engine, about 5 µs a word. `PAINT LIST` is the paint walk, once per layout.
- Matching gathers candidates as raw pointers from the id, class and tag buckets into a reused buffer, and the ancestor Bloom filter rejects most of them before a selector is run.
- Declarations are parsed into `css_value`s once, with their stylesheet. `compute_style` then reads each element's winning declarations once, and elements decided by the same parent style, element type and declarations share the style computed first (`document::m_style_cache`): on the comparison fixture 7,500 styles are computed for 15,700 elements. An element whose font is its parent's takes the parent's handle.
- A box is 408 bytes and an element 408, and a big page has some 40,000 of each: allocating the box tree, much of it fresh memory, is most of `BOXES` beside text measurement.
- Layout trials are cheap the second time: a table, a grid and a caption measure min-content widths through `measure`, kept per box, and a box that holds its floats laid out again at the same width is put back from its memo. `RENDER` in `-v` prints how many boxes were laid out and how many put back.
- A word is measured once per font per document (`document::text_width`, looked up by a view of the word), and potato's host keeps the widths across documents, so the second page of a site measures little.
- Returning `string_view` from `get_style_property` was measured and rejected: few of its results are long enough to allocate, so it saves little for a change at every call site.

## Key conventions

- **Naming**: `lowercase_separated_by_underscores` for all identifiers — classes, functions, methods, variables, enum values. Member variables take an `m_` prefix, private members `_`.
- **File headers**: begin every source file with a `//` comment saying what it is for.
- **Layout**: `.clang-format` sets it — tabs, Allman braces, 120 columns. `.\dd.ps1 fmt` applies it to `include`, `src` and `tests` only, and needs clang-format on `PATH`, the only place dd looks; Visual Studio installs one in `VC\Tools\Llvm\x64\bin`. A hand-laid table, such as a run of one-line key dispatches, is fenced with `// clang-format off` and `// clang-format on`.
- **Warnings**: MSVC builds every target at `/W4` without a warning, and GCC at `-Wall -Wextra`. `.clang-tidy` holds the bug-finding and performance checks the code is linted with.
- **UTF-8 `std::string` everywhere.** No `std::wstring` or `wchar_t` in this repository; libdesktop converts at the Windows SDK boundary.
- Compare CSS and HTML vocabulary case-insensitively with the portable ASCII `is_equal` / `icmp` / `nicmp` helpers and the `ltstr` / `ltstr_sv` comparators, never locale-dependent CRT comparisons.
- CSS keyword sets are semicolon-delimited string tables (such as `border_style_strings`) searched by `value_index`; `prop_id` / `prop_id_strings` do the same for property names, and a property absent from that table is discarded at parse time.
- Internal CSS properties use the `-potato-` vendor prefix.
- No external HTML or CSS library — everything is self-contained in `src/`.

### Splitting CSS text

`split_string` never splits inside quotes or inside `( )`. Real stylesheets rely on that — `url(data:image/svg+xml;base64,...)` carries the declaration separator, `margin: calc(1px + 2px) 0` carries the value separator, and `:not(a, b)` carries the selector separator. Selector parsing has its own depth-aware `find_last_combinator` for the same reason: `:nth-child(2n+1)` must not split at its `+`. A new splitter must respect nesting too, or it reintroduces a whole family of silent bugs.
