// The base's settings, as far as the game's code names them: an in-place copy defines a key that nothing reads.
#pragma once
namespace rex::cvar {
enum class Lifecycle { kInitOnly };
struct Unread {
  constexpr Unread lifecycle(Lifecycle) const { return {}; }
};
}
#define REXCVAR_DEFINE_BOOL(KEY, ...) [[maybe_unused]] static constexpr rex::cvar::Unread rexcvar_unread_##KEY = rex::cvar::Unread{}
#define REXCVAR_GET(KEY) true  // (the check's build asks: every copy is on)
