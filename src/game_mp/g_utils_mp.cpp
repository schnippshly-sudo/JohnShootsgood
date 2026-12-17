#if defined(KISAK_T4_ACTOR_RUNTIME)
#include "actor_runtime/game/actor_spawner.h"
#endif
#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include "g_utils_mp.h"
#include "g_targets_mp.h"
#include "g_animscripted_mp.h"
#include "../game/sentient.h"
#include <qcommon/mem_track.h>
#include <universal/com_constantconfigstrings.h>
#include <universal/com_files.h>
#include <client_mp/client_mp.h>
#include <server_mp/server_mp.h>

#include <xanim/dobj.h>
#include <xanim/dobj_utils.h>
#include <xanim/xmodel.h>
#include <qcommon/qcommon.h>

#include <script/scr_const.h>
#include <script/scr_stringlist.h>
#include <script/scr_memorytree.h>
#include <script/scr_vm.h>
#include <stringed/stringed_hooks.h>
#include <server/sv_game.h>
#include "g_main_mp.h"
#include <database/database.h>
#include <database/db_t4_oat_adapter.h>
#include "iw3_campaign_coop.h"
#if defined(KISAK_T4_ACTOR_RUNTIME)
#include "actor_runtime/game/actor_corpse.h"
#include "actor_runtime/game_mp/actor_mp.h"
#endif
#include "g_public_mp.h"
#include <server/sv_world.h>
#include <universal/profile.h>

XModel *cached_models[512];

static int G_GetEntityAttachmentCapacity()
{
    // CoD4 campaign destructibles use the SP limit of 31 attachments. Keep
    // stock MP at its original 19 while sharing the same backing entity layout.
    return Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) ? 31 : 19;
}

void __cdecl G_EntityCentroidWithBounds(const gentity_s *ent, const float *mins, const float *maxs, float *centroid)
{
    iassert(ent);
    iassert(mins);
    iassert(maxs);
    iassert(centroid);
    float axis[3][3];
    float center[3] = {
        (mins[0] + maxs[0]) * 0.5f,
        (mins[1] + maxs[1]) * 0.5f,
        (mins[2] + maxs[2]) * 0.5f
    };
    AnglesToAxis(ent->r.currentAngles, axis);
    MatrixTransformVector(center, (const mat3x3 &)axis, centroid);
    Vec3Add(centroid, ent->r.currentOrigin, centroid);
}

void __cdecl G_EntityCentroid(const gentity_s *ent, float *centroid)
{
    G_EntityCentroidWithBounds(ent, ent->r.mins, ent->r.maxs, centroid);
}

namespace
{
    bool s_t4GrenadeSuicideDisabled = false;
}

void __cdecl G_T4Coop_DisableGrenadeSuicide()
{
    s_t4GrenadeSuicideDisabled = true;
}

void __cdecl G_T4Coop_ResetGrenadeSuicide()
{
    s_t4GrenadeSuicideDisabled = false;
}

bool __cdecl G_T4Coop_GrenadeSuicideDisabled()
{
    return s_t4GrenadeSuicideDisabled;
}

void __cdecl G_SafeDObjFree(uint32_t handle, int unusedLocalClientNum)
{
    if (unusedLocalClientNum != -1)
        MyAssertHandler(
            ".\\game_mp\\g_main_mp.cpp",
            850,
            0,
            "unusedLocalClientNum == UNUSED_LOCAL_CLIENT_NUM\n\t%i, %i",
            unusedLocalClientNum,
            -1);
    Com_SafeServerDObjFree(handle);
}

void __cdecl TRACK_g_utils()
{
    //track_static_alloc_internal(entityTypeNames, 68, "entityTypeNames", 9);
}

int __cdecl G_FindConfigstringIndex(char *name, int start, int max, int create, const char *errormsg)
{
    const char *v6; // eax
    uint32_t ConfigstringConst; // eax
    const char *v9; // eax
    uint32_t v10; // [esp+0h] [ebp-14h]
    uint32_t s; // [esp+Ch] [ebp-8h]
    signed int i; // [esp+10h] [ebp-4h]
    signed int ia; // [esp+10h] [ebp-4h]
    int ib; // [esp+10h] [ebp-4h]
    int ic; // [esp+10h] [ebp-4h]

    if (!name || !*name)
        return 0;
    if (start < CS_CASE_INSENSITIVE_BEGIN)
        v10 = SL_FindString(name);
    else
        v10 = SL_FindLowercaseString(name);
    if (create
        && (i = CCS_GetConstConfigStringIndex(name), i >= 0)
        && (ia = CCS_GetConfigStringNumForConstIndex(i), ia >= start)
        && ia < max + start)
    {
        s = SV_GetConfigstringConst(ia);
        if (s == v10)
        {
            return ia - start;
        }
        else
        {
            if (s != scr_const._)
                MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 92, 0, "%s", "s == scr_const._");
            SV_SetConfigstring(ia, name);
            return ia - start;
        }
    }
    else
    {
        for (ib = 1; ib < max; ++ib)
        {
            if (SV_GetConfigstringConst(ib + start) == v10)
                return ib;
        }
        if (create)
        {
            for (ic = 1;
                ic < max
                && (SV_GetConfigstringConst(ic + start) != scr_const._ || CCS_IsConfigStringIndexConstant(ic + start));
                ++ic)
            {
                ;
            }
            if (ic == max)
            {
                Com_PrintWarning(CON_CHANNEL_CLIENT,
                    "Warning: configstring range [%d, %d) is full; using a reserved slot for string %s\n",
                    start, start + max, name);
                for (ic = 1; ic < max && SV_GetConfigstringConst(ic + start) != scr_const._; ++ic)
                    ;
            }
            if (ic == max)
            {
                Com_Printf(CON_CHANNEL_SERVER, "G_FindConfigstringIndex: overflow...\n");
                Com_Printf(CON_CHANNEL_SERVER, "Dumping these %i Config Strings:\n", max);
                for (ic = 1; ic < max; ++ic)
                {
                    ConfigstringConst = SV_GetConfigstringConst(ic + start);
                    Com_Printf(CON_CHANNEL_SERVER, "%i: %s\n", ic, SL_ConvertToString(ConfigstringConst));
                }
                v9 = va("G_FindConfigstringIndex: overflow (%d): %s", start, name);
                Com_Error(ERR_DROP, v9);
            }
            SV_SetConfigstring(ic + start, name);
            return ic;
        }
        else
        {
            if (errormsg)
            {
                v6 = va("%s \"%s\" not precached", errormsg, name);
                Scr_Error(v6);
            }
            return 0;
        }
    }
}

#if defined(KISAK_UNIFIED_RUNTIME) && defined(KISAK_T4_ACTOR_RUNTIME)
static int G_FindCampaignLocalizedStringExtension(const char *string, bool create)
{
    const uint32_t stringConst = SL_FindString(string);
    for (int i = 0; i < CS_IW3_CAMPAIGN_LOCALIZED_STRINGS_COUNT; ++i)
    {
        if (SV_GetConfigstringConst(CS_IW3_CAMPAIGN_LOCALIZED_STRINGS_BASE + i) == stringConst)
            return i;
    }
    if (!create)
        return -1;

    for (int i = 0; i < CS_IW3_CAMPAIGN_LOCALIZED_STRINGS_COUNT; ++i)
    {
        const int configStringIndex = CS_IW3_CAMPAIGN_LOCALIZED_STRINGS_BASE + i;
        if (SV_GetConfigstringConst(configStringIndex) == scr_const._
            && !CCS_IsConfigStringIndexConstant(configStringIndex))
        {
            SV_SetConfigstring(configStringIndex, string);
            return i;
        }
    }

    Com_Error(ERR_DROP, "G_LocalizedStringIndex: campaign localized-string extension overflow");
    return -1;
}

static bool G_CampaignLocalizedStringRangeHasFreeSlot()
{
    for (int i = 1; i < CS_LOCALIZED_STRINGS_COUNT; ++i)
    {
        const int configStringIndex = CS_LOCALIZED_STRINGS + i;
        if (SV_GetConfigstringConst(configStringIndex) == scr_const._
            && !CCS_IsConfigStringIndexConstant(configStringIndex))
            return true;
    }
    return false;
}

static int G_FindCampaignLocalizedStringIndex(char *string, int create, const char *errormsg)
{
    const int existingIndex = G_FindConfigstringIndex(
        string, CS_LOCALIZED_STRINGS, CS_LOCALIZED_STRINGS_COUNT, 0, 0);
    if (existingIndex)
        return existingIndex;

    if (create)
    {
        const int constIndex = CCS_GetConstConfigStringIndex(string);
        if (constIndex >= 0)
        {
            const int configStringIndex = CCS_GetConfigStringNumForConstIndex(constIndex);
            if (configStringIndex >= CS_LOCALIZED_STRINGS
                && configStringIndex < CS_LOCALIZED_STRINGS + CS_LOCALIZED_STRINGS_COUNT)
            {
                return G_FindConfigstringIndex(
                    string, CS_LOCALIZED_STRINGS, CS_LOCALIZED_STRINGS_COUNT, 1, 0);
            }
        }

        if (G_CampaignLocalizedStringRangeHasFreeSlot())
        {
            return G_FindConfigstringIndex(
                string, CS_LOCALIZED_STRINGS, CS_LOCALIZED_STRINGS_COUNT, 1, 0);
        }

        const int extensionIndex = G_FindCampaignLocalizedStringExtension(string, true);
        return extensionIndex < 0 ? 0 : CS_LOCALIZED_STRINGS_COUNT + extensionIndex;
    }

    const int extensionIndex = G_FindCampaignLocalizedStringExtension(string, false);
    if (extensionIndex >= 0)
        return CS_LOCALIZED_STRINGS_COUNT + extensionIndex;
    if (errormsg)
        Scr_Error(va("%s \"%s\" not precached", errormsg, string));
    return 0;
}
#endif

const char *origErrorMsg;
int __cdecl G_LocalizedStringIndex(char *string)
{
    int v2; // eax
    int configStringIndex; // [esp+0h] [ebp-Ch]
    const char *errormsg; // [esp+4h] [ebp-8h]
    int allowCreate; // [esp+8h] [ebp-4h]

    iassert(string);

    if (!*string)
        return 0;

    allowCreate = level.initializing;
    errormsg = origErrorMsg;
    if (!level.initializing)
    {
        if (!loc_warnings->current.enabled)
        {
            allowCreate = 1;
            v2 =
#if defined(KISAK_UNIFIED_RUNTIME) && defined(KISAK_T4_ACTOR_RUNTIME)
                Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
                    ? G_FindCampaignLocalizedStringIndex(string, 1, origErrorMsg)
                    :
#endif
                G_FindConfigstringIndex(
                    string,
                    CS_LOCALIZED_STRINGS,
                    CS_LOCALIZED_STRINGS_COUNT,
                    1,
                    origErrorMsg);
            goto LABEL_11;
        }
        if (!loc_warningsAsErrors->current.enabled)
            errormsg = 0;
    }
    v2 =
#if defined(KISAK_UNIFIED_RUNTIME) && defined(KISAK_T4_ACTOR_RUNTIME)
        Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            ? G_FindCampaignLocalizedStringIndex(string, level.initializing, errormsg)
            :
#endif
        G_FindConfigstringIndex(
            string,
            CS_LOCALIZED_STRINGS,
            CS_LOCALIZED_STRINGS_COUNT,
            level.initializing,
            errormsg);
LABEL_11:
    configStringIndex = v2;
    if (!v2 && !allowCreate && loc_warnings->current.enabled && !loc_warningsAsErrors->current.enabled)
    {
        configStringIndex =
#if defined(KISAK_UNIFIED_RUNTIME) && defined(KISAK_T4_ACTOR_RUNTIME)
            Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
                ? G_FindCampaignLocalizedStringIndex(string, 1, origErrorMsg)
                :
#endif
            G_FindConfigstringIndex(
                string,
                CS_LOCALIZED_STRINGS,
                CS_LOCALIZED_STRINGS_COUNT,
                1,
                origErrorMsg);
        if (configStringIndex)
            Com_PrintWarning(CON_CHANNEL_SCRIPT, "WARNING: %s \"%s\" not precached\n", origErrorMsg, string);
    }
    return configStringIndex;
}

