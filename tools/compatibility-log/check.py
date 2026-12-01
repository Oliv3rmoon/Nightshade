#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the public log and Nightshade client with an ephemeral loopback TLS service."""
import http.client
import json
import os
from pathlib import Path
import re
import shlex
import sqlite3
import ssl
import subprocess
from tempfile import TemporaryDirectory
from threading import Thread
from wsgiref.simple_server import make_server, WSGIRequestHandler

import server


class QuietHandler(WSGIRequestHandler):
    def log_message(self, format, *args):
        pass


def main():
    here = Path(__file__).resolve().parent
    root = here.parents[1]
    systems = (root / "headless/systems/catalog.h").read_text()
    active = dict(re.findall(r'\{System::\w+, "([^"]+)", "[^"]+", "[^"]+", Engine::libretro, "[^"]+", "([^"]+)"', systems))
    assert {"switch": "eden", **active} == server.CORE_BY_SYSTEM

    with TemporaryDirectory() as temporary:
        work = Path(temporary)
        database = work / "counts.db"
        cert, key = work / "test-cert.pem", work / "test-key.pem"
        subprocess.run([os.environ.get("OPENSSL", "openssl"), "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                        "-days", "1", "-subj", "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1",
                        "-keyout", key, "-out", cert], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
        flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "libcurl"], text=True))
        libs = shlex.split(subprocess.check_output(["pkg-config", "--libs", "libcurl"], text=True))
        objects = []
        for source, extra in [
            ("remote/http.c", ["-DREMOTE_HTTP_HOST=1", "-Dcurl_easy_init=nightshade_test_easy_init"]),
            ("update_check/self_update_sha256.c", []),
        ]:
            obj = work / (Path(source).stem + ".o")
            subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                            *flags, *extra, "-c", root / "headless" / source, "-o", obj], check=True)
            objects.append(obj)
        client = work / "client"
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-pthread", "-Wall", "-Wextra", "-Werror",
                        "-I" + str(root / "headless"), *flags, here / "client_check.cpp", *objects,
                        *libs, "-o", client], check=True)
        app = server.create_app(database)
        post_bodies = []
        redirect = False

        def observe(environ, start_response):
            if environ.get("REQUEST_METHOD") == "POST" and environ.get("PATH_INFO") == "/v1/reports":
                settings = ["HTTP_USER_AGENT", "HTTP_IDEMPOTENCY_KEY", "HTTP_AUTHORIZATION", "HTTP_COOKIE"]
                post_bodies.append(tuple(environ.get(header) for header in settings))
                if redirect:
                    start_response("307 Temporary Redirect", [("Location", "/v1/reports")])
                    return []
            return app(environ, start_response)

        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(cert, key)
        with make_server("127.0.0.1", 0, observe, handler_class=QuietHandler) as web:
            web.socket = context.wrap_socket(web.socket, server_side=True)
            worker = Thread(target=web.serve_forever)
            worker.start()
            try:
                config = work / "compatibility-service.txt"
                config.write_text(f"https://127.0.0.1:{web.server_port}/\n")
                os.environ.pop("NIGHTSHADE_TEST_CA", None)
                subprocess.run([client, config, "reject", "a" * 32], check=True)
                assert not post_bodies, "an untrusted certificate must prevent submission"
                env = dict(os.environ, NIGHTSHADE_TEST_CA=str(cert), NO_PROXY="127.0.0.1")
                subprocess.run([client, config, "accept", "a" * 32], env=env, check=True)
                subprocess.run([client, config, "accept", "a" * 32], env=env, check=True)
                expected = ("Nightshade/1", "a" * 32, None, None)
                assert post_bodies == [expected, expected], post_bodies

                trust = ssl.create_default_context(cafile=str(cert))

                def request(method, path, body=None, token=None):
                    connection = http.client.HTTPSConnection("127.0.0.1", web.server_port, timeout=4, context=trust)
                    try:
                        headers = {"Content-Type": "application/json", "Idempotency-Key": token} if token else {}
                        connection.request(method, path, body, headers)
                        response = connection.getresponse()
                        return response.status, response.read()
                    finally:
                        connection.close()

                status, raw = request("GET", "/v1/compatibility")
                first = {"system": "nes", "core": "fceumm", "release": "01.500.000",
                         "content_type": "game-sha256", "content_id": "42" * 32,
                         "played": 1, "issues": 0, "could_not_play": 0}
                assert status == 200 and json.loads(raw)["entries"] == [first], (status, raw)
                request_body = {"schema": "nightshade-compatibility/1", "release": first["release"],
                                "system": first["system"], "core": first["core"],
                                "content_type": first["content_type"], "content_id": first["content_id"],
                                "outcome": "issues"}
                payload = json.dumps(request_body).encode()
                assert request("POST", "/v1/reports", payload, "a" * 32)[0] == 409
                assert request("POST", "/v1/reports", payload, "b" * 32)[0] == 204
                assert request("POST", "/v1/reports", b"x" * 513, "c" * 32)[0] == 413
                assert request("POST", "/v1/reports", payload[:-1] + b',"profile":"extra"}', "c" * 32)[0] == 400
                assert request("POST", "/v1/reports", payload[:-1] + b',"system":"nes"}', "c" * 32)[0] == 400
                assert request("GET", "/v1/compatibility?system=not-a-system")[0] == 400
                assert request("GET", "/v1/compatibility?offset=0&offset=1")[0] == 400
                assert request("GET", "/v1/compatibility?system=snes")[0] == 200
                assert request("GET", "/v1/compatibility?system=snes")[1].count(b"fceumm") == 0
                status, page = request("GET", f"/?content_id={first['content_id']}")
                assert status == 200 and b"<td>1</td><td>1</td><td>0</td>" in page
                assert b"Nightshade compatibility log" in page and b"127.0.0.1" not in page
                assert (request("GET", "/v1/compatibility")[0],
                        len(json.loads(request("GET", "/v1/compatibility")[1])["entries"])) == (200, 1)

                redirect = True
                seen = len(post_bodies)
                subprocess.run([client, config, "reject", "d" * 32], env=env, check=True)
                assert len(post_bodies) == seen + 1, "submission must not follow an HTTPS redirect"
            finally:
                web.shutdown()
                worker.join(timeout=5)
        with sqlite3.connect(database) as conn:
            assert conn.execute("SELECT sum(total) FROM counts").fetchone() == (2,)
            assert conn.execute("SELECT count(*) FROM receipts").fetchone() == (2,)
        print("Compatibility log: real TLS, reviewed wire schema, retry deduplication, public counts, and privacy PASS")


if __name__ == "__main__":
    main()
