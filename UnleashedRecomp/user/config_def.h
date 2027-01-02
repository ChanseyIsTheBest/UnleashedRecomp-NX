// This file gets included in both config.h and config.cpp, with their own macros changing
// the preprocessed output. The header is only going to have the declarations this way.

CONFIG_DEFINE_ENUM_LOCALISED("System", ELanguage, Language, ELanguage::English);
CONFIG_DEFINE_ENUM_LOCALISED("System", EVoiceLanguage, VoiceLanguage, EVoiceLanguage::English);
CONFIG_DEFINE_LOCALISED("System", bool, Subtitles, true);
CONFIG_DEFINE_LOCALISED("System", bool, Hints, true);
CONFIG_DEFINE_LOCALISED("System", bool, ControlTutorial, true);
CONFIG_DEFINE_LOCALISED("System", bool, AchievementNotifications, true);
CONFIG_DEFINE_ENUM_LOCALISED("System", ETimeOfDayTransition, TimeOfDayTransition, ETimeOfDayTransition::Xbox);
CONFIG_DEFINE("System", bool, ShowConsole, false);

CONFIG_DEFINE_ENUM_LOCALISED("Input", ECameraRotationMode, HorizontalCamera, ECameraRotationMode::Normal);
CONFIG_DEFINE_ENUM_LOCALISED("Input", ECameraRotationMode, VerticalCamera, ECameraRotationMode::Normal);
CONFIG_DEFINE_LOCALISED("Input", bool, Vibration, true);
// The motors' strength, 0 to 1 (1: the game's own). The left stick's dead zones (hid/stick_response.h), parts of its travel; 0: as the game has it.
CONFIG_DEFINE_LOCALISED("Input", float, VibrationStrength, 1.0f);
CONFIG_DEFINE_LOCALISED("Input", float, LeftStickDeadzone, 0.0f);
CONFIG_DEFINE_LOCALISED("Input", float, LeftStickAntiDeadzone, 0.0f);
CONFIG_DEFINE_LOCALISED("Input", float, LeftStickOuterDeadzone, 0.0f);
CONFIG_DEFINE_LOCALISED("Input", bool, AllowBackgroundInput, false);
CONFIG_DEFINE_ENUM_LOCALISED("Input", EControllerIcons, ControllerIcons, EControllerIcons::Auto);

CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_A, SDL_SCANCODE_S);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_B, SDL_SCANCODE_D);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_X, SDL_SCANCODE_A);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_Y, SDL_SCANCODE_W);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_DPadUp, SDL_SCANCODE_UNKNOWN);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_DPadDown, SDL_SCANCODE_UNKNOWN);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_DPadLeft, SDL_SCANCODE_UNKNOWN);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_DPadRight, SDL_SCANCODE_UNKNOWN);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_Start, SDL_SCANCODE_RETURN);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_Back, SDL_SCANCODE_BACKSPACE);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_LeftTrigger, SDL_SCANCODE_1);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_RightTrigger, SDL_SCANCODE_3);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_LeftBumper, SDL_SCANCODE_Q);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_RightBumper, SDL_SCANCODE_E);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_LeftStickUp, SDL_SCANCODE_UP);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_LeftStickDown, SDL_SCANCODE_DOWN);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_LeftStickLeft, SDL_SCANCODE_LEFT);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_LeftStickRight, SDL_SCANCODE_RIGHT);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_RightStickUp, SDL_SCANCODE_UNKNOWN);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_RightStickDown, SDL_SCANCODE_UNKNOWN);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_RightStickLeft, SDL_SCANCODE_UNKNOWN);
CONFIG_DEFINE_ENUM("Bindings", SDL_Scancode, Key_RightStickRight, SDL_SCANCODE_UNKNOWN);

CONFIG_DEFINE_LOCALISED("Audio", float, MasterVolume, 1.0f);
CONFIG_DEFINE_LOCALISED("Audio", float, MusicVolume, 1.0f);
CONFIG_DEFINE_LOCALISED("Audio", float, EffectsVolume, 1.0f);
CONFIG_DEFINE_ENUM_LOCALISED("Audio", EChannelConfiguration, ChannelConfiguration, EChannelConfiguration::Stereo);
CONFIG_DEFINE_LOCALISED("Audio", bool, MusicAttenuation, false);
CONFIG_DEFINE_LOCALISED("Audio", bool, BattleTheme, true);

CONFIG_DEFINE("Video", std::string, GraphicsDevice, "");
CONFIG_DEFINE("Video", int32_t, WindowX, WINDOWPOS_CENTRED);
CONFIG_DEFINE("Video", int32_t, WindowY, WINDOWPOS_CENTRED);
CONFIG_DEFINE_LOCALISED("Video", int32_t, WindowSize, -1);
CONFIG_DEFINE("Video", int32_t, WindowWidth, 1280);
CONFIG_DEFINE("Video", int32_t, WindowHeight, 720);
CONFIG_DEFINE_ENUM("Video", EWindowState, WindowState, EWindowState::Normal);
CONFIG_DEFINE_LOCALISED("Video", int32_t, Monitor, 0);
CONFIG_DEFINE_ENUM_LOCALISED("Video", EAspectRatio, AspectRatio, EAspectRatio::Auto);
CONFIG_DEFINE_LOCALISED("Video", float, ResolutionScale, 1.0f);
CONFIG_DEFINE_LOCALISED("Video", bool, Fullscreen, true);
CONFIG_DEFINE_LOCALISED("Video", bool, VSync, true);
CONFIG_DEFINE_ENUM("Video", ETripleBuffering, TripleBuffering, ETripleBuffering::Auto);
CONFIG_DEFINE_LOCALISED("Video", int32_t, FPS, 60);
CONFIG_DEFINE("Video", bool, ShowFPS, false);
CONFIG_DEFINE("Video", uint32_t, MaxFrameLatency, 2);
CONFIG_DEFINE_LOCALISED("Video", float, Brightness, 0.5f);
CONFIG_DEFINE_ENUM_LOCALISED("Video", EAntiAliasing, AntiAliasing, EAntiAliasing::MSAA4x);
CONFIG_DEFINE_LOCALISED("Video", bool, TransparencyAntiAliasing, true);
CONFIG_DEFINE("Video", uint32_t, AnisotropicFiltering, 16);
CONFIG_DEFINE_ENUM_LOCALISED("Video", EShadowResolution, ShadowResolution, EShadowResolution::x4096);
CONFIG_DEFINE_ENUM_LOCALISED("Video", EGITextureFiltering, GITextureFiltering, EGITextureFiltering::Bicubic);
CONFIG_DEFINE_ENUM("Video", EDepthOfFieldQuality, DepthOfFieldQuality, EDepthOfFieldQuality::Auto);
CONFIG_DEFINE_ENUM_LOCALISED("Video", EMotionBlur, MotionBlur, EMotionBlur::Original);
CONFIG_DEFINE_LOCALISED("Video", bool, XboxColorCorrection, false);
CONFIG_DEFINE_ENUM_LOCALISED("Video", ECutsceneAspectRatio, CutsceneAspectRatio, ECutsceneAspectRatio::Original);
CONFIG_DEFINE_ENUM_LOCALISED("Video", EUIAlignmentMode, UIAlignmentMode, EUIAlignmentMode::Edge);

CONFIG_DEFINE_HIDDEN("Codes", bool, AllowCancellingUnleash, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, DisableAutoSaveWarning, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, DisableBoostFilter, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, DisableDLCIcon, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, DisableDPadMovement, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, DisableDWMRoundedCorners, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, DisableLowResolutionFontOnCustomUI, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, EnableEventCollisionDebugView, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, EnableGIMipLevelDebugView, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, EnableObjectCollisionDebugView, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, EnableStageCollisionDebugView, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, FixEggmanlandUsingEventGalleryTransition, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, FixUnleashOutOfControlDrain, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, HomingAttackOnJump, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, HUDToggleKey, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, SaveScoreAtCheckpoints, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, SkipIntroLogos, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, UseAlternateTitle, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, UseArrowsForTimeOfDayTransition, false);
CONFIG_DEFINE_HIDDEN("Codes", bool, UseOfficialTitleOnTitleBar, false);

CONFIG_DEFINE("Update", time_t, LastChecked, 0);