int __cdecl G_MaterialIndex(const char *name)
{
    char v2; // [esp+3h] [ebp-55h]
    char *v3; // [esp+8h] [ebp-50h]
    const char *v4; // [esp+Ch] [ebp-4Ch]
    char shaderName[68]; // [esp+10h] [ebp-48h] BYREF

    if (!name)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 201, 0, "%s", "name");
    if (!*name)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 202, 0, "%s", "name[0]");
    v4 = name;
    v3 = shaderName;
    do
    {
        v2 = *v4;
        *v3++ = *v4++;
    } while (v2);
    I_strlwr(shaderName);
    return G_FindConfigstringIndex(
        shaderName,
        CS_SERVER_MATERIALS,
        CS_SERVER_MATERIALS_COUNT,
        level.initializing,
        "material");
}

int __cdecl G_ModelIndex(const char *name)
{
    uint32_t nameString; // [esp+68h] [ebp-10h]
    uint32_t s; // [esp+6Ch] [ebp-Ch]
    int i; // [esp+70h] [ebp-8h]
    signed int constIndex; // [esp+74h] [ebp-4h]
    signed int constIndexa; // [esp+74h] [ebp-4h]

    PROF_SCOPED("G_ModelIndex");

    iassert(name);

    if (!name[0])
        return 0;

    nameString = SL_FindLowercaseString(name);

    if (!level.initializing
        || (constIndex = CCS_GetConstConfigStringIndex(name), constIndex < 0)
        || (constIndexa = CCS_GetConfigStringNumForConstIndex(constIndex), constIndexa < CS_MODELS)
        || constIndexa > CS_MODELS_LAST)
    {
        for (i = 1; i < MAX_MODELS; ++i)
        {
            if (SV_GetConfigstringConst(i + CS_MODELS) == nameString)
            {
                iassert(cached_models[i]);
                return i;
            }
        }
        if (!level.initializing && DB_IsIW4CampaignSession())
        {
            // MW2 campaign animscripts resolve a weapon's authored world
            // model only when placing it on an actor (getWeaponModel ->
            // attach). The IW4 asset is already present in the active OAT
            // zone, but the campaign adapter does not have an earlier MP
            // CS_MODELS entry for it. Register that same native XModel in a
            // free, non-constant slot so DObj creation can resolve the real
            // model and its authored attachment tags.
            for (i = 1; i < MAX_MODELS; ++i)
            {
                const int configStringIndex = i + CS_MODELS;
                if (SV_GetConfigstringConst(configStringIndex) == scr_const._
                    && !CCS_IsConfigStringIndexConstant(configStringIndex))
                {
                    break;
                }
            }
            if (i == MAX_MODELS)
                Com_Error(ERR_DROP, "IW4 campaign XModel registration overflow for '%s'", name);
            Com_Printf(CON_CHANNEL_SERVER,
                "IW4 campaign registering authored XModel '%s' in model slot %d.\n", name, i);
        }
        else if (!level.initializing)
        {
            Scr_Error(va("model '%s' not precached", name));
        }
        if (level.initializing && i == MAX_MODELS)
        {
            for (i = 1;
                i < MAX_MODELS
                && (SV_GetConfigstringConst(i + CS_MODELS) != scr_const._
                    || CCS_IsConfigStringIndexConstant(i + CS_MODELS));
                ++i)
            {
                ;
            }
            if (i == MAX_MODELS)
            {
                Com_PrintWarning(CON_CHANNEL_CLIENT, "Warning: abandoning const config string model slot for string %s\n", name);
                for (i = 1; i < MAX_MODELS && SV_GetConfigstringConst(i + CS_MODELS) != scr_const._; ++i)
                    ;
            }
        }
        goto haveIndex;
    }

    s = SV_GetConfigstringConst(constIndexa);
    if (s != nameString)
    {
        iassert(s == scr_const._);
        i = constIndexa - CS_MODELS;
        bcassert(i, MAX_MODELS);
    haveIndex:
        bcassert(i, MAX_MODELS);
        if (i == MAX_MODELS)
            Com_Error(ERR_DROP, "G_ModelIndex: overflow");
        cached_models[i] = SV_XModelGet((char*)name);
        SV_SetConfigstring(i + CS_MODELS, name);
        return i;
    }

    i = constIndexa - CS_MODELS;
    bcassert(i, MAX_MODELS);
    iassert(cached_models[i]);
    return i;
}

bool __cdecl G_GetModelBounds(int index, float *outMins, float *outMaxs)
{
    float identityBasis[3][3]; // [esp+0h] [ebp-28h] BYREF
    XModel *xmodel; // [esp+24h] [ebp-4h]

    if (!outMins)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 323, 0, "%s", "outMins");
    if (!outMaxs)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 324, 0, "%s", "outMaxs");
    xmodel = G_GetModel(index);
    if (!xmodel)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 326, 0, "%s", "xmodel");
    AxisClear(identityBasis);
    return XModelGetStaticBounds(xmodel, identityBasis, outMins, outMaxs) != 0;
}

XModel *__cdecl G_GetModel(int index)
{
    if (index <= 0)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 313, 0, "%s", "index > 0");
    if (index >= 512)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 314, 0, "%s", "index < MAX_MODELS");
    return cached_models[index];
}

bool __cdecl G_XModelBad(int index)
{
    const XModel *Model; // eax

    if (!index)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 338, 0, "%s", "index");
    Model = G_GetModel(index);
    return XModelBad(Model);
}

uint32_t __cdecl G_ModelName(uint32_t index)
{
    if (index >= 0x200)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 345, 0, "%s", "(unsigned)index < MAX_MODELS");
    return SV_GetConfigstringConst(index + CS_MODELS);
}

int __cdecl G_TagIndex(char *name)
{
    if (!name)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 352, 0, "%s", "name");
    return G_FindConfigstringIndex(name, CS_TAGS, CS_TAGS_COUNT, 1, 0);
}

int __cdecl G_EffectIndex(char *name)
{
    if (!name)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 359, 0, "%s", "name");
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsIW3CampaignSession() || DB_IsIW4CampaignSession() || DB_IsT4CoopSession())
    {
        const int stockIndex = G_FindConfigstringIndex(
            name, CS_EFFECT_NAMES, CS_EFFECT_NAMES_COUNT, 0, 0);
        if (stockIndex)
            return stockIndex;

        const int extensionIndex = G_FindConfigstringIndex(
            name, CS_T4_EFFECT_NAMES_BASE, CS_T4_EFFECT_NAMES_COUNT, 0, 0);
        if (extensionIndex)
            return CS_EFFECT_NAMES_COUNT + extensionIndex;

        const int secondExtensionIndex = G_FindConfigstringIndex(
            name, CS_IW4_CAMPAIGN_EFFECT_NAMES_BASE, CS_IW4_CAMPAIGN_EFFECT_NAMES_COUNT, 0, 0);
        if (secondExtensionIndex)
            return CS_EFFECT_NAMES_COUNT + CS_T4_EFFECT_NAMES_COUNT - 1 + secondExtensionIndex;

        if (!level.initializing)
        {
            Scr_Error(va("effect \"%s\" not precached", name));
            return 0;
        }

        for (int i = 1; i < CS_EFFECT_NAMES_COUNT; ++i)
        {
            if (SV_GetConfigstringConst(CS_EFFECT_NAMES + i) == scr_const._
                && !CCS_IsConfigStringIndexConstant(CS_EFFECT_NAMES + i))
            {
                SV_SetConfigstring(CS_EFFECT_NAMES + i, name);
                return i;
            }
        }
        for (int i = 1; i < CS_T4_EFFECT_NAMES_COUNT; ++i)
        {
            const int configString = CS_T4_EFFECT_NAMES_BASE + i;
            if (SV_GetConfigstringConst(configString) == scr_const._
                && !CCS_IsConfigStringIndexConstant(configString))
            {
                SV_SetConfigstring(configString, name);
                return CS_EFFECT_NAMES_COUNT + i;
            }
        }
        for (int i = 1; i < CS_IW4_CAMPAIGN_EFFECT_NAMES_COUNT; ++i)
        {
            const int configString = CS_IW4_CAMPAIGN_EFFECT_NAMES_BASE + i;
            if (SV_GetConfigstringConst(configString) == scr_const._
                && !CCS_IsConfigStringIndexConstant(configString))
            {
                SV_SetConfigstring(configString, name);
                return CS_EFFECT_NAMES_COUNT + CS_T4_EFFECT_NAMES_COUNT - 1 + i;
            }
        }
        Com_Error(ERR_DROP, "G_FindConfigstringIndex: campaign effect-name extension overflow");
        return 0;
    }
#endif
    return G_FindConfigstringIndex(
        name,
        CS_EFFECT_NAMES,
        CS_EFFECT_NAMES_COUNT,
        level.initializing,
        "effect");
}

int __cdecl G_ShellShockIndex(char *name)
{
    if (!name)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 366, 0, "%s", "name");
    return G_FindConfigstringIndex(name, CS_SHELLSHOCKS, CS_SHELLSHOCKS_COUNT, 1, 0);
}

int __cdecl G_SoundAliasIndex(char *name)
{
    if (!name)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 374, 0, "%s", "name");
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsIW4CampaignSession())
    {
        if (!name || !*name) return 0;
        const int stock = G_FindConfigstringIndex(name, CS_SOUNDALIASES, CS_SOUNDALIASES_COUNT, 0, 0);
        if (stock) return stock;
        const int stringId = SL_FindLowercaseString(name);
        for (int i = 0; i < CS_IW4_CAMPAIGN_SOUNDALIASES_COUNT; ++i)
            if (SV_GetConfigstringConst(CS_IW4_CAMPAIGN_SOUNDALIASES_BASE + i) == stringId)
                return CS_SOUNDALIASES_COUNT + i;
        for (int i = 1; i < CS_SOUNDALIASES_COUNT; ++i)
        {
            const int slot = CS_SOUNDALIASES + i;
            if (SV_GetConfigstringConst(slot) == scr_const._ && !CCS_IsConfigStringIndexConstant(slot))
            {
                SV_SetConfigstring(slot, name);
                return i;
            }
        }
        for (int i = 0; i < CS_IW4_CAMPAIGN_SOUNDALIASES_COUNT; ++i)
        {
            const int slot = CS_IW4_CAMPAIGN_SOUNDALIASES_BASE + i;
            if (SV_GetConfigstringConst(slot) == scr_const._ && !CCS_IsConfigStringIndexConstant(slot))
            {
                SV_SetConfigstring(slot, name);
                return CS_SOUNDALIASES_COUNT + i;
            }
        }
        Com_Error(ERR_DROP, "G_SoundAliasIndex: IW4 campaign sound-alias range exhausted: %s", name);
        return 0;
    }
#endif
    return G_FindConfigstringIndex(name, CS_SOUNDALIASES, CS_SOUNDALIASES_COUNT, 1, 0);
}

void __cdecl G_DObjUpdate(gentity_s *ent)
{
    DObj_s *dobj; // [esp+0h] [ebp-114h]
    XModel *model; // [esp+4h] [ebp-110h]
    int numModels; // [esp+8h] [ebp-10Ch]
    int i; // [esp+Ch] [ebp-108h]
    int modelIndex; // [esp+10h] [ebp-104h]
    int modelIndexa; // [esp+10h] [ebp-104h]
    XAnimTree_s *animTree;
    DObjModel_s dobjModels[32]; // [esp+14h] [ebp-100h] BYREF

    if (!ent->client)
    {
        G_SafeDObjFree(ent);
        modelIndex = ent->model;
        if (ent->model)
        {
            model = G_GetModel(modelIndex);
            if (!model)
                MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 420, 0, "%s", "model");
            dobjModels[0].model = model;
            dobjModels[0].boneName = 0;
            dobjModels[0].ignoreCollision = 0;
            numModels = 1;
            if (ent->s.eType == ET_GENERAL || ent->s.eType == ET_SCRIPTMOVER || ent->s.eType == ET_PLANE
                || ent->s.eType == ET_MG42 || BG_IsT4ActorEntityType(ent->s.eType))
            {
                ent->s.index.brushmodel = modelIndex;
            }
            else if (ent->s.eType == ET_VEHICLE || ent->s.eType == ET_HELICOPTER)
            {
                ent->s.un2.hintString = modelIndex;
            }
            for (i = 0; i < G_GetEntityAttachmentCapacity(); ++i)
            {
                modelIndexa = ent->attachModelNames[i];
                if (!ent->attachModelNames[i])
                    break;
                if (numModels >= 32)
                    MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 447, 0, "%s", "numModels < DOBJ_MAX_SUBMODELS");
                dobjModels[numModels].model = G_GetModel(modelIndexa);
                if (!dobjModels[numModels].model)
                    MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 449, 0, "%s", "dobjModels[numModels].model");
                if (!ent->attachTagNames[i])
                    MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 450, 0, "%s", "ent->attachTagNames[i]");
                dobjModels[numModels].boneName = ent->attachTagNames[i];
                dobjModels[numModels++].ignoreCollision = (ent->attachIgnoreCollision & (1 << i)) != 0;
            }
            // Script-owned entity trees are held by gentity_s and must be
            // attached to the rebuilt server DObj. Actor corpses instead use
            // the pooled tree cloned from the dying actor, matching SP.
            animTree = ent->pAnimTree;
