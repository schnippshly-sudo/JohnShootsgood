#pragma once

#include <universal/q_shared.h>
#include <database/db_t4_oat_adapter.h>

inline int CG_SoundAliasConfigString(int index)
{
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsIW4CampaignSession() && index >= 0 && index < CS_IW4_SOUNDALIAS_INDEX_COUNT)
        return CS_IW4SoundAliasConfigString(index);
#endif
    return CS_SOUNDALIASES + index;
}
