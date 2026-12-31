#pragma once
// The base writes its two interrupt-level calls in line, for its own kernel's layout. This port's kernel answers them itself (kernel/imports.cpp).
#define tiny___imp__KeRaiseIrqlToDpcLevel __imp__KeRaiseIrqlToDpcLevel
#define tiny___imp__KfLowerIrql __imp__KfLowerIrql
