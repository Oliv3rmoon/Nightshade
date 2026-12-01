#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the Nightshade game receiver over localhost sockets."""
import argparse
from contextlib import contextmanager
import fcntl
from hashlib import sha256
from http.client import HTTPConnection, HTTPSConnection
import json
import os
from pathlib import Path
import select
import socket
import ssl
import struct
import subprocess
from tempfile import TemporaryDirectory
from urllib.parse import urlsplit

CHUNK = 1 << 20


@contextmanager
def receiver(executable, game_directory, page, tls=(), *, system="nes", exports=None, save=None, import_save=None):
    command = [executable, system, game_directory, page, "127.0.0.1", "0", *tls]
    if exports is not None:
        command.extend(("--download-fixtures", exports))
    if save is not None:
        command.extend(("--save-fixture", save))
    if import_save is not None:
        command.extend(("--save-import-fixture", import_save))
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          stdin=subprocess.PIPE if import_save is not None else None, text=True) as server:
        try:
            if not select.select([server.stdout], [], [], 10)[0]:
                raise AssertionError("The receiver did not start.")
            line = server.stdout.readline().strip()
            if not line:
                raise AssertionError(server.stderr.read())
            address = urlsplit(line)
            assert address.hostname == "127.0.0.1" and address.port and len(address.fragment) == 64
            yield (address, server) if import_save is not None else address
        finally:
            server.terminate()
            try:
                server.wait(timeout=10)
            except subprocess.TimeoutExpired:
                server.kill()
                server.wait()


def client(address, trust=None):
    def request(method, path, body=None, headers=None, authenticated=True, raw=False):
        headers = {} if headers is None else dict(headers)
        if authenticated:
            headers["Authorization"] = f"Bearer {address.fragment}"
        if address.scheme == "https":
            connection = HTTPSConnection(address.hostname, address.port, timeout=10, context=trust)
        else:
            connection = HTTPConnection(address.hostname, address.port, timeout=10)
        try:
            connection.request(method, path, body, headers)
            result = connection.getresponse()
            received = result.read()
            if raw:
                return result.status, received, dict(result.getheaders())
            parsed = json.loads(received) if received else {}
            return result.status, parsed
        finally:
            connection.close()

    return request


def metadata(name, data, digest=None):
    return json.dumps({"name": name, "size": len(data), "sha256": digest or sha256(data).hexdigest()})


def begin(request, path, name, data, digest=None):
    return request("POST", path + "/begin", metadata(name, data, digest),
                   {"Content-Type": "application/json"})


def append(request, path, offset, data):
    return request("POST", path + "/append", data,
                   {"Content-Type": "application/octet-stream", "Upload-Offset": str(offset)})


def check_vita(executable, game_directory, page, fixture):
    data = fixture.read_bytes()
    path = "/v1/transfer/" + "d" * 32
    name = "Ripple Lights.vpk"
    with receiver(executable, game_directory, page, system="psvita") as address:
        request = client(address)
        status, session = request("GET", "/v1/session")
        assert status == 200 and session["system"] == "PlayStation Vita"
        assert session["extensions"] == [".vpk"]
        assert begin(request, path, "Ripple Lights.nes", data)[0] == 422
        assert begin(request, path, name, data)[1]["offset"] == 0
        for offset in range(0, len(data), CHUNK):
            chunk = data[offset:offset + CHUNK]
            assert append(request, path, offset, chunk)[1]["offset"] == offset + len(chunk)
        assert request("POST", path + "/finish")[1]["complete"]
    assert (game_directory / name).read_bytes() == data
    print(f"PASS: Vita receiver accepted the original VPK and verified its {len(data)} bytes.")


