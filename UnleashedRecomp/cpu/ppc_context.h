#pragma once

inline thread_local PPCContext* g_ppcContext;

#ifdef UNLEASHED_RECOMP_PREDICTOR
// os/switch_memory_trail.h: every part of the program has to have the context with the trail's pointer in it (ppc_rules/).
static_assert(sizeof(PPCContext::trail) == sizeof(uint32_t*));
#endif

inline PPCContext* GetPPCContext()
{
    return g_ppcContext;
}

inline void SetPPCContext(PPCContext& ctx)
{
    g_ppcContext = &ctx;
}
