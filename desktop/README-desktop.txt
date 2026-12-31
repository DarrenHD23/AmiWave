AmiWave 1.4 for Windows and macOS
=================================

Internet radio and MP3 player, the same AmiWave as on the Amiga: the LED
spectrum and the 18 other visualisers, the four colour themes, the
equaliser, favourites, the radio-browser.info station directory and
Winamp 2.x skins.

Starting
  Windows: unzip the folder anywhere and run AmiWave.exe.
  macOS:   drag AmiWave to Applications. The app isn't signed by Apple,
           so the first time right-click (or Control-click) it, choose
           Open, then Open again.

Using it
  Right-click the window for the menu: open files, a stream address,
  the playlist, radio stations, favourites, visualiser, colours, Winamp
  skin and equaliser. Drop MP3 files or .m3u / .pls playlists on the
  window to add them.

  Keys: Space play/pause, N next, B previous, Left/Right seek 10 s,
  Up/Down volume, V visualiser (Shift+V back), C colours, P playlist,
  R radio stations, O open files, U stream address, F favourite,
  S shuffle, L repeat.

Winamp skins
  Put .wsz files in the "skins" folder next to AmiWave (on macOS inside
  the app, or in your settings folder below) and pick one under Winamp
  skin in the menu. "None" goes back to AmiWave's own look.

Settings, the playlist and favourites are kept in
  Windows: %APPDATA%\AmiWave\AmiWave\
  macOS:   ~/Library/Application Support/AmiWave/
  (a "skins" folder there is searched too)

MP3 decoding by libmad; SDL2 and libcurl.
