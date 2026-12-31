#pragma once
#define REXCPU_DEBUG(...) ((void)0)
#define REXCPU_INFO(...) ((void)0)
#define REXCPU_WARN(...) ((void)0)
#define REXCPU_ERROR(...) ((void)0)
#include <cstdio>
#include <cstdlib>
#define REX_FATAL(...) (std::fputs(__VA_ARGS__ "\n", stderr), std::abort())
