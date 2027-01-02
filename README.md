# AmiWave

A streaming radio and MP3 player for **AmigaOS 3.2** (works on 3.0/3.1 too),
with a big LED-wall spectrum analyser and 18 more visualisers. There are builds for classic 68k Amigas, the Vampire,
Emu68 (PiStorm), AmigaOS 4, MorphOS and AROS, and the same player for Windows and macOS. The Android and
iPhone/iPad versions are [AmiWave Mobile](https://github.com/DarrenHD23/AmiWave-Mobile).

## Which archive?

| Archive | For |
| --- | --- |
| `AmiWave-classic` | AmigaOS 3.x, 68020-68060. Includes the WarpOS PowerPC decoder (CyberStorm / Blizzard PPC), the DSP3210 decoder and visualiser (AA3000+), the monitors and the tools |
| `AmiWave-vampire` | Apollo Vampire (68080). 64-bit multiply MP3 decoder, 060-tuned code |
| `AmiWave-emu68` | Emu68 on a Raspberry Pi (PiStorm etc.). 68040 code with the 64-bit multiply decoder, which Emu68's JIT turns into single ARM instructions |
| `AmiWave-os4` | AmigaOS 4.1 (native PowerPC) |
| `AmiWave-morphos` | MorphOS 3.x (native PowerPC) |
| `AmiWave-aros` | AROS x86-64 (ABIv11) |
| `AmiWave-windows.zip` | Windows 10/11, 64-bit. Unzip anywhere and run `AmiWave.exe` |
| `AmiWave-mac.dmg` / `.zip` | macOS 10.13 or later, Intel and Apple silicon. Not signed by Apple: the first time, Control-click it and choose Open |

Only the classic build has the PPC and DSP options; elsewhere those menu items
are greyed out. Emu68 runs all Amiga programs as translated 68k code; there is
no way for a program to hand its own ARM code to the Pi, so the Emu68 build is
68k code chosen to translate well.

## Windows and macOS

The desktop versions (in `desktop/`, built with SDL2, libcurl and libmad)
share the Amiga version's drawing code, so they look and work the same: the
LED visualisers and the 18 others (50 pictures a second, following the
sound you hear), the four colour themes, the equaliser and its presets,
favourites, the radio-browser.info directory, shuffle and repeat, and
Winamp 2.x skins (the six built-in ones, or your own `.wsz` files in a
`skins` folder next to the program or in its settings folder). Shoutcast
and Icecast streams show the song titles as they change.

- **Menu**: right-click the window.
- **Playlist, radio stations, favourites**: their own window; the note
  button shows and hides it.
- **Adding music**: drop files on the window, or *Open files*.
- **Keys**: Space play/pause, N/B next/previous, Left/Right seek,
  Up/Down volume, V visualiser, C colours, P playlist, R radio, O open,
  U address, F favourite, S shuffle, L repeat.

The Amiga hardware options (DSP3210, PPC, ZZ9000, MHI, Paula redirect)
don't exist there. Android and iPhone/iPad: see
[AmiWave Mobile](https://github.com/DarrenHD23/AmiWave-Mobile).

## What's new in 1.4

**Sound that keeps going**

- **Sound straight to Paula** (68k): the Amiga's own sound chip, without AHI
  and the work its driver gives the 68k (Settings menu)
- **Z3660: the sound no longer stops after a while.** The card's firmware can
  leave its interrupt stuck when sound and network are busy together (radio,
  above all); the sound driver then never gets called again. AmiWave notices
  this while it plays and frees the interrupt within about a tenth of a
  second, so there is a short blip at most. `AHI restarts n` under the
  buttons counts it, and `T:AmiWave.log` has a line for each.
  AmiWave's window watches for it too, so it is also caught while the player
  waits for a radio station or looks up its address.
- **Z3660: radio no longer stands still when the card's network does.** The
  card can lose track of a received packet and then take no more, so a station
  stopped and wouldn't start again. AmiWave notices that nothing moves there
  while it waits, and gets the card going within a second or two (`T:AmiWave.log`
  says so).
- **MHI on the Z3660 and ZZ9000: no half second over and over** when a stream
  runs dry. AmiWave pauses the card, shows "Buffering..." and plays on when
  there is music again.
- **Radio reconnects with every decoder** (MHI, ZZ9000 and PowerPC too, not only
  the 68k), and tries up to 5 times when the first try fails.
- **The log says what a radio stream did**: connecting, playing, errors,
  reconnecting, and how the sound and the network stood when you stopped it.
- **AmiWave never waits for ever on AHI**, on any system: if the sound driver
  stops giving buffers back, AmiWave takes them back and opens AHI afresh. On
  a Z3660, whose driver can hang when it is closed then, the track stops
  with a message instead.
- **`Sound gaps n`** under the buttons counts the times the sound card ran
  out of music.
- **Settings ▸ Show log window**: what goes into `T:AmiWave.log`, and
  AmiWave's own debug lines, live in a window.
- **If the player crashes** (68k builds), AmiWave writes where and why to `T:AmiWave.log`
  and says so, instead of a Software Failure.

**DSP3210 (AA3000+)**

- **Settings ▸ DSP3210 half quality (22 kHz)**: the DSP does the IMDCT as well
  as the synthesis, at half the sample rate, which takes a good part of the
  decoding off the 68k. It needs `AmiWaveMP3h.dsp` next to AmiWave.
- **You choose where the DSP's buffers go**: Chip RAM (compatible), the
  A3000's motherboard RAM or the accelerator's RAM, with
  [`AmiWave/DSPRAM`](#environment-variables). Not set, AmiWave follows
  `DSPCOMPAT`.
- **Follows Thomas Winischhofer's rules for accelerators**: code in the DSP's
  on-chip RAM no longer writes to the Amiga's memory itself, which could
  corrupt transfers on the A3000's own SCSI. Every build is checked for it.
- **No more crash** with the DSP's buffers in the A3000's RAM or Chip RAM on a
  68060 (they were copied with MOVE16, which those can't do).
- **DSP Monitor shows dsp3210mpeg's load** also when `dsp3210.device` isn't in
  memory (dsp3210mpeg drives the DSP without it), and when it is opened after the
  music started, and no longer 100 % or next to nothing by mistake.
- **A DSP that stops or won't start** no longer stops the music: the start is
  tried three times, the message says how far the DSP got, and the 68k decodes
  on from where it was.
- **Less 68k time for MP3 decoding** (classic): the synthesis, the "68k synth"
  figure, is new 68060 code with a quarter of the multiplications saved, and
  gives the same sound, bit for bit. Where both channels carry the same, as in
  much talk radio, it works out only one of them.
- **Less 68k time with 68k + DSP3210**: the 68k decodes in its own memory and only
  sends what the DSP needs. It used to work in Chip RAM, where the DSP reads,
  which took longer than the decoding itself.
- **Half quality keeps the IMDCT on the DSP** also when the DSP was too slow for it
  at full quality before. The log says in which RAM the 68k decodes.
- **The monitors take less 68k time**: DSP Monitor, ARM Monitor, PPC Monitor and
  FPGA Temp Monitor work out one new column a second instead of the whole graph;
  ALoadColour and DSP Galaxy have fewer divisions too.
- **The Fractals draw faster**: their pixel loop is new 68060 code, about twice as
  fast, and the colours are worked out with no divisions. Where there wasn't the
  time before, the picture is now finer or smoother.
- **The DSP is free again when AmiWave gives up on it**: when dsp3210mpeg or
  AmiWave's own DSP decoder doesn't answer and the 68k takes over, DSP Fractal
  and DSP Galaxy no longer say that AmiWave is using the DSP. After three tries
  AmiWave leaves the DSP alone for the next tracks too, until you choose the
  decoder again (or change the driver's settings, or start AmiWave again).
- **DSP3210 half quality works at once**, no longer from the next track. (It is
  for 68k + DSP3210; dsp3210mpeg has its own, `DSP3210MPEG`.)
- **The Fractals have a manual mode**: double click to go in, Shift and click to
  go out; the picture stands still meanwhile.
- **Settings are safe**: they are kept in `ENVARC:AmiWave/`, no longer in
  AmiWave's own drawer, and saved as soon as you change them, so neither an
  update nor a reset loses them.
- **dsp3210mpeg's options work at once**: changing `DSP3210MPEG` or `MHIMDEV` in
  the environment variables window opens the driver again, and AmiWave offers to
  turn on Paula sound to AHI with `HQUAL`, which plays at half speed without it
  on a 15 kHz screen mode.
- **Auto finds the ZZ9000**: with Settings ▸ MP3 decoder ▸ Auto (the default)
  the card's ARM decodes by itself where `aar.library` is installed; see
  [ZZ9000](#zz9000-blitterstudio-firmware-3).
- **ALoadColour**, a new MUI program: Executive's ALoad with its graph in
  colours; see [ALoadColour](#aloadcolour).
- **DSP Galaxy**, a new Workbench program for the AA3000+: galaxies that collide,
  a planet's rings, star clusters. The DSP3210 works out how up to 1900 stars are
  pulled about, and you throw in your own; see [DSP Galaxy](#dsp-galaxy).
- **DSP Fractal**, a new Workbench program: 31 fractals worked out by the DSP
  that move to the beat of the music. With brothers for the
  PowerPC (WarpOS, AmigaOS 4 and MorphOS), the ZZ9000's ARM and any 68k; see [The Fractals](#the-fractals).
- **DSPTest**, a new Shell tool, checks the DSP's work against the 68k's: see
  [Tools](#tools).

**dsp3210mpeg.device (through mhimdev)**

- The same figures as with other decoders show under the buttons:
  `DSP3210mpeg`, `68k spectrum n%`, and `Stream buffer` for radio.
  The Z3660 needs firmware beta 21 or newer for dsp3210mpeg.device.
  If the device doesn't get the DSP going (it then gives no buffer back for
  6 seconds), AmiWave starts the decoder again by itself, up to twice
  ("DSP not answering - starting it again"); a file carries on from where it
  was. The same if it stops mid-track (no buffer back for 5 seconds), up to 5
  times a track.
  With Show timings, `Holds n back n` shows the buffers the driver holds
  and has given back. If the device keeps stopping, the 68k decodes on from
  there.
- **Settings ▸ Sound straight to Paula (no AHI)** (68k builds): AmiWave drives
  the Amiga's own sound chip itself, in 14-bit stereo, without AHI and its
  driver, which saves the 68k their work. It changes at once and is
  remembered. The sound comes out of the Amiga's own sockets, not a sound
  card's. In a 15 kHz screen mode Paula can't play more than 28 kHz (also
  behind most RTG screens), so 44.1 kHz music is played at 22 kHz there, without the
  highest treble; in a 31 kHz mode (Multiscan, DblPAL and the like) it plays
  at the full rate. The line under the buttons says which. It needs 132 KB of
  Chip RAM, and turns the power light's sound filter off while it plays. If
  another program has the sound channels, AHI is used. MHI drivers play the
  sound themselves and are not changed by it.
- **Settings ▸ Paula sound to AHI (DSP3210mpeg)** (68k builds): dsp3210mpeg
  plays its sound itself, through Paula. With this on, AmiWave catches what
  the device's play task sends to audio.device, puts the 14-bit sound back
  together (four channels) into 16-bit stereo and plays it through AHI, so
  it comes out of your sound card - and full-rate (HQUAL) sound isn't held
  back by Paula's limit on a normal screen mode. Other programs' Paula sound
  isn't touched. It starts with the next track; AmiWave remembers it.

**Lighter on the 68k**

- With an MHI driver or dsp3210mpeg, the visualiser's spectrum is worked out
  from the first channel of every other MP3 frame: about a quarter of the
  68k time it took (`68k spectrum` under the buttons).
- In the classic and Vampire builds, the visualiser's FFT runs every other
  picture at 25 a second (the bars carry on from the last one between):
  half the `fft` time. Not when a PowerPC card is decoding or drawing: then
  it runs every picture, as on AmigaOS 4 and MorphOS, which always have the
  full visualisers.

**Monitors and windows**

- **PPC Monitor** (classic, AmigaOS 4 and MorphOS): how busy AmiWave keeps the
  PowerPC.
- **FPGA Temp Monitor** (classic): the temperatures of the Z3660's FPGA and
  its 68060.
- **DSP Monitor and ARM Monitor** can be resized, show a green to red graph
  that fits its scale to the load, and say which job the DSP is doing; DSP
  Monitor shows dsp3210mpeg.device's load too.
- **Settings ▸ Window ▸ Snapshot windows** keeps the places and sizes of
  AmiWave's window, its log window and the DSP, ARM and FPGA monitors (PPC
  Monitor has Snapshot window in its own menu).
- **Settings ▸ Environment variables...**: every ENV: variable AmiWave and the
  DSP and MHI drivers read, in one window, to set, use or save.
- **Shuffle and repeat buttons** at the left of the transport buttons.
- **Winamp skins**: clicking the visualiser turns it on when it is off, and
  off is one step of the round.

**Other systems**

- **AmiWave for Windows and macOS**, with the same look, visualisers, skins and
  radio: see [Windows and macOS](#windows-and-macos). The Android and
  iPhone/iPad versions are [AmiWave Mobile](https://github.com/DarrenHD23/AmiWave-Mobile).

## What's new in 1.3

- **AmigaOS 4 starts again.** The OS4 program was built stripped of a table
  its loader needs, so it ended silently before its first line. It now
  starts from Workbench and the Shell, with GlowIcons and enough stack.
- **Sonnet and other PCI PowerPC cards (SonnetLibrary)**: the PowerPC decoder
  works there. It decodes into the card's own memory and keeps the caches in
  step, and the 68k copies the sound to AHI. The 68k draws the window on
  these cards: reading a picture back over PCI costs more than drawing it.
  CyberStorm PPC and Blizzard PPC (WarpOS) still draw on the PowerPC.
- **`PPC decode n.n%`** under the buttons is the PowerPC's real busy share,
  timed with the PowerPC's own clock (classic build), or the share of the
  CPU spent decoding natively on AmigaOS 4 and MorphOS.
- **MHI**: no more clicks with `mhiz3660` (32 KB buffers that end on MP3
  frame boundaries), a steady song clock, and smoother 68k load (the
  visualiser's spectrum is read a slice at a time, and not at all while the
  visualiser is off). Under the buttons: `68k spectrum %` and, if the
  driver ever runs out of music, `MHI ran dry n`. The buffer size can be set
  with `ENV:AmiWave/MHIBuf`.
- **Equaliser**: the level is turned down by the largest boost, so the curve
  can't clip, and MHI and the 68k decoders now play equally loud with it.
- **AHI is let go** 3 seconds after playing stops, and during a pause of more
  than 2 seconds, so the sound card's driver (and its task) goes quiet too.
- **Skins show all 18 AmiWave visualiser styles** in the skin's display, in
  the skin's colours.
- **Radio streams play steadily**: AmiWave takes in the network about ten
  times a second instead of only when the decoder wants more, so the server
  never has to stop and wait, and radio streams keep about 0.75 s of sound
  queued for AHI (local files keep about 0.37 s), so network and https work
  can't leave the sound card empty. A stream that stalls (12 s without
  data), breaks off or is ended by the server **reconnects by itself**
  ("Reconnecting...", up to 5 times in a row).
- **Settings ▸ Network receive window**: 32 KB (normal), 64 KB or 128 KB,
  how much a radio server may send ahead. Kept in the prefs; used from the
  next station on.
- **Under the buttons**, for radio: `Stream buffer n KB`, how much of the stream
  is waiting in AmiWave's own buffer (up to about 190 KB, some 12 s at
  128 kbit/s), with every decoder; and with the 68k decoders, `MP3 errors n`
  if frames had to be skipped. Up to four lines fit there now.
- **Smoother with the 68k decoders**: the player spreads each buffer's
  decoding over the time the one before it plays, instead of doing it in
  one go, so the window isn't held up; and the visualiser follows the music
  by the clock, so it stays in step at whatever frame rate the window
  manages. With MHI, the visualiser's spectrum is read at about twice the
  speed the music plays, so the 68k load stays steady instead of jumping.
- **Cyrillic**: song titles and artists in Cyrillic (from radio stations'
  metadata or ID3 tags) show in Cyrillic letters in the main window's smooth
  text; the fonts now have the Russian, Ukrainian, Belarusian, Serbian,
  Macedonian and Bulgarian letters. Where the Amiga's own fonts are used
  (title bar, playlist and radio windows, classic graphics, skins), and for
  Greek, the letters are spelled out in Latin ones ("Kino", not "????"), and
  accented Central European letters keep their base letter.
- **The playlist window can be resized** too; the list takes the room.
- **Radio stations window**: it can be resized (the list takes the room),
  opens beside the main window when the screen has space for it (right,
  left, below or above), has a **Recent** drop-down with your last 10
  searches (kept in `AmiWave-Searches.txt`), and a **Copy link** button
  (or **C**) that puts the station's stream address on the clipboard.
- **Look**: a smaller seek-bar knob that clears the buttons, smaller song
  title and artist text, larger "volume" text in small windows, and the
  timings on one line.
- **If AmiWave can't start**, it says why, in the Shell or in a requester.
  For a trace of the start, `setenv AmiWave/Debug 1` before running it.
- **A smaller program**: the classic AmiWave is about 390 KB instead of
  513 KB, with nothing taken out and Cyrillic added. The built-in fonts are stored compressed
  and unpacked when first needed, one Layer III decoder now serves both
  playing and the MHI visualiser, and the parts that aren't speed-critical
  are built for size on the 68k builds. The PowerPC and ARM modules are
  smaller too.
- Under the buttons, an MHI driver is named briefly: `MHI z3660` rather
  than `MHI mhiz3660.library`.
- The LHA archives no longer hold directory entries (Amiga LhA made an empty
  file called AmiWave from them).
- The settings AmiWave reads from environment variables are listed in
  [Environment variables](#environment-variables).

## What's new in 1.2

- **Winamp 2.x skins** (Settings ▸ Winamp skin, RTG screens): the main window
  turns into a classic Winamp player, with its equaliser and playlist below it
  (the EQ and PL buttons show or hide them). Six skins come with AmiWave in
  the `skins` drawer: **Modern** (brushed silver with a blue display),
  **Graphite** (dark metal with blue light), **Classic Amiga** (the
  Workbench 1.3 colours), **Dark**, **LCD** and **Neon**. Copy any Winamp
  2.x skin (`.wsz`, or an unpacked drawer) into `skins` and it shows up in
  the menu straight away. The skin can be drawn at normal size, **1.5x** or
  **2x**. A status
  line along the bottom shows the decoder and its figures.
- **A 10-band graphic equaliser** with a preamp, for the 68k decoder (and
  68k + DSP3210), and for MHI drivers with a 10-band equaliser. Use the
  skin's equaliser, or Settings ▸ Equaliser for the presets.
- **Shuffle and repeat** (the skin's buttons; repeat is on until you turn
  it off).

## What's new in 1.1

- **Faster MP3 decoding.** libmad does less work on silent frequency bands
  on every build, and on the classic build its busiest parts (the IMDCT, alias
  reduction, Huffman decoding) are hand-written 68060 assembly that gives the
  same output as the C, bit for bit. Decoding takes about a third less 68k
  time per frame. The assembly only uses 68020 instructions, so it runs on
  every 68020-68060.
- **68k + DSP3210 decoder** (AA3000+, classic build): the 68k decodes each
  MP3 frame up to the subband samples and the DSP3210 does the polyphase
  synthesis, writing the sound straight into AHI's buffers. Needs
  `AmiWaveMP3.dsp` next to AmiWave.
- **mpega.library decoder** (68k builds), for local files: Stéphane
  Tavenard's assembly MPEG decoder, if it is installed in `LIBS:`. Radio
  streams still use libmad; if the library is missing or refuses a file,
  AmiWave plays it with libmad and says so on the status line.
- **Much faster visualisers**: every style draws with less work (no divides
  per pixel, two colour channels blended at once, faster lines, polygons and
  boxes), the LED wall keeps its lit cells and peak caps ready-made, and below
  the visualiser only the part that changed (seek bar, volume or status text)
  is redrawn and sent to the screen.
- On RTG screens the **volume** ("volume 42%", when it isn't full) shows centred under its
  slider, and **"Paused"** appears in the middle of the visualiser while a
  track is paused.
- **Figures at the top right**: while something plays, the decoder's figures
  (`68k decode`, `68k synth`, `DSP synth`, `mpega decode`, or `MHI` and the
  driver's name) and the DSP visualiser's rate (`DSP 19/s`) sit at the top
  right under the close gadget, whether or not Show timings is on; they may
  reach over the top of the visualiser. The frame rate opens the status line.
- **A steadier song clock**: the time no longer jumps or lags when the sound
  driver hands its buffers back in bursts (MHI drivers especially).
- **AmiWave-style window**: no title bar, an AmigaOS-style close gadget in the
  theme's colours, and a smaller resize grip.
- **Fixes**: memory damage (recoverable alerts) when switching to the DSP or
  mpega decoder, and with some polygons when the window was made small.
- **MemSpeed** (classic archive): times how fast the CPU and the DSP3210 read
  and write each kind of RAM.

![AmiWave main window (mock-up)](docs/preview.png)

![All the visualisers](docs/visualisers.png)

## Features

- **Internet radio**: Shoutcast / Icecast `http://` MP3 streams, with live
  "Artist - Title" from the stream's metadata, redirects, and `.pls` / `.m3u`
  stream links.
- **Local MP3 files**: MPEG 1/2 layer II and III, read with ID3v1/v2 titles.
- **Seek bar** above the status line: click or drag to jump in a local file
  (VBR files use their Xing / VBRI tables, so the time is right). Live radio
  shows the bar greyed out, since a stream can't be skipped.
- **Playlist**: add files (multi-select) and stream URLs, reorder, remove,
  load and save `.m3u` / `.pls`. Saved automatically between runs.
- **Favourites**: tap the star to keep the current station or track.
- **Idle when quiet**: with nothing playing the visualiser falls still and
  stops drawing.
- **Visualisers**: the LED wall (spectrum with falling peak caps, mirror,
  scope) plus 18 visualiser styles: Spectrum bars, Mirror, Glass tubes,
  LED blocks, Mountain, Oscilloscope, Radial burst, Pulse rings, Moving
  circles, Fine analyzer, Classic (peak drop), Bars + reflection, Dot matrix,
  Waterfall, Stereo L / R, VU meters, Ring spectrum and Particles. Four colour
  themes (Sunset, Ocean, Fire, Amiga).
- Large, clear transport buttons.
- **DSP3210 visualiser** on the AA3000+: with Thomas Winischhofer's DSP3210
  drivers installed and `AmiWave.dsp` next to AmiWave, the spectrum analyser's
  FFT runs on the DSP (in its on-chip RAM, exchanging data through Chip RAM as
  Compatibility Mode asks), and `DSP 25/s` under the buttons at the top right
  shows how many results the DSP returned in the last second.
- **Smooth graphics on RTG**: on a 15/16/24/32-bit Picasso96 or CyberGraphX
  screen everything is drawn in true colour with antialiased text, glassy
  see-through buttons and soft gradients (Settings ▸ Smooth graphics, key `G`).
  8-bit and AGA screens use the classic pen-based look.
- **Two window styles** (Settings ▸ Window): the borderless AmiWave widget
  (square, with a raised 3D bevel), or a
  standard Workbench window with title bar, depth, close and size gadgets.
- Borderless window: drag it anywhere, resize it from the bottom-right grip.
- MP3 decoding runs in its own process and uses fixed-point maths
  (libmad), so no FPU is needed. On the classic build its busiest parts are
  68060-tuned assembly.
- **68k + DSP3210 decoding** on the AA3000+: Settings ▸ MP3 decoder ▸
  68k + DSP3210 splits each MP3 frame between the 68k and the DSP3210 (the DSP
  does the synthesis). It needs the DSP to itself, so the visualiser's FFT
  moves to the 68k meanwhile. **Settings ▸ DSP3210 half quality (22 kHz)**
  gives the DSP the IMDCT as well, at half the sample rate, to take more off
  the 68k (`AmiWaveMP3h.dsp`).
  Where the DSP's buffers go is up to you: Chip RAM (compatible), the
  A3000's motherboard RAM or the accelerator's RAM, with
  [`AmiWave/DSPRAM`](#environment-variables). Not set, AmiWave follows
  `DSPCOMPAT`. If the player crashes, `T:AmiWave.log` says where.
- **mpega.library** (68k builds): Settings ▸ MP3 decoder ▸ mpega.library
  plays local files with Stéphane Tavenard's decoder, if it is in `LIBS:`.
- **PowerPC decoding** on CyberStorm PPC / Blizzard PPC under **WarpOS**:
  keep `AmiWave.ppc` next to AmiWave and the MP3 decoding moves to the
  PowerPC automatically, leaving the 68k free for networking and the display.

## Radio stations

**Project ▸ Radio stations...** (or **R**, or *Find radio stations...* in
the playlist window) opens a station list from the free radio-browser.info
directory:

- **Browse**: Top stations, your favourites, or a genre (pop, rock, jazz,
  classical, country, electronic, hip hop, oldies, 80s, chillout, ambient,
  dance, news, talk).
- **Search**: type part of a station's name and press Return or *Find*.
- **Double-click** (or *Play*, or Return) to listen; the station goes into
  the playlist. *Add to playlist* adds it without playing.
- **Favourite on/off** (or **F**) stars it; stars show as `*` in the list,
  and *Your favourites* lists them. They are the same favourites as the
  main window's star.
- **Recent**: a drop-down of your last 10 searches; pick one to search
  again. They are kept in `AmiWave-Searches.txt` next to the program.
- **Copy link** (or **C**) puts the station's stream address on the
  clipboard, to paste into a browser, an editor or another player.

The window can be resized, and opens next to the main window when the screen
has room. While a station plays, `Stream buffer n KB` under the main window's
buttons shows how much of the stream is waiting. If a station stalls or
breaks off, AmiWave reconnects to it by itself.

Only stations AmiWave can play are listed: MP3 streams (https:// needs AmiSSL, or MorphOS 3.20).
The search runs in the background, so the player keeps going meanwhile.

The **playlist window** opens with the ♪ icon at the top right of the main
window, **P**, or Project ▸ Playlist... It can be resized.

## ZZ9000 (BlitterStudio firmware 3)

With the ZZ9000 drivers and firmware from BlitterStudio (zz9000-firmware and
zz9000-drivers):

- **Settings ▸ MP3 decoder ▸ ZZ9000 card (MP3, FLAC, Ogg)**: the card's ARM
  decodes, AmiWave reads the sound back and plays it through AHI (the
  ZZ9000AX), so the visualiser shows the real spectrum. FLAC and Ogg Vorbis
  files and streams play too (firmware with those decoders), with their length
  and seeking in files; FLAC may have up to 24 bits. The status line says
  `ZZ9000`, `ZZ9000 FLAC` or `ZZ9000 Ogg`; if the card can't take an MP3 it
  plays on the 68k and says why. FLAC and Ogg only play on the card.
- **Settings ▸ MP3 decoder ▸ Auto** (the default) uses the card by itself when
  `aar.library` is installed and `zz9k.library` can take streams: first the
  ZZ9000, else a PowerPC with WarpOS, else the 68k. AmiWave looks once, when it
  first plays something, and the log says what it found. Any other choice in
  the menu is kept as it is.
- **Settings ▸ Draw on the ZZ9000** (on by default): the smooth graphics run
  as a native ARM app (`AmiWave.arm`, beside the program) on the card's second
  core, and the card copies the changed parts straight into the screen, so
  nothing crosses the Zorro bus (while another window covers part of what
  changes, the 68k copies it). Needs `aar.library` and `mmu.library` 41+
  (from the ZZ9000 drivers), a Zorro III card and a Picasso96 screen on it.
  The timings line then shows `ARM wait`.
- **https://** gets the card's crypto acceleration when the AmiSSL from the
  ZZ9000 drivers package is installed: AmiWave uses whatever AmiSSL 5 is
  installed, so nothing else is needed.

## Monitors

Small IdleWOS-style windows; start them from Workbench or a Shell, close
the window to quit. DSP Monitor, ARM Monitor and FPGA Temp Monitor come with
the classic archive; PPC Monitor with the classic, OS4 and MorphOS archives:

- **DSPMonitor** (window "DSP Monitor"): how busy the AA3000+'s DSP3210 is
  with AmiWave's MP3 decoding or its visualiser, and which of them it is
  doing; with dsp3210mpeg.device (through mhimdev), its load by the device's
  own counter (approximate), whichever of the two was started first. "No
  figure" means that the device was already in use before AmiWave and DSP
  Monitor started, or is a version that doesn't count. For other programs it can only say "In use by another
  program".
- **ARMMonitor** (window "ARM Monitor"): the load of the ZZ9000's app core, from the CPU time
  `aar.library` reports for every ARM app on the card (AmiWave's renderer
  included).
- **PPCMonitor** (window "PPC Monitor"): how busy AmiWave keeps the PowerPC:
  its MP3 decoding and its drawing, each to a tenth of a percent on the
  bottom line, the two together in the graph. On a CyberStorm or Blizzard
  PPC that is the WarpOS decoder and PPC drawing; on AmigaOS 4 and MorphOS,
  where AmiWave runs on the PowerPC itself, it is AmiWave's own decoding and
  drawing.
- **FPGATempMonitor** (window "FPGA Temp Monitor"): the core temperature of
  the Z3660's FPGA in degrees Celsius, the same figure as in ZTop, taking
  turns every 5 seconds with the lowest and highest since it was started.
  At the bottom, the 68060's temperature
  (ZTop's "060 THERM"; only as good as its calibration in the card's
  settings, `--` when there is no reading). The graph is the FPGA's, from
  20 °C up to 40, 60, 80 or 100 °C, whichever holds it. It doesn't need
  AmiWave or ZTop running.

All of them show the recent past as a graph that fits its scale to what it
shows, and keep their place with Snapshot window (Amiga-S).

## ALoadColour

[Executive](https://aminet.net/package/util/misc/Executive)'s **ALoad** (the
MUI version) with its graph in DSP Monitor's colours instead of black: green at
the bottom, through yellow and orange, to red at the top. In the classic
archive. It needs Executive running (its `SysInfo.library` has the figures)
and MUI 3 or later, but not AmiWave; Executive's own ALoad stays as it is.

- **Load average** or **Current CPU usage**: Settings ▸ Type. As in ALoad, the
  load average's graph has a line at every 1.0 and grows by one when the load
  reaches its top; CPU usage has lines at 25, 50 and 75 %.
- **The CPU usage in figures** (`CPU 12%`) is in white at the bottom, whichever
  of the two the graph shows; Settings ▸ CPU % at the bottom turns it off.
- **Settings** also has Update, Scroll, Scale, Clock (in the title), Stay front
  and MUI settings. **Project ▸ Save settings** keeps them
  (`ENVARC:AmiWave/ALoadColour`); New starts the graph again.
- **The window's place and size** are kept by MUI's own Snapshot, one place for
  each type, so two can run side by side.
- **ALoad's tooltypes** work in its icon, or in a Shell: `UPDATE=`, `SCROLL=`,
  `SCALE=`, `SCALESTEP=`, `CURRENT`, `CLOCK`, `STAYFRONT`, `LABEL=`, `BACKDROP`,
  `NOSIZEGADGET`; they come before the saved settings. `LOAD` is the load
  average when CURRENT was saved, `NOPERCENT` leaves the figures out.
- **Screens**: smooth colours on a 15-bit or deeper RTG screen, twelve steps on
  AGA and 256 colour screens, where pens are free.

## The Fractals

Programs that fill a window on Workbench with moving fractals: all four in the
classic archive, PPCFractal in the AmigaOS 4 and MorphOS ones too. They look and work alike; what differs is who does the sums:

- **DSPFractal** (window "DSP Fractal"): the AA3000+'s DSP3210. The 68k only
  colours the points in. Needs Thomas Winischhofer's DSP3210 drivers and
  `DSPFractal.dsp` in the same drawer.
- **ARMFractal** (window "ARM Fractal"): the ZZ9000's ARM, which draws the
  whole picture as well, so it is the sharpest of them. Needs the ZZ9000
  drivers with `aar.library` (as AmiWave's ARM drawing does), a 15 bit or
  deeper screen on the card, and `ARMFractal.arm` in the same drawer.
- **PPCFractal** (window "PPC Fractal"): the PowerPC, which also draws the
  whole picture. On a classic Amiga with a CyberStorm or Blizzard PPC it needs
  WarpOS (`powerpc.library` 14 or newer) and `PPCFractal.ppc` in the same
  drawer, and the 68k only copies the pictures to the screen. Sonnet cards work
  by SonnetLibrary, but their pictures come over the PCI bus, which takes more
  of the 68k: a small window is best. On AmigaOS 4 and MorphOS the program is
  PowerPC itself and needs nothing else.
- **Fractal68k** (window "68k Fractal"): any Amiga with a 68020 or better. It
  uses the FPU if there is one (the title says so); without, it does the sums
  with integers, which don't reach as far when zooming in.

All need AmigaOS 3.1, and draw in true colour on RTG screens of 15 bits and
more; all but ARMFractal also work on AGA and 256 colour screens, with
the closest colours the screen can give.

**They move to the beat** of what AmiWave plays: the picture jumps closer and
its colours race on each beat, and the bass changes its shape. **Beat** in the
menu sets how much (Gentle, Normal, Wild). Without music they drift along.

**31 fractals**, in the Fractal menu:

- *Shapes* (20): Julia sets of many formulas, which change all the time:
  Julia Voyage, Douady's Rabbit, Dendrite, San Marco, Spiral Galaxy, Dragon,
  Golden Swirl, Serpent, Ship's Mast, Celtic Beads, Snow Cross, Crown,
  Arrowhead, Triskelion, Pinwheel, Starfish, Phoenix, Stained Glass, Flower
  Chain and Newton's Lace.
- *Sets to fly into* (11): Mandelbrot and its relatives, up to 250 times
  closer: Mandelbrot, Cubic, Quartic and Quintic Set, Tricorn, Burning Ship,
  Celtic Set, Buffalo, Heart Set, Split Ship and Barnsley's Gate.
- **Random** (Amiga-R) goes from one to another by itself, on a beat; **Next**
  (Amiga-N or the space bar) does it now.

**Moving around:**

| | |
|---|---|
| Drag with the mouse | move the picture |
| Double click | twice as close, to that place |
| Shift and click | twice as far out again, from that place |
| Mouse wheel | closer and further, where the pointer is |
| Cursor keys, + and - | move, closer and further |
| View ▸ Whole picture (Amiga-0) | back to the start |
| View ▸ Manual (Amiga-M) | the picture stands still, for you to move |
| View ▸ Automatic (Amiga-A) | the program flies again |

Any of these by hand switches to Manual: the picture stops turning and changing
its shape, and Random waits, so that what you point at stays there; only the
colours move to the beat. The window's title says how much closer you are.
Manual stays on for the next start, until you choose Automatic.

**Colours**: twelve sets, or a new one with each fractal (Amiga-C).

They run at a lower priority than the music, and draw bigger pixels in a large
window rather than take too much of the CPU. Snapshot window (Amiga-S), or
AmiWave's own, keeps the place and size.

**DSP Fractal shares the DSP by itself.** While it runs, AmiWave's spectrum
analyser uses the CPU, and goes back when you close it. When AmiWave decodes
with the DSP (68k + DSP3210, or dsp3210mpeg.device), DSP Fractal lets go of it:
the last picture keeps moving to the music, and new ones come when the DSP is
free again. DSP Monitor shows the load and which fractal it is, PPC Monitor
the same for PPC Fractal, ARM Monitor the ARM's.

## DSP Galaxy

Stars that pull on each other, in a window on Workbench (classic archive). The
AA3000+'s DSP3210 does all of the gravity, about half a million pulls of one star on
another in a second (reckoned for 50 MHz), and turns the stars into the view; the 68k only paints
them. It needs Thomas Winischhofer's DSP3210 drivers, `DSPGalaxy.dsp` in the same
drawer and AmigaOS 3.1, and draws in true colour on RTG screens of 15 bits and
more, with the closest pens on AGA and 256 colour screens.

Nothing in it is drawn by a recipe: each scene only says where the stars are at
first and how fast they go, and the arms, tails, rings and gaps come by
themselves. So no two are quite the same.

- **Spiral Galaxy**: a heavy disc, whose own pull makes the arms.
- **Colliding Galaxies**: they pass, throw out long tails, fall back and become
  one.
- **Cartwheel**: a small galaxy goes right through a large one, and rings run
  outwards.
- **Galaxy Group**: four, falling together.
- **Star Cluster**: a ball of stars, every one of which pulls on every other.
- **Star Nursery**: the same in a flat disc, which breaks up into knots.
- **Planet Rings**: three rings, and the moons that herd them and cut gaps.
- **Two Black Holes**: a pair circling each other, which clears out the middle.

**Random** (Amiga-R) shows one after another; **Next** is Amiga-N or the space
bar, **From the start** Amiga-F.

| | |
|---|---|
| Drag with the mouse | throw in a heavy star: it starts where you press, and flies the way you pull, faster the further |
| Shift and drag, cursor keys | turn the view |
| Mouse wheel, + and - | closer and further |
| View ▸ As at first (Amiga-0) | back to the scene's own view |
| Amiga-P | pause (you can still turn the view) |

**Stars ▸ Throw with the mouse** chooses what you throw: Light, Heavy or a Black
hole, which pulls a galaxy apart. The last 16 stay. **How many** sets the number
of stars: with Few, slow machines and big windows move more smoothly. **Trails**
are what the stars leave behind, and **Time goes** sets the pace.

**Colours**: seven sets; *By speed* shows slow stars in red and fast ones in
blue.

It moves to the beat of what AmiWave plays, and shares the DSP as DSP Fractal
does: while AmiWave decodes with the DSP, the stars stand still. DSP Fractal and
DSP Galaxy can't both have the DSP; the second one waits. DSP Monitor shows its load, and AmiWave's
Snapshot windows keeps its place too.

## Tools

Shell commands in the classic archive:

- **DSPTest**: runs AmiWave's MP3
  synthesis on the DSP3210 without AmiWave, the way AmiWave uses it, and
  checks every sample against libmad's on the 68k. `DSPTest P=10` runs 10
  passes of 100 frames, one line each (`calculating synth, pass 1 - 0
  errors`); `FRAMES=n` sets the frames a pass, `HALF` tries the half quality
  module, `RAM=CHIP`, `BOARD` or `CARD` where the DSP's buffers go. It
  must be in AmiWave's folder (it loads `AmiWaveMP3.dsp` from there); quit
  AmiWave first. Ctrl-C stops it.
- **MemSpeed**: times how fast the CPU and the DSP3210 read and write each kind
  of RAM.
- **MHITest**: checks whether an MHI driver will start; see [Speed](#speed).

## MHI hardware decoders

On 68k Amigas (classic, Vampire and Emu68 builds) AmiWave can hand the MP3
data to an **MHI** driver, which decodes it in hardware and plays it on its
own output: for example `mhiz3660.library` for the Z3660, `mhizz9000.library`
for the MNT ZZ9000 with its ZZ9000AX sound module, or the Prisma
Megamix's driver.

- **Settings ▸ MHI driver...** opens a file requester in `LIBS:MHI/`; pick
  the driver. AmiWave remembers it.
- **Settings ▸ MP3 decoder ▸ MHI hardware decoder** switches to it (choosing a
  driver also does). Switching decoders restarts what's playing with the new
  one; a file carries on from the same place.
- Files and radio both work; seeking works in files. Volume is passed on to
  the driver.
- While MHI plays, AmiWave closes AHI: on cards like the Z3660 the MHI and
  AHI drivers share the same audio hardware, and using both at once gives
  static or a lock-up. AHI is opened again when you go back to software
  decoding.
- **Settings ▸ Equaliser**: Flat, Bass boost, Treble boost, Loudness,
  Vocal or Rock (or your own curve, set with a Winamp skin's equaliser), for
  drivers with a 10-band or 3-band equaliser (the Z3660's has both). The input
  is turned down by the largest boost so it can't clip.
- The status line says `MHI`. If the driver can't be opened, AmiWave says so
  and decodes in software instead.
- An MHI decoder plays straight out of its own hardware and gives programs no
  audio back. So AmiWave reads the spectrum straight from the MP3 data on its
  way to the driver: Layer III stores the music as frequency lines, and
  reading them needs only the first steps of decoding (no inverse transform,
  no synthesis), which is cheap. The visualiser follows the music with MHI
  too. (For Layer II files it shows a made-up animation instead.)

## Requirements

- AmigaOS 3.0 or later, 68020 or better. A 68040 / 68060, PiStorm or Vampire
  is recommended for 128 kbit/s MP3 and up; a 68030 will manage lower bitrates.
- **AHI** installed (`ahi.device`) with a working sound mode.
- A **TCP/IP stack** for radio (Roadshow, which comes with OS 3.2, AmiTCP or
  Miami). Local files work without one.
- A screen with 64 or more colours looks best (256 colours or RTG ideal).

For PowerPC decoding: WarpOS (`powerpc.library` 14 or newer). PowerUP-only
systems use the 68k decoder.

Streams can be `http://`, or `https://` on 68k and AmigaOS 4 with AmiSSL 5
installed, and on MorphOS 3.20 or newer (its own openssl4.library). They must be MP3; with the ZZ9000 decoder, Ogg Vorbis works too. AAC
and Opus streams are not supported.

## Winamp skins

On an RTG (true colour) screen, **Settings ▸ Winamp skin** turns the main
window into a Winamp 2.x player. Pick *None (AmiWave look)* to go back.
Settings ▸ Graphics doesn't matter to a skin: it is for AmiWave's own look,
used when the skin is set to None.
At 1.5x and double size, **Smooth when bigger** (in the same menu, on unless
you turn it off) rounds off and softens the skin's pixel steps, and at 1.5x
keeps every skin pixel the same width; off, the pixels are simply made bigger.

- The skins are the files in the `skins` drawer next to AmiWave: `.wsz`
  archives (Winamp's own format, a ZIP file) or drawers of unpacked skins.
  Any classic Winamp 2.x skin works; copy one in and it is in the menu as
  soon as you click back on AmiWave's window, no restart needed. Modern
  skins (`.wal`, Winamp 3 and later) don't.
- **Hundreds of Winamp skins** can be downloaded from the Winamp Skin
  Museum: <https://skins.webamp.org/>. Download the `.wsz` file and copy it
  into the `skins` drawer.
- AmiWave comes with six skins of its own, drawn for it: **Modern**,
  **Graphite**, **Classic Amiga**, **Dark**, **LCD** and **Neon**. What a skin leaves out
  comes from Modern.
- **Normal size**, **1.5x size** and **Double size** draw the skin at 1x,
  1.5x or 2x (the playlist's names and AmiWave's visualiser styles are drawn
  at the window's own size, so they stay sharp).
- The main window works as in Winamp: the transport buttons, eject (adds
  files and plays the first), the volume and position sliders, shuffle and
  repeat, EQ and PL to show or hide the equaliser and the playlist. Click the
  time for the time left, the visualiser for the next style: Winamp's
  analyser and scope, then all 18 of AmiWave's own styles, then off
  (Shift-click goes back; Settings ▸ Visualiser picks one too). Drag the
  window by any empty part. The balance slider doesn't do anything: AmiWave
  plays both channels as they are.
- **Equaliser**: ON turns it on and off, PRESETS steps through Flat, Bass
  boost, Treble boost, Loudness, Vocal and Rock; the preamp and the ten bands
  (60 Hz to 16 kHz) go from -12 to +12 dB. It works with the 68k decoder,
  68k + DSP3210, and MHI drivers with a 10-band equaliser.
- **Playlist**: click to select, double-click to play, the mouse wheel
  scrolls. ADD adds files, REM removes the selected one, SEL selects the one
  that plays, MISC opens the radio stations, LIST opens AmiWave's own
  playlist window.
- A **status line** along the bottom shows which decoder plays and its
  figures (68k decode %, synthesis %, the DSP's load and rate, the MHI
  driver), and AmiWave's messages. Winamp's "clutter bar" (the O A I D V
  strip) isn't shown: it has nothing to do in AmiWave.
- The right mouse button still gives AmiWave's menus.

## Menus

Hold the right mouse button over the AmiWave window:

- **Project**: About AmiWave, Playlist, Add files, Quit
- **Playback**: Play/Pause, Stop, Next, Previous, Favourite, Volume up/down
- **Settings**: MP3 decoder (Auto / 68k / PowerPC / MHI hardware decoder /
  ZZ9000 card / 68k + DSP3210 / mpega.library),
  MHI driver..., DSP3210 half quality (22 kHz), Equaliser, DSP3210 visualiser,
  Visualiser (Off, 3 LED wall modes and 18 visualiser styles), Colours (Sunset / Ocean / Fire / Amiga),
  Window (AmiWave style / Standard window / Snapshot windows), Winamp skin (None / the skins in
  `skins` / Normal, 1.5x or Double size), Graphics (Smooth true colour /
  Classic, fewer colours), Frame rate (25 / 12 per second), Draw on the PowerPC,
  Write straight to the screen, Draw on the ZZ9000, Sound straight to Paula
  (no AHI), Paula sound to AHI (DSP3210mpeg), Figures under the
  buttons (Off / every 1, 2, 3, 4, 5 or 10 seconds), Move long titles, Show
  timings, Show log window, Network receive window (32 / 64 / 128 KB),
  Environment variables...

The figures under the buttons (PPC decode, PPC draw, 68k decode, Stream buffer...)
change once a second unless **Settings ▸ Figures under the buttons** says
less often, or Off. Each change is redrawn and sent to the screen, so on a
slow machine a longer time saves a little CPU. They still show at once when
a line comes or goes (a station starts, the decoder changes).

A title too long for the window moves so it can be read whole (**Settings ▸
Move long titles**, on unless you turn it off). On OS4, MorphOS, AROS, Emu68
and when drawing on a PowerPC or the ZZ9000, it waits 10 seconds, slides
along until its end shows, waits 2 seconds and slides back. On a plain 68k,
where each move costs a redraw of the text, it shows its end ("...rest")
for 4 seconds out of every 10 instead.

## Speed

On an RTG screen AmiWave only redraws and sends the visualiser area each
frame; the title, buttons and status line go to the screen only when they
change. If it still takes too much CPU:

- **Settings ▸ Frame rate ▸ 12 per second** halves the drawing.
- **Settings ▸ Graphics ▸ Classic, fewer colours** uses the pen-based look,
  also on a CyberGraphX / Picasso96 screen (key `G` switches).
- **Settings ▸ Visualiser ▸ Off** stops the visualiser and its FFT entirely.
- **Settings ▸ Draw on the PowerPC** (WarpOS, classic build, on by default):
  the smooth graphics are drawn by the PPC and the 68k only copies them to
  the screen. The PPC draws each frame in the background while the 68k waits
  for the next tick, and the 68k copies it out a tick later, so drawing costs
  the 68k nothing. The timing readout then shows `PPC wait`: how long the 68k
  had to wait for a frame (ideally close to 0). Under the buttons, `PPC draw
  n.n%` is the PowerPC's time spent drawing, next to `PPC decode` when it
  decodes too: the two added up are near what IdleWOS shows.
- **LED walls redraw only the cells that changed**, and only those are sent
  to the screen, so a frame usually costs a fraction of the whole area.
- **Settings ▸ Write straight to the screen** (68k builds, on by default):
  AmiWave converts its pixels itself for the screen's exact format (15, 16,
  24 or 32-bit, either byte order) and writes them into the visible parts of
  the window, instead of going through WritePixelArray. Turn it off if
  anything looks wrong on your graphics card; formats it doesn't know go the
  old way by themselves. Also turn it off if the **mouse pointer flickers**
  while the visualiser runs: cards whose driver draws the pointer in
  software (the Voodoo 3, for one) hide it each time a program writes to
  the screen. AmiWave remembers the setting.
- **MHI and the DSP**: while an MHI driver decodes, the DSP3210 visualiser lets
  go of the DSP, so a DSP-based driver such as dsp3210mpeg's `mhimdev.library`
  can use it. mhimdev also needs to be told which device to use:

      setenv MHIMDEV dsp3210mpeg.device 0
      copy ENV:MHIMDEV ENVARC:

  AmiWave gives an MHI driver the music in 16 KB buffers (32 KB for
  mhiz3660, which clicked now and then with 16 KB). To try another size,
  `setenv AmiWave/MHIBuf 32` (in KB, 4 to 64) before playing; copy it to
  ENVARC:AmiWave/ to keep it.
  The archive's `MHITest` tool (run it from a Shell) checks whether an MHI
  driver will start, and shows that setting. It also times how long the
  driver takes to open, to give the first decoder and to close, and says
  whether the whole Amiga was stopped meanwhile. mhimdev starts
  dsp3210mpeg.device and loads the DSP when it opens, which can take several
  seconds; AmiWave's status line says "starting the driver..." until then.
- **Settings ▸ Environment variables...** opens a small window with every
  ENV: variable AmiWave reads (and the DSP3210 and MHI drivers' own), each
  with a line on what it does. Use sets them until the Amiga restarts, Save
  writes them to ENVARC: as well; an empty value or "(not set)" removes one.
- **Settings ▸ Show log window** opens a window that shows, as they happen,
  the lines written to `T:AmiWave.log` (AHI restarts, where the DSP's
  buffers are, a crash report) and AmiWave's debug lines (what it does
  while it starts, and the like). The last 300 lines are kept from the
  start, so it shows them even when opened later. Long lines wrap to the
  window's width, so it can be narrow. Size it and move it
  where you like, and Snapshot windows keeps it there; the mouse wheel or
  the cursor keys scroll back. Remembered between runs. (The debug lines
  go to the Shell as well with `ENV:AmiWave/Debug`, but only when AmiWave
  was started from a Shell.)
- **Settings ▸ Show timings** (key `I`) puts the time per frame in the status
  line: `draw` (building the picture), `copy` (getting it to the screen),
  `fft` (the spectrum maths), all in milliseconds, the frames drawn per
  second, and at the end the share of the CPU the window takes in all over
  the last second (decoding not included). The frame rate always opens the status line,
  and the decoder's figures are always shown at the top right (on the status
  line with the classic graphics): `68k decode` and `68k synth` (the share of the
  time the 68k spends on each), `DSP synth` (how busy the DSP3210 decoder keeps
  the DSP), `mpega decode`, or `MHI` and the driver in use.
- The LED wall and the simple bar styles are the cheapest; Glass tubes and
  Moving circles are the most expensive.

## Controls

| Button / key | Action |
| --- | --- |
| ⏮ / `B` / ← | Previous (or restart the current track) |
| ⏯ / Space | Play / pause (stop for live radio) |
| ⏭ / `N` / → | Next |
| ★ / `F` | Add or remove the current item from favourites |
| Bars / `M` | Next visualiser (21 in all) |
| Seek bar | Click or drag to jump within a local file |
| Click the visualiser | Next visualiser (Shift-click: previous) |
| Dots / `T` | Colour theme |
| ♪ / `P` | Open the playlist window |
| Volume slider / ↑ ↓ / `+` `-` / mouse wheel | Volume (click the speaker to mute) |
| `V` | Visualiser on the DSP3210 on/off |
| `G` | Graphics: smooth true colour / classic |
| `I` | Show timings in the status line |
| `D` | Decoder: Auto (the ZZ9000, else the PowerPC, when they are there), 68k, PowerPC. Takes effect from the next track |
| ✕ / Esc | Quit |

You can also start it from the Shell with files: `AmiWave Music:song.mp3`,
or select MP3 icons and double-click AmiWave.

## Files it keeps (next to the program)

- `AmiWave.m3u` – your playlist
- `AmiWave-Favorites.m3u` – favourites
- `AmiWave-Searches.txt` – the radio window's last 10 searches

The settings (theme, mode, volume, decoder, window position and so on) are in
`ENVARC:AmiWave/AmiWave.prefs`, so a new AmiWave drawer doesn't lose them. They
are saved a few seconds after you change one, and when you quit. Before 1.4 they
were in `AmiWave.prefs` next to the program; that file is still read if there is
no new one. To update AmiWave, copy the new files over the old ones, so that the
files above and your skins stay.

## Environment variables

AmiWave works without any of these; they are for testing, or for setups
that need them. Set one in a Shell with `setenv`, and copy it to `ENVARC:`
to keep it after a reboot:

    setenv AmiWave/MHIBuf 32
    copy ENV:AmiWave/MHIBuf ENVARC:AmiWave/

(`makedir ENVARC:AmiWave` first, if that drawer isn't there.) `unsetenv`
removes one again; delete the ENVARC: copy too.

| Variable | Systems | What it does |
|---|---|---|
| `AmiWave/Debug` | all | Any value: AmiWave prints each step of its start in the Shell it was run from (`AmiWave: prefs read`, `window open`, ...). On AmigaOS 4 two more lines show the start-up before AmiWave's own code. For when AmiWave won't start. |
| `AmiWave/MHIBuf` | 68k | The size of the buffers AmiWave gives an MHI driver, in KB (4 to 64). Normally 16 KB, and 32 KB for `mhiz3660`. Try another size if a driver clicks or runs dry (`MHI ran dry n` under the buttons). |
| `AmiWave/DSPRAM` | classic | Where the 68k + DSP3210 decoder keeps the DSP's buffers. `chip`: Chip RAM, slower but compatible with every accelerator. `board`: the A3000's own motherboard RAM (locks up some machines, e.g. with a CyberStorm MKII). `card`: the accelerator's RAM (can upset the onboard SCSI, and the DSP gets words wrong there now and then on a Z3660). Not set: follows `DSPCOMPAT`. Read at the start of each track. |
| `AmiWave/DSPIMDCT` | classic | `on` or `off`: whether the DSP does the IMDCT as well in 68k + DSP3210 decoding. Not set: on at half quality, off at full quality, where most DSPs are too slow for it. |
| `DSPCOMPAT` | classic | Not AmiWave's own: dsp3210.library's compatibility mode, on when the variable exists, whatever its value. While `AmiWave/DSPRAM` is not set, AmiWave uses Chip RAM with it and the motherboard's RAM without it. |
| `DSP3210MPEG` | classic | Not AmiWave's own: options for dsp3210mpeg.device, such as `QUAL` (half the sample rate) or `HQUAL` (the full rate). |
| `MHIMDEV` | classic | Not AmiWave's own: mhimdev.library (dsp3210mpeg's MHI driver) reads it to know which device and unit to use, for example `dsp3210mpeg.device 0`. See [MHI hardware decoders](#mhi-hardware-decoders). |

## Building

**Download:** the newest build is always at
[Releases → latest-build](https://github.com/DarrenHD23/AmiWave/releases/tag/latest-build).

GitHub Actions builds all six versions on every push with the
[`amigadev/crosstools`](https://hub.docker.com/r/amigadev/crosstools) images
(`m68k-amigaos`, `ppc-amigaos`, `ppc-morphos`, `x86_64-aros`). Locally, with
the right cross compiler in your path:

    make                      # classic: build/classic/AmiWave
    make TARGET=vampire       # also emu68, os4, morphos, aros
    make ppc                  # AmiWave.ppc (needs powerpc-linux-gnu-gcc)
    make TARGET=classic dist  # AmiWave-classic.lha and .zip

The PowerPC module is a position-independent blob built with an ordinary
PowerPC GCC (`ppc/`), loaded and relocated by AmiWave itself and called with
`powerpc.library/RunPPC`. CI runs it in qemu and checks its output against
desktop libmad before packaging.

## The DSP3210 modules

`AmiWave.dsp` (the visualiser's FFT) is generated by `tools/gendspvis.py`,
`AmiWaveMP3.dsp` and `AmiWaveMP3h.dsp` (MP3 decoding, full and half quality) by
`tools/gendspmp3.py`, `DSPFractal.dsp` by `tools/gendspjulia.py`, `DSPGalaxy.dsp` by `tools/gendspgalaxy.py`, and `MemSpeed.dsp`
from `dsp/probe.s`; they are assembled with the AT&T d32 tools from
[realA10001986/Amiga](https://github.com/realA10001986/Amiga), run on Linux
with vamos (`dsp/build.sh`). Every build also runs them in AT&T's d32sim
simulator: the FFT's band powers are checked against numpy, and the MP3
synthesis must match libmad's synthesis model exactly (stereo, mono, history
carried between jobs, output split between two buffers).

## The 68060 code

`libmad/imdct060.S` (IMDCT with overlap-add, alias reduction and the Huffman
big-values loop) is generated by `tools/gen060.py` from the constants in
`libmad/layer3.c`, and only the classic build uses it. It was checked against
the C version, bit for bit, on several MP3s and on deliberately damaged
ones.

`libmad/synth_a060.S` is the synthesis, straight to 16 bit samples, generated by
`tools/gensynth060.py`, which also says how it works. `tools/synthcheck.c`
compares it with libmad's, and every build runs that. It needs
dsp3210.device / dsp3210.resource / dsp3210.library 7+ (DSP3210 package 4.x).

## Fonts

The smooth text uses DejaVu Sans (Latin-1 and Cyrillic), embedded by
`tools/genfont.py` (Bitstream Vera licence) and compressed by
`tools/packfont.py`; AmiWave unpacks each font the first time it is needed.
Text with other letters is spelled in Latin ones by `src/translit.h`.

## Credits

- ARM (ZZ9000) support with assistance from **Dimitris Panokostas**.
- Thanks to **Wrangler**, **Andreas Barth** and **Michael Henke** for
  MHImdev and DSP3210mpeg.device.
- DSP3210 support uses the drivers by **Thomas Winischhofer**.

## Support

Program author: **Darren Eveland**.

For support, email **darrenhd@gmail.com**. Suggestions and bug reports are
welcome.

If you like AmiWave and want to encourage its continued development, a small
donation through **PayPal** to **darrenhd@gmail.com** is much appreciated.

## Licence

AmiWave is GPL-2.0-or-later, because it includes
[libmad](https://www.underbit.com/products/mad/) (GPL-2.0-or-later) in `libmad/`.
