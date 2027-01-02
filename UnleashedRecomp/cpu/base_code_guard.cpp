// The base's check of the machine copies (UNLEASHED_RECOMP_SWITCH_BASE_CODE_GUARD, tools/deko3d/build.sh BASE_CODE=3): the first calls of a copy on
// each thread, and one in some after them, run the copy and the function it was made from on the same registers and memory and compare every
// register and every byte written. A test build, never for playing.
// Taken from the renut ultimate base (app/src/cpu/banjo_hot_guest.cpp, GPL-3.0; banjo-nx, sasrt-nx, blur-nx, tabletennis-nx, Theft4-NX, pokersmash-nx)
// by tools/base-codegen/make_guard.py: the guarded call is the base's text; the settings, the first call and the report are this port's.
#ifdef UNLEASHED_RECOMP_BASE_CODE_GUARD

#include "renut_pch.h"
#include "cpu/banjo_hot_guest.h"
#include "cpu/hot/guard_scratch.h"

#include <os/logger.h>
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#define REXLOG_WARN LOGFN_WARNING
#define REXLOG_ERROR LOGFN_ERROR
#define REXLOG_INFO LOGFN
#undef REXCVAR_GET
#define REXCVAR_GET(key) guard_settings::key

namespace guard_settings
{
    constexpr bool banjo_cpu_verify_nan_sign = true, banjo_hot_guard_prefix = true, banjo_hot_guard_prefix_repeat = true, banjo_hot_guard_free_stack = true;
    constexpr int renut_hot_guard_patience = 0;
#ifndef UNLEASHED_RECOMP_GUARD_CALLS
#define UNLEASHED_RECOMP_GUARD_CALLS 300
#define UNLEASHED_RECOMP_GUARD_PERIOD 1024
#endif
    constexpr uint32_t calls = UNLEASHED_RECOMP_GUARD_CALLS, period = UNLEASHED_RECOMP_GUARD_PERIOD;
}

namespace rex
{
    template<typename Function>
    static bool LatchedFlag(std::atomic<int8_t>&, Function function) { return function(); }

    template<typename Iterator, typename Less>
    static void ColdSort(Iterator begin, Iterator end, Less less) { std::sort(begin, end, less); }
}

namespace me::native
{
    static std::atomic<uint64_t> g_verify_native_checks{ 0 };
    static void VerifyDifference() {}
}

namespace banjo::renut_gpu
{
    std::atomic<int> g_ab_off{ 0 };
}

namespace banjo::hand
{
    uint8_t g_state[256]{};
    void Count(uint32_t, uint32_t) {}
}

