# BinauralX

An SKSE plugin that adds HRTF to every 3D sound in the game for headphones, using Steam Audio. It keeps the game's own
5.1 mix and the real x3daudio1_7.dll, so the loudness, distance volume, reverb, filters and Doppler stay vanilla

Supports Skyrim SE and AE up to 1.7.104

## Building

Run `BuildRelease.bat`. Besides CommonLibSSE-NG and spdlog (fetched by CMake), the build needs in `extern/` (next to
this folder or one level up):

- `steamaudio/`: Steam Audio SDK 4.8.1 (`include/` and `lib/windows-x64/`)
- `dxsdk-xaudio27/include/`: the XAudio2 2.7 headers from the DirectX SDK (June 2010)

## License

BinauralX
Copyright (C) 2026 Draugrath

This program is free software: you can redistribute it and/or modify it under the terms of the GNU General Public
License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later
version.

This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with this program (LICENSE). If not, see
<https://www.gnu.org/licenses/>.

GPL-3.0-or-later with an additional permission to use it with Steam Audio (phonon.dll), at the top of
[LICENSE](LICENSE). See also [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).

Steam Audio is made by Valve Corporation. This mod is not made or endorsed by Valve.
