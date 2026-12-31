#pragma once

#ifdef UNLEASHED_RECOMP_BASE_RULES_VERIFY
// A line in stderr.log every ten seconds: how many values were compared so far, and how many were wrong.
void StartBaseRulesCheck();
#else
inline void StartBaseRulesCheck() {}
#endif
