# AmiWave

A streaming radio and MP3 player for **AmigaOS 3.2** (works on 3.0/3.1 too),
with a big LED-wall spectrum analyser in the style of the Battery Buddy music
widget.

![AmiWave main window (mock-up)](docs/preview.png)

## Features

- **Internet radio**: Shoutcast / Icecast `http://` MP3 streams, with live
  "Artist - Title" from the stream's metadata, redirects, and `.pls` / `.m3u`
  stream links.
- **Local MP3 files**: MPEG 1/2 layer I, II and III, read with ID3v1/v2 titles.
- **Playlist**: add files (multi-select) and stream URLs, reorder, remove,
  load and save `.m3u` / `.pls`. Saved automatically between runs.
- **Favourites**: tap the star to keep the current station or track.
- **Visualiser**: LED spectrum with falling peak caps, mirror mode and
  oscilloscope mode, four colour themes (Sunset, Ocean, Fire, Amiga).
- Borderless window: drag it anywhere, resize it from the bottom-right grip.
- MP3 decoding runs in its own process and uses fixed-point maths
  (libmad), so no FPU is needed.
- **PowerPC decoding** on CyberStorm PPC / Blizzard PPC under **WarpOS**:
  keep `AmiWave.ppc` next to AmiWave and the MP3 decoding moves to the
  PowerPC automatically, leaving the 68k free for networking and the display.

## Requirements

- AmigaOS 3.0 or later, 68020 or better. A 68040 / 68060, PiStorm or Vampire
  is recommended for 128 kbit/s MP3 and up; a 68030 will manage lower bitrates.
- **AHI** installed (`ahi.device`) with a working sound mode.
- A **TCP/IP stack** for radio (Roadshow, which comes with OS 3.2, AmiTCP or
  Miami). Local files work without one.
- A screen with 64 or more colours looks best (256 colours or RTG ideal).

For PowerPC decoding: WarpOS (`powerpc.library` 14 or newer). PowerUP-only
systems use the 68k decoder.

Only plain `http://` streams are supported; most stations offer one. HTTPS,
AAC and Ogg streams are not supported.

## Controls

| Button / key | Action |
| --- | --- |
| ⏮ / `B` / ← | Previous (or restart the current track) |
| ⏯ / Space | Play / pause (stop for live radio) |
| ⏭ / `N` / → | Next |
| ★ / `F` | Add or remove the current item from favourites |
| Bars / `M` | Visualiser mode: spectrum, mirror, scope |
| Dots / `T` | Colour theme |
| ♪ / `P` | Open the playlist window |
| ↑ ↓ / `+` `-` | Volume |
| `D` | Decoder: Auto (PowerPC when WarpOS is there), 68k, PowerPC. Takes effect from the next track |
| ✕ / Esc | Quit |

You can also start it from the Shell with files: `AmiWave Music:song.mp3`,
or select MP3 icons and double-click AmiWave.

## Files it keeps (next to the program)

- `AmiWave.m3u` – your playlist
- `AmiWave-Favorites.m3u` – favourites
- `AmiWave.prefs` – theme, mode, volume, window position and size

## Building

**Download:** the newest build is always at
[Releases → latest-build](https://github.com/DarrenHD23/AmiWave/releases/tag/latest-build).

GitHub Actions builds every push with the
[`amigadev/crosstools:m68k-amigaos`](https://hub.docker.com/r/amigadev/crosstools)
image; download `AmiWave.lha` from the run's artifacts, or from Releases for
tags starting with `v`. Locally, with the m68k-amigaos GCC in your path:

    make        # AmiWave
    make ppc    # AmiWave.ppc (needs powerpc-linux-gnu-gcc)
    make dist   # AmiWave.lha and AmiWave.zip

The PowerPC module is a position-independent blob built with an ordinary
PowerPC GCC (`ppc/`), loaded and relocated by AmiWave itself and called with
`powerpc.library/RunPPC`. CI runs it in qemu and checks its output against
desktop libmad before packaging.

## Licence

AmiWave is GPL-2.0-or-later, because it includes
[libmad](https://www.underbit.com/products/mad/) (GPL-2.0-or-later) in `libmad/`.
