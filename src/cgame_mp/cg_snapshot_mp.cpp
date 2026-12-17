#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include <win32/win_local.h>
#include "cg_local_mp.h"
#include "cg_public_mp.h"

#include <client_mp/client_mp.h>

#include <physics/phys_local.h>
#include <cgame/cg_phys_obj_id.h>
#include <ragdoll/ragdoll.h>
#include <gfx_d3d/r_dpvs.h>
#include <gfx_d3d/r_model.h>
#include <EffectsCore/fx_system.h>
#include <aim_assist/aim_assist.h>
#include <universal/profile.h>
#include <database/db_t4_oat_adapter.h>

void __cdecl CG_ShutdownEntity(int localClientNum, centity_s *cent)
{
    if (cent->pose.isRagdoll || Com_IsRagdollTrajectory(&cent->currentState.pos))
    {
        cent->pose.isRagdoll = 0;
        if (cent->pose.ragdollHandle)
        {
            Ragdoll_Remove(cent->pose.ragdollHandle);
            cent->pose.ragdollHandle = 0;
        }
        if (cent->pose.killcamRagdollHandle)
        {
            Ragdoll_Remove(cent->pose.killcamRagdollHandle);
            cent->pose.killcamRagdollHandle = 0;
        }
        cent->currentState.pos.trType = TR_STATIONARY;
        cent->currentState.apos.trType = TR_STATIONARY;
    }
    if (cent->pose.physObjId && cent->pose.physObjId != -1 || cent->currentState.pos.trType == TR_PHYSICS)
    {
        if (cent->pose.physObjId != -1 && cent->pose.physObjId)
        {
            if (CG_IsEntityLinked(localClientNum, cent->nextState.number))
                CG_UnlinkEntity(localClientNum, cent->nextState.number);
            Sys_EnterCriticalSection(CRITSECT_PHYSICS);
            dxBody *physObjId = CG_CPosePhysObjId_TakeBody(localClientNum, cent);
            Sys_LeaveCriticalSection(CRITSECT_PHYSICS);
            if (physObjId)
                Phys_ObjDestroy(PHYS_WORLD_FX, physObjId);
        }
        cent->currentState.pos.trType = TR_STATIONARY;
        cent->currentState.apos.trType = TR_STATIONARY;
        cent->pose.physObjId = 0;
    }
    if (BG_IsT4ActorEntityType(cent->pose.eType))
        CG_SafeDObjFree(localClientNum, cent->nextState.number);
}

static void CG_LogCampaignViewmodelResolution(
    int localClientNum, const char *stage, int modelIndex, const char *requestedName, const XModel *model)
{
    static bool logged[MAX_LOCAL_CLIENTS]{};
    static int lastModelIndex[MAX_LOCAL_CLIENTS]{};
    static const XModel *lastModel[MAX_LOCAL_CLIENTS]{};
    static char lastRequestedName[MAX_LOCAL_CLIENTS][128]{};

    const bool iw3Diagnostics = DB_IsIW3CampaignSession() && Dvar_GetBool("iw3_campaignIntroDiagnostics");
    const bool iw4Diagnostics = DB_IsIW4CampaignSession() && Dvar_GetBool("iw4_campaignPlayerDiagnostics");
    if (!iw3Diagnostics && !iw4Diagnostics)
        return;
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);

    const char *safeRequestedName = requestedName ? requestedName : "";
    if (logged[localClientNum] && lastModelIndex[localClientNum] == modelIndex
        && lastModel[localClientNum] == model
        && !strcmp(lastRequestedName[localClientNum], safeRequestedName))
    {
        return;
    }

    logged[localClientNum] = true;
    lastModelIndex[localClientNum] = modelIndex;
    lastModel[localClientNum] = model;
    I_strncpyz(lastRequestedName[localClientNum], safeRequestedName, sizeof(lastRequestedName[localClientNum]));
    Com_Printf(CON_CHANNEL_CLIENT,
        "IW3 campaign client viewmodel resolution: localClient=%d stage=%s index=%d config='%s' model=%p name='%s' bones=%u roots=%u.\n",
        localClientNum, stage, modelIndex, safeRequestedName, model,
        model && model->name ? model->name : "<null>",
        model ? model->numBones : 0, model ? model->numRootBones : 0);
}

