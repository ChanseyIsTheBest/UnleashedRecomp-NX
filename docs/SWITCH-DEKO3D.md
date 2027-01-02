# Unleashed Recompiled on deko3d

Started 29 December 2026. The Switch build draws through deko3d and nothing else. Release 1.0.0 drew through Vulkan, with
Mesa's NVK driver linked in; that renderer is gone from this branch, at the user's word ("What went with Vulkan"). The
original project's Direct3D 12 renderer for Windows is still here, not built or tested in this port.

## Study

### What the two sides have in common

* Both draw through plume (`RenderDevice`, `RenderCommandList`, ...). The base's `plume_deko3d` is one more back end
  behind that interface, with extra free functions (`Deko3D...`) for what the interface has no word for.
* Both translate Xenos shaders to HLSL and compile them with DXC to SPIR-V. The base goes on from there: SPIRV-Cross to
  GLSL, `deko3d_glsl.py` (rewrites it for uam), `deko3d_glsl_opt.py` (GLSL passes), a patched uam to DKSH.
* Both run recompiled PowerPC as `void sub_X(PPCContext& ctx, uint8_t* base)`.

### Renderer features

| Release 1.0.0 (Vulkan) | deko3d back end | Work |
|---|---|---|
| One bindless texture table, one sampler table (sets 0-3) | Image and sampler descriptor sets of the device; a handle is image id (20 bits) + sampler id << 20 | Sampler words in the shared constants are stored shifted by 20 |
| Constants as three dynamic uniform buffers in set 4 | Uniform buffer slots 0, 1, 2 | None: the slots are numbered in set order |
| Constants through buffer addresses (push constants) | None in graphics shaders | All shaders read the uniform buffers (`UNLEASHED_DEKO3D` in `shader_common.h`) |
| Specialization constants 0-3 | A variant: the same GLSL with the values defined, compiled by uam, kept in a DKSH cache | Variants have to be made ahead on the PC for a release |
| Y flip by the compiler (`-fvk-invert-y`) | Origin upper left set on the device | Shaders compiled without the flip |
| Relative constants through an address | Not possible that way | From the uniform buffer |
| Quad reads (`QuadReadAcrossX/Y`) in the alpha-test sinking | Fine derivatives give the same yes/no answer | Done in `shader_common.h` |
| Multisampled resolves | Multisampled textures bound by slot | Bound with `Deko3DBindFragmentTextures` |
| Conditional copies (read a word through an address) | A uniform buffer of the frame's words, in the vertex constants' slot for that draw | Done |
| Timestamps, dynamic depth bias, swap chain | Present | None |
| NVK's own fast paths, pipeline cache, driver switches | Not needed | Gone |
| LSFG through Vulkan | The base has its own deko3d LSFG | Gone; the base's in its place ("Frame generation") |

### Shaders

All of these numbers are of 29 December 2026 on the PC; they say that the chain works, not that the picture is right.

* The 1,385 translated game shaders: 1,385 compiled by uam (variant without specialization constants), no warnings,
  65 s with ten jobs. GLSL 88.7 MB unpacked, DKSH 9.2 MB.
* The port's 24 own shaders: 24 compiled (`tools/deko3d/app_shaders.py`).

### Running the base's generated code under this port's host

The function shape is the same, the direct calls differ only in name, and both keep guest memory at a base register. What
differs is the macros and the context (`REX_*` against `PPC_*`), so the base's generated code needs a header that maps
one onto the other, not a new host. The port replaces guest functions in 275 `GUEST_FUNCTION_HOOK`s, 28 stubs and 137
`PPC_FUNC`s; each is a strong symbol over a weak one, which the base's generated code also allows as long as a hooked
function is not inlined into its callers. The other way is to run the base's rules on this port's generated code. Which
one is better is measured in the CPU step.

Both work (29 December 2026). The base's generator takes this game's executable after four functions are named for it
(831411D0, 825A5E20, 831F0600, 831E9888), in 21 seconds, with five branches left unresolved (82C682C4 to 82C68394). Its
output and this port's are nearly the same text, so the second way was taken: it keeps every hook and native where it is.
See "The base's code rules".

### Moving the whole port onto the base

* Would bring: the base's runtime, reNut's renderer with all its render-thread work, future fixes by syncing.
* Would cost: the port's renderer (`video.cpp`, 14,989 lines) and what it does beyond the 360's (HDR of the menus,
  resolution scale, bicubic GI, motion blur, blur kernels, pipeline precompilation from the game's own model data), its
  2,260 lines of kernel, 549 of XAM, the installer, the achievement and options menus and about 7,600 lines of patches
  would have to be carried over or given up. reNut finds the game's Direct3D by hooking its functions: those addresses
  have to be found for this game first.
* So it is a second port, not a rebase, and its gain is only known once the shared parts (the deko3d back end, the
  shader work, the generated code) have been measured in this port.

### Recommendation

Keep the order asked for: the deko3d back end inside this port first, then the base's shader and GPU work on it, then the
generated code, then decide about the full move with measured numbers. Nothing in the study speaks against it: the back
end is self-contained and every shader of the game gets through the chain.

## The deko3d build

* `thirdparty/plume-deko3d`: the base's plume interface and deko3d back end, and `plume_deko3d_port.cpp`.
* `thirdparty/uam`: the base's patched uam, built as a library: the program compiles missing variants itself. It is
  compiled with `-ftls-model=local-exec`: with the default model its thread-local state crashed inside the program.
* `patches/XenosRecomp-deko3d.patch`: `XENOS_RECOMP_DEKO3D=1` makes the translator compile for deko3d.
* `tools/build-switch.sh` does everything, from the game's files to the NRO: it patches the submodules, builds the PC tools
  (`tools/deko3d/build_tools.sh`: SPIRV-Cross and uam), recompiles the game's code, makes the shaders and builds.
  `tools/deko3d/build.sh` is its last step alone, for working on the port.

### What went with Vulkan

Out of the sources: the NVK driver and its patches, plume's Vulkan back end, the MoltenVK, LSFG-VK and volk parts, the SPIR-V
app shaders and shader cache, and the driver's document (SWITCH-MESA.md). SPIR-V is still a step between the PC tools (DXC to
SPIRV-Cross); the program has none. The original project's Linux and macOS builds drew through Vulkan, so they are gone too.

These options are gone; a `config.toml` that still has them loads as before:

* `GraphicsAPI`: there is nothing to choose.
* `FrameGeneration` and its two settings: LSFG-VK was a Vulkan layer. An old config.toml may keep them, they are not read;
  the new ones have other names ("Frame generation").
* `SwitchConstantsUBO`, `SwitchIndexedConstantsFromMemory`: constants always come from uniform buffers.
* `SwitchNvkFastPaths`, `SwitchPreciseBarriers`, `SwitchZcullGreater`, `SwitchLinkVaryings`, `SwitchOperandReuse`,
  `SwitchMesaEnvironment`, `SwitchPipelineCacheSaveOnMiss`, `SwitchQueryResetPerQuery`: the driver's own.

The GPU profilers multiplied every time by 1.627 for the old driver's clock. The deko3d back end already gives nanoseconds,
so the first deko3d builds printed GPU times 1.627 times too high; that is corrected. A lost GPU's report goes into
`crash.log` as before, now from the back end's own lines (`GPU FAULT`).

Since 31 December 2026 `crash.log` (with `SwitchLog`) also has the ends that are no CPU exception and left nothing before:
`abort` (an exception that nobody catches, too), libnx's `diagAbortWithResult`, which is deko3d's way out as well, and the
game's own `KeBugCheck`. They take the place of the libraries' functions (`os/switch/crash_switch.cpp`), write what ended the
game, the result and the calls that led there, and then break as before, so that Atmosphère still writes its report.
`SwitchCrashTest` (0: off) ends the game on purpose after 30 s, to see that the report is written.

### Shader variants

A specialization constant is a `#define` in front of the GLSL; each set of values is a shader of its own.

| Constant | Meaning |
|---|---|
| 0 | `g_SpecConstants` of the vertex shader |
| 1-3 | Vertex outputs that the pixel shader does not read (72 bits) |
| 4 | `g_SpecConstants` of the pixel shader |
| 909 | Early depth test for pixel shaders that discard (`SwitchDeko3DEarlyZ`) |

Each value is masked with the bits its GLSL tests, so that two pipelines that differ only in a bit a shader ignores
share one variant. `tools/deko3d/game_shaders.py` runs the whole chain for the game's shaders (SPIR-V, GLSL, passes,
packed file, variants) from its archive alone; `--from` starts it in the middle. The variants made on the PC are in the
prebuilt cache (`SwitchDeko3DPrebuiltShaders`): 8,748 of them, 21.6 MB packed. A variant missing there is compiled on the
console while a draw waits, and logged (`SwitchDeko3DLogMisses`: `uam: BLOCKING` in `stderr.log`). The few that no list
of the game's leads to are named in `tools/deko3d/variants.py` (`ASKED`); add new ones there.

Two options that are off by default on the Switch are not in the package: `GITextureFiltering = "Bicubic"` (`variants.py
--bicubic` adds it) and transparency anti-aliasing with MSAA. The picture is right with them, but the first use of a shader waits
for its compile: 117 in a first run of 150 seconds with both, none with the default settings. They are kept in
`cache/deko3d_shaders.bin` for the next start.

The PC's uam has to be the one the program is built with. `tools/deko3d/build_tools.sh` builds it from this tree. The
variants were first made with an older one: with this tree's, 1,097 of 8,744 are smaller and none is larger (1.11 % less
code in all).

The GLSL passes in use are `PASSES` in `tools/deko3d/pack_shaders.py`, the one place that switches them; taking a name out and
packing again (`game_shaders.py --from pack`) is the way back. The base's (`deko3d_glsl_opt.py`):

| Pass | What it does |
|---|---|
| `negabs` | `-abs(x) > 0`, the Xbox 360 compiler's way to write a zero, is false. The compiler then joins a few sums in another order: the last bit of some results changes |
| `sel` | `c ? a : b` as a select. 1.28 % (vertex) and 1.49 % (pixel) smaller on 114 variants, none larger |
| `earlyz` | the early depth test for shaders that discard (constant 909) |

This port's (`port_passes.py`). They compute the same thing in the same order; `check_passes.py` runs the compiled code of both sides
on random inputs. 680 of 694 vertex variants are the same bit for bit. The others (five shaders) differ in a last bit, because uam fuses a
product into a sum when nothing else uses the product any more (`twice`, `swapsel`; `dark` in the pixel shaders). A shader's
position does not depend on the pixel shader it is drawn with (`--position`):

| Pass | What it does |
|---|---|
| `twice` | the reversed depth's loop of two rounds runs once |
| `vsdrop` | vertex outputs that the pixel shader does not read are not written |
| `swapsel` | a swapped texture coordinate as a select in place of a branch |
| `revz` | the reversed depth's matrix written out |
| `bones` | a bone's index and range test once for its three rows: 53 of about 500 instructions of a skinned shader |
| `texelpart` | a shadow or bilinear filter's weights clamped to 0..1, which is free, in place of a test for a NaN |
| `halftexel` | the shadow map's half texel comes from the renderer (`HalfTexel`) in place of two reciprocals a pixel |
| `oneway` | the way to the eye and the way from it are normalized once |
| `logtop` | no upper clamp on the logarithm of a cosine |
| `handle` | a texture's handle is one word of the shared block, with its sampler in it (`WholeHandles` in `video.cpp`) |
| `dark` | lights whose colour is 0 are left out (`DarkLightBits`): variants of their own, `variants.py --dark` |

Two more are in `port_passes.py` and stay out, because they are not bit for bit the same: `onepart` (the shadow filter's four taps share one
fraction: a weight moves by at most 0.00006) and `rsqtop` (no lower clamp on a reciprocal root: another value for a NaN).

Tried and left out: `bool01` and `deadcomp` change nothing, `ifmerge` makes the vertex shaders 0.43 % larger. Size is not speed:
that has to be timed on the console.

`variants.py --order` compiles the pixel shaders with uam's patch 44 (`thirdparty/uam/PATCHES.md`): the same instructions in an order that needs
fewer registers, so that more warps fit into a core. `--hand-out` is patch 45: each fetch gets the barrier that makes the warp wait the least.
`--share` is patch 46: reads at one place share its registers: 2 % fewer instructions in the hub's scene, 1 % over all shaders.
`SwitchDeko3DShaderOrder`, `SwitchDeko3DBarrierHandOut` and `SwitchDeko3DSharedCoordinates` (all off) do the same for the variants that the
console compiles. `check_order.py` compares the code before and after register allocation, `--share` with patch 46. Not in the package until they
are timed. `host_shaders.py` has the same three options for the port's own shaders, for all or for some (`--order=fsr3_state_ps`), or by a line in the shader (`// uam: order hand-out share`); a header
says which text, compiler and flags it was made from, and `--check` lists the ones that are not what the command would make.

What to expect of such a change: the hub's scene pass took 17.69 ms, 20.7 with 88 registers and more in every pixel shader, 23.9 with 128 and
15.41 with shared barriers. All four fit T = 9.3 ms + 0.105 ms * (a warp's clocks alone, a fetch taking 300) / (warps that fit into a
core), the mean of the ten shaders that draw the most, to 0.2 ms; and with 200 or 500 clocks a fetch, and other factors, as well. So
9 ms of the pass do not depend on the waits, and half the waits is not half the time.

What a pixel shader reads (constants 1-3) is known by component. `pack_shaders.py --uam` compiles each pixel shader once with its
constants open, so that no path of it folds away, and takes the input map from the program header; `variants.py` stops if a
compiled variant reads more than that. Without `--uam` whole locations count, by the SPIR-V. 1,096 pixel shaders: 26,447 components
in place of 31,588.

`SwitchDeko3DDarkLights` (on) has pixel shader variants without the work of lights that are black in a draw. They are not in the package
(`game_shaders.py --dark none`; `all` or a list such as `4` adds them): in the Spagonia hub by day none of the 29 lit pixel shaders has a
local light, and the eye light is lit. Where a stage draws shaders with local lights (455 of the 1,096 have them), the console compiles the
variant while the lit one draws. The frame log's `lights` field shows the constants, also for a shader that has no such light.

### An NRO without the game's shaders

`UNLEASHED_RECOMP_SWITCH_EXTERNAL_SHADERS` (CMake, off; `EXTERNAL_SHADERS=1` for `tools/deko3d/build.sh`, in a build folder of its own) leaves
`deko3d_shaders.bin`, `deko3d_variants.bin` and the renderer's table of the shaders out of the NRO. They then come from
`unleashed_shaders.bin` beside it, which the web installer makes in the browser from the player's own game. The port's own shaders
(`UnleashedRecomp/gpu/shader`) stay in the NRO. `UnleashedRecomp/gpu/shader_file.h` has the format;
`tools/deko3d/shader_file.py --out unleashed_shaders.bin` makes the file from what a normal build embeds, `--check` reads one.

The whole file is read into memory at the start (it holds the same packed bytes that the NRO would) and checked before the renderer starts: its
size, its check sums, that its parts fit together, and that it was made for this build. For the last it carries the compiler's tag
(`COMPILER_TAG`) and a number made from the sources of the shader tools (`UNLEASHED_RECOMP_SHADER_CHAIN`; `shader_file.py --id` prints it):
any change to those tools asks for a new file. If the file is missing, damaged or another version's, a page of text says so and what to do,
and + closes the program (`os/switch/message_switch.cpp`). `tools/deko3d/shader_file_test.cpp` tries the reader on a PC with cut, changed
and foreign files.

Everything behind that is the same as with embedded shaders. A variant that is not in the file is compiled on the console, as ever: the text
of all 1,385 shaders is there, and the result goes to `cache/deko3d_shaders.bin`.

On the console (30 December, 21:33): without the file the page of text is readable, names the file and the folder, and + goes back to the HOME menu. With the
browser's file: read in 0.45 s, 10,019 variants, the logos on NVDEC (60 of 60 and 180 of 180 pictures), title, world map and three starts of Rooftop Run
Act 1 by day. Six variants for black lights were compiled in the stage, as with embedded shaders (`SwitchDeko3DDarkLights`): the lit one draws meanwhile,
no pipeline took longer than 0.1 ms. "BLOCKING (a draw waits)" in the log is not true of those.

### Memory

`SwitchDeko3DBufferPool` (on): buffers of up to 1 MB come from shared 4 MB blocks, since a deko3d memory block is at least
4 KB and the port makes many small buffers. Pieces are given back once the GPU has finished with them.

### The base's second group of renderer settings

The base sets its back end's options in two places. The port had only the first; the second (`ApplyPlume` in its
`sasrt_gpu_round.cpp`) came on 29 December 2026, with a hidden key for each option (`config_def.h`, after
`SwitchDeko3DBufferPool`). None of them changes the picture. What the base has off is there and off.

They needed a change of the port's own to do anything here. `FlushBarriers` names the copy stage at every change of target,
and the back end answers that stage with a full barrier: the GPU's front end stops until everything is idle. In a
traced frame 42 of 44 waits were such. `SwitchDeko3DCopyStageTracked` leaves the stage out when the command
list has copied nothing since its last full barrier and no texture moves to a copy's layout. Two things those full barriers
had hidden came with it: a depth buffer about to be written waits until the GPU is idle (`SwitchDeko3DDepthWriteIdle`, the base's
port 587), and Zcull's data is dropped after a pixel shader or a copy wrote a depth buffer (`SwitchDeko3DZcullFollowsDepth`,
port 426: wrong before this as well).

Every barrier of `video.cpp` was then read with the pass behind it: none relies on the full stop. No vertex shader of the game samples
a texture, so a read after a write needs the wait for pixel shaders and a dropped texture cache, and has both. One barrier asked for
too little before this as well: the one after streamed vertex buffers are copied names the graphics stage only, which waits for the
3D engine and not for the copy engine. With the key on, the first barrier behind a copy is a full one, whatever it names.

Two more are for the render thread and not for the GPU. `SwitchDeko3DPushConstants` (the base's `banjo_deko3d_push_constants`):
the game's shader constants stay in one buffer on the GPU, and the 64-byte groups that changed go there among the draw's
commands. Without it every draw with a new value copies its whole block, 4.3 MB a frame at the hub, where the game changes 0.6 MB.
`SwitchDeko3DSettledHandles` lets the base's port 1663 (a draw is prepared again only when something changed) work with this
game's pipelines, which take their textures out of a buffer.

Compressed depth is sampled as it is (`SwitchDeko3DDepthReadCompressed`, on), as 1.0.0's driver does with the same form of memory.
sasrt-nx's console drew its shadow cascades black without the decompression (the base's port 09); here the shadows are right on the
console, at the hub by day. The emulator emulates no compression, so the other scenes need a look on a console before a release. The pair
of registers for zero-bandwidth clears that deko3d never writes (`SwitchDeko3DZbcActiveSlots`, off) makes no difference.

`SwitchDeko3DGpuPhases` compares them in one run, for example `base old nostage noprecise nosametargets novsinputs`: `old` is
the renderer without all of them. The phase `settlecheck` prepares every draw and reports the ones a settled draw would have got wrong
(a test; 0 wrong in the emulator at the hub). The times are under "State"; those of the two for the render thread are not taken yet.

### The scene's way to the screen

The game composes its frame at the Resolution Scale's size and copies it, stretched with the texture unit's linear filter,
into the back buffer; the interface follows at the screen's size. The copy is the frame's first draw into the back buffer:
pixel shader `6C50210CBDA8A23A`, which returns its one texture as it is, over the whole target, unblended
(`TakesSceneCopy` in `gpu/video.cpp` proves all of that for the draw at hand). The two options below hang on it, both in the
menu's Video page and both at once. A first draw that is another one stays as it is, and `stderr.log` says once which one it was.
With the anti-aliasing off and a scene of the screen's size nothing of this runs, and the frame's commands are those without it.

