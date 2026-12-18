#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
"""
Serves a USGS catalog refresh's reply, for the frame-hitch benchmark.

The reply is one `combined-metadata` page (the catalog refresh's request;
one held all 29,017 rows on 2026-10-15) rebuilt from the compiled-in
snapshot, data/stations/usgs.json.gz: one feature per series, every site
and series of the snapshot, written as USGS writes it (indented by 2, with
the five links of a last page). Dates are the series' days at midnight UTC.

It answers every GET on 127.0.0.1:PORT with that page, in its own process so
that serving it costs the benchmark's GUI thread nothing. With --gzip it is
sent with Content-Encoding: gzip, as the API sends it to a client that
accepts gzip; --rate paces the body (bytes per second), as a network would.

    python3 serve_usgs_catalog.py --port 8765 [--gzip] [--rate 4000000]

It prints one line, "ready <port> <bytes>", once it listens.
"""

import argparse
import contextlib
import gzip
import http.server
import json
import pathlib
import sys
import time

UNITS = {"ft3 s-1": "ft^3/s", "ft": "ft"}
QUERY = (
    "parameter_code=00060,00065,62620,62619&statistic_id=00011&properties="
    "monitoring_location_id,monitoring_location_name,id,parameter_code,"
    "parameter_name,statistic_id,primary,unit_of_measure,begin,end,"
    "sublocation_identifier,web_description&limit=50000"
)
ITEMS = "https://api.waterdata.usgs.gov/ogcapi/v1/collections/combined-metadata/items"


def day(text: str | None) -> str | None:
    return None if text is None else f"{text}T00:00:00+00:00"


def page_of(snapshot: pathlib.Path) -> bytes:
    catalog = json.loads(gzip.decompress(snapshot.read_bytes()))
    features = []
    for station in catalog["stations"]:
        for series in station["usgs"]["series"]:
            features.append(
                {
                    "type": "Feature",
                    "properties": {
                        "monitoring_location_id": station["id"],
                        "monitoring_location_name": station["name"],
                        "id": series["id"],
                        "parameter_code": series["parameter"],
                        "parameter_name": series["parameter_name"],
                        "statistic_id": series["statistic"],
                        "primary": "Primary" if series.get("primary") else None,
                        "unit_of_measure": UNITS.get(
                            series.get("unit"), series.get("unit")
                        ),
                        "begin": day(series.get("first")),
                        "end": day(series.get("last")),
                        "sublocation_identifier": series.get("sublocation"),
                        "web_description": series.get("description"),
                    },
                    "id": series["id"],
                    "geometry": {
                        "type": "Point",
                        "coordinates": [station["lon"], station["lat"]],
                    },
                }
            )
    links = [
        {
            "type": "application/geo+json",
            "rel": "self",
            "title": "This document as GeoJSON",
            "href": f"{ITEMS}?f=json&{QUERY}",
        },
        {
            "rel": "alternate",
            "type": "application/ld+json",
            "title": "This document as RDF (JSON-LD)",
            "href": f"{ITEMS}?f=jsonld&{QUERY}",
        },
        {
            "type": "text/html",
            "rel": "alternate",
            "title": "This document as HTML",
            "href": f"{ITEMS}?f=html&{QUERY}",
        },
        {
            "type": "text/csv; charset=utf-8",
            "rel": "alternate",
            "title": "This document as CSV",
            "href": f"{ITEMS}?f=csv&{QUERY}",
        },
        {
            "type": "application/json",
            "title": "Combined metadata",
            "rel": "collection",
            "href": "https://api.waterdata.usgs.gov/ogcapi/v1/collections/combined-metadata",
        },
    ]
    page = {
        "type": "FeatureCollection",
        "features": features,
        "numberReturned": len(features),
        "links": links,
        "timeStamp": "2026-12-17T00:00:00.000000Z",
    }
    return json.dumps(page, indent=2).encode()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--gzip", action="store_true")
    parser.add_argument(
        "--rate", type=int, default=0, help="bytes per second; 0: at once"
    )
    parser.add_argument(
        "--snapshot",
        type=pathlib.Path,
        default=pathlib.Path(__file__).resolve().parents[3]
        / "data/stations/usgs.json.gz",
    )
    args = parser.parse_args()
    body = page_of(args.snapshot)
    if args.gzip:
        body = gzip.compress(body, compresslevel=6)

    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def do_GET(self) -> None:
            self.send_response(200)
            self.send_header("Content-Type", "application/geo+json")
            self.send_header("Content-Length", str(len(body)))
            if args.gzip:
                self.send_header("Content-Encoding", "gzip")
            self.end_headers()
            if args.rate <= 0:
                self.wfile.write(body)
                return
            chunk = max(1, args.rate // 50)  # 20 ms of the rate at a time
            for start in range(0, len(body), chunk):
                self.wfile.write(body[start : start + chunk])
                self.wfile.flush()
                time.sleep(0.02)

        def log_message(self, *_: object) -> None:
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print(f"ready {args.port} {len(body)}", flush=True)
    with contextlib.suppress(KeyboardInterrupt):
        server.serve_forever()
    return 0


if __name__ == "__main__":
    sys.exit(main())