#if defined(KISAK_T4_ACTOR_RUNTIME)
            if (ent->s.eType == ET_T4_ACTOR_CORPSE)
            {
                const int corpseIndex = G_GetActorCorpseIndex(ent);
                if (corpseIndex < 0 || corpseIndex >= ARRAY_COUNT(g_actorCorpseInfo)
                    || !g_actorCorpseInfo[corpseIndex].tree)
                    Com_Error(ERR_DROP, "Campaign actor corpse %u has no compatible animation tree", ent->s.number);
                animTree = g_actorCorpseInfo[corpseIndex].tree;
            }
#endif
            dobj = Com_ServerDObjCreate(dobjModels, numModels, animTree, ent->s.number);
            DObjSetHidePartBits(dobj, ent->s.partBits);
            G_UpdateTagInfoOfChildren(ent, 1);
        }
        else
        {
            G_UpdateTagInfoOfChildren(ent, 0);
        }
    }
}

void __cdecl G_SetModel(gentity_s *ent, char *modelName)
{
    int modelIndex; // [esp+0h] [ebp-4h]

    if (*modelName)
    {
        modelIndex = G_ModelIndex(modelName);
        if (modelIndex != (uint16_t)modelIndex)
            MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 481, 0, "%s", "modelIndex == (modelNameIndex_t) modelIndex");
        ent->model = modelIndex;
    }
    else
    {
        ent->model = 0;
    }
}

void __cdecl G_OverrideModel(uint32_t modelIndex, char *defaultModelName)
{
    uint32_t v2; // eax
    XModel *v3; // eax
    const char *modelName; // [esp+8h] [ebp-4h]

    iassert(modelIndex);
    v2 = G_ModelName(modelIndex);
    modelName = SL_ConvertToString(v2);

    iassert(modelName[0]);

    if (IsFastFileLoad())
    {
        DB_ReplaceModel(modelName, defaultModelName);
    }
    else
    {
        v3 = SV_XModelGet(defaultModelName);
        cached_models[modelIndex] = v3;
        Hunk_OverrideDataForFile(5, modelName, v3);
    }
}

int __cdecl G_EntAttach(gentity_s *ent, char *modelName, uint32_t tagName, int ignoreCollision)
{
    int i; // [esp+0h] [ebp-8h]
    int modelIndex; // [esp+4h] [ebp-4h]
    static unsigned iw4WeaponAttachmentTraceCount = 0;

    if (!tagName)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 539, 0, "%s", "tagName");
    if (G_EntDetach(ent, modelName, tagName))
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 542, 0, "%s", "!G_EntDetach( ent, modelName, tagName )");
    for (i = 0; ; ++i)
    {
        if (i >= G_GetEntityAttachmentCapacity())
            return 0;
        if (!ent->attachModelNames[i])
            break;
    }
    modelIndex = G_ModelIndex(modelName);
    if (!modelIndex)
        return 0;
    if (modelIndex != (uint16_t)modelIndex)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 553, 0, "%s", "modelIndex == (modelNameIndex_t) modelIndex");
    ent->attachModelNames[i] = modelIndex;
    if (ent->attachTagNames[i])
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 555, 0, "%s", "!ent->attachTagNames[i]");
    Scr_SetString(&ent->attachTagNames[i], tagName);
    if ((ent->attachIgnoreCollision & (1 << i)) != 0)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 557, 0, "%s", "!(ent->attachIgnoreCollision & (1 << i))");
    if (ignoreCollision)
        ent->attachIgnoreCollision |= 1 << i;
    G_DObjUpdate(ent);
    if (DB_IsIW4CampaignSession() && Dvar_GetInt("developer") != 0
        && !I_strnicmp(modelName, "weapon_", 7) && iw4WeaponAttachmentTraceCount < 32)
    {
        ++iw4WeaponAttachmentTraceCount;
        const DObj_s *dobj = Com_GetServerDObj(ent->s.number);
        unsigned __int8 flashBone = NO_BONEINDEX;
        const bool hasFlash = dobj && DObjGetBoneIndex(dobj, scr_const.tag_flash, &flashBone);
        Com_Printf(CON_CHANNEL_ANIM,
            "IW4 campaign weapon DObj attach %u: entity=%u model='%s' tag='%s' models=%d bones=%d DObjTagFlash=%u bone=%u.\n",
            iw4WeaponAttachmentTraceCount, ent->s.number, modelName, SL_ConvertToString(tagName),
            dobj ? DObjGetNumModels(dobj) : 0, dobj ? DObjNumBones(dobj) : 0, hasFlash, flashBone);
    }
    return 1;
}

int __cdecl G_EntDetach(gentity_s *ent, const char *modelName, uint32_t tagName)
{
    uint32_t v4; // edx
    uint32_t modelNameString; // [esp+4h] [ebp-8h]
    int i; // [esp+8h] [ebp-4h]

    if (!tagName)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 578, 0, "%s", "tagName");
    modelNameString = SL_FindLowercaseString(modelName);
    if (!modelNameString || modelNameString == scr_const._)
        return 0;
    for (i = 0; ; ++i)
    {
        if (i >= G_GetEntityAttachmentCapacity())
            return 0;
        if (ent->attachTagNames[i] == tagName && G_ModelName(ent->attachModelNames[i]) == modelNameString)
            break;
    }
    if (!ent->attachModelNames[i])
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 592, 0, "%s", "ent->attachModelNames[i]");
    ent->attachModelNames[i] = 0;
    Scr_SetString(&ent->attachTagNames[i], 0);
    while (i < G_GetEntityAttachmentCapacity() - 1)
    {
        ent->attachModelNames[i] = ent->attachModelNames[i + 1];
        ent->attachTagNames[i] = ent->attachTagNames[i + 1];
        if ((ent->attachIgnoreCollision & (1 << (i + 1))) != 0)
            v4 = ent->attachIgnoreCollision | (1 << i);
        else
            v4 = ent->attachIgnoreCollision & ~(1 << i);
        ent->attachIgnoreCollision = v4;
        ++i;
    }
    ent->attachModelNames[i] = 0;
    ent->attachTagNames[i] = 0;
    ent->attachIgnoreCollision &= ~(1 << i);
    G_DObjUpdate(ent);
    return 1;
}

void __cdecl G_EntDetachAll(gentity_s *ent)
{
    int i; // [esp+0h] [ebp-4h]

    for (i = 0; i < ARRAY_COUNT(ent->attachModelNames); ++i)
    {
        ent->attachModelNames[i] = 0;
        Scr_SetString(&ent->attachTagNames[i], 0);
    }
    ent->attachIgnoreCollision = 0;
    G_DObjUpdate(ent);
}

int __cdecl G_EntLinkTo(gentity_s *ent, gentity_s *parent, uint32_t tagName)
{
    if (!G_EntLinkToInternal(ent, parent, tagName))
        return 0;
    G_CalcTagAxis(ent, 0);
    return 1;
}

int __cdecl G_EntIsLinkedTo(gentity_s *ent, gentity_s *parent)
{
    // CoD4 SP tests the direct link parent, not any ancestor in the link chain.
    return ent && ent->tagInfo && ent->tagInfo->parent == parent;
}

int __cdecl G_EntLinkToInternal(gentity_s *ent, gentity_s *parent, uint32_t tagName)
{
    int pm_type; // [esp+0h] [ebp-10h]
    tagInfo_s *tagInfo; // [esp+4h] [ebp-Ch]
    gentity_s *checkEnt; // [esp+8h] [ebp-8h]
    int index; // [esp+Ch] [ebp-4h]

    if (!parent)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 651, 0, "%s", "parent");
    if ((ent->flags & 0x1000) == 0)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 652, 0, "%s", "ent->flags & FL_SUPPORTS_LINKTO");
    G_EntUnlink(ent);
    if (ent->tagInfo)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 656, 0, "%s", "!ent->tagInfo");
    if (tagName)
    {
        if (!SV_DObjExists(parent))
            return 0;
        index = SV_DObjGetBoneIndex(parent, tagName);
        if (index < 0)
            return 0;
    }
    else
    {
        index = -1;
    }
    for (checkEnt = parent; ; checkEnt = checkEnt->tagInfo->parent)
    {
        if (!checkEnt)
            MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 675, 0, "%s", "checkEnt");
        if (checkEnt == ent)
            return 0;
        if (!checkEnt->tagInfo)
            break;
    }

    tagInfo = (tagInfo_s *)MT_Alloc(sizeof(tagInfo_s), MT_TYPE_TAG_INFO);
    memset(tagInfo, 0, sizeof(tagInfo_s));
    tagInfo->parent = parent;
    iassert(!tagName || SL_IsLowercaseString(tagName));
    Scr_SetString(&tagInfo->name, tagName);
    tagInfo->next = parent->tagChildren;
    tagInfo->index = index;
    parent->tagChildren = ent;
    ent->tagInfo = tagInfo;

    // SP preserves the inverse parent basis for linked entities with active
    // root-motion animation. Keep the same reference basis in the campaign
    // path so scripted deltas are transformed by parent motion since link time.
    if (ent->scripted)
    {
        float parentAxis[4][3];
        G_CalcTagParentAxis(ent, parentAxis);
        MatrixInverseOrthogonal43(parentAxis, tagInfo->parentInvAxis);
    }

    if (!I_stricmp(Dvar_GetString("mapname"), "cargoship")
        && Dvar_GetBool("iw3_campaignIntroDiagnostics"))
    {
        const char *entityClass = ent->classname ? SL_ConvertToString(ent->classname) : "";
        if (ent->client || !I_strnicmp(entityClass, "actor_ally", 10))
        {
            const uint32_t parentModelString = parent->model ? G_ModelName(parent->model) : 0;
            Com_Printf(CON_CHANNEL_SERVER,
                "Crew Expendable passenger link: child %u class '%s' parent %u eType %d model '%s' tag '%s' childOrigin [%.1f %.1f %.1f] parentOrigin [%.1f %.1f %.1f].\n",
                ent->s.number, entityClass, parent->s.number, parent->s.eType,
                parentModelString ? SL_ConvertToString(parentModelString) : "<none>",
                tagName ? SL_ConvertToString(tagName) : "<origin>",
                ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2],
                parent->r.currentOrigin[0], parent->r.currentOrigin[1], parent->r.currentOrigin[2]);
        }
    }

    if (ent->client)
    {
        pm_type = ent->client->ps.pm_type;
        if (pm_type)
        {
            if (pm_type == PM_DEAD)
                ent->client->ps.pm_type = PM_DEAD_LINKED;
        }
        else
        {
            ent->client->ps.pm_type = PM_NORMAL_LINKED;
        }
    }
    return 1;
}

int __cdecl G_EntLinkToWithOffset(
    gentity_s *ent,
    gentity_s *parent,
    uint32_t tagName,
    const float *originOffset,
    const float *anglesOffset)
{
    tagInfo_s *tagInfo; // [esp+4h] [ebp-4h]

    if (!G_EntLinkToInternal(ent, parent, tagName))
        return 0;
    tagInfo = ent->tagInfo;
    AnglesToAxis(anglesOffset, tagInfo->axis);
    tagInfo->axis[3][0] = *originOffset;
    tagInfo->axis[3][1] = originOffset[1];
    tagInfo->axis[3][2] = originOffset[2];
    return 1;
}