void __cdecl CG_SetInitialSnapshot(int localClientNum, snapshot_s *snap)
{
    float clientViewAxis[3][3]; // [esp+10h] [ebp-34h] BYREF
    float clientViewOrigin[3]; // [esp+34h] [ebp-10h] BYREF
    int i; // [esp+40h] [ebp-4h]
    cg_s *cgameGlob;

    R_InitSceneData(localClientNum);
    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    CG_SetNextSnap(localClientNum, 0);
    iassert(!cgameGlob->nextSnap);
    cgameGlob->snap = snap;
    cgameGlob->nextSnap = snap;
    cgameGlob->time = snap->serverTime;
    cgameGlob->bgs.time = cgameGlob->time;
    cgameGlob->oldTime = cgameGlob->time;
    clientViewOrigin[0] = snap->ps.origin[0];
    clientViewOrigin[1] = snap->ps.origin[1];
    clientViewOrigin[2] = snap->ps.origin[2];
    clientViewOrigin[2] = clientViewOrigin[2] + snap->ps.viewHeightCurrent;
    AnglesToAxis(snap->ps.viewangles, clientViewAxis);
    if (localClientNum == 0)
        SND_SetListener(localClientNum, snap->ps.clientNum, clientViewOrigin, clientViewAxis);
    for (i = 0; i < MAX_GENTITIES; ++i)
    {
        iassert(!CG_GetEntity(localClientNum, i)->nextValid);
    }
    SND_FadeAllSounds(1.0, 0);
    CG_Respawn(localClientNum);
    // Smoke-grenade effects live in the shared single-client FX system. The
    // primary CGame rebuilds them from the authoritative snapshot; replaying
    // the same snapshot through the bot CGame rewinds that shared effect pool.
    if (localClientNum == 0)
        CG_RestartSmokeGrenades(localClientNum);
    CG_ClearEntityCollWorld(localClientNum);
    // The initial viewmodel hands come from this player's gamestate. Register
    // them before CG_InitView advances the first weapon animation; the second
    // CGame may have registered weapon metadata before it knew its hand model.
    XModel *handModel = nullptr;
    if (snap->ps.viewmodelIndex > 0)
    {
        const char *viewmodelName = CL_GetConfigString(localClientNum, snap->ps.viewmodelIndex + CS_MODELS);
        // During the first snapshot the server may still be sending the
        // connecting client's transient playerstate, before ClientBegin has
        // installed its authored viewmodel configstring. CG_SetNextSnap will
        // apply the hand model once that configstring is present.
        if (viewmodelName && *viewmodelName)
            handModel = R_RegisterModel(viewmodelName);
    }
    CG_LogCampaignViewmodelResolution(localClientNum, "initial-snapshot", snap->ps.viewmodelIndex,
        snap->ps.viewmodelIndex > 0 ? CL_GetConfigString(localClientNum, snap->ps.viewmodelIndex + CS_MODELS) : "",
        handModel);

    // CoD4 campaign weapon definitions can omit handXModel: the player hands
    // arrive through the server's viewmodel configstring instead. When the bot
    // CGame receives its initial snapshot before that configstring is usable,
    // reuse the already registered shared hands asset from Player 1, then build
    // a distinct weapon DObj in this local client's weapon-info row.
    if (!handModel && localClientNum > 0 && CL_IsCampaignBotViewActive(localClientNum))
    {
        for (int weaponIndex = 1; weaponIndex < BG_GetNumWeapons(); ++weaponIndex)
        {
            handModel = CG_GetLocalClientWeaponInfo(0, weaponIndex)->handModel;
            if (handModel)
                break;
        }
    }
    if (handModel)
        CG_UpdateHandViewmodels(localClientNum, handModel);
    CG_UpdateWeaponViewmodels(localClientNum);
    CG_InitView(localClientNum);
    cgameGlob->nextSnap = 0;
}

void __cdecl CG_ExtractTransPlayerState(const playerState_s *ps, transPlayerState_t *transPs)
{
    transPs->damageEvent = ps->damageEvent;
    transPs->eventSequence = ps->eventSequence;
    transPs->events[0] = ps->events[0];
    transPs->events[1] = ps->events[1];
    transPs->events[2] = ps->events[2];
    transPs->events[3] = ps->events[3];
}