// Switch-only options, hidden from the options menu but always written to config.toml (Config::Save, since 1.0.0),
// with their defaults the first time. They stay last: Config::Save writes a section header whenever the section
// changes from one option to the next, so an option of this section placed between two options of another section
// would split that section in two, and TOML rejects the second [Video] header, i.e. the whole file.
// Performance-only switches; none of them changes what is drawn. See docs/SWITCH-PERFORMANCE.md.
// The shaders compiled on the console are kept on the SD card (cache/deko3d_shaders.bin).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPipelineCache, true);
// Requests the stock 460.8 MHz handheld GPU profile (memory stays at 1331.2 MHz), the configuration commercial games
// ask for. On by default since 1.0.0; it trades some battery life and heat in handheld mode for GPU headroom.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchHandheldGpuBoost, true);
// Publishes FPS and render resolution for Status Monitor / SaltyNX overlays.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchOverlayFps, true);
// The window follows the console's output: 1920x1080 docked, 1280x720 in handheld mode (a dock set to 720p counts
// as handheld). The Resolution Scale video option is kept per mode in these two: 0.8333333 gives 900p docked
// (0.8, 864p, up to 1.0.0), which SwitchUpscaler enlarges to 1080p, 1 the whole 720p in handheld mode (0.9, 648p, up to
// 1.0.0). Changing the option changes the value of the current mode.
CONFIG_DEFINE_HIDDEN("Switch", float, SwitchDockedResolutionScale, 0.8333333f);
CONFIG_DEFINE_HIDDEN("Switch", float, SwitchHandheldResolutionScale, 1.0f);
// Diagnostics: write stderr.log (the renderer's messages, the profilers' reports),
// UnleashedRecomp.log and, on a crash, crash.log, next to the NRO. Off by default: no log files at all (a crash
// still leaves Atmosphère's own report).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLog, false);
// A test of crash.log, with SwitchLog: 30 s after the start the game ends by abort() (1), by diagAbortWithResult (2),
// by an exception nobody catches (3) or by a write to address 0 (4). 0: off.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchCrashTest, 0);
// Shows the built-in profiler (F1 on PC).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchShowProfiler, false);
// Depth-only draws whose pixel shader has no effect are built without a fragment stage.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDepthOnlyWithoutPixelShader, true);
// 2D texture sizes read from the shared constants instead of GetDimensions() queries.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchTextureSizeConstants, true);
// Debug: keep the queries and draw magenta wherever a constant size would differ from them.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchVerifyTextureSizes, false);
// Render commands from the game's D3D thread sent to the render thread in one batch per draw.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchBatchRenderCommands, true);
// Measurement: GPU time of every render pass (each render-target/depth-buffer change), averaged
// and written to stderr.log every ~5 seconds. Off by default: timestamps between passes add a
// little GPU time of their own.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchGpuPassProfiler, false);
// Measurement (turns the pass profiler on too): GPU time of every draw, grouped by shaders and
// printed for the most expensive passes. Costs more GPU time than the pass profiler alone.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchGpuDrawProfiler, false);
// Vertex shaders skip the outputs the pipeline's pixel shader never reads (all of them but the
// position in depth-only pipelines without a pixel shader).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchTrimVertexOutputs, true);
// A texture table of 16,384 entries instead of 65,536. Textures beyond it would render black (logged).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCompactTextureHeap, true);
// Shadow-map filters (4 or 9 point fetches) read with 1 or 4 gathers wherever that returns the very same
// texels: point-filtered, single-mip, power-of-two shadow maps.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchShadowGather, true);
// Debug: do both and draw magenta wherever a gather differs from the point fetches it replaces.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchVerifyShadowGather, false);
// Vertex shaders that branch on "has bones" get pipelines built for the value the draw uses (compiled in
// the background; the generic pipeline draws until then).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchBonesSpecialization, true);
// Pixel shaders skip the colour channels nothing writes or blends (colour write mask, no target).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchTrimPixelOutputs, true);
// Vertex/index buffers the game rewrites mid-frame are drawn from the upload ring instead of being
// copied into place between draws (each copy needed a GPU pipeline drain); written back once per frame.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchStreamingBuffers, true);
// Resolve copies (render target to texture) are made only when something needs them: a depth copy
// waits while draws only test depth, and a clear makes only the copies of the surfaces it clears.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLazyResolves, true);
// A render target resolved into one texture and then cleared gives the texture its image instead of
// being copied into it (the texture's old image is what gets cleared).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchResolveHandOver, true);
// Colour resolves still pending at the end of a frame stay pending (copied, or handed over, when the
// render target next changes) instead of being copied at every frame's end.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchKeepResolvesPending, true);
// Draws without a fragment stage leave the pixel shader constants for the next draw that has one.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipUnusedPixelConstants, true);
// Loading screens also build the skinning variant (SwitchBonesSpecialization) each model will use.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPrecompileBonesVariants, true);
// Also save the pipeline cache every minute during play, not only when a loading screen ends (a save
// can make the render thread wait if it creates a pipeline at the same time).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPipelineCacheSaveDuringPlay, false);
// A render target resolved into one texture and then drawn into by a draw that neither blends nor leaves
// a channel unwritten gives the texture its image; afterwards, only the pixels the draw did not write
// (marked in an 8-bit stencil buffer) get the old contents, instead of a full copy before the draw.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCoverageHandOver, true);
// Shader constant uploads copy only the registers the draw's shaders can read.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchTrimConstantUploads, true);
// Alpha-tested pixel shaders skip the arithmetic between their alpha output and the alpha test for the
// pixels the test discards.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchAlphaTestEarlyOut, true);
// Game audio played through the console's audout service from the audio pump thread. false: through
// SDL as before, whose audio thread runs at the lowest priority and could stall for good (silence) when
// the CPU was busy.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchAudioOut, true);
// The game's atomic operations (PowerPC lwarx/stwcx.) as plain compare-and-swaps, without the full memory
// barrier the recompiled code added to each: PowerPC's own stwcx. orders nothing, and the game's explicit
// barriers (sync, lwsync, eieio) stay. false: every atomic is a full barrier, as before.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchRelaxedAtomics, true);
// The game's thread copies only the shader constant registers that changed for each draw, instead of the
// whole span between the first and the last changed one.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSparseConstantCopies, true);
// The game's thread hands its render commands over every few draws instead of after every draw: fewer
// wake-ups of the render thread, each paid with a kernel call on the game's thread.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchBatchSeveralDraws, true);
// Pipelines whose shadow-map slots are gatherable for the draw are built without the check and the
// point-fetch fallback (built in the background; the generic pipeline draws until then).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchShadowGatherSpecialization, true);
// A render target left with pending resolves moves to the texture layout with the change of render
// target, instead of mid-pass when its texture is first sampled (fewer GPU waits for idle).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchEagerSampleTransitions, true);
// A/B: the game's threads start on the core its SetThreadIdealProcessor calls name (Xbox 360 hardware
// thread n -> Switch core n / 2), still free to move to the others. false: the scheduler places them.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchThreadIdealCores, false);
// Round 7, GPU. The port's full-screen copies (resolves, coverage fix-ups, the gamma pass) draw one triangle
// over the target instead of that triangle plus a second one over half of it again.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSingleCopyTriangle, true);
// A hand-over at a draw (SwitchCoverageHandOver) whose draw provably writes every pixel of the target (one
// full-screen rectangle through a pass-through vertex shader, no discard) needs no stencil marks and no
// fix-up; only the few edge pixels the rasterizer may leave get the old contents first.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchExactCoverage, true);
// A colour clear followed by such a draw into the same target is not made (only those edge pixels are
// cleared); anything else makes it first, as before.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipOverwrittenClears, true);
// Draws that can write nothing (no colour channel, no depth) are not sent to the GPU.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipNoOpDraws, true);
// Alpha-tested pixel shaders also move the shadow gathers and arithmetic that only feed the colour into
// their early-out (SwitchAlphaTestEarlyOut), so discarded pixels skip them too; shaders that compute their
// alpha late get the early-out for that reason.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchAlphaTestSink, true);
// Blended pixels that would leave an 8-bit target unchanged (transparent or black, depending on the blend)
// are discarded before the blend, which saves reading and writing the target.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipTransparentPixels, true);
// Round 7, CPU. The game's thread does not send a render state (sampler state) again when the render thread
// already has that value.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipRedundantRenderStates, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipRedundantSamplerStates, true);
// The game's thread hands its render commands over in batches of up to 256 (sent at 128) instead of 128 (64).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLargerCommandBatches, true);
// Those batches go through a producer token of their own instead of the queue's per-thread lookup.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchRenderQueueToken, true);
// type_info comparisons and typeid (the game's dynamic_casts) run as native code.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeRtti, true);
// The D3D device's shader constant setters run as native code (a copy and a flag update).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeShaderConstants, true);
// The UI's aspect-ratio modifier lookups (once per scene, cast node and cast drawn) are cached.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchModifierCache, true);
// The render thread starts on core 1 and the pipeline compiler threads on core 2, away from the game's main
// thread on core 0 (all may still move to any core).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchHostThreadCores, true);
// The render thread keeps its last pipeline and sampler lookups for states it sees again.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPipelineLookupCache, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSamplerCache, true);
// Round 8, GPU. With SwitchAlphaTestSink, alpha-tested (and transparent-skipping) pixel shaders also move
// their texture fetches and derivatives past the alpha test for every 2x2 quad of pixels that are all
// discarded (such a quad skips them; a quad with a kept pixel runs them on all four, as before).
// Off since round 9: measured 0.57 ms slower in the main pass at 1080p than the per-pixel sinking alone.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchAlphaTestQuadSink, false);
// A draw that copies a render target's (or depth buffer's) own pending resolve back into it, as the game does
// to restore EDRAM on the Xbox 360, is skipped: every pixel it would write already holds that value.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipRestoreDraws, true);
// Round 8, CPU. The game's LZX decompression of its archives (XMemDecompress, most of a loader thread's time
// while a stage loads or streams) runs as native code with the same output. Verify: the game's decoder runs
// too and each result is compared ("[lzx]" lines in stderr.log).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeDecompress, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchVerifyNativeDecompress, false);
// Guest critical sections skip the wake-up system call when nobody waits (kernel/imports.cpp). A change to the
// guest kernel: on since the round 9 test builds were played with it (audio included).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchFastCriticalSections, true);
// Guest events and semaphores skip their wake-up system calls when nobody waits. Also a guest kernel change, on
// since round 9 as well.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchFastEvents, true);
// Setting a guest event lets the threads that sleep on it go at that moment, as the 360 does. Off, they look at the event again when they
// wake: one that another thread has reset meanwhile, or that was set twice, left a thread asleep for good (release 1.0.0 has it so).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchEventHandOver, true);
// A test: a thread that an event has woken goes on only so many milliseconds later. 0: off.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchTestLateWakeMs, 0);
// The game thread's batches of render commands go to the render thread as the buffer they were written in (the
// render thread runs them there and gives the buffer back), not copied into the queue and out of it again.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchZeroCopyBatches, true);
// Those batches lie one behind the other in one ring of 32,768 commands (the base's ports 1630 and 1633) instead of in 32 buffers: with the
// natives the game's thread runs further ahead than these hold, and then copied every command into the queue after all. [ring]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCommandRing, true);
// A draw and a state are written where the render thread reads them, not on the stack first, and the memory for the next ones is made ready
// ahead (the base's ports 1419, 1633 and 1639). The same commands in the same order. [inplace]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCommandsInPlace, true);
// With PlayStation button pictures: whether a texture has one is asked of a small table, not of the texture's own record in memory. Off: on and off
// in turn on the console showed no gain (2 January 2027). [patched]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPatchedTextureTable, false);
// Measurement: where the registered threads spend CPU time, sampled every 2 ms and written to stderr.log
// every 30 s as code addresses (tools/switch-cpu-profile.py names them). Per-thread CPU use is printed
// with the GPU pass profiler report either way.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCpuProfiler, false);
// Diagnostics: after this many seconds without a presented frame, write what every thread is doing to
// stderr.log ("[stall]" lines; tools/switch-cpu-profile.py names them). 0 turns the watchdog off (release
// builds); 1 for tests, with SwitchLog.
CONFIG_DEFINE_HIDDEN("Switch", float, SwitchStallWatchSeconds, 0.0f);
// Diagnostics: the same report for a loading screen that has lasted this many seconds with its frames still coming.
CONFIG_DEFINE_HIDDEN("Switch", float, SwitchStallWatchLoadingSeconds, 0.0f);
// A test: this many times a second one of the game's threads, chosen at random, is paused for a random time (mostly 20 to
// 220 us, one in eight up to 20 ms), so that a fault in the order of two threads shows sooner. Ends with the first report of
// the stall watchdog. The seed: 0 = a new one every start. 0: off.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchShakeThreads, 0);
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchShakeSeed, 0);
// Diagnostics: once a minute (five times at most), everything the render thread does in one frame, in order
// ("[frame]" lines in stderr.log): framebuffers, clears, resolves and their copies, barrier batches, draws.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchFrameLog, false);
// Diagnostics: every that many frames, the finished picture before the colour correction goes to frames/frame_<n>.bmp
// next to the NRO (60 at most a run), to compare builds; so does what is shown (final_<n>.bmp). 0: off. The run stutters at each one.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchFrameDumpEvery, 0);
// Tests: buttons pressed by themselves, as "start@900-3000/60 a@3200 lup@3300-3600" (control@frame, @from-to, @from-to/every;
// hid/input_script.cpp). Empty: none.
CONFIG_DEFINE_HIDDEN("Switch", std::string, SwitchInputScript, "");
// Tests, only in a build with UNLEASHED_RECOMP_MISS_TRACE: the frames ("4200 5200") from which the guest code's memory accesses
// are recorded (cpu/miss_trace.cpp), to find the memory predictor's rules.
CONFIG_DEFINE_HIDDEN("Switch", std::string, SwitchMissTrace, "");
// The memory predictor (os/switch_memory_trail.h), in a build with UNLEASHED_RECOMP_SWITCH_PREDICTOR: a thread that fetches the
// busiest game threads' memory ahead of them, by the order of their last frame. Threads: how many it follows; Ahead: how many
// visits ahead it asks; LookUs: its sleep between two looks; MaxPercent: the most it may use of a core (the base: 9; here 20, the
// owner's word of 30 December 2026: at 9 it was above its limit all the time at the hub, where it needs 15); Judge: it times its own
// work after half a minute and then every five, and leaves a thread alone that it does not make faster.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchMemoryTrail, true);
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchMemoryTrailThreads, 2);
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchMemoryTrailAhead, 1500);
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchMemoryTrailLookUs, 100);
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchMemoryTrailMaxPercent, 20);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchMemoryTrailJudge, true);
// Round 9, GPU. Off: long play sessions with these four renderer changes on lost the GPU (twice, after 21,000 and
// 28,000 frames, on 1.0.0's renderer) and froze; with the four off (round 9 config 3) the same play did not.
// Which one does it is not known yet: test them one at a time before turning any back on.
//
// A pending resolve whose texture the commands already queued show is resolved into again (or destroyed) before
// anything reads it is dropped instead of copied when its surface is drawn into or cleared.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipDeadCopies, false);
// A colour clear waiting for its draw (SwitchSkipOverwrittenClears) also waits through target changes, depth
// clears and draws into other targets, so it is made in the pass that draws into its surface.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCarryClears, false);
// A clear of a depth buffer alone waits for the next draw into that depth buffer and is made inside its pass;
// when that draw writes every depth pixel regardless of the old values, it is not made.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipOverwrittenDepthClears, false);
// A depth buffer left with pending resolves is made ready for sampling with the barriers of the change of
// target, not in a barrier batch of its own in the middle of a later pass (the shadow maps in the main pass).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchEagerDepthTransitions, false);
// Round 9, CPU. Present waits only until the render thread has recorded the frame; the render thread submits
// it, presents, waits for the GPU and acquires the next image while the game thread starts its next frame.
// Measured +1.6 FPS where the CPU limits the frame (round 9 configs 5 and 6).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPresentOnRenderThread, true);
// With SwitchLargerCommandBatches: while the render thread waits for work, the game thread hands its commands
// over in batches of up to 512 instead of 128, each hand-over then waking it with a system call.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchIdleRenderThreadBatches, true);
// Horizon priority of the render thread (lower is more important): 0x2D is just below the game's threads (0x2C).
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchRenderThreadPriority, 0x2D);
// Guest spin locks watch the lock word for ~2 µs before sleeping (their owner usually runs on another core). A
// guest-kernel change, on since the round 9 test builds were played with it.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchGuestSpinBeforeSleep, true);
#if defined(__SWITCH__)
// deko3d: one log line for every shader variant compiled on the console (its hash and constants), for
// making them ahead on a PC (tools/deko3d).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DLogMisses, true);
// Pixel shaders that discard run after the depth test in draws that write neither depth nor stencil: the same pixels,
// without shading the hidden ones.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DEarlyZ, true);
// Takes shader variants from the ones compiled ahead on a PC, in the NRO. Off: every one is compiled on the console
// (to compare; slow).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DPrebuiltShaders, true);
// uam patch 44: the compiler on the console puts a pixel shader's instructions into the order that needs fewer registers, so that more
// warps fit into a core (thirdparty/uam/PATCHES.md, 44). The same pixels; compiles take about 60 % longer. For the variants that are not in the
// NRO; the ones that are come from variants.py --order. Off until the console has timed it.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DShaderOrder, true);
// uam patch 45: likewise, each texture fetch gets the one of a warp's six barriers that makes it wait the least (variants.py --hand-out).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DBarrierHandOut, true);
// uam patch 46: likewise, texture reads at the same place share the registers that it is in (variants.py --share): 1 to 2 % fewer
// instructions.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DSharedCoordinates, true);
// deko3d: pixel shader variants without the work of lights that are black for the whole draw (the eye light, the last of the four local
// lights). The same pixels. Off: the shaders do that work and multiply it by 0.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DDarkLights, true);
// deko3d: vertex, index and upload buffers of up to 1 MB share 4 MB memory blocks. Off: a block each.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DBufferPool, true);
// deko3d: the base's second group of renderer settings (its sasrt_gpu_round.cpp, ApplyPlume; from sasrt-nx, port 49 and later). Each gives
// the same picture. Those with a name in brackets can be compared in one run (SwitchDeko3DGpuPhases).
// A compressed depth buffer is decompressed for a read only if something wrote it since the last time. [precise]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DPreciseDepthResolve, true);
// That decompression and the barriers around it wait once. [zmerge]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DDecompressMerge, true);
// Not the base's: a barrier at a change of target waits for the copy engine, and with it for everything, only if the frame copied
// something since the last time it did; the first barrier behind a copy always does, whatever stages it names (a streamed vertex buffer's
// named only the graphics). Off: as the stages say, and the next three find nothing to do. [stage]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DCopyStageTracked, true);
// Port 587 (ds2-nx): a depth buffer about to be written waits until the GPU is idle, or its clear can overtake the draws that still
// read it. Needed with the one above. [depthidle]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DDepthWriteIdle, true);
// No wait before a target is written when the GPU drew nothing since the last wait. [leanskip]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DLeanBarrierSkip, true);
// Nor when nothing read that target since. [targetwait]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DTrackedTargetWait, true);
// A barrier for buffers drops the shaders' data caches, not their code. [datainval]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DDataOnlyInvalidate, true);
// The waits around a copy back to the CPU are one with the barriers next to them. [readmerge]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DReadbackMerge, true);
// The shaders' data caches are dropped at each command list's start (CMAA2's compute passes read memory the CPU wrote). [freshdata]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DFreshComputeConstants, true);
// Targets that are bound already are not bound again. [sametargets]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DSameTargetsKept, true);
// Vertex attributes that the vertex shader does not read are not fetched. [vsinputs]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DVertexInputMask, true);
// Port 82: a pipeline whose stencil test cannot change the stencil does not count as writing it. Read when a pipeline is made.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DPreciseStencilWrite, true);
// dmc_devil-nx: blend registers that deko3d wrote right are not written again. Read when a pipeline is made.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DBlendWordsNeeded, true);
// dmc_devil-nx: the sRGB register is written only when it changes. [srgbkept]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DSrgbRegisterKept, true);
// Port 426 (Theft4-NX): the GPU's coarse depth (Zcull) is dropped after a pixel shader or a copy wrote a depth buffer, which it does not
// see: it could hide what is not hidden. [zculldrop]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DZcullFollowsDepth, true);
// The render thread's time. The base's banjo_deko3d_push_constants: the game's shader constants stay in one buffer on the GPU, and only the
// 64-byte groups that changed are sent, among the draw's commands. Off: every draw with a new value copies the whole block (4.3 MB a frame
// at the hub, of which 0.6 MB are new) and binds it. [pushconst]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DPushConstants, true);
// Of the groups the game sets, only those with another value than before are sent, not all as soon as one has. [constgroups]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DConstantGroups, true);
// Port 1663, which asks a draw's questions of the renderer's state only when something changed, for this game's pipelines too: they take their
// textures out of a buffer, and were left out. Of little use without the one above: each draw's new binding is such a change. [settled]; the
// phase settlecheck prepares every draw all the same and reports one that would have been wrong (a test, slower).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DSettledHandles, true);
// Not the base's: a vertex shader's input that the vertices do not have is a constant, not fetched from a stream of zeros for each vertex.
// Its w may differ (1 when fetched): off until a console's picture and time say so. [zeroconst]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DZeroStreamConstant, false);
// The same picture, off: command memory the CPU caches (the GPU reads it faster, the render thread cleans it; not timed here) [cachedcmds];
// the stencil half of a depth clear waits for a stencil test (nothing here clears a stencil in a big pass); tiled caching in whole command
// lists [tilecache], or in passes with depth from this draw on (fh1-nx: 8; 0: none) [tiles]: both 2.6 ms a frame SLOWER at the hub on the
// console, 29 December 2026; a depth buffer decompressed right before its read, bound alone for it (not timed here) [lazyz].
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DCachedCommands, false);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DSunkStencil, false);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DTiledCache, false);
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchDeko3DTiledPasses, 0);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DLazyDepthResolve, false);
// Not the base's: a compressed depth buffer is sampled as it is, without the decompression before it, as the Vulkan driver of 1.0.0 did
// [zread]. On the console (29 December 2026, Spagonia by day) 0.62 ms less and the shadows right, so it is on; in another port on deko3d it
// drew shadows black, so the other scenes need a look before a release. The GPU's zero-bandwidth clear slots that hold no value switched
// off, as that driver did and deko3d does not [zbc]: no difference.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DDepthReadCompressed, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDeko3DZbcActiveSlots, false);
// Memory blocks of targets that are gone, kept for the next ones, in MB (sasrt-nx; 160 in the base). It saves a stutter where a game makes
// its targets again and again, and holds that memory for it. 0: given back at once.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchDeko3DTargetCacheMb, 0);
// deko3d, a measurement: the renderer's switches named here, one phase after another, each for one report of the pass profiler
// (150 frames then) while a scene of over 1000 draws is on screen; the report names its phase. Phases are separated by spaces, a
// phase's switches by '+': base; old (all in brackets above that are on by default, off, as before 29 December 2026); any name in
// brackets above, or with "no" before it to turn it off (noprecise); zcull, zcomp and resolve, on already (nozcull); aniso; ring (stays
// on once written); balance (triangles shared out between the shader cores another way); regs96 (any number to 255): pixel shaders with at least so many registers, so with fewer warps at a time; pswarps64
// and nocodefetch or codefetch (the last one stays once written): two registers as 1.0.0's driver set them; with a WRONG PICTURE, what the
// scene's and the shadow maps' draws cost before their pixels, each name one thing more than the one before: nodraw onetriangle smallvs
// noinputs onevertex noraster cullall; and consttwice, noconst: shader constants sent twice, or not. Empty: off.
CONFIG_DEFINE_HIDDEN("Switch", std::string, SwitchDeko3DGpuPhases, "");
// ---- The scene's passes and draws (gpu/scene_rules.h says when each acts, gpu/scene_passes.inl does it). SwitchDeko3DGpuPhases also
// takes these names: earlyreads, prepass (prepass300: ...MaxIndices 300; prepix2: ...PixelsPerIndex 2), prelean, prewhole, halfreflection, cullshadow, cullscene, cullcheck (see below), and round 9's deadcopies, carryclears, depthclears and eagerdepth (above);
// "no" before a name turns it off for the phase.
// The shadow maps are made ready for sampling just before the scene's depth buffer is cleared, not at the scene's first draw that reads
// them: there the GPU lost the Zcull data the clear had just given the scene. The same picture.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDepthReadsBeforeClears, true);
// The scene's opaque draws are drawn a first time into the depth buffer alone, so that the second time only the pixels that stay are
// shaded. The same picture. On since the console timed it (30 Dec 2026: -3.4 ms at the hub, with the two choices below): it costs their
// vertices twice and the render thread a second recording of each. ...MaxIndices: draws of more indices are left out of the first time (0: none is).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDepthPrepass, true);
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchDepthPrepassMaxIndices, 0);
// Only the draws that hide much for their vertices: those that passed at least this many pixels an index in an earlier frame (the GPU's
// own count, read when that frame is over; about one frame in 30 is counted, more often where much is new). A draw not counted yet is
// left out. The same picture whatever is chosen. 0: all of them.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchDepthPrepassPixelsPerIndex, 1);
// The pre-pass comes before everything in the scene's pass, the alpha-tested draws that begin it too. The same picture.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDepthPrepassWholePass, false);
// The first time with a vertex shader that writes the position alone, which is cheaper, for the shaders of gpu/scene_lean_shaders.inl:
// those whose compiled position-only form was found to give the same position to the last bit (tools/deko3d/lean_positions.py), so the
// same picture. The others keep the very vertex shader of the second time.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDepthPrepassLeanVertices, true);
// The scene's colour target and the textures it is resolved into as R11G11B10F instead of RGBA16F, half the memory each pixel is written,
// blended and read with (renut-ultimate's port 75, renut_format_7e3_rg11b10). NOT the same picture: 6 and 5 bits of mantissa instead
// of 10, no values below 0, and its alpha reads as 1. Read when the targets are made.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSceneR11G11B10, false);
// Pixel shaders whose depth is tested before they run also in draws that write depth: hashes of 16 hex digits with commas between
// (renut-ultimate's port 751, renut_early_depth_shaders, by Project G.E.C.K.). Only for shaders that discard nothing of what the game
// draws with them but by the alpha test (draws with it on are left out); a wrong entry leaves holes in the depth. Empty: none.
CONFIG_DEFINE_HIDDEN("Switch", std::string, SwitchEarlyDepthShaders, "");
// Shadow casters of at most this many indices are not drawn into the shadow maps (renut-ultimate's banjo_renut_shadow_cull_indices). NOT
// the same picture: small things lose their shadow. 0: every caster is drawn.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchShadowCullIndices, 0);
// The reflected scene (an RGBA8 picture with a depth buffer, at most half of the scene's pixels, cleared once a frame) is drawn every
// second frame and kept for the one between (after renut-ultimate's pgr3_cube_half_rate). NOT the same picture: it lags a frame.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchReflectionHalfRate, false);
// Blended layers over the scene that write no depth (smoke, sparks) at half the resolution each way, laid over it in one pass
// (renut-ultimate's ports 1767 and 1953, renut_half_size_layers, from svr2007-nx, seaman-271): the hashes of their pixel shaders, 16 hex
// digits with commas between. NOT the same picture (softer), and not for a shader that reads its place on the screen. The game it came
// from gave it up, because its fog blinked: look at such layers in motion. Empty: none.
CONFIG_DEFINE_HIDDEN("Switch", std::string, SwitchHalfSizeLayers, "");
// How many such draws a frame must have before the next ones go to the small target (and for 90 frames after). 0: always.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchHalfSizeLayersFrom, 8);
// A measurement, with the pass profiler: how often a shadow map is drawn exactly as in the frame before (state and constants of every
// draw), and the first draw that differs. It costs the render thread a hash of the constants at each shadow draw.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchShadowMapCensus, false);
// The shadow maps' draws from streams of their own (gpu/lean_streams.h): the position alone (12 bytes a vertex; 20 with bones) in place of the
// game's 40 to 104, and vertices that differ only in what a shadow map does not read once. The same triangles in the same order: the same
// picture. Made on the render thread as the meshes are first drawn, at most 256 KB of the game's vertices a frame, out of up to 64 MB. On
// since the console timed it (30 Dec 2026: -0.26 ms at the hub). [leanshadow]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLeanShadowStreams, true);
// The same for the depth pre-pass (with SwitchDepthPrepassLeanVertices): the position alone, for the vertex shaders whose final code reads no
// more (tools/deko3d/lean_inputs.py), not for a mesh with bones. The position's bits are the game's: the same depth. A mesh that the shadow
// maps draw too has one stream for both. Off until timed. [leanprepass]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLeanPrepassStreams, false);
// The same for the scene's opaque draws: all that the vertex shader has inputs for, without the rest (the colour, the bones of a mesh that has
// none, normals of a shader without: 44 bytes to 32 for most of the hub). The same bits in every input: the same picture. Off until timed. [leanscene]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLeanSceneStreams, false);
// A draw whose mesh lies wholly outside the view is not given to the GPU, which would transform its vertices and then find nothing to draw:
// the same picture. The render thread tests a box round the mesh (made once, from the game's own copy; with bones a box for each bone) with
// the matrices the vertex shader reads (gpu/draw_bounds.h), for the shaders whose compiled code was found to use just those
// (tools/deko3d/draw_bounds.py). ...ShadowDraws: in the shadow maps [cullshadow]; ...SceneDraws: in every other target with colour and depth
// but the back buffer [cullscene]. On: 19.40 -> 16.10 ms at the hub, and 1.7 million such draws had no sample on the console. ...Check: with one of them, everything is drawn as ever and the GPU counts
// what the draws that would be left out give; the report says CHECK: right, or WRONG if any had a pixel [cullcheck].
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipUnseenShadowDraws, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipUnseenSceneDraws, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipUnseenCheck, false);
// The same, earlier: the game's own walk over its meshes leaves them out, before that thread sets a material, looks for lights, uploads
// constants and sends the draw (gpu/unseen_walk.inl). Needs both of the above. With ...Check these are drawn and counted too, the camera and
// matrix that were looked at are compared with those of the draw, and what they leave behind for the draws after them is followed. On, with its
// judge (below): 22.37 -> 21.88 ms a frame in the town by night, unchanged where it does not pay. [cullwalk]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipUnseenInWalk, true);
// With ...InWalk: the game finds out by itself, every few seconds, whether the look pays where the player is, and leaves it if not
// (gpu/walk_judge.h). The console gained 1 ms of the game's thread in the town by day and lost 1 ms in the stage by night. [walkjudge]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSkipUnseenWalkJudge, true);
// Two measurements of it for the pass profiler's report, not kept without that: how many bundles and meshes, and why some cannot be told
// [walkcounts]; the time that the look takes, two readings of the clock for each bundle [walktime].
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCountUnseenInWalk, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchTimeUnseenInWalk, false);
// With ...InWalk: a bundle of meshes where the look left out too little to pay for itself is drawn as ever for the next 4 to 11 frames, tested by
// the render thread, and looked at again then. The same picture; not run yet, off. [walkspare]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSpareUnseenLooks, false);
// A test of what the draws left out on the render thread leave behind (gpu/draw_state_check.inl): before each draw that is made, all that is not
// what the last one had bound has to be marked as new. The pass profiler's report says "draw state, CHECK: right", or WRONG and what. [statecheck]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCheckDrawState, false);
// A measurement, with SwitchGpuPassProfiler or SwitchGpuDrawProfiler: the pixels shaded, the samples that passed the depth test and the
// vertices shaded, for each pass and group of draws of the report (shaded / the target's pixels: how often a pixel is drawn over).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchGpuPixelCounters, false);
// deko3d: "Off", "FXAA", "SMAA" or "CMAA2": anti-aliasing of the finished scene, at its own size, after AntiAliasing's MSAA (with any of
// its settings) and before the scene is enlarged and the interface is drawn. Other than the 360's picture, and on all the same: the user's choice for this game. Also in the options menu, at once.
CONFIG_DEFINE_ENUM_LOCALISED("Switch", EPostAntiAliasing, SwitchPostAntiAliasing, EPostAntiAliasing::CMAA2);
// deko3d: cheaper ways to draw them, the same picture bit for bit; docs/SWITCH-DEKO3D.md says what each is and what it saves on the Switch.
// FXAA's shader with its instructions in another order [fxaaorder].
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchFxaaOrdered, true);
// SMAA: the copy in the edges' pass [smaaone]; a shorter shader for the edges [smaaedges]; how many ends of edges the weights look for at a
// time, 1 or 2 [smaaboth].
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSmaaCopyWithEdges, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSmaaShortEdges, true);
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchSmaaEnds, 2);
// CMAA2's edges: 30 registers in place of 76 [cmaafew]; the pixels read four at a time [cmaagather].
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCmaa2FewRegisters, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCmaa2GatheredEdges, true);
// With SwitchGpuPassProfiler: each pass of SMAA and CMAA2 is a line of its own in the report's table [steps].
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchGpuPassSteps, false);
// deko3d: "Nearest", "Bilinear" (the game's own stretched copy), "FSR1" (AMD's EASU and RCAS) or "MAKO": what enlarges the scene where it
// has fewer pixels than the screen, whatever made it so (Resolution Scale, SwitchSceneScale, SwitchDynamicSceneScale). At the screen's size
// nothing runs; a larger scene is made smaller by the game's copy. Also in the options menu, at once.
CONFIG_DEFINE_ENUM_LOCALISED("Switch", EUpscaler, SwitchUpscaler, EUpscaler::MAKO);
// deko3d: how much MAKO and FSR1 sharpen, 0 to 1. (For FSR1 0.8 is a quarter of AMD's "stops", 1 its strongest.)
CONFIG_DEFINE_LOCALISED("Switch", float, SwitchMakoSharpness, 0.8f);
// deko3d, for comparing pictures: 2 is CMAA2 on the finished picture, interface too. (1, once the scene's, becomes SwitchPostAntiAliasing.)
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchCmaa2, 0);
// deko3d: the scene is drawn at this part of the screen's size (0.5 to 1; both sides even), docked and handheld, and SwitchUpscaler
// enlarges it; the interface keeps the screen's size. In place of the Resolution Scale; other than the 360's picture. 1.0: off, the Resolution Scale decides. Also in the options menu, at once.
CONFIG_DEFINE_LOCALISED("Switch", float, SwitchSceneScale, 1.0f);
// deko3d: dynamic resolution. The scene between this part of the screen's size (0.5 to 0.99) and SwitchSceneScale's, by the
// GPU's time a frame against SwitchDynamicSceneMs. 0: off. A change makes all the game's targets anew (a hitch, and the
// exposure starts again), so it waits 5 s before a step down and 10 to 240 s before a step up.
CONFIG_DEFINE_HIDDEN("Switch", float, SwitchDynamicSceneScale, 0.0f);
CONFIG_DEFINE_HIDDEN("Switch", float, SwitchDynamicSceneMs, 32.0f);
// How much of the GPU's time follows the number of pixels, in per cent (100: all of it, a cautious guess for steps up).
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchDynamicPixelShare, 100);
// deko3d: MAKO takes the four texels around a place with three gathers in place of four fetches: the same colours, 11 reads
// for 12, 3 for 4 where the picture is flat. Off: four fetches.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchMakoGather, true);
// deko3d: AMD FidelityFX Super Resolution 3.1 in the renut ultimate base's form, in place of MAKO and of the game's copy: the
// scene is shifted by a part of a pixel each frame and put together out of the frames before, with the camera and the
// velocity map that the game has for its motion blur (motion blur off: things that move by themselves smear). It is the
// anti-aliasing too. For AntiAliasing = None and a scene of a third of the screen's size to all of it; where it cannot run,
// MAKO or the game's copy draws. Not the 360's picture, and several milliseconds a frame: off by default.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchFsr3, false);
// Its sharpening in stops: 0 is AMD's strongest, each stop halves it, below 0 (to -1) it is stronger.
CONFIG_DEFINE_HIDDEN("Switch", float, SwitchFsr3Sharpness, -0.25f);
// deko3d: the first pass of the game's depth of field (59 instructions to 51) without the code around it, and its motion blur
// with 10 reads in place of 17 for a pixel that does not move, away from outlines. The same picture: compared on a
// million pixels each.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPostShaders, true);
// deko3d, to be measured: the game's downsampling with 52 instructions in place of 112, claiming 24, 48 or 96 registers. 0: the
// game's own (24). The same picture. With the 15 registers it needs, the scene's reduction to a quarter took 0.68 ms in place
// of 0.53 on the console: it waits for the memory, and more pixels under way at once share the texture cache.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchPostDownsample, 0);

