#pragma once
// prototype-nx (2026-12-05, the user: "add LSFG and Renut's menu with an option to turn it off", with colosia-nx's
// settings: the performance network, flow 1/4): frame generation at the present (lsfg_present.cpp).
#include <cstdint>
#include <deko3d.h>

namespace plume {
struct Deko3DSwapChain;
}

namespace renut::gpu::lsfg_present {
// Render thread, before a present: 1 when this present goes through frame generation (renut_lsfg_mode on and Renut's
// menu closed, and no generator refused for the settings at this output size: port 1114), else 0.
uint32_t Planned(uint32_t width, uint32_t height, uint32_t swap_images);
// The present thread has presented since the last Drain (Renut must not acquire a swap image until Drain).
bool Active();
// Render thread, before Renut acquires a swap image itself or rebuilds the swap chain: every job presented, the present
// queue idle, the swap interval the swap chain's own again (port 1113).
void Drain();
// Port 1116: LSFG's end, with the video device's (Video::BeginShutdown): the frames handed over so far shown, and no thread
// presenting any more. Planned answers 0 from then on.
void Shutdown();
// This port: the images of FrameImages go (after a Drain, on the thread that hands frames over): the generator that samples them goes first. The
// next frame makes one for the new images. (The base went by their addresses alone, which a new image may have again.)
void ImagesGo();
// The thread that owns Renut's queue, after the frame's submit: Renut's picture in 'real' (the swap chain's size and
// format) through the generator to the present thread (colosia-nx's presentation).
// LSFG GPU round (2026-12-17, renut_lsfg_draw_into_history, A/B 650): Renut's picture drawn straight into the
// generator's history image of the frame (two RGBA8 images of the display's size that present.cpp owns and the
// generator samples), so the blit of the picture into a history image is left out.
struct FrameImages {
  const DkImage *history[2] = {nullptr, nullptr};  // the two history images, when present.cpp has them
  int drawn = -1;  // the one this frame's picture was drawn into ('real' is that image); -1: 'real' is the swap format's
  // renut_lsfg_draw_into_slot (A/B 652): 'real' is one of Renut's two kept targets of the swap images' format, which
  // stays as it is until its turn comes again; this is its BeforeDraw index (2 or 3). -1: not.
  int kept = -1;
  // This port (SwitchLsfgSceneOnly, gpu/scene_only.inl). false: a movie, or the interface alone: shown as it is, no picture is made from it or the
  // next one, and the game is not held.
  bool scene = true;
  bool mixed = true;  // 'real' has its interface in it. (Between a frame with and one without, nothing is generated: the two scenes' pair is one.)
  // The interface: 'real' is then the game's picture without it, and 'ui' the same picture with it, in its alpha how much of the scene is left;
  // right in these rectangles alone (they do not lie over each other), or everywhere (ui_whole: the one rectangle is the display). Both stay
  // as they are for as long as 'real' does (BeforeDraw).
  static constexpr uint32_t kMostRects = 12;
  const DkImage *ui = nullptr;
  bool ui_whole = false;
  uint32_t ui_rects = 0;
  DkScissor ui_rect[kMostRects] = {};
  // Docked: the history images are of the generator's size, not the display's, and this frame's scene is in this one already (0 or 1): 'real' is
  // not scaled down. -1: it is.
  int input = -1;
  uint32_t history_width = 0, history_height = 0;  // the history images' size; 0: the display's
  uint32_t save = 0;  // this port, a test: not 0: what is shown of this frame goes to the SD card under this number (SwitchLsfgDumpFrames)
};
// This port: what draws the interface on the present thread is there, or made now (the thread that hands frames over, before the first frame with
// an 'ui'). false: it cannot be had, and the log says why.
bool PrepareInterface(plume::Deko3DSwapChain *swap);
// This port: the size the generator works at for this size of the display.
void GeneratorSize(uint32_t width, uint32_t height, uint32_t &generator_width, uint32_t &generator_height);
// Render thread: whether a frame whose picture is not drawn into a history image draws it into a kept target (the
// key and the in-run A/B's half).
bool DrawIntoSlotNow();
// Render thread, at a present: whether pictures of this size may be drawn into history images (the key, a plain swap
// format, the generator working at the display's size).
bool HistoryTargets(uint32_t width, uint32_t height, DkImageFormat swap_format);
// Render thread: whether this frame's picture is (the in-run A/B's half).
bool DrawIntoHistoryNow();
// The thread that owns Renut's queue, in the frame's stream order before the list that draws into history image
// 'index' (0 / 1) or kept target 'index' (2 / 3) is submitted: the present thread done with the real frame it showed
// from that image.
void BeforeDraw(uint32_t index);
void SubmitFrame(plume::Deko3DSwapChain *swap, const DkImage &real, const FrameImages &images = {});
}  // namespace renut::gpu::lsfg_present
