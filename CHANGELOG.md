# Changelog

All notable changes to BinauralX are listed here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and the project uses [Semantic Versioning](https://semver.org/).

## [1.2.0] - 2026-12-27

### Added
- The HRTF "SADIE II D2 (KEMAR mannequin, if you want to hear NPC voices more centered)".
- Binaural Diffuse Reverb (`bBinauralDiffuseReverb`, on by default): the game's reverb reaches your ears from all around you,
  like a room's echo, using the HRTF's average over all directions, at the same loudness.
- Loudness calibration of each head: a fixed gain (the same for every direction) so 3D sounds are as loud as in the game at
  Volume 1.0. Always on, no setting.

### Changed
- The "HRTF volume" slider (`fHRTFVolume`) is replaced by "Volume" (`fVolume`, 0.0 to 5.0, default 1.0): it changes all
  sounds and their echo by the same amount, 3D sounds and all other sounds (your own footsteps, wind and room tone, menus,
  music). At 1.0, 3D sounds are as loud as in the game.
- Steam Audio built-in is now the default HRTF. The HRTF numbers changed: 0 Steam Audio built-in, 1 SADIE II D1, 2 SADIE II D2.
  An old `BinauralX.ini` with `iHRTF` 2 or higher now picks SADIE II D2, so use the new INI.
- Shorter HRTF names in the menu: "Steam Audio built-in (CIPIC subject 124, real person)", "SADIE II D1 (KU100 dummy head)",
  "SADIE II D2 (KEMAR mannequin, if you want to hear NPC voices more centered)".

### Removed
- The HRTFs "SADIE II Database, subject H12" and "BinauralX balanced".
- Using your own HRTF: `.sofa` files in `SKSE/Plugins/BinauralX` are no longer listed in the menu, and `sCustomHRTF` is
  no longer read.

## [1.1.4] - 2026-12-27

### Removed
- The "Record 30 s" button in the menu and the recording of the game's sound to a WAV file.

## [1.1.3] - 2026-12-16

### Added
- Perspective correction, based on the one in Steam Audio's Unity plugin (`bPerspectiveCorrection`, off by default): 3D
  sounds come from where you see them on your screen, so someone near the middle of the screen no longer sounds far to one
  side. The screen size is found automatically; set how far away you sit in the menu (`fScreenDistance`). Works in first and
  third person, not in VR.

## [1.1.2] - 2026-12-16

### Added
- New HRTF "BinauralX balanced" (`iHRTF = 3`), made from SADIE II D1: left and right are equal, the tone is smoother and the
  timing between heights is more accurate.
- Use your own HRTF: put its `.sofa` file in `SKSE/Plugins/BinauralX` and choose it in the HRTF list in the menu, or set
  `iHRTF = 4` and `sCustomHRTF` in the INI. If the file cannot be loaded, Steam Audio's built-in HRTF is used instead.

### Changed
- "BinauralX balanced" is now the default HRTF instead of SADIE II D1. The other HRTFs are still available in the menu. An
  existing `BinauralX.ini` keeps its own setting.
- The default HRTF volume is now 1.3 instead of 1.0 (`fHRTFVolume`), which makes 3D sounds about 2 dB louder.
- The default voice distance fade is now 0.2 instead of 0.7 (`fDistanceEffect`), so distant voices are easier to hear.
- The in-game menu now uses SKSE Menu Framework's own style and follows its theme.

### Removed
- The logo in the in-game menu (`SKSE/Plugins/BinauralX/BinauralX.dds`). The title is now plain text.

## [1.1.1] - 2026-12-16

### Fixed
- BinauralX now works together with Audio Occlusion. Before, Audio Occlusion pushed BinauralX out of the game's sound
  functions, so the HRTF stopped working and sounds could get wrong or extremely high volumes. BinauralX now installs
  itself before other sound mods.

## [1.1.0] - 2026-12-14

### Added
- The in-game menu shows the BinauralX logo at the top of the page (`SKSE/Plugins/BinauralX/BinauralX.dds`). Without the
  file, the menu works as before.
- `BinauralX.log` now warns about problems, without `bLog`. Each warning is written at most once every 10 seconds, and
  only if something is wrong:
  - invalid positions from the game (camera, headset or sound),
  - sound that is too loud or broken, and where it started,
  - sound processing that is too slow (dropouts),
  - another `x3daudio1_7.dll` in the game folder, for example from another HRTF mod.
- The warnings about loud or broken sound also list up to three sounds that are the likely cause: type (for example voice
  or footsteps), file code, distance, volume and level. The file code and type are only known for 3D sounds.
- With `bLog` on, the summary shows the loudest and average level of the left and right side, and how many 3D and 2D
  sounds played at once.
- The log shows the name of the audio device, and other mods that change the same sound functions.
- New menu button "Record 30 s": saves the next 30 seconds of the game's whole sound as a stereo WAV file (about 12 MB) in
  the folder of `BinauralX.log`. If a problem is not in the file, it comes from something after the game, like Windows or
  the headset.

### Changed
- New look for the in-game menu: one centred column on a dark blue background, with each name above its setting.
- The sound test buttons are placed around a head seen from above, each on the side its sound comes from.

## [1.0.9] - 2026-12-14

### Changed
- `fHRTFVolume` now has a maximum of `5.0` (about 14 dB louder than the default) in the INI and in the menu. Before, the
  menu slider stopped at `2.0` and the INI had no limit, so a value like `100` made 3D sounds extremely loud.

## [1.0.8] - 2026-12-14

### Fixed
- If the game sends an invalid position or direction (NaN or infinite) for a 3D sound, that sound now keeps its last good
  direction. Before, one such sound could cut all game sound while it lasted, with a loud pop at the start and end. This
  was found in testing outside the game; it is not known to happen in normal play.

## [1.0.7] - 2026-12-14

### Added
- Works on audio devices set to 5.1 or 7.1. Before, BinauralX turned itself off on anything but stereo. On these devices
  the whole game is mixed down to the front left and front right channels, as on a stereo device, and the other channels
  are silent. With BinauralX turned off, the game plays in surround as before.
- The menu reminds you to turn off virtual surround when the audio device has more than 2 channels.

## [1.0.6] - 2026-12-14

### Added
- HRTF on stereo 3D sounds (stereo sound files that the game plays from a place in the world). Left and right are added
  together and played from that place. Music, menus and other 2D sounds are not changed.
- A check that a direction goes to the sound it was calculated for. If another plugin sets the levels of a different
  sound in between, that sound no longer gets the wrong direction.

### Fixed
- A mono sound that the game starts without setting its volume levels played about 10 dB too quiet. It now plays as in the
  original game. No mono sound in the original game files is known to do this; a sound from another mod could.

## [1.0.5] - 2026-12-13

### Added
- `iHRTF` INI setting and "HRTF" menu list: choose the head used for the HRTF. `0` is Steam Audio's built-in data (CIPIC
  HRTF Database, subject 124, a real person), `1` (default) SADIE II Database, subject D1 (a KU100 dummy head) and `2`
  SADIE II Database, subject H12 (a real person). It can be changed while playing. If a file is missing or cannot be
  loaded, the built-in data is used.

