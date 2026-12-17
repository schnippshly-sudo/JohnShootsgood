#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include "cg_local_mp.h"
#include "cg_public_mp.h"
#include <qcommon/cmd.h>
#include <gfx_d3d/r_scene.h>
#include <xanim/dobj.h>
#include <xanim/dobj_utils.h>
#include <xanim/xanim.h>
#include <database/db_t4_oat_adapter.h>


void __cdecl CG_ScoresUp(int32_t localClientNum)
{
    cg_s *cgameGlob;

    if (CG_IsScoreboardDisplayed(localClientNum))
    {
        cgameGlob = CG_GetLocalClientGlobals(localClientNum);
        cgameGlob->showScores = 0;
        cgameGlob->scoresTop = -1;
        cgameGlob->scoreFadeTime = cgameGlob->time;
    }
}

cmd_function_s CG_Viewpos_f_VAR;
cmd_function_s CG_ScoresDown_f_VAR;
cmd_function_s CG_ScoresUp_f_VAR;
cmd_function_s CG_NextWeapon_f_VAR;
cmd_function_s CG_PrevWeapon_f_VAR;
cmd_function_s CG_ActionSlotDown_f_VAR;
cmd_function_s CG_ActionSlotUp_f_VAR;
cmd_function_s CG_ShellShock_f_VAR;
cmd_function_s CG_ShellShock_Load_f_VAR;
cmd_function_s CG_ShellShock_Save_f_VAR;
cmd_function_s CG_QuickMessage_f_VAR;
cmd_function_s CG_VoiceChat_f_VAR;
cmd_function_s CG_TeamVoiceChat_f_VAR;
cmd_function_s CG_FxSetTestPosition_VAR;
cmd_function_s CG_FxTest_VAR;
cmd_function_s CG_RestartSmokeGrenades_f_VAR;
cmd_function_s UpdateGlowTweaks_f_VAR;
cmd_function_s UpdateFilmTweaks_f_VAR;
cmd_function_s mr_VAR;
cmd_function_s kill_VAR;
cmd_function_s give_VAR;
cmd_function_s take_VAR;
cmd_function_s god_VAR;
cmd_function_s demigod_VAR;
cmd_function_s notarget_VAR;
cmd_function_s noclip_VAR;
cmd_function_s ufo_VAR;
cmd_function_s levelshot_VAR;
cmd_function_s setviewpos_VAR;
cmd_function_s jumptonode_VAR;
cmd_function_s stats_VAR;
cmd_function_s say_VAR;
cmd_function_s say_team_VAR;
cmd_function_s team_VAR;
cmd_function_s follow_VAR;
cmd_function_s callvote_VAR;
cmd_function_s vote_VAR;
cmd_function_s follownext_VAR;
cmd_function_s followprev_VAR;
cmd_function_s printentities_VAR;
cmd_function_s muteplayer_VAR;
cmd_function_s unmuteplayer_VAR;
cmd_function_s VisionSetNaked_VAR;
cmd_function_s VisionSetNight_VAR;
cmd_function_s JSG_ClientActorAnimDump_VAR;
cmd_function_s JSG_ClientActorAnimList_VAR;
cmd_function_s JSG_SplitScreenCaptureMark_VAR;
cmd_function_s JSG_SplitScreenCaptureDump_VAR;

