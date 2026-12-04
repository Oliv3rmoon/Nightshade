#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check tools/deps.py's downloads when GITHUB_TOKEN is set and the server refuses it.

deps.py names a GITHUB_TOKEN (or GH_TOKEN) to raw.githubusercontent.com for CI's higher rate
limit. That host answers 404, not 401, to a token it does not accept, even for a public file, so
`make deps` failed on ui-kit (Phononenom/ps5-homebrew-ui) wherever the token was not one it
takes. This runs deps.py's own download() against a simulated server, without the network:

  - a refused token (401, 403 or 404) is dropped and the file fetched anonymously, at once and
    without spending an attempt, and the pinned hash is still checked;
  - an accepted token is used, and none is sent to other hosts or without a token;
  - a file missing anonymously too still fails after the usual attempts;
  - a refused token on the last allowed attempt still gets its anonymous try.
"""
from pathlib import Path
import hashlib, importlib.util, io, os, sys, tempfile, urllib.error

root = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('deps_under_test', root / 'tools/deps.py')
deps = importlib.util.module_from_spec(spec)
spec.loader.exec_module(deps)

BODY = b'theme table\n'
SHA = hashlib.sha256(BODY).hexdigest()
RAW = 'https://raw.githubusercontent.com/owner/kit/0123/src/ui/theme.cpp'
OTHER = 'https://example.org/kit/theme.cpp'


class Failed(Exception):
    pass


class Response(io.BytesIO):
    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


def run(url, token, answer, failures=0):
    """download(url) with `answer(authorized, call)` deciding each response (an int status).
    `failures` network errors come first. Returns (path or None, calls)."""
    calls = []

    def urlopen(request, timeout=None):
        authorized = request.unredirected_hdrs.get('Authorization')
        calls.append(authorized)
        if len(calls) <= failures:
            raise urllib.error.URLError('connection reset')
        status = answer(authorized, len(calls))
        if status != 200:
            raise urllib.error.HTTPError(request.full_url, status, 'refused', {}, None)
        return Response(BODY)

    def fail(message):
        raise Failed(message)

    with tempfile.TemporaryDirectory() as cache:
        deps.CACHE = Path(cache)
        deps.urllib.request.urlopen = urlopen
        deps.time.sleep = lambda seconds: None
        deps.fail = fail
        for name in ('GITHUB_TOKEN', 'GH_TOKEN'):
            os.environ.pop(name, None)
        if token:
            os.environ['GITHUB_TOKEN'] = token
        try:
            path = deps.download(url, 'sha256', SHA, 'theme.cpp')
            assert path.read_bytes() == BODY
            return path, calls
        except Failed:
            return None, calls


refuses_token = lambda authorized, call: 404 if authorized else 200

# The case that broke ui-kit: the token is refused with 404, the file is there anonymously.
for code in (401, 403, 404):
    path, calls = run(RAW, 'ghs_scoped', lambda a, c, code=code: code if a else 200)
    assert path and calls == ['Bearer ghs_scoped', None], (code, calls)
# An accepted token is used once; no token, or another host, sends none.
assert run(RAW, 'ghs_good', lambda a, c: 200)[1] == ['Bearer ghs_good']
assert run(RAW, None, lambda a, c: 200)[1] == [None]
assert run(OTHER, 'ghs_good', refuses_token)[1] == [None]
# Missing for everyone: one try with the token, then the usual six without it, then a failure.
path, calls = run(RAW, 'ghs_scoped', lambda a, c: 404)
assert path is None and calls == ['Bearer ghs_scoped'] + [None] * 6, calls
# Five network errors with the token, a refusal on the sixth: the anonymous try still happens.
path, calls = run(RAW, 'ghs_scoped', refuses_token, failures=5)
assert path and calls == ['Bearer ghs_scoped'] * 6 + [None], calls
# A wrong file is still refused by its pinned hash after the fallback.
BODY, good = b'not the pinned file\n', BODY
assert run(RAW, 'ghs_scoped', refuses_token)[0] is None
BODY = good

print('deps download: PASS a token raw.githubusercontent.com refuses (401/403/404) falls back to an '
      'anonymous download; missing files and wrong hashes still fail')
