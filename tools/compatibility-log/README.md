# Nightshade compatibility log

Nightshade shows the complete report after a supported game closes. **Not now**
has initial focus. Select an outcome to fill in the preview. **Export JSON**
writes the reviewed report to the console. **Send to public log** posts the same
bytes to the configured service over HTTPS and appears only when it is configured.

To enable sending, put the HTTPS origin on one line in
`/data/prosperoeden/config/compatibility-service.txt`. For example, an origin of
`https://compatibility.example.org` uses its `/v1/reports` endpoint for submission
and its home page for the public log. A custom HTTPS port is supported. The
option is off when the file is absent. The app waits for an explicit send on
each report.

The log groups reports by Nightshade release, system, core, content identifier,
and outcome. The service stores those counts and random submission receipts.
A retry of the same submission keeps its original receipt and counts once.
The public page at `/` and the JSON API at `/v1/compatibility` show counts.
Append `?system=nes` or `?content_id=<64 hex digits>` to filter the results.
The JSON API provides `next_offset` for pagination.

## Running the service

Use `create_app(database_path)` in `server.py` as a WSGI factory. The first
start creates a SQLite database in a writable, persistent directory. Expose
the application through a production WSGI server and a TLS reverse proxy with
a certificate trusted by the console. Limit body size to 512 bytes on
`POST /v1/reports`, rate-limit that route, and configure your access logs to
avoid retaining client identifiers or report contents. Treat the public
numbers as player submissions.

For a local browser check, run `python3 server.py /path/to/compatibility.db`
and visit `http://127.0.0.1:8765/`. The development command binds to loopback.
Run `python3 -B tools/compatibility-log/check.py` from the repository root to
exercise the exact client and server over a temporary loopback HTTPS service.
The check uses an ephemeral certificate and requires a C and C++ compiler,
pkg-config, libcurl development files, and OpenSSL.