// [Switch] The depth of field's "how blurred" draw also adds the glow, which the game draws right before it over the same pixels.
// The same picture.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPostMergeGlow, true);

// [Switch] Copies of the whole screen that nothing reads before they are made again are left out in the full-screen passes (as
// SwitchSkipDeadCopies does everywhere). The same picture.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPostDeadCopies, false);
// deko3d, to be measured: the game's last copy, of its picture onto the screen's image, is left out: from its last whole overwrite on the
// picture is made in that image. Only where the copy would change nothing: the picture as large as the screen, no brightness or colour
// correction, no anti-aliasing or upscaling at the end. Whoever reads the picture later gets it made again, the same. [lastcopy]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPostLastCopy, false);
// deko3d, to be measured: the tone map waits until the glow is blended over it, and the GPU does the two tile by tile: tiles of 64 or 128
// pixels, 0 = off. The same bits. Phases [tone64] [tone128], and [tonehold]: held, but no tiles.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchPostToneMapTiles, 0);
// deko3d, to be measured: the passes that read most (MAKO's gathering form, the glare's blurs, and with their keys the motion
// blur and the light shafts) claim 96 registers, so that fewer warps run at once and the texture cache holds longer. The same
// picture; the renut ultimate base's port 1206.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPostRegisters, false);
// deko3d: the game's light shafts (three to five passes) with 100 instructions in place of 132. Off by default, as the keys
// below: one pixel in 15,000 comes out one level of 255 apart, by rounding.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPostLightShafts, false);
// deko3d: the mix of the depth of field with 41 instructions in place of 57 (one pixel in 60,000, one level).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPostDepthOfField, false);
// deko3d: the game's motion blur reads 2 texels in place of 17 (SwitchPostShaders: 10) for a pixel that does not move. Off by
// default: beside moving things a few pixels in 100,000 come out one level of 255 apart, by rounding.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPostMotionBlur, false);
// deko3d, measured, -0.12 ms: the depth of field's "how blurred" draw, with the glow or without, in 41 instructions in place of 59. The same
// bits (tools/deko3d/check_forms.py). [short]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPostShortFocus, true);
// deko3d, to be measured: the mix of the depth of field ends early for a pixel in focus, 5 instructions more for the others. The same
// bits. SwitchPostDepthOfField goes before it. [focus]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPostMixFocus, false);
// deko3d, measured, -0.17 ms: the motion blur leaves a pixel out that stands still among others that do, 5 reads in place of 10: nothing of it
// is seen. A moving pixel reads 4 more. The same picture on the screen. SwitchPostMotionBlur goes before it. [unseen]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPostMotionBlurUnseen, true);
#endif

