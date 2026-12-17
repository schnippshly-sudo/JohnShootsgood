#include <algorithm>
#include <initializer_list>
#include "actor_aim.h"
#include "actor_senses.h"
#include "actor_events.h"
#include "actor_spawner.h"
#include <game_mp/g_utils_mp.h>
#include <server_mp/server_mp.h>
#include <xanim/xanim.h>
#include "g_weapon.h"
#include <game/bullet.h>
#include <script/scr_stringlist.h>
#include <game_mp/g_main_mp.h>
#include "../game_mp/actor_mp.h"

thread_local const gentity_s *iw3TracedActorShot = nullptr;

namespace
{
float IW3PlayerTargetAccuracy(const sentient_s *target)
{
    // Retail difficulty scripts write the story player's sentient field.
    // Use that current value for participating companions, including temporary
    // script overrides, without changing their own weapon or bot settings.
    const int slot = target->ent->s.number;
    if (!CampaignSpawnParticipant(slot) || !svs.clients[slot].bIsTestClient)
        return target->attackerAccuracy;

    for (int i = 0; i < level.maxclients; ++i)
        if (CampaignSpawnParticipant(i) && !svs.clients[i].bIsTestClient)
            return g_entities[i].sentient->attackerAccuracy;
    return target->attackerAccuracy;
}

float IW3PlayerSightAccuracy(actor_s *self, sentient_s *target)
{
    float eye[3], offset[3];
    Sentient_GetEyePosition(target, eye);
    const auto &ps = target->ent->client->ps;
    Vec3Sub(eye, ps.origin, offset);
    float visibleWeight = Actor_CanSeePointEx(self, eye, self->fovDot,
        self->fMaxSightDistSqrd, target->ent->s.number) ? 0.1f : 0.0f;
    for (float fraction : {0.75f, 0.5f, 0.25f})
    {
        float point[3];
        Vec3Mad(ps.origin, fraction, offset, point);
        if (Actor_CanSeePointEx(self, point, self->fovDot, self->fMaxSightDistSqrd, target->ent->s.number))
            visibleWeight += 0.3f;
    }
    return (std::max)(0.1f, visibleWeight);
}

void IW3BuildSentientShotDirection(weaponParms *wp, const sentient_s *target, float accuracy, bool hit)
{
    const bool player = target->ent->client != nullptr;
    const float headHeight = target->ent->actor ? 6.0f : 10.0f;
    float eye[3], direction[3], lateral[3], aim[3];
    Sentient_GetEyePosition(target, eye);
    Vec3Sub(eye, wp->muzzleTrace, direction);
    Vec3Normalize(direction);
    Vec3Cross(direction, wp->up, lateral);
    if (Vec3Normalize(lateral) == 0.0f)
        Vec3Copy(wp->right, lateral);

    if (hit)
    {
        const float sideways = G_crandom() * ((1.0f - accuracy) * 0.9f + 0.1f) * (player ? 8.0f : 15.0f);
        const float vertical = headHeight - G_random() * (2.0f - accuracy) * 22.0f;
        Vec3Mad(eye, sideways, lateral, aim);
        Vec3Mad(aim, vertical, wp->up, aim);
    }
    else
    {
        const float sign = G_random() > 0.5f ? 1.0f : -1.0f;
        const float sideways = sign * (player ? (G_random() + 1.0f) * 8.0f
            : sqrtf(15.0f * 15.0f * 6.0f) + G_random() * (1.0f - accuracy) * 10.0f);
        const float vertical = player ? headHeight - G_random() * 44.0f
            : G_crandom() * (1.0f - accuracy) * -22.0f;
        Vec3Mad(eye, -16.0f, direction, aim);
        Vec3Mad(aim, sideways, lateral, aim);
        Vec3Mad(aim, vertical, wp->up, aim);
    }
    Vec3Sub(aim, wp->muzzleTrace, wp->forward);
    if (Vec3Normalize(wp->forward) == 0.0f)
        Vec3Copy(wp->gunForward, wp->forward);
}
}

