#include "actor_negotiation.h"
#include "actor_navigation.h"
#include "actor_orientation.h"
#include <script/scr_stringlist.h>
#include "actor_animapi.h"
#include "../game_mp/actor_mp.h"
#include <game_mp/g_main_mp.h>
#include "actor_state.h"
#include <database/db_t4_oat_adapter.h>

namespace
{
    unsigned int s_t4NegotiationStartLogCount = 0;
}

bool __fastcall Actor_Negotiation_Start(actor_s *pSelf, ai_state_t ePrevState)
{
    if ( !Path_HasNegotiationNode(&pSelf->Path) )
        return 0;
    Actor_SetOrientMode(pSelf, AI_ORIENT_DONT_CHANGE);
    pSelf->eTraverseMode = AI_TRAVERSE_NOGRAVITY;
    pSelf->prevMoveDir[0] = 0.0f;
    pSelf->prevMoveDir[1] = 0.0f;
    return 1;
}

actor_think_result_t __fastcall Actor_Negotiation_Think(actor_s *pSelf)
{
    const char *v1; // eax
    const char *v2; // eax
    const char *v3; // eax
    ai_animmode_t eAnimMode; // [esp+34h] [ebp-4h]

    PROF_SCOPED("negotiationthink");

    eAnimMode = AI_ANIM_USE_BOTH_DELTAS_NOGRAVITY;
    if ( pSelf->eTraverseMode == AI_TRAVERSE_GRAVITY )
    {
        eAnimMode = AI_ANIM_USE_BOTH_DELTAS;
    }
    else if ( pSelf->eTraverseMode == AI_TRAVERSE_NOCLIP )
    {
        eAnimMode = AI_ANIM_USE_BOTH_DELTAS_NOCLIP;
    }
    else if ( pSelf->eTraverseMode != AI_TRAVERSE_NOGRAVITY )
    {
        v1 = va("pSelf->eTraverseMode is unhandled %i", pSelf->eTraverseMode);
        if ( !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_negotiation.cpp", 55, 0, v1) )
            __debugbreak();
    }
    if ( !pSelf->AnimScriptSpecific.func )
    {
        v2 = SL_ConvertToString(pSelf->AnimScriptSpecific.name, SCRIPTINSTANCE_SERVER);
        v3 = va("Invalid negotiation script %s", v2);
        if ( !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_negotiation.cpp",
                        58,
                        0,
                        "%s\n\t%s",
                        "pSelf->AnimScriptSpecific.func",
                        v3) )
            __debugbreak();
    }
    if ((Dvar_GetInt("developer") != 0) && s_t4NegotiationStartLogCount < 32)
    {
        ++s_t4NegotiationStartLogCount;
        Com_Printf(CON_CHANNEL_SERVER,
            "T4 actor negotiation start: entity %d script '%s' handle %d pathLen %d negotiationNode %d origin [%.1f %.1f %.1f].\n",
            pSelf->ent ? pSelf->ent->s.number : -1,
            SL_ConvertToString(pSelf->AnimScriptSpecific.name, SCRIPTINSTANCE_SERVER),
            pSelf->AnimScriptSpecific.func, pSelf->Path.wPathLen, pSelf->Path.wNegotiationStartNode,
            pSelf->ent ? pSelf->ent->r.currentOrigin[0] : 0.0f,
            pSelf->ent ? pSelf->ent->r.currentOrigin[1] : 0.0f,
            pSelf->ent ? pSelf->ent->r.currentOrigin[2] : 0.0f);
    }
    Actor_AnimSpecific(pSelf, &pSelf->AnimScriptSpecific, eAnimMode, 1);
    pSelf->pushable = 0;
    if ( Actor_IsAnimScriptAlive(pSelf) )
    {
        pSelf->pszDebugInfo = "negotiation";
        Actor_PreThink(pSelf);
        float originBefore[3];
        Vec3Copy(pSelf->ent->r.currentOrigin, originBefore);
        float rootRotation[2]{};
        float rootDelta[3]{};
        Actor_GetAnimDeltas(pSelf, rootRotation, rootDelta);
        Actor_UpdateOriginAndAngles(pSelf);
        if (DB_IsT4CoopSession() && pSelf->ent->s.number < MAX_GENTITIES)
        {
            static int lastTraceTime[MAX_GENTITIES]{};
            static unsigned int traceCount[MAX_GENTITIES]{};
            const unsigned int entnum = pSelf->ent->s.number;
            if ((Dvar_GetInt("developer") != 0) && traceCount[entnum] < 8
                && level.time - lastTraceTime[entnum] >= 1000)
            {
                ++traceCount[entnum];
                lastTraceTime[entnum] = level.time;
                Com_Printf(CON_CHANNEL_SERVER,
                    "T4 zombie negotiation motion: entity %u script '%s' path %d neg %d traverse %d animMode %d scriptAlive %d yaw %.1f desired %.1f orient %d/%d root [%.3f %.3f %.3f] moved [%.3f %.3f %.3f] origin [%.1f %.1f %.1f].\n",
                    entnum, SL_ConvertToString(pSelf->AnimScriptSpecific.name, SCRIPTINSTANCE_SERVER),
                    pSelf->Path.wPathLen, pSelf->Path.wNegotiationStartNode, pSelf->eTraverseMode,
                    pSelf->eAnimMode, Actor_IsAnimScriptAlive(pSelf),
                    pSelf->ent->r.currentAngles[1], pSelf->fDesiredBodyYaw,
                    pSelf->CodeOrient.eMode, pSelf->ScriptOrient.eMode,
                    rootDelta[0], rootDelta[1], rootDelta[2],
                    pSelf->ent->r.currentOrigin[0] - originBefore[0],
                    pSelf->ent->r.currentOrigin[1] - originBefore[1],
                    pSelf->ent->r.currentOrigin[2] - originBefore[2],
                    pSelf->ent->r.currentOrigin[0], pSelf->ent->r.currentOrigin[1],
                    pSelf->ent->r.currentOrigin[2]);
            }
        }
        // BO1's Zombies branch deliberately omits BG_Dog_UpdateAnimationState
        // here; that dog animation bridge does not drive zombie animscripts.
        return ACTOR_THINK_DONE;
    }
    else
    {
        if ( Path_HasNegotiationNode(&pSelf->Path) )
        {
            if ( pSelf->Path.wNegotiationStartNode >= pSelf->Path.wPathLen
                && !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_negotiation.cpp",
                            68,
                            0,
                            "%s",
                            "pSelf->Path.wNegotiationStartNode < pSelf->Path.wPathLen") )
            {
                __debugbreak();
            }
            if ( pSelf->Path.pts[pSelf->Path.wNegotiationStartNode - 1].iNodeNum < 0
                && !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_negotiation.cpp",
                            69,
                            0,
                            "%s",
                            "pSelf->Path.pts[pSelf->Path.wNegotiationStartNode - 1].iNodeNum >= 0") )
            {
                __debugbreak();
            }
            pSelf->sentient->pNearestNode = Path_ConvertIndexToNode(
                pSelf->Path.pts[pSelf->Path.wNegotiationStartNode - 1].iNodeNum);
            pSelf->sentient->bNearestNodeBad = 0;
            pSelf->sentient->bNearestNodeValid = 1;
        }
        pSelf->Physics.vWishDelta[0] = 0.0f;
        pSelf->Physics.vWishDelta[1] = 0.0f;
        pSelf->Physics.vWishDelta[2] = 0.0f;
        pSelf->Physics.vVelocity[0] = 0.0f;
        pSelf->Physics.vVelocity[1] = 0.0f;
        pSelf->Physics.vVelocity[2] = 0.0f;
        YawVectors2D(pSelf->fDesiredBodyYaw, pSelf->prevMoveDir, 0);
        Actor_RecalcPath(pSelf);
        Actor_PopState(pSelf);
        return ACTOR_THINK_REPEAT;
    }
}

