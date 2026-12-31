#pragma once
// Port 1210 (fh1-nx, KazekiKitten, GPL-3.0-or-later, 2026-12-26; its Pintor): the generated frame of LSFG's light form
// (lsfg_light.h), one fullscreen draw into the swap image on the present thread's own queue. Everything it needs is its own
// (two shaders, a sampler, a table of descriptors a slot): no plume layout, no state of the game's queue.
#include <array>
#include <cstdint>
#include <deko3d.h>
#include <memory>
#include <string>

namespace renut::gpu::lsfg_light {

class Draw {
 public:
  static constexpr uint32_t kSlots = 6;  // the present thread's jobs in flight, each with up to three pictures (port 2006)
  // The caller's memory blocks (port 1213: plume's, which say no where deko3d's own creation ends the process).
  struct Blocks {
    DkMemBlock (*make)(DkDevice device, uint32_t size, uint32_t flags) = nullptr;
    void (*destroy)(DkMemBlock block) = nullptr;
  };
  // null (and why) when its memory or its shaders cannot be had: the caller runs the whole chain.
  static std::unique_ptr<Draw> Make(DkDevice device, const Blocks &blocks, std::string &why);
  ~Draw();
  Draw(const Draw &) = delete;
  Draw &operator=(const Draw &) = delete;

  struct Sources {
    const DkImage *before = nullptr, *now = nullptr, *motion = nullptr;
  };
  // The draw into 'target' (w x h), for the present thread's list of slot 'slot'. The images' descriptors and the
  // constants are written by the list itself (in the queue's order), so nothing here is kept from one frame to the next
  // and the images may be others each time. The caller has a Full barrier before it and one after.
  // time (port 2006): where the picture is between the frame before (0) and the new one (1): the nearer one weighs more.
  void Record(DkCmdBuf cmd, uint32_t slot, const Sources &from, const DkImage &target, uint32_t w, uint32_t h,
              const std::array<float, 4> &constants, float time = 0.5f);

  // This port (SwitchLsfgRealDrawn): one of the game's pictures into 'target' of the same size and format (RGBA8), texel by texel: the same
  // bytes as the 2D engine's copy. For the present thread's list of its job slot 'slot' (0 or 1); the barriers as Record's.
  static constexpr uint32_t kRealSlots = 2;
  bool HasReal() const { return has_real_; }
  void RecordReal(DkCmdBuf cmd, uint32_t slot, const DkImage &picture, const DkImage &target, uint32_t w, uint32_t h);

  // This port (SwitchLsfgSceneOnly): the interface into 'target', which has a picture without it, in these rectangles alone (none lies over
  // another). 'ui' is the game's picture with the interface, in its alpha how much of the scene is left. Over the game's own picture
  // ('scene' null): 'ui' as it is. Over a generated one: what the interface added to 'scene', the game's picture without it, and what it left of
  // the generated one (shader/deko3d/lsfg_ui_ps.glsl). RGBA8, all of one size; 'slot' as Record's, the game's own after them (kSlots + 0 or 1).
  static constexpr uint32_t kInterfaceSlots = kSlots + kRealSlots;
  void RecordInterface(DkCmdBuf cmd, uint32_t slot, const DkImage *scene, const DkImage &ui, const DkImage &target, uint32_t w, uint32_t h,
                       const DkScissor *rects, uint32_t count);

 private:
  Draw() = default;
  // One triangle over 'target' with 'images' textures of the table at 'at'.
  void Triangle(DkCmdBuf cmd, const DkImage &target, uint32_t w, uint32_t h, const DkShader &fragment, DkGpuAddr at,
                const DkResHandle *textures, uint32_t images);
  // The same without the draw: this port's RecordInterface draws a rectangle at a time.
  void State(DkCmdBuf cmd, const DkImage &target, uint32_t w, uint32_t h, const DkShader &fragment, DkGpuAddr at, const DkResHandle *textures,
             uint32_t images);
  Blocks blocks_;
  DkMemBlock code_ = nullptr, data_ = nullptr;
  DkShader vertex_{}, fragment_{}, real_{}, interface_{};
  bool has_real_ = false;
  bool drawn_ = false;  // the first draw drops the shader caches: the code's address may have held another's
};

}  // namespace renut::gpu::lsfg_light