extern void CM_IW4DiagnosticPositionProbe(const float *origin, const float *mins, const float *maxs, int mask);

void __cdecl G_EntUnlink(gentity_s *ent)
{
    gclient_s *client; // ecx
    int pm_type; // [esp+0h] [ebp-24h]
    tagInfo_s *tagInfo; // [esp+8h] [ebp-1Ch]
    gentity_s *next; // [esp+Ch] [ebp-18h]
    gentity_s *parent; // [esp+10h] [ebp-14h]
    gentity_s *prev; // [esp+14h] [ebp-10h]
    float viewAngles[3]; // [esp+18h] [ebp-Ch] BYREF

    tagInfo = ent->tagInfo;
    if (tagInfo)
    {
        if (DB_IsIW4CampaignSession() && Dvar_GetBool("iw4_campaignPlayerDiagnostics"))
        {
            const uint32_t modelName = ent->model ? G_ModelName(ent->model) : 0;
            const char *name = modelName ? SL_ConvertToString(modelName) : "";
            static unsigned int unlinkSamples = 0;
            if (ent->client && ent->s.number == 0)
            {
                CM_IW4DiagnosticPositionProbe(ent->r.currentOrigin, ent->r.mins, ent->r.maxs, CONTENTS_PLAYERCLIP);
                CM_IW4DiagnosticPositionProbe(ent->r.currentOrigin, ent->r.mins, ent->r.maxs, CONTENTS_SOLID);
            }
            if ((ent->client || !I_strnicmp(name, "viewhands_", 10)) && unlinkSamples < 100)
            {
                ++unlinkSamples;
                Com_Printf(CON_CHANNEL_SERVER,
                    "IW4 campaign unlink %u: time=%d entity=%d model='%s' parent=%d tag='%s' "
                    "origin=[%.2f %.2f %.2f].\n", unlinkSamples, level.time, ent->s.number, name,
                    tagInfo->parent->s.number, tagInfo->name ? SL_ConvertToString(tagInfo->name) : "<origin>",
                    ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2]);
            }
        }
        if (DB_IsIW3CampaignSession() && (ent->s.eType == ET_SCRIPTMOVER || ent->s.eType == ET_MG42)
            && (static_cast<uint32_t>(ent->s.lerp.u.anonymous.data[6])
                & IW3_CAMPAIGN_LINK_TAG_SIGNATURE_MASK) == IW3_CAMPAIGN_LINK_TAG_SIGNATURE)
        {
            ent->s.lerp.u.anonymous.data[6] = 0;
        }
        G_SetOrigin(ent, ent->r.currentOrigin);
        G_SetAngle(ent, ent->r.currentAngles);
        parent = tagInfo->parent;
        if (!tagInfo->parent)
            MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 770, 0, "%s", "parent");
        if (ent->client)
        {
            client = ent->client;
            viewAngles[0] = client->ps.viewangles[0];
            viewAngles[1] = client->ps.viewangles[1];
            viewAngles[2] = 0.0;
            SetClientViewAngle(ent, viewAngles);
            ent->r.currentAngles[0] = 0.0;
            if (parent->classname == scr_const.script_vehicle)
                G_VehUnlinkPlayer(parent, ent);
        }
        prev = 0;
        next = parent->tagChildren;
        while (next != ent)
        {
            if (!next->tagInfo)
                MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 790, 0, "%s", "next->tagInfo");
            prev = next;
            next = next->tagInfo->next;
            if (!next)
                MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 793, 0, "%s", "next");
        }
        if (prev)
            prev->tagInfo->next = tagInfo->next;
        else
            parent->tagChildren = tagInfo->next;
        ent->tagInfo = 0;
        if (ent->client)
        {
            pm_type = ent->client->ps.pm_type;
            if (pm_type == PM_NORMAL_LINKED)
            {
                ent->client->ps.pm_type = PM_NORMAL;
            }
            else if (pm_type == PM_DEAD_LINKED)
            {
                ent->client->ps.pm_type = PM_DEAD;
            }
            if (DB_IsIW3CampaignSession() || DB_IsIW4CampaignSession())
            {
                ent->client->campaignLinkAnglesLocked = false;
                ent->client->campaignLinkRotationMovesEyePos = false;
                ent->client->campaignLinkUseTagAnglesForViewAngles = false;
                ent->client->campaignPrevLinkAnglesSet = false;
                ent->client->campaignLinkDoCollision = false;
                ent->client->campaignLinkAnglesFrac = 0.0f;
                ent->client->campaignLinkBlendActive = false;
                ent->client->campaignViewClampLerpActive = false;
                ent->client->ps.pm_flags &= ~0x1000000u;
            }
        }
        Scr_SetString(&tagInfo->name, 0);
        MT_Free((byte *)tagInfo, sizeof(tagInfo_s));
    }
}

void __cdecl G_UpdateTagInfo(gentity_s *ent, int bParentHasDObj)
{
    tagInfo_s *tagInfo; // [esp+0h] [ebp-4h]

    tagInfo = ent->tagInfo;
    if (!tagInfo)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 853, 0, "%s", "tagInfo");
    if (tagInfo->name)
    {
        if (!bParentHasDObj || (tagInfo->index = SV_DObjGetBoneIndex(tagInfo->parent, tagInfo->name), tagInfo->index < 0))
        {
            if (DB_IsIW4CampaignSession() && Dvar_GetBool("iw4_campaignPlayerDiagnostics"))
                Com_Printf(CON_CHANNEL_SERVER,
                    "IW4 campaign tag lost: time=%d entity=%d parent=%d hasDObj=%d tag='%s' index=%d "
                    "origin=[%.2f %.2f %.2f].\n", level.time, ent->s.number, tagInfo->parent->s.number,
                    bParentHasDObj, SL_ConvertToString(tagInfo->name), tagInfo->index,
                    ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2]);
            G_EntUnlink(ent);
        }
    }
    else
    {
        tagInfo->index = -1;
    }
}

void __cdecl G_UpdateTagInfoOfChildren(gentity_s *parent, int bHasDObj)
{
    gentity_s *next; // [esp+0h] [ebp-8h]
    gentity_s *ent; // [esp+4h] [ebp-4h]

    for (ent = parent->tagChildren; ent; ent = next)
    {
        next = ent->tagInfo->next;
        G_UpdateTagInfo(ent, bHasDObj);
    }
}

void __cdecl G_CalcTagParentAxis(gentity_s *ent, float (*parentAxis)[3])
{
    float *currentOrigin; // [esp+Ch] [ebp-C4h]
    float v3; // [esp+24h] [ebp-ACh]
    float v4; // [esp+28h] [ebp-A8h]
    float v5; // [esp+2Ch] [ebp-A4h]
    float v6; // [esp+30h] [ebp-A0h]
    float result[3]; // [esp+34h] [ebp-9Ch] BYREF
    float v8; // [esp+40h] [ebp-90h]
    float v9; // [esp+44h] [ebp-8Ch]
    float v10; // [esp+48h] [ebp-88h]
    float v11; // [esp+4Ch] [ebp-84h]
    float v12; // [esp+50h] [ebp-80h]
    float *v13; // [esp+68h] [ebp-68h]
    float *v14; // [esp+6Ch] [ebp-64h]
    tagInfo_s *tagInfo; // [esp+70h] [ebp-60h]
    float tempAxis[4][3]; // [esp+74h] [ebp-5Ch] BYREF
    gentity_s *parent; // [esp+A4h] [ebp-2Ch]
    DObjAnimMat *mat; // [esp+A8h] [ebp-28h]
    float axis[3][3]; // [esp+ACh] [ebp-24h] BYREF

    tagInfo = ent->tagInfo;
    if (!tagInfo)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 904, 0, "%s", "tagInfo");
    parent = tagInfo->parent;
    if (!parent)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 906, 0, "%s", "parent");
    if (tagInfo->index < 0)
    {
        AnglesToAxis(parent->r.currentAngles, parentAxis);
        currentOrigin = parent->r.currentOrigin;
        (*parentAxis)[9] = parent->r.currentOrigin[0];
        (*parentAxis)[10] = currentOrigin[1];
        (*parentAxis)[11] = currentOrigin[2];
    }
    else
    {
        AnglesToAxis(parent->r.currentAngles, tempAxis);
        v13 = tempAxis[3];
        v14 = parent->r.currentOrigin;
        tempAxis[3][0] = parent->r.currentOrigin[0];
        tempAxis[3][1] = parent->r.currentOrigin[1];
        tempAxis[3][2] = parent->r.currentOrigin[2];
        {
            PROF_SCOPED("G_CalcTagParentAxis");
            G_DObjCalcBone(parent, tagInfo->index);
        }
        mat = &SV_DObjGetMatrixArray(parent)[tagInfo->index];
        if ((COERCE_UNSIGNED_INT(mat->quat[0]) & 0x7F800000) == 0x7F800000
            || (COERCE_UNSIGNED_INT(mat->quat[1]) & 0x7F800000) == 0x7F800000
            || (COERCE_UNSIGNED_INT(mat->quat[2]) & 0x7F800000) == 0x7F800000
            || (COERCE_UNSIGNED_INT(mat->quat[3]) & 0x7F800000) == 0x7F800000)
        {
            MyAssertHandler(
                "c:\\trees\\cod3\\src\\bgame\\../xanim/xanim_public.h",
                432,
                0,
                "%s",
                "!IS_NAN((mat->quat)[0]) && !IS_NAN((mat->quat)[1]) && !IS_NAN((mat->quat)[2]) && !IS_NAN((mat->quat)[3])");
        }
        if ((COERCE_UNSIGNED_INT(mat->transWeight) & 0x7F800000) == 0x7F800000)
            MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../xanim/xanim_public.h", 433, 0, "%s", "!IS_NAN(mat->transWeight)");
        Vec3Scale(mat->quat, mat->transWeight, result);
        v11 = result[0] * mat->quat[0];
        v4 = result[0] * mat->quat[1];
        v9 = result[0] * mat->quat[2];
        v12 = result[0] * mat->quat[3];
        v3 = result[1] * mat->quat[1];
        v10 = result[1] * mat->quat[2];
        v8 = result[1] * mat->quat[3];
        v5 = result[2] * mat->quat[2];
        v6 = result[2] * mat->quat[3];
        axis[0][0] = 1.0 - (v3 + v5);
        axis[0][1] = v4 + v6;
        axis[0][2] = v9 - v8;
        axis[1][0] = v4 - v6;
        axis[1][1] = 1.0 - (v11 + v5);
        axis[1][2] = v10 + v12;
        axis[2][0] = v9 + v8;
        axis[2][1] = v10 - v12;
        axis[2][2] = 1.0 - (v11 + v3);
        MatrixMultiply(axis, *(const mat3x3*)&tempAxis, *(mat3x3*)parentAxis);
        MatrixTransformVector43(mat->trans, tempAxis, &(*parentAxis)[9]);

#if defined(KISAK_UNIFIED_RUNTIME)
        // A PlayerLinkToDelta camera derives its view-height direction from
        // this animated tag basis. Capture the first few matrices for the
        // IW4 opening scene so an invalid pose can be distinguished from a
        // camera interpolation or collision problem.
        if (ent->s.number == 0 && DB_IsIW4CampaignSession()
            && Dvar_GetBool("iw4_campaignPlayerDiagnostics"))
        {
            static unsigned int iw4PlayerLinkAxisSamples = 0;
            if (iw4PlayerLinkAxisSamples < 20)
            {
                ++iw4PlayerLinkAxisSamples;
                Com_Printf(CON_CHANNEL_SERVER,
                    "IW4 campaign PlayerLink tag basis %u: time=%d player=%d parent=%d tag='%s' bone=%d quat=[%.6f %.6f %.6f %.6f] transWeight=%.6f boneTrans=[%.3f %.3f %.3f] parentAngles=[%.2f %.2f %.2f] worldAxis0=[%.3f %.3f %.3f] worldAxis1=[%.3f %.3f %.3f] worldAxis2=[%.3f %.3f %.3f] axisLengths=[%.3f %.3f %.3f] tagOrigin=[%.3f %.3f %.3f].\n",
                    iw4PlayerLinkAxisSamples, level.time, ent->s.number, parent->s.number,
                    tagInfo->name ? SL_ConvertToString(tagInfo->name) : "<none>", tagInfo->index,
                    mat->quat[0], mat->quat[1], mat->quat[2], mat->quat[3], mat->transWeight,
                    mat->trans[0], mat->trans[1], mat->trans[2],
                    parent->r.currentAngles[0], parent->r.currentAngles[1], parent->r.currentAngles[2],
                    parentAxis[0][0], parentAxis[0][1], parentAxis[0][2],
                    parentAxis[1][0], parentAxis[1][1], parentAxis[1][2],
                    parentAxis[2][0], parentAxis[2][1], parentAxis[2][2],
                    Vec3Length(parentAxis[0]), Vec3Length(parentAxis[1]), Vec3Length(parentAxis[2]),
                    parentAxis[3][0], parentAxis[3][1], parentAxis[3][2]);
            }
        }
#endif
    }

}

