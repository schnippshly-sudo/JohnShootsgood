#pragma once
#include <qcommon/qcommon.h>
#include "../../../game/enthandle.h"

struct sentient_s;

// MP actor runtime handle to one of level.sentients. This mirrors the
// SentientHandle record used by Kisak SP and BO1; the MP implementation lives
// in game_mp/g_sentient_mp.cpp because this actor runtime needs its own API
// surface while the shared header remains SP-gated.
struct SentientHandle
{
    static void Init();
    void setSentient(sentient_s *sentient);
    bool isDefined() const;
    sentient_s *sentient();
    const sentient_s *sentient() const;
    int entnum() const;
    uint16_t number;
    uint16_t infoIndex;
};

void __cdecl SentientHandleDissociate(sentient_s *sentient);
