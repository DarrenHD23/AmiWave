#!/usr/bin/env python3
"""
AmiWave - Aminet readmes, one for each archive (aminet/AmiWave-<build>.readme)

Aminet's rules (wiki.aminet.net): Short:, Uploader:, Type: and
Architecture: are required; Short: is the first line and at most 40
characters; lines at most 78 characters, LF only; the readme's base name is
the archive's, same case; file names at most 30 characters.

Run from the top drawer: python3 tools/mkaminet.py
"""
import os, re

AUTHOR = "Darren Eveland"
UPLOADER = "darrenhd@gmail.com"
VERSION = re.search(r'AW_VERSION\s+"([^"]+)"', open("src/awversion.h").read()).group(1)
TYPE = "mus/play"
URL = "https://github.com/DarrenHD23/AmiWave"

BUILDS = {
    "classic": dict(
        short="Internet radio and MP3 player",
        arch="m68k-amigaos >= 3.0.0; ppc-warpup",
        requires="68020+, AHI; TCP/IP stack for radio; AmiSSL 5 for https",
        intro="for classic Amigas: AmigaOS 3.x on a 68020 to 68060.",
        extra=[
            "This archive also has:",
            "- AmiWave.ppc: MP3 decoding and drawing on a PowerPC card",
            "  (CyberStorm PPC, Blizzard PPC) under WarpOS.",
            "- AmiWave.dsp: the spectrum analyser on the AA3000+'s DSP3210.",
            "- AmiWaveMP3.dsp: MP3 decoding shared between the 68k and the",
            "  AA3000+'s DSP3210 (the DSP does the synthesis).",
            "- AmiWaveMP3h.dsp: the same at half the sample rate, with the",
            "  IMDCT on the DSP too (Settings: DSP3210 half quality).",
            "- AmiWave.arm: drawing on the ZZ9000's ARM (firmware 3).",
            "- DSP Monitor, ARM Monitor and PPC Monitor: load meters for the",
            "  DSP, the ZZ9000's ARM and the PowerPC card.",
            "- FPGA Temp Monitor: the temperatures of the Z3660's FPGA and 68060.",
            "- ALoadColour: Executive's ALoad (MUI) with its graph in colours.",
            "- MHITest: checks an MHI hardware decoder driver.",
            "- MemSpeed: times CPU and DSP3210 access to each kind of RAM.",
            "- DSP, PPC, ARM and 68k Fractal: 31 fractals in a window",
            "  that move to the beat of the music, worked out by the AA3000+'s",
            "  DSP3210, a PowerPC card, the ZZ9000's ARM or the 68k.",
            "- DSP Galaxy: galaxies that collide, rings and star clusters: up to",
            "  1900 stars, their gravity worked out by the AA3000+'s DSP3210.",
            "- DSPTest: checks the DSP3210's MP3 decoding against the 68k's.",
        ]),
    "vampire": dict(
        short="Internet radio and MP3 player (68080)",
        arch="m68k-amigaos >= 3.0.0",
        requires="Apollo Vampire (68080), AHI; TCP/IP for radio",
        intro="built for the Apollo Vampire: 68080 code with a 64-bit\n"
              "multiply MP3 decoder.",
        extra=[]),
    "emu68": dict(
        short="Internet radio and MP3 player (Emu68)",
        arch="m68k-amigaos >= 3.0.0",
        requires="Emu68 (PiStorm etc.), AHI; TCP/IP for radio",
        intro="built for Emu68 on a Raspberry Pi (PiStorm and others): 68040\n"
              "code with the 64-bit multiply decoder, which Emu68 translates\n"
              "into single ARM instructions.",
        extra=[]),
    "os4": dict(
        short="Internet radio and MP3 player",
        arch="ppc-amigaos >= 4.1.0",
        requires="AHI; TCP/IP stack for radio; AmiSSL 5 for https",
        intro="for AmigaOS 4.1, native PowerPC.",
        extra=["This archive also has PPC Monitor: a load meter showing",
               "AmiWave's decoding and drawing on the PowerPC; and PPC Fractal:",
               "31 fractals in a window that move to the beat of the music."]),
    "morphos": dict(
        short="Internet radio and MP3 player",
        arch="ppc-morphos >= 3.0.0",
        requires="AHI; TCP/IP for radio; MorphOS 3.20 for https",
        intro="for MorphOS 3.x, native PowerPC. https:// streams need\n"
              "MorphOS 3.20 or newer (openssl4.library).",
        extra=["This archive also has PPC Monitor: a load meter showing",
               "AmiWave's decoding and drawing on the PowerPC; and PPC Fractal:",
               "31 fractals in a window that move to the beat of the music."]),
    "aros": dict(
        short="Internet radio and MP3 player",
        arch="x86_64-aros",
        requires="AROS x86-64 (ABIv11), AHI; TCP/IP for radio",
        intro="for AROS x86-64 (ABIv11).",
        extra=[]),
}

