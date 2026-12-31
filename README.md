<p align=center><img src="icon.jpg" width=256 alt=""></p>

<h1 align=center>UnleashedRecomp-NX</h1>

<p align=center>Sonic Unleashed (Xbox 360) on the Nintendo Switch, as homebrew: the Switch port of
<a href="https://github.com/hedge-dev/UnleashedRecomp">Unleashed Recompiled</a>.<br>
Version 1.0.0 by hedge-dev/ChanseyIsTheBest.</p>

## Install

You need your own copy of the game for the Xbox 360 (US or EU; the Japanese one is not supported) and its title update. The
six adventure packs are optional but worth having: they bring better lighting for the whole game. How to get the files from an
Xbox 360: from its [hard drive](docs/DUMPING-en.md) or over [USB](docs/DUMPING-USB-en.md).

1. Install the game on a PC with [Unleashed Recompiled](https://github.com/hedge-dev/UnleashedRecomp/releases/latest). Its
   installer checks your files and makes the folders `game`, `update`, `patched` and, with the packs, `dlc`.
2. Copy those folders to the SD card, and put `UnleashedRecomp.nro` from the
   [releases page](https://github.com/ChanseyIsTheBest/UnleashedRecomp-NX/releases/latest) beside them:

   ```
   sdmc:/switch/UnleashedRecomp
   ├── UnleashedRecomp.nro
   ├── game
   ├── update
   ├── patched
   └── dlc        (optional)
   ```

3. Start it as an application, not from the album: there a program gets too little memory.

Any other folder of the SD card works too. To update an installed copy, replace the NRO: `config.toml` and the `save` folder
stay as they are. If a new version misbehaves, delete its `cache` folder.

## Features

- The whole game with its title update, and the adventure packs when you have them.
- Handheld at 648 lines on the 720p screen and docked at 864 on 1080p output. The Resolution Scale option is kept for each of
  the two.
- Unleashed Recompiled's own additions: the options menu, achievements, the menus in the game's six languages, and Xbox or
  PlayStation button icons.
- Sixteen rounds of performance work measured on the console, which leave the picture as it was
  ([docs/SWITCH-PERFORMANCE.md](https://github.com/ChanseyIsTheBest/UnleashedRecomp-NX/blob/switch-1.0.0/docs/SWITCH-PERFORMANCE.md)).
  Nearly every change has a switch of its own in `config.toml`.
- Built with PGO and LTO, trained on the console; no log files unless `SwitchLog` is on.
- Handheld it asks for the 460.8 MHz GPU profile that commercial games use too (`SwitchHandheldGpuBoost`).

## Known problems

- A shader that appears for the first time is made on the console, which can be a short stop. It is kept in `cache`.
- The bugs of the original game are still there; see the
  [original project's list](https://github.com/hedge-dev/UnleashedRecomp#known-issues).

## Building

This repository holds no game files: the build makes the recompiled code and the shaders from your own copy.
`tools/build-switch.sh` makes the NRO and names the tools and files it needs; the source code of 1.0.0 is on the branch
[switch-1.0.0](https://github.com/ChanseyIsTheBest/UnleashedRecomp-NX/tree/switch-1.0.0). The Vulkan driver is described in
[docs/SWITCH-MESA.md](https://github.com/ChanseyIsTheBest/UnleashedRecomp-NX/blob/switch-1.0.0/docs/SWITCH-MESA.md). For the PC
versions use the [original project](https://github.com/hedge-dev/UnleashedRecomp).

## Credits

- **[hedge-dev](https://github.com/hedge-dev)**: [Unleashed Recompiled](https://github.com/hedge-dev/UnleashedRecomp) itself, with
  [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) and [XenosRecomp](https://github.com/hedge-dev/XenosRecomp):
  [Skyth](https://github.com/blueskythlikesclouds), [Sajid](https://github.com/Sajidur78),
  [Hyper](https://github.com/hyperbx), [Darío](https://github.com/DarioSamo), [ĐeäTh](https://github.com/DeaTh-G),
  [RadiantDerg](https://github.com/RadiantDerg), [PTKay](https://github.com/PTKay),
  [SuperSonic16](https://github.com/thesupersonic16), [NextinHKRY](https://github.com/NextinMono),
  [LadyLunanova](https://linktr.ee/ladylunanova), [LJSTAR](https://github.com/LJSTARbird),
  [saguinee](https://twitter.com/saguinee), [Goalringmod27](https://linktr.ee/goalringmod27),
  M&M, [DaGuAr](https://twitter.com/TheDaguar),
  [brianuuuSonic](https://github.com/brianuuu) and [Kitzuku](https://github.com/Kitzuku). Who did what is in the
  [credits of the original project](https://github.com/hedge-dev/UnleashedRecomp#credits).
- **[NaGaa95](https://github.com/NaGaa95/UnleashedRecomp-NX)**: the Nintendo Switch port this one continues.
- **ChanseyIsTheBest**: this version, its performance work and its fixes.
- **[Mesa](https://www.mesa3d.org)** (the NVK Vulkan driver), **[devkitPro](https://devkitpro.org)**,
  **[switchbrew](https://github.com/switchbrew/libnx)** and **[plume](https://github.com/renderbag/plume)**: what it runs on.
- **[Mr-Wiseguy](https://github.com/Mr-Wiseguy)** ([N64: Recompiled](https://github.com/N64Recomp/N64Recomp)),
  **[xenia-project](https://github.com/xenia-project/xenia)**, **[Katlin Daigler](https://katlindaigler.carbonmade.com)**,
  **[ocornut](https://github.com/ocornut)** ([Dear ImGui](https://github.com/ocornut/imgui)) and
  **Raymond Chen** ([The Old New Thing](https://devblogs.microsoft.com/oldnewthing/)), whom the original project thanks.

## Legal

No affiliation with SEGA, Microsoft or Nintendo. Sonic Unleashed and its characters are trademarks of SEGA. You must provide
your own legally obtained copy of the game. Running homebrew requires custom firmware, which violates Nintendo's terms of
service and can get a console banned.

The source code is under the GPL-3.0 License ([COPYING](COPYING)), like the project it is made from.
