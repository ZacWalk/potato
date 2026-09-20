# Potato's agent session

`potato-64 -mcp [<url-or-file>]` serves Potato over the Model Context Protocol on standard input and output. An agent
opens local HTML and text files, and web pages where the session may reach the network; reads a page's visible text,
headings and links; follows links, scrolls and finds text; and inspects the boxes Potato's own engine lays out.
[libdesktop's mcp.md](../../libdesktop/docs/mcp.md) describes the session: its switches, tiers and generic tools, the
single call `-tool:` makes, and the Python client. This page holds what Potato adds, from `src/pt_agent.c`.

- **The first page** is the first argument that is not a switch, read as the address bar reads typed text: a URL, a
  bare host name or a file path. Without one the session opens `res://test.htm`, Potato's start page.
- **Out of sight**, the default, Potato opens its window off the desktop at start, and its log and settings stay in
  memory for the run. `-mcp-ui:visible` shows the window on the desktop and reads and saves the user's settings,
  which hold the appearance.
- **The server** names itself Potato and reports the application version; its instructions and `help`'s overview name its tools.

## Registering it

A client starts `Exe\potato-64.exe` - `./Exe/potato-64` on Linux, `Exe/potato-64.app/Contents/MacOS/potato-64` on
macOS - and the user's configuration grants the tiers. VS Code reads `.vscode/mcp.json`:

```json
{
  "servers": {
    "potato": {
      "type": "stdio",
      "command": "C:\\path\\to\\potato-64.exe",
      "args": ["-mcp", "-mcp-allow:network,capture"]
    }
  }
}
```

GitHub Copilot, Claude Desktop and Cursor take the same `command` and `args` under `mcpServers`
([starting a session](../../libdesktop/docs/mcp.md#starting-a-session)). libdesktop's client prints the entry for
`copilot`, `vscode` or `claude`:

```powershell
python ..\libdesktop\tools\mcp_client.py --exe Exe\potato-64.exe --allow network,capture --config vscode --name potato
```

Leave `network` out to keep a session to local files, and add `write` to let it work the window and run commands.

## What a session may do

Potato's seven tools need no tier. The rest is granted by
[libdesktop's tiers](../../libdesktop/docs/mcp.md#what-a-session-may-do):

- **network** opens web pages. Without it `navigate` refuses a web address and `click_link` an `href` that resolves
  to one; every other way to a web page, such as a link clicked by its text or a first page on the web, shows the
  error page *The network is not allowed*; and a local page's stylesheets and pictures on the web fail at once.
- **write** works the window and runs commands.
- **capture** takes a `screenshot`; saving one to a file needs `write` too.

**Commands** need `write`, as `run_command` and `press` do, and the bookmarks need `network` as well. Each command's
tier is set in `pt_commands` in `src/pt_views.c`:

- **Browsing**: `open_file`, which opens a file chooser; `history_back`, `history_forward` and `refresh`; `home` and
  `about_potato`, which open the start page; and `history_open`, whose `item` names a history entry, 0 the oldest.
- **Viewing**: `zoom_out`, `reset_zoom`, `zoom_in` and `full_screen`; `find`, `find_next`, `find_prev` and
  `find_close`.
- **The clipboard and the appearance**, marked `write`: `cut`, `copy`, `paste`, `theme_system`, `theme_light` and
  `theme_dark`.
- **The bookmarks**, marked `network`: `bookmarks_google`, `bookmarks_wikipedia`, `bookmarks_bbc_news`,
  `bookmarks_hacker_news`, `bookmarks_github`, `bookmarks_stack_overflow`, `bookmarks_reddit` and
  `bookmarks_diffractor`.
- **`exit`** is refused. The end of the session's input ends the session and the run.

## Potato's tools

Each needs the window, and its input schema, from `tools/list`, is its reference. Each but `navigate` fails with
"No page is loaded." where there is no document.

- **`navigate`** opens `url` as the address bar would: a URL, a bare host name, `res://test.htm` or a local file, with
  or without a fragment. A folder, a missing file, or an address of 4096 bytes or more fails before anything opens, and
  the history stays as it was. It waits up to `wait_s` seconds (20;
  at most 60) until the page and the stylesheets and pictures it asks for have loaded, and answers with
  [the view](#the-view) and `settled`, false where the time ran out.
- **`click_link`** follows a link by `text` - the first visible link whose text holds it, scrolled a third of the way
  down and clicked on its first word through the pointer - or by `href`, which wins where both are given, resolved
  against the page's address. It fails where no visible link holds `text`, where a web page's `href` is not a web
  address, or where the address is 4096 bytes or more; otherwise it waits and answers as `navigate` does.
- **`page_text`** answers with the page's visible text, leaving out scripts, styles, comments, the title and what
  `display: none` hides. It counts characters, code points, so a slice never splits one: from `offset` (0), at most
  `max_chars` (12000; from 100 to 100000). An offset at or beyond the end returns empty `text` and `more: false`.
  Its members are `url`, `title`, `total_chars`, `offset`, `more`, `headings` - each with `level`, `text` and an `id`
  where it has one - and `text`.
- **`page_links`** lists each visible link with an `href`: its `text`, its `href` resolved against the page, and
  `raw_href` as written. `contains` keeps those whose text or resolved address holds it, ignoring case; `limit` (100;
  from 1 to 1000) caps the list, and `total` counts every match.
- **`page_scroll`** scrolls by the first it is given of `anchor` - an element's `id` or an `<a name>`, with or without
  `#` - `to` (`top` or `bottom`), `fraction` of the scrollable height (0 to 1), `y`, and `delta`, down where positive,
  in CSS pixels. It answers with `scroll_y`, `viewport_height`, `content_height` and `fraction`.
- **`page_find`** works the find bar, ignoring ASCII case: `query` opens it and finds, `step` moves to the `next` or
  `previous` match, and `clear` closes it. It answers with `finding`, `query`, `matches` and `current`, counted from 1,
  or 0 where nothing matches.
- **`page_inspect`** reports the page's layout (`wv_document_analyse` in `src/wv_document.c`): `url`, the document's
  `width` and `height`, `stats`, `anomalies`, and `boxes`, the box tree as indented lines down to `max_depth` (4; at
  most 16; 0 gives none), whitespace left out, at most `max_boxes` of them (200; at most 2000). `anomalies` holds up
  to 12 lines, each naming what is wrong with a visible box, its tag, `id`, `class`, position, size and `display`.
  `stats` counts:
  - `elements`, `text_nodes` and `images` among the boxes, and `max_depth`, the box tree's depth;
  - `right_edge`, the furthest right a visible box below the root reaches;
  - `overflow_x`, visible boxes past the viewport's right edge whose parent fits, so only the outermost;
  - `negative_x`, visible boxes that start left of the origin where their parent does not;
  - `zero_area_text`, visible text laid out with a width and no height;
  - `unsized_image`, visible `<img>` elements with no width;
  - `negative_size`, visible elements with a negative width or height;
  - `hidden_subtrees`, the roots of what is hidden: boxes that are not visible inside ones that are, and elements
    with `display: none`, which have no box.

## The view

`act`, `press` and `set_text` answer with Potato's view under `view`; `navigate` and `click_link` answer with its
members at the top, beside `settled` (`pt_agent_write_view`):

| Member | What it holds |
| --- | --- |
| `url`, `title` | The page's address and title |
| `address` | The address bar's text, only where it differs from `url` |
| `back`, `forward` | Whether the history has an entry behind or ahead |
| `zoom` | The zoom, as a percentage |
| `full_screen`, `finding` | Whether the window is full screen, and whether the find bar is open |
| `find`, `matches` | While finding: the query, and the find bar's count, such as `3/17` for the third of 17 |
| `scroll_y`, `content_height` | The scroll position and the page's height, in CSS pixels |

Its text reads *title* at *url* - *A page with no title* where it has none - with the zoom where it is not 100%,
*full screen*, and the query and count while finding. `status` and `wait_until_idle` take what keeps Potato busy:
loading the page, and the stylesheets and pictures it has yet to receive.

## Examples

- **Reading local documentation** needs no tier: `navigate` with `url` set to `C:\docs\index.html`; `page_text` for
  the text and headings; `page_links` for the links; and `click_link` with `text` set to `Getting Started`.
- **A layout bug**, with `-mcp-allow:write,capture`: `resize_window` to 1280 by 800; `navigate` to a page saved with
  [tools/save_page.py](../tools/save_page.py), which inlines its stylesheets; `page_inspect` with `max_depth` 6 for
  `overflow_x`, `negative_x`, `unsized_image` and the anomalies; and `screenshot` to see it.

## Tests

```powershell
.\dd.ps1 test -L headless   # the headless tests, in Debug and Release
```

- **`potato-agent`** runs libdesktop's smoke test of a session ([tests](../../libdesktop/docs/mcp.md#tests)).
- **`potato-mcp`** ([tools/test_mcp_session.py](../tools/test_mcp_session.py)) runs a session that may write and
  capture but not reach the network, over two pages it writes in a folder of its own. It checks the server's name and
  instructions and the seven tools; that `navigate` refuses a web address, opens a local page and fails for a missing
  file; `page_text`'s text and headings, its count of characters and a slice by them, and `page_links`;
  `page_find`'s 40 matches, a step and clearing; `page_scroll` to an anchor, to the top, and by a `y` or `delta` too
  large for a pixel count, to the bottom; `page_inspect`'s stats and boxes; `click_link` by `href`; on Windows, the
  caption's button after `window_command` restores and maximises; and exit code 0 when its input ends.
