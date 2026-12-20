# Chess for the M5Stack Tab5

[![License: MITNC-1.0](https://img.shields.io/badge/License-MITNC--1.0-red.svg)](LICENSE)

Touch-screen chess for the Tab5 (ESP32-P4), built on M5Unified/M5GFX 0.3.0+
so it works with the Tab5's newer ST7121 display panel.

- **Play the Tab5** as White or Black, at Easy, Medium or Hard, or **two players** on one Tab5.
- **Saves as you play.** The game is written to flash after every move, so it
  picks up exactly where you left off after a restart, a power-off, or a trip back to the Launcher.
- Tap a piece to see where it can go (dots; rings for captures), tap a square to move.
- Full rules: castling, en passant, promotion (you choose the piece), check,
  checkmate, stalemate, 50-move rule, threefold repetition, not enough material.
- Undo (takes back your move and the Tab5's reply), Flip board, Hint, move list, captured pieces.
- Works with the [M5Launcher](https://github.com/bmorcelli/Launcher): the
  Launcher button goes back to it, and power-on still shows the Launcher first.

## Install

Through the M5Launcher: copy `build/chess_tab5.bin` to the SD card and install it from the Launcher.

Standalone (replaces whatever is on the Tab5):

    python -m esptool --chip esp32p4 -b 460800 write_flash 0x2000 build\bootloader\bootloader.bin 0x8000 build\partition_table\partition-table.bin 0x10000 build\chess_tab5.bin

## Build

ESP-IDF v5.5.x on Windows: `.\build.ps1` (same setup as Signal Finder). Output: `build\chess_tab5.bin`.

## Files

- `main/chess.*` - rules and move generation
- `main/ai.*` - the Tab5's player (alpha-beta search, runs on its own core)
- `main/save.*` - the game record and saving it to flash (NVS namespace `chess5`)
- `main/ui.*` - drawing and touch
- `main/main.cpp` - start-up and Launcher hand-over

## License

[MITNC-1.0](LICENSE) (`LicenseRef-MITNC-1.0`) — permissive MIT-style terms for everyone except Anthropic, PBC. See [LICENSE](LICENSE).