namespace banjo::hot
{
std::atomic<bool> g_poison_dead{false};
void PoisonDead(PPCContext&, const RegSkip&) {}
void Counted(Hook& h, PPCContext& ctx, uint8_t* base) { h.orig(ctx, base); }

namespace {

std::atomic<uint64_t> g_guard_nan_sign_only{0};
std::atomic<uint64_t> g_guard_free_stack{0};  // port 1834: compared calls whose only other bytes were under the stack pointer
thread_local bool g_guard_detail = false;
thread_local bool g_detail_native_ok = false, g_detail_reference_ok = false;

constexpr int kGuardPasses = 3;  // Check's passes for a difference to count (port 439: Report names it too)

enum class Outcome { kEqual, kDifferent, kNotComparable, kPathsDiffer, kPrefixDiffer };

Hook* g_hooks = nullptr;

struct Scratch {
  WriteLog log;
  std::vector<Region> ranges;
  std::vector<uint8_t> before;
  std::vector<uint8_t> native_out;
  PPCContext in;  // the registers the call came with
  size_t bytes = 0;
};

struct ThreadScratch {
  std::vector<Scratch*> frames;  // live as long as the thread (guest threads are few and long-lived)
  uint32_t depth = 0;
};

ThreadScratch& Thread() {
  static thread_local ThreadScratch* scratch = nullptr;
  if (!scratch) scratch = new ThreadScratch;
  return *scratch;
}

struct ScratchFrame {
  ThreadScratch& thread;
  Scratch& scratch;
  explicit ScratchFrame(ThreadScratch& t) : thread(t), scratch(Take(t)) {}
  ~ScratchFrame() {
    --thread.depth;
    // A guarded call that wrote megabytes (a memset of a loader's buffer among a thread's first calls) leaves its
    // log and its two copies of those bytes behind, about four times what it wrote, for as long as the thread
    // lives. On the console that memory is the same that textures and the driver need: large ones are given back.
    constexpr size_t kKeepBytes = 256u << 10;
    if (size_t(scratch.log.capacity) * sizeof(WriteLog::Entry) > kKeepBytes) {
      std::free(scratch.log.entries);
      scratch.log.entries = nullptr;
      scratch.log.capacity = scratch.log.count = 0;
    }
    if (scratch.ranges.capacity() * sizeof(Region) > kKeepBytes) std::vector<Region>().swap(scratch.ranges);
    if (scratch.before.capacity() > kKeepBytes) std::vector<uint8_t>().swap(scratch.before);
    if (scratch.native_out.capacity() > kKeepBytes) std::vector<uint8_t>().swap(scratch.native_out);
  }
  static Scratch& Take(ThreadScratch& t) {
    if (t.depth == t.frames.size()) t.frames.push_back(new Scratch);
    return *t.frames[t.depth++];
  }
};

bool GuestCodeMatches(const Hook& h, const uint8_t* base) {
  uint64_t fnv = 0xCBF29CE484222325ull;
  for (uint32_t r = 0; r < h.code_ranges; ++r) {
    const uint8_t* p = base + h.code[r].address;
    for (uint32_t i = 0; i < h.code[r].bytes; ++i) {
      fnv ^= p[i];
      fnv *= 0x100000001B3ull;
    }
  }
  if (fnv == h.code_hash) return true;
  REXLOG_WARN("[hot] {} ({}): the game code at {:08X} is not the code the copy was made from (hash {:016X}, expected "
              "{:016X}); it stays off",
              h.name, h.key, h.code[0].address, fnv, h.code_hash);
  return false;
}

const PPCRegister* Gpr(const PPCContext& c, int n) {
  switch (n) {
#define G(i) \
  case i:    \
    return &c.r##i;
    G(0) G(1) G(2) G(3) G(4) G(5) G(6) G(7) G(8) G(9) G(10) G(11) G(12) G(13) G(14) G(15) G(16) G(17) G(18) G(19)
    G(20) G(21) G(22) G(23) G(24) G(25) G(26) G(27) G(28) G(29) G(30) G(31)
#undef G
  }
  return nullptr;
}
const PPCRegister* Fpr(const PPCContext& c, int n) { return &c.f0 + n; }    // f0..f31 are consecutive
const PPCVRegister* Vr(const PPCContext& c, int n) { return &c.v0 + n; }    // v0..v127 are consecutive
const PPCCRRegister* Cr(const PPCContext& c, int n) { return &c.cr0 + n; }  // cr0..cr7 are consecutive

// First difference between two contexts (every register but the hook's skip set), or an empty string. a: the copy;
// b: the original.
// blur-nx (2026-11-13, #69, banjo_cpu_verify_nan_sign): x and y are the same NaN but for the sign bit.
bool NanSignOnly64(uint64_t x, uint64_t y) {
  return (x ^ y) == 0x8000000000000000ull && (x & 0x7FF0000000000000ull) == 0x7FF0000000000000ull &&
         (x & 0x000FFFFFFFFFFFFFull) != 0;
}
bool NanSignOnly128(const PPCVRegister& x, const PPCVRegister& y) {
  for (int k = 0; k < 4; ++k) {
    const uint32_t a = x.u32[k], b = y.u32[k];
    if (a != b && !((a ^ b) == 0x80000000u && (a & 0x7F800000u) == 0x7F800000u && (a & 0x007FFFFFu) != 0))
      return false;
  }
  return true;
}

std::string CompareRegisters(const PPCContext& a, const PPCContext& b, const RegSkip& skip) {
  static std::atomic<int8_t> nan_sign_slot{0};  // port 1178
  const bool nan_sign = ::rex::LatchedFlag(nan_sign_slot, [] { return bool(REXCVAR_GET(banjo_cpu_verify_nan_sign)); });
  for (int i = 0; i < 32; ++i) {
    if ((skip.gpr >> i) & 1) continue;
    if (Gpr(a, i)->u64 != Gpr(b, i)->u64)
      return fmt::format("r{} copy={:#018x} original={:#018x}", i, Gpr(a, i)->u64, Gpr(b, i)->u64);
  }
  for (int i = 0; i < 32; ++i) {
    if ((skip.fpr >> i) & 1) continue;
    if (Fpr(a, i)->u64 != Fpr(b, i)->u64) {
      if (nan_sign && NanSignOnly64(Fpr(a, i)->u64, Fpr(b, i)->u64)) {
        g_guard_nan_sign_only.fetch_add(1, std::memory_order_relaxed);
        continue;
      }
      return fmt::format("f{} copy={:#018x} original={:#018x}", i, Fpr(a, i)->u64, Fpr(b, i)->u64);
    }
  }
  for (int i = 0; i < 128; ++i) {
    if ((skip.vr[i >> 6] >> (i & 63)) & 1) continue;
    if (std::memcmp(Vr(a, i)->u8, Vr(b, i)->u8, 16) != 0) {
      if (nan_sign && NanSignOnly128(*Vr(a, i), *Vr(b, i))) {
        g_guard_nan_sign_only.fetch_add(1, std::memory_order_relaxed);
        continue;
      }
      const auto* x = Vr(a, i)->u32;
      const auto* y = Vr(b, i)->u32;
      return fmt::format("v{} copy={:08x}{:08x}{:08x}{:08x} original={:08x}{:08x}{:08x}{:08x}", i, x[0], x[1], x[2],
                         x[3], y[0], y[1], y[2], y[3]);
    }
  }
  for (int i = 0; i < 8; ++i) {
    if ((skip.cr >> i) & 1) continue;
    if (Cr(a, i)->raw() != Cr(b, i)->raw())
      return fmt::format("cr{} copy={:x} original={:x}", i, Cr(a, i)->raw(), Cr(b, i)->raw());
  }
  if (!skip.ctr && a.ctr.u64 != b.ctr.u64) return fmt::format("ctr copy={:#x} original={:#x}", a.ctr.u64, b.ctr.u64);
  if (!skip.xer && (a.xer.so != b.xer.so || a.xer.ov != b.xer.ov || a.xer.ca != b.xer.ca)) return "xer";
  if (a.reserved.u64 != b.reserved.u64) return "reserved";
  if (a.lr != b.lr) return fmt::format("lr copy={:#x} original={:#x}", uint64_t(a.lr), uint64_t(b.lr));
  if (a.vscr_sat != b.vscr_sat) return "vscr_sat";
  // Only the guest-visible bits (rounding, flush): the host's sticky exception flags may differ harmlessly.
  constexpr uint32_t kGuest = rex::ppc::FPSCRRegister::GuestMask;
  if ((a.fpscr.csr & kGuest) != (b.fpscr.csr & kGuest))
    return fmt::format("fpscr.csr copy={:#x} original={:#x}", a.fpscr.csr, b.fpscr.csr);
  return {};
}

void AddRanges(const WriteLog& log, std::vector<Region>& ranges) {
  for (uint32_t i = 0; i < log.count; ++i) ranges.push_back({log.entries[i].addr, log.entries[i].len});
}

// Sorted, without overlaps.
void Merge(std::vector<Region>& ranges) {
  rex::ColdSort(ranges.begin(), ranges.end(), [](const Region& a, const Region& b) { return a.addr < b.addr; });
  size_t n = 0;
  for (const Region& r : ranges) {
    if (n && uint64_t(ranges[n - 1].addr) + ranges[n - 1].len >= r.addr) {
      const uint64_t end = std::max(uint64_t(ranges[n - 1].addr) + ranges[n - 1].len, uint64_t(r.addr) + r.len);
      ranges[n - 1].len = uint32_t(end - ranges[n - 1].addr);
    } else {
      ranges[n++] = r;
    }
  }
  ranges.resize(n);
}

// Port 74 (its idea 35): what one logged form wrote (its ranges merged and sorted, their bytes after it; `at` the
// ranges' offsets).
struct Written {
  std::vector<Region> ranges;
  std::vector<size_t> at;
  std::vector<uint8_t> bytes;
};

void CaptureWritten(const WriteLog& log, uint8_t* base, Written& w) {
  w.ranges.clear();
  w.at.clear();
  w.bytes.clear();
  AddRanges(log, w.ranges);
  Merge(w.ranges);
  for (const Region& r : w.ranges) {
    w.at.push_back(w.bytes.size());
    const uint8_t* p = Raw(base, r.addr);
    w.bytes.insert(w.bytes.end(), p, p + r.len);
  }
}

// The kept buffers back to small after a big call (sasrt-nx's batch 2 audit, finding 8, as ScratchFrame's rule).
void TrimWritten(Written& w) {
  if (w.bytes.capacity() > (256u << 10)) {
    w.bytes = {};
    w.ranges = {};
    w.at = {};
  }
}

// tabletennis-nx (2026-12-11): the guard's detail (g_guard_detail).
Written& DetailNative() {
  static thread_local Written w;
  return w;
}
Written& DetailReference() {
  static thread_local Written w;
  return w;
}
std::string WrittenWindow(const Written& w, uint32_t from, uint32_t len) {
  std::string h;
  for (uint32_t b = 0; b < len; ++b) {
    const uint32_t a = from + b;
    std::string byte = "..";
    for (size_t k = 0; k < w.ranges.size(); ++k)
      if (a >= w.ranges[k].addr && a - w.ranges[k].addr < w.ranges[k].len) {
        byte = fmt::format("{:02x}", w.bytes[w.at[k] + (a - w.ranges[k].addr)]);
        break;
      }
    h += (b && !(b & 3) ? " " : "") + byte;
  }
  return h;
}

// The byte at guest address x after the form that wrote `w` (memory as it is now where the form did not write: both
// forms are rolled back when this runs, so that is the state before either). A binary search (finding 7).
uint8_t AfterForm(const Written& w, uint8_t* base, uint32_t x) {
  auto it = std::upper_bound(w.ranges.begin(), w.ranges.end(), x,
                             [](uint32_t v, const Region& r) { return v < r.addr; });
  if (it != w.ranges.begin()) {
    --it;
    if (uint64_t(x) < uint64_t(it->addr) + it->len) return w.bytes[w.at[size_t(it - w.ranges.begin())] + (x - it->addr)];
  }
  return *Raw(base, x);
}

bool PrefixEqual(uint8_t* base, const Written& a, const Written& b, std::string& where) {
  std::vector<Region> all = a.ranges;
  all.insert(all.end(), b.ranges.begin(), b.ranges.end());
  Merge(all);
  for (const Region& r : all) {
    for (uint32_t k = 0; k < r.len; ++k) {
      const uint32_t x = r.addr + k;
      const uint8_t va = AfterForm(a, base, x), vb = AfterForm(b, base, x);
      if (va != vb) {
        where = fmt::format("memory {:#010x} copy={:#04x} original={:#04x}", x, va, vb);
        return false;
      }
    }
  }
  return true;
}


bool PrefixRepeat() { return REXCVAR_GET(banjo_hot_guard_prefix_repeat); }

Outcome Attempt(Hook& h, PPCContext& ctx, uint8_t* base, Scratch& t, std::string& diff) {
  const uint32_t hw_before = ctx.fpscr.getcsr();
  const uint32_t csr_before = ctx.fpscr.csr;
  t.ranges.clear();
  t.in = ctx;

  // 1 and 2: what would be written? Both logged forms, each rolled back.
  PPCContext logged_native = ctx;
  t.log.Reset(base);
  {
    Logged s{t.log};
    h.native_logged(logged_native, base, s);
  }
  const bool native_stopped = t.log.stopped;
  bool overflow = t.log.overflow;
  AddRanges(t.log, t.ranges);
  g_detail_native_ok = g_guard_detail && !native_stopped && !t.log.overflow;  // tabletennis-nx: the detail
  if (g_detail_native_ok) CaptureWritten(t.log, base, DetailNative());
  // port 74, its idea 35
  static std::atomic<int8_t> prefix_slot{0};  // port 1178
  const bool prefix = ::rex::LatchedFlag(prefix_slot, [] { return bool(REXCVAR_GET(banjo_hot_guard_prefix)); });
  static thread_local Written native_written, reference_written;
  if (prefix && native_stopped && !t.log.overflow) CaptureWritten(t.log, base, native_written);
  t.log.RollBack();
  ctx.fpscr.setcsr(hw_before);

  PPCContext logged_reference = ctx;
  t.log.Reset(base);
  {
    Logged s{t.log};
    h.reference_logged(logged_reference, base, s);
  }
  const bool reference_stopped = t.log.stopped;
  overflow |= t.log.overflow;
  AddRanges(t.log, t.ranges);
  g_detail_reference_ok = g_guard_detail && !reference_stopped && !t.log.overflow;  // tabletennis-nx
  if (g_detail_reference_ok) CaptureWritten(t.log, base, DetailReference());
  if (prefix && reference_stopped && !overflow) CaptureWritten(t.log, base, reference_written);
  t.log.RollBack();
  ctx.fpscr.setcsr(hw_before);
  ctx.fpscr.csr = csr_before;

  if (native_stopped || reference_stopped) {
    // A call the guard cannot repeat, or a log past its limit. One of the two stopping and the other not means
    // they took different paths.
    if (native_stopped != reference_stopped && !overflow) {
      diff = fmt::format("the copy {} a call outside itself and the original statements {}",
                         native_stopped ? "reached" : "did not reach", reference_stopped ? "did" : "did not");
      return Outcome::kPathsDiffer;
    }
    if (prefix && native_stopped && reference_stopped && !overflow) {  // port 74, its idea 35
      std::string where;
      const bool equal = PrefixEqual(base, native_written, reference_written, where);
      TrimWritten(native_written);
      TrimWritten(reference_written);
      if (equal) {
        h.prefix_equal.fetch_add(1, std::memory_order_relaxed);
      } else if (PrefixRepeat()) {
        diff = std::move(where);  // port 439: Check makes the pass again before counting it
        return Outcome::kPrefixDiffer;
      } else {
        const uint64_t n = h.prefix_differ.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n <= 2)
          REXLOG_WARN("[hot] {}: the stores before the stop differ (banjo_hot_guard_prefix; not acted on): {}",
                      h.name, where);
      }
    }
    return Outcome::kNotComparable;
  }

