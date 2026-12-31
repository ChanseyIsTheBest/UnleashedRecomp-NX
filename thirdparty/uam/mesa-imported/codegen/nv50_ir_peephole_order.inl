/*
 * Unleashed Recompiled (2026-12-30), uam patch 44: a pixel shader's instructions in an order that needs fewer registers.
 * Included by nv50_ir_peephole.cpp inside namespace nv50_ir; the same licence as that file's. docs: ../../PATCHES.md, patch 44.
 */

// A Maxwell core holds 2048 / (registers, in steps of 8) warps, at most 64. uam keeps the source's order up to the
// allocator, and a translated Xbox 360 shader's order is the 360 compiler's, which had 128 registers: a shadow filter's
// weights and depths wait while the lights are worked out. Only the order changes here, before registers are given out: each
// value still has one definition, which stays before its uses. A stretch of a block without a fixed, flow, discard or quad
// instruction, or one that writes memory or an output, is laid out from its end upwards.
//
// A plan is a target (words that may be alive) and a way. All of them are tried on paper; the ones with the shortest wait per warp by
// that estimate go through the allocator, and DekoCompiler::TryOrder (compiler_iface.cpp) keeps one, or the source's order.
class PressureOrder
{
public:
   enum { TARGET = 255, FRONT = 256, NEAR = 512 };
   // FRONT: the fetches and what they need stay in front of everything else of their stretch, in the order they have.
   // NEAR: what fills a wait is the next one of the order that saves the most registers, not the one that costs the fewest.

   static constexpr int FETCH = 300;  // clocks; the console's hub scene (30 December 2026) fits about that

   int peak = 0;    // words alive at once, at most (the allocator can need more: copies, neighbours)
   int length = 0;  // clocks of one warp, by latencyOf

   static int latencyOf(const Instruction *i);
   bool prepare(Function *fn);
   void plan(unsigned how) { layOut(how, false); }
   void commit(unsigned how) { layOut(how, true); }
   static int warps(int words) { return MIN2(64, 2048 / MAX2(24, (words + 7) & ~7) & ~3); }

private:
   struct Item {
      Instruction *i;
      std::vector<int> needs;                           // what it reads, in this stretch
      std::vector<std::pair<int, int>> defs, srcs;      // registers: value, words
      int readers = 0, latency = 0;
      bool front = false;
      // while a plan is made
      int users = 0;  // readers still to be placed below it
      int free = 0;   // counted from the end: when all that reads it has the result in time
      int last = -1;  // the place of the reader placed last (from the end)
      int rank = 0;
   };
   struct Stretch {
      BasicBlock *bb;
      const std::vector<uint8_t> *out;  // the block's last stretch: what lives on behind it
      std::vector<Item> item;
      int front = 0;
      std::vector<int> saving[2];       // the order that saves the most registers, from the end; without and with FRONT
   };
   static bool stays(const Instruction *i);
   template <typename F> static void eachSource(const Instruction *i, F f);
   void add(BasicBlock *bb, const std::vector<uint8_t> *out, const std::vector<Instruction *> &list);
   void layOut(unsigned how, bool move);
   bool place(Stretch &s, unsigned how, bool save, std::vector<int> &order);
   int grows(const Item &t) const;
   void step(const Item &t);

   BanjoLiveness live;
   std::vector<Stretch> stretches;  // each block's from its end
   std::vector<uint8_t> alive;      // by value id
   std::vector<int> size;
   int words = 0;
};

bool
PressureOrder::stays(const Instruction *i)
{
   if (i->fixed || i->join || i->exit || i->terminator || i->asFlow() || isSurfaceOp(i->op) || i->flagsDef >= 0 ||
       i->flagsSrc >= 0 || banjoWritesFixedGpr(i))
      return true;
   switch (i->op) {
   case OP_PHI: case OP_UNION: case OP_DISCARD: case OP_QUADON: case OP_QUADPOP: case OP_TEXBAR: case OP_MEMBAR: case OP_BAR:
   case OP_EMIT: case OP_RESTART: case OP_JOIN: case OP_JOINAT: case OP_CALL: case OP_NOP: case OP_WRSV:
   case OP_STORE: case OP_ATOM: case OP_CCTL: case OP_EXPORT:
      return true;
   default:
      break;
   }
   for (int d = 0; i->defExists(d); ++d)
      if (i->getDef(d)->defs.size() > 1)
         return true;  // not SSA
   return false;
}

int
PressureOrder::latencyOf(const Instruction *i)
{
   switch (i->op) {
   case OP_RCP: case OP_RSQ: case OP_SQRT: case OP_LG2: case OP_EX2: case OP_SIN: case OP_COS:
      return 14;
   case OP_LINTERP: case OP_PINTERP:
      return 16;
   default:
      return isTextureOp(i->op) ? FETCH : i->op == OP_LOAD && i->src(0).getFile() != FILE_MEMORY_CONST ? 100 : 6;
   }
}

