#pragma once
#include <cstdint>
// The base marks a "store card" for each page the game writes, for its renderer's proofs. This port's renderer has none.
namespace rex::memory {
[[gnu::always_inline]] inline void MarkStoreCardsAt(uint8_t*, uint32_t, uint32_t) {}
}
