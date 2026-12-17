#include "actor_animapi.h"
#include "actor_state.h"
#include <script/scr_variable.h>
#include <script/scr_vm.h>
#include <script/scr_animtree.h>
#include "../game_mp/g_spawn_mp.h"
#include <script/scr_const.h>
#include <cstring>
#include "actor_orientation.h"
#include "actor_cover_mp.h"
#include <universal/com_math.h>
#include <universal/com_files.h>
#include <script/scr_stringlist.h>
#include "../game_mp/actor_mp.h"
#include "../../g_animscripted_mp.h"
#include "../../g_utils_mp.h"
#include <database/db_t4_oat_adapter.h>
#include "../../iw3_campaign_coop.h"
#include <qcommon/qcommon.h>

AnimScriptList *g_animScriptTable[MAX_AI_SPECIES] = {};

void IW3Campaign_WriteMeleeDiagnostic(const char *message)
{
    if (!message)
        return;
    char stampedMessage[1024];
    Com_sprintf(stampedMessage, sizeof(stampedMessage), "time %d %s", level.time, message);
    Com_Printf(CON_CHANNEL_AI, "%s\n", stampedMessage);
    const int file = FS_FOpenFileAppend("jsg_campaign_melee_diagnostics.log");
    if (file)
    {
        FS_Write(stampedMessage, static_cast<uint32_t>(strlen(stampedMessage)), file);
        FS_Write("\n", 1, file);
        FS_FCloseFile(file);
    }
}

namespace
{
    AnimScriptList s_jsgHumanAnimScripts{};
    AnimScriptList s_t4ZombieAnimScripts{};
    AnimScriptList s_t4DogAnimScripts{};
    XAnim_s *s_jsgGenericHumanAnimTree = nullptr;
    int s_jsgScriptedAnimInitHandle = 0;
    int s_jsgDogScriptedAnimInitHandle = 0;

    bool JSGActor_IsIW3CampaignScriptedActor(const actor_s *self)
    {
        if (!self || !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
            return false;

        return self->species == AI_SPECIES_HUMAN
            || self->species == AI_SPECIES_DOG
            || self->species == AI_SPECIES_ZOMBIE_DOG;
    }

    bool JSGActor_IsScriptedCampaignActor(const actor_s *self)
    {
        return self && (self->species == AI_SPECIES_ZOMBIE
            || JSGActor_IsIW3CampaignScriptedActor(self)
            || (self->species == AI_SPECIES_HUMAN
                && (DB_IsT4CoopSession() || DB_IsIW4CampaignSession()
                    || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))));
    }

    void JSGActor_LoadAnimScript(scr_animscript_t &slot, const char *filename, bool required = false)
    {
        slot.func = GScr_LoadScriptAndLabel(filename, "main", required ? 1 : 0);
        const char *name = strrchr(filename, '/');
        name = name ? name + 1 : filename;
        slot.name = static_cast<unsigned __int16>(Scr_AllocString(const_cast<char *>(name), 1));
    }
}

void JSGActor_CaptureGenericHumanAnimTree()
{
    s_jsgGenericHumanAnimTree = nullptr;
    if (!DB_IsT4CoopSession()
        && !DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        return;

    // Retain the content profile's generic human tree during script/animation
    // loading; Scr_FindAnimTree is unavailable after Scr_EndLoadAnimTrees().
    const scr_animtree_t tree = Scr_FindAnimTree("generic_human");
    if (!tree.anims)
        Com_Error(ERR_DROP, "Could not find %s actor animation tree '%s'",
            DB_IsT4CoopSession() ? "WaW" : "CoD4", "generic_human");
    s_jsgGenericHumanAnimTree = tree.anims;
}

XAnim_s *JSGActor_GetGenericHumanAnimTree()
{
    return s_jsgGenericHumanAnimTree;
}

int JSGActor_GetScriptedAnimInitHandle()
{
    return s_jsgScriptedAnimInitHandle;
}

int JSGActor_GetScriptedAnimInitHandleForSpecies(AISpecies species)
{
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && (species == AI_SPECIES_DOG || species == AI_SPECIES_ZOMBIE_DOG))
        return s_jsgDogScriptedAnimInitHandle;
    return s_jsgScriptedAnimInitHandle;
}