### Changed
- `fDistanceEffect` is now `0.70` by default instead of `0.0`, so the voice distance fade is on.
- Clearer description of the voice distance fade, with example values in dB at 5, 10, 15 and 20 m.

## [1.0.4] - 2026-12-12

### Added
- `fDistanceEffect` INI setting and "Voice distance fade" menu slider: makes distant voices quieter (NPCs talking,
  shouting and fighting, and creatures that have voice lines). Other sounds do not change. It is an extra fade on top of
  the game's own distance fade and does not replace it. Voices closer than 3 m do not change; the extra fade comes in
  slowly from 3 m and is at full strength from 8 m. `0.0` (default) is off; at full strength, `0.5` makes the game's
  fade twice as strong, `1.0` three times as strong.
- Optional in-game menu, using SKSE Menu Framework. Without the framework, BinauralX works from the INI as before.
  - Settings: `bEnabled`, `bRMSNormalization`, `fHRTFVolume`, `fDistanceEffect` and `bLog` can be changed while playing,
    without a restart. Changes are saved to `BinauralX.ini`, and its comments are kept. Each option has a tooltip with the INI's description.
  - Status: whether HRTF is on, why not if it is off, and the audio device.
  - Sound test: plays a test sound from the left, right, front, behind or in a circle.

### Changed
- `bRMSNormalization` is now `true` by default, which makes binaural sounds slightly quieter: about 2 dB to the side and
  1 dB behind. An INI from an earlier version keeps its own value.
