"""UnleashedRecomp/cpu/base_code_guard.cpp out of the base's app/src/cpu/banjo_hot_guest.cpp: the guarded call and what it needs, its text unchanged."""
import re,sys
src=open(sys.argv[1],encoding='utf-8').read().replace('\r\n','\n').split('\n')
def upto(start,end):  # from the line that starts with `start` to the line in front of the one that starts with `end`
    i=next(k for k,l in enumerate(src) if l.startswith(start)); j=next(k for k in range(i+1,len(src)) if src[k].startswith(end)); return '\n'.join(src[i:j])
def block(start):  # a definition: to the first line that is `}` or `};`
    i=next(k for k,l in enumerate(src) if l.startswith(start)); j=next(k for k in range(i,len(src)) if src[k] in ('}','};')); return '\n'.join(src[i:j+1])
parts=['Hook* g_hooks = nullptr;']
parts+=[block('struct Scratch {'),block('struct ThreadScratch {'),block('ThreadScratch& Thread() {'),block('struct ScratchFrame {'),block('bool GuestCodeMatches(')]
parts+=[upto('const PPCRegister* Gpr(','std::atomic<int64_t> g_last_report_ms')]
det='\n'.join(l for l in src if re.match(r'(static )?(thread_local )?(static )?(std::atomic<uint64_t>|thread_local bool|bool) g_(guard_nan_sign_only|guard_free_stack|guard_detail|detail_native_ok|detail_reference_ok)',l))
outcome=block('enum class Outcome') if any(l.startswith('enum class Outcome {') and l!='enum class Outcome {}' and not l.endswith('};') for l in src) else next(l for l in src if l.startswith('enum class Outcome'))
passes=next(l for l in src if 'kGuardPasses' in l and 'constexpr' in l)
print(det,file=sys.stderr); print(outcome,file=sys.stderr); print(passes,file=sys.stderr)
parts=[det,passes,outcome]+parts+['bool PrefixRepeat() { return REXCVAR_GET(banjo_hot_guard_prefix_repeat); }',block('Outcome Attempt(')]
check=block('void Check(Hook& h'); grow=block('bool WriteLog::Grow()')
out='''// The base's check of the machine copies (UNLEASHED_RECOMP_SWITCH_BASE_CODE_GUARD, tools/deko3d/build.sh BASE_CODE=3): the first calls of a copy on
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

'''+'\n\n'.join(parts)+'''

bool KeptByGuard(const Hook&) { return false; }

}  // namespace

'''+grow+'''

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

'''+check+'''

}  // namespace banjo::hot

#endif
'''
open(sys.argv[2],'w',encoding='utf-8',newline='\n').write(out)