  // 3: the compare set, saved; the real copy on a copy of the registers; its bytes out, the saved ones back.
  Merge(t.ranges);
  size_t total = 0;
  for (const Region& r : t.ranges) total += r.len;
  t.bytes = total;
  t.before.resize(total);
  t.native_out.resize(total);
  size_t off = 0;
  for (const Region& r : t.ranges) {
    std::memcpy(t.before.data() + off, Raw(base, r.addr), r.len);
    off += r.len;
  }
  PPCContext nat = ctx;
  h.native(nat, base);
  const uint32_t hw_native = nat.fpscr.getcsr();
  off = 0;
  for (const Region& r : t.ranges) {
    std::memcpy(t.native_out.data() + off, Raw(base, r.addr), r.len);
    std::memcpy(Raw(base, r.addr), t.before.data() + off, r.len);
    off += r.len;
  }
  ctx.fpscr.setcsr(hw_before);
  ctx.fpscr.csr = csr_before;

  // 4: the call for real. (It may contain guarded calls of its own: they use the next scratch frame.)
  const uint32_t sp_in = ctx.r1.u32;
  h.orig(ctx, base);
  const uint32_t hw_orig = ctx.fpscr.getcsr();

  // 5: compare.
  diff = CompareRegisters(nat, ctx, *h.skip);
  if (diff.empty() &&
      (hw_native & rex::ppc::FPSCRRegister::GuestMask) != (hw_orig & rex::ppc::FPSCRRegister::GuestMask))
    diff = fmt::format("host flush mode copy={:#x} original={:#x}", hw_native, hw_orig);
  if (diff.empty()) {
    off = 0;
    const uint32_t sp = ctx.r1.u32 == sp_in && REXCVAR_GET(banjo_hot_guard_free_stack) ? sp_in : 0;  // port 1834
    size_t free_bytes = 0;
    for (const Region& r : t.ranges) {
      const uint8_t* now = Raw(base, r.addr);
      const uint32_t k = std::memcmp(now, t.native_out.data() + off, r.len) == 0
                             ? uint32_t(r.len)
                             : FirstDifference(now, t.native_out.data() + off, r.addr, uint32_t(r.len), sp, free_bytes);
      if (k != r.len) {
        diff = fmt::format("memory {:#010x} (+{} of the written range {:#010x}+{}) copy={:#04x} original={:#04x}",
                           r.addr + k, k, r.addr, r.len, t.native_out[off + k], now[k]);
        // tabletennis-nx (2026-12-11): the detail (see g_guard_detail).
        {
          size_t differing = 0, words = 0, nan_sign_words = 0;
          size_t o2 = 0;
          for (const Region& q : t.ranges) {
            const uint8_t* qn = Raw(base, q.addr);
            for (uint32_t b = 0; b < q.len; ++b) differing += qn[b] != t.native_out[o2 + b];
            for (uint32_t b = (4 - (q.addr & 3)) & 3; b + 4 <= q.len; b += 4) {
              if (std::memcmp(qn + b, t.native_out.data() + o2 + b, 4) == 0) continue;
              ++words;
              auto be = [](const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; };
              const uint32_t x = be(qn + b), y = be(t.native_out.data() + o2 + b);
              const bool nan_x = (x & 0x7F800000u) == 0x7F800000u && (x & 0x007FFFFFu);
              const bool nan_y = (y & 0x7F800000u) == 0x7F800000u && (y & 0x007FFFFFu);
              if (nan_x && nan_y && (x ^ y) == 0x80000000u) ++nan_sign_words;
            }
            o2 += q.len;
          }
          const uint32_t at = r.addr + k;
          uint32_t from = at & ~15u;
          if (from < r.addr) from = r.addr;
          uint32_t len = std::min<uint32_t>(16, r.addr + r.len - from);
          auto hex = [&](const uint8_t* p) {
            std::string h;
            for (uint32_t b = 0; b < len; ++b) h += fmt::format("{}{:02x}", b && !(b & 3) ? " " : "", p[b]);
            return h;
          };
          diff += fmt::format("; detail at {:#010x}: before [{}] copy [{}] original [{}] logged copy [{}] logged "
                              "original [{}]; {} bytes differ, {} words, {} of them a NaN in both differing only in "
                              "its sign",
                              from, hex(t.before.data() + off + (from - r.addr)),
                              hex(t.native_out.data() + off + (from - r.addr)), hex(now + (from - r.addr)),
                              g_detail_native_ok ? WrittenWindow(DetailNative(), from, len) : std::string("-"),
                              g_detail_reference_ok ? WrittenWindow(DetailReference(), from, len) : std::string("-"),
                              differing, words, nan_sign_words);
          // The order test (passes made again only): the copy and then the original run once more from the same
          // inputs, after the original's run, each on a copy of the input registers; their bytes are shown, then the
          // original's result is put back. A difference that follows the order (whatever runs last differs) is memory
          // another thread changed; one that follows the form is the code's.
          if (g_guard_detail) {
            std::vector<uint8_t> orig_out(total), again(total);
            size_t o3 = 0;
            for (const Region& q : t.ranges) {
              std::memcpy(orig_out.data() + o3, Raw(base, q.addr), q.len);
              o3 += q.len;
            }
            auto restore = [&](const std::vector<uint8_t>& from) {
              size_t o4 = 0;
              for (const Region& q : t.ranges) {
                std::memcpy(Raw(base, q.addr), from.data() + o4, q.len);
                o4 += q.len;
              }
            };
            auto window = [&](const std::vector<uint8_t>& v) {
              std::string h;
              const uint8_t* p = v.data() + off + (from - r.addr);
              for (uint32_t b = 0; b < len; ++b) h += fmt::format("{}{:02x}", b && !(b & 3) ? " " : "", p[b]);
              return h;
            };
            auto run_again = [&](bool copy) {
              restore(t.before);
              PPCContext again_ctx = t.in;
              again_ctx.fpscr.setcsr(hw_before);
              if (copy) h.native(again_ctx, base); else h.orig(again_ctx, base);
              size_t o5 = 0;
              for (const Region& q : t.ranges) {
                std::memcpy(again.data() + o5, Raw(base, q.addr), q.len);
                o5 += q.len;
              }
              size_t vs_orig = 0, vs_copy = 0;
              for (size_t b = 0; b < total; ++b) {
                vs_orig += again[b] != orig_out[b];
                vs_copy += again[b] != t.native_out[b];
              }
              return fmt::format("{} again [{}] ({} bytes from the original's, {} from the copy's)",
                                 copy ? "copy" : "original", window(again), vs_orig, vs_copy);
            };
            const std::string copy_again = run_again(true);
            const std::string orig_again = run_again(false);
            restore(orig_out);
            ctx.fpscr.setcsr(hw_orig);
            diff += "; order test: " + copy_again + "; " + orig_again;
          }
        }
        break;
      }
      off += r.len;
    }
    if (free_bytes != 0 && diff.empty() && g_guard_free_stack.fetch_add(1, std::memory_order_relaxed) == 0)
      REXLOG_INFO("[hot] {}: {} bytes differ under the stack pointer {:#010x}, free after the return: not a difference "
                  "(banjo_hot_guard_free_stack; the first call)", h.name, free_bytes, sp_in);
  }
  if (diff.empty()) {
    diff = CompareRegisters(logged_native, ctx, *h.skip);
    if (!diff.empty()) diff = "the copy's logged form: " + diff;
  }
  if (diff.empty()) {
    // (The skip set here too: the recompiled original that just ran reaches the hand-written natives through the
    // hooks of their functions, so it has their registers, not the original statements'.)
    diff = CompareRegisters(logged_reference, ctx, *h.skip);
    if (!diff.empty()) diff = "the original statements' logged form: " + diff;
  }
  return diff.empty() ? Outcome::kEqual : Outcome::kDifferent;
}

bool KeptByGuard(const Hook&) { return false; }

}  // namespace