// ---- Round 11 CPU changes (test set 10). Each is exact; on by default since round 14 (played in rounds 11-13).
// [group A1] Player/object message dispatch as a native table lookup (patches/message_dispatch.cpp);
// the verify mode runs both paths and logs any difference.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeMessageDispatch, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchVerifyMessageDispatch, false);
// [group A1] type_info== by an exact set of the image's type descriptors (misc_impl.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchExactTypeInfoSet, true);
// [group A2] Native hot guest functions (patches/native_hot_patches.cpp): map find, quaternion decoder,
// bone palette upload, render-layer mask test; the verify mode runs both and logs any difference.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeMapFind, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeQuatDecode, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeBonePalette, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeLayerMaskTest, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchVerifyNativeHotFunctions, false);
// [group C] Present does not wait for the render thread to finish recording the frame (gpu/video.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPresentWithoutRecordWait, true);
// Two faults of the wait for the previous frame's present (gpu/video.cpp, WaitForPresentTail): it could miss its number for
// good while a loading screen's thread presents, and that thread was let through without waiting. false: as in 1.0.0 (tests).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPresentTailWaitFix, true);
// [group E] The CRI sound mixer's hot kernels as exact native code (patches/audio_dsp_patches.cpp);
// the verify mode runs both and logs any difference. Needs the first-cutscene audio check.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeReverb, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeMixKernels, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeVoiceKernels, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchVerifyNativeAudio, false);
// [group F1] Native LZX decoder with its state in registers (os/switch/lzx_switch.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchFastNativeDecompress, true);
// [group F2] The compiled shaders saved once after the post-load compiles too.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPipelineCacheSaveAfterCompiles, false);
// [group F3] Guest FindFirstFile from directory entries; read-only guest files on libnx handles.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeFindFile, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeFileHandles, true);