void __cdecl CG_PrintCampaignWeaponSnapshot(int localClientNum)
{
    if (!DB_IsIW3CampaignSession() || localClientNum < 0 || localClientNum >= MAX_LOCAL_CLIENTS)
        return;

    const cg_s *cg = CG_GetLocalClientGlobals(localClientNum);
    const clientActive_t *cl = CL_GetLocalClientGlobals(localClientNum);
    if (!cg || !cl || !cg->snap)
    {
        Com_Printf(CON_CHANNEL_CLIENT, "Campaign weapon snapshot: client state unavailable.\n");
        return;
    }

    const playerState_s &snapshotPs = cg->snap->ps;
    const playerState_s &predictedPs = cg->predictedPlayerState;
    const WeaponDef *selectedDef = cg->weaponSelect > 0 && cg->weaponSelect < BG_GetNumWeapons()
        ? BG_GetWeaponDef(cg->weaponSelect) : nullptr;
    Com_Printf(CON_CHANNEL_CLIENT,
        "Campaign client weapon snapshot: map=%s client=%d mapRestart=%d selection=%u/%s selectTime=%d "
        "snapshot=%u predicted=%u lastUsercmdWeapon=%d offhandCmd=%d snapshotState=%d/%d "
        "predictedState=%d/%d viewmodel=%d snapshotFlags=0x%x predictedFlags=0x%x.\n",
        cl->mapname, localClientNum, cg->mapRestart, cg->weaponSelect,
        selectedDef ? selectedDef->szInternalName : "none", cg->weaponSelectTime,
        snapshotPs.weapon, predictedPs.weapon, cl->cgameUserCmdWeapon, cl->cgameUserCmdOffHandIndex,
        snapshotPs.weaponstate, snapshotPs.weaponTime, predictedPs.weaponstate, predictedPs.weaponTime,
        predictedPs.viewmodelIndex, snapshotPs.weapFlags, predictedPs.weapFlags);

    for (uint32_t weaponIndex = 1; weaponIndex < BG_GetNumWeapons() && weaponIndex < 256; ++weaponIndex)
    {
        const bool snapshotOwned = Com_BitCheckAssert(snapshotPs.weapons, weaponIndex, 16);
        const bool predictedOwned = Com_BitCheckAssert(predictedPs.weapons, weaponIndex, 16);
        if (!snapshotOwned && !predictedOwned)
            continue;
        const WeaponDef *def = BG_GetWeaponDef(weaponIndex);
        Com_Printf(CON_CHANNEL_CLIENT,
            "Campaign client owned weapon: index=%u name=%s snapshot=%d predicted=%d "
            "snapshotClip=%d snapshotReserve=%d predictedClip=%d predictedReserve=%d.\n",
            weaponIndex, def && def->szInternalName ? def->szInternalName : "unknown",
            snapshotOwned, predictedOwned,
            def ? snapshotPs.ammoclip[def->iClipIndex] : -1,
            def ? snapshotPs.ammo[def->iAmmoIndex] : -1,
            def ? predictedPs.ammoclip[def->iClipIndex] : -1,
            def ? predictedPs.ammo[def->iAmmoIndex] : -1);
    }
}

static void __cdecl CG_JSGSplitScreenCaptureMark_f()
{
    R_SplitScreenCaptureMarkRecent();
}

static void __cdecl CG_JSGSplitScreenCaptureDump_f()
{
    R_SplitScreenCaptureDumpRecent();
}