bool WriteLog::Grow() {
  if (capacity >= kMaxEntries) return false;
  const uint32_t wanted = capacity ? capacity * 2 : 4096;
  auto* grown = static_cast<Entry*>(std::realloc(entries, size_t(wanted) * sizeof(Entry)));
  if (!grown) return false;
  entries = grown;
  capacity = wanted;
  return true;
}

Hook::Hook(const char* name_, const char* key_, PPCFunc* orig_, void (*native_)(PPCContext&, uint8_t*),
           void (*native_logged_)(PPCContext&, uint8_t*, Logged&), void (*reference_logged_)(PPCContext&, uint8_t*, Logged&),
           void (*native_counted_)(PPCContext&, uint8_t*), std::atomic<uint64_t>* hits_, uint32_t hit_count_,
           const CodeRange* code_, uint32_t code_ranges_, uint64_t code_hash_, bool (*own_)(), uint32_t slot_,
           const RegSkip* skip_, bool bulk_)
    : name(name_), key(key_), orig(orig_), native(native_), native_logged(native_logged_), reference_logged(reference_logged_),
      native_counted(native_counted_), hits(hits_), hit_count(hit_count_), code(code_), code_ranges(code_ranges_), code_hash(code_hash_),
      own(own_), slot(slot_), skip(skip_), bulk(bulk_) {
  next = g_hooks;
  g_hooks = this;
}