void __cdecl G_CalcTagParentRelAxis(gentity_s *ent, float (*parentRelAxis)[3])
{
    tagInfo_s *tagInfo = ent ? ent->tagInfo : nullptr;
    if (!tagInfo)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 962, 0, "%s", "tagInfo");

    float parentAxis[4][3];
    G_CalcTagParentAxis(ent, parentAxis);
    MatrixMultiply43(tagInfo->parentInvAxis, (const mat4x3 &)parentAxis, (mat4x3 &)*parentRelAxis);
}

void __cdecl G_CalcTagAxis(gentity_s *ent, int bAnglesOnly)
{
    tagInfo_s *tagInfo; // [esp+8h] [ebp-94h]
    float invParentAxis[4][3]; // [esp+Ch] [ebp-90h] BYREF
    float parentAxis[4][3]; // [esp+3Ch] [ebp-60h] BYREF
    float axis[4][3]; // [esp+6Ch] [ebp-30h] BYREF

    G_CalcTagParentAxis(ent, parentAxis);
    AnglesToAxis(ent->r.currentAngles, axis);
    tagInfo = ent->tagInfo;
    if (!tagInfo)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 965, 0, "%s", "tagInfo");
    if (bAnglesOnly)
    {
        MatrixTranspose(*(const mat3x3*)&parentAxis, *(mat3x3*)&invParentAxis);
        MatrixMultiply(*(const mat3x3*)&axis, *(const mat3x3*)&invParentAxis, *(mat3x3*)&tagInfo->axis);
    }
    else
    {
        MatrixInverseOrthogonal43(parentAxis, invParentAxis);
        axis[3][0] = ent->r.currentOrigin[0];
        axis[3][1] = ent->r.currentOrigin[1];
        axis[3][2] = ent->r.currentOrigin[2];
        MatrixMultiply43(axis, invParentAxis, tagInfo->axis);
    }
}

static float G_IW4Campaign_TransitionProgress(float startTime, float duration, float accel, float decel);

void __cdecl G_UpdateIW3CampaignViewAngleClamp(gclient_s *client, const float *worldAnglesCenter)
{
    if (!client || !worldAnglesCenter)
        return;

    float minClamp[2];
    float maxClamp[2];
    Vec2Copy(client->campaignLinkAnglesMinClamp, minClamp);
    Vec2Copy(client->campaignLinkAnglesMaxClamp, maxClamp);

    if (DB_IsIW4CampaignSession() && client->campaignViewClampLerpActive)
    {
        const float progress = G_IW4Campaign_TransitionProgress(client->campaignViewClampLerpStartTime,
            client->campaignViewClampLerpDuration, client->campaignViewClampLerpAccel,
            client->campaignViewClampLerpDecel);
        for (int axis = 0; axis < 2; ++axis)
        {
            minClamp[axis] = client->campaignViewClampLerpFromMin[axis]
                + (client->campaignLinkAnglesMinClamp[axis] - client->campaignViewClampLerpFromMin[axis]) * progress;
            maxClamp[axis] = client->campaignViewClampLerpFromMax[axis]
                + (client->campaignLinkAnglesMaxClamp[axis] - client->campaignViewClampLerpFromMax[axis]) * progress;
        }
        if (progress >= 1.0f)
            client->campaignViewClampLerpActive = false;
    }

    for (int axis = 0; axis < 2; ++axis)
    {
        const float range = (maxClamp[axis] - minClamp[axis]) * 0.5f;
        client->ps.viewAngleClampRange[axis] = range;
        client->ps.viewAngleClampBase[axis] = AngleNormalize360(worldAnglesCenter[axis] + maxClamp[axis] - range);
    }
}

void __cdecl G_SetIW4CampaignViewAngleClampLerp(gclient_s *client, float duration, float accel, float decel,
    const float minClamp[2], const float maxClamp[2])
{
    if (!client || !minClamp || !maxClamp)
        return;

    float fromMin[2];
    float fromMax[2];
    if (client->campaignViewClampLerpActive)
    {
        const float progress = G_IW4Campaign_TransitionProgress(client->campaignViewClampLerpStartTime,
            client->campaignViewClampLerpDuration, client->campaignViewClampLerpAccel,
            client->campaignViewClampLerpDecel);
        for (int axis = 0; axis < 2; ++axis)
        {
            fromMin[axis] = client->campaignViewClampLerpFromMin[axis]
                + (client->campaignLinkAnglesMinClamp[axis] - client->campaignViewClampLerpFromMin[axis]) * progress;
            fromMax[axis] = client->campaignViewClampLerpFromMax[axis]
                + (client->campaignLinkAnglesMaxClamp[axis] - client->campaignViewClampLerpFromMax[axis]) * progress;
        }
    }
    else
    {
        Vec2Copy(client->campaignLinkAnglesMinClamp, fromMin);
        Vec2Copy(client->campaignLinkAnglesMaxClamp, fromMax);
    }

    Vec2Copy(fromMin, client->campaignViewClampLerpFromMin);
    Vec2Copy(fromMax, client->campaignViewClampLerpFromMax);
    Vec2Copy(minClamp, client->campaignLinkAnglesMinClamp);
    Vec2Copy(maxClamp, client->campaignLinkAnglesMaxClamp);
    client->campaignViewClampLerpStartTime = static_cast<float>(level.time) * 0.001f;
    client->campaignViewClampLerpDuration = duration;
    client->campaignViewClampLerpAccel = accel;
    client->campaignViewClampLerpDecel = decel;
    client->campaignViewClampLerpActive = duration > 0.001f;
}

static float G_IW4Campaign_TransitionProgress(float startTime, float duration, float accel, float decel)
{
    if (duration <= 0.001f)
        return 1.0f;

    const float denominator = (2.0f * duration) - accel - decel;
    if (denominator <= 0.0f)
        return 1.0f;

    float elapsed = static_cast<float>(level.time) * 0.001f - startTime;
    if (elapsed < 0.0f)
        elapsed = 0.0f;

    // Integrate the retail acceleration, cruise, and deceleration profile.
    const float scale = 2.0f / denominator;
    float progress = 0.0f;
    if (accel > 0.0f)
    {
        const float accelElapsed = elapsed < accel ? elapsed : accel;
        progress += (accelElapsed * accelElapsed) * (scale / (2.0f * accel));
    }

    float cruiseDuration = duration - accel - decel;
    if (cruiseDuration < 0.0f)
        cruiseDuration = 0.0f;
    float cruiseElapsed = elapsed - accel;
    if (cruiseElapsed < 0.0f)
        cruiseElapsed = 0.0f;
    if (cruiseElapsed > cruiseDuration)
        cruiseElapsed = cruiseDuration;
    progress += cruiseElapsed * scale;

    if (decel > 0.0f)
    {
        float decelElapsed = elapsed - (duration - decel);
        if (decelElapsed < 0.0f)
            decelElapsed = 0.0f;
        if (decelElapsed > decel)
            decelElapsed = decel;
        progress += (decelElapsed - (decelElapsed * decelElapsed) / (2.0f * decel)) * scale;
    }

    if (progress < 0.0f)
        return 0.0f;
    if (progress > 1.0f)
        return 1.0f;
    return progress;
}

static float G_IW4Campaign_PlayerLinkBlendProgress(const gclient_s *client)
{
    return G_IW4Campaign_TransitionProgress(client->campaignLinkBlendStartTime,
        client->campaignLinkBlendDuration, client->campaignLinkBlendAccel, client->campaignLinkBlendDecel);
}

