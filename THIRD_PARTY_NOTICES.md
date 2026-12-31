# Third-party notices of the Switch version

Unleashed Recompiled is by hedge-dev (GPL-3.0, [COPYING](COPYING)); the README names its authors. The Switch port began with
NaGaa95's [UnleashedRecomp-NX](https://github.com/NaGaa95/UnleashedRecomp-NX). What 2.0.0 adds of others' work:

| Component | Where | License |
|---|---|---|
| [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) by ChanseyIsTheBest, whose own notices name everyone behind it: the deko3d back end, the shader tools, the code generator, the machine copies, the memory predictor, the media formats | `thirdparty/plume-deko3d`, `tools/deko3d`, `tools/base-codegen`, `UnleashedRecompLib/base`, `UnleashedRecomp/media` | GPL-3.0 |
| [ReXGlue](https://github.com/rexglue/rexglue-sdk) by Tom Clay and contributors, built on [Xenia](https://xenia.jp): the generator's origin and its headers | `UnleashedRecompLib/base` | BSD-3-Clause |
| [plume](https://github.com/renderbag/plume) by renderbag | `thirdparty/plume-deko3d` | MIT |
| [deko3d](https://github.com/devkitPro/deko3d) and [uam](https://github.com/devkitPro/uam) by fincs, with Mesa's GLSL compiler and the nouveau code generator | linked; `thirdparty/uam` | zlib; Mesa: MIT and others, in its files |
| [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) by the Khronos Group and contributors | `thirdparty/spirv-cross` | Apache-2.0 or MIT |
| [CMAA2](https://github.com/GameTechDev/CMAA2) by Filip Strugar, Copyright (c) 2018 Intel Corporation; its passes written anew for the Switch | `thirdparty/cmaa2`, `UnleashedRecomp/gpu/deko3d_cmaa2.*` | Apache-2.0 |
| [SMAA](https://www.iryoku.com/smaa/) by Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro and Diego Gutierrez | `thirdparty/smaa` | MIT |
| [MAKO Scaler](https://github.com/eugeniosegala/MAKO), Copyright (C) 2025-2026 Eugenio Segala and contributors | `UnleashedRecomp/gpu/deko3d_upscale.*` and its shaders | GPL-3.0-or-later |
| [FidelityFX](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) Super Resolution, Copyright (c) Advanced Micro Devices, Inc. | `thirdparty/fidelityfx` | MIT |
| lsfg-deko3d by PalindromicBreadLoaf, from NaGaa95's Cemu-nx; the shader cache made on the console, after nfsmw-nx by StevensND and its contributors. Lossless Scaling itself is THS's; nothing of it is here, and frame generation needs the player's own copy | `thirdparty/lsfg-deko3d`, `UnleashedRecomp/gpu/lsfg` | GPL-3.0; [LICENSE](thirdparty/lsfg-deko3d/LICENSE) |
| [FFmpeg](https://ffmpeg.org) with averne's nvtegra back end, for the movies | linked; `thirdparty/nxvideo` | LGPL-2.1-or-later and GPL-2.0-or-later |
| [Opus](https://opus-codec.org) by Xiph.Org and others, through SDL_mixer | linked | BSD-3-Clause |
| [LZ4](https://github.com/lz4/lz4) by Yann Collet; [ZXC](https://github.com/hellobertrand/zxc) by Bertrand Lebonnois, with [rapidhash](https://github.com/Nicoshev/rapidhash) by Nicolas De Carli | `thirdparty/lz4`, `thirdparty/zxc` | BSD-2-Clause; BSD-3-Clause; MIT |
| [libnx](https://github.com/switchbrew/libnx) by switchbrew; [devkitPro](https://devkitpro.org)'s toolchain and libraries | linked | ISC; as each names it |

The other libraries are the original project's, in `thirdparty` and `tools` with their licenses. The game, its name and its artwork
are SEGA's; no file of the game is in this repository.