bool GuardBusy() noexcept { return Thread().depth != 0; }

// copies_off.txt beside the program: ranges of addresses ("82000000-82FFFFFF", any number, the ends belong to them) whose copies stay off, to find the
// copy that a fault comes from. Without the file nothing is off.
static bool IsListedOff(uint32_t address) {
  static const std::vector<std::pair<uint32_t, uint32_t>> ranges = [] {
    std::vector<std::pair<uint32_t, uint32_t>> list;
    if (FILE* f = std::fopen("sdmc:/switch/UnleashedRecomp/copies_off.txt", "r")) {
      unsigned from, to;
      while (std::fscanf(f, "%x-%x", &from, &to) == 2) list.emplace_back(from, to);
      std::fclose(f);
      LOGFN("[copies] {} ranges of copies_off.txt stay off", list.size());
    }
    return list;
  }();
  for (const auto& r : ranges)
    if (address >= r.first && address <= r.second) return true;
  return false;
}

uint8_t InitHook(Hook& h, uint8_t* base) {
  h.guard_calls = guard_settings::calls;
  h.period = guard_settings::period;
  const uint8_t state = GuestCodeMatches(h, base) && !IsListedOff(h.code[0].address) ? kOn : kOff;
  h.state.store(state, std::memory_order_release);
  return state;
}