// ---- Round 12 CPU changes (frame dips). Each is exact; on by default since round 14 (played in rounds 12-13).
// The game's "pump the database loader, Sleep(5), look again" waits for a resource poll every 0.5 ms
// (patches/native_hot_patches.cpp, kernel/imports.cpp): only the host's sleep is shorter.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchFastResourceWaits, true);
// Native render-walk visibility test (82E26498 with the leaf it calls), CRI playback-handle search (83167518 and its
// three helpers) and resource-name compare (82DFAF58 with its two helper calls) (patches/native_hot_patches.cpp). The
// verify switch of round 11 (SwitchVerifyNativeHotFunctions) covers them too.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeVisibilityTest, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeCriHandleSearch, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeNameCompare, true);
// The C runtime's memchr, sixteen bytes at a time (831B2BD0; patches/native_hot_patches.cpp). Off until the game's own
// distances are known: under some 4 to 11 bytes the recompiled loop is cheaper.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeMemchr, false);
// RtlLeaveCriticalSection without the fence before it looks for waiters (kernel/imports.cpp, with
// SwitchFastCriticalSections): the store-release that frees it and the load-acquire of the waiter count are already
// ordered. Guest synchronisation: needs the first-cutscene audio check.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLeanCriticalSectionLeave, true);
// The verify modes (SwitchVerifyMessageDispatch, SwitchVerifyNativeHotFunctions, SwitchVerifyNativeAudio) compare one
// call in this many (1 = every call, as in round 11, which was too slow to reach a stage).
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchVerifyEvery, 1);
// The build that checks the scene's natives (NATIVE_GUARD=1) begins so many seconds after the first of them was called.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchVerifyAfterSeconds, 0);
// CPU sampler: frames whose game-thread work took at least this many milliseconds get their own report, with every
// sample of the game thread in them (running or waiting) and its callers (0 = off).
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchSlowFrameProfileMs, 0);
// Round 13, GPU profiler: frames whose GPU time reached this many milliseconds get their own part of the pass report
// ("[gpu slow frames]"): the passes (and, with SwitchGpuDrawProfiler, the draw groups) by the time they add in those
// frames against the average frame, their counters, and the slowest frames whole. Turns the pass profiler on (0 = off).
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchGpuSlowFrameMs, 0);