void __cdecl CG_SetNextSnap(int localClientNum, snapshot_s *snap)
{
    const char *v4; // eax
    XModel *v5; // eax
    int v6; // eax
    char *name; // [esp-4h] [ebp-22Ch]
    team_t team; // [esp+58h] [ebp-1D0h]
    float *predictedError; // [esp+5Ch] [ebp-1CCh]
    float *v10; // [esp+60h] [ebp-1C8h]
    transPlayerState_t transPs; // [esp+64h] [ebp-1C4h] BYREF
    const char *tagName; // [esp+7Ch] [ebp-1ACh]
    uint32_t centInPrevSnapshot[(MAX_GENTITIES + 31) / 32];
    cg_s *cgameGlob; // [esp+100h] [ebp-128h]
    centity_s *cent; // [esp+104h] [ebp-124h]
    const char *modelName; // [esp+108h] [ebp-120h]
    entityState_s *v17; // [esp+10Ch] [ebp-11Ch]
    clientState_s *clientState; // [esp+110h] [ebp-118h]
    clientInfo_t *ci; // [esp+114h] [ebp-114h]
    int clientIndex[64]; // [esp+118h] [ebp-110h] BYREF
    int num; // [esp+21Ch] [ebp-Ch]
    int entnum; // [esp+220h] [ebp-8h]
    int i; // [esp+224h] [ebp-4h]

    memset((uint8_t *)centInPrevSnapshot, 0, sizeof(centInPrevSnapshot));
    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    if (cgameGlob->nextSnap)
    {
        for (num = 0; num < cgameGlob->nextSnap->numEntities; ++num)
        {
            v17 = &cgameGlob->nextSnap->entities[num];
            entnum = v17->number;
            cent = CG_GetEntity(localClientNum, entnum);
            iassert(cent->nextValid);
            cent->nextValid = 0;
            centInPrevSnapshot[entnum >> 5] |= 0x80000000 >> (entnum & 0x1F);
        }
        entnum = cgameGlob->nextSnap->ps.clientNum;
        cent = CG_GetEntity(localClientNum, entnum);
        if (cent->nextValid)
        {
            cent->nextValid = 0;
            centInPrevSnapshot[entnum >> 5] |= 0x80000000 >> (entnum & 0x1F);
        }
    }
    cgameGlob->nextSnap = snap;
    if (snap)
    {
        iassert(cgameGlob->snap);
        CG_UpdateViewOffset(localClientNum);
        CG_SetFrameInterpolation(localClientNum);
        CG_ExecuteNewServerCommands(localClientNum, snap->serverCommandSequence);
        CG_CheckOpenWaitingScriptMenu(localClientNum);
        memset((uint8_t *)clientIndex, 0, sizeof(clientIndex));
        for (num = 0; num < snap->numClients; ++num)
        {
            clientState = &snap->clients[num];
            iassert(!clientIndex[clientState->clientIndex]);
            clientIndex[clientState->clientIndex] = 1;
            bcassert(clientState->clientIndex, MAX_CLIENTS);
            ci = &cgameGlob->bgs.clientinfo[clientState->clientIndex];
            if (ci->infoValid)
                team = ci->team;
            else
                team = clientState->team;
            ci->oldteam = team;
            ci->infoValid = 1;
            ci->nextValid = 1;
            ci->clientNum = clientState->clientIndex;
            ci->team = clientState->team;
            ci->rank = clientState->rank;
            ci->prestige = clientState->prestige;
            ci->perks = clientState->perks;
            ci->attachedVehEntNum = clientState->attachedVehEntNum;
            ci->attachedVehSlotIndex = clientState->attachedVehSlotIndex;
            if (strcmp(ci->name, clientState->name))
            {
                if (ci->name[0])
                {
                    name = clientState->name;
                    CG_GameMessage(localClientNum, va("%s^7 %s %s", ci->name, UI_SafeTranslateString("CGAME_PLAYERRENAMES"), name));
                }
                I_strncpyz(ci->name, clientState->name, 16);
            }
            modelName = CL_GetConfigString(localClientNum, clientState->modelindex + CS_MODELS);
            if (strcmp(ci->model, modelName))
            {
                I_strncpyz(ci->model, (char *)modelName, 64);
                ci->dobjDirty = 1;
            }
            for (i = 0; i < 6; ++i)
            {
                modelName = CL_GetConfigString(localClientNum, clientState->attachModelIndex[i] + CS_MODELS);
                if (strcmp(ci->attachModelNames[i], modelName))
                {
                    I_strncpyz(ci->attachModelNames[i], (char *)modelName, 64);
                    ci->dobjDirty = 1;
                }
                tagName = CL_GetConfigString(localClientNum, clientState->attachTagIndex[i] + CS_TAGS);
                if (strcmp(ci->attachTagNames[i], tagName))
                {
                    I_strncpyz(ci->attachTagNames[i], (char *)tagName, 64);
                    ci->dobjDirty = 1;
                }
            }
        }
        cgameGlob->identifyClientNum = snap->ps.stats[STAT_IDENT_CLIENT_NUM];
        entnum = snap->ps.clientNum;
        cgameGlob->playerTeleported = 0;
        if ((snap->ps.otherFlags & 6) != 0)
        {
            cent = CG_GetEntity(localClientNum, entnum);
            cent->nextState.number = (uint16_t)entnum;
            BG_PlayerStateToEntityState(&snap->ps, &cent->nextState, 0, 0);
            cent->nextValid = 1;
            if (!cgameGlob->mapRestart
                && snap->ps.stats[STAT_SPAWN_COUNT] == cgameGlob->snap->ps.stats[STAT_SPAWN_COUNT]
                && entnum == cgameGlob->snap->ps.clientNum)
            {
                if ((centInPrevSnapshot[entnum >> 5] & (0x80000000 >> (entnum & 0x1F))) != 0 && !cgameGlob->playerTeleported)
                {
                    if (((cent->nextState.lerp.eFlags ^ cent->currentState.eFlags) & 2) != 0)
                    {
                        memcpy((uint8_t *)&cgameGlob->snap->ps, (uint8_t *)&snap->ps, sizeof(cgameGlob->snap->ps));
                        CG_ResetEntity(localClientNum, cent, 0);
                        predictedError = cgameGlob->predictedError;
                        cgameGlob->predictedError[0] = 0.0;
                        predictedError[1] = 0.0;
                        predictedError[2] = 0.0;
                    }
                }
                else
                {
                    memcpy((uint8_t *)&cgameGlob->snap->ps, (uint8_t *)&snap->ps, sizeof(cgameGlob->snap->ps));
                    CG_ResetEntity(localClientNum, cent, 1);
                    v10 = cgameGlob->predictedError;
                    cgameGlob->predictedError[0] = 0.0;
                    v10[1] = 0.0;
                    v10[2] = 0.0;
                }
            }
            else
            {
                cgameGlob->playerTeleported = 1;
                centInPrevSnapshot[cgameGlob->snap->ps.clientNum >> 5] &= ~(0x80000000 >> (cgameGlob->snap->ps.clientNum & 0x1F));
                memcpy((uint8_t *)&cgameGlob->snap->ps, (uint8_t *)&snap->ps, sizeof(cgameGlob->snap->ps));
                CG_ResetEntity(localClientNum, cent, 1);
                CG_Respawn(localClientNum);
            }
        }
        else if (snap->ps.pm_type == PM_SPECTATOR)
        {
            cent = CG_GetEntity(localClientNum, entnum);
            centInPrevSnapshot[cgameGlob->snap->ps.clientNum >> 5] &= ~(0x80000000 >> (cgameGlob->snap->ps.clientNum & 0x1F));
            CG_ResetEntity(localClientNum, cent, 1);
        }
        else if (cgameGlob->mapRestart
            || snap->ps.stats[STAT_SPAWN_COUNT] != cgameGlob->snap->ps.stats[STAT_SPAWN_COUNT]
            || entnum != cgameGlob->snap->ps.clientNum)
        {
            memcpy((uint8_t *)&cgameGlob->snap->ps, (uint8_t *)&snap->ps, sizeof(cgameGlob->snap->ps));
            CG_Respawn(localClientNum);
        }
        for (num = 0; num < snap->numEntities; ++num)
        {
            v17 = &snap->entities[num];
            entnum = v17->number;
            cent = CG_GetEntity(localClientNum, entnum);
            memcpy(&cent->nextState, v17, sizeof(cent->nextState));
            if (cent->nextValid)
            {
                v4 = va(
                    "entnum %d num %d numEntities %d clientNum %d flags 0x%x",
                    entnum,
                    num,
                    snap->numEntities,
                    snap->ps.clientNum,
                    snap->ps.pm_flags);
                MyAssertHandler(".\\cgame_mp\\cg_snapshot_mp.cpp", 619, 0, "%s\n\t%s", "!cent->nextValid", v4);
            }
            cent->nextValid = 1;
            if ((centInPrevSnapshot[entnum >> 5] & (0x80000000 >> (entnum & 0x1F))) != 0)
            {
                if (((v17->lerp.eFlags ^ cent->currentState.eFlags) & 2) != 0)
                    CG_ResetEntity(localClientNum, cent, 0);
            }
            else
            {
                CG_ResetEntity(localClientNum, cent, 1);
            }
            const char *abramsModelName = cent->nextState.eType == ET_VEHICLE
                ? CL_GetConfigString(localClientNum, cent->nextState.un2.hintString + CS_MODELS)
                : nullptr;
            if (abramsModelName && !I_stricmp(abramsModelName, "vehicle_m1a1_abrams")
                && Dvar_GetBool("iw3_campaign_splitScreenDiagnostics"))
            {
                static int lastAbramsSnapshotLog[MAX_LOCAL_CLIENTS] = { -1, -1, -1, -1 };
                const int now = Sys_Milliseconds();
                if (now - lastAbramsSnapshotLog[localClientNum] >= 1000)
                {
                    lastAbramsSnapshotLog[localClientNum] = now;
                    Com_Printf(CON_CHANNEL_CLIENT,
                        "IW3 split Abrams CGame transition: ent=%d localClient=%d message=%d serverTime=%d cgameTime=%d lerp=%.4f current=[%d %d %.2f %.2f %.2f; %.2f %.2f %.2f] next=[%d %d %.2f %.2f %.2f; %.2f %.2f %.2f] currentAngles=[%.2f %.2f %.2f] nextAngles=[%.2f %.2f %.2f] vehicle=[%.2f %.2f %.2f %.2f].\n",
                        entnum, localClientNum, cgameGlob->latestSnapshotNum, snap->serverTime, cgameGlob->time,
                        cgameGlob->frameInterpolation,
                        cent->currentState.pos.trType, cent->currentState.pos.trTime,
                        cent->currentState.pos.trBase[0], cent->currentState.pos.trBase[1], cent->currentState.pos.trBase[2],
                        cent->currentState.pos.trDelta[0], cent->currentState.pos.trDelta[1], cent->currentState.pos.trDelta[2],
                        cent->nextState.lerp.pos.trType, cent->nextState.lerp.pos.trTime,
                        cent->nextState.lerp.pos.trBase[0], cent->nextState.lerp.pos.trBase[1], cent->nextState.lerp.pos.trBase[2],
                        cent->nextState.lerp.pos.trDelta[0], cent->nextState.lerp.pos.trDelta[1], cent->nextState.lerp.pos.trDelta[2],
                        cent->currentState.apos.trBase[0], cent->currentState.apos.trBase[1], cent->currentState.apos.trBase[2],
                        cent->nextState.lerp.apos.trBase[0], cent->nextState.lerp.apos.trBase[1], cent->nextState.lerp.apos.trBase[2],
                        cent->currentState.u.vehicle.bodyPitch, cent->nextState.lerp.u.vehicle.bodyPitch,
                        cent->currentState.u.vehicle.bodyRoll, cent->nextState.lerp.u.vehicle.bodyRoll);
                }
            }
            centInPrevSnapshot[entnum >> 5] &= ~(0x80000000 >> (entnum & 0x1F));
        }
        for (num = 0; num < cgameGlob->snap->numEntities; ++num)
        {
            v17 = &cgameGlob->snap->entities[num];
            entnum = v17->number;
            if ((centInPrevSnapshot[entnum >> 5] & (0x80000000 >> (entnum & 0x1F))) != 0)
            {
                R_UnlinkEntity(localClientNum, entnum);
                CG_UnlinkEntity(localClientNum, entnum);
                FX_MarkEntDetachAll(localClientNum, entnum);
                cent = CG_GetEntity(localClientNum, entnum);
                CG_ShutdownEntity(localClientNum, cent);
                if (cent->nextState.eType == ET_FX || cent->nextState.eType == ET_LOOP_FX)
                {
                    if (cent->pose.fx.effect)
                    {
                        if (cgameGlob->mapRestart)
                            MyAssertHandler(".\\cgame_mp\\cg_snapshot_mp.cpp", 651, 0, "%s", "!cgameGlob->mapRestart");
                        FX_ThroughWithEffect(localClientNum, cent->pose.fx.effect);
                        cent->pose.fx.effect = 0;
                        cent->pose.fx.triggerTime = 0;
                    }
                    if (cent->pose.fx.triggerTime)
                        MyAssertHandler(
                            ".\\cgame_mp\\cg_snapshot_mp.cpp",
                            656,
                            0,
                            "%s\n\t(cent->pose.fx.triggerTime) = %i",
                            "(cent->pose.fx.triggerTime == 0)",
                            cent->pose.fx.triggerTime);
                }
            }
        }
        for (num = 0; num < snap->numClients; ++num)
        {
            cent = CG_GetEntity(localClientNum, snap->clients[num].clientIndex);
            CG_UpdatePlayerDObj(localClientNum, cent);
        }
        CG_UpdateWeaponViewmodels(localClientNum);
        if (snap->ps.viewmodelIndex > 0)
        {
            modelName = CL_GetConfigString(localClientNum, snap->ps.viewmodelIndex + CS_MODELS);
            if (!modelName || !*modelName)
            {
                if (DB_IsIW3CampaignSession() || DB_IsIW4CampaignSession())
                {
                    // Playerstate may carry the authored viewmodel index in
                    // the first snapshot before its model configstring has
                    // reached this CGame. Keep the current viewmodel and retry
                    // on the next snapshot; registering "" creates a bogus
                    // two-bone root and attaches every weapon to it.
                    CG_LogCampaignViewmodelResolution(localClientNum, "awaiting-configstring",
                        snap->ps.viewmodelIndex, modelName, nullptr);
                }
                else
                {
                    MyAssertHandler(".\\cgame_mp\\cg_snapshot_mp.cpp", 672, 0, "%s", "modelName && modelName[0]");
                    v5 = R_RegisterModel(modelName);
                    CG_UpdateHandViewmodels(localClientNum, v5);
                }
            }
            else
            {
                v5 = R_RegisterModel(modelName);
                CG_LogCampaignViewmodelResolution(localClientNum, "snapshot-update", snap->ps.viewmodelIndex,
                    modelName, v5);
                CG_UpdateHandViewmodels(localClientNum, v5);
            }
        }
        CG_BuildItemList(localClientNum, cgameGlob->nextSnap);
        CG_TransitionKillcam(localClientNum);
        for (num = 0; num < snap->numEntities; ++num)
        {
            cent = CG_GetEntity(localClientNum, snap->entities[num].number);
            if (CL_IsCampaignBotViewActive(localClientNum))
            {
                // Server entity events describe the shared world. Player 1's
                // CGame already consumes and plays them; replaying the same
                // events from the bot snapshot would allocate duplicate FX in
                // the one shared effect system. Spatial camera shakes are
                // local presentation state, so replay just those events in
                // each observer's independent CGame context.
                if (cent->nextState.eType == ET_EVENTS + EV_EARTHQUAKE)
                {
                    CG_CheckEvents(localClientNum, cent);
                }
                else
                {
                    if (cent->previousEventSequence < cent->nextState.eventSequence)
                    {
                        CG_CalcEntityLerpPositions(localClientNum, cent);
                        for (uint32_t eventIndex = cent->previousEventSequence;
                            eventIndex != cent->nextState.eventSequence; ++eventIndex)
                        {
                            const int32_t event = cent->nextState.events[eventIndex & 3];
                            if (event == EV_FIRE_WEAPON_MG42)
                                CG_EntityEventCameraShake(localClientNum, cent, event);
                        }
                    }
                    cent->previousEventSequence = cent->nextState.eventSequence;
                }
            }
            else
            {
                CG_CheckEvents(localClientNum, cent);
            }
        }
        if (cgameGlob->demoType
            || (cgameGlob->nextSnap->ps.otherFlags & 2) != 0
            || cg_nopredict->current.enabled
            || cg_synchronousClients->current.enabled)
        {
            CG_ExtractTransPlayerState(&cgameGlob->snap->ps, &transPs);
            v6 = CG_TransitionPlayerState(localClientNum, &cgameGlob->nextSnap->ps, &transPs);
            cgameGlob->snap->ps.eventSequence = v6;
        }
        cgameGlob->mapRestart = 0;
        for (i = 0; i < 64; ++i)
        {
            ci = &cgameGlob->bgs.clientinfo[i];
            if (!ci->infoValid && Com_GetClientDObj(i, localClientNum))
                MyAssertHandler(".\\cgame_mp\\cg_snapshot_mp.cpp", 706, 0, "%s", "!Com_GetClientDObj( i, localClientNum )");
        }
    }
    else
    {
        if (cgameGlob->snap)
        {
            for (num = 0; num < cgameGlob->snap->numEntities; ++num)
            {
                v17 = &cgameGlob->snap->entities[num];
                entnum = v17->number;
                cent = CG_GetEntity(localClientNum, entnum);
                CG_ShutdownEntity(localClientNum, cent);
                CG_ClearUnion(localClientNum, cent);
            }
            cgameGlob->snap = 0;
        }
        CG_ClearItemList();
    }
}