// Every ten seconds, from a guarded call: what was compared so far.
void Report() {
  static std::atomic<int64_t> last{0};
  const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  int64_t before = last.load(std::memory_order_relaxed);
  if (now - before < 10 || !last.compare_exchange_strong(before, now)) return;
  uint32_t hooks = 0, reached = 0, compared_hooks = 0, off = 0;
  uint64_t compared = 0, stopped = 0, differences = 0, repeated = 0, prefix = 0, prefix_differ = 0;
  for (const Hook* h = g_hooks; h; h = h->next) {
    ++hooks;
    const uint8_t state = h->state.load(std::memory_order_relaxed);
    if (state == kUninit) continue;
    ++reached;
    off += state == kOff;
    compared_hooks += h->compared.load(std::memory_order_relaxed) != 0;
    compared += h->compared.load(std::memory_order_relaxed);
    stopped += h->not_comparable.load(std::memory_order_relaxed);
    differences += h->differences.load(std::memory_order_relaxed);
    repeated += h->not_repeated.load(std::memory_order_relaxed);
    prefix += h->prefix_equal.load(std::memory_order_relaxed);
    prefix_differ += h->prefix_differ.load(std::memory_order_relaxed);
  }
  LOGFN("[copies] {} of {} reached, {} compared to the end, {} switched off: {} calls compared, {} up to a call they cannot repeat ({} equal, {} not), {} DIFFERENCES, {} not repeated",
        reached, hooks, compared_hooks, off, compared, stopped, prefix, prefix_differ, differences, repeated);
}

