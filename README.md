# Potato

[![Build](https://github.com/ZacWalk/potato/actions/workflows/build.yml/badge.svg)](https://github.com/ZacWalk/potato/actions/workflows/build.yml)

A web browser written from scratch in C++23 for Windows, Linux and macOS: HTML and some CSS, no JavaScript. Written to
learn CSS by implementing it — probably the worst web browser in the world — it is kept working well enough to
display Wikipedia.

![Potato showing English Wikipedia's article on the potato, in Wikipedia's Vector 2022 skin](potato.png)

## What is in the box

A reusable engine and the browser that drives it, with no third-party HTML or CSS library:

- **`src/libwebvis`** — the engine, a standalone static library: an HTML tokenizer and parser that survives
  real-world markup; a CSS engine with selectors, the cascade, media queries, `@supports`, `calc()`, custom
  properties and generated content, each element's style computed once and shared; a box tree of its own; block,
  inline, float, flex, grid and table layout that lays out again only what a restyle changed; and a display list
  that paint records once and replays. It links nothing platform-specific, not even
  [libdesktop](https://github.com/ZacWalk/libdesktop): its host hands it a drawing surface, text measurement and
  resources, so layout needs no window ([the boundary](AGENTS.md#the-libwebvis-boundary)).
- **`src/potato`** — the browser: the window, history, painting through libdesktop's renderer and loading through
  its asynchronous HTTP services, under the title bar Diffractor and ImageWalker share, with the symbols of the
  Fluent UI System Icons it embeds (MIT, from [Microsoft](https://github.com/microsoft/fluentui-system-icons)).
- **MCP** — `-mcp` opens a headless browser session that can navigate, read page text and headings, and follow
  links. Opening web URLs requires the network permission ([MCP setup and tools](docs/mcp.md)).

## Menu and keys

`...` at the end of the title bar, or `Alt+F` on Windows and Linux, drops down the main menu. On macOS,
use the system menu bar. The menu is laid out like Chrome's:

- **Open file...** (`Ctrl+O`) — a page on disk
- **History** — Back and Forward, then the pages visited, latest first, by their titles
- **Bookmarks** — Google, Wikipedia, BBC News, Hacker News, GitHub, Stack Overflow, Reddit and Diffractor, which
  the address bar also suggests
- **Cut, Copy, Paste** — a row of buttons working the address bar or the find bar, whichever has the keyboard
- **Zoom out, 100%, Zoom in, Full screen** — a row of buttons: Chrome's zoom levels from 25% to 500%, the zoom
  as it is (chosen, back to 100%), and the page filling the screen
- **Find...** (`Ctrl+F`), **About Potato** (the start page) and **Exit**

Each item shows its symbol and keys; a dimmed one says why when the pointer rests on it. There is no Settings,
Downloads, New window or More tools: Potato has none of those, and its bookmarks are fixed.

A zoomed page is laid out again to fit the window, and one zoom holds for every page. The find bar lights every
match as it is typed, the current one orange, counts them (`3/17`) and scrolls to the one chosen; it ignores the
case of A to Z. Full screen hides the title bar until `F11` brings it back.

| Key | |
|---|---|
| `Alt+F` | The main menu (Windows and Linux) |
| `Ctrl+O` | Open a page on disk |
| `Ctrl+L`, `Alt+D`, `F6` | Go to the address bar |
| `Alt+Left`, `Alt+Right` | Back, forward |
| `F5`, `Ctrl+R` | Reload |
| `Ctrl+F` | Find in the page |
| `F3`, or `Enter` in the find bar | The next match; with `Shift`, the one before |
| `Escape` | Close the find bar |
| `Ctrl++`, `Ctrl+-`, `Ctrl+0` | Zoom in, zoom out, back to 100% |
| `F11` | Full screen, and back |
| Browser Back, Forward, Refresh, Home, Stop | Back, forward, reload, the start page, stop loading |
| `Up`, `Down`, `Page Up`, `Page Down`, `Space`, `Home`, `End` | Scroll the page |

## Limitations

The engine does not support:

- in CSS Grid, named lines, column-first and dense auto-placement, subgrid, `auto-fill` and `auto-fit` (taken as
  one repetition) and aligning the tracks in the container;
- `min()`, `max()`, `clamp()` and `light-dark()`: a value using one falls back to the property's default;
- multi-column layout, so a long reference list is one column;
- `counter()` in generated content (ordered lists are numbered);
- `margin-inline`, `row-gap` and `column-gap` in a flex container, `object-fit` and `min-width: fit-content`;
- `vertical-align: sub` and `super`: `<sub>` and `<sup>` sit on the baseline at their smaller size;
- quirks mode: `<center>` centres text but not a table, and a table inside it keeps the centred text;
- SVG: an SVG image is a plain frame of its size, and as a CSS background not drawn at all;
- masks: an element painted through `mask-image` shows no background at all;
- video and audio: a `<video>` shows its poster frame.

A page is drawn before its external stylesheets arrive and again after, so it flashes unstyled while they load.

The browser:

- displays only HTML and plain text; any other content type, an image or a PDF, is parsed as HTML;
- draws no form controls, though they take up space, and submits no form;
- sends no cookie a page sets with its stylesheets and images;
- has no progress indicator and no Stop button (the keyboard's Browser Stop key cancels a load), and keeps the
  old page on screen until the new one arrives;
- has no right-click menu on the page;
- suggests, in the address bar, the pages visited and then the bookmarks holding what was typed, as it is typed
  or on `Down`; with the page's own address in the bar they usually list only that address.

On Linux and macOS, libdesktop's backend resolves no relative address against a page on disk, so such a page shows
without its stylesheets and pictures unless it names them by full path, and its relative links lead nowhere; web
pages load in full.

## Building

On Windows, Visual Studio with the Desktop C++ workload; `dd.ps1` finds
it and uses its CMake and Ninja:

```powershell
.\dd.ps1 build             # both configurations
.\dd.ps1 test -L headless  # the offline suite and an agent's session, both configurations, no window
.\dd.ps1 run               # build Release, then wait for the browser to exit
```

`-L potato` runs the same; neither runs the `network` tests. The self-test
prints every case and its totals. `ctest --preset debug -L headless -V --no-tests=error` (or `release`) reruns
the tests without building. The executables, `Exe\potato-64.exe` and `potato-64d.exe` (Debug), are GUI programs,
so pipe one for PowerShell to wait: `& .\Exe\potato-64.exe --test-offline 2>&1 | Out-Host`.

On Linux (GCC 13+, CMake 3.21+, Ninja and the packages
[libdesktop's README](https://github.com/ZacWalk/libdesktop#building-and-testing) lists) and macOS (Xcode
Command Line Tools, CMake and Ninja), build with `./dd` or directly with the presets:

```bash
cmake --preset linux-release && cmake --build --preset linux-release   # or linux-debug / macos-release / macos-debug
ctest --preset linux-release -L headless
./Exe/potato-64                                                        # potato-64d for Debug
```

Its test modes need no display; `--eval:` runs on SDL's offscreen driver, `SDL_VIDEODRIVER=offscreen`. The engine
alone builds anywhere with a C++23 compiler:

```powershell
cmake -S . -B build\engine -DPOTATO_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build\engine
ctest --test-dir build\engine -L webvis --output-on-failure
```

The diagnostic modes write to the console: `.\dd.ps1 layout test-files/bbc-news.html --width:1902 --dump:4`
lays out a local page with no window, `Exe\potato-64.exe --render:<file-or-url> --png:page.png --width:1280`
draws one into a PNG, `.\dd.ps1 analyze-wiki-css` extracts Wikipedia's stylesheet variables, and
`Exe\potato-64.exe -mcp` serves libdesktop's agent mode, the browser out of sight. [AGENTS.md](AGENTS.md#testing)
describes every mode.

### Icon

`python tools\generate_icon.py` regenerates `src\potato\res\potato.ico`, the coral HTML brackets in nine sizes,
`src\potato\res\app-icon.icns` (macOS), and `src\potato\res\app-icon.bmp`, the title bar's logo and the window's
icon on Linux under X11 (Wayland takes it from a desktop launcher, which Potato does not install). `--check`
verifies without writing; `--output tmp\icon-128.png --size 128` exports a size. It needs only Python 3.9 and
the vendored `tools\iconlib.py`.

### Screenshot

`potato.png` is taken through the agent mode Potato serves with `-mcp`
([AGENTS.md](AGENTS.md#-mcp--an-agents-session)), out of sight, with libdesktop beside Potato and the network
allowed; the client compresses the PNG:

```powershell
python ..\libdesktop\tools\mcp_client.py --exe Exe\potato-64.exe `
  --args https://en.wikipedia.org/wiki/Potato --allow network,capture `
  --size 1280x860 --call wait_until_idle --call screenshot path=potato.png
```

## Documentation

- [docs/mcp.md](docs/mcp.md) — registering and driving Potato as an MCP server
- [docs/architecture.md](docs/architecture.md) — how libwebvis turns a page into pixels, step by step
- [AGENTS.md](AGENTS.md) — architecture, testing and conventions, for contributors and coding agents

## License

[MIT](LICENSE). The browser includes [libdesktop](https://github.com/ZacWalk/libdesktop), licensed under the
Mozilla Public License 2.0: anyone distributing the browser must tell its recipients where to get libdesktop's
source, with any changes made to it. libwebvis does not link it. `tools/iconlib.py` is vendored from libdesktop
under the same licence.

The licence does not cover the saved pages in `test-files/`: the Wikipedia pages are by Wikipedia's contributors
under CC BY-SA 4.0, with, in the two saved by `tools/save_page.py`, the skin's stylesheets inlined, which are
MediaWiki's under the GPL 2.0 or later; and the BBC News page belongs to the BBC.