bool IW3Campaign_ResolveActorShot(actor_s *self, weaponParms *wp, sentient_s *target, float scriptAccuracy)
{
    const bool player = target->ent->client != nullptr;
    const auto type = player ? WEAP_ACCURACY_AI_VS_PLAYER : WEAP_ACCURACY_AI_VS_AI;
    const auto *weapon = wp->weapDef;
    const auto *knots = weapon->accuracyGraphKnots[type];
    const int knotCount = weapon->accuracyGraphKnotCount[type];
    if (!knots || knotCount <= 0)
    {
        Scr_Error(va("Campaign weapon '%s' has no %s accuracy graph", weapon->szInternalName,
            player ? "AI vs Player" : "AI vs AI"), SCRIPTINSTANCE_SERVER);
        return false;
    }

    Actor_BroadcastTeamEvent(self->sentient, AI_EV_NEW_ENEMY);
    float from[3], to[3], direction[3];
    Sentient_GetOrigin(self->sentient, from);
    Sentient_GetOrigin(target, to);
    Vec3Sub(to, from, direction);
    const float distance = Vec3Normalize(direction);
    const float scale = player ? Dvar_GetFloat("ai_accuracyDistScale") : 1.0f;
    const float graph = GraphGetValueFromFraction(knotCount, knots, (std::min)(distance * scale / 4000.0f, 1.0f));
    float stance = 1.0f, movement = 1.0f, sight = 1.0f;
    if (player)
    {
        const auto &ps = target->ent->client->ps;
        stance = (ps.pm_flags & PMF_PRONE) ? 0.5f : (ps.pm_flags & PMF_DUCKED) ? 0.75f : 1.0f;
        movement = (std::max)(0.1f, 1.0f - (std::min)(fabsf(Vec3Dot(ps.velocity, direction)), 250.0f) * 0.004f);
        sight = IW3PlayerSightAccuracy(self, target);
    }
    const float targetAccuracy = player ? IW3PlayerTargetAccuracy(target) : target->attackerAccuracy;
    const float probability = (std::max)(0.0f, (std::min)(
        self->accuracy * targetAccuracy * scriptAccuracy * graph * stance * movement * sight, 1.0f));
    self->debugLastAccuracy = probability;
    const float roll = G_random();
    const bool hit = roll < probability;
    if (hit)
    {
        self->missCount = 0;
        ++self->hitCount;
    }
    else
        ++self->missCount;
    IW3BuildSentientShotDirection(wp, target, probability, hit);

    const int traceShots = Dvar_GetInt("iw3_actorShotTrace");
    if (traceShots > 0)
    {
        Dvar_SetIntByName("iw3_actorShotTrace", traceShots - 1);
        const int targetNum = target->ent->s.number;
        const char *kind = !player ? "actor"
            : svs.clients && targetNum >= 0 && targetNum < level.maxclients && svs.clients[targetNum].bIsTestClient
                ? "bot-client" : "human";
        Com_Printf(CON_CHANNEL_AI,
            "IW3 actor shot: time=%d shooter=%d target=%d type=%s weapon=%s graph=%s knots=%d distance=%.1f scale=%.3f curve=%.5f base=%.3f targetAcc=%.3f script=%.3f stance=%.3f move=%.3f sight=%.3f p=%.5f roll=%.5f intended=%s\n",
            level.time, self->ent->s.number, target->ent->s.number, kind,
            weapon->szInternalName, weapon->accuracyGraphName[type] ? weapon->accuracyGraphName[type] : "<unnamed>",
            knotCount, distance, scale, graph, self->accuracy, targetAccuracy, scriptAccuracy,
            stance, movement, sight, probability, roll, hit ? "hit" : "miss");
    }
    return true;
}

void __cdecl Actor_FillWeaponParms(actor_s *self, weaponParms *wp)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_aim.cpp", 437, 0, "%s", "self") )
        __debugbreak();
    if ( !wp && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_aim.cpp", 438, 0, "%s", "wp") )
        __debugbreak();
    if ( ((LODWORD(self->vLookForward[0]) & 0x7F800000) == 0x7F800000
         || (LODWORD(self->vLookForward[1]) & 0x7F800000) == 0x7F800000
         || (LODWORD(self->vLookForward[2]) & 0x7F800000) == 0x7F800000)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_aim.cpp",
                    440,
                    0,
                    "%s",
                    "!IS_NAN((self->vLookForward)[0]) && !IS_NAN((self->vLookForward)[1]) && !IS_NAN((self->vLookForward)[2])") )
    {
        __debugbreak();
    }
    if ( ((LODWORD(self->vLookRight[0]) & 0x7F800000) == 0x7F800000
         || (LODWORD(self->vLookRight[1]) & 0x7F800000) == 0x7F800000
         || (LODWORD(self->vLookRight[2]) & 0x7F800000) == 0x7F800000)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_aim.cpp",
                    441,
                    0,
                    "%s",
                    "!IS_NAN((self->vLookRight)[0]) && !IS_NAN((self->vLookRight)[1]) && !IS_NAN((self->vLookRight)[2])") )
    {
        __debugbreak();
    }
    if ( ((LODWORD(self->vLookUp[0]) & 0x7F800000) == 0x7F800000
         || (LODWORD(self->vLookUp[1]) & 0x7F800000) == 0x7F800000
         || (LODWORD(self->vLookUp[2]) & 0x7F800000) == 0x7F800000)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_aim.cpp",
                    442,
                    0,
                    "%s",
                    "!IS_NAN((self->vLookUp)[0]) && !IS_NAN((self->vLookUp)[1]) && !IS_NAN((self->vLookUp)[2])") )
    {
        __debugbreak();
    }
    wp->forward[0] = self->vLookForward[0];
    wp->forward[1] = self->vLookForward[1];
    wp->forward[2] = self->vLookForward[2];
    wp->right[0] = self->vLookRight[0];
    wp->right[1] = self->vLookRight[1];
    wp->right[2] = self->vLookRight[2];
    wp->up[0] = self->vLookUp[0];
    wp->up[1] = self->vLookUp[1];
    wp->up[2] = self->vLookUp[2];
    if ( Actor_GetMuzzleInfo(self, wp->muzzleTrace, wp->gunForward) )
    {
        wp->forward[0] = wp->gunForward[0];
        wp->forward[1] = wp->gunForward[1];
        wp->forward[2] = wp->gunForward[2];
    }
    else
    {
        Actor_GetEyePosition(self, wp->muzzleTrace);
        wp->gunForward[0] = wp->forward[0];
        wp->gunForward[1] = wp->forward[1];
        wp->gunForward[2] = wp->forward[2];
    }
    if ( ((LODWORD(wp->muzzleTrace[0]) & 0x7F800000) == 0x7F800000
         || (LODWORD(wp->muzzleTrace[1]) & 0x7F800000) == 0x7F800000
         || (LODWORD(wp->muzzleTrace[2]) & 0x7F800000) == 0x7F800000)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_aim.cpp",
                    458,
                    0,
                    "%s",
                    "!IS_NAN((wp->muzzleTrace)[0]) && !IS_NAN((wp->muzzleTrace)[1]) && !IS_NAN((wp->muzzleTrace)[2])") )
    {
        __debugbreak();
    }
    if ( ((LODWORD(wp->gunForward[0]) & 0x7F800000) == 0x7F800000
         || (LODWORD(wp->gunForward[1]) & 0x7F800000) == 0x7F800000
         || (LODWORD(wp->gunForward[2]) & 0x7F800000) == 0x7F800000)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_aim.cpp",
                    459,
                    0,
                    "%s",
                    "!IS_NAN((wp->gunForward)[0]) && !IS_NAN((wp->gunForward)[1]) && !IS_NAN((wp->gunForward)[2])") )
    {
        __debugbreak();
    }
}

