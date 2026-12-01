#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Nightshade's compatibility aggregation WSGI app."""
from contextlib import closing
import hashlib
from html import escape
import json
import re
import sqlite3
from urllib.parse import parse_qs, urlencode

MAX_REPORT = 512
MAX_RESULTS = 100
OUTCOMES = {"played", "issues", "could_not_play"}
CONTENT_TYPES = {"game-sha256", "disc-image-fingerprint", "disc-tracks-sha256"}
CORE_BY_SYSTEM = {
    "switch": "eden", "ds": "melondsds", "nes": "fceumm", "fds": "fceumm",
    "vs": "mesen", "snes": "bsnes", "satellaview": "mesens", "n64": "mupen64plus_next",
    "gb": "mgba", "gbc": "mgba", "gba": "mgba", "sgb": "mgba",
    "virtualboy": "mednafen_vb", "pokemini": "pokemini", "gamewatch": "gw",
    "ique": "mupen64plus_next", "ps1": "swanstation", "psp": "ppsspp",
    "genesis": "blastem", "mastersystem": "gearsystem", "gamegear": "gearsystem",
    "segacd": "blastem", "saturn": "mednafen_saturn", "dreamcast": "flycast",
    "pcengine": "mednafen_pce", "neogeo": "geolith",
}
FIELDS = ("system", "core", "release", "content_type", "content_id", "outcome")
SCHEMA = """
CREATE TABLE IF NOT EXISTS counts (
    system TEXT NOT NULL,
    core TEXT NOT NULL,
    release TEXT NOT NULL,
    content_type TEXT NOT NULL,
    content_id TEXT NOT NULL,
    outcome TEXT NOT NULL,
    total INTEGER NOT NULL CHECK(total > 0),
    PRIMARY KEY(system, core, release, content_type, content_id, outcome)
);
CREATE INDEX IF NOT EXISTS counts_content_id ON counts(content_id, system);
CREATE TABLE IF NOT EXISTS receipts (
    token TEXT PRIMARY KEY,
    fingerprint TEXT NOT NULL
);
"""


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError("duplicate key")
        result[key] = value
    return result


def report_fields(body):
    try:
        report = json.loads(body.decode("utf-8"), object_pairs_hook=unique_object)
    except (ValueError, RecursionError):
        return None
    if not isinstance(report, dict) or set(report) != {"schema", *FIELDS}:
        return None
    if any(not isinstance(value, str) for value in report.values()):
        return None
    if report["schema"] != "nightshade-compatibility/1":
        return None
    if CORE_BY_SYSTEM.get(report["system"]) != report["core"]:
        return None
    allowed_types = {"switch-build-sha256"} if report["system"] == "switch" else CONTENT_TYPES
    if report["content_type"] not in allowed_types or report["outcome"] not in OUTCOMES:
        return None
    if not re.fullmatch(r"[0-9]{2}\.[0-9]{3}\.[0-9]{3}", report["release"]):
        return None
    digest = report["content_id"]
    if not re.fullmatch(r"[a-f0-9]{64}", digest) or digest == "0" * 64:
        return None
    return tuple(report[field] for field in FIELDS)


