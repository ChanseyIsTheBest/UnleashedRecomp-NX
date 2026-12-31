# The switches of the renut ultimate base's Switch build for the game's code (its app/CMakeLists.txt, base commit bfd11ae4b), as far as
# they are about the code itself. Not here, because they belong to parts of the base this port does not have: the store cards (REX_CARD_*,
# REX_QUIET_CARDS; REX_STORE_CARDS_OFF takes the marks out), the reset guard, the run-ahead helper, the natives' keys.
option(UNLEASHED_RECOMP_SWITCH_BASE_CODE_ONE_MODE "One FPU mode for all game code (the base's REX_FPCR_ONE_MODE; not bit-exact: scalar denormals are zeros)." OFF)
# vrsqrtefp takes both Newton steps. With one (the base's port 2044, REX_RSQRT_ONE_STEP) 1 / sqrt(1.0) is 0.9999943, a direction that has the
# length 1 already gets shorter, and Tekken 6 lost its 2D in the base's Switch build: off there since port 2241. With two, 1, 4 and 0.25 are exact.
option(UNLEASHED_RECOMP_SWITCH_RSQRT_ONE_STEP "vrsqrtefp with one Newton step (some 20 cycles less each; not exact at 1.0)." OFF)
set(UNLEASHED_RECOMP_BASE_DEFINITIONS
    REX_GUEST_TU=1 RENUT_CLOCK_CALL
    REX_STORE_CARDS_OFF
    REX_NX_SNAN_PASS              # float copies keep a signalling NaN's bits, as the Xenon does
    REX_VECTOR_LOCALS_BY_VALUE
    REX_VMX_FAST_ESTIMATES        # vrefp, vrsqrtefp by the ARM estimates and Newton steps
    REX_TEXT_ALL_QUIET            # the text loops' shared halves in assembly (cpu/quiet_calls_switch.cpp)
    REX_VMX_FUSED_MADD            # vmaddfp with one rounding, as the Xenon's (this port: XENON_RECOMP_EXPLICIT_FMA)
)
if (UNLEASHED_RECOMP_SWITCH_BASE_CODE_GUARD)
    list(APPEND UNLEASHED_RECOMP_BASE_DEFINITIONS BANJO_HOT_GUARD_FORMS=1 BANJO_HOT_IN_PLACE=0
        REX_INTERLOCKED_OFF) # the interlocked loops statement by statement: the check must be able to stop in front of each access
else()
    list(APPEND UNLEASHED_RECOMP_BASE_DEFINITIONS BANJO_HOT_GUARD_FORMS=0 BANJO_HOT_IN_PLACE=1) # a machine copy is the function: no hook, no key
endif()
if (UNLEASHED_RECOMP_SWITCH_RSQRT_ONE_STEP)
    list(APPEND UNLEASHED_RECOMP_BASE_DEFINITIONS REX_RSQRT_ONE_STEP)
endif()
if (UNLEASHED_RECOMP_SWITCH_BASE_CODE_ONE_MODE)
    list(APPEND UNLEASHED_RECOMP_BASE_DEFINITIONS REX_FPCR_ONE_MODE)
endif()
if (UNLEASHED_RECOMP_SWITCH_PREDICTOR)
    list(APPEND UNLEASHED_RECOMP_BASE_DEFINITIONS RENUT_PREFETCH_AHEAD)
endif()