void __cdecl Actor_InitWeaponParms(actor_s *self, unsigned int weapon, weaponParms *wp)
{
    Actor_FillWeaponParms(self, wp);
    Weapon_SetWeaponParamsWeapon(wp, weapon);
}

gentity_s *__cdecl Actor_Melee(actor_s *self, const float *direction)
{
    const char *v2; // eax
    float v4; // [esp+10h] [ebp-8Ch]
    float v5; // [esp+2Ch] [ebp-70h]
    float enemyEye[3]; // [esp+38h] [ebp-64h] BYREF
    int weapon; // [esp+44h] [ebp-58h]
    sentient_s *enemy; // [esp+48h] [ebp-54h]
    weaponParms wp; // [esp+4Ch] [ebp-50h] BYREF
    gentity_s *ent; // [esp+98h] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_aim.cpp", 955, 0, "%s", "self") )
        __debugbreak();
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_aim.cpp", 961, 0, "%s", "self") )
        __debugbreak();
    ent = self->ent;
    v2 = SL_ConvertToString(self->weaponName, SCRIPTINSTANCE_SERVER);
    weapon = G_GetWeaponIndexForName(v2);
    if ( self->lastShotTime == level.time )
    {
        Com_DPrintf(
            18,
            "Suppressed duplicate actor attack for entnum %d in the same frame.\n",
            ent->s.number);
        return 0;
    }
    else
    {
        self->lastShotTime = level.time;
        enemy = Actor_GetTargetSentient(self);
        Actor_InitWeaponParms(self, weapon, &wp);
        Actor_GetEyePosition(self, wp.muzzleTrace);
        if ( enemy )
        {
            Sentient_GetThirdPersonEyePosition(enemy, enemyEye);
            wp.forward[0] = enemyEye[0] - wp.muzzleTrace[0];
            wp.forward[1] = enemyEye[1] - wp.muzzleTrace[1];
            wp.forward[2] = enemyEye[2] - wp.muzzleTrace[2];
            if ( direction )
            {
                v4 = Vec2Length(direction);
                v5 = Vec2Length(wp.forward) / v4;
                wp.forward[0] = v5 * *direction;
                wp.forward[1] = v5 * direction[1];
            }
            Vec3Normalize(wp.forward);
        }
        else if ( direction )
        {
            wp.forward[0] = *direction;
            wp.forward[1] = direction[1];
            wp.forward[2] = direction[2];
            Vec3Normalize(wp.forward);
        }
        ent->s.weapon = weapon;
        if ( ent->s.weapon != weapon
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_aim.cpp",
                        1014,
                        0,
                        "%s",
                        "ent->s.weapon == weapon") )
        {
            __debugbreak();
        }
        // BO1's actor_aim uses the 64-unit melee ray for regular human
        // zombies. The wider dvar-controlled melee volume is reserved for dog
        // species; using it for Nacht zombies changes their actual attack test.
        if (self->species != AI_SPECIES_DOG && self->species != AI_SPECIES_ZOMBIE_DOG)
            return Weapon_Melee(self->ent, &wp, 64.0f, 0.0f, 0.0f, level.time);
        return Weapon_Melee(
                         self->ent,
                         &wp,
                         ai_meleeRange->current.value,
                         ai_meleeWidth->current.value,
                         ai_meleeHeight->current.value,
                         level.time);
    }
}