void __cdecl G_SetFixedLink(gentity_s *ent, int eAngles)
{
    tagInfo_s *tagInfo;
    float parentAxis[4][3];
    float axis[4][3];

    G_CalcTagParentAxis(ent, parentAxis);
    tagInfo = ent->tagInfo;
    if (!tagInfo)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 995, 0, "%s", "tagInfo");

    // CoD4 SP carries player-link view rotation, clamp, and eye offset in
    // gclient_s. T4 scripted first-person attachments use the same tag-space
    // contract, while ordinary MP retains its native player-link path.
    if (eAngles == 2 && ent->client
        && (DB_IsIW3CampaignSession() || DB_IsIW4CampaignSession() || DB_IsT4CoopSession()))
    {
        gclient_s *client = ent->client;
        playerState_s *ps = &client->ps;
        float linkedAngles[3];

        AxisToAngles(*(const mat3x3 *)&parentAxis, linkedAngles);
        if (client->campaignLinkAnglesLocked)
        {
            for (int i = 0; i < 3; ++i)
            {
                const float delta = AngleNormalize180(linkedAngles[i] - ps->viewangles[i]);
                ps->delta_angles[i] += delta;
                ps->viewangles[i] += delta;
            }
        }
        else
        {
            G_UpdateIW3CampaignViewAngleClamp(client, linkedAngles);
            float linkChangeQuat[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

            if (DB_IsIW4CampaignSession() && client->campaignLinkBlendActive)
            {
                const float progress = G_IW4Campaign_PlayerLinkBlendProgress(client);
                float worldQuat[4];
                AxisToQuat(parentAxis, worldQuat);
                QuatInverse(worldQuat, client->campaignPrevLinkedInvQuat);
                client->campaignPrevLinkAnglesSet = true;

                for (int i = 0; i < 2; ++i)
                {
                    const float targetDelta = AngleNormalize180(
                        linkedAngles[i] - client->campaignLinkBlendStartAngles[i]);
                    const float blendedAngle = client->campaignLinkBlendStartAngles[i]
                        + targetDelta * progress;
                    const float delta = AngleNormalize180(blendedAngle - ps->viewangles[i]);
                    ps->delta_angles[i] += delta;
                    ps->viewangles[i] += delta;
                }

                if (progress >= 1.0f)
                    client->campaignLinkBlendActive = false;
            }
            else
            {
                float worldQuat[4];
                float identityQuat[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
                float viewMat[3][3];
                float viewQuat[4];
                float newViewQuat[4];
                float newViewMat[3][3];
                float newViewAngles[3];

                AxisToQuat(parentAxis, worldQuat);
                if (client->campaignPrevLinkAnglesSet)
                {
                    QuatMultiply(client->campaignPrevLinkedInvQuat, worldQuat, linkChangeQuat);
                    QuatInverse(worldQuat, client->campaignPrevLinkedInvQuat);
                    QuatLerp(identityQuat, linkChangeQuat, client->campaignLinkAnglesFrac, linkChangeQuat);
                }
                else
                {
                    client->campaignPrevLinkAnglesSet = true;
                    QuatInverse(worldQuat, client->campaignPrevLinkedInvQuat);
                    memcpy(linkChangeQuat, identityQuat, sizeof(linkChangeQuat));
                }

                AnglesToAxis(ps->viewangles, viewMat);
                AxisToQuat(viewMat, viewQuat);
                QuatMultiply(viewQuat, linkChangeQuat, newViewQuat);
                QuatToAxis(newViewQuat, (mat3x3&)newViewMat);
                AxisToAngles(*(const mat3x3 *)&newViewMat, newViewAngles);
                for (int i = 0; i < 2; ++i)
                {
                    const float delta = AngleNormalize180(newViewAngles[i] - ps->viewangles[i]);
                    ps->delta_angles[i] += delta;
                    ps->viewangles[i] += delta;
                }
            }

            if (client->campaignLinkUseTagAnglesForViewAngles)
            {
                Vec3Copy(linkedAngles, client->campaignLinkAngles);
            }
            else
            {
                float relativeMat[3][3];
                float relativeQuat[4];
                float newRelativeQuat[4];
                AnglesToAxis(client->campaignLinkAngles, relativeMat);
                AxisToQuat(relativeMat, relativeQuat);
                QuatMultiply(relativeQuat, linkChangeQuat, newRelativeQuat);
                QuatToAxis(newRelativeQuat, (mat3x3&)relativeMat);
                AxisToAngles((const mat3x3&)relativeMat, client->campaignLinkAngles);
            }
        }

        if (client->campaignLinkRotationMovesEyePos)
        {
            float localViewOff[3] = { 0.0f, 0.0f, ps->viewHeightCurrent };
            float worldViewOff[3];
            MatrixTransformVector43(localViewOff, parentAxis, worldViewOff);
            worldViewOff[2] -= ps->viewHeightCurrent;
            Vec3Copy(worldViewOff, ent->r.currentOrigin);
        }
        else
        {
            Vec3Copy(parentAxis[3], ent->r.currentOrigin);
        }
    }
    else if (eAngles)
    {
        if (eAngles == 1)
        {
            MatrixMultiply43(tagInfo->axis, parentAxis, axis);
            Vec3Copy(axis[3], ent->r.currentOrigin);
            ent->r.currentAngles[1] = vectoyaw(axis[0]);
        }
        else if (eAngles == 2)
        {
            MatrixTransformVector43(tagInfo->axis[3], parentAxis, axis[3]);
            Vec3Copy(axis[3], ent->r.currentOrigin);
        }
    }
    else
    {
        MatrixMultiply43(tagInfo->axis, parentAxis, axis);
        Vec3Copy(axis[3], ent->r.currentOrigin);
        AxisToAngles(*(const mat3x3 *)&axis, ent->r.currentAngles);
    }
}

void __cdecl G_GeneralLink(gentity_s *ent)
{
    if (!ent->tagInfo)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1026, 0, "%s", "ent->tagInfo");
    G_SetFixedLink(ent, 0);
    G_SetOrigin(ent, ent->r.currentOrigin);
    G_SetAngle(ent, ent->r.currentAngles);
    ent->s.lerp.pos.trType = TR_INTERPOLATE;
    ent->s.lerp.pos.trDelta[0] = 0.0;
    ent->s.lerp.pos.trDelta[1] = 0.0;
    ent->s.lerp.pos.trDelta[2] = 0.0;
    ent->s.lerp.pos.trTime = 0;
    ent->s.lerp.pos.trDuration = 0;
    ent->s.lerp.apos.trType = TR_INTERPOLATE;
    ent->s.lerp.apos.trDelta[0] = 0.0;
    ent->s.lerp.apos.trDelta[1] = 0.0;
    ent->s.lerp.apos.trDelta[2] = 0.0;
    ent->s.lerp.apos.trTime = 0;
    ent->s.lerp.apos.trDuration = 0;
    // TR_INTERPOLATE uses the trajectory bases for gameplay interpolation.
    // Carry fixed-link local translation and Euler orientation in its unused
    // deltas, under a type-specific snapshot marker.
    if (DB_IsIW3CampaignSession() && (ent->s.eType == ET_SCRIPTMOVER || ent->s.eType == ET_MG42))
    {
        const auto *link = ent->tagInfo;
        auto &state = ent->s.lerp;
        state.u.anonymous.data[6] = 0;
        if (link->parent && link->parent->s.number >= 0 && link->parent->s.number < 0x800
            && link->index >= 0 && link->index < 0x100)
        {
            state.u.anonymous.data[6] = static_cast<int>(IW3_CAMPAIGN_LINK_TAG_SIGNATURE
                | (static_cast<uint32_t>(link->parent->s.number) << 8)
                | static_cast<uint32_t>(link->index));
            Vec3Copy(link->axis[3], state.pos.trDelta);
            AxisToAngles(*(const mat3x3 *)link->axis, state.apos.trDelta);
        }
    }
    SV_LinkEntity(ent);
}

void __cdecl G_SafeDObjFree(gentity_s *ent)
{
    Com_SafeServerDObjFree(ent->s.number);
}

int __cdecl G_DObjUpdateServerTime(gentity_s *ent, int bNotify)
{
    float dtime; // [esp+8h] [ebp-4h]

    dtime = (double)level.frametime * EQUAL_EPSILON;
    return SV_DObjUpdateServerTime(ent, dtime, bNotify);
}

void __cdecl G_DObjCalcPose(gentity_s *ent, int *partBits)
{
    void(__cdecl * controller)(const gentity_s *, int *); // [esp+0h] [ebp-8h]
    DObj_s *obj; // [esp+4h] [ebp-4h]

    obj = Com_GetServerDObj(ent->s.number);
    iassert(obj);
    if (!SV_DObjCreateSkelForBones(obj, partBits))
    {
        controller = entityHandlers[ent->handler].controller;
        if (controller)
            controller(ent, partBits);
        DObjCalcSkel(obj, partBits);
    }
}

void __cdecl G_DObjCalcBone(const gentity_s *ent, int boneIndex)
{
    void(__cdecl * controller)(const gentity_s *, int *); // [esp+0h] [ebp-18h]
    DObj_s *obj; // [esp+4h] [ebp-14h]
    int partBits[DOBJ_MAX_PART_BITS];

    obj = Com_GetServerDObj(ent->s.number);
    if (!obj)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1103, 0, "%s", "obj");
    if (!SV_DObjCreateSkelForBone(obj, boneIndex))
    {
        DObjGetHierarchyBits(obj, boneIndex, partBits);
        controller = entityHandlers[ent->handler].controller;
        if (controller)
            controller(ent, partBits);
        DObjCalcSkel(obj, partBits);
    }
}

DObjAnimMat *__cdecl G_DObjGetLocalTagMatrix(gentity_s *ent, uint32_t tagName)
{
    int boneIndex; // [esp+30h] [ebp-8h]

    boneIndex = SV_DObjGetBoneIndex(ent, tagName);
    if (boneIndex < 0)
        return 0;

    {
        PROF_SCOPED("G_DObjGetLocalTagMatrix");
        G_DObjCalcBone(ent, boneIndex);
    }

    return &SV_DObjGetMatrixArray(ent)[boneIndex];
}

int __cdecl G_DObjGetWorldTagMatrix(gentity_s *ent, uint32_t tagName, mat4x3 &tagMat)
{
    float v4; // [esp+1Ch] [ebp-90h]
    float v5; // [esp+20h] [ebp-8Ch]
    float v6; // [esp+24h] [ebp-88h]
    float v7; // [esp+28h] [ebp-84h]
    float result[3]; // [esp+2Ch] [ebp-80h] BYREF
    float v9; // [esp+38h] [ebp-74h]
    float v10; // [esp+3Ch] [ebp-70h]
    float v11; // [esp+40h] [ebp-6Ch]
    float v12; // [esp+44h] [ebp-68h]
    float v13; // [esp+48h] [ebp-64h]
    float *v14; // [esp+4Ch] [ebp-60h]
    float *currentOrigin; // [esp+50h] [ebp-5Ch]
    mat4x3 ent_axis; // [esp+54h] [ebp-58h] BYREF
    DObjAnimMat *mat; // [esp+84h] [ebp-28h]
    float axis[3][3]; // [esp+88h] [ebp-24h] BYREF

    mat = G_DObjGetLocalTagMatrix(ent, tagName);
    if (!mat)
        return 0;
    AnglesToAxis(ent->r.currentAngles, ent_axis);
    v14 = ent_axis[3];
    currentOrigin = ent->r.currentOrigin;
    ent_axis[3][0] = ent->r.currentOrigin[0];
    ent_axis[3][1] = ent->r.currentOrigin[1];
    ent_axis[3][2] = ent->r.currentOrigin[2];
    
    iassert(!IS_NAN(mat->quat[0]) && !IS_NAN(mat->quat[1]) && !IS_NAN(mat->quat[2]) && !IS_NAN(mat->quat[3]));
    iassert(!IS_NAN(mat->transWeight));

    Vec3Scale(mat->quat, mat->transWeight, result);

    v12 = result[0] * mat->quat[0];
    v5 = result[0] * mat->quat[1];
    v10 = result[0] * mat->quat[2];
    v13 = result[0] * mat->quat[3];
    v4 = result[1] * mat->quat[1];
    v11 = result[1] * mat->quat[2];
    v9 = result[1] * mat->quat[3];
    v6 = result[2] * mat->quat[2];
    v7 = result[2] * mat->quat[3];

    axis[0][0] = 1.0 - (v4 + v6);
    axis[0][1] = v5 + v7;
    axis[0][2] = v10 - v9;
    axis[1][0] = v5 - v7;
    axis[1][1] = 1.0 - (v12 + v6);
    axis[1][2] = v11 + v13;
    axis[2][0] = v10 + v9;
    axis[2][1] = v11 - v13;
    axis[2][2] = 1.0 - (v12 + v4);

    MatrixMultiply(axis, *(const mat3x3*)&ent_axis, *(mat3x3*)&tagMat);
    MatrixTransformVector43(mat->trans, ent_axis, tagMat[3]);

    return 1;
}

int __cdecl G_DObjGetWorldTagPos(gentity_s *ent, uint32_t tagName, float *pos)
{
    float ent_axis[4][3]; // [esp+8h] [ebp-34h] BYREF
    DObjAnimMat *mat; // [esp+38h] [ebp-4h]

    mat = G_DObjGetLocalTagMatrix(ent, tagName);
    if (!mat)
        return 0;
    AnglesToAxis(ent->r.currentAngles, ent_axis);
    ent_axis[3][0] = ent->r.currentOrigin[0];
    ent_axis[3][1] = ent->r.currentOrigin[1];
    ent_axis[3][2] = ent->r.currentOrigin[2];
    MatrixTransformVector43(mat->trans, ent_axis, pos);
    return 1;
}

void __cdecl G_DObjGetWorldTagPos_CheckTagExists(const gentity_s *ent, uint32_t tagName, float *pos)
{
    if (G_DObjGetWorldTagPos(const_cast<gentity_s *>(ent), tagName, pos))
        return;

    const DObj_s *serverDObj = Com_GetServerDObj(ent->s.number);
    if (serverDObj && DObjGetNumModels(serverDObj) && DObjGetName(serverDObj))
    {
        Com_Error(ERR_DROP, "Missing tag [%s] on entity [%d] (%s)\n",
            SL_ConvertToString(tagName), ent->s.number, DObjGetName(serverDObj));
    }
    Com_Error(ERR_DROP, "Missing tag [%s] on entity [%d]\n",
        SL_ConvertToString(tagName), ent->s.number);
}

DObjAnimMat *__cdecl G_DObjGetLocalBoneIndexMatrix(gentity_s *ent, int boneIndex)
{
    {
        PROF_SCOPED("G_DObjGetLocalTagMatrix");
        G_DObjCalcBone(ent, boneIndex);
    }
    return &SV_DObjGetMatrixArray(ent)[boneIndex];
}

void __cdecl G_DObjGetWorldBoneIndexPos(gentity_s *ent, int boneIndex, float *pos)
{
    float ent_axis[4][3]; // [esp+8h] [ebp-34h] BYREF
    DObjAnimMat *mat; // [esp+38h] [ebp-4h]

    mat = G_DObjGetLocalBoneIndexMatrix(ent, boneIndex);
    AnglesToAxis(ent->r.currentAngles, ent_axis);
    ent_axis[3][0] = ent->r.currentOrigin[0];
    ent_axis[3][1] = ent->r.currentOrigin[1];
    ent_axis[3][2] = ent->r.currentOrigin[2];
    MatrixTransformVector43(mat->trans, ent_axis, pos);
}

