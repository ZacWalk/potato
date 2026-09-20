#!/usr/bin/env python3
"""End-to-end headless MCP session test for Potato: exercises navigate (local files + network tier gate),
page_text, page_links, click_link, page_scroll, page_find and page_inspect."""

import os
import sys
import tempfile

sys.dont_write_bytecode = True


def main():
    if len(sys.argv) < 3:
        print("usage: test_mcp_session.py <libdesktop_tools_dir> <potato_exe>", file=sys.stderr)
        return 2

    tools_dir, exe = sys.argv[1], sys.argv[2]
    sys.path.insert(0, tools_dir)
    from mcp_client import McpError, Session, ToolError  # noqa: E402

    failures = []

    def check(ok, what):
        print(("PASS  " if ok else "FAIL  ") + what, flush=True)
        if not ok:
            failures.append(what)

    with tempfile.TemporaryDirectory() as root:
        page_a = os.path.join(root, "index.html")
        page_b = os.path.join(root, "second.html")
        blank_page = os.path.join(root, "blank.html")
        with open(blank_page, "w", encoding="utf-8") as f:
            f.write("<html><body></body></html>")
        with open(page_b, "w", encoding="utf-8") as f:
            f.write("<html><head><title>Second Page</title></head><body><h1>Arrival</h1><p>Reached page B.</p></body></html>")
        filler = "".join(f"<p>Paragraph {i}: searchable keyword POTATO_NEEDLE here.</p>" for i in range(40))
        with open(page_a, "w", encoding="utf-8") as f:
            f.write(
                f"<html><head><meta charset='utf-8'><title>Index Page</title></head><body>"
                f"<h1 id='top'>Welcome</h1><p>Crème brûlée — naïve café, served at 18°C.</p>"
                f"<p>Go to <a href='second.html'>Next Page</a> or jump to <a href='#bottom'>Bottom</a>.</p>"
                f"{filler}<h2 id='bottom'>Footer Section</h2><p>End of page A.</p></body></html>"
            )

        try:
            # Start WITHOUT network tier to verify web URLs are blocked while local files work cleanly.
            with Session(exe, allow="write,capture", timeout=60) as session:
                info = session.server.get("serverInfo", {})
                check(info.get("name") == "Potato", f"serverInfo names Potato ({info.get('name')})")
                check("page_text" in session.server.get("instructions", ""), "instructions describe Potato tools")

                tools = set(session.tools())
                expected = {"navigate", "page_text", "page_links", "click_link", "page_scroll", "page_find",
                            "page_inspect"}
                check(expected.issubset(tools), f"Potato tools offered ({sorted(expected & tools)})")

                # 1. Verify web URL refused without network tier.
                blocked = session.call("navigate", {"url": "https://example.com/"})
                check(blocked.get("isError") is True, "navigate refuses web URL without -mcp-allow:network")

                # 2. Navigate to local HTML file and inspect text + headings.
                nav = session.call("navigate", {"url": page_a}, check=True)["structuredContent"]
                check(nav.get("title") == "Index Page", f"navigate opens local HTML ({nav.get('title')})")

                pt = session.call("page_text", {}, check=True)["structuredContent"]
                headings = [h["text"] for h in pt.get("headings", [])]
                check("Welcome" in pt.get("text", "") and "Footer Section" in headings,
                      f"page_text returns text and headings ({headings})")

                # Offsets and counts are in characters, so a page of accented text pages without splitting one.
                text = pt.get("text", "")
                check(pt.get("total_chars") == len(text) and "café" in text,
                      f"page_text counts characters ({pt.get('total_chars')} for {len(text)})")
                part = session.call("page_text", {"offset": 20, "max_chars": 100}, check=True)["structuredContent"]
                check(part.get("offset") == 20 and part.get("text") == text[20:120] and part.get("more") is True,
                      f"page_text pages by characters ({part.get('text', '')[:24]!r})")
                tail = session.call("page_text", {"offset": len(text)}, check=True)["structuredContent"]
                check(tail.get("offset") == len(text) and tail.get("text") == "" and tail.get("more") is False,
                      "page_text returns an empty slice at the end")

                # 3. List links.
                pl = session.call("page_links", {}, check=True)["structuredContent"]
                link_texts = [l["text"] for l in pl.get("links", [])]
                check("Next Page" in link_texts and "Bottom" in link_texts, f"page_links lists links ({link_texts})")

                # 4. Find in page.
                pf = session.call("page_find", {"query": "POTATO_NEEDLE"}, check=True)["structuredContent"]
                check(pf.get("matches", 0) == 40 and pf.get("current", 0) == 1,
                      f"page_find finds all 40 matches ({pf})")
                pf2 = session.call("page_find", {"step": "next"}, check=True)["structuredContent"]
                check(pf2.get("current", 0) == 2, f"page_find steps to match 2 ({pf2.get('current')})")
                session.call("page_find", {"clear": True}, check=True)

                # 5. Scroll to anchor and bottom; a distance past what a pixel count holds stops at the bottom.
                sc = session.call("page_scroll", {"anchor": "bottom"}, check=True)["structuredContent"]
                check(sc.get("scroll_y", 0) > 0, f"page_scroll jumps to #bottom (y={sc.get('scroll_y')})")
                end = session.call("page_scroll", {"to": "bottom"}, check=True)["structuredContent"]
                for arg in ("y", "delta"):
                    session.call("page_scroll", {"to": "top"}, check=True)
                    far = session.call("page_scroll", {arg: 10**12}, check=True)["structuredContent"]
                    check(far.get("scroll_y") == end.get("scroll_y") and end.get("scroll_y", 0) > 0,
                          f"page_scroll {arg} 10**12 stops at the bottom (y={far.get('scroll_y')})")
                session.call("page_scroll", {"to": "top"}, check=True)

                # 6. Inspect CSS layout stats and box tree.
                insp = session.call("page_inspect", {"max_depth": 4}, check=True)["structuredContent"]
                check(insp.get("stats", {}).get("elements", 0) > 10 and len(insp.get("boxes", [])) > 0,
                      f"page_inspect returns layout stats and boxes ({insp.get('stats', {}).get('elements')} elements)")

                # 7. Follow link to second.html via click_link.
                clicked = session.call("click_link", {"href": page_b}, check=True)["structuredContent"]
                check(clicked.get("title") == "Second Page", f"click_link navigates to second page ({clicked.get('title')})")

                # 8. Missing local file returns a structured error cleanly.
                missing = session.call("navigate", {"url": os.path.join(os.path.dirname(page_b), "does-not-exist.html")})
                check(missing.get("isError") is True, "navigate returns error for nonexistent local file")

                session.call("navigate", {"url": blank_page}, check=True)
                blank = session.call("page_text", {}, check=True)["structuredContent"]
                check(blank.get("total_chars") == 0 and blank.get("text") == "" and blank.get("more") is False,
                      "page_text returns an empty result for a blank page")

                if sys.platform == "win32":
                    # Exercise native window state changes, not just a click on the caption button.
                    for command, expected in (("restore", "Maximise"), ("maximise", "Restore"),
                                              ("restore", "Maximise")):
                        session.call("window_command", {"command": command}, check=True)
                        snapshot = session.call("snapshot", {"view": "title_bar"}, check=True)["structuredContent"]
                        names = [node["name"] for node in snapshot["nodes"] if node["id"] == 11]
                        check(names == [expected], f"caption shows {expected} after {command}")

                code = session.close()
                check(code == 0, f"session closes cleanly (exit code {code})")
        except (McpError, ToolError, ValueError, OSError) as e:
            check(False, f"Potato MCP session ran: {e}")

    print(f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