void JSGActor_LoadAnimScripts(bool loadHuman, bool loadZombie, bool loadDog)
{
    // Script handles belong to one Scr_BeginLoadScripts/Scr_EndLoadScripts
    // cycle. Rebuild the species tables for each map load, as BO1 SP does.
    s_jsgHumanAnimScripts = {};
    s_t4ZombieAnimScripts = {};
    s_t4DogAnimScripts = {};
    s_jsgScriptedAnimInitHandle = 0;
    s_jsgDogScriptedAnimInitHandle = 0;
    for (AnimScriptList *&scripts : g_animScriptTable)
        scripts = nullptr;

    struct AnimScriptEntry
    {
        scr_animscript_t AnimScriptList::*slot;
        const char *filename;
    };
    static const AnimScriptEntry humanScripts[] =
    {
        { &AnimScriptList::combat, "animscripts/combat" },
        { &AnimScriptList::concealment_crouch, "animscripts/concealment_crouch" },
        { &AnimScriptList::concealment_prone, "animscripts/concealment_prone" },
        { &AnimScriptList::concealment_stand, "animscripts/concealment_stand" },
        { &AnimScriptList::cover_arrival, "animscripts/cover_arrival" },
        { &AnimScriptList::cover_crouch, "animscripts/cover_crouch" },
        { &AnimScriptList::cover_left, "animscripts/cover_left" },
        { &AnimScriptList::cover_prone, "animscripts/cover_prone" },
        { &AnimScriptList::cover_right, "animscripts/cover_right" },
        { &AnimScriptList::cover_stand, "animscripts/cover_stand" },
        { &AnimScriptList::cover_wide_left, "animscripts/cover_wide_left" },
        { &AnimScriptList::cover_wide_right, "animscripts/cover_wide_right" },
        { &AnimScriptList::death, "animscripts/death" },
        { &AnimScriptList::grenade_return_throw, "animscripts/grenade_return_throw" },
        { &AnimScriptList::init, "animscripts/init" },
        { &AnimScriptList::pain, "animscripts/pain" },
        // The CoD4 retail raw script set has no animscripts/react.gsc, and the
        // actor runtime does not dispatch this table slot. Leave it empty
        // instead of probing for a file the campaign never shipped.
        { &AnimScriptList::move, "animscripts/move" },
        { &AnimScriptList::scripted, "animscripts/scripted" },
        { &AnimScriptList::stop, "animscripts/stop" },
        { &AnimScriptList::grenade_cower, "animscripts/grenade_cower" },
        { &AnimScriptList::flashed, "animscripts/flashed" },
    };

    if (loadHuman)
    {
        for (const AnimScriptEntry &entry : humanScripts)
            JSGActor_LoadAnimScript(s_jsgHumanAnimScripts.*entry.slot, entry.filename);
        g_animScriptTable[AI_SPECIES_HUMAN] = &s_jsgHumanAnimScripts;
        // CoD4 SP's human animscript table uses this same init label when an
        // actor enters AIS_SCRIPTEDANIM. Keep the campaign MP adapter on the
        // retail script path instead of substituting a WaW-only animation.
        s_jsgScriptedAnimInitHandle = GScr_LoadScriptAndLabel("animscripts/scripted", "init", 1);
    }

    if (loadZombie)
    {
        // BO1 SP keeps a species-specific zombie animation table and loads
        // only its combat/death/init/pain/move/scripted/stop scripts in
        // Zombies mode. WaW uses the same actor-animation contract with its
        // original generic animscripts; bind those real T4 scripts to the
        // zombie species without loading the campaign human or MP dog sets.
        static const AnimScriptEntry zombieScripts[] =
        {
            { &AnimScriptList::combat, "animscripts/combat" },
            { &AnimScriptList::death, "animscripts/death" },
            { &AnimScriptList::init, "animscripts/init" },
            { &AnimScriptList::pain, "animscripts/pain" },
            { &AnimScriptList::move, "animscripts/move" },
            { &AnimScriptList::scripted, "animscripts/scripted" },
            { &AnimScriptList::stop, "animscripts/stop" },
            { &AnimScriptList::flashed, "animscripts/flashed" },
        };
        for (const AnimScriptEntry &entry : zombieScripts)
            JSGActor_LoadAnimScript(s_t4ZombieAnimScripts.*entry.slot, entry.filename, true);
        if (!s_jsgScriptedAnimInitHandle)
            s_jsgScriptedAnimInitHandle = GScr_LoadScriptAndLabel("animscripts/scripted", "init", 1);
        g_animScriptTable[AI_SPECIES_ZOMBIE] = &s_t4ZombieAnimScripts;
    }

    if (loadDog)
    {
        const bool iw3Campaign = DB_IsIW3CampaignSession();
        const AnimScriptEntry t4DogScripts[] =
        {
            { &AnimScriptList::combat, "maps/mp/animscripts/dog_combat" },
            { &AnimScriptList::death, "maps/mp/animscripts/dog_death" },
            { &AnimScriptList::init, "maps/mp/animscripts/dog_init" },
            { &AnimScriptList::pain, "maps/mp/animscripts/dog_pain" },
            { &AnimScriptList::move, "maps/mp/animscripts/dog_move" },
            { &AnimScriptList::scripted, "maps/mp/animscripts/shared" },
            { &AnimScriptList::stop, "maps/mp/animscripts/dog_stop" },
            { &AnimScriptList::flashed, "maps/mp/animscripts/dog_flashed" },
        };
        const AnimScriptEntry iw3DogScripts[] =
        {
            { &AnimScriptList::combat, "animscripts/dog_combat" },
            { &AnimScriptList::death, "animscripts/dog_death" },
            { &AnimScriptList::init, "animscripts/dog_init" },
            { &AnimScriptList::pain, "animscripts/dog_pain" },
            { &AnimScriptList::move, "animscripts/dog_move" },
            { &AnimScriptList::scripted, "animscripts/dog_scripted" },
            { &AnimScriptList::stop, "animscripts/dog_stop" },
            { &AnimScriptList::flashed, "animscripts/dog_flashed" },
        };
        const AnimScriptEntry *dogScripts = iw3Campaign ? iw3DogScripts : t4DogScripts;
        const size_t dogScriptCount = iw3Campaign
            ? ARRAYSIZE(iw3DogScripts) : ARRAYSIZE(t4DogScripts);
        for (size_t i = 0; i < dogScriptCount; ++i)
        {
            const AnimScriptEntry &entry = dogScripts[i];
            JSGActor_LoadAnimScript(s_t4DogAnimScripts.*entry.slot, entry.filename);
        }
        if (iw3Campaign)
            s_jsgDogScriptedAnimInitHandle = GScr_LoadScriptAndLabel("animscripts/dog_scripted", "init", 1);
        g_animScriptTable[AI_SPECIES_DOG] = &s_t4DogAnimScripts;
        g_animScriptTable[AI_SPECIES_ZOMBIE_DOG] = &s_t4DogAnimScripts;
    }
}

