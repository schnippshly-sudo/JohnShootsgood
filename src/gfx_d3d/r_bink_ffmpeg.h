#pragma once

#ifdef KISAK_OPENAL
#include <stddef.h>
#include <binklib/bink.h>

RADDEFSTART
HBINK RADEXPLINK KisakBinkOpenMemory(const void *data, size_t size, U32 flags);
RADDEFEND
#endif