void __cdecl CG_ResetEntity(int localClientNum, centity_s *cent, int newEntity)
{
    float *v3; // [esp+Ch] [ebp-30h]
    DObj_s *obj; // [esp+1Ch] [ebp-20h]
    DObj_s *obja; // [esp+1Ch] [ebp-20h]
    XAnimTree_s *pXAnimTree; // [esp+24h] [ebp-18h]
    uint32_t corpseIndex; // [esp+2Ch] [ebp-10h]
    clientInfo_t *cia; // [esp+30h] [ebp-Ch]
    clientInfo_t *ci; // [esp+30h] [ebp-Ch]
    int i; // [esp+34h] [ebp-8h]
    clientInfo_t *corpseInfo; // [esp+38h] [ebp-4h]
    cg_s *cgameGlob;
    cgs_t *cgs;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    cent->lightingOrigin[0] = 0.0;
    cent->lightingOrigin[1] = 0.0;
    cent->lightingOrigin[2] = 0.0;
    CG_ShutdownEntity(localClientNum, cent);
    CG_ClearUnion(localClientNum, cent);
    AimAssist_ClearEntityReference(localClientNum, cent->nextState.number);
    qmemcpy(&cent->currentState, &cent->nextState.lerp, sizeof(cent->currentState));
    cent->bTrailMade = 0;
    cent->pose.cullIn = 0;
    if (localClientNum < 0 || localClientNum >= MAX_LOCAL_CLIENTS)
        MyAssertHandler(
            "c:\\trees\\cod3\\src\\cgame_mp\\cg_local_mp.h",
            1071,
            0,
            "%s\n\t(localClientNum) = %i",
            "localClientNum indexes supported CGame storage",
            localClientNum);
    BG_EvaluateTrajectory(&cent->nextState.lerp.pos, cgameGlob->time, cent->pose.origin);
    BG_EvaluateTrajectory(&cent->nextState.lerp.apos, cgameGlob->time, cent->pose.angles);
    if (cent->pose.localClientNum != localClientNum)
        MyAssertHandler(".\\cgame_mp\\cg_snapshot_mp.cpp", 120, 0, "%s", "cent->pose.localClientNum == localClientNum");
    cent->pose.eType = cent->nextState.eType;
    if (cent->pose.eType != cent->nextState.eType)
        MyAssertHandler(".\\cgame_mp\\cg_snapshot_mp.cpp", 123, 0, "%s", "cent->pose.eType == cent->nextState.eType");
    CG_UnlinkEntity(localClientNum, cent->nextState.number);
    switch (cent->nextState.eType)
    {
    case ET_GENERAL:
    case ET_MISSILE:
    case ET_VEHICLE_CORPSE:
        if ((cent->nextState.lerp.eFlags & 0x10000) != 0
            && cgameGlob->time - cent->nextState.lerp.u.missile.launchTime > 200)
        {
            cent->previousEventSequence = cent->nextState.eventSequence;
        }
        else
        {
            cent->previousEventSequence = 0;
        }
        goto LABEL_43;
    case ET_PLAYER:
        for (i = 0; i < 6; ++i)
            cent->pose.player.tag[i] = -2;
        cent->previousEventSequence = cent->nextState.eventSequence;
        bcassert(cent->nextState.clientNum, MAX_CLIENTS);
        cia = &cgameGlob->bgs.clientinfo[cent->nextState.clientNum];
        cia->lerpMoveDir = (float)cent->nextState.lerp.u.player.movementDir;
        cia->lerpLean = cent->nextState.lerp.u.player.leanf;
        cia->playerAngles[0] = cent->pose.angles[0];
        cia->playerAngles[1] = cent->pose.angles[1];
        cia->playerAngles[2] = cent->pose.angles[2];
        cent->pose.angles[0] = 0.0;
        cent->pose.angles[2] = 0.0;
        CG_ResetPlayerEntity(localClientNum, cgameGlob, cent, newEntity);
        obj = Com_GetClientDObj(cent->nextState.number, localClientNum);
        if (obj)
            CG_Player_PreControllers(obj, cent);
        goto LABEL_43;
    case ET_PLAYER_CORPSE:
        corpseIndex = cent->nextState.number - 64;
        bcassert(cent->nextState.clientNum, MAX_CLIENTS);
        ci = &cgameGlob->bgs.clientinfo[cent->nextState.clientNum];
        cgs = CG_GetLocalClientStaticGlobals(localClientNum);
        bcassert(corpseIndex, MAX_CLIENT_CORPSES);
        corpseInfo = &cgs->corpseinfo[corpseIndex];
        pXAnimTree = cgs->corpseinfo[corpseIndex].pXAnimTree;
        if ((cent->nextState.lerp.eFlags & 0x80000) != 0)
        {
            CG_CopyCorpseInfo(corpseInfo, ci);
            cgs->corpseinfo[corpseIndex].pXAnimTree = pXAnimTree;
            XAnimCloneAnimTree(ci->pXAnimTree, pXAnimTree);
            cent->previousEventSequence = 0;
        }
        else
        {
            if (!cgs->corpseinfo[corpseIndex].model[0]
                || cgs->corpseinfo[corpseIndex].clientNum != ci->clientNum)
            {
                CG_CopyCorpseInfo(corpseInfo, ci);
                cgs->corpseinfo[corpseIndex].pXAnimTree = pXAnimTree;
            }
            cent->previousEventSequence = cent->nextState.eventSequence;
        }
        cgs->corpseinfo[corpseIndex].dobjDirty = 1;
        goto LABEL_43;
    case ET_SCRIPTMOVER:
    case ET_PLANE:
        if (newEntity && (DB_IsIW3CampaignSession() || DB_IsT4CampaignSession()) && cent->nextState.eventSequence)
        {
            const uint8_t lastEventIndex = static_cast<uint8_t>((cent->nextState.eventSequence - 1) & 3);
            const uint32_t lastEvent = cent->nextState.events[lastEventIndex];
            const bool initialSoundEvent = lastEvent == EV_SOUND_ALIAS
                || lastEvent == EV_SOUND_ALIAS_AS_MASTER
                || lastEvent == EV_SOUND_ALIAS_NOTIFY
                || lastEvent == EV_SOUND_ALIAS_NOTIFY_AS_MASTER
                || lastEvent == EV_SOUND_ALIAS_ADD_NOTIFY;
            if (initialSoundEvent)
            {
                // A playsound_on_tag helper spawns and plays on its script_origin
                // before the first snapshot. The generic script-mover reset
                // normally marks all initial events consumed, which drops that
                // first campaign voice line before CG_EntityEvent can play it.
                cent->previousEventSequence = cent->nextState.eventSequence - 1;
                if (Dvar_GetBool("iw3_campaignDialogueDiagnostics"))
                {
                    Com_Printf(CON_CHANNEL_CLIENT,
                        "IW3 dialogue initial emitter event preserved: entity=%u event=%u sequence=%u configIndex=%u.\n",
                        cent->nextState.number, lastEvent, cent->nextState.eventSequence,
                        cent->nextState.eventParms[lastEventIndex]);
                    Com_FlushLogFile(true);
                }
            }
            else
            {
                cent->previousEventSequence = cent->nextState.eventSequence;
            }
        }
        else
        {
            cent->previousEventSequence = cent->nextState.eventSequence;
        }
        if (cent->nextState.solid != 0xFFFFFF)
            goto LABEL_43;
        CG_UpdateBModelWorldBounds(localClientNum, cent, 1);
        break;
    case ET_FX:
    case ET_LOOP_FX:
        if (cent->pose.fx.effect)
            MyAssertHandler(".\\cgame_mp\\cg_snapshot_mp.cpp", 204, 0, "%s", "!cent->pose.fx.effect");
        goto LABEL_43;
    case ET_MG42:
        cent->previousEventSequence = cent->nextState.eventSequence;
        cent->pose.turret.tag_aim = -2;
        cent->pose.turret.tag_aim_animated = -2;
        cent->pose.turret.tag_flash = -2;
        cent->pose.turret.tag_barrel = -2;
        obja = Com_GetClientDObj(cent->nextState.number, localClientNum);
        if (obja)
            CG_mg42_PreControllers(obja, cent);
        goto LABEL_43;
    default:
        cent->previousEventSequence = cent->nextState.eventSequence;
    LABEL_43:
        v3 = cg_entityOriginStorage[localClientNum][cent->nextState.number];
        *v3 = 131072.0;
        v3[1] = 131072.0;
        v3[2] = 131072.0;
        break;
    }
}