static void __cdecl CG_JSGClientActorAnimList_f()
{
    const cg_s *cgameGlob = CG_GetLocalClientGlobals(0);
    if (!cgameGlob->nextSnap)
    {
        Com_Printf(CON_CHANNEL_ANIM, "JSG client actor animation list: no active snapshot.\n");
        return;
    }

    unsigned int actorCount = 0;
    unsigned int corpseCount = 0;
    unsigned int vehicleCount = 0;
    Com_Printf(CON_CHANNEL_ANIM,
        "JSG client actor animation list: snapshot=%d frame=%d ms entities=%d.\n",
        cgameGlob->nextSnap->serverTime, cgameGlob->frametime, cgameGlob->nextSnap->numEntities);
    for (int i = 0; i < cgameGlob->nextSnap->numEntities; ++i)
    {
        const int entnum = cgameGlob->nextSnap->entities[i].number;
        centity_s *cent = CG_GetEntity(0, entnum);
        if (!cent->nextValid)
            continue;

        if (cent->nextState.eType == ET_T4_ACTOR || cent->nextState.eType == ET_T4_ACTOR_CORPSE)
        {
            const DObj_s *obj = Com_GetClientDObj(entnum, 0);
            const DObj_s *serverObj = com_sv_running && com_sv_running->current.enabled
                ? Com_GetServerDObj(entnum) : nullptr;
            const XModel *model = obj && DObjGetNumModels(obj) ? DObjGetModel(obj, 0) : nullptr;
            Com_Printf(CON_CHANNEL_ANIM,
                "JSG client actor entity=%d type=%d actorIndex=%u team=%u origin=(%.1f %.1f %.1f) stateModel=%u model='%s' hidden=%d eFlags=0x%x solid=0x%x clientDObj=%d clientModels=%u clientBones=%u clientTree=%d serverDObj=%d serverModels=%u serverBones=%u.\n",
                entnum, cent->nextState.eType, cent->nextState.lerp.u.actor.actorNum,
                cent->nextState.lerp.u.actor.team,
                cent->pose.origin[0], cent->pose.origin[1], cent->pose.origin[2],
                cent->nextState.index.xmodel, model && model->name ? model->name : "<none>",
                (cent->nextState.lerp.eFlags & 0x20) != 0, cent->nextState.lerp.eFlags,
                cent->nextState.solid, obj != nullptr, obj ? DObjGetNumModels(obj) : 0,
                obj ? DObjNumBones(obj) : 0, obj && DObjGetTree(obj) != nullptr,
                serverObj != nullptr, serverObj ? DObjGetNumModels(serverObj) : 0,
                serverObj ? DObjNumBones(serverObj) : 0);
            if (cent->nextState.eType == ET_T4_ACTOR)
                ++actorCount;
            else
                ++corpseCount;
        }
        else if (cent->nextState.eType == ET_VEHICLE || cent->nextState.eType == ET_HELICOPTER)
        {
            const DObj_s *obj = Com_GetClientDObj(entnum, 0);
            const DObj_s *serverObj = com_sv_running && com_sv_running->current.enabled
                ? Com_GetServerDObj(entnum) : nullptr;
            const XModel *model = obj && DObjGetNumModels(obj) ? DObjGetModel(obj, 0) : nullptr;
            const char *configModel = cent->nextState.eType == ET_VEHICLE
                ? CL_GetConfigString(0, cent->nextState.un2.hintString + CS_MODELS)
                : "<helicopter-model-path>";
            Com_Printf(CON_CHANNEL_ANIM,
                "JSG client vehicle entity=%d type=%d modelConfig=%u model='%s' origin=(%.1f %.1f %.1f) angles=(%.1f %.1f %.1f) hidden=%d eFlags=0x%x solid=0x%x clientDObj=%d clientModels=%u clientBones=%u clientTree=%d serverDObj=%d serverModels=%u serverBones=%u.\n",
                entnum, cent->nextState.eType, cent->nextState.un2.hintString,
                model && model->name ? model->name : configModel,
                cent->pose.origin[0], cent->pose.origin[1], cent->pose.origin[2],
                cent->pose.angles[0], cent->pose.angles[1], cent->pose.angles[2],
                (cent->nextState.lerp.eFlags & 0x20) != 0, cent->nextState.lerp.eFlags,
                cent->nextState.solid, obj != nullptr, obj ? DObjGetNumModels(obj) : 0,
                obj ? DObjNumBones(obj) : 0, obj && DObjGetTree(obj) != nullptr,
                serverObj != nullptr, serverObj ? DObjGetNumModels(serverObj) : 0,
                serverObj ? DObjNumBones(serverObj) : 0);
            ++vehicleCount;
        }
    }
    Com_Printf(CON_CHANNEL_ANIM,
        "JSG client actor animation list end: actors=%u corpses=%u vehicles=%u.\n",
        actorCount, corpseCount, vehicleCount);
}

static void __cdecl CG_JSGClientActorAnimDump_f()
{
    if (Cmd_Argc() != 2)
    {
        Com_Printf(CON_CHANNEL_ANIM, "Usage: jsg_client_actor_anim_dump <entity number>\n");
        return;
    }

    const int entnum = atoi(Cmd_Argv(1));
    if (entnum < 0 || entnum >= MAX_GENTITIES)
    {
        Com_Printf(CON_CHANNEL_ANIM, "JSG client actor animation dump: entity %d is out of range.\n", entnum);
        return;
    }

    const cg_s *cgameGlob = CG_GetLocalClientGlobals(0);
    centity_s *cent = CG_GetEntity(0, entnum);
    if (!cgameGlob->nextSnap || !cent->nextValid
        || (cent->nextState.eType != ET_T4_ACTOR && cent->nextState.eType != ET_T4_ACTOR_CORPSE))
    {
        Com_Printf(CON_CHANNEL_ANIM,
            "JSG client actor animation dump: entity %d is not an active actor/corpse in the current snapshot.\n",
            entnum);
        return;
    }

    const DObj_s *obj = Com_GetClientDObj(entnum, 0);
    if (!obj)
    {
        Com_Printf(CON_CHANNEL_ANIM,
            "JSG client actor animation dump: entity %d has no client DObj (snapshot %d, frame %d ms).\n",
            entnum, cgameGlob->nextSnap->serverTime, cgameGlob->frametime);
        return;
    }

    char animBuffer[4096]{};
    DObjDisplayAnimToBuffer(obj, "JSG client actor animation:\n", animBuffer, sizeof(animBuffer));
    Com_Printf(CON_CHANNEL_ANIM,
        "JSG client actor animation entity=%d type=%d snapshot=%d frame=%d ms origin=(%.1f %.1f %.1f)\n%s",
        entnum, cent->nextState.eType, cgameGlob->nextSnap->serverTime, cgameGlob->frametime,
        cent->pose.origin[0], cent->pose.origin[1], cent->pose.origin[2], animBuffer);
}