void __cdecl G_DObjGetWorldBoneIndexMatrix(gentity_s *ent, int boneIndex, float (*tagMat)[3])
{
    float v3; // [esp+1Ch] [ebp-90h]
    float v4; // [esp+20h] [ebp-8Ch]
    float v5; // [esp+24h] [ebp-88h]
    float v6; // [esp+28h] [ebp-84h]
    float result[3]; // [esp+2Ch] [ebp-80h] BYREF
    float v8; // [esp+38h] [ebp-74h]
    float v9; // [esp+3Ch] [ebp-70h]
    float v10; // [esp+40h] [ebp-6Ch]
    float v11; // [esp+44h] [ebp-68h]
    float v12; // [esp+48h] [ebp-64h]
    float *v13; // [esp+4Ch] [ebp-60h]
    float *currentOrigin; // [esp+50h] [ebp-5Ch]
    float ent_axis[4][3]; // [esp+54h] [ebp-58h] BYREF
    DObjAnimMat *mat; // [esp+84h] [ebp-28h]
    float axis[3][3]; // [esp+88h] [ebp-24h] BYREF

    mat = G_DObjGetLocalBoneIndexMatrix(ent, boneIndex);
    AnglesToAxis(ent->r.currentAngles, ent_axis);
    v13 = ent_axis[3];
    currentOrigin = ent->r.currentOrigin;
    ent_axis[3][0] = ent->r.currentOrigin[0];
    ent_axis[3][1] = ent->r.currentOrigin[1];
    ent_axis[3][2] = ent->r.currentOrigin[2];
    if ((COERCE_UNSIGNED_INT(mat->quat[0]) & 0x7F800000) == 0x7F800000
        || (COERCE_UNSIGNED_INT(mat->quat[1]) & 0x7F800000) == 0x7F800000
        || (COERCE_UNSIGNED_INT(mat->quat[2]) & 0x7F800000) == 0x7F800000
        || (COERCE_UNSIGNED_INT(mat->quat[3]) & 0x7F800000) == 0x7F800000)
    {
        MyAssertHandler(
            "c:\\trees\\cod3\\src\\bgame\\../xanim/xanim_public.h",
            432,
            0,
            "%s",
            "!IS_NAN((mat->quat)[0]) && !IS_NAN((mat->quat)[1]) && !IS_NAN((mat->quat)[2]) && !IS_NAN((mat->quat)[3])");
    }
    if ((COERCE_UNSIGNED_INT(mat->transWeight) & 0x7F800000) == 0x7F800000)
        MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../xanim/xanim_public.h", 433, 0, "%s", "!IS_NAN(mat->transWeight)");
    Vec3Scale(mat->quat, mat->transWeight, result);
    v11 = result[0] * mat->quat[0];
    v4 = result[0] * mat->quat[1];
    v9 = result[0] * mat->quat[2];
    v12 = result[0] * mat->quat[3];
    v3 = result[1] * mat->quat[1];
    v10 = result[1] * mat->quat[2];
    v8 = result[1] * mat->quat[3];
    v5 = result[2] * mat->quat[2];
    v6 = result[2] * mat->quat[3];
    axis[0][0] = 1.0 - (v3 + v5);
    axis[0][1] = v4 + v6;
    axis[0][2] = v9 - v8;
    axis[1][0] = v4 - v6;
    axis[1][1] = 1.0 - (v11 + v5);
    axis[1][2] = v10 + v12;
    axis[2][0] = v9 + v8;
    axis[2][1] = v10 - v12;
    axis[2][2] = 1.0 - (v11 + v3);
    MatrixMultiply(axis, *(const mat3x3*)&ent_axis, *(mat3x3*)tagMat);
    MatrixTransformVector43(mat->trans, ent_axis, &(*tagMat)[9]);
}

gentity_s *__cdecl G_Find(gentity_s *from, int fieldofs, uint16_t match)
{
    uint16_t s; // [esp+0h] [ebp-4h]
    gentity_s *froma; // [esp+Ch] [ebp+8h]

    if (from)
        froma = from + 1;
    else
        froma = g_entities;
    while (froma < &g_entities[level.num_entities])
    {
        if (froma->r.inuse)
        {
            s = *(_WORD *)((char *)&froma->s.number + fieldofs);
            if (s)
            {
                if (s == match)
                    return froma;
            }
        }
        ++froma;
    }
    return 0;
}

void __cdecl G_InitGentity(gentity_s *e)
{
    e->nextFree = 0;
    e->r.inuse = 1;
    Scr_SetString(&e->classname, scr_const.noclass);
    e->s.number = e - g_entities;
    ScriptMover_ResetSlide(static_cast<uint32_t>(e->s.number));
    VEH_ResetT4CampaignSpeedSample(e->s.number);

    iassert(!e->r.ownerNum.isDefined());

    e->eventTime = 0;
    e->freeAfterEvent = 0;
    e->scripted = nullptr;
    e->angleLerpRate = 540.0f;
}

void __cdecl G_PrintEntities()
{
    const char *v0; // [esp+18h] [ebp-8h]
    int entityIndex; // [esp+1Ch] [ebp-4h]

    for (entityIndex = 0; entityIndex < level.num_entities; ++entityIndex)
    {
        if (g_entities[entityIndex].classname)
            v0 = SL_ConvertToString(g_entities[entityIndex].classname);
        else
            v0 = (char *)"";
        Com_Printf(
            CON_CHANNEL_SERVER,
            "%4i: '%s', origin: %f %f %f\n",
            entityIndex,
            v0,
            g_entities[entityIndex].r.currentOrigin[0],
            g_entities[entityIndex].r.currentOrigin[1],
            g_entities[entityIndex].r.currentOrigin[2]);
    }
}

gentity_s *__cdecl G_Spawn()
{
    gentity_s *e; // [esp+0h] [ebp-4h]

    e = level.firstFreeEnt;
    if (G_MaySpawnEntity(level.firstFreeEnt))
    {
        level.firstFreeEnt = level.firstFreeEnt->nextFree;
        if (!level.firstFreeEnt)
            level.lastFreeEnt = 0;
        e->nextFree = 0;
    }
    else
    {
        if (level.num_entities >= Com_EntityAllocationLimit())
        {
            G_PrintEntities();
            Com_Error(ERR_DROP, "G_Spawn: no free entities");
        }
        e = &level.gentities[level.num_entities++];
        SV_LocateGameData(level.gentities, level.num_entities, sizeof(gentity_s), &level.clients->ps, sizeof(gclient_s));
    }
    G_InitGentity(e);
    return e;
}

bool __cdecl G_MaySpawnEntity(gentity_s *e)
{
    if (!e)
        return 0;
    return level.time - e->eventTime >= 500 || level.num_entities >= Com_EntityAllocationLimit();
}

gentity_s *__cdecl G_SpawnPlayerClone()
{
    gentity_s *e; // [esp+0h] [ebp-8h]
    int flags; // [esp+4h] [ebp-4h]

    e = &level.gentities[level.currentPlayerClone + 64];
    level.currentPlayerClone = (level.currentPlayerClone + 1) % 8;
    flags = e->s.lerp.eFlags & 2 ^ 2;
    if (e->r.inuse)
        G_FreeEntity(e);
    G_InitGentity(e);
    // Player clone slots are reused. These event fields are not populated by
    // player corpse setup, so clear the previous occupant's replicated values.
    e->s.eventSequence = 0;
    memset(e->s.events, 0, sizeof(e->s.events));
    memset(e->s.eventParms, 0, sizeof(e->s.eventParms));
    e->s.eventParm = 0;
    e->s.lerp.eFlags = flags;
    return e;
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
gentity_s *__cdecl G_SpawnActorClone()
{
    constexpr int actorCloneBase = 72;
    constexpr int actorCloneCount = 8;
    iassert(level.num_entities >= actorCloneBase + actorCloneCount);

    gentity_s *ent = &level.gentities[actorCloneBase + level.currentActorClone];
    level.currentActorClone = (level.currentActorClone + 1) % actorCloneCount;
    const int flags = (ent->s.lerp.eFlags & 2) ^ 2;
    if (ent->r.inuse)
        G_FreeEntity(ent);
    G_InitGentity(ent);
    ent->s.lerp.eFlags = flags;
    return ent;
}
#endif

void __cdecl G_FreeEntityRefs(gentity_s *ed)
{
    gentity_s *other; // [esp+0h] [ebp-10h]
    gentity_s *othera; // [esp+0h] [ebp-10h]
    gclient_s *pClient; // [esp+4h] [ebp-Ch]
    int i; // [esp+8h] [ebp-8h]
    int ia; // [esp+8h] [ebp-8h]
    int ib; // [esp+8h] [ebp-8h]
    int entnum; // [esp+Ch] [ebp-4h]

    entnum = ed->s.number;
    if ((ed->flags & 0x400000) != 0)
    {
        for (i = 0; i < level.num_entities; ++i)
        {
            other = &g_entities[i];
            if (other->r.inuse
                && other->r.ownerNum.isDefined()
                && other->r.ownerNum.entnum() == entnum
                && other->s.eType == ET_MG42)
            {
                other->active = 0;
                break;
            }
        }
    }
    if ((ed->flags & 0x100000) != 0)
    {
        for (ia = 0; ia < level.num_entities; ++ia)
        {
            othera = &g_entities[ia];
            if (othera->r.inuse)
            {
                if (othera->s.groundEntityNum == entnum)
                    othera->s.groundEntityNum = ENTITYNUM_NONE;
            }
        }
    }
    if ((ed->flags & 0x200000) != 0)
    {
        for (ib = 0; ib < 64; ++ib)
        {
            if (g_entities[ib].r.inuse)
            {
                pClient = g_entities[ib].client;
                if (!pClient)
                    MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1473, 0, "%s", "pClient");
                if (pClient->ps.cursorHintEntIndex == entnum)
                    pClient->ps.cursorHintEntIndex = ENTITYNUM_NONE;
            }
        }
    }
    if ((ed->flags & 0x800000) != 0)
        Missile_FreeAttractorRefs(ed);
}

void __cdecl G_FreeEntity(gentity_s *ed)
{
    XAnimTree_s *tree; // [esp+0h] [ebp-8h]
    int useCount; // [esp+4h] [ebp-4h]

    if (ed && ed->s.number >= 0 && ed->s.number < MAX_GENTITIES)
        ScriptMover_ResetSlide(static_cast<uint32_t>(ed->s.number));
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsIW3CampaignSession())
        CampaignSpawnRecordFree(ed);
    // Keep the WaW actor-corpse table in sync with the reserved clone entity
    // pool. Corpses can be freed by clone reuse as well as by corpse eviction.
    if ((DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && static_cast<int>(ed->s.eType) == static_cast<int>(ET_T4_ACTOR_CORPSE))
        ActorCorpse_Free(ed);
#endif
    IW3Campaign_AnimScriptedStop(ed);
    Scr_SetString(&ed->lookAtText0, 0);
    Scr_SetString(&ed->lookAtText1, 0);
    Targ_RemoveMP(ed);
    G_EntUnlink(ed);
    while (ed->tagChildren)
        G_EntUnlink(ed->tagChildren);
    SV_UnlinkEntity(ed);
    tree = SV_DObjGetTree(ed);
    if (tree)
        XAnimClearTree(tree);
    Com_SafeServerDObjFree(ed->s.number);
    if (ed->pAnimTree)
    {
        Com_XAnimFreeSmallTree(ed->pAnimTree);
        ed->pAnimTree = nullptr;
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    // Match the shared SP entity teardown contract: actor-owned animation,
    // sentient state and pool ownership must be released before generic entity
    // cleanup clears the entity's remaining references.
    if (ed->actor)
    {
        Actor_Free(ed->actor);
        if (ed->actor)
            MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1445, 0, "%s", "ed->actor == NULL");
    }
#endif
    G_FreeEntityRefs(ed);
    if (ed->pTurretInfo)
    {
        if (!ed->pTurretInfo->inuse)
            MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1513, 0, "%s", "ed->pTurretInfo->inuse");
        G_FreeTurret(ed);
        if (ed->pTurretInfo)
            MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1515, 0, "%s", "ed->pTurretInfo == NULL");
    }
    if (ed->scr_vehicle)
    {
        G_VehFreeEntity(ed);
        if (ed->scr_vehicle)
            MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1522, 0, "%s", "ed->scr_vehicle == NULL");
    }
    if (ed->snd_wait.notifyString)
    {
        Scr_Notify(ed, ed->snd_wait.notifyString, 0);
        Scr_SetString(&ed->snd_wait.notifyString, 0);
    }
    if (ed->sentient)
        Sentient_Free(ed->sentient);
    if (ed->s.eType == ET_PLAYER_CORPSE)
        PlayerCorpse_Free(ed);
    EntHandleDissociate(ed);
    ed->r.ownerNum.setEnt(NULL);
    ed->parent.setEnt(NULL);
    ed->missileTargetEnt.setEnt(NULL);
    if (!ed->r.inuse)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1537, 0, "%s", "ed->r.inuse");
    Scr_FreeEntity(ed);
    if (ed->classname)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1540, 0, "%s", "ed->classname == 0");
    useCount = ed->useCount;
    memset((uint8_t *)ed, 0, sizeof(gentity_s));
    ed->eventTime = level.time;
    // T4 co-op and CoD4 campaign actor maps reserve 72-79 for actor corpse
    // clones, just as stock MP reserves 64-71 for player corpse clones.
    // G_SpawnActorClone reinitializes its slots directly, so keep them out of
    // the general spawn free list in every mode that uses actor corpses.
    const bool reserveActorCorpseClones = DB_IsT4CoopSession()
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS);
    const int firstReusableEntity = reserveActorCorpseClones ? 80 : 72;
    if (ed - level.gentities >= firstReusableEntity)
    {
        if (level.lastFreeEnt)
            level.lastFreeEnt->nextFree = ed;
        else
            level.firstFreeEnt = ed;
        level.lastFreeEnt = ed;
        ed->nextFree = 0;
    }
    ed->useCount = useCount + 1;
    if (ed->r.inuse)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1556, 0, "%s", "!ed->r.inuse");
}