// ---- Round 13 CPU changes. Each is exact; on by default since round 14 (played in round 13).
// With SwitchNativeVisibilityTest: the render walk's visibility test prefetches the two cache lines it will wait for
// two entries ahead (patches/native_hot_patches.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchRenderWalkPrefetch, true);
// The light field's cell sample (decode 8 records, blend them) as native code with one flush-to-zero section instead of
// two FPCR writes per helper call; the last blend stays the recompiled one (patches/native_hot_patches.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeLightField, true);

// The scene's natives (patches/natives/, docs/SWITCH-DEKO3D.md): functions of the game's thread rewritten by hand from what they compute, with the game's
// own results bit for bit. Off: the recompiled ones. SwitchNativeSceneOff "82XXXXXX 82YYYYYY" turns single ones off.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeScene, true);
CONFIG_DEFINE_HIDDEN("Switch", std::string, SwitchNativeSceneOff, "");
// A buffer or texture lock waits only until the render thread has copied that object's earlier unlocks, instead of for
// the whole tail of the previous Present (gpu/video.cpp, WaitForPendingUnlocks).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPerResourceLockWait, true);
// Vibration: a stop of the motors is sent once, not again every frame until something else was sent (an IPC each);
// any speed other than 0 is still sent every time, and new vibration devices get a stop again (hid/driver/switch_hid.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchVibrationDedupe, true);