void __cdecl CG_InitConsoleCommands()
{
    Cmd_AddCommandInternal("splitcap_mark", CG_JSGSplitScreenCaptureMark_f, &JSG_SplitScreenCaptureMark_VAR);
    Cmd_AddCommandInternal("splitcap_dump", CG_JSGSplitScreenCaptureDump_f, &JSG_SplitScreenCaptureDump_VAR);
    Cmd_AddCommandInternal("viewpos", CG_Viewpos_f, &CG_Viewpos_f_VAR);
    Cmd_AddCommandInternal("+scores", CG_ScoresDown_f, &CG_ScoresDown_f_VAR);
    Cmd_AddCommandInternal("-scores", CG_ScoresUp_f, &CG_ScoresUp_f_VAR);
    Cmd_AddCommandInternal("weapnext", CG_NextWeapon_f, &CG_NextWeapon_f_VAR);
    Cmd_AddCommandInternal("weapprev", CG_PrevWeapon_f, &CG_PrevWeapon_f_VAR);
    Cmd_AddCommandInternal("+actionslot", CG_ActionSlotDown_f, &CG_ActionSlotDown_f_VAR);
    Cmd_AddCommandInternal("-actionslot", CG_ActionSlotUp_f, &CG_ActionSlotUp_f_VAR);
    Cmd_AddCommandInternal("cg_shellshock", CG_ShellShock_f, &CG_ShellShock_f_VAR);
    Cmd_AddCommandInternal("cg_shellshock_load", CG_ShellShock_Load_f, &CG_ShellShock_Load_f_VAR);
    Cmd_AddCommandInternal("cg_shellshock_save", CG_ShellShock_Save_f, &CG_ShellShock_Save_f_VAR);
    Cmd_AddCommandInternal("mp_QuickMessage", CG_QuickMessage_f, &CG_QuickMessage_f_VAR);
    Cmd_AddCommandInternal("VoiceChat", CG_VoiceChat_f, &CG_VoiceChat_f_VAR);
    Cmd_AddCommandInternal("VoiceTeamChat", CG_TeamVoiceChat_f, &CG_TeamVoiceChat_f_VAR);
    Cmd_AddCommandInternal("fxSetTestPosition", CG_FxSetTestPosition, &CG_FxSetTestPosition_VAR);
    Cmd_AddCommandInternal("fxTest", CG_FxTest, &CG_FxTest_VAR);
    Cmd_AddCommandInternal("restartsmokegrenades", CG_RestartSmokeGrenades_f, &CG_RestartSmokeGrenades_f_VAR);
    Cmd_AddCommandInternal("updateGlowTweaks", UpdateGlowTweaks_f, &UpdateGlowTweaks_f_VAR);
    Cmd_AddCommandInternal("updateFilmTweaks", UpdateFilmTweaks_f, &UpdateFilmTweaks_f_VAR);
    Cmd_AddCommandInternal("mr", 0, &mr_VAR);
    Cmd_AddCommandInternal("kill", 0, &kill_VAR);
    Cmd_AddCommandInternal("give", 0, &give_VAR);
    Cmd_AddCommandInternal("take", 0, &take_VAR);
    Cmd_AddCommandInternal("god", 0, &god_VAR);
    Cmd_AddCommandInternal("demigod", 0, &demigod_VAR);
    Cmd_AddCommandInternal("notarget", 0, &notarget_VAR);
    Cmd_AddCommandInternal("noclip", 0, &noclip_VAR);
    Cmd_AddCommandInternal("ufo", 0, &ufo_VAR);
    Cmd_AddCommandInternal("levelshot", 0, &levelshot_VAR);
    Cmd_AddCommandInternal("setviewpos", 0, &setviewpos_VAR);
    Cmd_AddCommandInternal("jumptonode", 0, &jumptonode_VAR);
    Cmd_AddCommandInternal("stats", 0, &stats_VAR);
    Cmd_AddCommandInternal("say", 0, &say_VAR);
    Cmd_AddCommandInternal("say_team", 0, &say_team_VAR);
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    Cmd_AddCommandInternal("team", CG_T5TeamCommand, &team_VAR);
#else
    Cmd_AddCommandInternal("team", 0, &team_VAR);
#endif
    Cmd_AddCommandInternal("follow", 0, &follow_VAR);
    Cmd_AddCommandInternal("callvote", 0, &callvote_VAR);
    Cmd_AddCommandInternal("vote", 0, &vote_VAR);
    Cmd_AddCommandInternal("follownext", 0, &follownext_VAR);
    Cmd_AddCommandInternal("followprev", 0, &followprev_VAR);
    Cmd_AddCommandInternal("printentities", 0, &printentities_VAR);
    Cmd_AddCommandInternal("muteplayer", 0, &muteplayer_VAR);
    Cmd_AddCommandInternal("unmuteplayer", 0, &unmuteplayer_VAR);
    Cmd_AddCommandInternal("VisionSetNaked", 0, &VisionSetNaked_VAR);
    Cmd_AddCommandInternal("VisionSetNight", 0, &VisionSetNight_VAR);
    Cmd_AddCommandInternal("jsg_client_actor_anim_dump", CG_JSGClientActorAnimDump_f, &JSG_ClientActorAnimDump_VAR);
    Cmd_AddCommandInternal("jsg_client_actor_anim_list", CG_JSGClientActorAnimList_f, &JSG_ClientActorAnimList_VAR);
}

