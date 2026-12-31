#pragma once
#include <cstddef>
#include <cstdint>
#include <rex/ppc/func.h>
namespace rex {
struct PPCImageInfo {
  uint64_t code_base, code_size, image_base, image_size;
  PPCFuncMapping* func_mappings;
  uint32_t rexcrt_heap;
  struct { bool skip_lr, ctr_as_local, xer_as_local, reserved_as_local, skip_msr, cr_as_local, non_argument_as_local, non_volatile_as_local; } codegen_flags;
};
}