// ---- Round 14 CPU changes. Each is exact; on by default since round 15 (played in round 14, first-cutscene audio check
// passed).
// An event set or semaphore release wakes the KeWaitForMultipleObjects callers only when one of them waits on that
// object, instead of every such caller for every signal (kernel/imports.cpp). Guest synchronisation: needs the
// first-cutscene audio check.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchTargetedDispatcherWakeups, true);
// A semaphore release of one unit wakes one of its waiters, not all of them (kernel/imports.cpp): the game's worker
// threads wait on shared semaphores and each job woke every one of them. Guest synchronisation: needs the
// first-cutscene audio check.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSemaphoreWakeOne, true);
// RtlEnterCriticalSection with a strong compare-and-swap: a weak one could fail on a free critical section (another write
// to its cache line) and the thread then waited up to 1 ms for an owner that did not exist (kernel/imports.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchStrongCriticalSectionCas, true);
// RtlEnterCriticalSection watches an owned critical section for ~2 µs before it waits in the kernel (kernel/imports.cpp).
// Both are guest synchronisation: they need the first-cutscene audio check.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCriticalSectionSpin, true);

// ---- Round 15 CPU changes. Each is exact; on by default since round 15 was played (2026-10-02: faster in the stages, round 15 on vs off).
// The SwitchVerifyNativeHotFunctions / SwitchVerifyNativeAudio modes and SwitchVerifyEvery cover the natives.
// CRI ADX decoder (8316AFE0) with a shorter per-sample dependency chain and stereo channels interleaved
// (patches/audio_dsp_patches.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeAdxDecoder, true);
// CRI resampler inner loop (8315AC20) in single precision with its counters in registers (tools/switch-localize.py,
// part of the resampler's copy: needs SwitchNativeVoiceKernels).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchFastAudioResampler, true);
// The CRI mixer's reverb block loop (83146300) localized with its per-sample step inlined
// (patches/audio_dsp_patches.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLocalizedCriHelpers, true);
// The engine's small-object pool allocator (82E02BD8 pop, 82E02CF8 push) without its virtual lock calls
// (patches/native_r15_pool.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativePoolAllocator, true);
// Path following (822D22C8 and its twelve helpers) as one copy of the recompiled code with the registers and the
// flush mode in locals (patches/native_r15_localized.cpp; needs a SWITCH_EXPLICIT_FMA build).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativePathFollowing, true);
// Material (UV) animation keyframe search and lerp (82E46FA0) (patches/native_r15_material.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeMaterialAnimation, true);
// Havok spline-compressed animation sampling (82FC4390 and its six helpers) as one copy of the recompiled code with
// the registers and the flush mode in locals (patches/native_r15_localized.cpp; needs a SWITCH_EXPLICIT_FMA build).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeSplineAnimation, true);
// Havok MOPP virtual machines (long ray 82F78FB0, query 82F78148) as copies of the recompiled code with the registers
// and the flush mode in locals (patches/native_r15_localized.cpp; needs a SWITCH_EXPLICIT_FMA build).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchNativeMoppVm, true);
// The scene-graph update walk (its node and object loops) prefetches the next child node while the current one is
// processed (mid-asm hooks in patches/native_r15.cpp; a prefetch changes no value).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSceneGraphPrefetch, true);
// The UI modifier cache with 4,096 two-way entries instead of 512 direct-mapped ones (patches/aspect_ratio_patches.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLargeModifierCache, true);
// The first three threads that look a modifier up have a large cache each, not the first alone: that one need not be the game's.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchModifierCaches, true);

// ---- Round 15 GPU changes. Each is exact; on by default since round 15 was played (2026-10-02: 39.7 vs 37.7 FPS, same route).
// Resolve copies that nothing reads before they are fully rewritten draw nothing: each copy's vertex shader reads a word
// the render thread writes just before the frame is submitted, from what the rest of the frame did with the texture
// (no look-ahead into the render queue, no wait; gpu/video.cpp, shader/copy_conditional_vs.hlsl).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSubmitTimeCopies, true);
// A pending depth resolve waits (SwitchLazyResolves) for draws that only test the depth buffer while its texture is bound
// in slots their shaders cannot sample (the translator's sampler masks): the buffer is attached read-only, where those
// slots can still sample it later (gpu/video.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchSampledSlotResolves, true);
// From MarathonRecomp-NX: a draw that only tests its depth buffer while sampling one of its pending resolves attaches it
// read-only and samples it, instead of copying it first (gpu/video.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchReadOnlyDepthSampling, true);
// From MarathonRecomp-NX: a resolve copy no longer forces the next draw to upload its vertex constants again
// (gpu/video.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchCopyKeepsVertexConstants, true);
// The late pass's depth restore (a copy of the main depth into a second buffer the late draws only test against) is not
// drawn: the second buffer stands for the main one, attached read-only, until the two would differ, when it gets the
// copy (decided at submit when the main depth changes; gpu/video.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchDepthRestoreAlias, true);
// The UI's modifier lookups that miss the cache find the path in a hash index instead of walking the ordered map of
// every loaded path (patches/aspect_ratio_patches.cpp, with SwitchModifierCache). Same answers.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchModifierIndex, true);

