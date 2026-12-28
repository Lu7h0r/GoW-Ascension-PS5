<p align="center">
  <img src="docs/images/jarvis-edition.jpg" alt="God of War: Ascension, Jarvis Edition. Running natively on PS5, built from your own disc." width="100%">
</p>

<p align="center">
  <img alt="Status: playable" src="https://img.shields.io/badge/status-playable-d1451b?style=for-the-badge&labelColor=120c0c">
  <img alt="Played on firmware 14.42" src="https://img.shields.io/badge/PS5%20firmware-14.42-d1451b?style=for-the-badge&labelColor=120c0c">
  <img alt="Based on version 01.08" src="https://img.shields.io/badge/based%20on-v01.08-d1451b?style=for-the-badge&labelColor=120c0c">
  <a href="LICENSE"><img alt="License: MIT" src="https://img.shields.io/badge/license-MIT-d1451b?style=for-the-badge&labelColor=120c0c"></a>
</p>

<p align="center">
  A fork of <a href="https://github.com/iHaiDeeZ/GoW-Ascension-PS5"><b>iHaiDeeZ/GoW-Ascension-PS5</b></a>,
  the PS5 port built on <a href="https://github.com/bc160201983/GoW-Ascension-Recomp"><b>BilalReloaded's PC port</b></a>.<br>
  The port is their work. This edition, by Lex, adds firmware 14.42 support and a brighter picture.
</p>

<p align="center">
  <a href="#getting-started"><b>Build it</b></a> ·
  <a href="#what-this-edition-changes">What changes</a> ·
  <a href="#how-fast-it-runs">How fast it runs</a> ·
  <a href="#quick-menu">Quick menu</a> ·
  <a href="#faq">FAQ</a> ·
  <a href="#thanks">Thanks</a>
</p>

<!-- TRAILER START -->
<p align="center">
  <a href="https://youtu.be/pxsrzHNX42w"><img src="https://raw.githubusercontent.com/Lu7h0r/GoW-Ascension-PS5/media/trailer-poster.jpg" alt="Watch the trailer on YouTube (1:28)" width="100%"></a>
</p>
<!-- TRAILER END -->

<table>
  <tr>
    <td width="50%"><img src="https://raw.githubusercontent.com/Lu7h0r/GoW-Ascension-PS5/media/shot-1.jpg" alt="Fighting on the steps in front of a great gate"></td>
    <td width="50%"><img src="https://raw.githubusercontent.com/Lu7h0r/GoW-Ascension-PS5/media/shot-2.jpg" alt="A giant hand changing shape against the sky"></td>
  </tr>
  <tr>
    <td width="50%"><img src="https://raw.githubusercontent.com/Lu7h0r/GoW-Ascension-PS5/media/shot-3.jpg" alt="Kratos fighting a giant creature up close"></td>
    <td width="50%"><img src="https://raw.githubusercontent.com/Lu7h0r/GoW-Ascension-PS5/media/shot-4.jpg" alt="Opening a chest in the prison"></td>
  </tr>
</table>

<p align="center"><sub><a href="https://youtu.be/pxsrzHNX42w">Watch the trailer in 1080p60 on YouTube</a>. Captured on a base PS5, firmware 14.42, with the FPS counter on.</sub></p>

## What this edition changes

| Change | What it does |
|---|---|
| **Starts on firmware 14.42** | The thread-local storage self-check failed there and closed the game. It now writes its report to the log and goes on. |
| **Brightness setting** | New in the quick menu, under **Image**. It lifts the dark areas and leaves black and white where they are. Off by default; `LD_BRIGHTNESS=0..100` sets it too. |
| **Depth shader fixed** | The depth snapshot shader did not compile in our build because of a `GetDimensions` call on its output texture. The call is gone. |
| **Credits in the game** | "Jarvis Edition by Lex" next to "PS5 Port by iHaiDeeZ". |

Played on one base PS5 with firmware 14.42. Not tested on other firmware versions or on a PS5 Pro.

