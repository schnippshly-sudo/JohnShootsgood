#pragma once

#include <cstddef>

// FX archive mirrors must retain their original Win32 byte layout on every
// target, while metadata can use the host pointer width. Keep these local to
// the FX archive contract instead of importing another tree's ABI umbrella.
#define FX_ONDISK_SIZE(Type, expected) \
    static_assert(sizeof(Type) == (expected), #Type " FX archive size drift")
#define FX_ONDISK_OFFSET(Type, field, expected) \
    static_assert(offsetof(Type, field) == (expected), #Type "." #field " FX archive offset drift")
#define FX_RUNTIME_SIZE(Type, expected32, expected64) \
    static_assert(sizeof(Type) == (sizeof(void *) == 8 ? (expected64) : (expected32)), #Type " FX runtime size drift")
#define FX_RUNTIME_OFFSET(Type, field, expected32, expected64) \
    static_assert(offsetof(Type, field) == (sizeof(void *) == 8 ? (expected64) : (expected32)), #Type "." #field " FX runtime offset drift")