// ---- Frame generation: Lossless Scaling's (LSFG 3.1), natively on deko3d, as the renut ultimate base has it (gpu/lsfg; docs/SWITCH-DEKO3D.md
// "Frame generation"). One generated picture between every two of the game's; it needs shaders made from the player's own Lossless.dll, in
// the folder that all ports of the base share. Off: none of it runs, and the game presents as without it.
// The base's names in brackets. The first five are in the options menu and act at once.
// Off, "30 x2", "25 x2", "20 x2" (the game held at that many pictures a second, twice as many shown), or "Dynamic": the game at 30 at most
// and as many pictures between as fill 60 (renut_lsfg_mode 0 to 4; ports 2006 and 742).
CONFIG_DEFINE_ENUM_LOCALISED("Switch", EFrameGeneration, SwitchFrameGeneration, EFrameGeneration::Off);
// The network: Performance or Quality (renut_lsfg_performance).
CONFIG_DEFINE_ENUM_LOCALISED("Switch", ELsfgNetwork, SwitchLsfgNetwork, ELsfgNetwork::Performance);
// The size at which it looks for motion: Full, Half or Quarter of the generated picture's (renut_lsfg_flow 1, 2, 4).
CONFIG_DEFINE_ENUM_LOCALISED("Switch", ELsfgFlow, SwitchLsfgFlow, ELsfgFlow::Quarter);
// The size it works at, for each of the console's modes; never above the screen's (renut_lsfg_height_handheld, _docked, _max_height 720).
CONFIG_DEFINE_ENUM_LOCALISED("Switch", ELsfgFrameSize, SwitchLsfgFrameSizeHandheld, ELsfgFrameSize::x720);
CONFIG_DEFINE_ENUM_LOCALISED("Switch", ELsfgFrameSize, SwitchLsfgFrameSizeDocked, ELsfgFrameSize::x720);
// The folder with Lossless.dll and Cache/Deko3D/{Performance,Quality}; empty: the port's own "lsfg" folder, which is looked into after this one
// in any case (renut_lsfg_folder).
CONFIG_DEFINE_HIDDEN("Switch", std::string, SwitchLsfgFolder, "sdmc:/config/lsfg");
// No cache that can be read, but a Lossless.dll: the console makes the cache itself, once, on a thread beside the game (port 1120).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgPrepareOnConsole, true);
// It also runs while the options menu is open (renut_lsfg_in_menu).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgInMenu, true);
// Frame generation needs a Frame Rate Limit of at least this many pictures a second (renut_lsfg_min_cap, there 40). 0: any, for this game runs at 30.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchLsfgLeastFrameRateLimit, 0);
// Dynamic: at most this many generated pictures between two of the game's (1 to 3), and the game's own limit meanwhile (0: none).
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchLsfgDynamicMost, 2);
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchLsfgDynamicHold, 30);
// Its speed-ups, each on as in the base. The light form: a third to a half of the passes, and the present thread draws the generated picture
// straight into the swap image (port 1210, fh1-nx, KazekiKitten). It differs a little from the whole chain's picture.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgLight, true);
// The passes in waves by what they read and write: 41 waits a generated picture in place of 84. The same picture.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgWaves, true);
// The chain's command lists are recorded once (port 1211, fh1-nx, KazekiKitten). The same commands.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgRecorded, true);
// The game's last passes draw into LSFG's own picture (its input of this frame, or docked one of two that are kept), and the present thread
// shows it from there: no copies of it on the game's queue. The same pictures.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgDrawIntoHistory, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgDrawIntoSlot, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgRealFromHistory, true);
// The whole chain's last pass writes the picture that is shown, and a smaller one is enlarged into the swap image. The same pictures.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgDirectOut, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgScaleAtPresent, true);
// Its copies through the 2D engine (0.40 for 0.57 ms at 1280x720 on the console). The same pictures.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgBlitCopies, true);
// This port's own: the game's picture goes into the display's image by a draw that fetches every pixel, not by the 2D engine's copy (its cost there
// is 0.41 ms at 1280x720 and 1.08 at 1920x1080; a pass of one draw 0.32 and 0.65). The same bytes. Off until the console has timed it.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgRealDrawn, false);
// A repair: the present thread's list goes into memory that the GPU has read the last list out of. Off, a test: as before 31 December
// 2026, when a list could be written over one that the GPU had still to read (after a loading screen), which ended the game; counted.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgCommandsWait, true);
// This port's own: only the scene is generated (gpu/scene_only.inl). The interface, the game's and the port's, lies sharp and in its place over the
// generated picture as over the game's own; a movie, or a picture of the interface alone (loading, a menu without a scene), is shown as it is, and
// the game is not held to 30 for it. What of the interface cannot be laid over: that frame as with this off, and a line in the log. [lsfgui]
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgSceneOnly, true);
// The game's picture is shown as soon as it is there, the generated one before it; and the display's interval is kept at one.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgLowLatency, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgIntervalFix, true);
// Back to the usual present as soon as it cannot run, and another try 5 to 60 s after its memory could not be had (port 1213, fh1-nx, KazekiKitten).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgUsualPresent, true);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgRetry, true);
// Off in the base too: the cores of its present thread, a mask (0: any).
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchLsfgPresentCores, 0);
// Measurements and tests, off. Seconds between two reports of its GPU time by part ("[lsfg gpu]"), and by pass (its waits cost time).
CONFIG_DEFINE_HIDDEN("Switch", float, SwitchLsfgProfile, 0.0f);
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchLsfgProfilePasses, false);
// Seconds between two frames whose chain runs twice, with the speed-ups and without, and is compared byte for byte ("[lsfg check]").
CONFIG_DEFINE_HIDDEN("Switch", float, SwitchLsfgCheck, 0.0f);
// That many sets of three pictures (one of the game's, the generated one, the next of the game's) into the folder lsfgdump, every 10 s from the second minute on.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchLsfgDump, 0);
// Tests: everything that is shown of the game's frames from-to ("3010-3040 5200-5230", counted as SwitchInputScript does), one picture after the
// other at half the size, into lsfgdump/f<frame>_<g or r><n>.rgba. The run stutters there.
CONFIG_DEFINE_HIDDEN("Switch", std::string, SwitchLsfgDumpFrames, "");
// Every so many seconds the port behaves as if the console went into its dock or out of it (ui/game_window.cpp): the swap chain in the other size.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchTestDockChange, 0);

// ---- Smaller game files, made on a PC from the player's own (tools/media, docs/SWITCH-DEKO3D.md "Smaller game files"). Nothing changes
// for a game folder without them. The game's own file is used when one is missing or damaged; when only the smaller file is there (the web
// installer leaves the originals out) it plays whatever its key says.
// NAME.hevc, NAME.hevc.lz4b: the movies' pictures from H.265 (media/movie_file.h, patches/movie_hevc_patches.cpp). On since the
// console has played them (30 December 2026: 3.1 ms a picture on its video decoder, beside the game).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchH265Movies, true);
// They are decoded on the Switch's video decoder; false: by FFmpeg on the CPU (slow; for Ryujinx, which gives green pictures).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchH265Hardware, true);
// The priority of the threads that read and decode them (28 to 59, lower runs first; the game's threads have 59).
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchH265ThreadPriority, 0x2C);
// A test: every picture takes so many ms longer. Above 30 a picture the decoder counts as too slow, and the next movie plays from the game's own file, if
// that is there.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchH265TestDelay, 0);
// A test: 1: the Switch's video decoder does not open; n: from its n-th picture on it gives none. FFmpeg on the CPU takes over.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchH265TestFail, 0);
// NAME.adxo: the music and the voices from Opus (media/sound_file.h, patches/sound_opus_patches.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchOpusSound, true);
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchOpusThreadPriority, 0x2D);
// The movies' sound from Opus, when their .hevc has it: stereo, the 5.1 ones folded as the port's own stereo output folds them. Off, or with an
// output of 5.1: the sound out of the game's own .sfd, if that is still there.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchOpusMovieSound, true);
// NAME.lz4a: the archives with LZ4 instead of the Xbox 360's LZX (media/archive_file.h, misc_impl.cpp). Off: they are 26 % larger, and the
// tools do not make them unless asked. A file that is only there as NAME.lz4b (media/lz4_blocks.cpp) or in one of these forms is read
// whatever its key says.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchPackedFiles, false);
// More about each of them in stderr.log while they play.
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchMediaLog, false);
// A test: so many seconds of what the game's mixer gives to the port, from the start of a movie's sound on, into audio_dump.f32 beside the config
// (six channels of 48 kHz, 32-bit floats; each movie writes it anew; tools/media/sfd_sound.py --dump compares it with a movie). 0: none.
CONFIG_DEFINE_HIDDEN("Switch", int32_t, SwitchAudioDump, 0);
// What the game reads and unpacks: MB, ms and the thread for every kind of file, after each burst of reads (kernel/io/file_system.cpp).
CONFIG_DEFINE_HIDDEN("Switch", bool, SwitchFileLog, false);