bool JSGActor_HasRequiredAnimScripts(AISpecies species)
{
    if (static_cast<unsigned int>(species) >= MAX_AI_SPECIES || !g_animScriptTable[species])
        return false;
    const AnimScriptList *scripts = g_animScriptTable[species];
    const bool hasCoreAnimations = scripts->init.func && scripts->move.func && scripts->stop.func
        && scripts->combat.func && scripts->pain.func && scripts->death.func;
    if (species == AI_SPECIES_ZOMBIE)
        return hasCoreAnimations && scripts->scripted.func && scripts->flashed.func
            && s_jsgScriptedAnimInitHandle != 0;
    return hasCoreAnimations;
}

void __fastcall Actor_InitAnim(actor_s *self)
{
    iassert(self->AnimScriptHandle == 0);
    iassert(self->pAnimScriptFunc == NULL);
    iassert(self->eAnimMode == AI_ANIM_UNKNOWN);
}

bool __fastcall Actor_IsAnimScriptAlive(actor_s *self)
{
    return self->AnimScriptHandle && Scr_IsThreadAlive(self->AnimScriptHandle, SCRIPTINSTANCE_SERVER);
}

void __fastcall Actor_KillAnimScript(actor_s *self)
{
    if ( !Scr_IsSystemActive(1u, SCRIPTINSTANCE_SERVER)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_animapi.cpp",
                    56,
                    0,
                    "%s",
                    "Scr_IsSystemActive( SCR_SYS_GAME )") )
    {
        __debugbreak();
    }
    self->pAnimScriptFunc = 0;
    if ( self->AnimScriptHandle )
    {
        Scr_Notify(self->ent, scr_const.killanimscript, 0);
        Scr_FreeThread(self->AnimScriptHandle, SCRIPTINSTANCE_SERVER);
        self->AnimScriptHandle = 0;
        self->arrivalInfo.animscriptOverrideRunTo = 0;
    }
}

namespace
{
    void JSGActor_CalcScriptedTransform(
        DObj_s *obj, const JSGActorScriptedAnimState &scripted, float *origin, float *angles)
    {
        float rotation[2] = {};
        float translation[3] = {};
        XAnimCalcAbsDelta(obj, scripted.anim, rotation, translation);
        MatrixTransformVector43(translation, reinterpret_cast<const mat4x3 &>(scripted.axis), origin);

        mat3x3 localAxis, worldAxis;
        YawToAxis(RotationToYaw(rotation), localAxis);
        MatrixMultiply(localAxis, reinterpret_cast<const mat3x3 &>(scripted.axis), worldAxis);
        AxisToAngles(worldAxis, angles);
    }

    void JSGActor_ReduceScriptedOriginError(float *origin, float *error, float maxChange)
    {
        const float lengthSq = error[0] * error[0] + error[1] * error[1] + error[2] * error[2];
        if (lengthSq <= 0.0f)
            return;

        const float length = sqrtf(lengthSq);
        const float scale = length <= maxChange ? 1.0f : maxChange / length;
        for (int i = 0; i < 3; ++i)
        {
            const float change = error[i] * scale;
            origin[i] += change;
            error[i] -= change;
        }
    }

    void JSGActor_ReduceScriptedAnglesError(float *angles, float *error, float maxChange)
    {
        for (int i = 0; i < 3; ++i)
        {
            const float delta = error[i];
            if (delta == 0.0f)
                continue;
            if (delta > maxChange)
            {
                angles[i] = AngleNormalize360(angles[i] + maxChange);
                error[i] -= maxChange;
            }
            else if (delta < -maxChange)
            {
                angles[i] = AngleNormalize360(angles[i] - maxChange);
                error[i] += maxChange;
            }
            else
            {
                angles[i] = AngleNormalize360(angles[i] + delta);
                error[i] = 0.0f;
            }
        }
    }

    void JSGActor_ClearScriptedAnimState(actor_s *self, float blendTime)
    {
        JSGActorScriptedAnimState &scripted = T4Actor_GetScriptExtension(self)->scriptedAnim;
        if (scripted.active && scripted.anim && self->ent)
        {
            DObj_s *obj = Com_GetServerDObj(self->ent->s.number);
            if (obj)
                XAnimSetCompleteGoalWeightKnobAll(
                    obj, scripted.anim, scripted.root, 0.0f, blendTime, 1.0f, 0, 0, false);
            if (!(self->ent->flags & FL_NO_AUTO_ANIM_UPDATE))
                self->ent->flags |= FL_REPEAT_ANIM_UPDATE;
        }
        memset(&scripted, 0, sizeof(scripted));
    }
}

bool __fastcall Actor_ScriptedAnim_Start(actor_s *self, ai_state_t)
{
    return JSGActor_IsScriptedCampaignActor(self)
        && T4Actor_GetScriptExtension(self)->scriptedAnim.pending;
}