void __cdecl CG_CopyCorpseInfo(clientInfo_t *corpseInfo, const clientInfo_t *ci)
{
    int attachIndex; // [esp+8h] [ebp-4h]

    memcpy(corpseInfo, ci, sizeof(clientInfo_t));
    for (attachIndex = 0; attachIndex < 6; ++attachIndex)
    {
        if (!I_stricmp(corpseInfo->attachTagNames[attachIndex], "J_Spine4"))
        {
            corpseInfo->attachModelNames[attachIndex][0] = 0;
            corpseInfo->attachTagNames[attachIndex][0] = 0;
        }
    }
}

void __cdecl CG_TransitionKillcam(int localClientNum)
{
    XAnimTree_s *pXAnimTree; // [esp+Ch] [ebp-24h]
    centity_s *cent; // [esp+10h] [ebp-20h]
    uint32_t corpseIndex; // [esp+18h] [ebp-18h]
    int anim; // [esp+20h] [ebp-10h]
    int i; // [esp+24h] [ebp-Ch]
    XAnim_s *anims; // [esp+28h] [ebp-8h]
    cg_s *cgameGlob;
    cgs_t *cgs;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    cgs = CG_GetLocalClientStaticGlobals(localClientNum);

    if (!cgameGlob->inKillCam && cgameGlob->nextSnap->ps.deltaTime)
    {
        cgameGlob->inKillCam = 1;
        CG_SetEquippedOffHand(localClientNum, 0);
        CG_RestartSmokeGrenades(localClientNum);
    }
    if (cgameGlob->inKillCam && !cgameGlob->nextSnap->ps.deltaTime)
    {
        cgameGlob->inKillCam = 0;
        CG_RestartSmokeGrenades(localClientNum);
        for (i = 0; i < cgameGlob->nextSnap->numEntities; ++i)
        {
            cent = CG_GetEntity(localClientNum, cgameGlob->nextSnap->entities[i].number);
            CG_ResetEntity(localClientNum, cent, 1);
            if (cent->nextState.eType == ET_PLAYER_CORPSE)
            {
                corpseIndex = cent->nextState.number - 64;
                bcassert(corpseIndex, MAX_CLIENT_CORPSES);
                pXAnimTree = cgs->corpseinfo[corpseIndex].pXAnimTree;
                anim = cgs->corpseinfo[corpseIndex].legs.animationNumber & 0xFFFFFDFF;
                anims = XAnimGetAnims(pXAnimTree);
                if (anim && !XAnimIsLooped(anims, anim) && !XAnimGetNumChildren(anims, anim))
                    XAnimSetTime(pXAnimTree, anim, 1.0);
            }
        }
    }
}