void __cdecl G_FreeEntityDelay(gentity_s *ed)
{
    uint16_t hThread; // [esp+0h] [ebp-4h]

    if (!g_scr_data.delete_)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1570, 0, "%s", "g_scr_data.delete_");
    hThread = Scr_ExecEntThread(ed, g_scr_data.delete_, 0);
    Scr_FreeThread(hThread);
}

void __cdecl G_BroadcastEntity(gentity_s *ent)
{
    ent->r.svFlags = 8;
}

void __cdecl G_FreeEntityAfterEvent(gentity_s *ent)
{
    ent->freeAfterEvent = 1;
}

gentity_s *__cdecl G_TempEntity(const float *origin, int event)
{
    float snapped[3]; // [esp+Ch] [ebp-10h] BYREF
    gentity_s *e; // [esp+18h] [ebp-4h]

    e = G_Spawn();
    e->s.eType = event + 17;
    Scr_SetString(&e->classname, scr_const.tempEntity);
    e->eventTime = level.time;
    e->r.eventTime = level.time;
    e->freeAfterEvent = 1;
    snapped[0] = *origin;
    snapped[1] = origin[1];
    snapped[2] = origin[2];
    snapped[0] = (float)(int)snapped[0];
    snapped[1] = (float)(int)snapped[1];
    snapped[2] = (float)(int)snapped[2];
    G_SetOrigin(e, snapped);
    SV_LinkEntity(e);
    return e;
}

void __cdecl G_AddPredictableEvent(gentity_s *ent, entity_event_t event, uint32_t eventParm)
{
    if (ent->client)
        BG_AddPredictableEventToPlayerstate(event, eventParm, &ent->client->ps);
}

void __cdecl G_AddEvent(gentity_s *ent, uint32_t event, uint32_t eventParm)
{
    if (!event)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1713, 0, "%s", "event");
    if (event >= 0x100)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1714, 0, "event doesn't index 256\n\t%i not in [0, %i)", event, 256);
    if (eventParm >= 0xFF)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1715, 0, "%s", "eventParm < EVENT_PARM_MAX");
    if (ent->s.eType >= ET_EVENTS && !BG_IsT4ActorEntityType(ent->s.eType))
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1716, 0, "%s", "ent->s.eType < ET_EVENTS");
    if (ent->client)
    {
        ent->client->ps.events[ent->client->ps.eventSequence & 3] = event;
        ent->client->ps.eventParms[ent->client->ps.eventSequence & 3] = eventParm;
        ent->client->ps.eventSequence = (uint8_t)(ent->client->ps.eventSequence + 1);
    }
    else
    {
        ent->s.events[ent->s.eventSequence & 3] = event;
        ent->s.eventParms[ent->s.eventSequence & 3] = eventParm;
        ent->s.eventSequence = (uint8_t)(ent->s.eventSequence + 1);
    }
    ent->eventTime = level.time;
    ent->r.eventTime = level.time;
}

void __cdecl G_PlaySoundAlias(gentity_s *ent, uint16_t index)
{
    if (!ent)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1760, 0, "%s", "ent");
    if (index)
        G_AddEvent(ent, EV_SOUND_ALIAS, index);
}

void __cdecl G_RegisterSoundWait(gentity_s *ent, uint16_t index, uint32_t notifyString, int stoppable)
{
    if (!ent || !notifyString || !index)
        return;

    if (ent->snd_wait.notifyString)
    {
        const uint16_t oldNotify = ent->snd_wait.notifyString;
        Scr_Notify(ent, oldNotify, 0);
        if (!ent->snd_wait.stoppable || !stoppable)
        {
            Scr_Error(va("issued a second playsound with notification string before the first finished on entity %i",
                ent->s.number));
            return;
        }
    }

    Scr_SetString(&ent->snd_wait.notifyString, notifyString);
    ent->snd_wait.index = index;
    ent->snd_wait.stoppable = static_cast<uint8_t>(stoppable != 0);
    ent->snd_wait.duration = -1;
    ent->snd_wait.basetime = level.time;
}

void __cdecl G_PlaySoundAliasWithNotify(
    gentity_s *ent, uint16_t index, uint32_t notifyString, int stoppable, bool asMaster)
{
    if (!ent || !index)
        return;

    if (notifyString)
    {
        G_AddEvent(ent, asMaster ? EV_SOUND_ALIAS_NOTIFY_AS_MASTER : EV_SOUND_ALIAS_NOTIFY, index);
        G_RegisterSoundWait(ent, index, notifyString, stoppable);
    }
    else
    {
        G_AddEvent(ent, asMaster ? EV_SOUND_ALIAS_AS_MASTER : EV_SOUND_ALIAS, index);
    }
}

void __cdecl G_RunSoundWait(gentity_s *ent)
{
    if (!ent || !ent->snd_wait.notifyString)
        return;

    const int duration = ent->snd_wait.duration < 0 ? 5000 : ent->snd_wait.duration;
    if (level.time - ent->snd_wait.basetime < duration)
        return;

    const uint16_t notifyString = ent->snd_wait.notifyString;
    if (DB_IsIW3CampaignSession() && Dvar_GetBool("iw3_campaignDialogueDiagnostics"))
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 dialogue sound completion: entity=%u aliasIndex=%u duration=%d source=%s notify='%s'.\n",
            ent->s.number, ent->snd_wait.index, duration,
            ent->snd_wait.duration < 0 ? "fallback" : "client playback",
            SL_ConvertToString(notifyString));
        Com_FlushLogFile(true);
    }
    Scr_Notify(ent, notifyString, 0);
    Scr_SetString(&ent->snd_wait.notifyString, 0);
    ent->snd_wait.index = 0;
    ent->snd_wait.duration = 0;
}

int __cdecl G_AnimScriptSound(int client, snd_alias_list_t *aliasList)
{
    uint16_t v2;

    if (aliasList && aliasList->aliasName && aliasList->head
        && aliasList->head->subtitle && aliasList->head->subtitle[0]
        && DB_IsIW3CampaignSession()
        && Dvar_GetBool("iw3_campaignDialogueDiagnostics"))
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 dialogue animation sound request: alias='%s' entity=%d.\n",
            aliasList->aliasName, client);
        Com_FlushLogFile(true);
    }
    v2 = G_SoundAliasIndex((char *)aliasList->aliasName);
    G_PlaySoundAlias(&g_entities[client], v2);
    return 0;
}

void __cdecl G_SetOrigin(gentity_s *ent, const float *origin)
{
    ent->s.lerp.pos.trBase[0] = *origin;
    ent->s.lerp.pos.trBase[1] = origin[1];
    ent->s.lerp.pos.trBase[2] = origin[2];
    ent->s.lerp.pos.trType = TR_STATIONARY;
    ent->s.lerp.pos.trTime = 0;
    ent->s.lerp.pos.trDuration = 0;
    ent->s.lerp.pos.trDelta[0] = 0.0f;
    ent->s.lerp.pos.trDelta[1] = 0.0f;
    ent->s.lerp.pos.trDelta[2] = 0.0f;
    ent->r.currentOrigin[0] = *origin;
    ent->r.currentOrigin[1] = origin[1];
    ent->r.currentOrigin[2] = origin[2];
}

void __cdecl G_SetAngle(gentity_s *ent, const float *angle)
{
    ent->s.lerp.apos.trBase[0] = *angle;
    ent->s.lerp.apos.trBase[1] = angle[1];
    ent->s.lerp.apos.trBase[2] = angle[2];
    ent->s.lerp.apos.trType = TR_STATIONARY;
    ent->s.lerp.apos.trTime = 0;
    ent->s.lerp.apos.trDuration = 0;
    ent->s.lerp.apos.trDelta[0] = 0.0f;
    ent->s.lerp.apos.trDelta[1] = 0.0f;
    ent->s.lerp.apos.trDelta[2] = 0.0f;
    ent->r.currentAngles[0] = *angle;
    ent->r.currentAngles[1] = angle[1];
    ent->r.currentAngles[2] = angle[2];
}

void __cdecl G_SetConstString(uint16_t *to, char *from)
{
    Scr_SetString(to, 0);
    *to = SL_GetString(from, 0);
}

const char *__cdecl G_GetEntityTypeName(const gentity_s *ent)
{
    if (BG_IsT4ActorEntityType(ent->s.eType) || ent->s.eType == ET_T4_ACTOR_SPAWNER)
        return BG_GetEntityTypeName(ent->s.eType);
    if (ent->s.eType >= ET_EVENTS)
        MyAssertHandler(".\\game_mp\\g_utils_mp.cpp", 1870, 0, "%s", "(unsigned)ent->s.eType < ET_EVENTS");
    return entityTypeNames[ent->s.eType];
}

int __cdecl G_rand()
{
    return rand();
}

float __cdecl G_flrand(float min, float max)
{
    return (float)G_rand() * (max - min) / 32768.0f + min;
}

int __cdecl G_irand(int min, int max)
{
    return min + (max - min) * G_rand() / 0x8000;
}

float __cdecl G_random()
{
    return (float)G_rand() / 32768.0f;
}

float __cdecl G_crandom()
{
    return G_random() * 2.0f - 1.0f;
}

void __cdecl G_ReduceOriginError(float *origin, float *originError, double maxChange)
{
    const float errorLengthSq = originError[0] * originError[0]
        + originError[1] * originError[1] + originError[2] * originError[2];
    if (errorLengthSq == 0.0f)
        return;

    const float errorLength = sqrtf(errorLengthSq);
    if (errorLength <= static_cast<float>(maxChange))
    {
        for (int i = 0; i < 3; ++i)
        {
            origin[i] += originError[i];
            originError[i] = 0.0f;
        }
        return;
    }

    const float fraction = static_cast<float>(maxChange) / errorLength;
    for (int i = 0; i < 3; ++i)
    {
        const float remaining = originError[i];
        origin[i] += remaining * fraction;
        originError[i] = remaining * (1.0f - fraction);
    }
}

void __cdecl G_ReduceAnglesError(float *angles, float *anglesError, double maxChange)
{
    const float step = static_cast<float>(maxChange);
    for (int i = 0; i < 3; ++i)
    {
        if (anglesError[i] > step)
        {
            angles[i] += step;
            anglesError[i] -= step;
        }
        else if (anglesError[i] < -step)
        {
            angles[i] -= step;
            anglesError[i] += step;
        }
        else
        {
            angles[i] += anglesError[i];
            anglesError[i] = 0.0f;
        }
    }
}