### Post-process anti-aliasing (`SwitchPostAntiAliasing`: "Off", "FXAA", "SMAA", "CMAA2")

The finished scene is smoothed at its own size, after the MSAA of the Anti-Aliasing option (any of its settings: the game's own
passes at the frame's end have one sample a pixel by then), before it is enlarged and before the interface is drawn. Not the
360's picture; "CMAA2" is the default all the same, the user's choice for this game (30 December 2026), and
MSAA (`AntiAliasing`) is "None" by default with it. A `config.toml` that names an MSAA keeps it: one of 1.0.0 does, for the game writes all its
options at its first start, and then both run. The scene's alpha stays.

| | What it draws, at the scene's size | Where |
| --- | --- | --- |
| FXAA | one pass (3.11's console form, as the base has it: luma from the colour, threshold 1/8, at least 1/16) | in the copy's place |
| SMAA | SMAA 1x, the medium preset with luma edges: the edges, their weights, the copy, the blending; a D16 mask lets the last two run at the edges alone (5 to 9 % and 8 to 14 % of the hub's pixels) | in the copy's place |
| CMAA2 | the base's, its compute route only | in the scene's own image, before the copy |

`gpu/deko3d_smooth.*` has the first two, `gpu/deko3d_cmaa2.*` the third, `shader/deko3d/fxaa_ps`, `smaa_*` and `cmaa2_*` the
shaders (`tools/deko3d/host_shaders.py` builds them). Where the scene is enlarged, FXAA and SMAA draw into a texture of the
scene's size first, and the upscaler reads that. With FSR 3.1 none of them runs: it is the anti-aliasing too.

GPU time on the console (30 December 2026, handheld at 460.8 MHz, the Spagonia hub by day, 1280x720 without MSAA, build base43p; 8 to 10 reports of 150
frames each, within 0.05 ms of one another):

| | GPU a frame | against the same without it |
| --- | --- | --- |
| nothing | 16.07 ms | |
| FXAA | 16.87 | + 0.80 |
| SMAA | 18.47 | + 2.40 |
| CMAA2 | 18.72 | + 2.65 |
| the scene at 0.75 (960x540), Nearest | 11.64 | |
| the same, Bilinear | 11.67 | + 0.03 |
| the same, MAKO | 13.63 | + 1.99 |
| the same, FSR1 | 14.87 | + 3.23 |

With 4x MSAA and docked they are not timed.

**Why SMAA and CMAA2 look dear beside FXAA here.** At the same clock (460.8 MHz, 1280x720) SMAA costs what it costs in the base's other games: 2.76 ms
with the copy and the interface in it, 2.72 in PGR4. It is FXAA that is cheaper here: 1.18 against 1.76. There every pass over the whole screen
costs about 0.7 ms whatever it does, here 0.23, so a method of one pass gains and one of four does not. The base's 1.31 and 1.42 ms (Katamari's hub)
are at 691 MHz: 1.96 and 2.13 at this clock. The scene that they read is RGBA8 here as there. What was different: the copy is a draw of its own here and part of
the edges' pass there. CMAA2's shaders and passes are the base's, all of them.

**Cheaper ways to draw them, the same picture bit for bit**, each with a key and a name for `SwitchDeko3DGpuPhases` ("no" before it turns it off), all on
since the console timed them (30 December, 22:45, the same spot and clock, build base44p; 6 to 8 reports of 150 frames each, against the same frame without
anti-aliasing, within 0.1 ms of one another):

| | as before | with all of them |
| --- | --- | --- |
| FXAA | + 0.79 | + 0.72 |
| SMAA | + 2.40 | + 1.94 |
| CMAA2 | + 2.58 | + 2.04 |

| Key | Phase | Saves | What |
| --- | --- | --- | --- |
| `SwitchSmaaCopyWithEdges` | `smaaone` | 0.21 ms | the copy is the second output of the edges' pass: three passes over the screen, not four |
| `SwitchSmaaShortEdges` | `smaaedges` | 0.09 | the edges' shader asks for nothing more where no neighbour differs enough: 43 instructions there in place of 75 |
| `SwitchSmaaEnds` = 2 | `smaaboth` | 0.16 | the weights look for two ends of a pixel's edges at a time: fewer waits for the texture unit, with 4 more reads (150 instructions for 174). All four at a time (139 instructions) saved nothing and is gone |
| `SwitchFxaaOrdered` | `fxaaorder` | 0.07 | FXAA's shader with uam's patches 44 to 46 (a line `// uam: order hand-out share` in a shader asks for them) |
| `SwitchCmaa2GatheredEdges` | `cmaagather` | 0.47 | the edges' pixels read four at a time: 15 reads a thread in place of 25 |
| `SwitchCmaa2FewRegisters` | `cmaafew` | 0.07 with the one above, 0 alone | the edges in 30 registers in place of 76 |

The edges were what made CMAA2 dearer than in the base: 1.13 ms of the 2.58, then 0.33 for the shapes, 0.26 for the Zs and 0.38 for the corners. SMAA before:
edges 1.11, weights 0.87, copy 0.40, blend 0.36.

`SwitchGpuPassSteps` (phase `steps`), with `SwitchGpuPassProfiler`: each pass of SMAA (edges, weights, copy, blend) and each step of CMAA2 (clear, edges,
shapes, Zs, colours, lines, apply lines, apply corners) is a line of the report's table, with `SwitchGpuPixelCounters` also the pixels it shaded and that passed the mask.

On hub pictures FXAA, and SMAA's edges, weights and result, are the base's pixel for pixel, the mask included (the shaders run on
a PC's GPU). `tools/deko3d/scene_copy_check.py` holds what the game drew against that: in the emulator, without MSAA and with 4x MSAA, at
1280x720 and at 0.75 and 0.5 of it, SMAA is off in 0.1 to 0.3 % of the pixels and FXAA in 1 to 2 %, nearly all by one level.
SMAA's last target has the mask as its depth buffer: the game's own has to be bound again before the interface is drawn
(it was not at first, and the interface had holes where the scene had edges).

`SwitchCmaa2` = 2 is CMAA2 on the finished picture, interface too (for comparing pictures); its old 1 becomes "CMAA2" above.

`tools/deko3d/cmaa2_check.py` holds it against Intel's algorithm written out a pixel at a time, on saved frames
(`before_<n>`, `after_<n>`). Four frames of the hub, 960x540: 2,062,627 pixels the same, 10,973 one level of 255 apart, none
changed that should not be; with MAKO after it, its check passes too. A made-up picture with 171,617 middles of lines, where the list has room for 116,202,
loses lines, as it is meant to.

### The upscaler (`SwitchUpscaler`: "Nearest", "Bilinear", "FSR1", "MAKO"; `SwitchMakoSharpness`, 0.8)

What enlarges a scene that has fewer pixels than the screen, whatever made it smaller: Resolution Scale, `SwitchSceneScale`,
`SwitchDynamicSceneScale`, docked or handheld. MAKO by default. It is decided by the two sizes in pixels, never by the scale
(`scene_scale::Enlarges`: a `config.toml` may say 0.9999999 or 1.000001 and mean the screen's size). At the screen's size nothing
runs, and the menu's row says so; a larger scene is made smaller by the game's own copy, as before.

- **Nearest**: one read a pixel, in the copy's place.
- **Bilinear**: the game's own copy.
- **FSR1**: AMD's FidelityFX Super Resolution 1.0 (MIT licence, `thirdparty/fidelityfx`), EASU and then RCAS, in the base's
  half-precision forms (its "FSR Full"): two passes at the screen's size and one texture of that size. Its sharpness is AMD's in
  "stops", 1 / `SwitchMakoSharpness` - 1: 0.8 is the base's 0.25, 1 AMD's strongest, 0 EASU alone. The base's "FSR Lite", which
  leaves RCAS out, is not offered (2.31 to 1.67 ms from 540p to 720p, by the base's times).
- **MAKO**: below.

`shader/deko3d/fsr1_easu_ps` and `fsr1_rcas_ps` give the base's picture pixel for pixel at 0.5, 0.75 and 0.9
(on a PC's GPU; `tools/deko3d/scene_copy_check.py` holds what the game drew against them: in the emulator Nearest is the same,
FSR 1 is off in 3 % of the pixels without RCAS and in 10 % with it, which makes one level more, none in the mean).

In the paused hub in the emulator the interface's own pixels are the same with every choice, and with both options at their
defaults at the screen's size (as 0.9999999 and 1.000001) everything that does not move is the plain copy bit for bit. Each
choice acts while its row is still open. Not looked at yet: docked (1920x1080), and the times on the console.

The old key `SwitchMako` is read no more. `SwitchMakoSharpness` ("Upscaler Sharpness" in the menu) kept its name.

The base's MAKO Scaler in half precision (`gpu/deko3d_upscale.*`, `shader/deko3d/mako_ps.glsl`; from
github.com/eugeniosegala/MAKO, GPL-3.0-or-later) stands in place of the copy above, when the scene is smaller than the screen: one
draw for the other, no extra pass.

`tools/deko3d/mako_check.py` holds it against the filter read plainly (`small_<n>`, `large_<n>`): in the hub, 960x540 to
1280x720, every pixel of 27 frames is within 0.6 of 255. The base's shader leaves its shortcut for flat areas with a `return`, which
Ryujinx ignores in a main program; here it is an `if`/`else` (two instructions more), so the emulator tests the shortcut too.

`SwitchMakoGather` (on) takes the four texels around a place with three gathers in place of four fetches: 11 reads a pixel for
12, 3 for 4 where the picture is flat. The same colours: on hub pictures and noise, seven pairs of sizes, no channel of any pixel
differs (the shaders run on a PC's GPU).

On the console it takes about 2.0 ms at 460.8 MHz: 265 instructions a pixel for 1280x720 pixels are 2.07 ms of the GPU's
arithmetic at that clock, so it waits for nothing else, and only fewer instructions make it faster. (The base's 1.50 ms with
293 fits a GPU at 691 MHz.) It has 257 now, the same picture. Sharpening is part of the same draw, about 52 of them, and not a
pass that could be left out.

### The scene at a part of the screen's size (`SwitchSceneScale`, 1.0 = off)

One key (0.5 to 0.99) for drawing the scene smaller and letting the upscaler enlarge it: 0.75 is 960x540 on 1280x720 and 1440x810 on
1920x1080, 0.667 854x480 and 1280x720. It takes the place of Resolution Scale; the interface stays at the
screen's size, because the game draws it after the copy above. In the menu ("Scene Scale", with the upscaler's two rows under it)
and in the config; a change while playing makes the game's targets anew at the next frame, as a change of Resolution Scale does.
`gpu/deko3d_scene_scale.h` has the arithmetic, checked when it is compiled. Passes of a fixed size (640x360 light shafts,
320x180 and smaller glare) do not get cheaper by it.

`SwitchDynamicSceneScale` (0 = off) is dynamic resolution between that part and `SwitchSceneScale`, by the GPU's time a frame
against `SwitchDynamicSceneMs` (32); `SwitchDynamicPixelShare` (100) says how much of the time follows the pixels. The rules are
the base's (`gpu/deko3d_dynamic_scale.h`, tested by `tools/deko3d/dynamic_scale_test.cpp`) with longer waits: the base keeps a
set of targets for each height, here the game makes all of them anew, which is a hitch and starts the exposure again. For a
smooth change the port would have to scale the images behind the game's back.

### The game's own full-screen passes

Cheaper forms of the game's pixel shaders, bound in their place (`g_postShaders` in `gpu/video.cpp`, `shader/deko3d/post_*`), each
with its key. The game's vertices, constants and targets stay. Compared with the translated shaders on a PC's GPU, on hub
pictures and noise; instructions and reads are uam's.

| Pass | Pixel shader | Key | Instructions | Reads | Difference |
| --- | --- | --- | --- | --- | --- |
| Downsampling | `3016DA5F348C87A7` | `SwitchPostDownsample` (0 = off; 24, 48, 96 registers) | 112 to 52 | 4 | none |
| Glow and how blurred in one draw | `6C50210CBDA8A23A` with the next line's | `SwitchPostMergeGlow` (on; -0.20 ms, 30 December) | 11 + 51 to 59 | 2 | none |
| Depth of field, how blurred | `C20BFEE4B086F5EF`, `6B812461EA74928D` | `SwitchPostShaders` (on) | 59 to 51, 54 to 47 | 1 | none |
| Motion blur, no depths read where nothing moves | `6B9732B4CD7E7740` | `SwitchPostShaders` (on) | 181 to 276, fewer of them run where nothing moves | 17, 10 where nothing moves | none |
| Motion blur, one read of the picture there | the same | `SwitchPostMotionBlur` (off) | 181 to 198 | 17, 2 where nothing moves | up to 2 pixels in 10,000, one level of 255 |
| Light shafts, each of 3 to 5 passes | `66578F29004F8FD0` | `SwitchPostLightShafts` (off) | 132 to 100 | 8 | 7 pixels in 100,000, one level |
| Depth of field, the mix | `65325B9C7DA3DB04`, `FB79F59782376846` | `SwitchPostDepthOfField` (off) | 57 to 41, 51 to 36 | 2 | 2 pixels in 100,000, one level |

The motion blur's form that is on by default looks at the four depths around a pixel first (one gather): the eight places of a
pixel that stands still lie within a fiftieth of a texel, but that can reach over a texel's edge, and at an outline the depth there
is another. 864 cases with hard outlines (three sizes of the depth, both filters, four offsets) came out the same; without the
gather 90 of the 144 with a random depth did not.

With every term in the game's own order the mix came out bit for bit too, the light shafts nearly, but at 57 of 57 and 130 of 132
instructions: nothing is left of the gain, so only the reordered forms are here, off.

On the console (29 December 2026, 460.8 MHz, the hub, 26.43 ms a frame), a pass without and with its form: motion blur 0.62 and
0.42 ms, with one read 0.14; how blurred, 0.07 less; the mix 0.53 and 0.41. **Fewer instructions made the downsampling slower**:
the scene's reduction to a quarter 0.53 and 0.68. It reads every texel of a 16-bit picture and waits for the memory; with 15
registers in place of 24 more pixels are under way at once and share the texture cache (the finding of the base's port 1206).
So that form claims registers now, and is off until it is measured. Two forms are gone: the mix as a blend over the picture (0.35 ms,
but the sharp picture then has to be copied for whoever may read it later: 0.10 more a frame), and one read for halving with
this shader, which the hub does not do.

**Glow and how blurred.** The game adds its glow to the whole picture and then, over the same pixels of the same target, writes how
blurred each is into the alpha. With `SwitchPostMergeGlow` the glow's draw is left out when the commands already queued show that
the next draw is that one, with the same vertices, viewport and target and nothing in between (`GlowWaitsForNextDraw`); that draw
then blends the glow into the colour and writes its own alpha. If anything else is found, or the next draw does not come within
1 ms, the game's two draws are made and the reason is in `stderr.log` once (`[post] the glow is drawn on its own`). On a PC's GPU no
pixel differs (two pictures, glow in 8 and 16 bits, both shaders).

**Dead copies.** Before the glow and before the motion blur is laid over it, the picture is copied into a texture that is written
again right after, before anything reads it. `SwitchPostDeadCopies` (off) leaves out such copies of 1 MB and more before a
full-screen draw, by the proof of `SwitchSkipDeadCopies`, which does it for all draws but does not wait for commands at 1280x720.
It gains nothing (26.76 ms with and without, 3.1 copies a frame left out): `SwitchSubmitTimeCopies` has the GPU skip them already.

**The last copy** (`SwitchPostLastCopy`, off, not timed; `gpu/post_held_draws.inl`). The game copies its finished picture texel for texel onto
the back buffer and draws the interface over it. With the key the picture's target has the swap chain's image in place of its own from the last
draw on that writes all of it (at the hub the depth of field's mix), and the copy is left out. Which draw that is comes from the frame before.
It is done only if all of this holds, else the copy is made and the reason is in `stderr.log` once (`[post] the last copy is made: ...`):

- the back buffer is the swap chain's image itself (brightness at 0.5, no colour correction of the 360's, no frame dump, no CMAA2 at the end) and
  has not been used in this frame; the target has its size and format and one sample; no anti-aliasing or FSR 3.1 waits for the copy;
- the copy is proven one: the game's copying shader, its vertices taken as they are, each pixel from its own texel, no blend, all channels;
- that last draw covers every pixel, but for the first column and row, whose centres lie on its edge and belong to it by the GPU's fill rule.

After the interface is drawn the picture is nowhere. The next frame's tone map writes the target anew, and the commands ahead show that the game
resolves it again before it reads the resolve (`ScanTextureFuture`, waiting at most what is left of the frame's 2 ms). If they do not, or anything
reads the picture (a pause menu's background, a fade) or is about to change what it was made of, the draws since that overwrite, which are
kept with their constants, make it again in the target's own image. That costs those draws once more; after three such frames in
short order the copy is made as the game does for a while.

At the hub it often saves nothing. When the camera sees certain things the game draws them (two draws) into the finished picture, after the motion
blur is laid over it, tested against the scene's depth (the line `draws on the alias`, 2 a frame). They are part of the picture, so they change it, and
they cannot be kept for making it again: the next frame clears that depth buffer before the commands ahead show that the picture is done with.
Such a frame ends with one copy as the game's (`copied back`), and after some of them most are `not begun`. The report's `draws with a depth buffer into
the finished picture` counts them; `[post] the last copy's picture could not be made again: ...` names each cause once with the target, the shaders and
the draw. In the same scene with no such draw every copy was left out (emulator, 30 December 2026).

**Tone map and glow in tiles** (`SwitchPostToneMapTiles` = 64 or 128, off = 0, not timed). The tone map's draw waits until the glow is blended over it
(the seven small passes between them read other pictures), or until anything reads the target's resolve or changes what the tone map reads. The two
then follow one another in one pass that goes through Maxwell's tiled caching (`Deko3DTileThisPass`), so that a tile's picture need not
leave the cache in between. The GPU keeps the order of a pixel's draws in tiles. Tiled caching has only cost time here so far, in
passes with depth and many draws.

`tools/deko3d/held_draws_test.cpp` runs both over random frames against what the game's commands should show, draws with a depth buffer into the finished
picture among them: 42,000 runs, 1.49 million pictures and every texture read, no difference. It is a model of the renderer: the GPU's part is by reasoning.

**A limit for the motion blur** to the pixels that move (5 % at the hub) is not built. It could be had without a wait and with the same bits: a small
map of which tiles of the velocity map move, drawn into a stencil buffer, and the game's own draws tested against it. But the halving and the two
blurs come before the velocity map and would have to be held over its 13 draws; a pixel that moves reads the blurred picture along its whole way, so
their area is larger by that; and three passes and two stencil buffers come on top, whose test may not be done early in blocks. The phase `movebox`
shows what is to be had at most.

**What bounds a pass** (30 December 2026: the hub with the shaders as they are and with 88 and 128 registers claimed, so with 64, 20
and 16 warps a core, at 460.8 MHz). The longest of four floors, each fitted to the passes that it alone explains:

- arithmetic: pixels * instructions / 256 lanes, times 1.3 as measured: 0.0102 ms an instruction at 1280x720, 0.0026 at 640x360;
- texture units: pixels * reads / 16: 0.125 ms a read at 1280x720, 0.031 at 640x360;
- memory: bytes read and written at about 23.5 GB/s of the 25.6 there are;
- warps under way: a warp of a full-screen pass lives 470 to 580 clocks even with one read; it matters below 64 warps.

| Pass (ms at the hub) | Bound by | What could help |
| --- | --- | --- |
| Downsampling 320x180, 0.53 | memory: the whole 16-bit scene, and the first pass after it | fewer bytes only |
| Tone map, 0.45 | memory: 11.1 MB | `SwitchPostToneMapTiles` |
| Glow and how blurred, 0.63 | arithmetic, 59 instructions; memory from 0.47 | `SwitchPostShortFocus` |
| Halving, 0.18 and 0.16; the depth's, 0.18 | memory | - |
| Blurs 640x360, 0.11 each | texture units, 3 reads | - |
| Depth of field, the mix, 0.52 | arithmetic, 51 instructions; memory from 0.35 | `SwitchPostMixFocus`, `--share` |
| Motion blur, 0.42 | texture units, 10 reads | `SwitchPostMotionBlurUnseen` |
| Motion blur laid over, 0.23 | the life of its warps, with all 64; pixels of alpha 0 are left out already (`SwitchSkipTransparentPixels`) | - |
| Last copy, 0.32 | memory, 7.4 MB | `SwitchPostLastCopy` |
| Glare's blurs, 0.15 and three of 0.05 | waits, 12 and 15 reads, 51 registers | `variants.py --hand-out --share` |
| MAKO, 2.0 | arithmetic: 257 instructions are 2.0 ms | fewer instructions only |

So an order for fewer registers changes nothing in these passes: they have their 64 warps, or do not wait for them. MAKO at 56 registers in
place of 42 has 278 instructions, so it would be slower.

Three forms with the same bits as the ones above them, off until they are timed (`tools/deko3d/check_forms.py` runs two forms' compiled code on
the same millions of inputs, `gl_run.py` draws them):

- `SwitchPostShortFocus` (phase `short`): how blurred, with the glow 59 to 45 instructions, without 51 to 42. The glow is read first and
  its colour stays where it is; the far side is mirrored once and not four times.
- `SwitchPostMixFocus` (phase `focus`): the mix in the game's own arithmetic, but a pixel whose blur is 0 is the sharp picture after 24 of 60
  instructions (the game's: 51 for all). It pays where more than about a quarter of the picture is in focus.
- `SwitchPostMotionBlurUnseen` (phase `unseen`): a pixel that stands still among eight others that do is left out after 4 gathers of the
  velocity map. The pass that lays the picture over the scene blends by its alpha, 0 there, so what is on the screen is the same, but this pass's
  own picture is not. A pixel that moves reads 4 more. It wants the velocity map as large as the target, else it does what the form above does.

Neither the glow in the next draw nor the dead copies had run in the game when they were written; the first has since (-0.20 ms).

`SwitchPostRegisters` (off, to be measured) has the passes with the most reads claim 96 registers (the base's port 1206): MAKO's
gathering form, the glare's blurs (`9FA5AACB5B14A226`, `50700665A5F55DFE`) and, with their keys, the motion blur and the light
shafts. The same code and pixels; fewer warps at once.

With brightness at 0.5 and the 360's colour correction off, the last copy goes straight into the display's image (the base's port
1546): there is no gamma pass then, and nothing to merge it with.

### FSR 3.1 (`SwitchFsr3`, off; `SwitchFsr3Sharpness`, -0.25)

AMD's upscaler over time, in the renut ultimate base's cheaper passes (`shader/deko3d/fsr3_*`, `gpu/deko3d_fsr3.*`; the licence is in
`thirdparty/fidelityfx`). It stands in MAKO's place at the end of the scene, for a scene that `SwitchSceneScale` made smaller,
or as anti-aliasing at the full size. On the base it takes 11.69 ms at 461 MHz (1280x720): it is here for its picture, not for
speed. What it needs comes from the game (`gpu/deko3d_fsr3_rules.h`):

* the depth buffer the scene was drawn with, and the projection and view in the vertex constants c0 to c7 of its draws;
* the motion blur's velocity map for what moves by itself. Where it says no more than the camera's own movement, the
  movement is worked out from the depth, which is finer than the map's half size;
* a shift of the picture by less than a pixel each frame, put on the viewport. Only after a frame that FSR has drawn.

With no camera found, no depth buffer or another size it leaves the frame to MAKO or the game's own copy, and says why once
(`[fsr3]` in `stderr.log`). A cut or a change of size starts it anew. It has no row in the menu.

`tools/deko3d/fsr3_rules_test.cpp` checks the matrices (the camera's movement within 0.0003 pixels) and
`tools/deko3d/fsr3_check.py` runs all passes over a made-up scene on a PC's GPU, against the true picture: 31.1 dB standing
still, 28.9 with a moving camera, 30.8 with a moving thing (MAKO from the one frame: 25.5 to 25.8). It has not run in the game.

### Frame generation (`SwitchFrameGeneration`, off)

Lossless Scaling's frame generation (LSFG 3.1) natively on deko3d, as the renut ultimate base has it: one generated picture between
every two of the game's. The library is `thirdparty/lsfg-deko3d` (PalindromicBreadLoaf, GPL-3.0-or-later, unchanged), the generator,
its order, its light form, its pacing and the making of its shaders are the base's `lsfg_*` files in `gpu/lsfg`, with `lsfg_port*`
in place of the base's own helpers and keys. `thirdparty/spirv-cross` (Apache-2.0 or MIT, unchanged) is only for making the shaders.

**The files.** The shaders are not part of the port and may not be: they are made from the player's own `Lossless.dll`.

| Place | What |
| --- | --- |
| `sdmc:/config/lsfg/Lossless.dll` | the player's file; only read when there is no cache |
| `sdmc:/config/lsfg/Cache/Deko3D/Performance`, `.../Quality` | 25 shaders and `manifest.bin` for each network, shared by every port of the base |
| `lsfg/` in the game's folder | the same again, looked into after the shared folder |

A cache that another port made is taken as it is, and the other way round: same version, same check of every file. With the file and
without a cache the console makes it once, on a thread beside the game, and the menu row says how far it is. Without either, or with
a wrong file, the game presents as before, the log has one line and the menu row says why.

**A frame.** With the option on (`gpu/frame_generation.inl`):

1. `Planned` says whether it can run at this size. The game's last pass, whichever it is (the held last copy, the brightness pass, an
   upscaler), draws into one of two targets in place of the display's image (`OutputTexture`). Where the generator works at the
   screen's size they are its two inputs; where it works at a smaller one they are kept for two frames and copied down.
2. After the frame's lists `SubmitFrame` puts the chain on the same queue.
3. A thread of its own, with a queue of its own, shows the generated picture and then the game's. Only it takes display images then:
   `Drain` waits for it before the game takes one again, before the swap chain is made anew and when VSync changes.

This port has a second thread that submits to the same queue (texture copies while loading), so whatever the generator puts there is
under plume's `queueMutex`; the log says for how long. Waits are outside of it.

The game is held at 30, 25 or 20 pictures a second ("30 x2", "25 x2", "20 x2"), or "Dynamic": the game at 30 at most and as many
pictures between as fill 60. Off: one comparison a frame, no memory, no thread.

Measured on the console (handheld, the town, 1280x720, "30 x2", Performance, Quarter): 1.2 ms of GPU time for the generator and 1.0 ms
to show the two pictures, 2.2 ms a real frame; 30.0 real and 60.0 shown a second; the queue held for 0.06 ms a real frame and never
longer than 0.43 ms, loading included. `[lsfg pace]` gives the time between the present calls' returns (18.1 and 15.2 ms there), not what the
screen shows: at 60.0 pictures a second every one of them is up for one refresh.

With a display of 1920x1080, the generator still at 1280x720, and the GPU still at the handheld's 460.8 MHz (a test, `SwitchTestDockChange`; in the
dock the clock is higher), a real frame takes:

| Part | 1280x720 | 1920x1080 |
| --- | --- | --- |
| the passes that look for the motion | 1.21 ms | 1.22 ms |
| the game's picture scaled down for them | none, it is drawn at that size | 0.70 ms |
| the generated picture, drawn into the display's image | 0.59 ms | 1.41 ms |
| the game's picture, copied into the display's image | 0.44 ms | 1.08 ms |

The log's figure for the last one rises with the game's own load, for the same pixels: 1.08 ms while the game needs 18 ms of the GPU, 2.1 at 20, 4.1
at 30. The copy has a queue of its own and starts in the middle of the game's next frame, so the two take turns, and the time between its two
marks has the game's work in it. (Worked out from the log: 30.2 + 1.9 + 1.4 + 1.1 = 34.6 ms fits the 28.4 pictures a second, 35.2 ms, of that
scene; with 4.1 it would be 37.6.) "The generated and the real picture shown", 5.5 ms there, is therefore about 2.5 ms of work.

The copy itself could only go away if the game drew into the display's image. It cannot: that image would have to be taken before the
generated picture's, and libnx gives out one at a time (the base tried it). A pass of one draw is cheaper than the 2D engine's copy, 0.65 ms at
1920x1080 and 0.32 at 1280x720 in the same log: `SwitchLsfgRealDrawn` makes it one.

Not proven: the Quality network on the console (in the emulator only), a real dock with its clock and its change of size, HOME and back, "Dynamic",
"25 x2" and "20 x2" on the console, making the shaders on the console itself (the card already had them), frame generation in a stage anywhere,
the menu's text for an unusable Lossless.dll on a screen, and what `SwitchLsfgRealDrawn` saves and that its bytes are the same. The program's start
had one longer hitch with it on (254 ms against 187 to 189, one run each).

**A list written over (mended on 31 December 2026, `SwitchLsfgCommandsWait`).** The thread that shows the pictures has two pieces of command memory and writes
a job's list over that of the job two before. It waited until it was done with that job itself, not until the GPU had read the list. As a rule the display's
three images hold it back; after a loading screen, when the GPU is behind and pictures come one a job, the list was written over while the GPU had still to read
it. The queue's channel was lost, and deko3d ended the program at the next image: result 2359-0001 and not a line in the log. Seen twice on the console,
both times as the world map came back. The thread now waits for the job's fence before the first command and says so ("the GPU had still to read the
list that this one is written over: waited ... ms"). On the console it had to in the same place: twice in a loop of six minutes, 4.0 and 0.9 ms, and the loop, which had
ended on its fourth return to the map before, went through; in a second one it had to once, 0.7 ms, there again. When a queue is in error all the same, its channel's report ("GPU FAULT") is in the log now.
The base has the same gap.

**The scene alone (`SwitchLsfgSceneOnly`, on).** LSFG only sees finished pictures, so in a fast turn of the camera
the ring counter and the rest of the interface smear in the generated one, and movies are generated too. With this key the generator gets the scene
without the interface (`gpu/scene_only.inl`):

1. The scene's copy into the back buffer, the game's last draw of the scene, goes into the generator's picture H as before (with the upscaler and the
   anti-aliasing, which are part of that copy). The pass after it lays the same pixels into a second picture R, with an alpha of 1, only where the
   interface will be. Everything after that, the game's interface and the port's own menus and counters, is drawn into R.
2. R's colours are the game's own picture, draw by draw: nothing about them changes. Its alpha, which nobody sees, holds T, how much of the scene a
   pixel still shows: the draws' alpha factors are replaced by what the draw leaves of what is below it (times 1 - alpha for see-through draws, times 1 for
   light that is added, 0 for solid ones).
3. The game's picture is shown as H with R in the interface's rectangles (R alone where they are the whole screen). The generated picture G gets, there,
   `G * T + (R - H * T)`: the interface sharp and in its place, and through its see-through parts the scene of G, not a leftover of the real picture. Where
   nothing moves (G = H) that is R. The generated picture has the interface of the newer real one.
   White is cut off at 1.0, so R may hold less light than the interface added. A colour that stands at 1.0 therefore gets as much light as the colour
   that got the most, and the stronger that light, the less of G stays (`lsfg_ui_ps.glsl`, with dual-source blending: a share of G for each colour).
   Against the interface drawn over G itself, in numbers: 0.8 to 2.5 of 255 off on average in the pixels at white where the formula alone is 6.4 to 9.3
   off (light over a scene that moved by 0.1). An estimate, not exact: what was cut off is gone. The case in the game: the white flash of a start dash.
   With a rule for each colour by itself up to 8.3 % of the generated picture were tinted cyan or green there (red was at 1.0, the others not); now 0.3 %,
   as in the real one.

The rectangles come from the draws' own vertices (12 at most, two pixels of margin, none over another; from 70 % of the screen on it is the whole screen).
They are only known when the last draw is recorded, one pass after they are needed, so the first pass reads them from memory that is written then.

| The frame | What happens |
| --- | --- |
| a scene (2 draws or more with a depth buffer; 16 while a loading screen is up, which has a small figure of its own) and an interface | as above |
| a scene and no interface | the scene as it is, no pass more |
| a movie that fills half of its target or more | shown as it is at its own pace; nothing generated, the game is not held to 30 / 25 / 20 |
| the interface alone (loading, the logos, a menu without a scene) | the same |
| something that cannot be laid over (below) | the whole picture goes through the generator, as with the key off, and so do the next 60 frames |

After a movie, the interface alone, or a change to or from the last row, the generator forgets its pictures: the first generated one is made from two of the
new scene's. Neither the swap chain nor a texture is made anew for any of it.

What cannot be laid over, each with one line in the log (`[scene only] a frame goes as with the option off: ...`): a draw into some of the colours alone, a
blend that does not add, one whose source depends on what is below, one that multiplies each colour by its own factor, a clear or a copy of the back buffer
while the interface is drawn, a movie over a finished scene. None of these came up in any run: after the scene's copy the game draws 24 (the town) to about
900 (menus) times, always all four channels, no depth buffer, and only with the two usual blends (alpha over, alpha added). One vertex shader's place
is not known beforehand (the glow behind the title's text), and its draws make the rectangle the whole screen.

With a brightness other than 0.5 (or the Xbox's colours) the interface is drawn on in the intermediary texture; the brightness pass runs over the scene at its
copy, and once more over the interface's rectangles at the end.

Cost on the console (31 December 2026, handheld, 1280x720): standing in the town, with the interface in its corners, the whole frame's GPU time is 18.48 ms with
the key and 18.38 without, 60 pictures shown a second both ways. Where the interface has the whole screen (pause and options menus, the world map, fades) showing the
pictures takes 1.2 to 1.5 ms a real frame more. As in the dock (`SwitchTestDockChange`, a display of 1920x1080, a scene of 1280x720, the handheld's clock): 23.3 ms with the key
and 22.9 without, for the generator, which takes the scene as it is there, needs 1.24 ms in place of 1.91, and showing the pictures more. By passes: under the interface one copy of the scene, one copy into the real picture (none where the rectangles are the
whole screen: R is shown in place of H), and one blend with two fetches into the generated picture. A movie or a loading screen saves the generator's 2.2 ms and the wait of the pacing. On the game's thread: nothing; on the
render thread the bounds of each interface draw's vertices (24 draws in the town, up to about 900 in menus). Memory: two pictures of the display's size
(3.5 MB each at 1280x720, 7.9 at 1920x1080), and two of the generator's where it is smaller.

With a display larger than the generator's size (1920x1080 and 1280x720) and a scene of just the
generator's size, the generator takes the scene as it is, by a pass of its own, instead of the display's picture scaled down.

Seen in the emulator (16 runs, `SwitchLsfgCheck` in all of them): the town with the camera turning fast, its dialogs, pause and options menus, the world
map, a day stage while running, Tornado Defense, the logos, the title, New Game's opening movie and the in-engine scene after it with subtitles, loading
screens; with CMAA2, SMAA with MAKO, and no anti-aliasing, brightness 0.7, and 1920x1080 with scenes of 1280x720 and 1536x864. The game's picture was
the same bytes as with the key off in every check, and the interface laid over the scene itself gave that picture too (off by one of 255 before both numbers
were rounded in the shader). In the pictures looked at the ring
counter, texts and subtitles are sharp and in place in the generated one, with the moving scene behind their see-through parts; the mean brightness of each
generated picture lies between those of its two real ones, also in fades. One check seemed to fail for a while (the interface's rectangles black, only when
laid over in the test, never in a picture shown): Ryujinx keeps a table of textures by its address with the length it saw first, and the test's second
texture was past that. The table has one length now.

Seen on the console (ten runs): the logos at the start, which are movies in H.265 (640 pictures, shown as they are), the town, turning, the menus, the world map, a day stage and the way back from it; every check 0 there too, so dual-source blending
gives the same bytes on the real GPU; the display's size changed five times, with the usual form for the one frame of the change at most.

Not proven: a night stage, a real dock, and HOME and back with it on.

| Key | Default | In the base | What |
| --- | --- | --- | --- |
| `SwitchFrameGeneration` (menu) | Off | `renut_lsfg_mode` 0 | Off, "30 x2", "25 x2", "20 x2", "Dynamic" |
| `SwitchLsfgNetwork` (menu) | Performance | `renut_lsfg_performance` on | or Quality |
| `SwitchLsfgFlow` (menu) | Quarter | `renut_lsfg_flow` 4 | the size at which it looks for motion: Full, Half, Quarter |
| `SwitchLsfgFrameSizeHandheld`, `...Docked` (menu) | 1280x720 | `renut_lsfg_height_*` | the size it works at, never above the screen's |
| `SwitchLsfgFolder` | `sdmc:/config/lsfg` | `renut_lsfg_folder` | the shared folder |
| `SwitchLsfgPrepareOnConsole` | on | on | makes the shaders itself (port 1120) |
| `SwitchLsfgInMenu` | on | on | runs while the options menu is open |
| `SwitchLsfgLeastFrameRateLimit` | 0 | 40 | needs a Frame Rate Limit of at least this; 0: any, for this game runs at 30 |
| `SwitchLsfgDynamicMost`, `...Hold` | 2, 30 | same | Dynamic: pictures between two at most, and the game's limit |
| `SwitchLsfgLight` | on | on | the light form, a third to a half of the passes, and the generated picture drawn straight into the display's image (port 1210). Differs a little from the whole chain |
| `SwitchLsfgWaves` | on | on | the passes in waves by what they read and write. Exact |
| `SwitchLsfgRecorded` | on | on | the chain's lists are recorded once (port 1211). Exact |
| `SwitchLsfgDrawIntoHistory`, `...DrawIntoSlot`, `...RealFromHistory` | on | on | the game draws into the generator's picture, and that is shown: no copies. Exact |
| `SwitchLsfgDirectOut`, `...ScaleAtPresent` | on | on | the last pass writes what is shown; a smaller picture is enlarged at the present. Exact |
| `SwitchLsfgBlitCopies` | on | on | its copies through the 2D engine. Exact |
| `SwitchLsfgRealDrawn` | off | - | this port's own: the game's picture goes into the display's image by a draw that fetches every pixel, not by the 2D engine's copy. Exact; off until the console has timed it |
| `SwitchLsfgSceneOnly` | on | - | this port's own: only the scene is generated, not the interface nor movies, see above. Phase `lsfgui` |
| `SwitchLsfgCommandsWait` | on | - | a repair: the present thread writes a list only over one that the GPU has read, see "A list written over" above. Off: a test |
| `SwitchLsfgLowLatency`, `...IntervalFix` | on | on | the order and the interval of the presents |
| `SwitchLsfgUsualPresent`, `...Retry` | on | on | back to the usual present when it cannot run, another try after 5 to 60 s (port 1213) |
| `SwitchLsfgPresentCores` | 0 | same | the cores of its thread, a mask; 0: any |
| `SwitchLsfgProfile`, `...ProfilePasses` | 0, off | same | GPU time by part every so many seconds; by pass (its waits cost time) |
| `SwitchLsfgCheck` | 0 | same | every so many seconds a frame's chain runs with the speed-ups and without, and is compared byte for byte |
| `SwitchLsfgDump` | 0 | same | so many sets of three pictures as shown into `lsfgdump/`: the game's, the generated one, the game's next |
| `SwitchLsfgDumpFrames` | "" | - | a test: "3010-3040 5200-5230" saves every picture shown in these frames (counted as `SwitchInputScript` does) at half the size |

Not here: the base's A/B halves, and `renut_lsfg_skip_overlay_presents` (off there; this port has no presents of an overlay alone).

What the log says: `[lsfg] ready ...` once (size, passes, memory), every 10 s `[lsfg] last 10 s: ... real fps, ... shown`,
`[lsfg] GPU ms a real frame, on average: ...` and `[lsfg] the game's queue held for ...`; `[lsfg pace] ...` for the presents;
`[lsfg check] ...` for `SwitchLsfgCheck`, one line for the chain and one for the drawn picture;
with `SwitchLsfgSceneOnly`: `[scene only] on: ...` once, every 10 s `[scene only] 10 s: ...` (how many frames went which way, the interface's draws,
rectangles and share of the screen, scenes taken at the generator's size) and `[lsfg] GPU ms a real frame, the scene alone generated: ... ; with its
interface: ...` (the two ways side by side, when a phase changes between them), `[scene only] a frame goes as with the option off: ...` once a reason;
with `SwitchLsfgCheck` also `[scene only check] ...`, the picture with its interface apart against the usual one, and `[lsfg check] the picture with its
interface ...`, as shown and laid over a standing scene: "0 different" in all of them;
`[lsfg] unavailable: ...` when it cannot run; `[lsfg] shader cache: ...` while the shaders are made.

The times on the console are above, under the heading; not measured there yet: Quality, a stage, the dock's clock. With a
display of 1920x1080 at the handheld's 460.8 MHz the generator takes 1.94 ms and showing the two pictures 5.5 ms, more than the 2.25 times as many pixels
explain. A check of the generated picture, 14 times over three changes between the two sizes, found the same bytes every time. The game's own GPU time was 16.5 ms
beside 16.1 without it, and the shaders came from the player's own cache in `/config/lsfg`.

### Measuring them

`SwitchDeko3DGpuPhases` knows them by name, beside the renderer's own switches: `scene0.75` (any part; the other phases have the
config's), `noaa`, `fxaa`, `smaa`, `cmaa2`, `nearest`, `bilinear`, `fsr1`, `mako` (choices: no `no` before them), `gather`, `regs`, `lean`, `blur`, `shafts`, `dofmix`, `down24`, `down48`, `down96`, `glow`, `postdead`, `lastcopy`, `tonehold`
(the tone map held, no tiles), `tone64`, `tone128`, `fsr` (3.1), `smaaone`, `smaaedges`, `smaaboth`, `smaaall`, `fxaaorder`, `cmaafew`, `cmaagather`, `steps`, and each with `no` before it. 60 frames after a change of the scene's size are not
counted. Two more only measure: `downtwice` draws the downsampling of the scene to 320x180 a second time over itself (the same picture; twice
its time means that the time is its own, much less that it waits for what the scene left to be written), and `movebox` draws the motion blur's five
passes in the middle eighth of the picture alone (**a wrong picture** outside). For example

    SwitchDeko3DGpuPhases = "base down24 down96 glow postdead glow+postdead blur+dofmix scene0.75 scene0.667"

### The scene's passes and draws

`gpu/scene_rules.h` says when each of these acts, `gpu/scene_passes.inl` and `gpu/half_layers.inl` do it. The pass profiler's report counts
how often. Names in brackets work in `SwitchDeko3DGpuPhases` ("no" before a name turns it off for the phase). "Same picture" is by reasoning
and, for the pre-pass, by `tools/deko3d/scene_rules_test.py`. The shadow maps are never the same as in the frame before.

**Every time of the pre-pass measured before 30 December 2026, 01:15, is of a broken one.** With `SwitchDeko3DPushConstants` on (the default) the
constants travel in the frame's own list, and the pre-pass's list, which runs before it, got none: its draws all used those of the last draw
before it. Without `prewhole` that is an alpha-tested draw of the scene, so the camera was right and the object's matrix was not; with
`prewhole` it is a shadow map's draw, so everything was drawn as the light sees it, and nothing was hidden. The counters show it: the same
524 draws passed 1.43 M samples in the pre-pass and 1.85 M in the scene without one, where the two have to be equal. What was drawn in a wrong
place may also have hidden what should be seen. Now the pre-pass sends its own constants into a buffer of its own. A check after any change here:
in the phase `prepass`, with `SwitchGpuPixelCounters`, the pre-pass passes as many samples as the scene's opaque draws do in `base`.

On the console (29 December 2026, the hub at 1280x720, a frame of 26.4 ms; see above): `earlyreads` makes no difference (0.03 ms). The pre-pass with
every opaque draw takes the scene's pass from 17.2 to 13.5 ms and costs 3.0 itself (524 draws, 330,000 vertices), so 0.7 ms are left. Hence
the choice of draws: with `SwitchDepthPrepassPixelsPerIndex` the GPU counts the samples each draw passes in the scene's pass, in about one
frame of 30, and only those join that passed at least so many for each index (a draw itself counts as 150 more). What a draw passed is the most
it can hide, so a mesh that shows little is not drawn twice. Nothing waits for the count, and a draw left out is as right as one that is in.
`...WholePass` puts the pre-pass before the alpha-tested draws the scene begins with (1.85 ms, 0.25 M pixels shaded, 0.10 M of them kept).
`...LeanVertices` takes a position-only vertex shader for the shaders in `gpu/scene_lean_shaders.inl`. `tools/deko3d/lean_positions.py` makes
that list: it runs the compiled code of a shader's variants on random inputs and lists it if the position is the same to the last bit in all
of them. Make it again, and then the variants, after a change to the vertex passes or to `uam`.

**Draws outside the view** (`gpu/draw_bounds.h`, `gpu/draw_bounds.inl`). The game leaves out whole models that cannot be seen, not their parts,
and its shadow maps get much that is outside of them: at the hub (30 December 2026, counted by the GPU) 360 of the 650 opaque draws of the two
shadow maps, with 336,000 of 566,000 indices, and some 200 draws of the scene's pass, with 170,000, had not one triangle left after clipping.
With `SwitchSkipUnseenShadowDraws` and `SwitchSkipUnseenSceneDraws` the render thread tests a box round the mesh with the matrices that
the draw's vertex shader reads and does not record a draw whose box is outside one plane of the view, near and far included (the pipelines
clip at both). Why the picture is the same: every point drawn is a mean of its triangle's corners, and "outside this plane" is a sum of the
corners' coordinates before the division by w, so no w can be a problem; a vertex with bones is a mean of the places its bones would put it, so each
bone has a box of the vertices it moves; and a box counts as outside only by 128 roundings of all that was added up, where the shader and the test
together can be off by 75. What cannot be told is drawn: a vertex shader that is not in `gpu/draw_bounds_shaders.inl`, instances, points and lines,
vertices that come with the command, buffers written more than once, weights of more than 1, a weight on a bone past the 76th, a number that is
none; the report names each reason with its meshes, vertices and indices. A bone past the 76th without a weight is no reason: the game's models have
255 in every place that a vertex does not use (19,376 of the 22,289 meshes in its `.model` files), and the shaders read zeros for it.
- `tools/deko3d/draw_bounds.py` makes the list. It runs the compiled code of every vertex shader on random inputs and takes those that
  put each vertex where the matrices alone put it (134 of 289, 68 of them with bones; within 5.1 roundings), whatever the other
  constants and attributes are, and with bones up to 255 in the places without a weight. Make it again after a change to the vertex passes that is not exact, or for new shaders.
- `tools/deko3d/draw_bounds_test.cpp` holds the box test against made-up meshes, bones and cameras, computed as the shader does it.
- On the console: a phase with `cullcheck` (`cullshadow+cullscene+cullcheck`) draws everything and has the GPU count the samples of the draws
  that would be left out. The report's line has to say `CHECK: right`; a `WRONG` names the draws in the log (`[bounds] WRONG`). A counter that
  has not been written when the frame's fence is through, or that is of an earlier frame, or that went back, is no verdict: such draws are "not
  counted", by reason, and the first of them are in the log with both values and times. An emulator may be that late; the console should have none.
  The marks are read eight frames after they were asked for: with two, an emulator's late ones fell among those of a later frame, and as soon as the
  camera turned they were counted for other draws (up to 2,700 "wrong" of 207,000; with eight: none of 3.06 million, on the same way).

**What it is worth on the console, by day** (30 December, 21:25, handheld 460.8 MHz, the Spagonia hub, standing; build d751d99, before the turned box, without
the machine copies; on and off in turn, 38 pairs with equal draws, 968 made a frame against 964): the game's thread 18.79 ms for 19.77, lower in 38 of
38 pairs; the render thread 5.50 for 8.67; a frame 19.02 ms for 19.99; the GPU the same (16.09 and 16.12). The emulator had shown a tenth of that. The
looking costs 3.4 ms of the game's thread, so a cheaper look is worth more than a finer one.
By night (30 December 2026, the same clocks, standing still, on and off in turn, pairs of equal draws):

| | Game's thread | Render thread | GPU | A frame |
|---|---|---|---|---|
| Town by night, off | 22.0 ms | 14.8 | 21.3 | 22.2 |
| on | 21.7 | 11.0 | 21.5 | 21.8 |
| on, `walkspare` | 22.0 | 12.3 | 21.4 | 21.7 |
| Rooftop Run by night, off | 20.2 | 11.8 | 19.7 | 20.6 |
| on | 21.4 | 9.0 | 19.8 | 21.6 |
| on, `walkspare` | 20.8 | 10.2 | 19.7 | 21.3 |

(During the stage's run another program wrote 0.6 to 1 MB a second to the card. All five rounds of on and off agree, but the run with the judge measures it again.)
In the town by night the GPU is what a frame waits for, so 0.45 ms is all there is to gain. In the stage the look loses 1 ms: the game hides 5,000 entries of the terrain itself there, and 1,820 are asked for
to leave out 580. So whether it pays depends on the place, and `SwitchSkipUnseenWalkJudge` (`gpu/walk_judge.h`) lets the game find out: it tries both for 64 frames
(eight blocks, off on on off off on on off, the middle of each block's frames), keeps the cheaper for 480 and tries again. The trying itself costs about 0.06 ms a frame.
`tools/deko3d/walk_judge_test.cpp` plays it with noise, loading and a moving player: 99 to 100 % right verdicts. On the console (31 December 2026, by night, standing still, a frame):

| | Never looks | Always looks | The judge |
|---|---|---|---|
| Town | 22.37 ms | 21.84 | 21.88 |
| Rooftop Run | 20.53 | 21.49 | 20.54 |

Every trial at these two spots went the right way (the look on in the town, off in the stage). Right after Sonic had lost a life in the stage one went the other way, for 480 frames.
On by default since. Checked in the emulator with the build that has the judge (town and stage by day, stage by night; 3.75 million meshes left out by night): no
mesh left out that had a pixel, no value wrong for a draw after one.

**The same, before the game's thread works on them** (`SwitchSkipUnseenInWalk`, `gpu/unseen_walk.inl`). By the time the render thread leaves a
draw out, the game's thread has set its material, looked for its lights, uploaded its matrices and bones and sent it. Nearly all of them come
from two walks over what the game wants drawn, and the hooks there look first: `82E29020` (a terrain bundle: one material, entries of an instance,
a matrix and a mesh; the bundle's hidden layers are asked first, by the game's `82E26688`, and `82E26498` gives the answers one by one) and `82E2C698` with `82E2C1B8` (a model bundle, and each mesh of it for its
instances). A bundle with nothing in the view is not run at all, as when the game finds it on a hidden layer; in others only what is seen gets to
the game's loop. The boxes are those the render thread made; the camera is read from the device's constants, the matrices and bones from where the
walk would upload them. The box is kept in the world while the matrix stays (with bones: for the frame), turned as the mesh is; with bones it is one
box round those of all bones and so a little larger than the render thread's. What it lets through is drawn and not tested again. What cannot be told (another vertex shader, no box yet, a pose that is not ready) goes the
old way. A draw leaves something behind for the next: the four local lights. Each draw sets them all, but a model's
instance without lights of its own does not, and is lit by those of the draw before; so is what comes after the walk. Hence the last lights of a
model bundle's left-out instances are set after all, and the last terrain entry of a pass that would have set some is drawn after all (`82E294A8`);
where a light is off but not black in the constants (a pass before left it so) no terrain is left out. In a scene without local lights none of
this is needed. A light that a draw puts off turns black and keeps the position and range of whoever set it last. That may be a left-out instance:
it sets that light once more before a drawn one that puts it off (`single ones once more` in the report counts them). A terrain entry without a light map is drawn with the last one, so that of a left-out entry is set after all, too.
`tools/deko3d/unseen_lights_test.py` plays both rules against drawing everything, on random passes. The game's own functions are called through `UNSEEN_ORIGINAL` alone.

Materials leave something behind as well (`gpu/unseen_setup.inl`). A bundle sets what its material has of what the shaders ask for, by name; what the
material does not have, the shader reads as an earlier bundle set it. Some of the game's materials count on that: a run in the emulator found a vertex
constant (c193) and texture slots 1, 3 and 4 that came from bundles which the walk had left out. So for each bundle left out as a whole it is known which
registers and slots its material would have written, from the material's lists and the shaders' name tables. A bundle that is drawn first gets those
of them that its shaders can read (all up to the highest they name) and that it does not write itself, from the last bundle that would have written
each. At a walk's end (`82E294A8`, `82E2CBB8`) all that is still pending is set, the last bundle's material and render states too if it was left out, and
the last draw is made after all if it was, for its matrices, bones and vertices: what follows a walk finds everything as the game would have left it. A material
with switches among its parameters, or with a texture that is not loaded yet, is set where it stands, and only its draws are left out (`materials set
for nothing` in the report, with the reasons). Whole numbers follow the rule, though no translated shader has a register for them. Most of the shadow
maps' bundles have no pixel shader: the game then leaves out that half of the set-up, and so does the list of what it writes. `tools/deko3d/unseen_setup_test.py` plays the rule on random walks: with it all is as without the walk, and without it 95 of 100 are not. The
report counts what is set after all (`what the materials not set leave behind`).
- With `cullcheck` everything is drawn, and three things are compared: the GPU counts the samples of what the walk would leave out (`CHECK: right`),
  the camera and matrix of each draw that was looked at are those the device holds then (`WRONG` 0.00), and `gpu/unseen_state.inl` keeps the
  device's state as it would be without the left-out draws: a draw that could read something only they set is named in the log (`[walk]`).
  Constants that only they set are overwritten with a mark between two draws, so that one which is written again with the same value is seen. For
  render states the engine's note of the last value is made to forget what they changed, so that the next one is sent; sampler states, whose bits are
  worked out from each other, are set twice, on what there is and on what there would be. The values that are set after all are compared with
  those that the game had put there, and a material's list of what it writes is made again each time and compared (`WRONG` 0.00). So whatever is
  named is a fault.
- The motion blur's velocity map wants each instance's matrix and bones of the frame before. Both are kept in the objects' update (82BC87B8 and
  82BB59F0, from 823C6400 and 82B920D0), its draws come from a loop of their own (82BC61F8), and nothing below the two walks writes to an instance,
  its pose or its model. So an instance that comes back into view has the right ones.
- `SwitchFsr3` counts the scene's draws to find its camera. So a draw that the render thread leaves out is counted before that, and with FSR on the
  walk leaves passes of the scene's size to the render thread.
- `SwitchTimeUnseenInWalk` (`walktime`) measures the looking, two readings of the clock a bundle; `SwitchCountUnseenInWalk` (`walkcounts`) counts
  what it met. For the price of the walk itself: `cullwalk+nowalkcounts`. What it left out is always in the report, and counts for the phases'
  1000 draws a frame.
- The check has one class of its own that is no fault: the position or range of a light that is black with the left-out draws and without them (`black
  both ways`). Each of the 455 pixel shaders with local lights multiplies all that it makes of the two, clamped to a number at each step, by the
  colour in every use (their GLSL was searched for uses that do not). Models leave none since the lights are repeated.
  Terrain by night does (fixed lists of up to three lamps an entry), for up to about a hundred draws a frame; to repeat those as well would cost more
  than it is worth.

- **Timings of the walk by night from a build before the turned box say nothing about its worth.** Up to d751d99 the box lay along the world's axes.
  That holds far more than the mesh where the light or the camera looks across those axes, and what it lets through is not tested again. So with the
  walk on MORE was drawn by night. Draws made a frame, standing still, on and off (emulator, 30 December 2026): town by day 965 and 960, town
  by night 2,453 and 2,118, Rooftop Run by night 2,182 and 1,946. The picture was right, but those 230 to 330 draws cost both threads and the GPU.
  Compare the draws made in both phases before the times. The check's line `outside for the render thread alone` shows the same (346 a frame there in
  the town by night, about 0 by day) and should be near 0 now. In `draw_bounds_test.cpp` the walk finds 98.2 % of the draws that the render thread
  finds, where it found 95.9 %, and none that is in the view (300,000 rounds). Not run in the game yet.
- Looking is not free. In the emulator it took 0.9 ms of the game's thread in the town by day and 1.4 ms in the stage by night, where the game itself
  hides four of five terrain entries, each of which is met two to four times for it. `SwitchSpareUnseenLooks` (`walkspare`) is meant for that: a
  bundle of which the look left out less than a third is drawn as ever for the next 4 to 11 frames, its draws tested by the render thread, and then
  looked at again. The report counts them (`where it did not pay`). The answer "cannot be told" is right for any bundle at any time, so the picture
  does not depend on the choice.

**Off the screen and left as it is** (counted in the emulator, 30 December 2026, Spagonia by day): shadow casters whose shadow cannot reach the view,
3 to 20 a frame of 175 to 345, with mostly 300 to 2,600 indices (10,900 once); the draws with a vertex shader the test does not know, 13 of
17 of them the velocity map's, of which one or two show nothing; render targets that are written and never read, none (33 copies a frame, each
read by a later draw). Draws behind others are many, 136 of 356 of the scene's and 105 of 390 of the shadow maps' without a sample, but the answer is
only there when they have been drawn; that of the frame before is not exact.

| Key | Default | Picture | What it does |
|---|---|---|---|
| `SwitchDepthReadsBeforeClears` (`earlyreads`) | on | same | The shadow maps are made ready for sampling before the scene's depth clear, so that the scene keeps its Zcull data |
| `SwitchDepthPrepass` (`prepass`) | on | same | The scene's opaque draws into the depth buffer first; only the pixels that stay are shaded |
| `SwitchDepthPrepassMaxIndices` (`prepass300`: 300) | 0 | same | Of them, only those of at most so many indices |
| `SwitchDepthPrepassPixelsPerIndex` (`prepix2`: 2) | 1 | same | Of them, only those that passed so many pixels an index in an earlier frame |
| `SwitchDepthPrepassWholePass` (`prewhole`) | off | same | The pre-pass before everything in the scene's pass |
| `SwitchDepthPrepassLeanVertices` (`prelean`) | on | same | Position-only vertex shaders in it, for the checked ones |
| `SwitchSkipDeadCopies` (`deadcopies`), `SwitchCarryClears` (`carryclears`), `SwitchSkipOverwrittenDepthClears` (`depthclears`), `SwitchEagerDepthTransitions` (`eagerdepth`) | off | same | Round 9's switches, reviewed; now phases of a measurement |
| `SwitchSceneR11G11B10` | off | other | The scene's colour in 32 bits a pixel instead of 64, without an alpha |
| `SwitchEarlyDepthShaders` | empty | same if the list is right | Depth tested before the listed pixel shaders in draws that write it |
| `SwitchHalfSizeLayers`, `...From` | empty | other | Smoke and sparks at half the resolution, laid over the scene once |
| `SwitchSkipUnseenShadowDraws` (`cullshadow`) | on | same | Shadow map draws whose mesh is wholly outside the map are not recorded |
| `SwitchSkipUnseenSceneDraws` (`cullscene`) | on | same | The same for every other target with colour and depth but the back buffer |
| `SwitchSkipUnseenCheck` (`cullcheck`) | off | same | A measurement, with one of the two: all is drawn, and what they would leave out is counted |
| `SwitchSkipUnseenInWalk` (`cullwalk`) | on | same | With both of the above: the game's thread leaves such meshes out before it works on them, where its judge (next line) finds that it pays |
| `SwitchSkipUnseenWalkJudge` (`walkjudge`) | on | same | With the walk: tries every 10 seconds whether it pays at this place, and leaves it if not |
| `SwitchSpareUnseenLooks` (`walkspare`) | off | same | With the walk: a bundle where the look did not pay is not looked at for the next 4 to 11 frames. By night no better than the walk alone |
| `SwitchCountUnseenInWalk` (`walkcounts`), `SwitchTimeUnseenInWalk` (`walktime`) | on, off | same | Measurements of it, with the pass profiler only: what it met, and the time it takes |
| `SwitchCheckDrawState` (`statecheck`) | off | same | A test: before each draw, all that is not what the last one had bound has to be marked as new. The render thread leaves draws out only after their state was taken over, so this is all that could be lost |
| `SwitchShadowCullIndices` | 0 | other | Shadow casters of few indices left out |
| `SwitchReflectionHalfRate` (`halfreflection`) | off | other | The small reflected scene drawn every second frame |
| `SwitchGpuPixelCounters`, `SwitchShadowMapCensus` | off | same | Measurements: pixels and vertices shaded a pass; shadow maps drawn as in the frame before |

### Controller

| Menu row (Input) | `config.toml` | Default | What it does |
| --- | --- | --- | --- |
| Vibration Strength | `VibrationStrength` | 1 | The motors' speed times 0 to 1; needs Vibration |
| Left Stick Deadzone | `LeftStickDeadzone` | 0 | The part of the travel around the centre that gives nothing (0 to 0.5), for a stick that drifts |
| Left Stick Anti-Deadzone | `LeftStickAntiDeadzone` | 0 | What the game sees right past it (0 to 0.9): makes up for the game's own dead zone |
| Left Stick Outer Deadzone | `LeftStickOuterDeadzone` | 0 | The part at the edge that already counts as fully pushed (0 to 0.5) |

The rule is the base's (`hid/stick_response.h`), each axis on its own, applied once where the game asks for the controller (`kernel/xam.cpp`); at 0
the stick's numbers go through untouched. `tools/deko3d/stick_response_test.cpp` checks it. The right stick has no such rows. The menu's texts are drawn
with a ready-made font: `tools/deko3d/menu_font_check.py` names the signs it lacks.

### Not taken over yet

* **CMAA2 in a changing size** (the base's port 2061): its textures are made anew with each change here. And its edges by red
  and green alone (port 2063): another picture, off in the base.
* **Two passes in one**: the glow's addition with the pass after it that writes how blurred a pixel is into the alpha, and the
  tone map with the glow. Both need one record of the hub's draws (`SwitchFrameLog`) to show what lies between them.

### The base's code rules (`UNLEASHED_RECOMP_SWITCH_BASE_RULES`, off)

`tools/switch-base-rules.py` writes `ppc_rules/` from `ppc/`: the statements get the base's names, the base's own scripts
(copied unchanged to `tools/renut/`) run over them, and `base_rules.h` gives the names this port's meaning. The build picks
the folder (`BASE_RULES=1 tools/deko3d/build.sh`). About two minutes. It needs the loaded executable as an image, which the
base's generator writes (`REXGLUE_DUMP_IMAGE`).

| Rule | What it does here |
| --- | --- |
| `ro_constants`, `ro_constants_cfg` | 13,692 float, 98 integer and 1,652 vector loads of read-only data, and 360 more found over branches, are constants |
| `stack_forward` | 786 vectors loaded from stack words just stored take the stored values |
| `call_reloads` | 953 loads after a call take the value known before it |
| `loop_locals` | 8,433 stretches of loops that call nothing, in 3,791 functions that do call others: 29,601 registers in locals |
| byte reversal of vectors | 47,602 aligned loads and stores without the mask table |

Rules that this port already has in its own passes (registers as locals in functions that call nothing, direct calls,
constant tables, inlined compares and copies) are not repeated. The narrow loop barrier already let a loop keep its registers
in registers, but the compiler still wrote them to the context on every pass; with `loop_locals` it writes them once, after
the loop. Vector registers stay in the context: the base's notes tell of a compiler fault around references to them, and
nothing is gained there. The 10,466 loops that only retry a compare-and-swap (reference counts) are left alone too: they
nearly always run once, and the code only grew. `loop_locals` runs last, because `call_reloads` does not see its
assignments.

In the program, against the same build without the rules: 1.4 % smaller guest code, `ldr` -2.7 %, `str` -1.5 %, `fcvt`
-12.8 %, `tbl` -25.9 %, `rev` -2.2 %. These are counts in the file, not time: the gain has to be measured on the console.

What could go wrong and what stops it: a mid-asm hook may change any register or memory, so its line ends everything a
rule knows; the port's compare-and-swap has a name the rules did not know and gets one they do; a function not called by
its `__imp__` name may be one the port replaces; and the four letters of the button names that `object_patches.cpp`
writes into the read-only data are no constants. `tools/switch-base-rules-test.py` checks these with 37 small functions and
turns all 261 converted files back into what they were, with and without the loop rule; 4,800 made-up functions with loops,
jumps in and out and calls are run before and after it. `BASE_RULES=2` builds the loads as well and compares every value with
the memory while the game runs (`[base rules]` in `stderr.log`, every ten seconds): five minutes of start, world map, running
through a hub and a conversation compared 117,077,900 values (98,913,318 of read-only data, 8,771,089 stack vectors, 9,393,493
over calls), none wrong.

### The base's generator (`UNLEASHED_RECOMP_SWITCH_BASE_CODE`, off)

The third form of the game's code, and the one that takes everything: the base's own generator (`rexglue`) reads the executable, the base's whole
chain (`tools/post_codegen.py`, about 130 steps, unchanged) works on the result, and the functions that the console's and the emulator's profiles
name (`UnleashedRecompLib/config/machine_copies.txt`, 1,758 of 66,840 since 2 January 2027, 760 before) get a machine copy each: a second form of the function made for speed, with its
registers and stack in locals and the small functions it calls written into it. The copies are **in place**, as in the base: the copy *is* the
function (a strong symbol over the generated form, which stays as `__imp__`), so nothing looks an address up and no hook stands between.

    tools/base-codegen/generate.sh <checkout of the base> <work folder> <default_patched.xex>
    BASE_CODE=1 PREDICTOR=1 RECONFIGURE=1 tools/deko3d/build.sh      # 2: without the copies, 3: copies and originals side by side (below)

| File | What it is |
| --- | --- |
| `tools/base-codegen/make_tree.py` | makes the work folder: the base's tools, this game's names, hooks, jump tables and copy list in the base's formats |
| `tools/base-codegen/drop_saves.py` | takes out the stores of the registers a function saves, which this port's own generator settings leave out too |
| `tools/base-codegen/bridge.py` | the headers through which the port's 137 `PPC_FUNC`s, 275 hooks and 28 stubs meet the base's code; refuses constants the port writes over |
| `tools/base-codegen/swa_to_base.py` | puts this port's own code beside the base's, statement by statement, to compare the two generators |
| `UnleashedRecompLib/base/` | the base's headers for generated code, as they are, with small stand-ins for the parts of its runtime this port does not have |
| `UnleashedRecomp/cpu/base_code.cpp` | the few symbols the code asks of the program around it |

What differs from the base: no store cards and no reset guard (its renderer reads those marks, this one has no use for them), no exception handler that
takes back a faulting guess (so no rule that needs one), and `REX_FPCR_ONE_MODE` stays off because it is not exact for denormal numbers.

**The two generators agree.** Before any rule ran, 66,227 of the functions were compared statement by statement: the same but for 394 that go on after
a call which never returns, two jump tables, two instructions and two calls into the kernel, each looked at. The 184 hooks in the middle of functions
are in the same places.

**State (30 December 2026).** 727 copies are made of the 760 functions listed: the port replaces the others or hooks into the middle of them. The build with copies
and the memory predictor starts, loads and shows the hub in the emulator as before. The copies against their originals (`BASE_CODE=3`, the title, the
world map, a loading screen, the hub and its people): 589 of 721 reached, in two runs 816,852 calls compared to the end and 992,098 up to a call that cannot be made twice, no
difference. The check build has to define `REX_INTERLOCKED_OFF`, as the base's does: with the interlocked loops in their short form the copy does them for
real, where the original stops in front of them; the first try without it named nine copies wrongly and took a lock twice, which hung the game. Not
taken yet of the base's exact switches: `REX_INDIRECT_SHARED` (its table keeps the
functions it found, and this port replaces some while the device is made), `RENUT_TRAIL_ADDRESSES`, `RENUT_FIXED_CTX`.

The same check in a stage (30 December, Rooftop Run by day, four lives until the game was over, and back to the map): 594 of 721 reached, 524,143
calls compared to the end and 568,234 up to a call that cannot be made twice, no difference.

**Functions this port replaces.** The base's chain knows a game's hooks from its own macros; this port has others (`GUEST_FUNCTION_HOOK`,
`GUEST_FUNCTION_STUB`, `PPC_FUNC`, the message dispatchers). A replaced function must not be on the copy list, for its copy and the port's version
would be two strong symbols, and it must not be written into the copy of a function that calls it, for that caller would then run the game's code past
the port's. The second does not show when linking: in the first run 16 such functions, video and natives among them, had been written into others.
`tools/base-codegen/port_hooks.py` reads the port's sources (457 functions), `make_tree.py` leaves them off the list, and `bridge.py` refuses code in
which one of them is copied or written in.

**Time on the console** (30 December 2026, handheld, charging, the clocks of 1.0.0, standing where the Spagonia hub starts by day; plain builds, the
middle of the reports; GPU 16.1 ms in all of them):

| | game's thread a frame | render thread | a frame every |
| --- | --- | --- | --- |
| this port's code, the base's rules | 21.2 ms | | |
| the same and the memory predictor (its helper: 14.5 % of a core) | 19.5 ms | | about 19.7 ms |
| the base's code, 727 copies in place, the predictor (helper: 18.6 %) | **18.1 ms** | 8.4 ms | **18.15 ms**, 55 a second |

**Direct calls and replaced functions.** `tools/switch-direct-calls.py` lets callers in `ppc/` and `ppc_rules/` reach a function without the detour
through its weak name, when this port does not replace it. Its list is as old as its last run: a replacement written later is passed by, silently. That
is how the first build with H.265 movies showed solid green logos on the console: the game's own MPEG decoder got the file whose pictures had been taken
out, because three calls went past the port's player. So run it again after every new replacement;
`tools/base-codegen/port_hooks.py --direct-calls FOLDER...` finds such calls, and `tools/build-switch.sh` refuses to build with one. The base's code makes
direct calls too, so `ppc_base/` has to be generated again as well.

### The base's library of natives

`tools/natives_find.py` of the base (1,941 natives of 43 games, by a hash of each function's instructions) finds 534 functions of this game. Most are
Microsoft's sound library (XAudio 2, XMA), C runtime and Direct3D, and hardly any of them runs here: this port has its own sound output and renderer.
Eight are replaced already (memcpy, memmove, memset and the chunk copiers), and of the seven that a profile names, six have no sample on the console.

What is left is the C runtime's `memchr` (831B2BD0; 22 of 8,445 samples), which the engine's string searches call. `SwitchNativeMemchr`
(`patches/native_hot_patches.cpp`) looks at sixteen bytes at once, reading only blocks that hold a byte the original reads too, and leaves r3, r5 and
r6 as the original does (4 million random calls on the PC, no difference). By llvm-mca it needs 11 cycles against 4 + 3 for each byte passed, so it
gains from some 4 bytes on, and from about 11 if the caller waits for its result. **Off** until `SwitchVerifyNativeHotFunctions`, which counts the
bytes passed, has said how far the game's searches go: a native has to cost at most 80 % of the generated code.

The other games' own natives do not apply: none in the library is of this engine, of Havok or of CRI's libraries.

### The scene's natives (`SwitchNativeScene`, on)

Twenty-three functions of the game's main thread written by hand for this processor (`UnleashedRecomp/patches/natives/`, one file each, each starting with what the
function does, where its time went and what is done differently): the walk through the terrain, a material's constants for both shaders, models, the light
field, the scene graph, culling by range and by view, and the 2D pictures' matrices and textures. They give what the game's code gives, to the bit.

| | |
| --- | --- |
| `SwitchNativeScene` | off: the game's own code runs (the plain form: a function with a native has no machine copy) |
| `SwitchNativeSceneOff` | some of them only, by address: `82E1A258 830C2F48` |
| `tools/native_lists.py` | makes the lists from the files' first lines; to be run after a file came, went or changed its first line |
| `NATIVE_GUARD=1 tools/deko3d/build.sh` | the checker: each call is run twice on the same live state, by the game's code and by the native, and all they wrote is compared; `[native]` in `stderr.log` |
| `tools/native_guard.py` | makes the game's code for the checker, with every store noted |

A function with a native is one that the port replaces: the base's generator has to know it **before** it makes the code (`port_hooks.py` reads the macros), or a copy
of a caller runs the game's code past it.

**Time on the console** (2 January 2027; Rooftop Run by night, standing where it starts; handheld, one session, the same clocks; plain builds without PGO and LTO;
four blocks of 30 seconds each; the same draws a frame in all three):

| main thread, ms a frame | 2.0.0's code | and 978 machine copies more | and the natives |
| --- | --- | --- | --- |
| all of it | 21.30 | 21.33 | **17.36** |
| the terrain's walk | 3.10 | 3.07 | 2.44 |
| a material for the pixel shader | 2.04 | 2.02 | 0.94 |
| a material for the vertex shader | 0.38 | 0.40 | 0.32 |
| a light into the shader | 0.23 | 0.12 | 0.00 |
| models | 0.51 | 0.60 | 0.40 |
| the light field | 0.15 | 0.14 | 0.12 |
| the scene graph's walk | 0.62 | 0.58 | 0.48 |
| a node's matrix | 0.26 | 0.26 | 0.15 |
| a bundle's parts drawn | 0.09 | 0.10 | 0.10 |
| culling by range | 0.55 | 0.63 | 0.36 |
| culling by view | 0.34 | 0.34 | 0.29 |
| 2D: matrix, corners, colours | 0.41 | 0.37 | 0.12 |
| 2D: which piece of a texture | 0.18 | 0.19 | 0.05 |

The picture still comes every 21.6 ms there, for the GPU needs that long: the gain is room, not pictures, until the GPU is faster. Two runs of the same code differ by up
to 0.08 ms in one of these lines. The 978 copies (every function that the recording named and that had none) changed nothing that can be measured.

**Checked** (the checker on the console: town, world map, Rooftop Run by day and by night): each of them was seen running; about 400,000 calls a run compared, none
different. Of `82E1BD30` only the calls are compared, as what it draws cannot be drawn twice; it is a loop of ten lines. `830C28C8` hands some 100 calls a minute back.

What the console said that no counting had:

* A 2D picture that takes its parent's turn and scale whole has no matrices of its own. The first form handed three calls in four back for that.
* The game's sine of 0 is that 0 with its sign. The checker found the other sign in one call of 300.
* Searching for all names side by side down to the bottom of the map lost to the copy (0.64 ms for 0.40). Remembering the way and looking at it again wins.
* Half of the night's pieces hang in two leaves of the culling tree: a list to search for them cost 0.21 ms. They are looked up now.
* A native for an object's lights and light field (82E1DB40) never won, 0.22 ms for the copy's 0.19, and is out.

**Eight more, for the dearest machine copies that were left** (2 January 2027, the same spot and the same draws a frame; before: the two runs without them; each line with
all that was written into it):

| main thread, ms a frame | before | now | |
| --- | --- | --- | --- |
| the walk over a 2D scene's casts, with the two 2D natives above (`830C38A0`) | 0.52 | 0.33 | 63 % |
| units updated one after the other, and in parallel (`82E6C180`, `82E6C0B8`) | 0.23 | 0.18 | 76 % |
| a name looked up in a map (`82E0F160`, the comparing of names within) | 0.24 | 0.18 | 74 % |
| a skeleton's animation controls (`82FB9C48`, with `82FBCF80`) | 0.16 | 0.12 | 75 % |
| a ray through Havok's sweep and prune (`82F72C28`) | 0.14 | 0.08 | 60 % |
| a keyframed body (`82F55CD0`) | 0.11 | 0.05 | 47 % |
| a polygon cut by a plane (`82498568`) | 0.10 | 0.03 | 28 % |
| all of the main thread, with what the port's own code saved (below) | 17.36 | **16.34** | |

Two of the ten that were looked at got none: `82BC61F8` (the Werehog's fur: no 16 bytes of it take more than 7 %) and `82FBA8C8` (animations sampled and blended: asking ahead
would have brought it to about 80 %; more needs the three blending functions written anew).

What the checker said about these: `82F55CD0` and `82F72C28` left out words that the originals write into their caller's frame (the arguments' own places, `r1+20` and on); no
caller reads them, they are written now. It names only the first difference of a call, so one like that is mended before the rest can be believed. The checker itself learned
three things: memory of its own where the game asks the system for a new block (`822C0328`), to begin late (`SwitchVerifyAfterSeconds`: the menus at their usual speed), and to
follow a ray into every shape, a mesh's tree and back to who asked. It must never follow the pool's lock (`82E03268`, `82E032A0`): the system's lock is not undone with the rest,
it stayed taken and the game stood still.

In the night stage, standing, walking and hitting: no difference in any of the 23. Compared to their end there: `82498568` 14,131 calls, `82F55CD0` 11,571, `830C38A0` 5,754, `82FB9C48` 274,
`82F72C28` 176 (30 more up to a mesh's triangles; on the PC 60,000 made-up worlds), `82E6C180` and `82E6C0B8` 3,513 each (town and map; in the stage up to the units' own code).

**The machine copies** were run against their originals in the same stage (`BASE_CODE=3`; its report is in `UnleashedRecomp.log`): 1,372 of 1,674 reached, 925,000 calls compared,
none different.

**2.0.1 against 2.0.0**, both as released (PGO and LTO, each with a training run of its own), one after the other on one console at the same clocks, the same spot: the main
thread needs 6.8 ms of a frame's 20 for 8.2 (17 % less), the render thread 4.3 for 4.5. The GPU sets the pace there (20 ms in both). The clocks were higher than in the tables
above: the two must not be compared with them.

### The port's own code on the game's thread (`SwitchCommandRing`, `SwitchCommandsInPlace`, `SwitchModifierCaches`, on)

The base has about 50 changes that take its own code off the thread that draws. They were written for another host, so none could be copied; this is what came of each kind:

| the base's | about | here |
| --- | --- | --- |
| a draw's way to the render thread (ports 1410-1420, 1568, 1630-1654) | 23 | batches, a queue token and buffers handed over whole were there; now one ring, commands written in place, memory asked for ahead |
| states and textures (1401-1409, 1569, 1643-1648) | 11 | states and samplers that did not change were already left out; now written in place as well |
| locks, waits, events (1170, 1178, 1588, 1670-1699, 1911-1913) | 17 | the port's own short forms do the same; nothing taken |

- **The ring.** Commands went over in 32 buffers of 512. Since the natives the game's thread is ahead of the render thread by more than these hold, and each batch that found none was copied
  into the queue and out again. Now one ring of 32,768 commands (1.3 MB); with no room in it, the old way.
- **In place.** A state or a draw was built on the stack and then copied into the batch.
- **The lookups of 2D modifiers** have a large cache each for the first three threads that ask. There was one, for the first, which was not the game's.
- **`SwitchPatchedTextureTable`** (off): a small table says whether a texture has a PlayStation picture. No gain.

**Time on the console** (2 January 2027; Rooftop Run by night, standing where it starts; plain build; on and off in turn, each time against the phases beside it):

| off | pairs | game's thread | render thread |
| --- | --- | --- | --- |
| `noring` | 6 | +0.36 ms (+0.24 to +0.85) | +0.91 ms |
| `noinplace` | 6 | +0.02 ms (-0.21 to +0.45) | +0.05 ms |
| `nopatched` | 5 | -0.01 ms (-0.16 to +0.43) | +0.19 ms |
| all three | 6 | +0.68 ms (+0.36 to +2.41) | +0.99 ms |

Writing in place shows nothing by itself; it stays, being the shorter way with the same commands. The lookups went from 0.17 to 0.09 ms between two runs (they have no phase). All of the port's
code on that thread: 3.26 ms before, 2.67 in this run, a quarter of which had the ring off. The frame is not shorter for it: here the GPU needs 21.6 ms.

### The memory predictor (`UNLEASHED_RECOMP_SWITCH_PREDICTOR`, off)

The base's (its `docs/memory-predictor.md`). A game's threads stand still for the memory a good part of their time: a load
that misses both caches costs 160 to 200 cycles. Two things ask for the lines earlier:

* **Rules** in the recompiled code: at a load whose value or address says what comes next, a prefetch of those lines
  (`REX_PF_LINES`, `_AHEAD`, `_ARRAY`, `_REL`). `tools/renut/prefetch_ahead.py`, unchanged from the base, puts them in.
* **The trail**: the loads that wait most write down where they are, one word a visit, five instructions that nothing waits
  for (`REX_PF_TRAIL`). A thread of the lowest priority (`os/switch/memory_trail_switch.cpp`, the follower itself is the
  base's file) finds the same place in what the thread did a frame ago and fetches what came next there into the L2 cache,
  which the cores share.

Neither can change what the game does: a prefetch only asks, and nothing waits for the helper. A wrong guess costs a line of
the cache and a trip to the memory.

The rules are addresses of this game's code and have to be found for this game: `UnleashedRecompLib/config/prefetch_ahead.txt`.

    python tools/switch-base-rules.py --image <dump> --predict UnleashedRecompLib/config/prefetch_ahead.txt
    BASE_RULES=1 PREDICTOR=1 RECONFIGURE=1 tools/deko3d/build.sh

Without `PREDICTOR=1` the same code builds as if the rules were not in it. In a build that has it: `SwitchMemoryTrail` (on)
is the helper, `SwitchMemoryTrailThreads` (2) how many threads it follows, `SwitchMemoryTrailAhead` (1500) how many visits
ahead it asks, `SwitchMemoryTrailLookUs` (100) its sleep between two looks, `SwitchMemoryTrailMaxPercent` (20; the base: 9) the most it may
use of a core, and `SwitchMemoryTrailJudge` (on) has it time its own work half a minute after the start and then every five
minutes: a thread it does not make 1.5 % faster writes no trail until the next look. `[trail]` lines in `stderr.log` say who
is followed, what the judge found and what the helper costs.

What is not taken over: rules that read memory through a guess (`list`, `via`, `path`, `log`). On the base a wrong guess that
faults is taken back by its exception handler, which this port does not have. `array` and `rel` read the next entry of a
table, and only on the page that the game reads at that moment. Also left out: the base's run-ahead helper, its fans (slower
on the console there), and what is off in the base.

**Finding the rules.** The base's recorder keeps a model of the caches while the game runs, about a kilobyte for each load
and store; this game has a million of them, and there is no PC build to run it in. `MISS_TRACE=1` builds a small one instead
(`cpu/miss_trace.cpp`): from each frame that `SwitchMissTrace = "3300 3900"` names, 36 million accesses go into
`miss_trace_<n>.bin`, in the format of the base's `tools/miss_replay.cpp`, which runs them through its model of the Switch's
caches with any rules. It runs in an emulator as well: the order of the accesses is the game's, not the emulator's. Then the
base's `prefetch_tune.py` and `trail_tune.py` search, with the code that `switch-base-rules.py --keep DIR` wrote beside the
recorder's (`DIR/raw`, `DIR/gen`): a recording is worth nothing without exactly that code.

**The rules in the file (30 December 2026).** Learned from four recordings of the Spagonia hub at two spots, judged on a fifth the search did not
see: 40 rules take 12.7 % off the main thread's cycles in the model, 509 loads that write the trail make it 33.7 % (waiting for the memory: 51 -> 17 %
of its time). The other threads lose 1 to 6 %, and 46 % more lines come from the memory, which the GPU shares: only a console can say what is left. Two
recordings number their places in the code differently; they have to be brought to one list before the search takes them together.

`tools/switch-base-rules-test.py` puts a rule at every load of all 261 files (629,987 of them) and checks that the code is
the same without the statements, and that the rules that follow do the same with them.

### Comparing pictures

`SwitchFrameDumpEvery = N` (off) writes every Nth frame, 60 at most, to `frames/`: `frame_<n>.bmp` is the picture before
the gamma pass, `final_<n>.bmp` the picture shown; `small_`, `large_`, `before_` and `after_` are the upscaler's and
the anti-aliasing's. It also logs one line of back end commands for each saved frame. `tools/deko3d/frames.py
list|png|compare` reads them.

`SwitchInputScript` (empty) presses buttons at given frames, for tests: `"start@1000-1500/100 a@1600-2300/90 lup@2800-3300"`
passes the title, picks the first place of the world map and walks (`hid/input_script.cpp`).

### Differences found on the way

* The interface's pixel shader took its texture index out of a word with a flag in it. A bindless handle has to come
  straight from a constant (Ryujinx leaves out a read whose handle it cannot follow back), so the deko3d build passes the
  index in a word of its own. The game's 1,385 shaders already do this in all of their 35,083 texture reads.
* The game's loading threads copy textures and buffers through a queue of their own, beside the render thread. The back end
  has one deko3d queue for both, and deko3d's queue is not made for two threads: its write position and the number a fence
  waits for are plain additions, so two submissions at once could overwrite each other's commands, or share a number and let
  memory be written again while the GPU still read it. The queue has a lock now (`Deko3DDevice::queueMutex`), and the lists
  of the copy queue leave alone what the render thread's keep between them (`Deko3DCommandList::copies`). The base records
  and submits on one thread at a time, so it never had this. One emulator run in some forty ended on it (GPU commands read
  that were none), while the PC was busy.
* A thread of the game that is made suspended and resumed at once could sleep for ever: `GuestThreadHandle::Resume` cleared
  the flag and signalled without the mutex the thread sleeps with, so a signal between the thread's look at the flag and its
  sleep was lost. The game starts some 16 threads a run that way, and one that sleeps on is waited for without end. Shown with the
  gap made 20 ms long: without the mutex the game stopped before its first picture, with it 3,055 such sleeps in a run all
  ended and the hub was reached. It is rare: none was lost in 8,192 sleeps of the old code with the gap as it is. `Resume`
  takes the mutex now. Release 1.0.0 has the same lines (they came with the Switch port; the
  original program waits on the flag itself and is right). `SwitchStallWatchLoadingSeconds` is for the next one of this
  kind: what every thread is doing, once a loading screen has lasted that long.
* `WaitForPresentTail` waited until the number of finished frames was equal to the number sent when it looked. While another
  thread presents (a loading screen's), more frames can be finished before the waiting thread looks again; the two are never
  equal then and it waits for ever. It waits for "at least as far" now. With `SwitchPerResourceLockWait` on (the default)
  a lock does not come here. Release 1.0.0 has the same lines.
* A loading screen is presented by a thread of its own that never takes the D3D thread's place (`sub_824ECA00` is called only
  where loading ends), so `Present` let it through without its wait for the render thread
  (`SwitchPresentWithoutRecordWait`): on a busy machine it could reuse the copies and the ImGui draw data of a frame the
  render thread was still reading. `Present` waits on any thread now. Found by reading, not seen. Release 1.0.0 has it too.
* Open: one emulator run (30 December, a loaded PC) stayed in the loading screen of a hub, with the main thread asleep and the
  threads that unpack the archives never started. It is after the fix of `GuestThreadHandle::Resume`, and neither of the two
  faults above is shown to be its cause. `SwitchShakeThreads` (a test, off) pauses the game's threads at random to bring such
  faults out; with `SwitchStallWatchLoadingSeconds` the log then says where every thread stands.
  It has not come back: three starts to that hub with 17,700 to 37,600 such pauses each (two of them beside three busy programs on six processors, all
  with the old wait of `WaitForPresentTail`) all loaded and ran on. That does not show it is gone. Test runs keep both watchdogs on, on the console too.
* Seen again on 30 December 2026 (town by day, in the emulator, a busy moment): the main thread stopped for good a few seconds into the loading, everything
  else ran dry within half a minute, and only the loading screen's own thread went on. That run had the watchdogs off, so where the main thread slept is not known.
* A guest event lost signals. The 360 lets the threads that sleep on an event go at the moment it is set; here (and in release 1.0.0) a woken thread looked at the
  event again. One that had been reset by then, or an automatic one set twice before two threads had woken, left a thread asleep for good. Shown with the event
  code alone (`event_test.cpp`, not in the repository): set and reset at once, or three signals for three sleepers, let all of them go in 0 of 12 tries before
  and in 60 of 60 now, also with threads that wake 3 ms late. `SwitchEventHandOver` (on) is the new form: whoever sets the event releases the sleepers itself, the oldest
  first; an automatic event with a sleeper stays unset. "[event]" lines count the signals that the old form would have lost. A wait for several objects
  (`KeWaitForMultipleObjects`, the sound threads) still looks again. `SwitchTestLateWakeMs` makes woken threads late, for tests.
  Most likely this is not the hang above. The load of the town by day, three times in the emulator (31 December 2026): the old form with threads that wake 10 ms late did not hang; the new
  form as late kept 100 signals of one automatic event, a thread that was called again before it had woken, which the old form survives; and in an ordinary run
  none was kept. So the cause is still open. The watchdogs are on in every test since, and a loading screen that does not end leaves the stacks of all threads.
* Not a fault of the port: a loading screen without an end when a file of the game is missing. A loader asks for it again and again (one emulator run,
  30 December, with a cut-down copy of the game: Tornado Defense; with every file there the stage loads and plays). The stall report names such files.
* `UpdatePipelineCacheSaving` read `SWA::SGlobals::ms_IsLoading` through a null pointer when no game was loaded (the
  install screen). Guarded here; release 1.0.0 has the same line.

### In an emulator

Ryujinx starts a program without a loader, so there is no process handle to map memory with: `kernel/memory.cpp` takes the
one that stands for the current process then, as the base does. On a console nothing changes. Release 1.0.0 does not run
there (it brings a driver of its own).

### Numbers at the edges

Two forms of the base's generated code were wrong where games are exact; both are the base's own findings (Tekken 6 lost its 2D to the first).

* `vrsqrtefp` with one Newton step gives 0.9999943 for 1 / sqrt(1.0). Both steps again since 30 December 2026 (`UNLEASHED_RECOMP_SWITCH_RSQRT_ONE_STEP`, off, brings the
  one-step form back): some 20 cycles more each, 881 of them in the program. Every console time before that evening was measured with one step.
* `vexptefp` outside -126 to 128 gave numbers without sense (2^-150 = -8.1e31). `tools/base-codegen/expte_range.py` sends the three places through the 360's limits.

### State

29 December 2026, in Ryujinx, with the player's own game files: the logos, title, world map, a hub (Spagonia) by day with its
people, shops and a conversation, and the loading screens are drawn as they should be, for up to 11,600 frames, with no
error of the GPU or the memory; since Vulkan went, too. The build with the base's code rules reaches the hub and draws it
right as well, with CMAA2 and MAKO on (3,150 frames, a third of a minute of them in the hub). `SwitchGpuPassProfiler`
reports through deko3d; Ryujinx divides its GPU clock by 256, so its times say nothing there. 4x MSAA with transparency
anti-aliasing, 4096 shadows and bicubic light maps at full resolution are drawn right too.

Open: in three emulator runs on the first PC (one before Vulkan went, two after; the last two at full load) the hub's
loading screen went on moving for one and a half to three and a half minutes without an end; other runs there took half a
minute. On a faster PC all eight runs that got as far as that screen reached the hub, three of them with only three or four
of its processors. The old runs did not record where the threads were, so the cause is not known. If it is seen again:
`SwitchStallWatchLoadingSeconds = 60` with `SwitchLog = true`.

On a console, 29 December 2026 (handheld, charging, the clocks of 1.0.0: GPU 460.8 MHz, memory 1600 MHz), the player's own
settings, standing where the Spagonia hub starts by day, the middle of the reports of 300 frames. 1.0.0 is a release build
(PGO and LTO), the other a plain one without the base's code rules:

| | GPU a frame | game thread a frame | render thread | main thread |
| --- | --- | --- | --- | --- |
| 1.0.0 (Vulkan) | 28.6 ms | 20.7 ms | 40.9 % of a core | 72.2 % |
| deko3d | 36.0 ms | 21.2 ms | 18.7 % | 58.7 % |

The picture is the same to the eye; the difference of two screenshots shows fine edges along the ground. **The GPU is slower,
not faster, and only where there is a depth buffer.** Full-screen passes take 20 to 40 % less than in 1.0.0; the scene takes
6.1 ms more (17.5 -> 23.6), and four smaller passes with depth 0.5 to 0.7 ms more each, however much is drawn in them.

Ruled out by reading the two drivers: the memory the buffers are in, the state set once at the start (all of deko3d's 146
registers read out of `libdeko3d.a`), the texture descriptors, the subtiling, the form of compressed depth (kind 0x86 in both).
Different: deko3d's side decompresses a depth target before it is read, 1.0.0's driver never does; a sampler with anisotropy
has the filter `MIN_ANISO` there and `MIN_LINEAR` here; the shaders come from another compiler. `SwitchDeko3DGpuPhases` (a
measurement, empty = off) switches the candidates one after another in one run and names the phase in every report. On the
console, the same place, 3 or 4 reports each, less than 0.06 ms apart:

| Phase | GPU a frame | |
| --- | --- | --- |
| base | 36.04 ms | |
| nozcull | 36.41 | Zcull helps |
| nozcomp | 36.16 | depth compression helps |
| noresolve | 35.30 | no decompression: main pass -0.38, the shadow map of 541 draws -0.24; whether the picture was right is not noted |
| nozcomp+noresolve | 35.77 | |
| aniso, ring | 36.06, 36.05 | nothing: the filter and the ring are not it |
| tiles, tilecache | 38.61, 38.68 | tiled caching is slower here (main pass +2.0); stays off |

So decompression is worth 0.74 ms at most. The other 7 ms are not in any of these.

**They were in the vertex shaders**, not in deko3d. The translator puts 269 of the 289 into a loop of two rounds for the reversed
depth, which uam does not unroll: they ran twice for every vertex. And all of them wrote 18 outputs, of which a pixel shader reads 10 at
most and a shadow map none. The passes `twice` and `vsdrop` (`tools/deko3d/port_passes.py`) take both away. The same evening, the same
place and clocks, 6 or 7 reports a phase, at most 0.06 ms apart (a build with both passes and the renderer's second group):

| Phase | GPU a frame | |
| --- | --- | --- |
| old | 28.88 ms | the new vertex shaders alone: -7.16 |
| base | 28.56 | with the renderer's second group: -0.32 |
| nostage | 28.81 | the copy stage's full stops: 0.25 of it (40.6 -> 1.0 a frame) |
| noprecise | 28.62 | 0.06 |
| novsinputs, nosametargets, cachedcmds | 28.56, 28.56, 28.54 | nothing |
| zread | 27.94 | compressed depth sampled as it is: -0.62, the shadows right; on since then |
| zread+zbc | 27.93 | the zero-bandwidth slots make no difference |

| Pass | with the old shaders | zread |
| --- | --- | --- |
| the scene, 1280x720, 612 draws | 23.59 ms | 17.99 |
| shadow maps, 1024x1024, 548 and 226 draws | 2.84, 1.64 | 2.13, 1.12 |
| 1280x720 with depth, 51 draws | 1.62 | 1.04 |
| 640x360 with depth, 13 draws | 0.76 | 0.29 |
| every pass without depth together | about 5 | about 5 |

**Later that evening (23:42 to 23:51), the same spot, clocks and settings, with the work of all four parts joined (shaders up to the vertex
part of round 3): 26.43 ms.** Seven to five reports a phase, their spread under 0.1 ms.

| Phase | GPU ms | What it says |
|---|---|---|
| base | 26.43 | scene 17.16 (17.99 before), shadow maps 1.94 and 1.03 (2.13 and 1.12), 51 draws after the resolve 0.94 (1.04) |
| noearlyreads | 26.45 | `SwitchDepthReadsBeforeClears` makes no difference here |
| nozcull | 26.91 | Zcull is worth 0.49: 0.27 in the second shadow map, 0.23 in the scene |
| nolean | 26.56 | `SwitchPostShaders` is worth 0.14, though the 320x180 RGBA16F pass is 0.15 slower with it |
| nopushconst+nosettled | 27.02 | the pushed shared block and the settled handles are worth 0.60: 0.40 in the scene |
| blur+shafts+dofmix+half | 26.02 | -0.40; not bit-exact, off |
| dofblend | 26.52 | +0.10, off |
| scene0.75 | 21.36 | the scene at 960x540, MAKO to 1280x720: another picture, a little softer |
| scene0.667 | 19.25 | the scene at 854x480, MAKO to 1280x720 |

The scene's pass is 17.16, 12.06 and 10.54 ms at the three sizes: about 11.8 ms go with the pixels and 5.3 ms do not.

A second run, with the per-draw profiler and its counters on (so its times stand only beside each other):

| Phase | GPU ms | What it says |
|---|---|---|
| base | 26.66 | one pair of shaders (`5A75A52C3F722625`, `666E7FB7FCAE0FB7`, opaque) is 12.24 of the scene's 17.11 ms: 495 draws, 1.74 M pixels, 1.9 layers of the screen |
| prepass | 25.97 | -0.70: the scene saves 3.69, the pre-pass costs 2.98 since it draws every vertex again |

Half of the scene's opaque draws have at most 300 indices and hold 7 % of them, so the phases `prepass<number>` limit the pre-pass to such
draws; they are not timed yet. The shadow maps are never the same as in the frame before (`SwitchShadowMapCensus`: 0 of 125 frames), so
keeping them is no way.

**30 December, 00:40 to 00:43, a build with the pixel part of the shaders' round 3.** The first round of phases counts, before `regs88`: from
that phase on every pipeline bind writes its register count, which costs the later rounds 0.2 to 0.4 ms.

| Phase | GPU ms | What it says |
|---|---|---|
| base | 26.80 | no gain from the pixel part; to be timed on its own |
| ~~prepass300~~ | ~~24.73~~ | **(void: the pre-pass drew with wrong positions, see "The depth pre-pass" above; times and pictures of its phases do not count)** |
| ~~prepass900~~ | ~~24.53~~ | void |
| ~~prepass~~ | ~~26.17~~ | void |
| regs88 | 34.8 | pixel shaders with at least 88 registers, so fewer warps at a time: +8. Scene +2.9, the full-screen passes nearly doubled |
| regs128 | 40.2 | +13: scene +6.1 |
| pswarps64 | +0.17 | no |
| nocodefetch | +0.01 | no |

So the GPU mostly waits for textures here, and how many warps share that wait decides the time: fewer registers and shorter waits are worth
more than fewer instructions.

**30 December, 01:00 to 01:10, the build of all four agents' third round (363d621), two runs.** Every phase three to five times, the rounds
within 0.05 ms of each other; base 26.76 and 26.83.

| Phase | GPU ms | pre-pass | scene | |
|---|---|---|---|---|
| base | 26.8 | | 18.55 | |
| ~~prepix1+prelean~~ | ~~23.53~~ | | | **(void: the pre-pass drew with wrong positions, see "The depth pre-pass" above; times and pictures of its phases do not count)** |
| ~~prepix2~~ | ~~23.66~~ | | | void |
| ~~prepass900+prelean~~ | ~~24.12~~ | | | void |
| ~~prepass600~~ | ~~24.22~~ | | | void |
| ~~prepass900~~ | ~~24.39~~ | | | void |
| ~~prepass1500~~ | ~~24.49~~ | | | void |
| ~~prepass3000~~ | ~~25.35~~ | | | void |
| ~~every form with prewhole~~ | ~~26.93 to 27.23~~ | | | void; this is how the fault was found: drawn with the constants of a shadow map draw, it hid nothing |
| glow | 26.55 | | | -0.21, exact |
| postdead | 26.76 | | | nothing |
| blur+dofmix | 26.37 | | | -0.39, not exact |
| down48 | 26.81 | | | nothing |
| consttwice, noconstgroups, zeroconst | 26.99, 26.83, 26.83 | | | the values sent per draw cost next to nothing now |

What the geometry costs (the picture is wrong on purpose in these):

| Phase | Frame | Scene | Shadow maps and full screen | What it adds |
|---|---|---|---|---|
| nodraw | 4.33 | 0.15 | 4.18 | the full-screen passes, clears, copies |
| onetriangle | 5.24 | 0.80 | 4.44 | +0.9: the state of the draws |
| smallvs | 6.69 | 1.09 | 5.60 | +1.45: indices and assembly |
| noinputs | 7.71 | 2.12 | 5.59 | +1.0: the vertex shaders' own work |
| noraster | 10.00 | 3.36 | 6.64 | +2.3: reading the vertex attributes |
| cullall | 11.70 | 4.95 | 6.75 | +1.7: triangle set-up |
| base | 26.8 | 18.55 | 8.2 | +15.1: pixels |

**30 December, 01:14 to 01:17: uam's shared barriers (the base's port 349, off there; the user allowed the test).** The same program with the
shaders compiled again; eleven rounds of base.

| Phase | GPU ms | |
|---|---|---|
| base | **24.55** | **-2.28** against the runs above, all of it in the scene's pass (17.69 -> 15.41); fifteen other passes within 0.04 |
| glow | 24.35 | -0.20 |
| blur+dofmix | 24.14 | -0.41, not exact |

A Maxwell warp has six barriers. uam gave each texture fetch one for its coordinates and one for its result, ran out of them in the scene's
long shaders and then waited for fetches nobody needed yet. With the flag, whatever is not needed inside its block shares barrier 5. The
instructions are the same. A missing wait would only show on the console, so `tools/deko3d/uam_hazards.py` follows every path of every
shader: none in 10,011 (of 85 waits taken out by hand it reported 82). The base repaired it on 30 December (it had looked at only the
first source register of a texture fetch); with the repaired form there is still none in 10,011. It is the default since then: 1048576 in uam's `banjoFlags` and in
plume's `uamFlags` (they differed before: 1471 and 447), compiler tag bnx8. `UAM_BANJO_FLAGS=1471` with the tool brings the old code back.

**30 December, 03:15 to 03:28: the 20 ms are reached.** The build of f5df2be with the shaders ordered, handed out and shared (uam's patches 44
to 46) in the package; three runs at the hub spot, five to fourteen reports each phase, all within 0.05.

| Phase | GPU ms | |
|---|---|---|
| base | **23.16** (23.20 in the second run) | -1.19 against the 24.35 before (merged glow on): the scene 15.41 -> 14.49, the rest in the glare and shadow passes |
| leanshadow | 22.90 | -0.26, of about 0.7 hoped for |
| prepix1+prelean | **19.77** | -3.39: 90 draws a frame go first, for 0.56 ms |
| prepix1+prelean+prewhole, prepix2+prelean+prewhole | 19.78, 19.79 | nothing more |
| short | 23.04 | -0.12 |
| focus | 23.17 | nothing: too little of the picture is in focus. Off |
| unseen | 22.98 | -0.18; its pass 0.43 -> 0.26, and 0.45 -> 0.27 with the camera turning |
| prepix1+prelean+leanshadow+short+unseen | **19.34** | all that gained, together; 1.0.0: 28.6 at this spot |

With the camera turning all the way round (angles differ from phase to phase, so only roughly): 21.2 in base, 16.9 with all of them.

The proof the first pre-pass did not have, counted by the console's GPU (`SwitchGpuPixelCounters`): of base's 1.940 M samples that pass in the
scene's pass, 1.840 M pass in the pre-pass and 0.099 M in the draws that are not part of it (1.43 M in the broken one). The scene shades 1.17 M
pixels in place of 2.09 M. No holes in 26 pictures of the run, eight of them with the pre-pass, nor with the camera turning.

On by default since then: `SwitchDepthPrepass` with `...PixelsPerIndex` 1 and `...LeanVertices`, `SwitchLeanShadowStreams`, `SwitchPostShortFocus`,
`SwitchPostMotionBlurUnseen`, and the three compiler patches (`variants.py --no-order --no-hand-out --no-share` brings the old code back). Seen at the
hub only: stages, nights, films and cutscenes have not been looked at with them on a console.

**30 December, 04:49 to 04:58: draws outside the view left out, 16.10 ms.** The build of bbdb4c8 with the memory predictor, standing at the hub spot;
medians of 7 phases each (base 15, notrail 14). "Game" and "render" are the CPU time of the game's thread and of the render thread a frame.

| Phase | GPU ms | Game | Render | A frame every |
|---|---|---|---|---|
| base | **19.40** | 20.62 | 7.65 | 20.70 |
| cullshadow | 18.03 | 20.55 | 8.18 | 20.67 |
| cullscene | 17.47 | 20.52 | 7.83 | 20.68 |
| cullshadow+cullscene | **16.10** | 20.56 | 8.32 | 20.60 |
| leanprepass+leanscene | 19.30 | 20.34 | 8.43 | 20.69 |
| tone64, tone128 | 19.23, 19.27 | 20.49, 20.42 | 7.6 | 20.6 |
| notrail (the memory predictor's helper asks for nothing) | 19.38 | 21.69 | 7.60 | 21.68 |

A frame leaves out 394 of 805 shadow map draws (351,000 of 628,000 indices) and 247 of 705 in the scene (181,000 indices). The second run had the
console's GPU count them (`cullcheck`), standing and with the camera turning all the way round: 1,715,654 draws, no sample, no primitive after
clipping, none uncounted. On by default since then. `leanprepass`, `leanscene` and the tone map's tiles gain 0.1 to 0.2 ms, the first two for
0.8 ms of the render thread: off. **The game's thread is now what a frame waits for**, not the GPU.

The memory predictor, the third run (18 phases each, draws outside the view left out in both): with `SwitchMemoryTrailMaxPercent` 40 in place of
9 the helper takes 14.8 % of a core and the game's thread 19.38 ms a frame against 21.43 without its asks (-2.05); with 9, where it was above its limit
all the time, 20.62 against 21.69 (-1.07). The GPU's time is the same with and without (16.09, 16.06). The default is 20 since
then, by the owner's word (the base keeps 9). The model on the PC promised three times as much.

A stage, the first with the new defaults (Rooftop Run, Act 4, about a minute until the rings were gone; the scene moves, so only roughly): 15 to
20 ms of GPU, but 27 to 32 ms of the game's thread in the fuller parts, a frame every 28 to 33 ms. The pictures are whole. So a stage waits for the game's
thread too, by more than the hub.

What the counters say about the shadow maps (764 draws a frame, 3.0 ms): of the 650 draws of the largest two groups, 566,000 indices and 2.7 ms, 360
draws with 336,000 indices have nothing left after clipping. They lie outside the map and cost their vertices all the same.

### 1.0.0's shader code against this one's

Read from the machine code in a pipeline cache that 1.0.0's driver wrote on the console (round 16's build, 423 pixel and 428 vertex
shaders), counted by the same tool (`shader_stats.py`'s) as uam's. Which is which: the constants and inputs read, the number of texture
instructions and the words written, equal or all but one. Counts, not times.

**1.0.0 did not run the vertex shaders twice.** Not one of its 428 has a loop: Mesa unrolls the two rounds (the SPIR-V asks for it) and
merges what they share. So its 17.5 ms for the scene had none of that work in it. What this port runs now is shorter than its code:

| Vertex shader (state) | 1.0.0 | before (a loop, run twice) | now |
| --- | --- | --- | --- |
| 666E7FB7FCAE0FB7 (rigid) | 343 instructions, 24 registers | 543, 109 | 264, 45 |
| 6ACA504620A1AF6E (skinned) | 711, 48 | 729, 97 | 387, 37 |
| 54CD2EA25C9C0F31 (skinned) | 758 to 848, 48 to 56 | 807, 109 | 461, 45 |

**Its pixel shaders are longer, but hold fewer registers.** The ten that draw most of the hub, weighted by the indices drawn with them:

| | 1.0.0 | here |
| --- | --- | --- |
| instructions | 468 to 598 | 357 to 492, 15 to 36 % fewer |
| clocks one warp waits for itself (`issue`) | 1330 to 1711 | 749 to 1168 |
| texture instructions run | the same | the same |
| registers | 53 | 71 |
| warps a shader core can hold at once | 38 | 27 |

Most of the difference in instructions is moves (86 to 155 against 31 to 48) and the look-up of each texture's descriptor, which is not needed
here; two of the ten also hold a second form of the shadow filter there, which does not run. The arithmetic is the same to a few
instructions. NAK orders the instructions before it hands out registers, so that few values are alive at once; uam does not. The program headers say the same: inputs,
interpolation, outputs, discard, subtiling, Zcull bounds, the interlock. In the state of the shader cores two registers differ:
SET_PS_WARP_WATERMARKS' upper mark (128 here, from the kernel's warp count; 64 there), and the instruction prefetch (off there, not written
by deko3d).

Whether fewer warps cost anything only the console can say, and it can go either way: another port on deko3d had a pass of 16 fetches get
faster with more registers (port 1206), because fewer warps push fewer lines out of the texture cache. Phases for one run:

    SwitchDeko3DGpuPhases = "base regs88 regs128 pswarps64 nocodefetch"

`regs88` and `regs128` raise the pixel shaders' register count and change nothing else (at most 20 and 16 warps). Slower: fewer registers are worth
work in uam. Faster: the count can be raised for good. The same: registers are not it.

Not checked yet: anything else on the console: the stages, the night, cutscenes and movies.

### What a draw costs before its pixels

These phases of `SwitchDeko3DGpuPhases` take the hub's draws apart. Each does one thing more than the one before it, so the difference of two
neighbours is that thing's time. They touch only draws with vertex inputs and a depth test or depth write, and the picture is wrong while they
run. Read them by pass (`SwitchGpuPassProfiler = true`): the scene and the two shadow maps, not the whole frame.

    SwitchDeko3DGpuPhases = "base nodraw onetriangle smallvs noinputs onevertex noraster cullall noraster+noconst consttwice"

| Phase | What the GPU still does | More than the phase before |
|---|---|---|
| `nodraw` | state, bindings and constants of every draw | |
| `onetriangle` | and the first three vertices of each draw, with its own shaders and those pixels | starting a draw |
| `smallvs` | all indices, a vertex shader without inputs, nothing rasterized | reading indices, a small shader's vertices |
| `noinputs` | the draw's own vertex shader, every input a constant | shading and exporting |
| `onevertex` | every input fetched, always vertex 0 (stride 0) | fetching from one place |
| `noraster` | the real vertices | fetching from memory |
| `cullall` | clipping, and culling of both faces | clip and cull |
| `base` | everything | set-up, depth and pixels |

`noraster+noconst` against `noraster`: the constants sent with the draws. `consttwice` against `base`: the same constants sent a second time.
That the GPU still shades vertices with the rasterizer off is assumed; if `noinputs` is no slower than `smallvs`, it does not.

Three more candidates: `constgroups` (`SwitchDeko3DConstantGroups`, on, same values): of the 64-byte groups the game sets, only the changed ones
are sent; `noconstgroups` is the old way. `zeroconst` (`SwitchDeko3DZeroStreamConstant`, off): an input the vertices do not have is a constant,
not fetched from the stream of zeros; its w may differ. `balance`: register 0x0374 (`SET_BALANCED_PRIMITIVE_WORKLOAD`) 0x11, where deko3d
writes 0 and NVK writes nothing.

In the hub 422,000 vertices are shaded in the scene with 8.1 inputs each on average, 3.4 million inputs a frame; one shader
(666E7FB7FCAE0FB7, 8 inputs, 18 outputs) has 258,000 of them. Vertex and index buffers are already in memory the GPU caches, and index buffers
of 16 bits stay so. Of the vertex side's registers, deko3d and NVK set only 0x0374 and 0x02D0 (`ring`) differently.

### Streams for the shadow maps (`SwitchLeanShadowStreams`, on; phase `leanshadow`)

On the console the phases above gave, in ms (the scene's two passes / the two shadow maps): `nodraw` 0.15 / 0.13, `onetriangle` 0.80 / 0.24,
`smallvs` 1.09 / 1.51, `noinputs` 2.12 / 1.34, `onevertex` 2.17 / 1.37, `noraster` 3.36 / 2.30, `cullall` 4.95 / 2.32. The step from
`onevertex` to `noraster` (1.2 / 0.9) was taken for the memory that the vertices are read from. It is not: see "What the streams saved" below.

From the files of the hub (Spagonia's terrain, 2,199 meshes, and 1,432 other meshes), counting vertices in batches of 32 vertices and 32 triangles, which
gives 0.782 a terrain index where the console counted 0.77 to 0.79:

| | terrain | objects, people, Sonic |
|---|---|---|
| bytes a vertex now, mostly | 44 | 40 to 52, 104 |
| shaded / vertices there are | 1.05 | 1.43 |
| of these a shadow map reads | 12 | 20 (with bones) |
| different ones for a shadow map | 0.53 | 0.70 |
| shaded with a stream of their own | 0.71 of now | 0.89 of now |
| bytes read with it | 0.19 of now | 0.33 of now |

The game has a vertex once for each normal and texture coordinate, so another order of the triangles is worth little (0.71 to 0.65 for the
terrain's shadow maps, 0.98 for the scene) and is not done. The stream (gpu/lean_streams.h) keeps the words that the shader reads, each
different vertex once, and the indices in their order with their strips: the GPU gets the same corners of the same triangles in the same
order, so the picture is the same to the last bit. Checked: 19,318 made-up meshes (tools/deko3d/lean_streams_test.cpp) and the game's own
(6,830 streams), every index fetches the words it did, none wrong.

They are made on the render thread at a mesh's first shadow map, from the game's copy of the buffers, at most 256 KB of its vertices a frame
and 64 MB in all; loading does nothing more. A mesh whose buffers were locked for writing more than once keeps the game's streams. The pass
profiler's report has a line "lean streams" with the draws, those still waiting, the memory and the time it took.

### What the streams saved, and where it came from

0.7 ms was expected of the shadow maps' streams and 0.26 came. Two runs with and without them, one with the counters of vertices shaded
(with the counters / without them for the times):

| | map #1 | map #0 |
|---|---|---|
| vertices shaded, thousands | 294.2 -> 256.7 (0.87) | 163.7 -> 160.3 (0.98) |
| bytes a vertex | 44 -> 12 to 24 | the same |
| ms | 2.10 -> 1.94 / 1.92 -> 1.69 | 1.05 -> 1.03 / 1.00 -> 0.97 |

Map #0 is the experiment that tells the two effects apart: its vertices shrank to about a third and hardly fewer were shaded, and it gained
0.02 to 0.03 ms. Both maps together give 4.3 to 5.5 ns for a vertex that is not shaded, and 0.7 to 2.1 us for a megabyte that is not read. So

- the bytes of a vertex are nearly free (some 5 MB less in map #0: 0.01 ms). The estimate had put three quarters of 0.9 ms on them. The
  phases misled it: `onevertex` also makes every triangle a point, and what the GPU does with real triangles behind the vertex shader, with
  the rasterizer off too, was counted as reading. (What exactly it does there the logs do not say.)
- fewer vertices came out than the hub's files had promised: 0.87 and 0.98 against 0.71 for all of the terrain. Those files' meshes are not
  drawn equally often, and most of what the maps draw has few vertices twice.

### Streams for the pre-pass and the scene (`SwitchLeanPrepassStreams`, phase `leanprepass`; `SwitchLeanSceneStreams`, phase `leanscene`; off until timed)

The same streams for two more kinds of draws. By the numbers above little is to be expected:

| | before the numbers | now | why |
|---|---|---|---|
| pre-pass | 0.15 ms | 0.03 (0.00 to 0.07) | 44 K vertices shaded; 0.70 of them left if they were the terrain's large meshes, 0.98 as in map #0 |
| scene | 0.25 to 0.3 ms | 0.03 to 0.04 | 350 K vertices shaded, 1.5 % of them twice; 4 MB less to read: under 0.01 |

The pre-pass. Its draws come from the position alone if the vertex shader is in gpu/lean_prepass_shaders.inl. tools/deko3d/lean_inputs.py makes
that list out of gpu/scene_lean_shaders.inl (whose position-only forms are known to give the scene's position to the last bit): it compiles
each shader's position-only form for each thing the renderer may know of the bones, and looks which attributes the final code fetches. Without
bones 19 of the 20 fetch attribute 0 and no other. Where the code decides by vertex boolean b0 at run time (14 of the 19), it was also run on
8,192 inputs with b0 clear, once more with other bits in every other attribute: the same position; with b0 set the same test finds a
difference, so it can tell. Refused: 4620B236DC38100C (its position takes the normal), and every draw with bones. The position's words are
the game's (`lean_streams_test.cpp`), the format and the triangles too, so the second depth test compares equal values. A mesh of the shadow
maps already has this stream: the same one is used.

The scene. An opaque draw that writes depth comes from a stream of what its vertex shader has inputs for. Nothing is converted: an attribute is
kept with its words and its format, or left out because the shader has no such input. The list is the shader's own (`vin=` in its text, by
which plume binds the attributes; in all 289 vertex shaders it is exactly what they declare, and none reads a buffer besides). Of the
scene's shaded vertices 61 % are 666E7FB7FCAE0FB7's, and 93 % of the terrain's vertices go from 44 to 32 bytes with it (57 % of the scene);
none of the shaders of the hub that were looked at (96 %) reads the colour, so nearly every other mesh shrinks too (objects: 40 to 28, 52 to
40, 44 to 32). A layout of more than 48 bytes keeps the game's stream (some meshes of 104).

A pre-pass draw whose scene draw has such a stream takes the position's stream or that same one, never the game's: its pipeline is made from
the scene's and has its layout. A half-size layer or a coverage hand-over draws with the game's streams.

## Training

A release is built twice (profile-guided and link-time optimisation). The first build counts, while it is played, how often each branch
of the game's code, of the port and of the deko3d back end is taken; the second one is arranged after those counts. The way is the renut
ultimate base's (its docs/building.md, section 4). Before, this port wrote hundreds of `.gcda` files into `pgo/`, 27 to 125 seconds a
time, and left out the game's code of the base's generator (`UnleashedRecompBaseCode`).

1. **The recording build:** `LTO=1 PGO=generate BASE_CODE=1 PREDICTOR=1 BUILD_DIR=build/switch-pgo-gen tools/deko3d/build.sh`, then
   `tools/package-switch-nro.sh`. It is slower than a normal build. It writes `pgo-deko3d/session_<N>.stream` beside the NRO, one file for
   each start of the game: 2 minutes after the start, every 2 minutes from then on, and when the game is left by its own menu. Closing it
   from the HOME menu loses the time since the last write and nothing else. `pgo-deko3d/dumps.txt` has a line for each write.
2. **The profile,** on the PC that made the recording build (the recordings name its folders):
   `python tools/pgo_merge.py <folder with the recordings> --all` fills `pgo-deko3d/` at the root of the sources. It stops when there is a
   profile already; `--gen-build <the build's ELF>` refuses recordings older than that build.
3. **The build with the profile:** as the first with `PGO=use` and a build folder of its own.

Nothing may change between the two: not a source file, not `ppc_base/`, not the folder of the sources. GCC finds a function in a profile by
its file's path and its line, and by the shape of its code; what does not fit loses its counts and the build says nothing.

Recordings and profiles are made from the game's code: like that code they are not in this repository and are not passed on.

Not visible to the link-time optimisation: `quiet_calls_switch.cpp` (names used by assembly outside a function), `plume_deko3d.cpp` (the
`__wrap_` function), `shader_cache_deko3d.cpp` (embedded files), and the libraries (uam, SPIRV-Cross, the block decoders, the video
decoder), which are not trained either.

## Smaller game files

The port can read four kinds of files made on a PC from the player's own (`tools/media`): the movies' pictures as H.265, the music and the voices as Opus,
the movies then in ZXC blocks, and anything else in LZ4 or ZXC blocks; also the archives with LZ4 instead of the Xbox 360's LZX, which nobody uses at present. They lie next to the game's files or in their place. The game
sees the file it asked for: its name, its size, its place in a folder's listing. The idea, the formats' models and the decoders are the renut ultimate base's
(`docs/media-compression.md` there), rr6-nx's, culdcept-nx's and Sonic Adventure 2's port's, all GPL-3.0.

| File | Made by | Key (default) | What it is |
|---|---|---|---|
| `NAME.sfd.hevc` | `sfd_hevc.py` | `SwitchH265Movies` (on) | the movie without its MPEG-1 pictures, and the pictures as H.265 |
| the same file | then `sfd_sound.py` | `SwitchOpusMovieSound` (on) | the movie's sound as Opus in it too, 5.1 folded to stereo |
| `NAME.sfd.hevc.lz4b` | `pack_files --movies` | the same two | `NAME.sfd.hevc` in ZXC blocks of 256 KB; asked before it |
| `NAME.csb.adxo`, `NAME.cpk.adxo` | `adx_opus.py` | `SwitchOpusSound` (on) | the file without its ADX blocks, and the sounds as Opus |
| `NAME.ar.lz4a`, `NAME.pfd.lz4a` | `pack_files` | `SwitchPackedFiles` (off) | the archive with LZ4 in the place of its LZX data: 26 % larger, 3 to 9 times as fast to unpack; only made with `--archives` |
| `NAME.lz4b` | `pack_files` | none | the same bytes in LZ4 or ZXC blocks (the base's container, with check sums) |

The keys change nothing for a game folder without such files. With the key on, all but the last answer before NAME; NAME answers when they are missing, cut
short or damaged, and with the key off. When NAME is not there, they answer whatever the key says. NAME.lz4b only answers when NAME is not there. One line
in `stderr.log` says which file plays (`[movie]`, `[sound]`, `[archive]`), and why not when one was refused. H.265 and Opus lose a little of the picture and the
sound; LZ4 and ZXC lose nothing.

### How the game is made to take them

The game reads bytes; what it gets instead of the replaced data is a tag, in the place where that data was, and the function that would decode the data looks for
the tag. Everything around it (time stamps, headers, loops, subtitles) is the original's, so seeking, skipping, pausing, the languages
and the streaming stay the game's own business.

* **Movies** (`media/movie_file.h`, `os/switch/movie_player_switch.cpp`, `patches/movie_hevc_patches.cpp`): each MPEG-1 picture is a slice start code, the tag (the movie, the
  picture's display index, a check sum) and zeros. `sub_831A32D8` (all slices of one picture) takes the tag and finishes the picture at once;
  `sub_83180F10` (a finished frame goes to the game) gets the picture from the decoder. One thread reads the H.265, one decodes it, eight pictures ahead, on
  the Switch's video decoder (`thirdparty/nxvideo`, devkitPro's FFmpeg with nvtegra; `SwitchH265Hardware = false`: on the CPU, for an emulator).
  The game's thread waits 33 ms at most for a picture, and not at all while the decoder is behind: then the last picture stays, and the decoder leaves
  pictures out and goes on at a keyframe (one every 120 pictures), so that a picture is never shown more than five late against the sound. When the video decoder does not
  open, or needs more than 30 ms a picture, the movies after that one are the game's own files. `SwitchH265TestDelay = 60` makes it that slow on purpose.
  Where the game's own file is not there (the web installer leaves it out) the H.265 plays whatever happens, and whatever the key says: when the video decoder does not
  open, or gives no picture any more in the middle, FFmpeg's decoder on the processor goes on, with a line in the log. It starts at the last keyframe again, or goes on at
  the next one when it would not be back in time before that (4 seconds at most); the last picture stays so long and the sound goes on. The next movie asks for the video
  decoder again; after the second failure none does.
  `SwitchH265TestFail = 1` lets it not open, `= n` stop at its n-th picture (with `SwitchH265Hardware = false`, for an emulator: FFmpeg's in its place).
  On the console (30 December 2026, handheld): both logos and 4 minutes 30 of New Game's opening movie (1280x536): 8,329 of 8,329 pictures shown, none late,
  none failed; 3.1 to 3.4 ms a picture to decode (11.6 the longest) and 0.4 to 0.55 to lay out, beside the 33 ms a picture has; the reading 17 ms for each block.
  And with the web page's own file (217 MB for the game's 716, the sound as Opus; 30 December 2026, 4 minutes of it): 7,200 pictures, none late, none passed over;
  the first minute of what the mixer gave (`SwitchAudioDump`) lies 5 ms from the movie's own sound, volume 0.99, difference -16.3 dB, as the file by itself (-15.8).
  Two hitches of the game's thread, 447 and 297 ms, both at the moment of `SwitchMediaLog`'s report (every 300 pictures, written to the card) and while
  another program was sending files to the same card. `SwitchMediaLog` and `SwitchLog` are off for a player.
  In the log the movie's clock, which is the game's own, is 80 ms behind the samples given to the mixer all the time: that is where the count starts (the first picture is asked for
  80 ms before a 5.1 movie's sound starts, 15 to 19 ms with the logos), and it does not grow (75 to 87 ms over 270 s). Three times it was 360 ms for a moment: there the game's main thread
  stood for 275 to 284 ms, each time at the half minute at which several reports are written to the log, so most likely the card; the sound went on without a gap, and the picture had caught
  up a few frames later. So the key is on.
  Of the packed file the reader's thread unpacks everything, for the decoder and for the game (whose reads of the movie find the next 256 KB ready). When a block is damaged,
  `NAME.sfd.hevc` goes on from there, or NAME itself from the game's next read on; without either the place is zeros, a hole of up to 128 KB in the game's view of the movie.
* **Sounds** (`media/sound_file.h`, `media/sound_player.h`, `patches/sound_opus_patches.cpp`): each 18-byte ADX block is a tag (the sound, the block, the channel, a
  check sum). `sub_8316AFE0`, the ADX decoder of the game's sounds (the movies have an older one), hands the blocks' samples over from what a thread of its own has decoded ahead. The game's mixer
  holds a lock that its main thread waits for, so nothing is decoded there. The start of every sound (160 ms) is decoded when the file is read and kept, which
  also makes a loop's jump back free; the loop points are the original's to the sample.
* **The movies' sound** (`tools/media/sfd_sound.py`, `media/movie_file.h`, `sound_player.cpp`'s `MoviePiece` and `TakeMovie`; `SwitchOpusMovieSound`). 22 of the 36 movies have
  one, 14 of these a second stream: the first for English voices, the second for Japanese ones (`sub_82AE2A08` picks it when the movie starts, from
  the voice language; with one stream it is always that). 12 movies have plain stereo ADX, 10 have CRI AIX: 5.1 as three ADX layers of two channels, each with a player of its own, all three
  at the same volume. The movies' library is older than the one of the game's sounds, with an ADX decoder of its own: `sub_831421C0`, hooked. It works on a thread
  of CRI's a sixth of a second ahead of the mixer, and it is asked again for a piece that is not finished, so nothing ever waits there: a piece whose Opus is not decoded yet
  stays "at work", and after two seconds of that it is silence.
  - Which layer is what is in the game's code: `sub_8320CB78` gives the n-th channel of all layers the speaker n (table 821A4BC0), and `sub_831374E8` turns that into the output's channel
    (table 82192430: 0, 1, 4, 5, 2, 3). So the first layer is front left and right, the second back left and right, the third centre and bass, each at 0 dB.
  - The port's output on the Switch is always stereo: left + 0.75 centre + back left, the same on the right, no bass channel (`sdl2_driver.cpp`). The Opus of a 5.1 stream
    is that fold, the first layer (front left and right) hands it over, and the other two are silent. So what is heard is what 5.1 gives today.
  - The fold goes beyond full scale for moments in the loud movies (8 of the 10 with 5.1, up to twice full scale; in the longest one 0.04 % of the samples), which the first layer's 16 bits cannot hold. The packets hold it (Opus is not
    limited to 1.0); the first layer gets it cut at full scale, and in those frames the back layer, which is added with the same weight, gets what is missing. The sum is
    the fold again, and is cut where it is cut today: after the volume, on the way to the output.
  - An output of 5.1 (`ChannelConfiguration`) and the key off give the sound out of the game's own `.sfd` (the pictures stay H.265). Without it there it is the Opus,
    in front. On the Switch the output is stereo whatever `ChannelConfiguration` says.
  - A damaged Opus packet is bridged (20 ms), and from the game's next read on the sound is its own again, if the `.sfd` is there.
* **Archives** (`media/archive_file.h`, `misc_impl.cpp`): the 48-byte XCompress header stays, the place of the LZX data holds a tag and as much of the LZ4 data as fits; the rest
  comes with the same read and waits in the port. The game gives the piece to its `XMemDecompress` (`sub_831CE0D0`, hooked before) as always, which finds the
  tag. So the game never sees an archive of another kind. (`sub_82E113B0` does take an archive without LZX as it is: it looks at the first four bytes.)

What can be damaged has a CRC-32: the headers, the tables, every stored block, every H.265 picture, every Opus packet, every LZ4 block. A damaged picture is
the picture before it; from a damaged Opus packet on the original ADX is used; a damaged LZ4 piece is read again, then taken from the original LZX. Without
NAME that means a repeated picture, silence, or zeros for the movie's or the archive's piece, with a line in the log each time.

### Making them

    python tools/media/sfd_hevc.py GAME OUT0
    python tools/media/sfd_sound.py GAME OUT0 OUT    (the movies' sound; takes the pictures over as they are, so it can be left out or done later)
    python tools/media/adx_opus.py GAME OUT
    cmake -S tools/media -B build/media-tools -DCMAKE_BUILD_TYPE=Release && cmake --build build/media-tools
    build/media-tools/pack_files --movies --no-others --block 256 OUT OUT2      (NAME.sfd.hevc.lz4b from OUT's NAME.sfd.hevc)
    build/media-tools/pack_files GAME OUT            (GAME: the folder with game, update and dlc)

They need Python with numpy, and ffmpeg with libopus and libx265 or hevc_nvenc (`--ffmpeg`). They never change the game's files, write to a folder of their own, can be stopped and
started again, and check every file before it gets its name: the game's view of it against the original byte for byte, the movies' pictures (count, PSNR), the sounds'
samples (length, delay, level), every archive unpacked both ways. The result is copied over the game's folder; NAME can then be deleted, but without it there is
nothing to fall back to. `reader_test` and `test_readers.py` test the port's readers on a PC (whole, cut short, one wrong byte in 40 places, missing);
`player_test` plays the game's side for the movies' threads (start, repeat, pause, jumps, a movie cut off).

### The movies' sound: the format, for other tools

`NAME.sfd.hevc` with Opus is version 4 of the file that `UnleashedRecomp/media/movie_file.h` describes field by field; version 3 is the same without the sound. All
numbers are little-endian. To make one from a version 3 file and `NAME.sfd` (as `tools/media/sfd_sound.py` does):

1. **Find the streams.** The `.sfd` is packs of 2,048 bytes (`00 00 01 BA`, 12 bytes; the last one starts with `00 00 01 B9`). A sound packet comes right behind
   the pack's header: `00 00 01 C0` or `C1`, its length (16 bits, big-endian), then stuffing (`FF` bytes), 2 bytes more if the next two bits are `01`, and time stamps: 5 bytes
   if the next four bits are `0010`, 10 if `0011`, 1 otherwise. The rest is the stream. Each stream becomes a sound, in the order of their numbers.
2. **Take a stream apart.** `80 00`: one ADX. `AIXF`: big-endian size, then packets `AIXP`, u32 size, u8 layer, u8 layers (3), u16 bytes used, u32 number, that many bytes of the layer's
   ADX; the last is `AIXE`. An ADX: u16 at 2 + 4 is where its blocks start, 3 (kind), 18 (bytes a block), 4 (bits), u8 channels, u32 rate (48,000 in all of them), u32 samples, u16 cutoff
   (500), 4 (version), 0 (flags). A block is 18 bytes, 32 samples of one channel; the channels take turns. A block whose first byte has its high bit set is the end mark. All sizes count in whole
   frames (a block for each channel) up to that.
3. **Decode it as the game does.** scale = (the first 16 bits & 0x1FFF) + 1; sample = the signed 4 bits x scale + (c1 x the last sample + c2 x the one before) / 4096. For 500 Hz at 48,000:
   c1 = 7400, c2 = -3342 (this library cuts the numbers off; the game's other sounds have c2 = -3343).
4. **Fold it** (three layers only): left = front left + 0.75 x centre + back left, right = front right + 0.75 x centre + back right. The first layer is the front, the
   second the back, the third the centre (its first channel) and the bass (not used) Do not limit it.
5. **Encode** with libopus: 48 kHz, stereo, 128 kbit/s, variable rate, application "audio", 20 ms a packet, complexity 10, with 40 ms of silence behind the end. Kept are the first
   (pre-skip + samples + 64) / 960 packets, rounded up.
6. **The kept bytes.** The view of `NAME` in the version 3 file has the sound's packs as they were. In version 4, zero: in every layer all bytes of its blocks (from the start to the end
   mark, not including it), and in the second and third layer the 8 bytes at 24 of the ADX header (the decoder's memory: with it zeros would not decode to silence).
   Everything else stays: the packs, the packets' headers, `AIXF`, `AIXP`, the ADX headers, the end marks. The view is packed again in LZ4 blocks of the same size.
7. **The tables.** Header: version 4; at 96 u32 sounds, u32 runs, u64 the offset of the sounds' table, which comes right behind the frame table, and the runs behind it.
   - A sound, 64 bytes: u64 0, u32 blocks (of one channel), u16 channels, u16 pre-skip, u32 rate, u32 packets, u64 offset of its packet table, u32 bytes of its packets, u32 CRC-32 of the packet
     table, u32 kbit/s, u32 0, u32 stream (0xC0, 0xC1), u32 layers (1, 3), zeros.
   - A run, 16 bytes, in the order of `NAME`: a piece of the first layer's blocks that lies in one piece in `NAME`. u64 offset in `NAME`, u32 its place in the sound's blocks in bytes, u16 its
     length, u16 the sound. The port writes the tags there. A sound's runs must cover all of its blocks, without a gap.
   - Where a sample of the fold, or of what the Opus decodes to, is above 0.97 of full scale: the frame that it is in, in the second layer, as a run of its own with 0x8000 added to
     the sound. `NAME`'s bytes there are zeros like the rest.
8. **The packets** come behind the last H.265 frame, for each sound its packet table (u16 length, u16 the low half of the CRC-32, for each packet) and then the packets. The file
   ends with the last one. The offsets of blocks and frames move by what the tables have grown.

`sfd_sound.py --check NAME.sfd NAME.sfd.hevc` looks at all of this, `--compare` measures the sound against the original's fold (delay 0 samples, level within 0.5 dB).
`test_readers.py ... moviesound` does the same with what the port's own reader and decoder give. `SwitchAudioDump = 60` writes the mixer's six channels from the start of each movie's
sound on into `audio_dump.f32` (1.2 MB a second), and `sfd_sound.py --dump NAME.sfd audio_dump.f32` compares its fold with the movie's: with the key on and off it has to say the same volume.

### Sizes

| Kind | Files | MB before | MB after | | Made with, and why |
|---|---|---|---|---|---|
| movies `.sfd` | 36 of 36 | 2366.5 | 768.9 | 32 % | H.265 at an even quality (`--cq 24`): 50 dB on average against the MPEG-1 pictures, 31.8 dB in the worst one looked at; then ZXC, 994.5 -> 961.5 MB (96.7 %), all of it from the movies' own sound and other data (about 256 MB): H.265 itself gives a thousandth. Then the sound of the 22 that have one as Opus, 128 kbit/s stereo for each language: 257.1 -> 29.9 MB, 961.5 -> 768.9 MB with the ZXC |
| music and voices `.csb`, `.cpk` | 215 of 365 | 896.4 | 283.6 | 32 % | Opus, 128 kbit/s stereo, 64 mono, 48 for 32 kHz voices. Length and place exact, level within 0.5 dB. The other 150 `.csb` hold no ADX (0.6 MB) |
| archives `.ar`, `.ar.NN`, `.pfd` | none of 1532 | 6031.1 | 6031.1 | 100 % | left as they are at the user's word. Tried: LZ4 in the place of the LZX, all 1,532 made and checked: 7581.5 MB, 26 % larger, 3 to 9 times as fast to unpack |
| `.dmy` | 2 of 2 | 524.3 | 0.1 | 0 % | `.lz4b`, ZXC: they hold nothing but zeros |
| everything else | none of 1551 | 36.3 | 36.3 | 100 % | left alone: small files, one font (6.6 MB), and the game's own code (`.xex`, 21 MB) |
| all | 253 of 3486 | 9854.6 | 7120.0 | 72 % | 9.85 GB -> 7.12 GB: 2.73 GB less |

The converted files alone are 1.05 GB. The game shrinks to 7.12 GB when the originals of the movies, the converted sounds and the two `.dmy` go; with every original kept as the
fallback it is 10.91 GB.

### Measuring

`SwitchFileLog = true` writes a table to `stderr.log` after every burst of reads: for every kind of file and thread the number of reads, MB, ms, the longest and MB/s;
`unpack LZX` and `unpack LZ4` are the archives' unpacking, a `+` marks a kind that one of the files above answered for. `SwitchMediaLog = true` writes what the
movies' and the sounds' decoders did, and at the start how long waits of 50 ms really take.
