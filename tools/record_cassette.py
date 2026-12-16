#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
Record a FakeTransport cassette from the live APIs.

    tools/record_cassette.py <name> <url> [<url> ...]

Fetches each URL in order, keyless, with the User-Agent the providers send,
and writes tests/fixtures/providers/cassettes/<name>/: body1, body2, ...
(byte for byte; gzip is decompressed, as QnamTransport hands bodies to the
parse) and exchanges.json in the format
tests/support/providers/cassette.cpp reads.
Give the URLs exactly as the provider composes them (fully encoded): run
the test first, and it prints every request the cassette does not hold.

The script never sends an API key and refuses a URL that names one, so a
cassette cannot carry one (the cassette test checks that too, any case).
After recording, cut large bodies by hand if a test needs only some rows,
and describe the recording in the cassettes' provenance.txt: the date and
time (UTC), the URLs' requests, and every edit to a body. The cassettes of
P7 were recorded with this procedure on 2026-10-16 (provenance.txt).
"""

from __future__ import annotations

import argparse
import gzip
import json
import pathlib
import re
import sys
import urllib.error
import urllib.request

REPO = pathlib.Path(__file__).resolve().parent.parent
CASSETTES = REPO / "tests" / "fixtures" / "providers" / "cassettes"
USER_AGENT = "MetOceanViewer/5.0.0 (+https://github.com/zcobell/MetOceanViewer)"
KEY_PATTERN = re.compile(r"api[-_]?key", re.IGNORECASE)
NAME_PATTERN = re.compile(r"^[a-z0-9_]+$")
TIMEOUT_SECONDS = 60


def fetch(url: str) -> tuple[int, dict[str, str], bytes]:
    """One GET; an HTTP error status is a response, not an exception."""
    request = urllib.request.Request(
        url, headers={"User-Agent": USER_AGENT, "Accept-Encoding": "gzip"}
    )
    try:
        with urllib.request.urlopen(request, timeout=TIMEOUT_SECONDS) as r:
            status, headers, body = r.status, dict(r.headers.items()), r.read()
    except urllib.error.HTTPError as e:
        status, headers, body = e.code, dict(e.headers.items()), e.read()
    lowered = {k.lower(): v for k, v in headers.items()}
    if lowered.get("content-encoding", "").lower() == "gzip":
        body = gzip.decompress(body)
    return status, lowered, body


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("name", help="the cassette's directory name")
    parser.add_argument("urls", nargs="+", help="the requests, in order")
    args = parser.parse_args()

    if not NAME_PATTERN.match(args.name):
        print(f"bad cassette name: {args.name!r}", file=sys.stderr)
        return 2
    for url in args.urls:
        if KEY_PATTERN.search(url) or not url.startswith("https://"):
            print(f"refused (a key, or not https): {url}", file=sys.stderr)
            return 2

    out = CASSETTES / args.name
    out.mkdir(parents=True, exist_ok=True)
    exchanges = []
    for index, url in enumerate(args.urls, start=1):
        status, headers, body = fetch(url)
        entry: dict[str, object] = {"url": url, "status": status}
        if "content-type" in headers:
            entry["content_type"] = headers["content-type"]
        if "etag" in headers:
            entry["etag"] = headers["etag"]
        if "retry-after" in headers:
            entry["retry_after"] = headers["retry-after"]
            if "date" in headers:
                entry["date"] = headers["date"]
        suffix = ".json" if "json" in headers.get("content-type", "") else ".txt"
        body_name = f"body{index}{suffix}"
        (out / body_name).write_bytes(body)
        entry["body"] = f"providers/cassettes/{args.name}/{body_name}"
        exchanges.append(entry)
        print(f"{status} {len(body):>9} bytes  {url}")

    text = json.dumps({"exchanges": exchanges}, indent=1) + "\n"
    if KEY_PATTERN.search(text):
        print("refused: the recording names an API key", file=sys.stderr)
        return 1
    (out / "exchanges.json").write_text(text, encoding="utf-8")
    print(f"wrote {out.relative_to(REPO)}; now describe it in provenance.txt")
    return 0


if __name__ == "__main__":
    sys.exit(main())
