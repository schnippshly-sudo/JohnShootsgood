#ifndef KISAK_MP
#error This file is MultiPlayer only
#endif

#include <universal/q_shared.h>
#include "../game/sentient.h"
#include "actor_runtime/game_mp/actor_mp.h"
#include "actor_runtime/game/enthandle.h"
#include "g_main_mp.h"
#include <database/db_t4_oat_adapter.h>

namespace
{
    sentient_s s_mpSentients[MAX_SENTIENTS];
    EntHandleList s_sentientHandleLists[MAX_SENTIENTS];
}

void __cdecl G_InitSentients()
{
    memset(s_mpSentients, 0, sizeof(s_mpSentients));
    level.sentients = s_mpSentients;
}

sentient_s *__cdecl Sentient_Alloc()
{
    iassert(level.sentients != nullptr);

    const int sentientCapacity = DB_IsT4CoopSession() ? T4_COOP_MAX_SENTIENTS : MAX_SENTIENTS;
    for (int i = 0; i < sentientCapacity; ++i)
    {
        sentient_s *sentient = &level.sentients[i];
        if (!sentient->inuse)
        {
            memset(sentient, 0, sizeof(*sentient));
            sentient->inuse = true;
            return sentient;
        }
    }

    Com_DPrintf(CON_CHANNEL_SERVER, "Sentient allocation failed\n");
    return nullptr;
}

void __cdecl Sentient_Free(sentient_s *sentient)
{
    iassert(sentient != nullptr);
    iassert(level.sentients != nullptr);
    iassert(sentient >= level.sentients && sentient < level.sentients + MAX_SENTIENTS);
    iassert(&level.sentients[sentient - level.sentients] == sentient);

    if (sentient->scriptOwner.isDefined())
        sentient->scriptOwner.setEnt(nullptr);
    if (sentient->lastAttacker.isDefined())
        sentient->lastAttacker.setEnt(nullptr);
    if (sentient->syncedMeleeEnt.isDefined())
        sentient->syncedMeleeEnt.setEnt(nullptr);
    if (sentient->targetEnt.isDefined())
        sentient->targetEnt.setEnt(nullptr);
    if (sentient->scriptTargetEnt.isDefined())
        sentient->scriptTargetEnt.setEnt(nullptr);

    SentientHandleDissociate(sentient);
    if (sentient->ent && sentient->ent->sentient == sentient)
        sentient->ent->sentient = nullptr;

    memset(sentient, 0xF0, sizeof(*sentient));
    sentient->inuse = false;
}

void SentientHandleDissociate(sentient_s *sentient)
{
    iassert(sentient != nullptr);
    iassert(level.sentients != nullptr);
    iassert(sentient >= level.sentients && sentient < level.sentients + MAX_SENTIENTS);
    EntHandleDissociateInternal(&s_sentientHandleLists[sentient - level.sentients]);
}

sentient_s *SentientHandle::sentient()
{
    iassert(number != 0 && number <= MAX_SENTIENTS);
    sentient_s *result = &level.sentients[number - 1];
    iassert(result->ent != nullptr);
    iassert(result->ent->r.inuse);
    return result;
}

const sentient_s *SentientHandle::sentient() const
{
    iassert(number != 0 && number <= MAX_SENTIENTS);
    const sentient_s *result = &level.sentients[number - 1];
    iassert(result->ent != nullptr);
    iassert(result->ent->r.inuse);
    return result;
}

void SentientHandle::setSentient(sentient_s *sentient)
{
    if (isDefined())
    {
        sentient_s *oldSentient = this->sentient();
        if (oldSentient == sentient)
            return;
        RemoveEntHandleInfo(&s_sentientHandleLists[oldSentient - level.sentients], infoIndex);
        if (!sentient)
        {
            number = 0;
            infoIndex = 0;
            return;
        }
    }
    else if (!sentient)
        return;

    iassert(level.sentients != nullptr);
    iassert(sentient >= level.sentients && sentient < level.sentients + MAX_SENTIENTS);
    infoIndex = static_cast<uint16_t>(AddEntHandleInfo(&s_sentientHandleLists[sentient - level.sentients], this));
    number = static_cast<uint16_t>(sentient - level.sentients + 1);
}

void SentientHandle::Init()
{
    memset(s_sentientHandleLists, 0, sizeof(s_sentientHandleLists));
}

bool SentientHandle::isDefined() const
{
    iassert(!number || number <= MAX_SENTIENTS);
    if (number)
    {
        sentient_s *target = &level.sentients[number - 1];
        iassert(target->ent != nullptr);
        iassert(target->ent->r.inuse);
    }
    return number != 0;
}