void Check(Hook& h, PPCContext& ctx, uint8_t* base, uint32_t& counter) {
  // The next guarded call of this thread: at once while it is still in its first guard_calls (or in verify mode),
  // else after `period` calls. The counter word: banjo_hot_guest.h.
  const uint32_t phase = counter >> kCountdownBits;
  if (h.verify) {
    counter = 0;
    h.uses.fetch_add(1, std::memory_order_relaxed);
  } else if (phase < h.guard_calls) {
    counter = (phase + 1) << kCountdownBits;
    h.uses.fetch_add(1, std::memory_order_relaxed);
  } else {
    counter = (phase << kCountdownBits) | (h.period - 1);
    h.uses.fetch_add(h.period, std::memory_order_relaxed);
  }
  Report();  // at most every 10 s
  if (h.state.load(std::memory_order_relaxed) != kOn) {  // switched off by another thread's check meanwhile
    h.orig(ctx, base);
    return;
  }

  ScratchFrame frame(Thread());
  Scratch& t = frame.scratch;
  const uint32_t hw_entry = ctx.fpscr.getcsr();
  std::string diff;
  // A difference must repeat to count. The copy and the original are functions of the registers and of guest
  // memory; when another thread changes memory they read between the guard's runs (the audio threads read buffers
  // the decoder is filling), the runs differ without either being wrong. So on a difference the inputs are put back
  // (the registers the call came with, the bytes it wrote) and the whole pass is made again, twice at most: a wrong
  // copy differs every time, a race does not.
  constexpr int kAttempts = kGuardPasses;
  // Port 439 (2026-11-30; Theft4-NX's U12 8056393): a prefix difference (kPrefixDiffer, banjo_hot_guard_prefix_repeat)
  // is made again like a difference: nothing has run for real, so the next pass starts from the same registers and the
  // memory as it is now. prefix_differ counts it when every pass has it, prefix_not_repeated when the next pass does
  // not (whatever that pass gives). Theft4 counted every not-comparable pass after the first as not repeated, also one
  // after a real difference: here the previous pass's outcome decides. not_repeated stays "differed (kDifferent /
  // kPathsDiffer) and compared equal when repeated": a prefix difference before an equal pass is not one of those.
  // Diagnostic only: before this port a call's first prefix difference ended it as not comparable, so a call with one
  // is never switched off by its other passes either (Theft4's could be, after a prefix difference and a real one:
  // fewer than three real differences in a row). Without the key no pass gives kPrefixDiffer and all is as before.
  Outcome previous = Outcome::kEqual;  // the pass before this one (kEqual: none; an equal pass ends the loop)
  int prefix_passes = 0;               // passes in a row with a prefix difference, this one included
  bool prefix_seen = false;            // a pass so far gave kPrefixDiffer
  bool differed = false;               // a pass so far gave kDifferent or kPathsDiffer
  // Port 1167 (renut_hot_guard_patience): the passes after the first three, each a millisecond later. Before each the
  // registers and the bytes written are as the call found them, so other threads go on as if it had not begun.
  static const int patience = std::clamp<int>(REXCVAR_GET(renut_hot_guard_patience), 0, 1000);
  const auto again = [&](int attempt) {
    if (attempt >= kAttempts + patience) return false;
    if (attempt >= kAttempts) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return true;
  };
  for (int attempt = 1;; ++attempt) {
    g_guard_detail = attempt > 1;  // tabletennis-nx: the passes made again keep the logged forms' bytes
    const Outcome outcome = Attempt(h, ctx, base, t, diff);
    if (previous == Outcome::kPrefixDiffer && outcome != Outcome::kPrefixDiffer)
      h.prefix_not_repeated.fetch_add(1, std::memory_order_relaxed);
    previous = outcome;
    prefix_passes = outcome == Outcome::kPrefixDiffer ? prefix_passes + 1 : 0;
    prefix_seen |= outcome == Outcome::kPrefixDiffer;
    if (outcome == Outcome::kPrefixDiffer && again(attempt)) continue;
    if (outcome == Outcome::kPrefixDiffer && prefix_passes == attempt) {  // every pass had it
      const uint64_t n = h.prefix_differ.fetch_add(1, std::memory_order_relaxed) + 1;
      if (n <= 2)
        REXLOG_WARN("[hot] {}: the stores before the stop differ ({} passes in a row; banjo_hot_guard_prefix; not "
                    "acted on): {}",
                    h.name, attempt, diff);
    }
    if (outcome == Outcome::kNotComparable || outcome == Outcome::kPrefixDiffer) {
      h.not_comparable.fetch_add(1, std::memory_order_relaxed);
      if (h.verify) {
        h.orig(ctx, base);
      } else {
        h.native(ctx, base);
      }
      return;
    }
    if (outcome == Outcome::kEqual) {
      h.compared.fetch_add(1, std::memory_order_relaxed);
      ::me::native::g_verify_native_checks.fetch_add(1, std::memory_order_relaxed);  // the "[verify]" line
      if (differed) h.not_repeated.fetch_add(1, std::memory_order_relaxed);  // port 439: was attempt > 1
      return;
    }
    differed = true;
    if (attempt < kAttempts + (prefix_seen ? 0 : patience)) {
      if (outcome == Outcome::kDifferent) {  // the original has run: put its inputs back
        ctx = t.in;
        size_t off = 0;
        for (const Region& r : t.ranges) {
          std::memcpy(Raw(base, r.addr), t.before.data() + off, r.len);
          off += r.len;
        }
        ctx.fpscr.setcsr(hw_entry);
      }
      again(attempt);
      continue;
    }
    if (prefix_seen) {  // port 439: not a difference in every pass; not comparable, as the first prefix one made it
      h.not_comparable.fetch_add(1, std::memory_order_relaxed);
      if (outcome == Outcome::kPathsDiffer) h.orig(ctx, base);  // nothing has run for real yet (kDifferent: it has)
      return;
    }
    // It repeated.
    h.compared.fetch_add(1, std::memory_order_relaxed);
    ::me::native::g_verify_native_checks.fetch_add(1, std::memory_order_relaxed);
    const uint64_t nth = h.differences.fetch_add(1, std::memory_order_relaxed) + 1;
    if (KeptByGuard(h)) {
      // blur-nx (2026-11-16): on banjo_hot_guard_keep: logged (the first three of this hook), the copy stays on.
      if (nth <= 3)
        REXLOG_WARN("[hot] difference in {} ({}), kept on (banjo_hot_guard_keep): {}", h.name, h.key, diff);
      if (outcome == Outcome::kPathsDiffer) h.orig(ctx, base);  // nothing has run for real yet
      return;
    }
    h.state.store(kOff, std::memory_order_relaxed);
    ::me::native::VerifyDifference();
    const PPCContext& in = t.in;
    REXLOG_ERROR("[hot] DIFFERENCE {} ({}): {} ({} passes in a row); inputs r3={:#x} r4={:#x} r5={:#x} r6={:#x} "
                 "r7={:#x} f1={:#x} f2={:#x}; {} bytes in {} written ranges; native copy switched off for the rest of "
                 "the run",
                 h.name, h.key, diff, attempt, in.r3.u64, in.r4.u64, in.r5.u64, in.r6.u64, in.r7.u64, in.f1.u64,
                 in.f2.u64, t.bytes, t.ranges.size());
    if (outcome == Outcome::kPathsDiffer) h.orig(ctx, base);  // nothing has run for real yet
    return;
  }
}

}  // namespace banjo::hot

#endif
