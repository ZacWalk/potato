# Potato MCP server

`potato-64 -mcp [<url-or-file>]` serves Potato over the Model Context Protocol
(MCP) on stdin and stdout so an agent can open local HTML/text files or web
pages, extract visible text and headings, list and follow links, scroll, search
in the page, inspect CSS layout boxes and anomalies, and take screenshots — all
without Chromium or a visible window. The shared protocol, switches, generic
tools, `-tool:` mode and Python client belong to
[libdesktop's docs/mcp.md](https://github.com/ZacWalk/libdesktop/blob/main/docs/mcp.md).

## Configuration

Register `potato-64.exe` (or `./Exe/potato-64` on Linux/macOS) as a stdio MCP
server. Add `network` to allow fetching `http://` and `https://` URLs (without
it, Potato opens only local files and `res://test.htm`), and `capture` for
screenshots.

**VS Code (`.vscode/mcp.json`):**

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

**GitHub Copilot CLI (`%USERPROFILE%\.copilot\mcp-config.json`), Claude Desktop or Cursor:**

```json
{
  "mcpServers": {
    "potato": {
      "type": "stdio",
      "command": "C:\\path\\to\\potato-64.exe",
      "args": ["-mcp", "-mcp-allow:network,capture"]
    }
  }
}
```

For offline local-HTML inspection or CSS testing, omit `network` from
`-mcp-allow`. Add `-mcp-ui:visible` to watch the browser on the desktop.

## Permission tiers

| Tier | Allows in Potato |
|------|------------------|
| (none) | `status`, `help`, `ui_state`, `ui_controls`, `command_list`, `command_run` (History Back/Forward, Zoom, Full screen, Find, About Potato), `navigate` (local files and `res://test.htm`), `page_text`, `page_links`, `click_link` (local/in-page links), `page_scroll`, `page_find`, `page_inspect`, `diagnostics`, `log_read` |
| `network` | Fetching `http://` and `https://` pages, stylesheets, images and bookmarks (`navigate`, `click_link`, `bookmarks_*`) |
| `write` | `ui_act`, `ui_input`, and clipboard commands (`cut`, `copy`, `paste`) |
| `capture` | `screenshot` |
| Refused | `exit` (left to a user watching `-mcp-ui:visible`; close stdin to end the session) |

## Application tools

| Tool | Tier | Purpose |
|------|------|---------|
| `navigate` | `read` (`network` for web) | Opens a local file, `res://test.htm` or web URL and waits for stylesheets and images to finish loading |
| `page_text` | `read` | Extracts visible rendered text (paginated by `offset`/`max_chars`) and document `headings` (`h1`–`h6`) |
| `page_links` | `read` | Lists visible `<a>` links with text, resolved `href` and `raw_href`, optionally filtered by `contains` |
| `click_link` | `read` (`network` for web) | Follows a link by visible `text` (pointer click) or `href` and waits for navigation to settle |
| `page_scroll` | `read` | Scrolls by `y` (CSS pixels), `delta`, `fraction` (`0..1`), `anchor` (`#id`), or `to` (`top`/`bottom`) |
| `page_find` | `read` | Searches in the page (`query`), steps `next`/`previous`, or clears (`clear=true`), returning match counts |
| `page_inspect` | `read` | Runs `libwebvis` layout analysis: dimensions, element/text/image counts, layout `anomalies` and box tree (`max_depth`) |

`ui_state` reports `url`, `title`, `back`, `forward`, `zoom`, `full_screen`,
`finding`, `find`, `matches`, `scroll_y` and `content_height`.

## Example workflows

**Read and navigate local HTML documentation or a web page:**

1. Call `navigate` with `url="C:\\docs\\index.html"` (or an `https://` URL with `-mcp-allow:network`).
2. Call `page_text` to read the headings and body, `page_links` to list links, and `click_link` (`text="Getting Started"`) to follow one.

**Debug a CSS layout bug headlessly:**

1. Call `window` (`width=1280, height=800`) and `navigate` to a saved HTML file.
2. Call `page_inspect` (`max_depth=6`) to check `overflow_x`, `negative_x`, `unsized_image`, anomalies and box geometry, plus `screenshot` to inspect visually.

## Testing

```powershell
.\dd.ps1 test -L headless               # runs webvis_portable, potato_unit, potato_selftest, potato-agent and potato-mcp
```

`potato-agent` runs libdesktop's smoke test and `potato-mcp`
([tools/test_mcp_session.py](../tools/test_mcp_session.py)) exercises `navigate`,
`page_text`, `page_links`, `click_link`, `page_scroll`, `page_find`,
`page_inspect` and offline network-tier enforcement.
