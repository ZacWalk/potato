"""Saves a web page into test-files with its stylesheets inlined.

--layout: is offline: every stylesheet a page links to fails at once, so a page
saved as it was served lays out without its site's CSS. This copy replaces each
<link rel=stylesheet> with a <style> holding what that link served, so the
layout modes apply the CSS a browser would, reproducibly. Images still come
from the network and are not saved.

    python tools/save_page.py https://en.wikipedia.org/wiki/Potato test-files/wikipedia-potato.html
"""

import gzip
import html
import re
import sys
import urllib.request
from datetime import date
from pathlib import Path
from urllib.parse import urljoin

sys.dont_write_bytecode = True

USER_AGENT = "potato-fixture-saver/1.0 (https://github.com/ZacWalk/potato)"
LINK = re.compile(r"<link\b[^>]*>", re.IGNORECASE)


def fetch(url: str) -> str:
    request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(request, timeout=60) as response:
        charset = response.headers.get_content_charset() or "utf-8"
        body = response.read()
    # Some servers compress what was not asked for compressed.
    if body[:2] == b"\x1f\x8b":
        body = gzip.decompress(body)
    return body.decode(charset, errors="replace")


def attribute(tag: str, name: str) -> str | None:
    match = re.search(r"\b" + name + r"""\s*=\s*("([^"]*)"|'([^']*)'|([^\s>]+))""", tag, re.IGNORECASE)
    if not match:
        return None
    return html.unescape(next(group for group in match.groups()[1:] if group is not None))


def inline_stylesheets(page: str, url: str) -> tuple[str, int]:
    count = 0

    def replace(match: re.Match) -> str:
        nonlocal count
        tag = match.group(0)
        rel = (attribute(tag, "rel") or "").lower().split()
        href = attribute(tag, "href")
        if "stylesheet" not in rel or not href:
            return tag
        css = fetch(urljoin(url, href)).replace("</style", "<\\/style")
        media = attribute(tag, "media")
        count += 1
        media_attribute = f' media="{html.escape(media)}"' if media else ""
        return f"<style{media_attribute}>/* {html.escape(href)} */\n{css}\n</style>"

    return LINK.sub(replace, page), count


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    url, output = sys.argv[1], Path(sys.argv[2])
    page, count = inline_stylesheets(fetch(url), url)
    note = f"<!-- Saved from {url} on {date.today().isoformat()}, its {count} stylesheets inlined -->\n"
    head = re.search(r"<head\b[^>]*>", page, re.IGNORECASE)
    page = page[: head.end()] + "\n" + note + page[head.end():] if head else note + page
    output.write_text(page, encoding="utf-8", newline="\n")
    print(f"{output}: {len(page.encode('utf-8'))} bytes, {count} stylesheets inlined")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