template <typename F> void
PressureOrder::eachSource(const Instruction *i, F f)
{
   for (int s = 0; i->srcExists(s); ++s)  // (an address, a predicate and a carry are sources too)
      f(i->getSrc(s));
   if (const TexInstruction *t = i->asTex())  // offsets in registers are not
      for (int k = 0; k < t->tex.useOffsets; ++k)
         for (int c = 0; c < 3; ++c)
            if (Value *v = t->offset[k][c].get())
               f(v);
}

void
PressureOrder::add(BasicBlock *bb, const std::vector<uint8_t> *out, const std::vector<Instruction *> &list)
{
   stretches.emplace_back();
   Stretch &s = stretches.back();
   s.bb = bb;
   s.out = out;
   const int n = int(list.size());
   s.item.resize(n);
   std::unordered_map<const Value *, int> maker;  // (looked up only: nothing depends on its order)
   for (int k = 0; k < n; ++k) {
      Item &t = s.item[k];
      Instruction *i = t.i = list[k];
      t.latency = latencyOf(i);
      eachSource(i, [&](Value *v) {
         if (BanjoLiveness::gpr(v)) {
            const std::pair<int, int> r(v->id, int(BanjoLiveness::words(v)));
            if (std::find(t.srcs.begin(), t.srcs.end(), r) == t.srcs.end())
               t.srcs.push_back(r);
         }
         auto m = maker.find(v);
         if (m != maker.end() && std::find(t.needs.begin(), t.needs.end(), m->second) == t.needs.end()) {
            t.needs.push_back(m->second);
            ++s.item[m->second].readers;
         }
      });
      for (int d = 0; i->defExists(d); ++d) {
         Value *v = i->getDef(d);
         maker[v] = k;
         if (BanjoLiveness::gpr(v))
            t.defs.push_back(std::pair<int, int>(v->id, int(BanjoLiveness::words(v))));
      }
   }
   for (int k = n; k-- > 0;) {
      if (isTextureOp(list[k]->op))
         s.item[k].front = true;
      if (s.item[k].front) {
         ++s.front;
         for (int q : s.item[k].needs)
            s.item[q].front = true;
      }
   }
}

bool
PressureOrder::prepare(Function *fn)
{
   live.build(fn);
   if (!live.ok)
      return false;
   size.resize(live.n);
   for (size_t k = 0; k < live.n; ++k)
      size[k] = int(BanjoLiveness::words(reinterpret_cast<Value *>(fn->allLValues.get(k))));
   for (size_t b = 0; b < live.blocks.size(); ++b) {
      BasicBlock *bb = live.blocks[b];
      const std::vector<uint8_t> *out = &live.liveOut[b];
      std::vector<Instruction *> list;
      for (Instruction *i = bb->getExit(), *prev; i && i->op != OP_PHI; i = prev) {
         prev = i->prev;
         const bool stay = stays(i), end = !prev || prev->op == OP_PHI;
         if (!stay)
            list.push_back(i);
         if (stay || end) {
            std::reverse(list.begin(), list.end());
            if (!list.empty()) {
               add(bb, out, list);
               out = NULL;
            }
            if (stay) {
               add(bb, out, std::vector<Instruction *>(1, i));
               out = NULL;
            }
            list.clear();
         }
      }
   }
   return true;
}

// The words that t adds to what is alive when it goes above everything placed so far.
int
PressureOrder::grows(const Item &t) const
{
   int d = 0;
   for (const auto &r : t.defs)
      d -= alive[r.first] ? r.second : 0;
   for (const auto &r : t.srcs)
      d += alive[r.first] ? 0 : r.second;
   return d;
}

void
PressureOrder::step(const Item &t)
{
   int held = 0;  // for the moment it is written
   for (const auto &r : t.defs) {
      if (alive[r.first]) {
         alive[r.first] = 0;
         words -= r.second;
      }
      held += r.second;
   }
   peak = MAX2(peak, words + held);
   for (const auto &r : t.srcs) {
      if (!alive[r.first]) {
         alive[r.first] = 1;
         words += r.second;
      }
   }
   peak = MAX2(peak, words);
}