void __cdecl CG_Viewpos_f()
{
    const cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->nextSnap)
        Com_Printf(
            CON_CHANNEL_DONT_FILTER,
            "(%.0f %.0f %.0f) : %.0f %.0f\n",
            cgameGlob->refdef.vieworg[0],
            cgameGlob->refdef.vieworg[1],
            cgameGlob->refdef.vieworg[2],
            cgameGlob->refdefViewAngles[1],
            cgameGlob->refdefViewAngles[0]);
}

void __cdecl CG_ScoresUp_f()
{
    const cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->nextSnap)
    {
        CG_ScoresUp(0);
        if (UI_GetActiveMenu(0) == 10)
            UI_SetActiveMenu(0, UIMENU_NONE);
    }
}

void __cdecl CG_ScoresDown_f()
{
    const cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->nextSnap)
    {
        CG_ScoresDown(0);
        if (UI_GetActiveMenu(0) != 10)
            UI_SetActiveMenu(0, UIMENU_SCOREBOARD);
    }
}

void __cdecl CG_ScoresDown(int32_t localClientNum)
{
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->scoresRequestTime + 2000 >= cgameGlob->time)
    {
        cgameGlob->showScores = 1;
    }
    else
    {
        cgameGlob->scoresRequestTime = cgameGlob->time;
        CL_AddReliableCommand(localClientNum, "score");
        if (!CG_IsScoreboardDisplayed(localClientNum))
        {
            cgameGlob->numScores = 0;
            cgameGlob->scoresTop = -1;
            cgameGlob->showScores = 1;
        }
    }
}

void __cdecl CG_ShellShock_f()
{
    const char *v0; // eax
    const char *v1; // eax
    shellshock_parms_t *ShellshockParms; // eax
    float v3; // [esp+0h] [ebp-28h]
    int32_t v4; // [esp+4h] [ebp-24h]

    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->nextSnap)
    {
        v4 = Cmd_Argc();
        if (v4 == 2)
        {
        LABEL_5:
            v1 = Cmd_Argv(1);
            v3 = atof(v1);
            ShellshockParms = BG_GetShellshockParms(0);
            BG_SetShellShockParmsFromDvars(ShellshockParms);
            cgameGlob->testShock.time = cgameGlob->time;
            cgameGlob->testShock.duration = SnapFloatToInt(v3 * 1000.0f);            return;
        }
        if (v4 == 3)
        {
            v0 = Cmd_Argv(2);
            if (!BG_LoadShellShockDvars(v0))
                return;
            goto LABEL_5;
        }
        Com_Printf(CON_CHANNEL_DONT_FILTER, "USAGE: cg_shellshock <duration> <filename?>\n");
    }
}

