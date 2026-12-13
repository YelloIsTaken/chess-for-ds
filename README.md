# ChessDS

Chess for the Nintendo DS and DSi, with online play on [lichess.org](https://lichess.org).

- **Play vs Computer**: built-in engine with 8 levels and a small opening book. Hints, undo, flip.
- **Two Players**: pass-and-play on one console, with optional auto-flip.
- **lichess.org** (needs WiFi and an API token):
  - Quick pairing (rapid, classical, correspondence; blitz if lichess allows it)
  - Challenge a friend, accept or decline incoming challenges
  - Resume ongoing games, including correspondence
  - Daily puzzle and puzzle training
- Touch controls (tap a piece, then its destination) or D-pad + A/B.

On a **DSi or 3DS** the ROM runs in DSi mode, which gives **WPA2 WiFi** and a 134 MHz CPU.
On an original **DS / DS Lite** everything works offline. Online play there only works
on open or WEP networks, because the original DS WiFi hardware can't do WPA.

## Setup

1. Copy `chessds.nds` to your SD card. Run it from TWiLight Menu++, Unlaunch or hiyaCFW
   on DSi, or from a flashcart.
2. Copy the `sdcard/chessds` folder to the root of the SD card, so you have
   `sd:/chessds/config.ini`.
3. Create a lichess token at <https://lichess.org/account/oauth/token> with the scopes
   `board:play`, `challenge:read`, `challenge:write`, `puzzle:read` and `puzzle:write`. Put it in
   `config.ini`:
   ```ini
   token=lip_xxxxxxxxxxxxxxxx
   ```
4. WiFi: by default ChessDS uses the connections saved in the console's settings. On DSi,
   WPA2 networks go in the "Advanced setup" slots 4–6. Or set them in `config.ini`:
   ```ini
   ssid=MyNetwork
   password=my wifi password
   ```

HTTPS certificates are checked against the console clock. If yours is wrong, either fix
it in System Settings or set `ignore_cert_dates=1`. The certificate chain and hostname
are still verified either way. Extra root certificates can be added in
`sd:/chessds/cacert.pem`.

## How the lichess connection works

The DSi connects straight to `lichess.org` over HTTPS; no proxy or PC is involved. TLS 1.2
comes from a bundled copy of Mbed TLS 3.6 (`third_party/mbedtls`), configured in
`source/net/mbedtls_config_ds.h`. The trusted root CAs are embedded in
`source/net/certs.c`.

- Normal API calls (moves, accepting challenges...) share one keep-alive connection, so
  only the first one pays for a full handshake. TLS session tickets make reconnects fast.
- The event stream (`/api/stream/event`), the game stream and seeks are long-lived ndjson
  streams. Each runs in its own cooperative thread (BlocksDS `cothread`) with its own
  connection, so the UI stays responsive.
- The DS has no hardware random number generator. Entropy comes from hashing timer jitter,
  touchscreen ADC noise, input timing and the RTC (`source/platform.c`).

Expect a pause of a second or two the first time a connection is set up, while the
console does the TLS key exchange.

## Building

You need [BlocksDS](https://blocksds.skylyrac.net). The easiest route is Docker:

```sh
./build.sh            # runs make inside the skylyrac/blocksds image -> chessds.nds
```

With BlocksDS installed locally, just run `make`. GitHub Actions builds the ROM on every
push (see `.github/workflows/build.yml`) and uploads it as an artifact.

Host-side unit tests for the rules (perft), engine, JSON and HTTP code:

```sh
make -C tests
```

## Source layout

| Path | What |
|------|------|
| `source/chess/` | Rules, move generation, FEN/SAN/UCI (`chess.c`), engine (`engine.c`) |
| `source/gfx/` | Double-buffered 16-bit bitmap drawing; generated piece and font bitmaps |
| `source/ui/` | Menus, dialogs, keyboard, board view, top-screen info panel |
| `source/net/` | WiFi + TLS connections, HTTP/1.1 client, JSON tokenizer, root certs |
| `source/lichess/` | lichess Board API client and stream threads |
| `source/modes/` | Screens: vs CPU, two players, lichess menus, online game, puzzles |
| `tools/gen_assets.py` | Regenerates `source/gfx/assets.c` from the DejaVu fonts |

## Credits

- Piece sprites are original designs drawn by `tools/gen_assets.py`; font glyphs are rendered from the DejaVu fonts (`LICENSE-DejaVu.txt`).
- Mbed TLS is Apache-2.0 licensed (`third_party/mbedtls/LICENSE`).
- Built with BlocksDS, DSWiFi and lwIP.