def create_app(database):
    """Keep aggregate counts and one idempotency receipt per accepted request."""
    with closing(sqlite3.connect(database)) as conn, conn:
        conn.execute("PRAGMA journal_mode=WAL")
        conn.executescript(SCHEMA)

    def reply(start_response, status, data=None):
        headers = [
            ("Cache-Control", "no-store"),
            ("X-Content-Type-Options", "nosniff"),
            ("Referrer-Policy", "no-referrer"),
        ]
        body = b""
        if data is not None:
            if isinstance(data, str):
                content_type = "text/html; charset=utf-8"
                body = data.encode("utf-8")
            else:
                content_type = "application/json"
                body = json.dumps(data, separators=(",", ":")).encode("utf-8")
            headers.extend([("Content-Type", content_type), ("Content-Length", str(len(body)))])
        start_response(status, headers)
        return [body] if body else []

    def submit(environ, start_response):
        token = environ.get("HTTP_IDEMPOTENCY_KEY", "")
        length = environ.get("CONTENT_LENGTH", "")
        if not re.fullmatch(r"[a-f0-9]{32}", token) or token == "0" * 32:
            return reply(start_response, "400 Bad Request")
        if environ.get("CONTENT_TYPE") != "application/json":
            return reply(start_response, "415 Unsupported Media Type")
        if not re.fullmatch(r"[0-9]{1,3}", length) or not 0 < int(length) <= MAX_REPORT:
            return reply(start_response, "413 Content Too Large")
        body = environ["wsgi.input"].read(int(length))
        fields = report_fields(body) if len(body) == int(length) else None
        if fields is None:
            return reply(start_response, "400 Bad Request")
        fingerprint = hashlib.sha256(json.dumps(fields, separators=(",", ":")).encode()).hexdigest()
        with closing(sqlite3.connect(database)) as conn, conn:
            inserted = conn.execute("INSERT INTO receipts VALUES (?, ?) ON CONFLICT DO NOTHING",
                                    (token, fingerprint)).rowcount
            if inserted:
                conn.execute("""
                    INSERT INTO counts VALUES (?, ?, ?, ?, ?, ?, 1)
                    ON CONFLICT DO UPDATE SET total = total + 1
                """, fields)
            else:
                previous = conn.execute("SELECT fingerprint FROM receipts WHERE token = ?", (token,)).fetchone()
                if previous != (fingerprint,):
                    return reply(start_response, "409 Conflict")
        return reply(start_response, "204 No Content")

    def web_page(data, filters):
        rows = []
        for entry in data["entries"]:
            identity = escape(entry["content_id"])
            href = "?" + urlencode({"system": entry["system"], "content_id": identity})
            rows.append(
                f'<tr><td>{escape(entry["system"])}</td><td>{escape(entry["core"])}</td>'
                f'<td>{escape(entry["release"])}</td><td><a href="{escape(href)}"><code>{identity}</code></a>'
                f'<br>{escape(entry["content_type"])}</td><td>{entry["played"]}</td>'
                f'<td>{entry["issues"]}</td><td>{entry["could_not_play"]}</td></tr>'
            )
        if not rows:
            rows.append('<tr><td colspan="7">No reports yet.</td></tr>')
        navigation = '<a href="/">All reports</a>'
        if data["next_offset"] is not None:
            href = "?" + urlencode({**filters, "offset": data["next_offset"]})
            navigation += f' · <a href="{escape(href)}">Next page</a>'
        return f"""<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<title>Nightshade compatibility log</title>
<style>
body {{font: 1rem system-ui; margin: 2rem auto; max-width: 75rem; padding: 0 1rem; color: #241518;}}
h1 {{line-height: 1.15;}} a {{color: #89213b;}} div {{overflow: auto;}}
table {{width: 100%; border-collapse: collapse;}} th, td {{padding: .6rem; text-align: left; border-bottom: 1px solid #e5d5da;}}
code {{overflow-wrap: anywhere;}} th {{background: #f8edf0;}}
</style>
<h1>Nightshade compatibility log</h1>
<p>Player-submitted results by system, core, release and game identifier.</p>
<p>{navigation}</p>
<div><table>
<thead><tr><th>System</th><th>Core</th><th>Release</th><th>Game identifier</th>
<th>Played</th><th>Issues</th><th>Could not play</th></tr></thead>
<tbody>{"".join(rows)}</tbody>
</table></div></html>"""

    def list_counts(environ, start_response):
        query = environ.get("QUERY_STRING", "")
        if len(query) > 180:
            return reply(start_response, "400 Bad Request")
        try:
            args = parse_qs(query, strict_parsing=True, keep_blank_values=True, max_num_fields=3) if query else {}
        except ValueError:
            return reply(start_response, "400 Bad Request")
        if any(k not in {"system", "content_id", "offset"} or len(v) != 1 for k, v in args.items()):
            return reply(start_response, "400 Bad Request")
        system = args.get("system", [None])[0]
        content = args.get("content_id", [None])[0]
        offset = args.get("offset", ["0"])[0]
        if system is not None and system not in CORE_BY_SYSTEM:
            return reply(start_response, "400 Bad Request")
        if content is not None and not re.fullmatch(r"[a-f0-9]{64}", content):
            return reply(start_response, "400 Bad Request")
        if not re.fullmatch(r"[0-9]{1,7}", offset):
            return reply(start_response, "400 Bad Request")
        clauses = {key: value for key, value in (("system", system), ("content_id", content)) if value is not None}
        where = " WHERE " + " AND ".join(f"{key} = ?" for key in clauses) if clauses else ""
        with closing(sqlite3.connect(database)) as conn, conn:
            conn.row_factory = sqlite3.Row
            rows = conn.execute("""
                SELECT system, core, release, content_type, content_id,
                       SUM(CASE WHEN outcome = 'played' THEN total ELSE 0 END) AS played,
                       SUM(CASE WHEN outcome = 'issues' THEN total ELSE 0 END) AS issues,
                       SUM(CASE WHEN outcome = 'could_not_play' THEN total ELSE 0 END) AS could_not_play
                FROM counts
            """ + where + """
                GROUP BY system, core, release, content_type, content_id
                ORDER BY release DESC, system, core, content_type, content_id
                LIMIT ? OFFSET ?
            """, (*clauses.values(), MAX_RESULTS + 1, int(offset))).fetchall()
        data = {"schema": "nightshade-compatibility-log/1",
                "entries": [dict(row) for row in rows[:MAX_RESULTS]],
                "next_offset": int(offset) + MAX_RESULTS if len(rows) > MAX_RESULTS else None}
        return reply(start_response, "200 OK", web_page(data, clauses) if environ["PATH_INFO"] == "/" else data)

    def application(environ, start_response):
        method = environ.get("REQUEST_METHOD")
        path = environ.get("PATH_INFO")
        try:
            if method == "POST" and path == "/v1/reports" and not environ.get("QUERY_STRING"):
                return submit(environ, start_response)
            if method == "GET" and path in {"/", "/v1/compatibility"}:
                return list_counts(environ, start_response)
            return reply(start_response, "404 Not Found")
        except sqlite3.OperationalError:
            return reply(start_response, "503 Service Unavailable")

    return application


if __name__ == "__main__":
    import argparse
    from wsgiref.simple_server import make_server

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("database")
    parser.add_argument("--port", type=int, default=8765)
    args = parser.parse_args()
    with make_server("127.0.0.1", args.port, create_app(args.database)) as server:
        server.serve_forever()
