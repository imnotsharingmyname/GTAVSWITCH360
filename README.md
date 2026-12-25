# GTAVSWITCH360

**Our build of Grand Theft Auto V for the Nintendo Switch and Switch Lite: native, no emulator, made from your own
Xbox 360 copy.** Developed and tested on a real Switch Lite.

> [!WARNING]
> **Still in development.** The game plays well on our Switch Lite, rain included. The newest changes are marked
> EXPERIMENTAL in the commit history: not all of them have run on a console yet.

## Our work

GTAVSWITCH360 is a derivative of [gtav-nx](https://github.com/LoLrD/gtav-nx), which gave it its base (see
[Credits](#credits)). What we have added and changed on top:

- **Our own 720p upscaler**: the 3D is drawn at 576 to 720 lines, by how heavy the scene is, and put together into 720p
  from the frames before it, with camera jitter, the game's depth, texture detail matched to 720p and sharpening
  ([how it works](docs/fsr4-in-gtav.md)). Inspired by FSR 4; it contains no AMD network.
- **Real frame rates above 30**: the game's 30 fps limit is off in the Performance profile, up to 55.
- **Power profiles**: Battery, Balanced and Performance set the processor, graphics and memory clocks through Horizon OC,
  for this game only and within Horizon OC's own limits. They never change the picture.
- **Frame generation you turn on yourself**: a light one of our own that works at any frame rate, and LSFG at 30 real → 60
  shown with shaders made from **your own** Lossless Scaling `Lossless.dll` (3.2.2 or later).
- **Memory leak fixed** in deko3d's command buffers, and stranded graphics memory lent back to the game.
- **Processor work**: early loads in the game's busiest object list, and thread placements the game compares while you
  play, keeping the fastest.
- **Measurements on the console**: fps, 1% lows, battery power, clocks and temperatures in the log, a timed processor
  recording, and a one-page session report (`tools/session_report.py`).
- **One-click converter for macOS** ([docs/converter.md](docs/converter.md)): pick your Xbox 360 disc images and Title
  Update 27, your `Lossless.dll` and your console's `prod.keys`; it builds the game, its shader cache, the frame
  generation shaders and a native-looking HOME menu icon into a ready SD-card folder. Windows: planned.

**No game is included, ever.** Not in this repository, not in any release, and there is no ready-made NRO. You bring
your own discs, Title Update 27, `Lossless.dll` and keys; everything made from them stays on your computer and your SD
card.

> [!WARNING]
> **Forking, mirroring or sharing builds?** Read [Keeping it clean](#keeping-it-clean-rules-for-forks-and-downstream-releases)
> first. The recompiled game code, the game's shaders and anything else made from the discs are **Rockstar Games'
> copyrighted work** and must never be in a repository, release, NRO, NSP, mirror or download link.

## Status

| Area | State |
| --- | --- |
| Story, free roam, driving | Playable; not every mission has been checked |
| Picture | Works, rain and weather included |
| Sound, saving | Work |
| Menus | The game's own; the port's settings are rows in its pause menu |
| Buttons | Switch button icons in hints and menus, a Switch on the controls screen |
| Gyro | Aiming with motion while the game aims (ZL) |
| Online | Not available (the online tabs are hidden) |

## Settings

In the pause menu, under Settings. They are kept in `gtav_settings.ini` next to the NRO.

| Where | Row | What it does |
| --- | --- | --- |
| Graphics | Density | How many people and cars are on the streets: 50% (default), 80% or 100% (as on the Xbox 360). Fewer is faster. |
| Graphics | Full draw distance | Draws far objects and shadows as far as the Xbox 360 does. Off by default: shorter is faster. |
| Controls | Gyro aiming, Gyro sensitivity | Aim by moving the console while the game aims (ZL). On by default. |
| Display | Language | The game's language. The game starts in the console's language. |

**L + R + Minus** opens the port's own menu:

| Row | Choices |
| --- | --- |
| Power profile | Battery, Balanced or Performance. Clock speeds only; needs Horizon OC on the console |
| Frame generation | Off (default) or On |
| Cheats and achievements | The game's own cheat codes and a few more, refused during missions as the game does; the achievements list |

The picture is always 720p, the Switch Lite's own resolution. The pause menu still shows its old Resolution and FSR rows;
they have no effect at present.

## Performance

Switch Lite in handheld mode **on battery, overclocked** (processor 1963 MHz, graphics 768 MHz, memory 2133 MHz), 100%
density, frame generation off, about 7 minutes of play (2026-12-25, `b1b130a0`):

| | Measured |
| --- | --- |
| Real fps while driving, minute by minute | 28 to 31 |
| 1% low | 20 to 23 |
| Graphics time a frame | 23 to 28 ms |

The game's main thread is what limits it now. 40 fps and more is the goal, not yet the result.

Started from its own HOME menu icon, the game gets the Switch's fourth CPU core. How to make the icon is in
[docs/building-gtav.md](docs/building-gtav.md#the-home-menu-icon-recommended).

## Known problems

- Driving through the city stays around 30 fps, with dips.
- Not every mission has been checked, so a problem we have not seen is possible: please open an issue.

## Building and installing

**Easiest on a Mac: the converter app** ([docs/converter.md](docs/converter.md)). Otherwise, by hand:

The short version, with Docker installed (Windows, Linux or macOS; this way is not tested from start to finish yet,
the guide also has the macOS way the project's own builds use):

```bash
docker build -t gtav-nx-build tools/docker
docker run --rm -v "$PWD:/gtav-nx" -v "/path/to/your/gtav-data:/data:ro" gtav-nx-build
```

Then copy `out/sd/switch/gtav-nx/` (the NRO and its shader cache, `deko3d_shaders.bin`) and your game folder to the SD
card. When you update, replace both files together. The whole guide, with how to make the game folder from your
discs: [docs/building-gtav.md](docs/building-gtav.md).

## Keeping it clean: rules for forks and downstream releases

This project only works because it **never distributes Rockstar Games' or Microsoft's work**. Every player builds
their own copy from their own discs. If you fork this repository, mirror it or share builds with friends, the same
rules apply to you.

### Never distribute any of these

| What | Why it is Rockstar's or Microsoft's |
| --- | --- |
| Disc images (ISO), extracted disc folders, `default.xex` / `default.xexp`, `.rpf` archives, install packages | the game itself |
| Title updates (`tu00000009_00000000`, `update.rpf`), or links to sites that host them | the game's executable and data |
| Extracted assets: models, textures, audio, maps, scripts, text | the game's data |
| **The generated C++** (`app/generated/`, the files the code generator writes) | a mechanical translation of the game's code is still the game's code |
| **The NRO or an NSP**, or any other binary with the game linked in | compiled game code |
| **Game shaders in any form**: the originals, HLSL, SPIR-V, GLSL, DKSH, shader packages and caches | translated game code |
| Your game folder on the SD card, saves, memory dumps, GPU captures and logs that contain game memory | game data |

### Rules for working on the code

- **Never use the leaked Rockstar source code**, not even for names, comments or structure. Work only from your own
  analysis of your own copy of the game.
- Don't commit anything game-derived, even for a moment. Git history is permanent, and a deleted file stays
  downloadable from old commits.
- Function addresses, sizes and hook names are your own analysis and are fine. Code copied from the game is not,
  including code pasted from a disassembly or from the generated C++.

### Why this matters

- **The GPL can't help you here.** The GNU GPL covers *our* code. It gives no rights to Rockstar's or Microsoft's
  work, because nobody here owns it. Sharing a build with the game inside is copyright infringement by whoever shares
  it, whatever license file sits next to it.
- **Recompiling isn't a clean room.** The recompiler's output is the game's code in another form. You may make it from
  a copy you own; you may not hand it to someone else.
- **One bad mirror can end the project for everyone.** A takedown aimed at a build with game content can take this
  repository with it.

If you find game content in this repository or in a fork that links here, please open an issue (without attaching the
content) so it can be removed.

## License and legal

This project is free software under the **GNU GPL, version 3 or later** (`LICENSE`). Bundled third-party components
keep their own licenses: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

No Rockstar Games or Microsoft code, data, shaders or title-update files are in this repository, and the project never
used leaked source code. What you make from your own discs is for you alone: don't share your game folder or your
NRO.

Grand Theft Auto V is a trademark of Take-Two Interactive Software. This project is not affiliated with or endorsed by
Rockstar Games, Take-Two Interactive, Microsoft or Nintendo.

## Credits

The code we built on, and whose licences ask for these notices; all of them are in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

- [gtav-nx](https://github.com/LoLrD/gtav-nx) (LoLrD), from [gtav-recomp](https://github.com/andrewnakas/gtav-recomp)
  (Andrew Nakas): the GTA V recompilation.
- [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) and
  [katamari-nx](https://github.com/ChanseyIsTheBest/katamari-nx), [reNut](https://github.com/masterspike52/reNut),
  [ReXGlue](https://github.com/rexglue/rexglue-sdk), [plume](https://github.com/renderbag/plume),
  [XenosRecomp](https://github.com/hedge-dev/XenosRecomp), [devkitPro](https://devkitpro.org) and deko3d.
- [blacklight_reswitch](https://github.com/lemasterxar5/blacklight_reswitch) and lsfg-deko3d: the LSFG runtime and
  shader preparer. Lossless Scaling is THS's; this project is not affiliated with it.
- [Reshade-Asynchronous-Reprojection](https://github.com/xPoiler/Reshade-Asynchronous-Reprojection): the reference for
  SwitchWarp (planned).