void __fastcall Actor_ScriptedAnim_Finish(actor_s *self, ai_state_t nextState)
{
    if (!self)
        return;

    // A consecutive AnimScripted call stops the old clip and queues its
    // replacement before the state machine processes POP + PUSH as SET.
    // The old clip has already been cleared by Actor_StopScriptedAnim; keep
    // the new pending request for the following ScriptedAnim_Start.
    const JSGActorScriptedAnimState &scripted = T4Actor_GetScriptExtension(self)->scriptedAnim;
    if (nextState == AIS_SCRIPTEDANIM && scripted.pending)
        return;
    JSGActor_ClearScriptedAnimState(self, 0.1f);
}

bool __cdecl Actor_QueueScriptedAnim(actor_s *self, float rate, float blendTime)
{
    const bool iw3CampaignActor = JSGActor_IsIW3CampaignScriptedActor(self);
    if (!self || !self->ent || !JSGActor_IsScriptedCampaignActor(self)
        || !self->Physics.bIsAlive || !(rate > 0.0f) || !(blendTime >= 0.0f)
        || !g_animScriptTable[self->species] || !g_animScriptTable[self->species]->scripted.func
        || !JSGActor_GetScriptedAnimInitHandleForSpecies(self->species))
        return false;

    JSGActorScriptedAnimState &scripted = T4Actor_GetScriptExtension(self)->scriptedAnim;
    if (scripted.active || scripted.pending)
        Actor_StopScriptedAnim(self);
    memset(&scripted, 0, sizeof(scripted));
    scripted.pending = true;
    scripted.rate = rate;
    scripted.blendTime = blendTime;

    // WaW's G_AnimScripted path queues AIS_SCRIPTEDANIM and runs
    // animscripts/scripted::init before the actor state's main script starts.
    // That main script then calls the actor's startscriptedanim method.
    if (!Actor_PushState(self, AIS_SCRIPTEDANIM))
    {
        memset(&scripted, 0, sizeof(scripted));
        return false;
    }
    Actor_KillAnimScript(self);
    // The authored origin and angles belong to the request tick, before
    // the delayed scripted animscript starts on the actor's think.
    if (iw3CampaignActor && self->species == AI_SPECIES_HUMAN && self->ent->tagInfo)
    {
        mat4x3 parentAxis;
        G_CalcTagParentAxis(self->ent, parentAxis);
        MatrixInverseOrthogonal43(parentAxis, self->ent->tagInfo->parentInvAxis);
    }
    return true;
}

bool __cdecl Actor_BeginScriptedAnim(actor_s *self, const float *origin, const float *angles,
    unsigned int anim, unsigned int root, unsigned int notifyName, unsigned int animMode,
    float rate, float blendTime)
{
    const bool iw3CampaignActor = JSGActor_IsIW3CampaignScriptedActor(self);
    const bool campaignHuman = self && self->species == AI_SPECIES_HUMAN
        && (DB_IsT4CoopSession()
            || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            || DB_IsIW4CampaignSession());
    if (!self || !self->ent || !origin || !angles
        || !JSGActor_IsScriptedCampaignActor(self)
        || !self->Physics.bIsAlive || self->simulatedStateLevel < 0
        || self->eSimulatedState[self->simulatedStateLevel] != AIS_SCRIPTEDANIM)
        return false;

    JSGActorScriptedAnimState &scripted = T4Actor_GetScriptExtension(self)->scriptedAnim;
    if (!scripted.pending)
        return false;

    XAnimTree_s *tree = G_GetActorAnimTree(self);
    DObj_s *obj = Com_GetServerDObj(self->ent->s.number);
    if (!tree || !tree->anims || !obj || !XAnimHasTime(XAnimGetAnims(tree), anim)
        || anim >= tree->anims->size || root >= tree->anims->size || anim == root)
        return false;

    const XAnim_s *anims = XAnimGetAnims(tree);
    unsigned int ancestor = anim;
    while (ancestor && ancestor != root)
        ancestor = anims->entries[ancestor].parent;
    if (ancestor != root)
        return false;

    scripted.anim = anim;
    scripted.root = root;
    scripted.notifyName = notifyName;
    scripted.animMode = animMode;
    scripted.notetrackEnded = false;
    scripted.startTime = level.time;
    scripted.rate = rate;
    scripted.blendTime = blendTime;
    scripted.deathPlant = strcmp(SL_ConvertToString(animMode), "deathplant") == 0;
    Vec3Copy(origin, scripted.axis[3]);
    AnglesToAxis(angles, reinterpret_cast<mat3x3 &>(scripted.axis));

    float currentOrigin[3], currentAngles[3];
    Vec3Copy(self->ent->r.currentOrigin, currentOrigin);
    Vec3Copy(self->ent->r.currentAngles, currentAngles);
    if (campaignHuman && self->ent->tagInfo)
    {
        mat4x3 requestParentAxis, currentAxis;
        MatrixInverseOrthogonal43(self->ent->tagInfo->parentInvAxis, requestParentAxis);
        // The clip anchor is in request-time world space. Evaluate the
        // current local pose in that same basis before deriving the blend.
        MatrixMultiply43(self->ent->tagInfo->axis, requestParentAxis, currentAxis);
        Vec3Copy(currentAxis[3], currentOrigin);
        AxisToAngles(*reinterpret_cast<const mat3x3 *>(currentAxis), currentAngles);
    }

    const bool restart = !XAnimIsLooped(XAnimGetAnims(tree), anim);
    if (XAnimSetCompleteGoalWeightKnobAll(
            obj, anim, root, 1.0f, blendTime, rate, notifyName, 2, restart) == 1)
    {
        memset(&scripted, 0, sizeof(scripted));
        return false;
    }
    if (!(self->ent->flags & FL_NO_AUTO_ANIM_UPDATE))
        self->ent->flags |= FL_REPEAT_ANIM_UPDATE;

    float initialOrigin[3], initialAngles[3];
    JSGActor_CalcScriptedTransform(obj, scripted, initialOrigin, initialAngles);
    for (int i = 0; i < 3; ++i)
        scripted.originError[i] = currentOrigin[i] - initialOrigin[i];
    AnglesSubtract(currentAngles, initialAngles, scripted.anglesError);
    scripted.pending = false;
    scripted.active = true;
    Actor_ClearPath(self);
    return true;
}

