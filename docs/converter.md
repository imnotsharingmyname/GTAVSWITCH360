# The GTAVSWITCH360 converter (macOS)

A Mac app that turns **your own** Xbox 360 GTA V into an SD-card folder for a Switch with Atmosphère. It runs the
build of [building-gtav.md](building-gtav.md) section 2a for you, then adds LSFG frame generation and the HOME menu
icon.

| You choose | What it is for |
| --- | --- |
| **Xbox 360 game files** | A folder with the Install disc image (`*Install*.iso`), the Play disc image (`*Play*.iso`) and Title Update 27 (`tu00000009_00000000`), anywhere below it. A folder already laid out as in building-gtav.md section 1 works too. |
| **Lossless.dll** (optional) | Lossless Scaling 3.2.2 or later, from your own Steam copy (`steamapps/common/Lossless Scaling/Lossless.dll`). Older versions (3.2.1) carry no SPIR-V shaders and are refused. Without it: no frame generation. |
| **prod.keys** (optional) | Your console's keys, dumped on your Switch with Lockpick_RCM. Used only to sign the HOME menu icon (`gtav-nx.nsp`); never copied anywhere. Without it: start the game from the Homebrew Menu (hold R on any game). |
| **Output folder** | Where the SD-card files go. The SD card itself works. |

## What you need on the Mac

- Apple silicon, 16 GB of memory, about 40 GB free for the first build.
- Xcode command line tools (`xcode-select --install`), [Homebrew](https://brew.sh) with
  `brew install cmake ninja python git node`, and [OrbStack](https://orbstack.dev) (or Docker Desktop) running.

## Getting the app

**Ready-made:** download `GTAVSWITCH360-Converter-macOS-<version>.zip` from the repository's Releases page. It holds
only the app; on its first run it downloads this source to `~/Library/Application Support/GTAVSWITCH360/source` and
builds there (about 40 GB after the first build). It is not notarised: open it the first time with right-click › Open.

## Building the app yourself

```bash
tools/converter/app/build_launcher.sh             # runs this checkout; installed to ~/Applications
tools/converter/app/build_launcher.sh --release   # the release zip, in out/release/
```

The development build runs `tools/converter/convert.sh` from this checkout (build it again if you move the
repository); the release build downloads the source itself. The script works on its
own too:

```bash
tools/converter/convert.sh --xbox "~/Documents/GTA V XBOX" --lossless ~/Downloads/Lossless.dll \
  --keys ~/Documents/Keys/prod.keys --out /Volumes/SWITCH
```

## What it does

1. Checks the tools, and sets up the one-time ones (Python packages, glslang, SPIRV-Cross, uam, DXC).
2. Finds the two disc images and Title Update 27 and extracts them (`out/converter/gtav-data`, kept for later runs).
3. Translates the game's code, takes out and translates its shaders, compiles the shader cache and builds the Switch
   program in Docker (1-3 hours the first time; later runs redo only what changed).
4. Makes the LSFG shader cache from your `Lossless.dll` with blacklight_reswitch's preparer (`tools/converter/lsfg`,
   GPL-3.0, run in an empty Node VM with no file or network access).
5. Signs the HOME menu icon with your `prod.keys`, with the art of your own Play disc's dashboard tile.
6. Writes `switch/gtav-nx/` (the NRO, `deko3d_shaders.bin`, `data/`, `lsfg/Cache/`), `gtav-nx.nsp` and a short
   how-to-install text into the output folder. On a FAT32 or exFAT card it removes the Mac's `._` files.

Each step's log is in `out/converter/logs/`.

## Keep the output to yourself

The output folder holds files from your discs, shaders made from your `Lossless.dll` and a program signed with your
console's keys. None of it may be uploaded, shared or published, and none of it is ever written inside the repository's
tracked files.