void __cdecl CG_ShellShock_Load_f()
{
    const char *name; // [esp+0h] [ebp-4h]

    const cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->nextSnap)
    {
        if (Cmd_Argc() == 2)
        {
            name = Cmd_Argv(1);
            BG_LoadShellShockDvars(name);
        }
        else
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "USAGE: cg_shellshock_load <name>\n");
        }
    }
}

void __cdecl CG_ShellShock_Save_f()
{
    const char *name; // [esp+0h] [ebp-4h]

    const cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->nextSnap)
    {
        if (Cmd_Argc() == 2)
        {
            name = Cmd_Argv(1);
            BG_SaveShellShockDvars(name);
        }
        else
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "USAGE: cg_shellshock_save <name>\n");
        }
    }
}

void __cdecl CG_QuickMessage_f()
{
    const cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->nextSnap)
    {
        if ((cgameGlob->nextSnap->ps.otherFlags & 4) != 0)
            UI_Popup(0, "UIMENU_WM_QUICKMESSAGE");
    }
}

void __cdecl CG_VoiceChat_f()
{
    char *v0; // eax
    const char *v1; // eax
    const char *chatCmd; // [esp+8h] [ebp-4h]

    const cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->nextSnap && Cmd_Argc() == 2)
    {
        if (cgameGlob->nextSnap->ps.pm_type == PM_INTERMISSION || (cgameGlob->nextSnap->ps.otherFlags & 4) != 0)
        {
            chatCmd = Cmd_Argv(1);
            v1 = va("cmd vsay %s\n", chatCmd);
            Cbuf_AddText(0, v1);
        }
        else
        {
            v0 = UI_SafeTranslateString((char*)"CGAME_NOSPECTATORVOICECHAT");
            Com_Printf(CON_CHANNEL_DONT_FILTER, "%s\n", v0);
        }
    }
}

void __cdecl CG_TeamVoiceChat_f()
{
    char *v0; // eax
    const char *v1; // eax
    const char *chatCmd; // [esp+8h] [ebp-4h]

    const cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->nextSnap && Cmd_Argc() == 2)
    {
        if (cgameGlob->nextSnap->ps.pm_type == PM_INTERMISSION || (cgameGlob->nextSnap->ps.otherFlags & 4) != 0)
        {
            chatCmd = Cmd_Argv(1);
            v1 = va("cmd vsay_team %s\n", chatCmd);
            Cbuf_AddText(0, v1);
        }
        else
        {
            v0 = UI_SafeTranslateString((char*)"CGAME_NOSPECTATORVOICECHAT");
            Com_Printf(CON_CHANNEL_DONT_FILTER, "%s\n", v0);
        }
    }
}

void __cdecl CG_RestartSmokeGrenades_f()
{
    CG_RestartSmokeGrenades(0);
}

void __cdecl UpdateGlowTweaks_f()
{
    CG_VisionSetUpdateTweaksFromFile_Glow();
}

void __cdecl UpdateFilmTweaks_f()
{
    CG_VisionSetUpdateTweaksFromFile_Film();
}

void __cdecl CG_ShutdownConsoleCommands()
{
    Cmd_RemoveCommand("splitcap_mark");
    Cmd_RemoveCommand("splitcap_dump");
    Cmd_RemoveCommand("viewpos");
    Cmd_RemoveCommand("+scores");
    Cmd_RemoveCommand("-scores");
    Cmd_RemoveCommand("weapnext");
    Cmd_RemoveCommand("weapprev");
    Cmd_RemoveCommand("+actionslot");
    Cmd_RemoveCommand("-actionslot");
    Cmd_RemoveCommand("cg_shellshock");
    Cmd_RemoveCommand("cg_shellshock_load");
    Cmd_RemoveCommand("cg_shellshock_save");
    Cmd_RemoveCommand("mp_QuickMessage");
    Cmd_RemoveCommand("VoiceChat");
    Cmd_RemoveCommand("VoiceTeamChat");
    Cmd_RemoveCommand("fxSetTestPosition");
    Cmd_RemoveCommand("fxTest");
    Cmd_RemoveCommand("restartsmokegrenades");
    Cmd_RemoveCommand("updateGlowTweaks");
    Cmd_RemoveCommand("updateFilmTweaks");
    Cmd_RemoveCommand("jsg_client_actor_anim_dump");
    Cmd_RemoveCommand("jsg_client_actor_anim_list");
}