def check_downloads(request, export_folder, pixels):
    assert request("GET", "/v1/session")[1]["downloads"] == [
        {"id": 0, "label": "Screenshot 1", "name": "nightshade-screenshot-1.bmp"},
        {"id": 1, "label": "Run log", "name": "nightshade-run.tsv"},
    ]
    assert request("GET", "/v1/download/0", authenticated=False)[0] == 401
    assert request("GET", "/v1/download/0", headers={"Origin": "https://example.invalid"})[0] == 403
    assert request("GET", "/v1/download/2")[0] == 404

    # A paired browser sees the original snapshot after the files on disk change.
    (export_folder / "frame.tga").write_bytes(b"new session")
    (export_folder / "result.tsv").write_text("game_loaded\tPASS\n")
    status, bitmap, headers = request("GET", "/v1/download/0", raw=True)
    assert status == 200 and bitmap[:2] == b"BM"
    assert struct.unpack_from("<ii", bitmap, 18) == (320, -180) and bitmap[54:] == pixels
    assert headers["Content-Type"] == "image/bmp"
    assert headers["Content-Disposition"] == 'attachment; filename="nightshade-screenshot-1.bmp"'
    assert headers["Cache-Control"] == "no-store"
    status, log, headers = request("GET", "/v1/download/1", raw=True)
    assert status == 200 and log == b"session_start\tPASS\ncore_shutdown\tPASS\n"
    assert headers["Content-Disposition"] == 'attachment; filename="nightshade-run.tsv"'


SAVE_GAME = b"nightshade-system:nes:local:Fixture.nes"
SAVE_PLAYER = b"fixture-player"
SAVE_MEDIA = b"Original Nightshade save fixture cartridge"


def save_bundle(members, media=SAVE_MEDIA, player=SAVE_PLAYER, game=SAVE_GAME):
    scope = b"Nightshade battery snapshot scope" + b"".join(struct.pack("<Q", len(field)) + field
                                                         for field in (game, player))
    index = b"".join(struct.pack("<Q", len(member)) + (sha256(member).digest() if member else bytes(32))
                     for member in members)
    return b"NSBATTS2" + sha256(media).digest() + sha256(scope).digest() + index + b"".join(members)


def check_save_backup(executable, work, page, tls, trust, exports):
    base = work / "save-profile" / "selected"
    snapshots = base.with_suffix(".snapshots")
    snapshots.mkdir(parents=True)
    after = snapshots / "after"
    members = [b"Original fixture battery data\0\1" * 5000, b"Original fixture clock\0", b""]
    selected = save_bundle(members)
    after.write_bytes(selected)
    live = base.with_suffix(".srm")
    live.write_bytes(b"Live save must stay unchanged")
    (snapshots / "before").write_bytes(b"Different snapshot never exported")
    unused_games = work / "unavailable-upload-folder"
    checked = [executable, "nes", unused_games, page, "127.0.0.1", "0"]
    flags = ["--save-fixture", base]

    def rejected(options):
        result = subprocess.run(checked + list(options) + flags, capture_output=True, timeout=10)
        assert result.returncode != 0 and not result.stdout

    rejected(())
    with receiver(executable, unused_games, page, tls, exports=exports, save=base) as address:
        request = client(address, trust)
        assert request("GET", "/v1/session", authenticated=False)[0] == 401
        status, session = request("GET", "/v1/session")
        assert status == 200 and not session["accept_uploads"] and session["extensions"] == []
        assert session["game"] == "Fixture" and session["downloads"] == [
            {"id": 0, "label": "Save backup", "name": "nightshade-save.nsbackup"}]
        assert request("GET", "/v1/download/0", authenticated=False)[0] == 401
        assert request("GET", "/v1/download/0", headers={"Origin": "https://example.invalid"})[0] == 403
        assert request("GET", "/v1/download/1")[0] == 404
        path = "/v1/transfer/" + "f" * 32
        assert begin(request, path, "Unsupported.nes", b"No write")[0] == 404
        assert request("GET", path)[0] == 404

        after.write_bytes(save_bundle(members, player=b"another-profile"))
        status, saved, headers = request("GET", "/v1/download/0", raw=True)
        assert status == 200 and saved == selected
        assert headers["Content-Type"] == "application/octet-stream" and headers["Cache-Control"] == "no-store"
        assert headers["Content-Disposition"] == 'attachment; filename="nightshade-save.nsbackup"'
        status, partial, _ = request("GET", "/v1/download/0", headers={"Range": "bytes=0-7"}, raw=True)
        assert status == 206 and partial == b"NSBATTS2"
    assert live.read_bytes() == b"Live save must stay unchanged" and not unused_games.exists()

    rejected(tls)
    after.write_bytes(save_bundle(members, game=b"nightshade-system:nes:local:Other.nes"))
    rejected(tls)
    after.write_bytes(save_bundle(members, media=b"Different cartridge"))
    rejected(tls)
    after.write_bytes(selected[:-1] + b"X")
    rejected(tls)
    with after.open("r+b") as stream:
        stream.truncate((32 << 20) + 1)
    rejected(tls)
    after.write_bytes(selected)
    directory = os.open(snapshots, os.O_RDONLY | os.O_DIRECTORY)
    try:
        fcntl.flock(directory, fcntl.LOCK_EX)
        rejected(tls)
    finally:
        os.close(directory)
    journal = snapshots / "restore-journal"
    journal.touch()
    rejected(tls)
    journal.unlink()
    outside = work / "outside-save"
    after.rename(outside)
    after.symlink_to(outside)
    rejected(tls)
    after.unlink()
    os.link(outside, after)
    rejected(tls)
    print("PASS: paired HTTPS exports exactly the selected verified game/profile snapshot without upload or live-save changes.")


