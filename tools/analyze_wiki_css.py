#!/usr/bin/env python3
"""Fetch Wikipedia's Vector 2022 stylesheet and extract :root custom properties."""

import json
import sys
import urllib.request

URL = (
    "https://en.wikipedia.org/w/load.php?lang=en&modules="
    "ext.uls.interlanguage%7Cext.visualEditor.desktopArticleTarget.noscript%7C"
    "ext.wikimediamessages.styles%7Cskins.vector.icons,styles%7C"
    "skins.vector.search.codex.styles%7Cwikibase.client.init&only=styles&skin=vector-2022"
)


def main() -> int:
    req = urllib.request.Request(URL, headers={"User-Agent": "potato-analyze-wiki-css/1.0"})
    with urllib.request.urlopen(req, timeout=30) as resp:
        css = resp.read().decode("utf-8", errors="replace")

    variables: dict[str, str] = {}
    root_idx = css.find(":root")
    if root_idx >= 0:
        brace_start = css.find("{", root_idx)
        depth = 0
        brace_end = -1
        for i in range(brace_start, len(css)):
            if css[i] == "{":
                depth += 1
            elif css[i] == "}":
                depth -= 1
                if depth == 0:
                    brace_end = i
                    break
        if brace_end > brace_start:
            body = css[brace_start + 1 : brace_end]
            for decl in body.split(";"):
                if ":" in decl:
                    k, v = decl.split(":", 1)
                    k = k.strip()
                    if k.startswith("--"):
                        variables[k] = v.strip()

    if "--json" in sys.argv[1:]:
        print(json.dumps({"url": URL, "bytes": len(css), "variableCount": len(variables), "variables": variables}, indent=2))
    else:
        print(f"Fetched {len(css)} bytes, {len(variables)} :root custom properties:")
        for k, v in sorted(variables.items()):
            print(f"  {k}: {v}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
