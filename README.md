<p align=center><img src="icon.jpg" width=256 alt=""></p>

<h1 align=center>UnleashedRecomp-NX</h1>

<p align=center>Sonic Unleashed (Xbox 360) on the Nintendo Switch, as homebrew: the Switch port of
<a href="https://github.com/hedge-dev/UnleashedRecomp">Unleashed Recompiled</a>.<br>
Version 2.0.1 by hedge-dev/ChanseyIsTheBest.</p>

## Install

Use the web installer with your own copy of the game for the Xbox 360 (US or EU; the Japanese one is not supported) and its
title update. The six adventure packs are optional but worth having: they bring better lighting for the whole game.
**https://chanseyisthebest.github.io/unleashed-nx-installer/**

It makes the whole `switch/UnleashedRecomp/` folder for your SD card, in your browser: nothing is uploaded. It makes the
game's shaders for the Switch, re-encodes the movies to H.265 and the music and voices to Opus, and leaves everything else as
it is, so the game takes about 7.3 GB with all packs. How to get the files from an Xbox 360: from its
[hard drive](docs/DUMPING-en.md) or over [USB](docs/DUMPING-USB-en.md).

**From 1.0.0:** the NRO holds no shaders of the game any more. It needs `unleashed_shaders.bin` beside it, which the installer
makes, and says so if the file is missing. `config.toml` and the `save` folder stay as they are.

Start it as an application, not from the album: there a program gets too little memory.

## Features

- The whole game with its title update, and the adventure packs when you have them.
- A native Switch renderer (deko3d) in place of the Vulkan driver of 1.0.0: the 3D image at 1280x720 handheld, and at 1600x900
  on the TV, which MAKO enlarges to 1080p.
- In the options menu: the resolution, anti-aliasing (CMAA2, SMAA or FXAA, also together with MSAA), the upscaler (MAKO,
  FSR 1, bilinear or nearest) and its sharpness, frame generation (LSFG, with your own Lossless Scaling), rumble strength and
  the left stick's dead zone.
- Unleashed Recompiled's own additions: achievements, the menus in the game's six languages, and Xbox or PlayStation button
  icons.
- 23 of the busiest functions of the game's main thread are written by hand for the Switch's processor, checked against the
  game's own code on the console.
- The code generator, the machine-made copies of the busiest functions and the memory predictor of
  [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base).
- Built with PGO and LTO, trained on the console; no log files unless `SwitchLog` is on.

## Known problems

- A shader that is not in the installer's set is made on the console when it first appears. It is kept in `cache`.
- The bugs of the original game are still there; see the
  [original project's list](https://github.com/hedge-dev/UnleashedRecomp#known-issues).

## Building

This repository holds no game files: the build makes the recompiled code and the shaders from your own copy.
[docs/SWITCH-DEKO3D.md](docs/SWITCH-DEKO3D.md) describes the renderer, the build and the training, and every finding of this
version; [docs/SWITCH-PERFORMANCE.md](docs/SWITCH-PERFORMANCE.md) has the work up to 1.0.0. For the PC versions use the
[original project](https://github.com/hedge-dev/UnleashedRecomp).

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
- **ChanseyIsTheBest**: this version, and the base its renderer, generator and tools come from.
- **[deko3d](https://github.com/devkitPro/deko3d)** and **[uam](https://github.com/devkitPro/uam)** by fincs, **[devkitPro](https://devkitpro.org)**,
  **[switchbrew](https://github.com/switchbrew/libnx)** and **[plume](https://github.com/renderbag/plume)**: what it runs on.
- **[reNut and masterspike52](https://github.com/masterspike52/reNut)**, **[Tom Clay](https://github.com/rexglue/rexglue-sdk)**
  (ReXGlue), **[Eugenio Segala](https://github.com/eugeniosegala/MAKO)** (MAKO), **[Intel](https://github.com/GameTechDev/CMAA2)**
  (CMAA2), PalindromicBreadLoaf (lsfg-deko3d), **[StevensND](https://github.com/StevensND)** and the others in
  [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- **[Mr-Wiseguy](https://github.com/Mr-Wiseguy)** ([N64: Recompiled](https://github.com/N64Recomp/N64Recomp)),
  **[xenia-project](https://github.com/xenia-project/xenia)**, **[Katlin Daigler](https://katlindaigler.carbonmade.com)**,
  **[ocornut](https://github.com/ocornut)** ([Dear ImGui](https://github.com/ocornut/imgui)) and
  **Raymond Chen** ([The Old New Thing](https://devblogs.microsoft.com/oldnewthing/)), whom the original project thanks.

## Legal

No affiliation with SEGA, Microsoft or Nintendo. Sonic Unleashed and its characters are trademarks of SEGA. You must provide
your own legally obtained copy of the game. Running homebrew requires custom firmware, which violates Nintendo's terms of
service and can get a console banned.

The source code is under the GPL-3.0 License ([COPYING](COPYING)), like the project it is made from.
