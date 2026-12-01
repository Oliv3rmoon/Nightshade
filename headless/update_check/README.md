# Update check and self-update

These files are the PS5 Native App Boilerplate's (`examples/update-check` and
`examples/self-update`, boilerplate commit 2966cac), copied unchanged except
for one thing: `self_update_ps5.c` takes the paths of the helper, of the app's
`param.json` and of the sequence file from `SELF_UPDATE_HELPER_PATH`,
`SELF_UPDATE_PARAM_PATH` and `SELF_UPDATE_SEQUENCE_PATH` when they are defined.
ProsperoEden defines them (`headless/CMakeLists.txt`, `eden_paths.h`,
`headless/update_notice.cpp`) because its folder is not `/app0` once it runs
with filesystem access.

`eden_paths.h` is ProsperoEden's own. The helper the app sends to the
console's payload loader is in `headless/self_update_helper` (the boilerplate's
`examples/self-update-helper`). Three changes there: its Makefile's source
folders; `swap_entries` in `updater.cpp`, which moves aside only the entries
the release replaces (the boilerplate's helper replaces the whole folder;
ProsperoEden's folder can hold the player's own files, `language.txt` or the
`assets/` folder of earlier versions with keys, firmware and games, which an
update must keep); and `mounted_source`, which takes the installed folder from
ShadowMountPlus's `/user/app/<TITLEID>/mount.lnk` (and refuses an image
install, `mount_img.lnk`) before scanning the usual folders.

In the kit itself, `self_update_check` also copies the catalog entry's
`release_notes` and `release_notes_truncated` into the offer (`notes`,
`notes_truncated`), for the update dialog's What's new view.

`github_release.h` and `github_release.c` are ProsperoEden's own: a build that
names a GitHub repository (`EDEN_UPDATE_REPOSITORY`) asks that repository's
newest release instead of the catalog and fills the same offer, so the
download, the helper and the dialog are the kit's, unchanged. The default
verifies the release ZIP against SHA256SUMS over TLS. A build can also require
the publisher's Ed25519 signature over SHA256SUMS (see below and the header). For it, `update_check.c` has one more reader,
`update_check_json_array_next` (an array's elements of any type, read once),
`self_update_ps5.c` has `self_update_check_self_from`, which is
`self_update_check_self` when no repository is named, and its `console_fetch`
tells an answer too long for its buffer (`SELF_UPDATE_FETCH_TOO_LARGE`) from a
failed transfer. The host test is `headless/update_check_check.cpp`
(`tools/check-update-check.py`).

Test builds (Settings > Diagnostics > Test builds) are `github_release_test_check` in the same
file, with `self_update_check_tests_from` and, in `self_update_ps5.c`,
`self_update_check_self_tests`: the repository's releases list (`releases?per_page=100`)
instead of `releases/latest`, the release `github_release_pick` chooses from it (the newest of
the installed version's line, its first two numbers, a pre-release or not; never another line),
then that release's `SHA256SUMS` and ZIP as before. The offer has two more fields, `prerelease`
and `release_title`, for the dialog only; the helper is told what any update tells it.

## Signed Nightshade releases

Build with `EDEN_UPDATE_GITHUB_PUBLIC_KEY` set to the 32-byte raw publisher
public key encoded as 64 hexadecimal characters. This setting requires a
nonempty `EDEN_UPDATE_REPOSITORY`. The build script accepts the public key
as an environment variable and passes it to CMake.

After packaging the release, use OpenSSL 3 and the publisher's Ed25519
private key to sign the final checksum file.

```sh
openssl pkeyutl -sign -rawin -inkey /path/to/release-key.pem \
    -in dist/SHA256SUMS -out dist/SHA256SUMS.sig
```

Upload `SHA256SUMS.sig` alongside `SHA256SUMS` and the release ZIP. Keep the
checksum file byte-for-byte identical after signing. A build configured with
the publisher key requires a valid raw 64-byte signature for both stable
and test builds. An absent or invalid signature prevents an update offer.
The default configuration leaves the key empty for existing release assets.

## Release rollback development

Callers authenticate the archive before passing the staged release and two open
application-owned directories on one filesystem to the local transaction. Its
durable manifest records the previous and installed versions, the destination identity, and
checksums of the managed entries. Rollback restores replaced entries and removes
entries first introduced by the update. Other files in the app folder stay in
place. Recovery reverses an interrupted transaction before the commit marker
and completes the previous-version handoff after that marker.

`CheckSignedRollback` offers the recorded previous release when a pinned
publisher key authenticates manifests for the installed and previous revisions.
The check leaves the installation and transaction store untouched. After the
player confirms the offered revision, `ApplySignedRollback` re-verifies both
manifests and checks the live tree and backup again under the transaction locks.
The transaction preserves player files outside the managed release entries.
If an operation was interrupted, recover it before offering rollback again.

Generate `ROLLBACK-MANIFEST` from a pure staged application directory that
contains its final installation modes. Its title and revision come from the
staged `sce_sys/param.json`, and it covers each managed entry's contents and
modes. Sign it with OpenSSL 3 and keep the manifest and its detached signature
outside that directory.

```sh
python3 -B tools/ci/make-rollback-manifest.py /path/to/staged/PPSA99008 > ROLLBACK-MANIFEST
openssl pkeyutl -sign -rawin -inkey /path/to/release-key.pem \
    -in ROLLBACK-MANIFEST -out ROLLBACK-MANIFEST.sig
```

These receipts authenticate rollback content. Use the existing signed
`SHA256SUMS` to authenticate the release ZIP. Run
`python3 -B tools/check-release-transaction.py` for interruption tests and
`python3 -B tools/check-signed-release-rollback.py` for the signed selection
and restore checks. The console update and rollback controls still need
integration and hardware verification.

## Apps

For Nightshade's Apps (`headless/apps.h`), which install and update other apps from their own
GitHub releases, the kit has three more things. `github_release_asset_check` finds a release's
file by its name (`PPSA99003.zip`), whatever the tag, with its SHA-256 from the release's
`SHA256SUMS` or else from GitHub's digest of the file, refusing it with neither or when the two
differ; it asks `releases/latest` the way the app's own check does (`fetch_latest`, taken out of
`github_release_check` as it was), but follows a renamed repository's redirect only to the same
owner (`GITHUB_RELEASE_OWNER_CHANGED` otherwise). `self_update.c` sends an offer with `beside` set as an
`install` request (`self_update_protocol.h`), goes on to the helper's go-ahead by itself once it
is staged and ends in `SELF_UPDATE_INSTALLED`; an offer without it is the kit's update, as
before. And `self_update_ps5.c` sends any payload from the app's folder
(`self_update_open_payload`), the launch payload as well as the helper, with a shorter wait for its
answer when asked (`self_update_channel_timeout`), and `console_download` keeps the address it
follows per call instead of in one static buffer, since downloads can now run at once.
