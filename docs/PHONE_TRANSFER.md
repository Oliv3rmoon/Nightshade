# Browser transfer

Nightshade receives a game into one registered game folder at a time. The
browser checks the file's SHA-256 in 1 MiB chunks. Nightshade keeps the partial
upload out of the library and publishes it after verifying the size and checksum.
An existing destination with the same name keeps its contents. A repeat of the
same transfer can resume across loss of Wi-Fi or a receiver restart.

## Launcher setup

Put `phone-transfer.json` in `/data/prosperoeden/config/` and reopen Nightshade.
Give it the console's IPv4 address, the hostname on a certificate your phone or
computer trusts, and an available port. Put the public certificate in
`phone-transfer.crt` and its private key in `phone-transfer.key` in the same
config folder.

```json
{
  "address": "192.168.1.42",
  "hostname": "ps5.example.test",
  "port": 9443
}
```

Your phone or computer must resolve that hostname to the console's address.
Open the system picker, enter **Game folders** for the target system, select
a registered folder (or highlight **Find games** to use the default), and press
**Triangle / Phone transfer**. The QR code pairs the browser with that transfer
session. Keep the pairing screen open during a transfer. **Circle** closes the
receiver. The app starts a new pairing session each time.

For a PlayStation Vita homebrew package, select **PS Vita** and send the
`.vpk`. The uploaded package can appear in the Nightshade library. Vita
playback on PS5 is still in development.

If a transfer is interrupted, open the latest pairing link, select the same file
again, and choose **Send game**. Nightshade keeps accepted bytes in that
destination's `.nightshade-upload` folder. Choose a filesystem with hard-link
support so the receiver can publish a verified file without replacing an
existing game. Partial data stays staged if the filesystem refuses publication.

## Downloads

The paired browser offers recent gameplay screenshots for the active profile
when a classic session or a locally installed Switch game has saved one.
Screenshots download as 320×180 BMP
files. The optional run log lists the stages Nightshade recorded during the
current run. The list reflects what was available when the pairing screen opened.

Keep the pairing link with the browser you intend to use. Each browser that
pairs over the trusted HTTPS connection can send a game and download the listed
files while the pairing screen is open.

For a supported classic game, open its details and choose **Export a copy**.
Pair from that screen to download the current saved player's last verified
battery snapshot as `nightshade-save.nsbackup`. The backup includes the ordinary
Nightshade snapshot index and its save members, up to 32 MiB. Closing the pairing
screen closes the session.

## Import a classic save

Open the same game's details and press **Square / Import**. Check the selected
game and profile on the pairing screen, then open its HTTPS link and send a
`.nsbackup` file. Nightshade verifies the file for that exact game, ROM content,
and saved profile. The browser finishes when Nightshade has verified the backup.

On Nightshade, press **Cross** to review the import and press **Cross** again to
replace the current battery save. Nightshade keeps the previous save as a local
recovery snapshot when one exists. Press **Circle** before confirming to discard
the pending backup. The import does not start the game.

The host checks cover paired HTTPS, file validation, local confirmation and
recovery. Console verification is pending.

## Host verification

The standalone host receiver uses the same C++ service, upload store, and
browser files as the launcher. Build it from the repo root with a C++20 compiler,
OpenSSL, the pinned cpp-httplib v0.46.0 header, and nlohmann/json.

```sh
cc -std=c11 -c headless/update_check/self_update_sha256.c -o /tmp/nightshade-phone-sha.o
c++ -std=c++20 -pthread -DCPPHTTPLIB_OPENSSL_SUPPORT \\
  -Iheadless -isystem "$HTTPLIB_INCLUDE" -isystem "$JSON_INCLUDE" \\
  $(pkg-config --cflags openssl) tools/phone-transfer-host.cpp \\
  headless/remote/phone_server.cpp headless/remote/phone_store.cpp \\
  /tmp/nightshade-phone-sha.o $(pkg-config --libs openssl) -o /tmp/phone-transfer-host
python3 -B tools/check-phone-transfer.py /tmp/phone-transfer-host
```

To check delivery into a Vita game folder, add
`--vita-vpk build/vita-diagnostic/ripple-lights.vpk` to the verification command.
See the [Vita homebrew assessment](BUILDING.md#playstation-vita-homebrew)
for the fixture build.

Use an empty, existing test game folder for a manual browser check. Port `0`
selects an available port and the receiver prints the transfer link.

```sh
/tmp/phone-transfer-host nes /path/to/test-games headless/prosperoeden/ui/phone 127.0.0.1 0
```