// The next one upwards is the one that leaves the fewest words alive, then the one whose result is read soonest (NEAR: the next of the
// order that this gives). Where it would have to wait for its reader another one goes first that need not, if the words stay
// within the target; not with save.
bool
PressureOrder::place(Stretch &s, unsigned how, bool save, std::vector<int> &order)
{
   const int n = int(s.item.size()), target = int(how & TARGET);
   const bool near = (how & NEAR) && !save;
   const bool front = (how & FRONT) && s.front && s.front != n;
   int now = 0, rest = front ? n - s.front : 0;
   std::vector<int> open;
   order.clear();
   for (int k = 0; k < n; ++k) {
      Item &t = s.item[k];
      t.users = t.readers;
      t.free = 0;
      t.last = -1;
      if (!t.users)
         open.push_back(k);
   }
   if (near)
      for (int k = 0; k < n; ++k)
         s.item[s.saving[front][k]].rank = k;
   while (!open.empty()) {
      const bool ordered = front && !rest;  // the front keeps its order
      int best = -1, bestGrows = 0, fill = -1, fillGrows = 0, fillStart = 0;
      const auto soonest = [&](int a, int b) {
         return s.item[a].last != s.item[b].last ? s.item[a].last > s.item[b].last : a > b;
      };
      for (int q = 0; q < int(open.size()); ++q) {
         const int k = open[q];
         const Item &t = s.item[k];
         if (front && rest && t.front)
            continue;
         const int g = ordered || near ? 0 : grows(t);
         if (best < 0 || (ordered ? k > open[best] : near ? t.rank < s.item[open[best]].rank :
                          g != bestGrows ? g < bestGrows : soonest(k, open[best]))) {
            best = q;
            bestGrows = g;
         }
      }
      if (best < 0)
         return false;  // (never: what the rest needs is the rest or the front, and the front needs only the front)
      int start = MAX2(now, s.item[open[best]].free);
      if (!save && !ordered && start > now) {
         for (int q = 0; q < int(open.size()); ++q) {
            const int k = open[q];
            const Item &t = s.item[k];
            const int at = MAX2(now, t.free);
            if ((front && rest && t.front) || at >= start || (fill >= 0 && at > fillStart))
               continue;
            const int g = grows(t);
            if (words + g > target)
               continue;
            if (fill < 0 || at < fillStart || (near ? t.rank < s.item[open[fill]].rank :
                                               g != fillGrows ? g < fillGrows : soonest(k, open[fill]))) {
               fill = q;
               fillGrows = g;
               fillStart = at;
            }
         }
         if (fill >= 0) {
            best = fill;
            start = fillStart;
         }
      }
      const int k = open[best];
      Item &t = s.item[k];
      open[best] = open.back();
      open.pop_back();
      rest -= !t.front && rest;
      now = start + 1;
      step(t);
      for (int q : t.needs) {
         Item &p = s.item[q];
         p.free = MAX2(p.free, start + p.latency);
         p.last = int(order.size());
         if (!--p.users)
            open.push_back(q);
      }
      order.push_back(k);
   }
   length += now;
   return int(order.size()) == n;
}

void
PressureOrder::layOut(unsigned how, bool move)
{
   peak = length = 0;
   std::vector<int> order;
   for (Stretch &s : stretches) {
      if (s.out) {
         alive = *s.out;
         words = 0;
         for (size_t k = 0; k < alive.size(); ++k)
            words += alive[k] ? size[k] : 0;
         peak = MAX2(peak, words);
      }
      const int n = int(s.item.size());
      if (n < 3) {
         for (int k = n; k-- > 0;)
            step(s.item[k]);
         length += n;
         continue;
      }
      if (how & NEAR) {
         std::vector<int> &saving = s.saving[(how & FRONT) && s.front != 0 && s.front != n];
         if (saving.empty()) {
            const std::vector<uint8_t> aliveNow = alive;
            const int w = words, p = peak, l = length;
            if (!place(s, how, true, saving))
               return;
            alive = aliveNow;
            words = w;
            peak = p;
            length = l;
         }
      }
      if (!place(s, how, false, order))
         return;
      if (!move)
         continue;
      Instruction *anchor = s.item[0].i->prev;
      for (int k = n; k-- > 0;) {
         Instruction *i = s.item[order[k]].i;
         if (anchor ? anchor->next != i : s.bb->getEntry() != i) {
            s.bb->remove(i);
            if (anchor)
               s.bb->insertAfter(anchor, i);
            else
               s.bb->insertHead(i);
         }
         anchor = i;
      }
   }
}

// The clocks that one warp alone takes for the emitted code, by its scheduling words: the stalls, and the waits for the six barriers.
// A barrier counts what is outstanding on it: a fetch with one for both its coordinates and its result holds it until the result is
// there. Both sides of a branch are taken. A figure for comparing two orders of one shader, not a time.
int
banjoWarpClocks(Program *prog)
{
   int now = 0, ready[6] = {};
   for (ArrayList::Iterator fi = prog->allFuncs.iterator(); !fi.end(); fi.next()) {
      const Function *fn = reinterpret_cast<const Function *>(fi.get());
      for (int b = 0; b < fn->bbCount; ++b) {
         for (const Instruction *i = fn->bbArray[b]->getEntry(); i; i = i->next) {
            const unsigned write = i->sched >> 5 & 7, read = i->sched >> 8 & 7, wait = i->sched >> 11 & 63;
            for (int k = 0; k < 6; ++k)
               if (wait >> k & 1)
                  now = MAX2(now, ready[k]);
            if (write < 6)
               ready[write] = MAX2(ready[write], now + MAX2(10, PressureOrder::latencyOf(i)));
            if (read < 6)
               ready[read] = MAX2(ready[read], now + 8);
            now += i->sched & 15;
         }
      }
   }
   return now;
}