- `bLog` is now `false` by default. The log still lists the version, settings, audio device and errors.
- INI: `fHRTFVolume` has a clearer description.

## [1.0.3] - 2026-12-11

### Added
- `fHRTFVolume` INI setting: Steam Audio's volume correction factor for the HRTF data. `1.0` (default) uses the HRTF data
  without any change; `0.5` makes binaural sounds about 6 dB quieter and `2.0` about 6 dB louder. There is no upper
  limit; negative values are treated as `0.0`, which is silent.

### Removed
- `fSpatialBlend` INI setting. Values between `0.0` and `1.0` mix the original and binaural sound, which are slightly
  out of time with each other; this cuts dips into the tone (comb filtering), measured up to about 10 dB for sounds to
  the side and rear, so the setting is better left out of the build. Binaural sounds are now always fully spatialized,
  as with the old default of `1.0`.

### Changed
- Log: the settings line shows the HRTF volume instead of the spatial blend value.

## [1.0.2] - 2026-12-07

### Added
- `fSpatialBlend` INI setting: blends the spatialized (binaural) sound with the original sound. `1.0` (default) is fully
  spatialized, `0.0` is close to the original. Values are clamped to 0.0-1.0.

### Changed
- INI: each setting's description now uses Steam Audio's own wording, a blank line separates every entry, and `bLog`
  moved to the end of the file.
- Log: the settings line also shows the spatial blend value.

## [1.0.1] - 2026-12-07

### Added
- `bRMSNormalization` INI setting (default `false`): Steam Audio's root-mean-square HRTF normalization, for a more even
  volume between directions.

### Changed
- Log: the settings line also shows whether RMS normalization is on.

## [1.0.0] - 2026-12-06

First public release.

### Added
- HRTF (binaural 3D sound for headphones) on every mono 3D sound, using Steam Audio 4.8.1 and its built-in HRTF.
- The game's own mix is kept: distance volume, reverb, filters and Doppler stay vanilla. Stereo sounds are not changed.
- Turns on only when the game mixes in 5.1 and the Windows output device is stereo; otherwise nothing is changed and the
  log says why.
- INI settings `bEnabled` and `bLog` (a summary every 10 seconds: binaural audio time, sounds processed, CPU use).
- Skyrim SE and AE (up to 1.7.104) and Skyrim VR builds.

[1.2.0]: https://github.com/Draugrath/BinauralX/compare/ebeb8f3...main
[1.1.4]: https://github.com/Draugrath/BinauralX/compare/052eab1...ebeb8f3
[1.1.0]: https://github.com/Draugrath/BinauralX/compare/a97e1a0...main
[1.0.9]: https://github.com/Draugrath/BinauralX/compare/129edd6...a97e1a0
[1.0.8]: https://github.com/Draugrath/BinauralX/compare/7e3dd1b...129edd6
[1.0.7]: https://github.com/Draugrath/BinauralX/compare/207abb0...7e3dd1b
[1.0.6]: https://github.com/Draugrath/BinauralX/compare/56c6571...207abb0
[1.0.5]: https://github.com/Draugrath/BinauralX/compare/ccf54e1...56c6571
[1.0.4]: https://github.com/Draugrath/BinauralX/compare/1149454...ccf54e1
[1.0.3]: https://github.com/Draugrath/BinauralX/compare/42dc8be...1149454
[1.0.2]: https://github.com/Draugrath/BinauralX/compare/057f761...42dc8be
[1.0.1]: https://github.com/Draugrath/BinauralX/compare/bb3561a...057f761
[1.0.0]: https://github.com/Draugrath/BinauralX/commit/bb3561a
