#include "g_actor_prone.h"
#include "actor.h"
#include "../bgame/bg_actor_prone.h"
#include <bgame/bg_local.h>
#include <game_mp/g_main_mp.h>
#include <universal/assertive.h>

void __cdecl G_InitActorProneInfo(actor_s *actor)
{
    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\g_actor_prone.cpp", 65, 0, "%s", "actor") )
        __debugbreak();
    *(unsigned int *)&actor->ProneInfo.bCorpseOrientation = 0;
    actor->ProneInfo.iProneTime = 0;
    actor->ProneInfo.iProneTrans = 0;
    actor->ProneInfo.fBodyHeight = 0.0;
    actor->ProneInfo.fTorsoPitch = 0.0;
    actor->ProneInfo.fWaistPitch = 0.0;
}

void __cdecl G_ActorEnterProne(actor_s *actor, unsigned int transitionTime)
{
    actor_prone_info_s *proneInfo = &actor->ProneInfo;
    if (BG_ActorIsProne(proneInfo, level.time))
    {
        const int currentTransition = proneInfo->iProneTrans;
        if (currentTransition && transitionTime != static_cast<unsigned int>(currentTransition))
        {
            const float fraction = BG_GetActorProneFraction(proneInfo, level.time);
            if (fraction < 1.0f)
            {
                if (!proneInfo->prone)
                    MyAssertHandler(".\\game_mp\\actor_runtime\\game\\g_actor_prone.cpp", 35, 0,
                        "%s", "proneInfo->prone");
                const int elapsedTransition = static_cast<int>(static_cast<float>(transitionTime) * fraction);
                proneInfo->iProneTime = level.time - elapsedTransition;
            }
            proneInfo->iProneTrans = static_cast<int>(transitionTime);
        }
    }
    else
    {
        gentity_s *ent = actor->ent;
        proneInfo->bCorpseOrientation = 0;
        proneInfo->prone = 1;
        proneInfo->iProneTrans = static_cast<int>(transitionTime);
        proneInfo->iProneTime = level.time;
        actor->Physics.prone = 1;
        actor->bProneOK = BG_CheckProneValid(ent->s.number, ent->r.currentOrigin,
            15.0f, 48.0f, ent->r.currentAngles[1], &proneInfo->fTorsoPitch,
            &proneInfo->fWaistPitch, false, true, true, 1, PCT_ACTOR, 50.0f);
    }

    if (!proneInfo->prone || proneInfo->bCorpseOrientation || proneInfo->orientPitch
        || proneInfo->iProneTrans < 0)
        MyAssertHandler(".\\game_mp\\actor_runtime\\game\\g_actor_prone.cpp", 48, 0,
            "%s", "actor prone transition is moving toward prone");
}

void __cdecl G_ActorExitProne(actor_s *actor, unsigned int transitionTime)
{
    actor_prone_info_s *proneInfo = &actor->ProneInfo;
    if (BG_ActorIsProne(proneInfo, level.time))
    {
        const int currentTransition = proneInfo->iProneTrans;
        int transitionStart = level.time;
        if (currentTransition && transitionTime != static_cast<unsigned int>(currentTransition))
        {
            const int elapsedTransition = static_cast<int>(
                static_cast<float>(transitionTime) * BG_GetActorProneFraction(proneInfo, level.time));
            transitionStart = level.time - elapsedTransition;
        }

        proneInfo->iProneTime = transitionStart;
        if (!proneInfo->prone)
            MyAssertHandler(".\\game_mp\\actor_runtime\\game\\g_actor_prone.cpp", 42, 0,
                "%s", "proneInfo->prone");
        proneInfo->iProneTrans = -static_cast<int>(transitionTime);
    }

    if (proneInfo->prone && !proneInfo->bCorpseOrientation && !proneInfo->orientPitch
        && proneInfo->iProneTrans >= 0)
        MyAssertHandler(".\\game_mp\\actor_runtime\\game\\g_actor_prone.cpp", 47, 0,
            "%s", "proneInfo->iProneTrans < 0");
}

