# Potato

A C17 web browser (`pt_`) on libdesktop and its HTML/CSS engine, webvis (`wv_`), for Windows, Linux and macOS. No
JavaScript. Shared workspace rules are in [dd's docs](../dd/README.md).

## Commands

From the repository root, use `.\dd.ps1 <command>` on Windows or `./dd <command>` on Linux and macOS.
Extra arguments go to `cmake --build` for builds, `ctest` for tests, and Potato for `run` or `layout`.

| Task | Command |
| --- | --- |
| Build Debug and Release | `.\dd.ps1 build` (`debug` or `release` for one) |
| Test, offline | `.\dd.ps1 test-debug -L headless` (`test-release`, `test` for both) |
| One test, after a build | `ctest --preset debug -R webvis-layout` (`linux-debug`, `macos-debug` elsewhere) |
| One case | `build\debug\webvis_testsd.exe --data test-files "layout.bbc_news"`; `--list` names them |
| Sanitizers | `.\dd.ps1 asan -L headless` (AddressSanitizer, and UBSan on Linux) |
| Format | `.\dd.ps1 fmt` (`src` and `tests`) |
| Run the browser | `.\dd.ps1 run [<url-or-file>]` builds Release and starts it on the CPU; `-gpu` lets it choose |
| Lay out a page, no window | `.\dd.ps1 layout test-files\bbc-news.html --dump:4` builds Release and runs `--layout:` |
| Draw a page into a PNG | `.\Exe\potato-64.exe --render:<file-or-url> --png:page.png \| Out-Host` |
| Wikipedia's stylesheet variables | `.\dd.ps1 analyze-wiki-css` (`--json`), which reaches the web |
| The network test, when asked | `.\dd.ps1 test-release -L network` |
| Save a page as a fixture | `python tools\save_page.py <url> test-files\<name>.html` |
| Icons | `python tools\generate_icon.py` rewrites `src\res`'s icons; `--check` compares without writing |
| Remove the builds | `.\dd.ps1 clean` |
| MSVC's environment in this shell | `.\dd.ps1 env` (Windows only) |

An unfiltered test command also runs `potato_network`. Pipe a direct Windows console-mode invocation to `Out-Host`
so PowerShell waits; the wrappers do this for `layout` and console-mode `run`. On macOS the wrappers use
`Exe/potato-64.app/Contents/MacOS/potato-64`. See [console modes and exit codes](docs/design.md#console-modes).

## Layout

- `src/wv.h` defines the host, device and view boundary; only the engine and its tests use `src/wv_internal.h`.
- `src/res/test.htm` is `res://test.htm`; `src/res/master.css` is embedded by `cmake/embed_master_css.cmake`.
- `webvis_tests` runs `core`, `style`, `scanner` and `layout` with saved pages in `test-files/`; `potato_tests` runs
  `shell`. See [the source map](docs/design.md#the-parts) and [key symbols](docs/design.md#where-this-lives).

## Rules

- **Standalone engine:** `POTATO_BUILD_APP=OFF` builds webvis on dd.h and C alone; the browser reaches the system
  through libdesktop, not system headers ([C rules](../dd/docs/c.md#the-operating-system-and-fenced-files)).
- **Document ownership:** the UI thread owns each document; answer admitted resources later on that thread, never
  inside `load_resource` or after `cancel_resources` ([handoffs](docs/design.md#threads)).
- **Currency:** check the page's `load_token` and resource slot/generation ticket; the view sweeps refused posts,
  and a download callback never stops its own session ([handoffs](docs/design.md#threads)).
- **One allocator:** `pt_app_init` receives `sys_heap_allocator()` for the app and engine; only `tests/dd_test.h`
  calls the C allocator ([ownership](docs/design.md#data)).
- **Lazy layout:** `pt_page_paint` lays out at the current size and zoom; resource arrivals invalidate it through
  `page_wv_layout` ([layout and paint](docs/design.md#laying-out-and-painting)).
- **Recorded sizes:** `tests/wv_layout_tests.c` compares saved layouts at 1902 pixels, skips different font metrics
  (`measures_as_recorded`), and records a reason when a size changes.
- **Views and commands:** `pt_views.c` owns control geometry, one callback per view, menus, and command tiers;
  `shell.agent_commands_match_menu` keeps tiers aligned with [MCP](docs/mcp.md).
- **Settings:** only `appearance/theme` persists; `--eval:` and non-`visible` MCP runs keep logs and settings in
  memory ([the run](../dd/docs/apps.md#the-run)).

## Boundaries

- **Always:** keep webvis free of libdesktop and the system; test an engine change in `tests/wv_*_tests.c` and
  against `test-files/` with `--layout:`; tests use [their own scratch, not user state](../dd/docs/testing.md#what-a-test-may-touch).
- **Ask first:** changing `wv.h`, `master.css`, a recorded size or a page in `test-files/`, an MCP tool's name, tier
  or arguments, a command's name or tier, the libdesktop pin in `cmake/dd-dependencies.json`, or `include/dd.h`.
- **Never:** edit vendored dd files; [change dd's master, then sync](../dd/docs/dd-h.md#changing-it).
- **Never:** launch the browser on the desktop unattended (`.\dd.ps1 run` or the executable without a console
  mode). Use headless tests, local `--layout:`/`--render:`, or an out-of-sight `-mcp` session.
- **Never:** run network tests or `analyze-wiki-css` unasked. Use `-L headless` and local saved pages.

## Before finishing

1. Build: `.\dd.ps1 build` ([warnings are errors](../dd/docs/c.md#warnings)).
2. Test what the change touches: `.\dd.ps1 test-debug -R webvis-layout` (`webvis-core`, `webvis-style`,
   `webvis-scanner`, `potato-shell`, `potato_selftest`, `potato-agent`, `potato-mcp`); then
   `.\dd.ps1 test -L headless`.
3. Sanitizers, which CI does not run: `.\dd.ps1 asan -L headless`.
4. Format: `.\dd.ps1 fmt`.
5. A change to an MCP tool, the view's fields or a command updates [docs/mcp.md](docs/mcp.md),
   `test_agent_commands_match_menu` in `tests/pt_shell_tests.c` and `tools/test_mcp_session.py`.
6. Report the commands you ran, what failed, and the platforms you did not check: CI builds Windows Release alone.

## Documents

| Read | When |
| --- | --- |
| [README](README.md), [design](docs/design.md) | Features, platform notes, architecture and console modes |
| [Potato MCP](docs/mcp.md), [libdesktop MCP](../libdesktop/docs/mcp.md) | Tools, view fields, switches and tiers |
| [App conventions](../dd/docs/apps.md), [UI](../libdesktop/docs/ui.md), [platform](../libdesktop/docs/platform.md) | Views, commands, menus, posts and runs |
| [Web](../libdesktop/docs/web.md#asynchronous-requests), [draw](../libdesktop/docs/draw.md) | Downloads, device, fonts and images |
| [C](../dd/docs/c.md), [memory](../dd/docs/memory.md), [threads](../dd/docs/threads.md) | C, allocation, ownership and background work |
| [Testing](../dd/docs/testing.md), [build](../dd/docs/build.md) | Fixtures, wrappers and checks |
