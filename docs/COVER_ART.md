# Cover artwork

Manual artwork is available for local games, including systems with planned
engines and Switch games with missing title metadata.

1. Select a game in **Library**, press **Options**, then choose **Cover art**.
2. Open **Game folder**, **USB 0**, **USB 1**, **Nightshade data**, or **All folders**.
3. Select a PNG, JPEG or TGA image and press **Cross** to preview it.
4. Press **Triangle / Use image** to save the preview for that game.

**Circle** leaves an unapplied preview unchanged. During a save, it requests
cancellation; the result message confirms whether the operation cancelled or had
already committed. **L1** returns to locations and **R1** refreshes the folder.
**Square / Automatic** asks for a second press before restoring the extracted or
sidecar cover. The original image is never moved, overwritten or deleted.

Images may be up to 16 MiB encoded, 16 megapixels, and 8192 pixels per side.
The full picture fits into a 512-pixel square with transparent padding and preserved
proportions. Large images are reduced before import. PNG, JPEG and TGA sidecars
also use the bounded decoder when displayed automatically.

The saved copy stays under `/data/prosperoeden/covers/manual/`, separate from
automatically extracted covers. It remains usable after the source USB drive is
removed. Scans do not overwrite the selection. Per-game identities use the stable
system/root/relative-path key, or the existing Switch relative filename. Moving a
configured game root while keeping its root ID preserves the choice. Changing a
game's relative filename gives it a new identity. Artwork is shared by profiles.

Image files use immutable names derived from the game identity and image content.
A small JSON selector is replaced atomically only after the image is saved. Failed
writes keep the previous selection. Invalid saved selectors are preserved with an
error instead of silently overwritten. A missing saved image falls back to automatic
art; choosing the image again repairs that missing copy. If automatic art is also
missing, the normal placeholder appears.

Folder browsing visits at most 2048 entries per pass and shows at most 256 folders
and images. A limit message asks for a smaller folder. Reconnect an unavailable USB
drive and refresh to try again. Only regular image files are imported; symlinks and
non-image files are not cover choices. Remote games must first be downloaded.

Validation: `JSON_INCLUDE=/path/to/json SYSTEMS_SANITIZE=1 python3 tools/check-cover-art.py`
checks the real decoder/store. The launcher preview exercises the controller flow
and renders its screens. Host renders and a successful native package build do not
establish physical PS5 gameplay or storage-device qualification.

## Artwork from an HTTPS provider

Automatic downloads are off by default. To enable them, put the provider's
HTTPS origin on one line in
`/data/prosperoeden/config/cover-service.txt`, then reopen Nightshade.
For example, `https://covers.example.org` selects that provider. Remove the
file and reopen Nightshade to turn downloads off.

Nightshade uses manual art first, then local artwork extracted from the game or
stored beside it. When a card without artwork is shown, a worker checks the
cache and requests the cover if needed. The cover appears when it is ready.
Launching a game puts its cover first in the queue. Artwork that is ready at
launch also appears during Switch loading or in the classic pause menu.

The provider returns a PNG or JPEG no larger than 4 MiB from one of these paths.

- `/v1/covers/switch/title-id/<16 lowercase hex digits>` uses the title ID read
  from a Switch game.
- `/v1/covers/<system-id>/file-sha256/<64 lowercase hex digits>` uses the exact
  bytes of a single local game file up to 512 MiB. That includes packaged ROMs,
  whose hash depends on their container bytes.

The request contains the system and content identifier. Renaming or moving a
file preserves its provider identity. Multi-file disc sets, folder dumps, and
larger single-file media use local artwork. The provider-specific cache keeps
up to 1,024 entries in `/data/prosperoeden/covers/automatic/`.
