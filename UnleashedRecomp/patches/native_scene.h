#pragma once

// [Switch] The scene's natives (native_scene.cpp).
extern bool g_sceneNatives;
// The natives of functions that gpu/unseen_walk.inl hooks: it calls these in the originals' place.
void SceneNative_82E29020(PPCContext& __restrict ctx, uint8_t* base);
void SceneNative_82E2C1B8(PPCContext& __restrict ctx, uint8_t* base);
void InitSceneNatives();   // reads the switches; before guest code runs
void ReportSceneNatives(); // refused calls, and the checked build's result; every 30 seconds from the CPU profiler's or the frame's report