def check_save_import(executable, work, page, tls, trust, exports):
    base = work / "import-profile" / "selected"
    snapshots = base.with_suffix(".snapshots")
    snapshots.mkdir(parents=True)
    live = base.with_suffix(".srm")
    original = b"Local save before import"
    imported = b"Original fixture incoming save bytes" * 40000
    members = [imported, b"Test clock", b""]
    backup = save_bundle(members)
    live.write_bytes(original)
    (snapshots / "after").write_bytes(b"Existing last-exit snapshot")
    (snapshots / "frame-resume").write_bytes(b"Existing frame")
    unused_games = work / "unavailable-import-file-folder"
    name = "nightshade-save.nsbackup"
    path = "/v1/transfer/" + "a" * 32
    other = "/v1/transfer/" + "b" * 32

    def send(request, data, digest=None):
        assert begin(request, path, name, data, digest)[0] == 200
        for offset in range(0, len(data), CHUNK):
            if offset:
                assert begin(request, path, name, data, digest)[1]["offset"] == offset
            assert append(request, path, offset, data[offset:offset + CHUNK])[0] == 200
        return request("POST", path + "/finish")

    with receiver(executable, unused_games, page, tls, import_save=base) as (address, server):
        assert send(client(address, trust), backup)[1]["complete"]
        assert server.communicate("cancel\n", timeout=10) == ("", "") and server.returncode == 0
    assert live.read_bytes() == original and not (snapshots / "restore-journal").exists()

    with receiver(executable, unused_games, page, tls, exports=exports, import_save=base) as (address, server):
        request = client(address, trust)
        session = request("GET", "/v1/session")[1]
        assert session["accept_save_import"] and not session["accept_uploads"]
        assert session["extensions"] == [".nsbackup"] and session["downloads"] == []
        assert request("GET", "/v1/download/0")[0] == 404
        meta = metadata(name, backup)
        headers = {"Content-Type": "application/json"}
        assert request("POST", path + "/begin", meta, headers, authenticated=False)[0] == 401
        assert request("POST", path + "/begin", meta, headers | {"Origin": "https://example.invalid"})[0] == 403
        oversized = json.dumps({"name": name, "size": (32 << 20) + 1, "sha256": "0" * 64})
        assert request("POST", path + "/begin", oversized, headers)[0] == 422
        assert begin(request, path, "Game.nes", backup)[0] == 422

        assert send(request, backup, "0" * 64)[0] == 422
        assert send(request, backup[:-1] + b"X")[0] == 422
        assert send(request, save_bundle(members, player=b"other-player"))[0] == 422
        assert send(request, save_bundle(members, game=b"nightshade-system:nes:local:Other.nes"))[0] == 422
        assert send(request, save_bundle(members, media=b"Different cartridge"))[0] == 422
        assert send(request, backup)[1]["complete"]
        assert request("POST", path + "/finish")[1]["complete"]
        assert begin(request, other, name, backup)[0] == 409
        assert live.read_bytes() == original and not (snapshots / "restore-journal").exists()
        assert (snapshots / "frame-resume").exists() and not unused_games.exists()
        server.stdin.write("confirm\n")
        server.stdin.flush()
        stdout, stderr = server.communicate(timeout=10)
        assert server.returncode == 0 and stdout.strip() == "restored", (stdout, stderr)
    assert live.read_bytes() == imported and base.with_suffix(".rtc").read_bytes() == members[1]
    assert (snapshots / "recovery").read_bytes() == save_bundle([original, b"", b""])
    assert (snapshots / "after").read_bytes() == b"Existing last-exit snapshot"
    assert not (snapshots / "frame-resume").exists() and not (snapshots / "restore-journal").exists()

    linked_profile = work / "linked-profile"
    linked_profile.symlink_to(base.parent, target_is_directory=True)
    with receiver(executable, unused_games, page, tls, import_save=linked_profile / base.name) as (address, server):
        assert send(client(address, trust), save_bundle([b"Unwanted save", b"", b""]))[1]["complete"]
        assert server.communicate("confirm\n", timeout=10) == ("", "") and server.returncode == 1
    assert live.read_bytes() == imported
    print("PASS: paired TLS save import verifies identity and bytes then awaits local confirmation and journaled recovery.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("receiver", type=Path)
    parser.add_argument("--vita-vpk", type=Path, help="original Ripple Lights VPK from tools/vita-diagnostic")
    args = parser.parse_args()
    page = Path(__file__).resolve().parents[1] / "headless/prosperoeden/ui/phone"
    original = bytes(range(256)) * 9219 + b"Original Nightshade transfer fixture"
    path = "/v1/transfer/" + "a" * 32
    with TemporaryDirectory(prefix="nightshade-phone-check-") as temporary:
        work = Path(temporary)
        games = work / "games"
        games.mkdir()
        exports = work / "exports"
        exports.mkdir()
        pixels = bytes(range(256)) * (320 * 180 * 3 // 256)
        frame = b"\0\0\x02" + bytes(9) + struct.pack("<HHBB", 320, 180, 24, 0x20) + pixels
        (exports / "frame.tga").write_bytes(frame)
        (exports / "result.tsv").write_text("session_start\tPASS\nExample synthetic private line\tPASS\ncore_shutdown\tPASS\n")
        destination = games / "Original Fixture.nes"
        with receiver(args.receiver.resolve(), games, page, exports=exports) as address:
            request = client(address)
            status, page_body, headers = request("GET", "/", raw=True, authenticated=False)
            assert status == 200 and b"Phone transfer" in page_body
            assert headers["Referrer-Policy"] == "no-referrer" and "frame-ancestors 'none'" in headers["Content-Security-Policy"]
            assert request("GET", "/transfer.js", raw=True, authenticated=False)[0] == 200
            assert request("GET", "/v1/session", authenticated=False)[0] == 401
            assert request("GET", "/v1/session", headers={"Host": "example.invalid"})[0] == 403
            assert request("GET", "/v1/session", headers={"Origin": "https://example.invalid"})[0] == 403
            assert request("GET", "/v1/session")[1]["chunk_bytes"] == CHUNK
            assert request("GET", "/v1/session")[1]["downloads"] == []
            assert request("GET", "/v1/download/0")[0] == 404
            assert begin(request, path, "bad.bin", original)[0] == 422
            assert begin(request, path, "../bad.nes", original)[0] in {400, 422}
            assert begin(request, path, destination.name, original)[1]["offset"] == 0
            assert append(request, path, 0, original[:CHUNK])[1]["offset"] == CHUNK
            assert append(request, path, 0, b"x")[0] == 409
            assert append(request, path, CHUNK, b"x" * (CHUNK + 1))[0] == 413
            assert not destination.exists()

            # Drop a real in-flight chunk before its promised Content-Length arrives.
            with socket.create_connection((address.hostname, address.port), timeout=5) as partial:
                headers = (f"POST {path}/append HTTP/1.1\r\nHost: {address.netloc}\r\n"
                           f"Authorization: Bearer {address.fragment}\r\nUpload-Offset: {CHUNK}\r\n"
                           "Content-Type: application/octet-stream\r\nContent-Length: 200\r\n"
                           "Connection: close\r\n\r\n")
                partial.sendall(headers.encode() + original[CHUNK:CHUNK + 17])
            assert request("GET", path)[1]["offset"] == CHUNK

        with receiver(args.receiver.resolve(), games, page) as address:
            request = client(address)
            assert begin(request, path, destination.name, original)[1]["offset"] == CHUNK
            offset = CHUNK
            while offset < len(original):
                chunk = original[offset:offset + CHUNK]
                offset += len(chunk)
                assert append(request, path, offset - len(chunk), chunk)[1]["offset"] == offset
            assert request("POST", path + "/finish")[1]["complete"]
            assert destination.read_bytes() == original
            assert request("POST", path + "/finish")[1]["complete"]

            other = "/v1/transfer/" + "b" * 32
            bad_name = "Unverified.nes"
            assert begin(request, other, bad_name, b"wrong checksum", "0" * 64)[0] == 200
            assert append(request, other, 0, b"wrong checksum")[0] == 200
            assert request("POST", other + "/finish")[0] == 422
            assert not (games / bad_name).exists()
            conflict = "/v1/transfer/" + "c" * 32
            status, _ = begin(request, conflict, destination.name, b"could never overwrite")
            if status == 200:
                assert append(request, conflict, 0, b"could never overwrite")[0] == 200
                assert request("POST", conflict + "/finish")[0] == 409
            else:
                assert status == 409
            assert destination.read_bytes() == original

        cert, key = work / "certificate.pem", work / "test.key"
        subprocess.run([os.environ.get("OPENSSL", "openssl"), "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                        "-days", "1", "-subj", "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1",
                        "-keyout", key, "-out", cert], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        tls = ("127.0.0.1", cert, key)
        trust = ssl.create_default_context(cafile=str(cert))
        check_save_backup(args.receiver.resolve(), work, page, tls, trust, exports)
        check_save_import(args.receiver.resolve(), work, page, tls, trust, exports)
        with receiver(args.receiver.resolve(), games, page, tls, exports=exports) as address:
            assert address.scheme == "https"
            try:
                client(address)("GET", "/v1/session")
            except ssl.SSLCertVerificationError:
                pass
            else:
                raise AssertionError("A connection without trust in the test certificate was accepted.")
            request = client(address, trust)
            assert request("GET", "/v1/session")[0] == 200
            assert request("GET", path)[1]["complete"]
            check_downloads(request, exports, pixels)
            expired = address.fragment

        (work / "outside.tga").write_bytes(frame)
        (exports / "frame.tga").unlink()
        (exports / "frame.tga").symlink_to(work / "outside.tga")
        os.link(exports / "result.tsv", work / "outside.tsv")
        with receiver(args.receiver.resolve(), games, page, tls, exports=exports) as address:
            request = client(address, trust)
            assert request("GET", "/v1/session", authenticated=False, headers={"Authorization": "Bearer " + expired})[0] == 401
            assert request("GET", "/v1/session")[1]["downloads"] == []
        print("PASS: real HTTP/TLS, pairing and origin, chunk bounds, dropped connection and restarted receiver, "
              "verified delivery, duplicate finish, and existing-file preservation.")
        print("PASS: paired HTTPS screenshot and run log downloads, immutable snapshots, and linked-file rejection.")
        if args.vita_vpk is not None:
            vita_games = work / "psvita" / "games"
            vita_games.mkdir(parents=True)
            check_vita(args.receiver.resolve(), vita_games, page, args.vita_vpk)


if __name__ == "__main__":
    main()