void __cdecl CG_ProcessSnapshots(int localClientNum)
{
    snapshot_s *snap; // [esp+34h] [ebp-8h]
    snapshot_s *snapa; // [esp+34h] [ebp-8h]
    int n; // [esp+38h] [ebp-4h] BYREF
    cg_s *cgameGlob;

    KISAK_NULLSUB();
    PROF_SCOPED("CG_ProcessSnapshots");

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    CL_GetCurrentSnapshotNumber(localClientNum, &n, &cgameGlob->latestSnapshotTime);
    if (n != cgameGlob->latestSnapshotNum)
    {
        if (n < cgameGlob->latestSnapshotNum)
            Com_Error(ERR_DROP, "G_ProcessSnapshots: n < cgameGlob->latestSnapshotNum");
        cgameGlob->latestSnapshotNum = n;
    }
    cgameGlob->bgs.latestSnapshotTime = cgameGlob->latestSnapshotTime;
    while (!cgameGlob->snap)
    {
        snap = CG_ReadNextSnapshot(localClientNum);
        if (!snap)
            return;
        if ((snap->snapFlags & 2) == 0)
        {
            CG_SetInitialSnapshot(localClientNum, snap);
            CG_SetNextSnap(localClientNum, snap);
            CG_TransitionSnapshot(localClientNum);
            AimAssist_Setup(localClientNum);
            if (!cg_fs_debug->current.integer)
                Dvar_SetInt(cg_fs_debug, 2);
        }
    }
    CG_SetFrameInterpolation(localClientNum);
    while (1)
    {
        while (1)
        {
            if (cgameGlob->nextSnap != cgameGlob->snap && cgameGlob->cubemapShot == CUBEMAPSHOT_NONE)
                goto LABEL_25;
            snapa = CG_ReadNextSnapshot(localClientNum);
            if (!snapa)
                goto LABEL_28;
            iassert(cgameGlob->nextSnap);
            if (((cgameGlob->nextSnap->snapFlags ^ snapa->snapFlags) & 4) == 0)
                break;
            CG_SetInitialSnapshot(localClientNum, snapa);
            CG_SetNextSnap(localClientNum, snapa);
            CG_TransitionSnapshot(localClientNum);
        }
        if (snapa->serverTime - cgameGlob->nextSnap->serverTime < 0)
            Com_Error(ERR_DROP, "CG_ProcessSnapshots: Server time went backwards");
        CG_SetNextSnap(localClientNum, snapa);
    LABEL_25:
        if (cgameGlob->time - cgameGlob->snap->serverTime >= 0 && cgameGlob->time - cgameGlob->nextSnap->serverTime < 0)
            break;
        CG_TransitionSnapshot(localClientNum);
    }
LABEL_28:
    if (CG_ItemListLocalClientNum() != localClientNum)
        CG_BuildItemList(localClientNum, cgameGlob->nextSnap);
    iassert(cgameGlob->snap);
    if (cgameGlob->time - cgameGlob->snap->serverTime < 0)
    {
        cgameGlob->time = cgameGlob->snap->serverTime;
        cgameGlob->bgs.time = cgameGlob->time;
    }
    iassert(cgameGlob->nextSnap);
    iassert(cgameGlob->nextSnap == cgameGlob->snap || cgameGlob->nextSnap->serverTime - cgameGlob->time > 0);
}

