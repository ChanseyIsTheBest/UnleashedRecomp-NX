// The last lines of the generated renut_pch.h: what this port does in its own way.
#pragma once
#include "ppc_config.h"
#include "unleashed_context_check.h"
// Device registers: plain memory here, as in the port's own code (ppc_context.h's PPC_MM_ macros).
#undef REX_MM_LOAD_U8
#undef REX_MM_LOAD_U16
#undef REX_MM_LOAD_U32
#undef REX_MM_LOAD_U64
#undef REX_MM_STORE_U8
#undef REX_MM_STORE_U16
#undef REX_MM_STORE_U32
#undef REX_MM_STORE_U64
#define REX_MM_LOAD_U8(x) (*(volatile u8*)(base + (u32)(x)))
#define REX_MM_LOAD_U16(x) __builtin_bswap16(*(volatile u16*)(base + (u32)(x)))
#define REX_MM_LOAD_U32(x) __builtin_bswap32(*(volatile u32*)(base + (u32)(x)))
#define REX_MM_LOAD_U64(x) __builtin_bswap64(*(volatile u64*)(base + (u32)(x)))
#define REX_MM_STORE_U8(x, y) (*(volatile u8*)(base + (u32)(x)) = (y))
#define REX_MM_STORE_U16(x, y) (*(volatile u16*)(base + (u32)(x)) = __builtin_bswap16(y))
#define REX_MM_STORE_U32(x, y) (*(volatile u32*)(base + (u32)(x)) = __builtin_bswap32(y))
#define REX_MM_STORE_U64(x, y) (*(volatile u64*)(base + (u32)(x)) = __builtin_bswap64(y))