COMMON = """\
Features
--------
- Internet radio: Shoutcast / Icecast MP3 streams over http:// (and
  https:// where the system has SSL), with the live artist and title from
  the stream, redirects and .pls / .m3u station files.
- A station list from the free radio-browser.info directory: top
  stations, genres and a search; double-click to play, F for favourite.
- Local MP3 files with a seek bar, and a playlist window.
- Favourites, kept between runs.
- A big LED-wall spectrum analyser (three modes) and 18 more visualiser
  styles, in four colour themes.
- Smooth true-colour graphics on RTG screens, or classic pens on
  AGA / ECS.
- MHI hardware decoders (for example the Z3660 and ZZ9000 drivers).
- On 68k Amigas, mpega.library as a decoder for local files, if it is
  installed in LIBS: (AmiWave falls back to its own decoder if not).
- Winamp 2.x skins on RTG screens (player, equaliser and playlist, at 1x
  or 2x), with six skins included: Modern, Graphite, Classic Amiga, Dark, LCD,
  Neon.
- Volume, mute, a 10-band graphic equaliser, shuffle and repeat.
- Also for Windows and macOS: see the web page below.

Requirements
------------
- AHI with a working sound mode.
- A TCP/IP stack for radio (Roadshow, AmiTCP, Miami, or the system's
  own). Local files play without one.
- A screen with 64 or more colours looks best; RTG is ideal.

Installation
------------
Unpack the archive anywhere and double-click AmiWave. It keeps its
playlist, favourites and settings next to the program.

Controls
--------
Space play / pause      B, N  previous / next     F  favourite
M  next visualiser      T     colour theme        P  playlist window
R  radio stations       Up/Down, + -  volume      Esc  quit
Hold the right mouse button over the window for the menus.

Winamp skins
------------
Hundreds of Winamp 2.x skins can be downloaded from the Winamp Skin
Museum: https://skins.webamp.org/ - copy the .wsz file into AmiWave's
skins drawer and pick it from Settings > Winamp skin.

Credits
-------
ARM (ZZ9000) support with assistance from Dimitris Panokostas.
Thanks to Wrangler, Andreas Barth and Michael Henke for MHImdev and
DSP3210mpeg.device. DSP3210 support uses the drivers by Thomas
Winischhofer.

Support
-------
Program author: Darren Eveland. For support, email darrenhd@gmail.com.
Suggestions and bug reports are welcome.
If you like AmiWave and want to encourage its continued development, a
small donation through PayPal to darrenhd@gmail.com is much appreciated.

Environment variables
---------------------
None are needed. Set one with setenv, and copy it to ENVARC: to keep it.
AmiWave/Debug   any value: AmiWave prints each step of its start in the
                Shell (for when it won't start)
AmiWave/MHIBuf  68k: MHI buffer size in KB, 4-64 (normally 16; 32 for
                mhiz3660), if a driver clicks or runs dry
AmiWave/DSPRAM  classic: where the 68k + DSP3210 decoder's buffers go:
                chip (compatible), board (the A3000's motherboard RAM) or
                card (the accelerator's RAM). Not set: Chip RAM when
                DSPCOMPAT is set, else the motherboard's RAM
AmiWave/DSPIMDCT  classic: on or off, whether the DSP does the IMDCT too
                (normally only at half quality)
MHIMDEV         read by mhimdev.library, e.g. "dsp3210mpeg.device 0"

Licence
-------
GPL-2.0-or-later (it includes libmad). Source and the full manual:
""" + URL + """

History
-------
1.4   Z3660: the sound no longer stops after a while (radio above all):
      AmiWave frees the card's stuck interrupt within a tenth of a second.
      The card's network is woken when it stands still, and a stream that
      runs dry with MHI pauses (no more half second over and over).
      Radio reconnects with every decoder.
      All systems: AmiWave never waits for ever on AHI; it takes its
      buffers back and opens AHI afresh. "Sound gaps" and "AHI restarts"
      figures.
      AA3000+ DSP3210: half quality mode (22 kHz) with the IMDCT on the DSP
      too; the DSP's buffers in Chip RAM, motherboard RAM or accelerator RAM
      (ENV:AmiWave/DSPRAM, otherwise as DSPCOMPAT says); the DSP's on-chip
      code no longer writes to host memory itself, which could upset the
      A3000's SCSI with an accelerator; no crash on a 68060 with the buffers
      in the A3000's RAM; if the DSP stops or won't start, the 68k decodes
      on. New tool: DSPTest.
      New: DSP Fractal (AA3000+), PPC Fractal (WarpOS, OS4, MorphOS), ARM
      Fractal (ZZ9000) and 68k Fractal: 31 fractals that move to the beat
      of the music; zoom and move them with the mouse.
      New: DSP Galaxy (AA3000+): stars that pull on each other, worked out
      by the DSP3210; throw in your own with the mouse.
      New: ALoadColour, Executive's ALoad (MUI) with its graph in colours.
      dsp3210mpeg.device (mhimdev): load figures, restarted when it stops,
      Settings > Paula sound to AHI plays its sound through AHI.
      Settings > Sound straight to Paula: no AHI, less CPU (22 kHz in a
      15 kHz screen mode, the full rate in a 31 kHz one).
      New: PPC Monitor (classic, OS4, MorphOS) and FPGA Temp Monitor (Z3660
      FPGA and 68060 temperatures). DSP and ARM Monitor: resizable, colour
      graphs that fit their scale.
      Settings > Show log window, Environment variables, Window > Snapshot
      windows. 68k: player crashes go to T:AmiWave.log.
      Shuffle and repeat buttons. Less 68k time for the visualiser on the
      classic and Vampire builds, and with MHI.
      New versions for Windows and macOS.
1.3   AmigaOS 4 starts again (the program was built without a table its
      loader needs). The PowerPC decoder works with SonnetLibrary (Sonnet
      PCI cards); the 68k draws there. "PPC decode n.n%" shows the
      PowerPC's real share, also on AmigaOS 4 and MorphOS. MHI: no clicks
      with mhiz3660, a steady clock, smoother 68k load, MHIBuf setting. The
      equaliser can't clip, and MHI plays as loud as the 68k with it. AHI
      is let go when stopped or paused. All 18 visualiser styles in skins.
      Smaller seek knob and title text. Says why when it can't start.
      About 25% smaller program (packed fonts, one Layer III decoder).
      Radio: steadier streams (the network read ~10 times a second, more
      sound queued), reconnects by itself after a stall, Network receive
      window setting, "Stream buffer n KB" figure. Radio window:
      resizable, opens beside the main window, Recent searches drop-down,
      Copy link.
      The playlist window can be resized.
      Long titles slide along (fast machines) or show their end (68k);
      Settings > Move long titles turns it off.
      Settings > Figures under the buttons: Off, or every 1-10 seconds.
      Winamp skins show with either Graphics setting, smoothed at
      1.5x and double size.
      Smoother window with the 68k decoders (decoding spread out, the
      visualiser timed by the clock) and steadier 68k load with MHI.
      Cyrillic titles and artists in the main window; Latin spelling for
      Cyrillic and Greek elsewhere.
      Archives without directory entries.
1.2   Winamp 2.x skins (.wsz) for the main window, with the equaliser and
      the playlist, at 1x, 1.5x or 2x, and a status line with the decoder's
      figures; six skins of AmiWave's own (Modern, Graphite, Classic Amiga,
      Dark, LCD, Neon). New skins show up without a restart. A 10-band
      graphic equaliser for the 68k decoders and MHI drivers. Shuffle and
      repeat.
1.1   Faster MP3 decoding: less work on silent bands everywhere, and on the
      classic build libmad's busiest parts in 68060 assembly (same output),
      about a third less 68k time per frame. New decoders on 68k Amigas: 68k +
      DSP3210 on the AA3000+ (the DSP does the synthesis and writes straight
      into AHI's buffers) and mpega.library for local files. Much faster
      visualisers: every style draws with less work, the LED wall caches its
      cells and peak caps, and only what changes below the visualiser is
      redrawn. On RTG screens the volume shows under its slider, "Paused" over
      the visualiser, the decoder figures (MHI with the driver's name) at the
      top right and the frame rate on the status line. A steadier song clock.
      The AmiWave-style window has no title bar and an AmigaOS-style close
      gadget. AmigaOS 4: the window now updates with compositing on. Fixes for
      memory damage (recoverable alerts) when switching decoders or resizing
      the window. MemSpeed tool.
1.01  Colour icons (PNG on AmigaOS 4, MorphOS and AROS, GlowIcons on
      OS 3.x); https:// on MorphOS 3.20; faster drawing on Picasso96
      screens; MHI driver and radio window fixes; version strings in
      every program.
1.0   First release.
"""


def readme(name, b):
    lines = [
        "Short:        " + b["short"],
        "Author:       " + AUTHOR,
        "Uploader:     " + UPLOADER,
        "Type:         " + TYPE,
        "Version:      " + VERSION,
        "Architecture: " + b["arch"],
        "Requires:     " + b["requires"],
        "",
        "AmiWave is a streaming radio and MP3 player. This archive is " ,
    ]
    text = "\n".join(lines).rstrip() + "\n" + b["intro"] + "\n\n"
    if b["extra"]:
        text += "\n".join(b["extra"]) + "\n\n"
    text += COMMON
    # Aminet's rules
    assert len(b["short"]) <= 40, b["short"]
    for ln in text.split("\n"):
        assert len(ln) <= 78, (name, ln)
    assert len(name) <= 30
    return text


os.makedirs("aminet", exist_ok=True)
for t, b in BUILDS.items():
    name = "AmiWave-%s.readme" % t
    with open(os.path.join("aminet", name), "w", newline="\n") as f:
        f.write(readme(name, b))
    print(name)