void __cdecl CG_TransitionSnapshot(int localClientNum)
{
    centity_s *cent; // [esp+Ch] [ebp-18h]
    centity_s *centa; // [esp+Ch] [ebp-18h]
    XAnimTree_s *pXAnimTree; // [esp+10h] [ebp-14h]
    clientState_s *clientState; // [esp+14h] [ebp-10h]
    clientInfo_t *ci; // [esp+18h] [ebp-Ch]
    int i; // [esp+1Ch] [ebp-8h]
    signed int ia; // [esp+1Ch] [ebp-8h]
    int ib; // [esp+1Ch] [ebp-8h]
    cg_s *cgameGlob;
    static int lastCampaignTransitionLogTime[MAX_LOCAL_CLIENTS] = { -1000, -1000, -1000, -1000 };

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    iassert(cgameGlob->snap);
    iassert(cgameGlob->nextSnap);

    for (i = 0; i < cgameGlob->snap->numClients; ++i)
    {
        clientState = &cgameGlob->snap->clients[i];
        bcassert(clientState->clientIndex, MAX_CLIENTS);
        ci = &cgameGlob->bgs.clientinfo[clientState->clientIndex];
        if (cgameGlob->bgs.clientinfo[clientState->clientIndex].nextValid)
        {
            cgameGlob->bgs.clientinfo[clientState->clientIndex].nextValid = 0;
        }
        else
        {
            pXAnimTree = cgameGlob->bgs.clientinfo[clientState->clientIndex].pXAnimTree;
            memset((uint8_t *)ci, 0, sizeof(clientInfo_t));
            ci->pXAnimTree = pXAnimTree;
            XAnimClearTree(ci->pXAnimTree);
            CG_SafeDObjFree(localClientNum, clientState->clientIndex);
        }
    }
    for (ia = 0; ia < 64; ++ia)
    {
        iassert(!(!cgArray[0].bgs.clientinfo[ia].infoValid && Com_GetClientDObj(ia, localClientNum)));
    }
    cgameGlob->snap = cgameGlob->nextSnap;
    if ((cgameGlob->nextSnap->ps.otherFlags & 6) != 0)
    {
        cent = CG_GetEntity(localClientNum, cgameGlob->nextSnap->ps.clientNum);
        qmemcpy(&cent->currentState, &cent->nextState.lerp, sizeof(cent->currentState));
    }
    for (ib = 0; ib < cgameGlob->nextSnap->numEntities; ++ib)
    {
        centa = CG_GetEntity(localClientNum, cgameGlob->nextSnap->entities[ib].number);
        qmemcpy(&centa->currentState, &centa->nextState.lerp, sizeof(centa->currentState));
    }

    // The campaign bot downlink is decoded independently from client 0. Keep a
    // low-rate trace of the secondary CGame's actual snapshot consumption so
    // transport progress cannot be mistaken for presentation progress.
    if (localClientNum < MAX_LOCAL_CLIENTS && CL_IsCampaignSplitScreenEnabled()
        && Dvar_GetBool("iw3_campaign_splitScreenDiagnostics"))
    {
        const int now = Sys_Milliseconds();
        if (now - lastCampaignTransitionLogTime[localClientNum] >= 1000)
        {
            lastCampaignTransitionLogTime[localClientNum] = now;
            const cgs_t *cgs = CG_GetLocalClientStaticGlobals(localClientNum);
            const playerState_s &ps = cgameGlob->snap->ps;
            const int clipIndex = BG_ClipForWeapon(ps.weapon);
            const int ammoIndex = BG_AmmoForWeapon(ps.weapon);
            Com_Printf(CON_CHANNEL_CLIENT,
                "IW3 split snapshot consumed: localClient=%d processed=%d latest=%d time=%d snap=%d nextSnap=%d snapOrigin=[%.2f %.2f %.2f] predictedOrigin=[%.2f %.2f %.2f] weapon=%d clip=%d reserve=%d.\n",
                localClientNum, cgs->processedSnapshotNum, cgameGlob->latestSnapshotNum,
                cgameGlob->time, cgameGlob->snap->serverTime,
                cgameGlob->nextSnap->serverTime,
                cgameGlob->snap->ps.origin[0], cgameGlob->snap->ps.origin[1],
                cgameGlob->snap->ps.origin[2],
                cgameGlob->predictedPlayerState.origin[0],
                cgameGlob->predictedPlayerState.origin[1],
                cgameGlob->predictedPlayerState.origin[2],
                ps.weapon, ps.ammoclip[clipIndex], ps.ammo[ammoIndex]);
        }
    }
}

snapshot_s *__cdecl CG_ReadNextSnapshot(int localClientNum)
{
    snapshot_s *dest; // [esp+Ch] [ebp-4h]
    cg_s *cgameGlob;
    cgs_t *cgs;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    cgs = CG_GetLocalClientStaticGlobals(localClientNum);

    if (cgameGlob->latestSnapshotNum > cgs->processedSnapshotNum + 1000)
        Com_PrintWarning(
            CON_CHANNEL_CLIENT,
            "WARNING: CG_ReadNextSnapshot: way out of range, %i > %i\n",
            cgameGlob->latestSnapshotNum,
            cgs->processedSnapshotNum);
    while (cgs->processedSnapshotNum < cgameGlob->latestSnapshotNum)
    {
        dest = &cgameGlob->activeSnapshots[cgameGlob->snap == cgameGlob->activeSnapshots];
        if (CL_GetSnapshot(localClientNum, ++cgs->processedSnapshotNum, dest))
        {
            CG_AddLagometerSnapshotInfo(dest);
            return dest;
        }
        CG_AddLagometerSnapshotInfo(0);
    }
    return 0;
}
