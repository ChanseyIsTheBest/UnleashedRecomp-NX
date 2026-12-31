// The register block has to be laid out alike in every file of the program, whichever macros it was compiled with.
#pragma once
#include <cstddef>
#include <rex/ppc/context.h>
#define UNLEASHED_CTX_R1 16
#define UNLEASHED_CTX_F1 344
#define UNLEASHED_CTX_V1 608
#define UNLEASHED_CTX_TRAIL 2640
#define UNLEASHED_CTX_SIZE 2688
static_assert(offsetof(PPCContext, r1) == UNLEASHED_CTX_R1 && offsetof(PPCContext, f1) == UNLEASHED_CTX_F1 &&
    offsetof(PPCContext, v1) == UNLEASHED_CTX_V1 && offsetof(PPCContext, trail) == UNLEASHED_CTX_TRAIL &&
    sizeof(PPCContext) == UNLEASHED_CTX_SIZE, "PPCContext differs between the game's files and the port's");
