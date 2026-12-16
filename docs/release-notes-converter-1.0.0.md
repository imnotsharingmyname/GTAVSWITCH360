# GTAVSWITCH360 Converter 1.0.0 for macOS

Turn **your own** Xbox 360 copy of GTA V into a ready-to-copy Switch SD-card folder: the game, its shader cache, LSFG
frame generation (30 → 60) and a HOME menu icon.

**This download contains no game, no game code, no Lossless Scaling files and no keys.** It is a small app that
downloads the GTAVSWITCH360 source and builds everything on your Mac from files you own.

## What you need

- A Mac with Apple silicon (M1 or later), macOS 14 or later, 16 GB of memory, about 50 GB free.
- Apple's command line tools: in Terminal, `xcode-select --install`.
- [Homebrew](https://brew.sh), then: `brew install cmake ninja python git node`
- [OrbStack](https://orbstack.dev) (or Docker Desktop), running.
- Your GTA V Xbox 360 Install and Play disc images (`.iso`) and Title Update 27 (`tu00000009_00000000`).
- Optional: `Lossless.dll` from your own Lossless Scaling 3.2.2 or later (frame generation), and your console's
  `prod.keys` dumped with Lockpick_RCM (HOME menu icon).

## Install

1. Unzip `GTAVSWITCH360-Converter-macOS-1.0.0.zip` and move **GTAVSWITCH360 Converter** to Applications.
2. The app is not notarised by Apple. The first time, **right-click it › Open › Open** (or System Settings › Privacy &
   Security › Open Anyway).
3. Choose your files, press **Convert**. The first conversion takes 1-3 hours; later ones take minutes.
4. Copy the output folder to your SD card and follow its "how to install" file.

The source and its build caches are kept in `~/Library/Application Support/GTAVSWITCH360/source` (about 40 GB after
the first build). Delete that folder to free the space.

## Checksum

SHA-256 of the zip: see `GTAVSWITCH360-Converter-macOS-1.0.0.zip.sha256`.