void __cdecl Actor_ScriptedAnim_Notify(gentity_s *ent, unsigned int notifyName, unsigned int notetrackName)
{
    if (!ent || !ent->actor || !JSGActor_IsScriptedCampaignActor(ent->actor))
        return;

    JSGActorScriptedAnimState &scripted = T4Actor_GetScriptExtension(ent->actor)->scriptedAnim;
    if (!scripted.active || scripted.notifyName != notifyName
        || strcmp(SL_ConvertToString(notetrackName), "end") != 0)
        return;

    scripted.notetrackEnded = true;
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && Dvar_GetBool("iw3_campaignIntroDiagnostics"))
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 scripted actor end notetrack: entity %d animation %s elapsed %d ms.\n",
            ent->s.number, XAnimGetAnimName(XAnimGetAnims(G_GetActorAnimTree(ent->actor)), scripted.anim),
            level.time - scripted.startTime);
}

void __cdecl Actor_StopScriptedAnim(actor_s *self)
{
    if (!self)
        return;

    JSGActorScriptedAnimState &scripted = T4Actor_GetScriptExtension(self)->scriptedAnim;
    const bool wasQueued = scripted.active || scripted.pending;
    JSGActor_ClearScriptedAnimState(self, 0.1f);
    if (wasQueued && self->simulatedStateLevel >= 0
        && self->eSimulatedState[self->simulatedStateLevel] == AIS_SCRIPTEDANIM)
        Actor_PopState(self);
}

actor_think_result_t __fastcall Actor_ScriptedAnim_Think(actor_s *self)
{
    if (!self)
        return ACTOR_THINK_DONE;

    if (!self->ent || !g_animScriptTable[self->species]
        || !g_animScriptTable[self->species]->scripted.func)
    {
        JSGActor_ClearScriptedAnimState(self, 0.1f);
        if (self->simulatedStateLevel > 0
            && self->eSimulatedState[self->simulatedStateLevel] == AIS_SCRIPTEDANIM)
            Actor_PopState(self);
        return ACTOR_THINK_REPEAT;
    }

    JSGActorScriptedAnimState &scripted = T4Actor_GetScriptExtension(self)->scriptedAnim;
    self->pszDebugInfo = "animscripted";
    // CoD4 SP's scripted-actor contract uses keepNodeDuringScriptedAnim to
    // decide whether the actor retains its claimed navigation node. The WaW
    // co-op runtime uses noDodgeMove for its own scripted animation policy;
    // keep that behavior isolated to the T4 profile.
    const bool keepClaimedNode = DB_IsT4CoopSession()
        ? self->noDodgeMove != 0
        : (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
            ? T4Actor_GetScriptExtension(self)->keepNodeDuringScriptedAnim
            : self->noDodgeMove != 0);
    if (!keepClaimedNode)
    {
        Actor_ClearKeepClaimedNode(self);
        Sentient_ClaimNode(self->sentient, nullptr);
    }
    Actor_ClearPath(self);
    Actor_SetAnimScript(self, &g_animScriptTable[self->species]->scripted,
        AI_MOVE_STOP, AI_ANIM_USE_BOTH_DELTAS, AI_ANIM_FUNCTION_STOP);
    self->bUseGoalWeight = true;
    self->pushable = false;
    if (!Actor_IsAnimScriptAlive(self))
    {
        if (self->eSimulatedState[self->simulatedStateLevel] == AIS_SCRIPTEDANIM)
            Actor_PopState(self);
        return ACTOR_THINK_REPEAT;
    }

    XAnimTree_s *tree = G_GetActorAnimTree(self);
    DObj_s *obj = Com_GetServerDObj(self->ent->s.number);
    if (!scripted.active || !scripted.anim || !tree || !obj)
    {
        if (scripted.pending && Actor_IsAnimScriptAlive(self))
            return ACTOR_THINK_DONE;
        Actor_PopState(self);
        return ACTOR_THINK_REPEAT;
    }

    float origin[3], angles[3];
    JSGActor_CalcScriptedTransform(obj, scripted, origin, angles);
    JSGActor_ReduceScriptedOriginError(origin, scripted.originError, 0.25f);
    // WaW's entity default anglelerprate is 540 degrees/second; actor updates run at 20 Hz.
    JSGActor_ReduceScriptedAnglesError(angles, scripted.anglesError, 27.0f);
    const bool campaignHuman = self->species == AI_SPECIES_HUMAN
        && (DB_IsT4CoopSession()
            || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            || DB_IsIW4CampaignSession());
    if (JSGActor_IsIW3CampaignScriptedActor(self)
        || (DB_IsIW4CampaignSession() && self->species == AI_SPECIES_HUMAN)
        || (DB_IsT4CoopSession() && self->species == AI_SPECIES_HUMAN))
    {
        G_AnimScripted_UpdateEntityOriginAndAngles(self->ent, origin, angles);
    }
    else
    {
        Vec3Copy(origin, self->ent->r.currentOrigin);
        Vec3Copy(angles, self->ent->r.currentAngles);
    }
    Actor_SetDesiredAngles(&self->CodeOrient, angles[0], angles[1]);
    Vec3Clear(self->Physics.vVelocity);
    Vec3Clear(self->Physics.vWishDelta);

    if (!scripted.started)
    {
        scripted.started = true;
        return ACTOR_THINK_DONE;
    }
    const double animTime = XAnimGetTime(tree, scripted.anim);
    const bool animFinished = scripted.notetrackEnded || XAnimHasFinished(tree, scripted.anim);
    if (DB_IsT4CoopSession())
    {
        static int lastTraceTime[MAX_ACTORS]{};
        const unsigned int actorIndex = G_GetActorIndex(self);
        if (actorIndex < MAX_ACTORS && level.time - lastTraceTime[actorIndex] >= 1000)
        {
            lastTraceTime[actorIndex] = level.time;
            Com_Printf(CON_CHANNEL_SERVER,
                "T4 scripted actor state: entity %d actor %u anim %s time %.3f looped %d active %d endNotetrack %d finished %d state %d level %d elapsed %d ms.\n",
                self->ent->s.number, actorIndex,
                XAnimGetAnimName(XAnimGetAnims(tree), scripted.anim),
                animTime, XAnimIsLooped(XAnimGetAnims(tree), scripted.anim),
                scripted.active, scripted.notetrackEnded, animFinished,
                self->eSimulatedState[self->simulatedStateLevel], self->simulatedStateLevel,
                level.time - scripted.startTime);
        }
    }
    else if (!DB_IsT4CoopSession() && campaignHuman
        && Dvar_GetBool("iw3_campaignIntroDiagnostics"))
    {
        static int lastIW3TraceTime[MAX_GENTITIES]{};
        const int entityNum = self->ent->s.number;
        if (entityNum >= 0 && entityNum < MAX_GENTITIES
            && level.time - lastIW3TraceTime[entityNum] >= 2000)
        {
            lastIW3TraceTime[entityNum] = level.time;
            Com_Printf(CON_CHANNEL_SERVER,
                "JSG IW3 scripted actor: entity %d anim '%s' time %.3f endNotetrack %d finished %d origin [%.1f %.1f %.1f] linked %u.\n",
                entityNum, XAnimGetAnimName(XAnimGetAnims(tree), scripted.anim), animTime,
                scripted.notetrackEnded, animFinished, self->ent->r.currentOrigin[0],
                self->ent->r.currentOrigin[1], self->ent->r.currentOrigin[2],
                self->ent->tagInfo ? 1u : 0u);
        }
    }
    if (!animFinished)
        return ACTOR_THINK_DONE;

    Actor_PopState(self);
    return ACTOR_THINK_REPEAT;
}

