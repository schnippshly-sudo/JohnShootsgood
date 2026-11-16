#pragma once
#include <cstddef>
#include <xanim/xanim.h>
// WaW actor-corpses use a 0x5E0-byte slot in actor-specific script data.
// Keep this actor-only view distinct from MP's differently sized player
// corpseInfo_t.
struct actorCorpseInfo_t
{
    XAnimTree_s *tree;
    int entnum;
    int time;
    unsigned char reserved[0x5D0];
    bool falling;
    unsigned char padding[3];
};
static_assert(offsetof(actorCorpseInfo_t, falling) == 0x5DC);
static_assert(sizeof(actorCorpseInfo_t) == 0x5E0);
