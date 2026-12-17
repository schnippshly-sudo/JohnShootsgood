#pragma once
#include <cstddef>
#include <xanim/xanim.h>
// This actor-only runtime record keeps the historical 0x5E0-byte Win32
// payload reservation. Its native tree pointer shifts the reserved tail on
// x64; it remains distinct from MP's player corpseInfo_t.
struct actorCorpseInfo_t
{
    XAnimTree_s *tree;
    int entnum;
    int time;
    unsigned char reserved[0x5D0];
    bool falling;
    unsigned char padding[3];
};
static_assert(offsetof(actorCorpseInfo_t, falling) == (sizeof(void *) == 8 ? 0x5E0 : 0x5DC));
static_assert(sizeof(actorCorpseInfo_t) == (sizeof(void *) == 8 ? 0x5E8 : 0x5E0));