bool __fastcall Actor_CustomAnim_Start(actor_s *self, ai_state_t)
{
    if (self && self->ent)
        Scr_Notify(self->ent, actor_scr_const.begin_custom_anim, 0);
    return true;
}

actor_think_result_t __fastcall Actor_CustomAnim_Think(actor_s *self)
{
    if (!self || !self->ent)
        return ACTOR_THINK_DONE;

    iassert(self->AnimScriptSpecific.func);
    self->pszDebugInfo = "animcustom";

    // Match CoD4 SP's actor setting while retaining the separate WaW co-op
    // policy used by the shared scripted-animation state.
    const bool keepClaimedNode = DB_IsT4CoopSession()
        ? self->noDodgeMove != 0
        : (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
            ? T4Actor_GetScriptExtension(self)->keepNodeDuringScriptedAnim
            : self->noDodgeMove != 0);
    if (!keepClaimedNode)
    {
        Actor_ClearKeepClaimedNode(self);
        Sentient_ClaimNode(self->sentient, nullptr);
    }

    Actor_ClearPath(self);
    Actor_AnimSpecific(self, &self->AnimScriptSpecific, AI_ANIM_USE_BOTH_DELTAS, true);
    if (Actor_IsAnimScriptAlive(self))
    {
        Actor_PreThink(self);
        iassert(self->eAnimMode != AI_ANIM_UNKNOWN);
        Actor_UpdateOriginAndAngles(self);
        return ACTOR_THINK_DONE;
    }

    Actor_PopState(self);
    return ACTOR_THINK_REPEAT;
}

