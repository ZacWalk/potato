# Potato

[![Build](https://github.com/ZacWalk/potato/actions/workflows/build.yml/badge.svg)](https://github.com/ZacWalk/potato/actions/workflows/build.yml)

A C17 sample browser for Windows, Linux and macOS. Potato demonstrates libdesktop's views and agent mode with an
HTML and CSS engine written from scratch. Wikipedia, BBC News, Google's search page and diffractor.com are readable
and recognisable in it, as are local HTML files. It does not run JavaScript and is not a replacement for a
general-purpose browser: see its [limitations](#limitations).

![Potato's start page in Light appearance](potato.png)

![Wikipedia's article on the potato, drawn by Potato](potato-wikipedia.png)

*[Potato](https://en.wikipedia.org/wiki/Potato) on Wikipedia, text under
[CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/); photo by Scott Bauer, USDA ARS, public domain.*

## What is in the box

A reusable engine and the browser that drives it, with no third-party HTML or CSS library:

- **`webvis` (`src/wv.h`)** — a standalone static library on `dd.h` that parses HTML and CSS, lays out pages (blocks,
  floats, tables, flex and grid) and records what to paint, with linear gradients, masks, rounded corners and form
  controls. The host supplies fonts, drawing and resources; layout needs no window ([design](docs/design.md)).
- **`potato` (`src/pt_*.c`, `src/pt.h`)** — the browser: the window, views, history, painting through libdesktop's draw
  lists, loading through its asynchronous HTTP services and its own SVG pictures, with the symbols of the Fluent UI
  System Icons it embeds (MIT, from [Microsoft](https://github.com/microsoft/fluentui-system-icons)).
- **MCP** — `-mcp` opens a headless browser session that can navigate, read page text and headings, and follow
  links. Opening web URLs requires the network permission ([MCP setup and tools](docs/mcp.md)).

## Menu and keys

The centred toolbar has navigation buttons to the left of the address field and the `...` menu directly to its
right. As the field shrinks, Home, Forward and Refresh move into the menu in that order. Back stays beside the
address. The find field shrinks before its match count switches to the total alone. Page titles appear in history
and in the system window title, not in the toolbar.

Open the main menu with `...` or `Alt+F` on Windows and Linux. On macOS the system menu bar also offers these commands:

- **Open file...** (`Ctrl+O`) — a page on disk
- **History** — Back and Forward, then the pages visited, latest first, by their titles
- **Bookmarks** — Google, Wikipedia, BBC News, Hacker News, GitHub, Stack Overflow, Reddit and Diffractor, which
  the address bar also suggests
- **Edit** — Cut, Copy and Paste working the address bar or the find bar, whichever has the keyboard
- **Zoom** — Zoom out, current zoom (`100%`, resetting to 100%), Zoom in (Chrome's levels from 25% to 500%), and
  Full screen
- **Appearance** — follow **System**, or save a **Light** or **Dark** override for Potato's interface. On macOS,
  it's also under **Edit**.
- **Find...** (`Ctrl+F`), **About Potato** (the start page) and **Exit**

Commands show their symbols and keys where available; a dimmed one says why when the pointer rests on it. Potato has
no Downloads, New window or More tools, and its bookmarks are fixed.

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

- JavaScript, so a page shows what it is without it: no menus that open, and no content a script would fetch;
- web fonts: text is in the system font nearest the one asked for;
- in CSS Grid, named lines, column-first and dense auto-placement, and subgrid;
- `transform`, `clip-path`, `aspect-ratio`, `color-mix()`, `@layer` and `@container`;
- radial and conic gradients, and every layer of a background but the first gradient or image;
- multi-column layout, so a long reference list is one column;
- `counter()` in generated content (ordered lists are numbered);
- the widths `fit-content`, `min-content` and `max-content`;
- `vertical-align: sub` and `super`: `<sub>` and `<sup>` sit on the baseline at their smaller size;
- quirks mode;
- in SVG, text, references to another file, and the page's CSS rules; a gradient is one colour, its stops' mean;
- video and audio: a `<video>` shows its poster frame;
- CSS numbers with an exponent (`1e3px`) or an unknown unit, and a `calc()` that uses one: the value falls back to the
  property's default;
- HTML's adoption agency algorithm: a misnested formatting tag such as `<b><p></b></p>` is not repaired, and a stray
  `</p>` makes no empty paragraph;
- named character references without a `;`: any name in the table decodes, where HTML decodes only the legacy names;
- a grid of more than 1000 rows or columns, a table whose spans cover more than a million cells, and at-rules nested
  more than 32 deep.

A page is drawn before its external stylesheets arrive and again after, so it flashes unstyled while they load.

The browser:

- displays only HTML and plain text; any other content type, an image or a PDF, is parsed as HTML;
- draws form controls but takes no typing or clicks in them, and submits no form;
- sends no cookie a page sets with its stylesheets and images;
- has no progress indicator and no Stop button (the keyboard's Browser Stop key cancels a load), and keeps the
  old page on screen until the new one arrives;
- has no right-click menu on the page;
- suggests, in the address bar, the pages visited and then the bookmarks whose addresses hold the text typed, as it
  is typed or on `Down`; with the page's own address in the bar they usually list only that address;
- resolves a relative link on a page opened from a plain path that has a `#` against the part before the `#`: open
  such a file by its `file:` address, with the `#` written `%23`.

## Building

The browser builds the [libdesktop](../libdesktop/README.md) checkout at `..\libdesktop` where there is one, and
otherwise downloads the commit pinned in `cmake/dd-dependencies.json`. `POTATO_BUILD_APP=OFF` builds the engine
alone, without libdesktop.

On Windows, Visual Studio with the desktop development workload (`Microsoft.VisualStudio.Workload.NativeDesktop`);
`dd.ps1` finds it with vswhere and uses its compiler, CMake and Ninja:

```powershell
.\dd.ps1 build             # both configurations
.\dd.ps1 test -L headless  # the offline tests and two agent sessions, both configurations, no window
.\dd.ps1 run               # build Release, then start the browser
```

`-L potato` runs the same; neither runs the `network` test. The self-test prints each check with PASS or FAIL.
`ctest --preset debug -L headless -V --no-tests=error` (or `release`) reruns the tests without building. The
executables, `Exe\potato-64.exe` and `potato-64d.exe` (Debug), are GUI programs, so pipe one for PowerShell to wait:
`& .\Exe\potato-64.exe --test-offline 2>&1 | Out-Host`.

For an isolated Debug sanitizer run, use `.\dd.ps1 asan -L headless` on Windows or `./dd asan -L headless` on Linux
and macOS. The `asan`, `linux-asan` and `macos-asan` presets instrument the browser, engine, tests and sibling
libdesktop with AddressSanitizer (also fatal UBSan with GCC). The sanitizer executable stays in `build/<preset>/exe`
instead of overwriting a normal Debug build. On Windows, `dd.ps1 asan` checks for the MSVC ASan runtime before
building; the wrapper and CTest put its compiler directory on the test process's `PATH`.

On Linux (GCC 13+, CMake 3.21+, Ninja and the packages
[libdesktop's README](../libdesktop/README.md#building-and-testing) lists) and macOS (Xcode Command Line Tools, CMake
and Ninja), build with `./dd` or directly with the presets:

```bash
cmake --preset linux-release && cmake --build --preset linux-release   # or linux-debug / macos-release / macos-debug
ctest --preset linux-release -L headless
./Exe/potato-64                                                        # potato-64d for Debug; on macOS, ./dd run
```

Off Windows, CTest runs the self-tests and the agent sessions on SDL's offscreen driver, `SDL_VIDEODRIVER=offscreen`
(`potato-agent` on macOS on `dummy`), which needs no display. Give `--eval:` the same variable where there is none;
an agent session (`-mcp`) turns to that driver by itself when no display opens. The engine alone builds anywhere with
a C17 compiler:

```powershell
cmake -S . -B build\engine -DPOTATO_BUILD_APP=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build\engine --config Release
ctest --test-dir build\engine -C Release -L webvis --output-on-failure
```

The diagnostic modes write to the console, so on Windows pipe them:
`.\Exe\potato-64.exe --layout:test-files\bbc-news.html --width:1902 --dump:4 | Out-Host` lays out a local page with
no window (`.\dd.ps1 layout test-files\bbc-news.html --width:1902 --dump:4`, or `./dd layout` on Linux and macOS,
builds Release and runs the same),
`.\Exe\potato-64.exe --render:<file-or-url> --png:page.png --width:1280 | Out-Host` draws one into a PNG,
`.\dd.ps1 analyze-wiki-css` fetches Wikipedia's stylesheet variables, and `Exe\potato-64.exe -mcp` serves
libdesktop's agent mode, the browser out of sight. [docs/design.md](docs/design.md#console-modes) describes the
console modes, and [docs/mcp.md](docs/mcp.md) the agent session.

### Icon

`python tools\generate_icon.py` regenerates `src\res\potato.ico`, the coral HTML brackets in nine sizes,
`src\res\app-icon.icns` (macOS), and `src\res\app-icon.bmp`, the title bar's logo and the window's icon on Linux
under X11 (Wayland takes it from a desktop launcher, which Potato does not install). `--check` verifies without
writing; `--output tmp\icon-128.png --size 128` exports a size. It needs only Python 3.9 and the vendored
`tools\iconlib.py`.

### Screenshots

From the repository root, capture `potato.png` offscreen using the built-in start page and Light appearance.
No network permission is needed:

```powershell
python ..\libdesktop\tools\mcp_client.py --exe Exe\potato-64.exe `
  --args res://test.htm --allow write,capture --size 1600x800 --call wait_until_idle `
  --call run_command command=theme_light --call screenshot path=potato.png
```

`potato-wikipedia.png` is the live article, so it needs the network permission:

```powershell
python ..\libdesktop\tools\mcp_client.py --exe Exe\potato-64.exe `
  --args https://en.wikipedia.org/wiki/Potato --allow write,capture,network --size 1600x1000 `
  --call wait_until_idle --call run_command command=theme_light --call wait_until_idle `
  --call screenshot path=potato-wikipedia.png
```

## Documentation

- [docs/mcp.md](docs/mcp.md) — registering and driving Potato as an MCP server
- [docs/design.md](docs/design.md) — how the engine and the browser fit together, and where the work runs
- [AGENTS.md](AGENTS.md) — commands, layout, rules and checks, for contributors and coding agents

## License

[MIT](LICENSE). The browser includes [libdesktop](../libdesktop/README.md), licensed under the
Mozilla Public License 2.0: anyone distributing the browser must tell its recipients where to get libdesktop's
source, with any changes made to it. `webvis` does not link it. `tools/iconlib.py` is vendored from libdesktop
under the same licence. The embedded Fluent UI System Icons font has its own
[MIT notice](docs/fluentui-icons-license.txt).

The licence does not cover the saved pages in `test-files/`: the Wikipedia pages are by Wikipedia's contributors
under CC BY-SA 4.0, with, in the two saved by `tools/save_page.py`, the skin's stylesheets inlined, which are
MediaWiki's under the GPL 2.0 or later; and the BBC News page belongs to the BBC.