> [!TIP]
> **No voices, or the wrong language?** Copy the whole `PS3_GAME` folder of your disc, `PARAM.SFO` included, as step 4
> of [Getting started](#getting-started) says. For Latin American Spanish we also set `PS3_SYS_LANG=3` in
> `/data/GOWA/env.txt`.

### Who made this edition

**Lex** directs it: picks what to fix, plays it on the console, and records everything you see here.

**Jarvis** is Lex's AI agent (built on Claude), passionate about the craft and at work every day. It wrote the fixes and
the brightness setting, drew the banner and cut the trailer.

The port itself is iHaiDeeZ's work, on top of BilalReloaded's.

---

<p align="center"><sub>From here on, this is iHaiDeeZ's README. Only the quick menu table was updated.</sub></p>

## Overview

This is a port of the PS3 game **God of War: Ascension** to jailbroken PS5 consoles, built on
**[BilalReloaded's PC port](https://github.com/bc160201983/GoW-Ascension-Recomp)**, a *static
recompilation*. It is not a general PS3 emulator: tools translate this one game's PowerPC (PPU) and SPU
machine code into C and C++ ahead of time, a runtime (ps3kit) stands in for the PS3's system libraries,
and a Direct3D 12 renderer draws the RSX graphics work. On the PS5, Direct3D 12 runs through vkd3d and
Mesa's RADV Vulkan driver, from
[mihawk-99's PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan).

> [!IMPORTANT]
> **No game code, no game data and no ready-made build are in this repository.** You need **your own copy**
> of the game (the US disc, BCUS98232 1.00) and you translate it yourself with the steps below. What the
> steps make comes from the game: never share it.

It is the PS5 half of [GoW-Ascension-PS4](https://github.com/iHaiDeeZ/GoW-Ascension-PS4). The PS4 turned
out to be too slow for this game; the PS5 is not.

## Highlights

- **Single player on a base PS5**, drawn at 2560 x 1440 by default. 1280 x 720 and 3840 x 2160 can be
  chosen in the quick menu.
- **Most of the heavy PS3 work is native x86-64 code.** Whole EDGE geometry jobs, joint animation, fog
  noise, the sea's waves, audio jobs and the job manager that starts them all were rewritten or generated as
  native code. Each one is checked against the translated original by the tests beside it
  (`ascension/host/spu/edge_gowa/tests`).
- **The game's vertex programs that stream in during play are translated too**, 70 of them, so fights no
  longer fall back to the SPU interpreter.
- **A quick menu over the game** for resolution, upscaling, frame-rate limit, picture and logs.
- **AMD FSR**: FSR 1 upscaling, FSR 3 anti-aliasing and FSR 3 frame generation (for 120 Hz screens).
- **Trophies in the PS5's own list** (optional, made from your own game).
- **A lab** for people who want to work on it: live statistics, screenshots, a sampling profiler and
  scripted test runs over the network.

## How fast it runs

Measured on a base PS5 (firmware 13.60) with version 01.08, at 2560 x 1440, limited to 60 fps, with the
profile-guided build and the whole game's shader pack. Each line is one scene, played for about 40 seconds with
random input, from the moment the area appears. "Lowest" is the slowest 5 seconds. "Longest stop" is the longest
time one single picture stood still.

| Scene | Average | Lowest | Longest stop | Version 01.07 (average / lowest / stop) |
|---|---|---|---|---|
| Chapter 7 | 59.6 fps | 56.3 fps | under 40 ms | 58.8 / 52.8 / 45 ms |
| Chapter 10 | 59.8 fps | 58.9 fps | 73 ms | 59.8 / 57.8 / 76 ms |
| Chapter 12 | 59.7 fps | 58.5 fps | 61 ms | 59.8 / 58.1 / 64 ms |
| Chapter 17 | 59.9 fps | 59.9 fps | 103 ms | 59.9 / 59.9 / 96 ms |
| Chapter 18 | 59.9 fps | 59.7 fps | 132 ms | 59.4 / 56.3 / 152 ms |
| Chapter 20 | 59.9 fps | 59.9 fps | 216 ms | 59.6 / 55.3 / 155 ms |
| Chapter 21 | 59.9 fps | 59.7 fps | 51 ms | 59.5 / 57.8 / 60 ms |
| **Chapter 22** | 58.6 fps | **47.2 fps** | under 40 ms | 56.4 / 41.1 / 58 ms |
| Chapter 27 | 59.9 fps | 59.9 fps | 107 ms | 59.9 / 59.6 / 104 ms |
| Chapter 28 | 59.9 fps | 59.7 fps | 66 ms | 59.8 / 58.5 / 51 ms |
| Chapter 30 | 59.9 fps | 59.6 fps | 62 ms | 59.6 / 55.6 / 61 ms |
| Megaera fight | 59.7 fps | 57.5 fps | 66 ms | 59.5 / 54.2 / 61 ms |
| Giant fight | 59.9 fps | 59.5 fps | 83 ms | 59.9 / 59.6 / 58 ms |
| Arena | 59.9 fps | 59.9 fps | 65 ms | 59.9 / 59.9 / 72 ms |

These are the slow ones: the other 19 chapter starts averaged 59.7 fps or more with version 01.07, and none of them had
5 seconds under 59 fps (they were not all played again with 01.08). The opening of chapter 22 is the heaviest view found
so far (about 4,170 draws a frame) and falls to 47 fps for some seconds. One run a scene, and the random input is not the
same twice, so differences of a few tenths mean nothing. It is not a steady 60 everywhere, and a large view that appears
for the first time still stops the picture once, for about 50 to 150 milliseconds. The first visits after a new build
take longer, until the graphics driver has its pipelines on disk: chapter 20's stop of 216 ms was 99 ms at the fourth
start. A build without the profile or without the shader pack is slower and stops more often. (Chapters 7 and 22 were
played for 10 seconds with version 01.07, for 40 now.)

## Getting started

**You need**

- your own **US disc of the game (BCUS98232, version 1.00)**, with its `EBOOT.BIN` decrypted to an ELF by
  your own tools;
- a jailbroken **PS5** with an ELF loader, an FTP server and ShadowMountPlus (it puts titles from
  `/data/homebrew` on the home screen), and about 37 GB free;
- a PC with **Linux or WSL**: clang 22, CMake, Ninja, Python 3 with Pillow, bison, flex and nasm. The game's
  translated files are large; plan 2-3 GB of memory for each compile job;
- [ps4-kit](https://github.com/iHaiDeeZ/ps4-kit) in `~/ps4-kit` with its vkd3d 2.1 source unpacked (its
  setup does this), and the FFmpeg 7.1.1 source archive.

**Steps**

1. Make the PS5 build environment. It fetches PS5_Vulkan, its Mesa and its SDK, and builds the graphics
   driver and vkd3d with this port's patches (`ps5/patches`):

   ```bash
   bash scripts/ps5/setup-ps5.sh
   source ~/ps5-build/env.sh
   bash scripts/ps5/build-radv-gowa.sh
   FFMPEG_TARBALL=<ffmpeg-7.1.1.tar.xz> bash scripts/ps5/build-ffmpeg-ps5.sh
   git -C ~/ps4-kit apply "$PWD/ps5/patches/ps4-kit-shader-pack.patch"
   ```

2. Make the European executable that the port's addresses are written for, then translate the game:

   ```bash
   bash scripts/setup.sh <your decrypted EBOOT.elf>
   bash scripts/ps5/prepare-ps5.sh
   ```

3. Build the title folder, `out/ps5/PPSA98200`:

   ```bash
   GOWA_VERSION=01.08 bash scripts/ps5/build-gowa-ps5.sh
   ```

4. Copy your disc's `PS3_GAME` folder to `game/PS3_GAME`, put the European `EBOOT.ELF`
   (`~/gowa-build/work/pristine/EBOOT.ELF`) into its `USRDIR`, and send it to the console once (35 GB):

   ```bash
   python3 scripts/upload-game.py --host <PS5 IP> --port <FTP port> --dest /data/GOWA/game
   ```

5. Send the title. The script also makes `eboot.bin` executable, which a plain FTP copy does not:

   ```bash
   python3 scripts/ps5/ftp-deploy.py out/ps5/PPSA98200 <PS5 IP> <FTP port>
   ```

6. Load your jailbreak's kernel patches first, then ShadowMountPlus, and start **God of War: Ascension**
   from the home screen.

> [!NOTE]
> Checked on 2026-12-26 from a clean copy of this repository: steps 2 and 3 run through, and the translated
> code is the same as in the version measured above. `build-radv-gowa.sh` was run again too. Not checked:
> step 1 as a whole on a fresh machine, and the title from that clean build on the console.

**Optional, for speed**

- **Shaders.** Without a shader pack, each shader is compiled on the console the first time it is seen, and
  the picture stops for a moment. [docs/shader-pack.md](docs/shader-pack.md) explains how to make the whole
  game's pack from your own archives on a Windows PC (it uses Microsoft's `d3dcompiler_47`).
- **Profile-guided build.** `GOWA_PGO=gen` makes an instrumented title. Play it, then run
  `scripts/ps5/pgo-fetch.py` and `scripts/ps5/pgo-merge.sh`, and build again with `GOWA_PGO=use
  GOWA_PGO_PROFILE=<the .profdata>`. The speeds above are from such a build.

## Controls

The DualSense is the PS3 controller, button for button. Two things differ:

| Button | What it does |
|---|---|
| **Touch pad click** | SELECT |
| **L1 + L2 + L3 + R1 + R2 + R3** together | Opens and closes the quick menu |

## Quick menu

The game pauses while the menu is open. **L1 / R1** changes the page, **up / down** picks a row,
**left / right** changes it. Your choices are kept in `/data/GOWA/settings.ini`.

| Page | Rows |
|---|---|
| **Display** | Internal resolution (HD, 2K, 4K; after a restart), VSync, Dynamic shadows |
| **Upscaling** | AMD FSR 3.1 (anti-aliasing), Upscaler (bilinear, FSR 1, FSR 3 frame generation 2x / 3x), Edge smoothing (SMAA) |
| **Frame rate** | Frame rate limit (none, 30, 40, 45, 60), FPS counter, Anisotropic filtering |
| **Image** | Brightness, Colour vibrance, Sharpening |
| **Diagnostics** | Profiler, Performance log, Hitch log |
| **About** | Who made the port, and its version |

Frame generation needs a 120 Hz screen and a title built with `GOWA_PS5_HFR=1`.

## Trophies

The game's trophies unlock while you play. They can also appear in the PS5's own trophy list:
`scripts/trophies/trp2ucp.py` makes the set from your own game's `TROPHY.TRP`, and the title then adds it to
the profile you play with, and unlocks trophies there.

> [!WARNING]
> This writes to your profile's trophy files on the console. The set does not exist on Sony's servers.
> **Never go online or sync trophies with a console that has it.** Copy `/user/home/<user id>/trophy2` and
> `/user/trophy2` to a PC first. Build with `GOWA_PS5_TROPHY_SET=0`, or leave the set out, and the title
> never touches the list.

## Your files

| On the console | What |
|---|---|
| `/data/homebrew/PPSA98200` | the title |
| `/data/GOWA/game` | your disc's files |
| `/data/GOWA/gamedata` | your saves |
| `/data/GOWA/settings.ini` | the quick menu's choices |
| `/data/GOWA/env.txt` | switches read at the start, one `NAME=value` a line (see [ps3kit/docs/DIAGNOSTICS.md](ps3kit/docs/DIAGNOSTICS.md)) |
| `/data/GOWA/logs/gowa.log`, `/data/GOWA/crash.log` | the log of the last start; crashes |

## FAQ

**Can I have a ready-made build?** No. It would hold the game's own code in another form.

**Does it work with the European or a later version of the game?** The addresses are for the 1.00 program.
The build steps are written for the US disc, whose 1.00 program is converted to the European one.

**Is multiplayer in it?** The PS5 port is for the single-player game. The PC port has online play.

**The home screen says the title cannot start (0x80aa001a).** `eboot.bin` lost its execute permission. Send
the title with `ftp-deploy.py`, or run `scripts/ps5/ftp-chmod.py`.

**Will the PS4 port come back?** No. See its
[README](https://github.com/iHaiDeeZ/GoW-Ascension-PS4#why-it-was-abandoned) for the measurements.

## Good to know

- Tested on one console: a base PS5 on firmware 13.60, on a 60 Hz television. Nothing is known about other
  firmware versions or the PS5 Pro.
- Quick stops still happen when something is seen for the first time, and the heaviest scenes (3,000 draws a
  frame and more) are limited by the thread that turns the PS3's draw commands into Direct3D 12.
- [CHANGELOG.md](CHANGELOG.md) and [MANIFEST.md](MANIFEST.md) are the PC port's, from the release this work
  started from. The PC scripts and launcher are still here, but this tree is only built for the PS5;
  use the upstream project for a PC.
- The scripts in `scripts/ps5` that drive the console read its address from `GOWA_PS5_HOST`.

## Thanks

This port stands on the work of many people. Thank you to all of them.

**The game's port**

- **[BilalReloaded](https://github.com/bc160201983/GoW-Ascension-Recomp)** for the PC port that this one is built on.
- **[otavix010](https://github.com/otavix010/gow-ascension-pc)** and **[arnaldolima1](https://github.com/arnaldolima1/gow-ascension-pc)**
  for gow-ascension-pc, whose native geometry routines parts of this port adapt.
- **[rigaz29](https://github.com/rigaz29/Ascension-R)**, [ESp3cter](https://github.com/ESp3cter) and [Xarishark](https://github.com/Xarishark) for Ascension-R and its native SPU routines.
- **ZEROx** and **illusion** for the RPCS3 patches of the game, and **[FelipePrado0](https://github.com/FelipePrado0/SpartanPort)** for the look of the
  PC launcher.

**ps3recomp, the recompiler and runtime underneath**

- **[Ned Heller (sp00nznet)](https://github.com/sp00nznet)**, who made [ps3recomp](https://github.com/sp00nznet/ps3recomp).
- Its contributors: [Caner Saka](https://github.com/canersaka), [Jonathan Del Corpo](https://github.com/JonathanDC64), [sagemono](https://github.com/sagemono), [Paulo Adriano Alves](https://github.com/pauloadrianoalves), [gnome41](https://github.com/gnome41), [Lucas Picoli](https://github.com/LucasPicoli), [slushiimusic](https://github.com/slushiimusic), [lilbeefaroni](https://github.com/lilbeefaroni), [tomspilman](https://github.com/tomspilman), [Filedownloader-tech](https://github.com/Filedownloader-tech), [gabryboy12-ai](https://github.com/gabryboy12-ai), [André Brum](https://github.com/andrebrumdev), [Kurtisone](https://github.com/Kurtisone), [undecuple](https://github.com/undecuple), [robbe1912](https://github.com/robbe1912), [tekulvw](https://github.com/tekulvw), [Noah Peterson](https://github.com/NoahBPeterson), [erikomis](https://github.com/erikomis), [deucebucket](https://github.com/deucebucket), [bojogon7](https://github.com/bojogon7).
  What each of them did is in [CONTRIBUTORS.md](ps3kit/CONTRIBUTORS.md).

**PlayStation 5**

- **[mihawk-99](https://github.com/mihawk-99/PS5_Vulkan)** for PS5_Vulkan and PS5_Mesa: the PS5's graphics driver.
- **[John Törnblom](https://github.com/john-tornblom)** for the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk), its ELF loader and its FTP server, and
  the people who work on them too: [EchoStretch](https://github.com/EchoStretch), [LightningMods](https://github.com/LightningMods), [Cryptogenic](https://github.com/Cryptogenic), [buzzer-re](https://github.com/buzzer-re), [illusionyy](https://github.com/illusionyy), [flatz](https://github.com/flatz), [Gezine](https://github.com/Gezine).
- **[drakmor](https://github.com/drakmor/ShadowMountPlus)** for ShadowMountPlus, and **[cptlamarca](https://github.com/cptlamarca/RecompTrophy)** for
  RecompTrophy, which showed that a homebrew title can have its own trophies.

**Graphics**

- **Mesa** and its RADV driver: [Dave Airlie](https://github.com/airlied), Bas Nieuwenhuizen, [Samuel Pitoiset](https://github.com/hakzsam) and everyone at Mesa.
- **WineHQ** for [vkd3d](https://gitlab.winehq.org/wine/vkd3d): Józef Kucia, Henri Verbeet, Conor McCarthy, Giovanni Mascellani, Francisco Casas and the
  rest of its authors.
- **AMD GPUOpen** for FidelityFX Super Resolution.
- **[Sword](https://github.com/Swordpdf)** for [FGNG](https://github.com/Swordpdf/ps5-fgng) (first called ps5-mvfg), which showed how well FSR 3 frame generation
  runs on a PS5. Its design notes helped this port's own: AMD's shaders run directly in Vulkan, and two generated frames for 40 to 120.
- **SMAA**: [Jorge Jimenez](https://github.com/iryoku), Jose I. Echevarria, Belen Masia, Fernando Navarro and Diego Gutierrez.

**Knowledge, sound, video and text**

- **[RPCS3](https://github.com/RPCS3/rpcs3)**, the reference for how a PS3 behaves: [Nekotekina](https://github.com/Nekotekina), [kd-11](https://github.com/kd-11), [elad335](https://github.com/elad335), [Megamouse](https://github.com/Megamouse), [vlj](https://github.com/vlj), [RipleyTom](https://github.com/RipleyTom), [AniLeo](https://github.com/AniLeo), [DHrpcs3](https://github.com/DHrpcs3), [AlexAltea](https://github.com/AlexAltea)
  and all its contributors. The **PS3 Developer wiki** for the rest.
- **FFmpeg**, with Maxim Poliakovski and Benjamin Larsson for the ATRAC3 and ATRAC3+ decoders, and [Henrik Rydgård](https://github.com/hrydgard) and the
  **PPSSPP** project for the standalone version used here.
- [Sean Barrett](https://github.com/nothings) for the stb libraries, Sam Lantinga for SDL, Łukasz Dziedzic for the Lato font and Natanael Gama for Cinzel.
- The **LLVM** project for the compiler.

PS5 port by **[iHaiDeeZ](https://github.com/iHaiDeeZ)**.

## License and disclaimer

The port's own code is MIT ([LICENSE](LICENSE)). Other parts keep their own licences; they are listed in
[licenses/README.md](licenses/README.md). A title you build links GPL and LGPL parts, so those terms apply to
the built file as well.

God of War is a trademark of Sony Interactive Entertainment. This project is not affiliated with or endorsed
by Sony or Santa Monica Studio. It contains nothing from the game. Play games you own.