void __fastcall Actor_SetAnimScript(
                actor_s *self,
                scr_animscript_t *pAnimScriptFunc,
                ai_movemode_t moveMode,
                ai_animmode_t animMode,
                scriptAnimAIFunctionTypes_t animScript)
{
    PROF_SCOPED("setanimscript");

    iassert(self);
    iassert(pAnimScriptFunc);

    if ( self->pAnimScriptFunc == pAnimScriptFunc )
    {
        if ( self->eScriptSetAnimMode )
            self->eAnimMode = self->eScriptSetAnimMode;
        else
            self->eAnimMode = animMode;
        if ( self->moveMode == moveMode )
        {
            return;
        }
        else
        {
            self->moveMode = moveMode;
            Scr_Notify(self->ent, actor_scr_const.movemode, 0);
        }
        return;
    }
    if (DB_IsIW4CampaignSession() && self->pAnimScriptFunc && self->pAnimScriptFunc->name)
    {
        T4ActorScriptExtension *extension = T4Actor_GetScriptExtension(self);
        Scr_SetString(&extension->previousAnimScript, self->pAnimScriptFunc->name, SCRIPTINSTANCE_SERVER);
    }
    Scr_DecTime(SCRIPTINSTANCE_SERVER);
    Actor_KillAnimScript(self);
    Scr_RunCurrentThreads(SCRIPTINSTANCE_SERVER);
    Actor_ClearScriptOrient(self);
    self->bGrenadeTossValid = 0;
    self->safeToChangeScript = 1;
    self->eScriptSetAnimMode = AI_ANIM_UNKNOWN;
    self->ent->flags &= ~FL_NO_AUTO_ANIM_UPDATE;
    Scr_SetString(&self->scriptState, 0, SCRIPTINSTANCE_SERVER);
    Scr_SetString(&self->stateChangeReason, 0, SCRIPTINSTANCE_SERVER);
    self->pAnimScriptFunc = pAnimScriptFunc;
    self->eAnimMode = animMode;
    self->moveMode = moveMode;
    self->pushable = 1;
    Actor_ClearKeepClaimedNode(self);
    self->AnimScriptHandle = Scr_ExecEntThread(self->ent, pAnimScriptFunc->func, 0);
    if ( !self->AnimScriptHandle
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_animapi.cpp",
                    157,
                    0,
                    "%s",
                    "self->AnimScriptHandle") )
    {
        __debugbreak();
    }
    G_XAnimUpdateEnt(self->ent);
    Scr_IncTime(SCRIPTINSTANCE_SERVER);
}

void __fastcall Actor_AnimStop(actor_s *self, scr_animscript_t *pAnimScriptFunc)
{
    iassert(pAnimScriptFunc);

    Actor_CheckCollisions(self);
    if ( self->pCloseEnt.isDefined() )
    {
        Actor_AnimMoveAway(self, pAnimScriptFunc);
    }
    else
    {
        iassert(pAnimScriptFunc);

        Actor_SetAnimScript(self, pAnimScriptFunc, AI_MOVE_STOP, AI_ANIM_MOVE_CODE, AI_ANIM_FUNCTION_STOP);
        self->bUseGoalWeight = 0;
    }
}

void __fastcall Actor_AnimCombat(actor_s *self)
{
    const dvar_s *meleeDiagnostics = Dvar_FindVar("iw3_campaignMeleeDiagnostics");
    if (meleeDiagnostics && meleeDiagnostics->current.enabled && self && self->ent)
    {
        static int lastCombatDiagnosticTime[MAX_GENTITIES]{};
        const int entityNum = self->ent->s.number;
        if (entityNum >= 0 && entityNum < MAX_GENTITIES
            && level.time - lastCombatDiagnosticTime[entityNum] >= 1000)
        {
            lastCombatDiagnosticTime[entityNum] = level.time;
            const gentity_s *target = Actor_GetTargetEntity(self);
            char message[512];
            Com_sprintf(message, sizeof(message),
                "IW3 campaign combat animscript selected: actor %d target %d team %d state %d origin [%.1f %.1f %.1f].",
                entityNum, target ? target->s.number : -1, self->sentient ? self->sentient->eTeam : TEAM_FREE,
                self->eState[self->stateLevel], self->ent->r.currentOrigin[0],
                self->ent->r.currentOrigin[1], self->ent->r.currentOrigin[2]);
            IW3Campaign_WriteMeleeDiagnostic(message);
        }
    }
    Actor_CheckCollisions(self);
    Actor_ClearPileUp(self);
    self->bUseGoalWeight = false;

    const bool fixedNode = self->fixedNode;
    const pathnode_t *claimedNode = self->sentient->pClaimedNode;
    if (fixedNode && claimedNode != self->codeGoal.node)
        claimedNode = nullptr;

    if (!fixedNode || self->exposedStartTime + 2000 < level.time)
    {
        if (claimedNode && self->species == AI_SPECIES_HUMAN
            && Actor_IsNearClaimedNode(self))
        {
            scr_animscript_t *coverScript = nullptr;
            if (Actor_Cover_PickAttackScript(self, claimedNode, false, &coverScript))
            {
                if (coverScript)
                {
                    Actor_SetAnimScript(self, coverScript, AI_MOVE_STOP, AI_ANIM_MOVE_CODE,
                        AI_ANIM_FUNCTION_STOP);
                    return;
                }
                if (!self->fixedNode)
                    Actor_NodeClaimRevoked(self, 5000);
            }
        }
    }

    const ai_animmode_t animMode = self->pCloseEnt.isDefined()
        ? AI_ANIM_MOVE_CODE : AI_ANIM_USE_BOTH_DELTAS;
    Actor_SetAnimScript(self, &g_animScriptTable[self->species]->combat, AI_MOVE_STOP, animMode,
        AI_ANIM_FUNCTION_STOP);
}

void __fastcall Actor_AnimRun(actor_s *self, scr_animscript_t *pAfterMoveAnimScriptFunc)
{
    iassert(Actor_HasPath(self));
    iassert(pAfterMoveAnimScriptFunc);
    if (self->Path.iPathEndTime && self->Path.iPathEndTime - level.time < 200)
        Actor_SetAnimScript(self, pAfterMoveAnimScriptFunc, AI_MOVE_STOP_SOON, AI_ANIM_MOVE_CODE,
            AI_ANIM_FUNCTION_MOVE);
    else
        Actor_SetAnimScript(self, &g_animScriptTable[self->species]->move, AI_MOVE_RUN, AI_ANIM_MOVE_CODE,
            AI_ANIM_FUNCTION_MOVE);
    self->bUseGoalWeight = false;
}

void __fastcall Actor_AnimMoveAway(actor_s *self, scr_animscript_t *pAnimScriptFunc)
{
    iassert(pAnimScriptFunc);

    if (Vec2LengthSq(self->Physics.vVelocity) >= 1.0f)
    {
        Actor_SetAnimScript(self, &g_animScriptTable[self->species]->move, AI_MOVE_WALK, AI_ANIM_MOVE_CODE, AI_ANIM_FUNCTION_MOVE);
    }
    else
    {
        Actor_SetAnimScript(self, pAnimScriptFunc, AI_MOVE_STOP_SOON, AI_ANIM_MOVE_CODE, AI_ANIM_FUNCTION_MOVE);
    }

    self->bUseGoalWeight = 0;
}

scr_animscript_t *__fastcall Actor_GetStopAnim(actor_s *self)
{
    if (DB_IsIW3CampaignSession() && self->species == AI_SPECIES_HUMAN)
    {
        const pathnode_t *claimedNode = self->sentient->pClaimedNode;
        scr_animscript_t *coverScript = nullptr;
        if (claimedNode && (!self->fixedNode || claimedNode == self->codeGoal.node)
            && Actor_IsNearClaimedNode(self)
            && Actor_Cover_PickAttackScript(self, claimedNode, false, &coverScript))
        {
            if (coverScript)
                return coverScript;
            if (!self->fixedNode)
                Actor_NodeClaimRevoked(self, 5000);
        }
    }
    return &g_animScriptTable[self->species]->stop;
}

void __fastcall Actor_AnimTryWalk(actor_s *self)
{
    scr_animscript_t *StopAnim; // eax

    if ( self->pCloseEnt.isDefined() )
    {
        Actor_AnimMoveAway(self, &g_animScriptTable[self->species]->stop);
    }
    else
    {
        if ( !Actor_HasPath(self)
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_animapi.cpp",
                        283,
                        0,
                        "%s",
                        "Actor_HasPath( self )") )
        {
            __debugbreak();
        }
        if ( self->Path.iPathEndTime && self->Path.iPathEndTime - level.time < 200 )
        {
            StopAnim = Actor_GetStopAnim(self);
            Actor_SetAnimScript(self, StopAnim, AI_MOVE_STOP_SOON, AI_ANIM_MOVE_CODE, AI_ANIM_FUNCTION_MOVE);
        }
        else
        {
            Actor_SetAnimScript(self, &g_animScriptTable[self->species]->move, AI_MOVE_WALK, AI_ANIM_MOVE_CODE, AI_ANIM_FUNCTION_MOVE);
        }
        self->bUseGoalWeight = 0;
    }
}

void __fastcall Actor_AnimTryRun(actor_s *self)
{
    scr_animscript_t *StopAnim; // eax

    if ( self->pCloseEnt.isDefined() )
    {
        Actor_AnimMoveAway(self, &g_animScriptTable[self->species]->stop);
    }
    else
    {
        if ( !Actor_HasPath(self)
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_animapi.cpp",
                        328,
                        0,
                        "%s",
                        "Actor_HasPath( self )") )
        {
            __debugbreak();
        }
        if ( self->Path.iPathEndTime && self->Path.iPathEndTime - level.time <= 200 )
        {
            StopAnim = Actor_GetStopAnim(self);
            Actor_SetAnimScript(self, StopAnim, AI_MOVE_STOP_SOON, AI_ANIM_MOVE_CODE, AI_ANIM_FUNCTION_MOVE);
        }
        else
        {
            Actor_SetAnimScript(self, &g_animScriptTable[self->species]->move, AI_MOVE_RUN, AI_ANIM_MOVE_CODE, AI_ANIM_FUNCTION_MOVE);
        }
        self->bUseGoalWeight = 0;
    }
}

void __fastcall Actor_AnimPain(actor_s *self)
{
    Actor_SetAnimScript(self, &g_animScriptTable[self->species]->pain, AI_MOVE_STOP, AI_ANIM_USE_BOTH_DELTAS, AI_ANIM_FUNCTION_PAIN);
    self->bUseGoalWeight = 0;
}

void __fastcall Actor_AnimDeath(actor_s *self)
{
    if ( self->eScriptSetAnimMode )
        Actor_SetAnimScript(
            self,
            &g_animScriptTable[self->species]->death,
            AI_MOVE_STOP,
            self->eScriptSetAnimMode,
            AI_ANIM_FUNCTION_DEATH);
    else
        Actor_SetAnimScript(
            self,
            &g_animScriptTable[self->species]->death,
            AI_MOVE_STOP,
            AI_ANIM_USE_BOTH_DELTAS,
            AI_ANIM_FUNCTION_DEATH);
    self->bUseGoalWeight = 0;
}

void __fastcall Actor_AnimSpecific(actor_s *self, scr_animscript_t *func, ai_animmode_t eAnimMode, bool bUseGoalWeight)
{
    if ( !func && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_animapi.cpp", 457, 0, "%s", "func") )
        __debugbreak();
    if ( self->eScriptSetAnimMode )
        Actor_SetAnimScript(self, func, AI_MOVE_STOP, self->eScriptSetAnimMode, AI_ANIM_FUNCTION_STOP);
    else
        Actor_SetAnimScript(self, func, AI_MOVE_STOP, eAnimMode, AI_ANIM_FUNCTION_STOP);
    self->bUseGoalWeight = bUseGoalWeight;
}


