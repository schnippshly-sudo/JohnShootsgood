#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include <qcommon/t5_script_namespace.h>
#include <universal/com_sndalias.h>
#include "g_public_mp.h"
#include <bgame/bg_local.h>
#include <client/client.h>

#include <script/scr_vm.h>
#include <script/scr_parser.h>
#include <script/scr_stringlist.h>
#include <server/sv_game.h>
#include <server/sv_world.h>
#include <server_mp/server_mp.h>
#include <sound/snd_public.h>
#include <qcommon/msg_mp.h>
#include <qcommon/cmd.h>
#include "g_utils_mp.h"
#include <xanim/dobj.h>
#include <xanim/xmodel.h>
#include <database/db_t4_oat_adapter.h>
#if defined(KISAK_T4_ACTOR_RUNTIME)
#include "actor_runtime/game/actor.h"
#include "actor_runtime/game/actor_navigation.h"
#include "actor_runtime/game/pathnode.h"
#include "actor_runtime/game/sentient.h"
#include <game/g_bsp.h>
#endif
#include "g_main_mp.h"
#include "iw3_campaign_coop.h"
#include <algorithm>
#include <unordered_map>
#include <cmath>
#include <cstring>
#include <limits>

extern bool IW3Campaign_FindCompanionSpawn(gentity_s *leader, float *out);

static void PlayerCmd_campaignCanSpawnCompanion(scr_entref_t entref)
{
    float origin[3];
    const bool valid = !entref.classnum && entref.entnum < MAX_GENTITIES
        && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && IW3Campaign_FindCompanionSpawn(&g_entities[entref.entnum], origin);
    Scr_AddInt(valid ? 1 : 0);
}

namespace
{
    // WaW's arcade helper scripts read and update this per player. Keep it
    // outside IW3's ABI-checked gclient layout and reset on a new connection.
    int s_t4ScoreMultiplier[64]{};
    bool s_t4ScoreMultiplierSet[64]{};
    // Separate from CoD4 profile stats: WaW's stat indices use a different
    // schema. Until a WaW profile provider exists this store is session-only.
    std::unordered_map<int, uint32_t> s_t4SessionStats[64];
    bool s_t4BeingRevived[64]{};

    struct IW3CampaignQueuedCommandNotify
    {
        uint16_t notify;
        uint16_t argc;
        uint16_t args[10];
    };

    constexpr int IW3_CAMPAIGN_QUEUED_COMMAND_NOTIFY_MAX = 32;
    IW3CampaignQueuedCommandNotify s_iw3CampaignQueuedCommandNotifies[IW3_CAMPAIGN_QUEUED_COMMAND_NOTIFY_MAX]{};
    uint32_t s_iw3CampaignCommandNotifyRead = 0;
    uint32_t s_iw3CampaignCommandNotifyWrite = 0;

    bool T4_ValidatePlayer(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= 64 || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("WaW player method requires a player entity");
            return false;
        }
        return true;
    }

    void __cdecl Campaign_SetBlurForPlayer(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("SetBlurForPlayer requires a player entity");
            return;
        }
        if (Scr_GetNumParam() != 2)
        {
            Scr_Error("USAGE: <player> SetBlurForPlayer( <blur radius>, <duration seconds> )");
            return;
        }

        const float radius = Scr_GetFloat(0);
        const float durationSeconds = Scr_GetFloat(1);
        if (!std::isfinite(radius) || radius < 0.0f)
        {
            Scr_ParamError(0, "blur radius must be finite and nonnegative");
            return;
        }
        const float durationMillisecondsFloat = durationSeconds * 1000.0f;
        if (!std::isfinite(durationSeconds) || !std::isfinite(durationMillisecondsFloat)
            || durationMillisecondsFloat < static_cast<float>((std::numeric_limits<int>::min)())
            || durationMillisecondsFloat >= static_cast<float>((std::numeric_limits<int>::max)()))
        {
            Scr_ParamError(1, "duration must be finite and within millisecond range");
            return;
        }

        const int durationMilliseconds = static_cast<int>(durationMillisecondsFloat);
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE,
            va("scr_blur %i %.6g 0 1", durationMilliseconds, radius));
    }

#ifdef KISAK_UNIFIED_RUNTIME
    bool IW4Campaign_ValidatePlayer(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("IW4 campaign player method requires a player entity");
            return false;
        }
        return true;
    }

    void __cdecl IW4Campaign_SetWaterSheeting(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref))
            return;
        if (Scr_GetNumParam() != 2)
        {
            Scr_Error("USAGE: <player> SetWaterSheeting( <mode>, <duration seconds> )");
            return;
        }

        const int mode = Scr_GetInt(0);
        const float durationSeconds = Scr_GetFloat(1);
        if (!std::isfinite(durationSeconds) || durationSeconds < 0.0f
            || durationSeconds > static_cast<float>((std::numeric_limits<int>::max)()) / 1000.0f)
        {
            Scr_ParamError(1, "duration must be finite, nonnegative, and within millisecond range");
            return;
        }

        const int durationMilliseconds = static_cast<int>(durationSeconds * 1000.0f + 0.5f);
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE,
            va("scr_watersheeting %i %i", mode, durationMilliseconds));
    }

    void __cdecl IW4Campaign_VisionSetNakedForPlayer(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref))
            return;

        const uint32_t numParams = Scr_GetNumParam();
        if (numParams < 1 || numParams > 2)
        {
            Scr_Error("USAGE: <player> VisionSetNakedForPlayer( <visionset name>, <transition seconds> )");
            return;
        }

        const char *name = Scr_GetString(0);
        if (!name || !*name || std::strlen(name) >= 64)
        {
            Scr_ParamError(0, "vision set name must contain 1 to 63 characters");
            return;
        }
        for (const char *character = name; *character; ++character)
        {
            if (!((*character >= 'a' && *character <= 'z')
                || (*character >= 'A' && *character <= 'Z')
                || (*character >= '0' && *character <= '9') || *character == '_'))
            {
                Scr_ParamError(0, "vision set name contains an invalid character");
                return;
            }
        }

        const float seconds = numParams == 2 ? Scr_GetFloat(1) : 1.0f;
        if (!std::isfinite(seconds) || seconds < 0.0f || seconds > 3600.0f)
        {
            Scr_ParamError(1, "vision transition must be between 0 and 3600 seconds");
            return;
        }

        const int durationMilliseconds = static_cast<int>(seconds * 1000.0f + 0.5f);
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE,
            va("iw4visionsetnaked %s %i", name, durationMilliseconds));
    }

    void IW4Campaign_SetDualWieldWeaponChain(gclient_s *client, uint32_t weaponIndex, bool enabled)
    {
        if (!client || !weaponIndex || weaponIndex >= ARRAY_COUNT(client->ps.weaponmodels))
            return;

        uint32_t remaining = BG_GetNumWeapons();
        while (weaponIndex && weaponIndex < ARRAY_COUNT(client->ps.weaponmodels) && remaining--)
        {
            if (enabled && Com_BitCheckAssert(client->ps.weapons, weaponIndex, 16))
                Com_BitSetAssert(client->campaignDualWieldWeapons, weaponIndex, 16);
            else
                Com_BitClearAssert(client->campaignDualWieldWeapons, weaponIndex, 16);

            const WeaponDef *weaponDef = BG_GetWeaponDef(weaponIndex);
            if (!weaponDef)
                break;
            weaponIndex = weaponDef->altWeaponIndex;
        }
    }

    void __cdecl IW4Campaign_IsDualWielding(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> isDualWielding()");
            return;
        }

        const gclient_s *client = g_entities[entref.entnum].client;
        const playerState_s &ps = client->ps;
        const uint32_t weaponIndex = ps.weapon;
        const bool dualWielding = weaponIndex > 0
            && weaponIndex < ARRAY_COUNT(ps.weaponmodels)
            && Com_BitCheckAssert(ps.weapons, weaponIndex, 16)
            && Com_BitCheckAssert(client->campaignDualWieldWeapons, weaponIndex, 16);
        Scr_AddInt(dualWielding ? 1 : 0);
    }

    void __cdecl IW4Campaign_GetPlayerWeaponModel(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> GetPlayerWeaponModel()");
            return;
        }

        const playerState_s &ps = g_entities[entref.entnum].client->ps;
        const uint32_t weaponIndex = ps.weapon;
        if (!weaponIndex || (ps.eFlags & EF_TURRET_ACTIVE)
            || weaponIndex >= BG_GetNumWeapons()
            || weaponIndex >= ARRAY_COUNT(ps.weaponmodels)
            || !Com_BitCheckAssert(ps.weapons, weaponIndex, 16))
        {
            Scr_AddUndefined();
            return;
        }

        const WeaponDef *weaponDef = BG_GetWeaponDef(weaponIndex);
        const uint32_t modelIndex = ps.weaponmodels[weaponIndex];
        if (!weaponDef || modelIndex >= ARRAY_COUNT(weaponDef->worldModel)
            || !weaponDef->worldModel[modelIndex])
        {
            Scr_AddUndefined();
            return;
        }

        Scr_AddString(XModelGetName(weaponDef->worldModel[modelIndex]));
    }

    void __cdecl IW4Campaign_GetPlayerKnifeModel(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> GetPlayerKnifeModel()");
            return;
        }

        const playerState_s &ps = g_entities[entref.entnum].client->ps;
        const uint32_t weaponIndex = ps.weapon;
        if (!weaponIndex || (ps.eFlags & EF_TURRET_ACTIVE)
            || weaponIndex >= BG_GetNumWeapons()
            || weaponIndex >= ARRAY_COUNT(ps.weaponmodels)
            || !Com_BitCheckAssert(ps.weapons, weaponIndex, 16))
        {
            Scr_AddUndefined();
            return;
        }

        clientInfo_t animationInfo{};
        animationInfo.clientNum = static_cast<int32_t>(entref.entnum);
        if (!BG_IsKnifeMeleeAnim(&animationInfo, ps.torsoAnim))
        {
            Scr_AddUndefined();
            return;
        }

        const WeaponDef *weaponDef = BG_GetWeaponDef(weaponIndex);
        if (!weaponDef || !weaponDef->worldKnifeModel)
        {
            Scr_AddUndefined();
            return;
        }

        Scr_AddString(XModelGetName(weaponDef->worldKnifeModel));
    }

    bool IW4Campaign_IsOwnedPrimaryWeapon(const gclient_s *client, uint32_t weaponIndex)
    {
        if (!client || !weaponIndex || weaponIndex >= BG_GetNumWeapons()
            || weaponIndex >= ARRAY_COUNT(client->ps.weaponmodels)
            || !Com_BitCheckAssert(client->ps.weapons, weaponIndex, 16))
            return false;

        const WeaponDef *weaponDef = BG_GetWeaponDef(weaponIndex);
        return weaponDef && weaponDef->inventoryType == WEAPINVENTORY_PRIMARY;
    }

    uint32_t IW4Campaign_FindPrimaryForHeldWeapon(const gclient_s *client, uint32_t heldWeapon)
    {
        if (!client || !heldWeapon)
            return 0;

        const uint32_t weaponCount = std::min<uint32_t>(BG_GetNumWeapons(), ARRAY_COUNT(client->ps.weaponmodels));
        for (uint32_t primary = 1; primary < weaponCount; ++primary)
        {
            if (!IW4Campaign_IsOwnedPrimaryWeapon(client, primary))
                continue;

            uint32_t candidate = primary;
            uint32_t remaining = weaponCount;
            while (candidate && candidate < weaponCount && remaining--)
            {
                if (candidate == heldWeapon)
                    return primary;

                const WeaponDef *weaponDef = BG_GetWeaponDef(candidate);
                if (!weaponDef)
                    break;
                candidate = weaponDef->altWeaponIndex;
            }
        }
        return 0;
    }

    void __cdecl IW4Campaign_GetCurrentPrimaryWeapon(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> GetCurrentPrimaryWeapon()");
            return;
        }

        const gentity_s *player = &g_entities[entref.entnum];
        const gclient_s *client = player->client;
        if (!ClientPlaying(const_cast<gentity_s *>(player)))
        {
            Scr_AddString("none");
            return;
        }

        uint32_t primary = 0;
        if (IW4Campaign_IsOwnedPrimaryWeapon(client, client->ps.weapon))
            primary = client->ps.weapon;
        else
            primary = IW4Campaign_FindPrimaryForHeldWeapon(client, client->ps.weapon);

        if (!primary && IW4Campaign_IsOwnedPrimaryWeapon(client, client->lastWeapon))
            primary = client->lastWeapon;
        if (!primary)
            primary = IW4Campaign_FindPrimaryForHeldWeapon(client, client->lastWeapon);

        if (!primary)
        {
            const uint32_t weaponCount = std::min<uint32_t>(BG_GetNumWeapons(), ARRAY_COUNT(client->ps.weaponmodels));
            for (uint32_t weaponIndex = 1; weaponIndex < weaponCount; ++weaponIndex)
            {
                if (IW4Campaign_IsOwnedPrimaryWeapon(client, weaponIndex))
                {
                    primary = weaponIndex;
                    break;
                }
            }
        }

        Scr_AddString(primary ? BG_GetWeaponDef(primary)->szInternalName : "none");
    }

    void __cdecl IW4Campaign_SetOffhandPrimaryClass(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("USAGE: <player> SetOffhandPrimaryClass( <class or weapon> )");
            return;
        }

        const char *className = Scr_GetString(0);
        uint32_t classValue = OFFHAND_CLASS_NONE;
        if (!I_stricmp(className, "frag"))
            classValue = 1;
        else if (!I_stricmp(className, "smoke"))
            classValue = 2;
        else if (!I_stricmp(className, "flash"))
            classValue = 3;
        else if (!I_stricmp(className, "throwingknife"))
            classValue = 4;
        else if (!I_stricmp(className, "other"))
            classValue = 5;
        else if (I_stricmp(className, "none"))
        {
            // IW4 also accepts a weapon script name and stores that weapon's
            // offhand class. Match the existing weapon registry without
            // forcing an unrelated asset registration from this setter.
            const uint32_t weaponIndex = BG_FindWeaponIndexForName(className);
            if (weaponIndex)
                classValue = BG_GetWeaponDef(weaponIndex)->offhandClass;
        }

        g_entities[entref.entnum].client->campaignOffhandPrimaryClass = classValue;
    }

    void __cdecl IW4Campaign_IsUsingTurret(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> IsUsingTurret()");
            return;
        }

        const playerState_s &ps = g_entities[entref.entnum].client->ps;
        Scr_AddInt((ps.eFlags & EF_TURRET_ACTIVE) != 0);
    }

    void __cdecl IW4Campaign_EnableDeathShield(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("USAGE: <player> enableDeathShield( <enabled> )");
            return;
        }

        G_SetIW4CampaignDeathShield(entref.entnum, Scr_GetInt(0) != 0);
    }

    // Retail Steam IW4 SP's desktop method table points both stream-origin
    // methods at a one-instruction RET handler; the console streaming policy
    // is not present in this PC executable.
    void __cdecl IW4Campaign_StreamOriginNoOp(scr_entref_t)
    {
    }

    void __cdecl IW4Campaign_DisableWeaponSwitch(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> disableWeaponSwitch()");
            return;
        }

        g_entities[entref.entnum].client->ps.pm_flags |= PMF_SCRIPT_NO_WEAPON_SWITCH;
    }

    void __cdecl IW4Campaign_EnableWeaponSwitch(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> enableWeaponSwitch()");
            return;
        }

        g_entities[entref.entnum].client->ps.pm_flags &= ~PMF_SCRIPT_NO_WEAPON_SWITCH;
    }

    void __cdecl IW4Campaign_DisableUsability(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> disableUsability()");
            return;
        }

        g_entities[entref.entnum].client->ps.pm_flags |= PMF_SCRIPT_NO_USABILITY;
    }

    void __cdecl IW4Campaign_EnableUsability(scr_entref_t entref)
    {
        if (!IW4Campaign_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> enableUsability()");
            return;
        }

        g_entities[entref.entnum].client->ps.pm_flags &= ~PMF_SCRIPT_NO_USABILITY;
    }
#endif

    void __cdecl T4_GetScoreMultiplier(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        Scr_AddInt(s_t4ScoreMultiplierSet[entref.entnum] ? s_t4ScoreMultiplier[entref.entnum] : 1);
    }

    void __cdecl T4_SetScoreMultiplier(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        s_t4ScoreMultiplier[entref.entnum] = Scr_GetInt(0);
        s_t4ScoreMultiplierSet[entref.entnum] = true;
    }

    void __cdecl Campaign_GetNormalizedMovement(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("getNormalizedMovement requires a player entity");
            return;
        }
        if (entref.entnum >= svsHeader.maxclients)
        {
            Scr_ObjectError("getNormalizedMovement requires an active server client");
            return;
        }

        const usercmd_s &cmd = svs.clients[entref.entnum].lastUsercmd;
        const float movement[3] = {
            static_cast<float>(static_cast<int8_t>(cmd.forwardmove)) * (1.0f / 127.0f),
            static_cast<float>(static_cast<int8_t>(cmd.rightmove)) * (1.0f / 127.0f),
            0.0f
        };
        Scr_AddVector(movement);
    }

    void __cdecl T4_IsLookingAt(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("USAGE: <player> islookingat( <entity> )");
            return;
        }

        const gentity_s *target = Scr_GetEntity(0);
        Scr_AddBool(g_entities[entref.entnum].client->ps.cursorHintEntIndex == target->s.number);
    }

    void __cdecl T4_StopUsingTurret(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> stopusingturret()");
            return;
        }

        gentity_s &player = g_entities[entref.entnum];
        playerState_s &ps = player.client->ps;
        const int turretEntNum = ps.viewlocked_entNum;
        if ((ps.eFlags & 0x300u) == 0 || ps.viewlocked == PLAYERVIEWLOCK_NONE
            || turretEntNum < 0 || turretEntNum >= ENTITYNUM_NONE)
            return;

        gentity_s &turret = g_entities[turretEntNum];
        if (turret.s.eType != ET_MG42 || !turret.pTurretInfo
            || !turret.r.ownerNum.isDefined() || turret.r.ownerNum.ent() != &player)
            return;

        // T4's method exits only the turret the player currently owns. Reuse
        // MP's teardown so stance, view lock, and owner state stay consistent.
        G_ClientStopUsingTurret(&turret);
    }

    void __cdecl T4_DisableWeaponCycling(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> disableweaponcycling()");
            return;
        }

        g_entities[entref.entnum].client->ps.pm_flags |= PMF_SCRIPT_NO_WEAPON_CYCLING;
    }

    void __cdecl T4_EnableWeaponCycling(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <player> enableweaponcycling()");
            return;
        }

        g_entities[entref.entnum].client->ps.pm_flags &= ~PMF_SCRIPT_NO_WEAPON_CYCLING;
    }

    void __cdecl T4_GetStat(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        const int index = Scr_GetInt(0);
        if (index < 0) { Scr_ParamError(0, "WaW stat index must be non-negative"); return; }
        const auto &stats = s_t4SessionStats[entref.entnum];
        const auto it = stats.find(index);
        Scr_AddInt(it == stats.end() ? 0 : static_cast<int>(it->second));
    }

    void __cdecl T4_SetStat(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        const int index = Scr_GetInt(0);
        if (index < 0) { Scr_ParamError(0, "WaW stat index must be non-negative"); return; }
        s_t4SessionStats[entref.entnum][index] = static_cast<uint32_t>(Scr_GetInt(1));
    }

    void __cdecl T4_SetStatBit(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        const int index = Scr_GetInt(0);
        const int bit = Scr_GetInt(1);
        const int value = Scr_GetInt(2);
        if (index < 0) { Scr_ParamError(0, "WaW stat index must be non-negative"); return; }
        if (bit < 0 || bit >= 32) { Scr_ParamError(1, "WaW stat bit must be between 0 and 31"); return; }
        if (value != 0 && value != 1) { Scr_ParamError(2, "WaW stat bit value must be 0 or 1"); return; }
        uint32_t &stat = s_t4SessionStats[entref.entnum][index];
        const uint32_t mask = uint32_t{1} << bit;
        stat = value ? stat | mask : stat & ~mask;
    }

    void __cdecl T4_RevivePlayer(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        gentity_s &ent = g_entities[entref.entnum];
        gclient_s &client = *ent.client;
        if (client.sess.maxHealth <= 0)
        {
            Scr_ObjectError("reviveplayer requires an initialized player maximum health");
            return;
        }
        client.ps.damageTimer = 0;
        client.ps.damageDuration = 0;
        client.damage_fromWorld = 0;
        client.damage_blood = 0;
        client.lastStand = 0;
        client.lastStandTime = 0;
        s_t4BeingRevived[entref.entnum] = false;
        ent.health = client.sess.maxHealth;
        ent.maxHealth = client.sess.maxHealth;
        client.ps.stats[STAT_HEALTH] = ent.health;
        // Movement returns to PM_NORMAL in ClientThink. The WaW-specific
        // recovery animation and replicated revival state remain to be added.
    }

    void __cdecl IW3Campaign_RevivePlayer(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("iw3campaignreviveplayer requires a campaign player target");
            return;
        }
        if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        {
            Scr_ObjectError("iw3campaignreviveplayer is only available in CoD4 campaign co-op");
            return;
        }
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("USAGE: <downed player> iw3campaignreviveplayer( <reviver> )");
            return;
        }

        gentity_s &target = g_entities[entref.entnum];
        gentity_s *reviver = Scr_GetEntity(0);
        if (!reviver || !reviver->client || reviver == &target
            || target.client->sess.connected != CON_CONNECTED
            || reviver->client->sess.connected != CON_CONNECTED
            || target.client->sess.sessionState != SESS_STATE_PLAYING
            || reviver->client->sess.sessionState != SESS_STATE_PLAYING
            || !target.client->lastStand || reviver->client->lastStand)
            return;

        const uint32_t useButtons = BUTTON_USE | BUTTON_USE_RELOAD;
        if (((reviver->client->buttons | reviver->client->buttonsSinceLastFrame) & useButtons) == 0)
            return;
        if (target.client->sess.cs.team != reviver->client->sess.cs.team)
            return;

        const dvar_s *distanceDvar = Dvar_FindVar("iw3_campaign_coop_revive_distance");
        const float maxDistance = distanceDvar ? distanceDvar->current.value : 96.0f;
        const float dx = target.r.currentOrigin[0] - reviver->r.currentOrigin[0];
        const float dy = target.r.currentOrigin[1] - reviver->r.currentOrigin[1];
        const float dz = target.r.currentOrigin[2] - reviver->r.currentOrigin[2];
        if (dx * dx + dy * dy + dz * dz > maxDistance * maxDistance)
            return;

        if (target.client->sess.maxHealth <= 0)
            return;
        const dvar_s *healthDvar = Dvar_FindVar("iw3_campaign_coop_revive_health");
        const float healthFraction = healthDvar ? healthDvar->current.value : 0.5f;
        const int restoredHealth = std::clamp(
            static_cast<int>(target.client->sess.maxHealth * healthFraction + 0.5f),
            1, target.client->sess.maxHealth);

        target.client->lastStand = 0;
        target.client->lastStandTime = 0;
        target.client->ps.pm_type = PM_NORMAL;
        target.client->ps.damageTimer = 0;
        target.client->ps.damageDuration = 0;
        target.client->ps.damageCount = 0;
        target.client->damage_blood = 0;
        target.client->damage_fromWorld = 0;
        target.health = restoredHealth;
        target.maxHealth = target.client->sess.maxHealth;
        target.client->ps.stats[STAT_HEALTH] = restoredHealth;
        target.client->ps.stats[STAT_MAX_HEALTH] = target.client->sess.maxHealth;
        if (g_debugDamage->current.enabled)
            Com_Printf(CON_CHANNEL_SERVER,
                "IW3 campaign revive: reviver=%d target=%d health=%d/%d distance=%.1f\n",
                reviver->s.number, target.s.number, restoredHealth,
                target.client->sess.maxHealth, std::sqrt(dx * dx + dy * dy + dz * dz));
    }

    void __cdecl T4_StartRevive(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        // IW3's PM_DEAD shares BO1 SP's numeric value for being revived;
        // retain IW3 last-stand movement and freeze controls instead.
        s_t4BeingRevived[entref.entnum] = true;
    }

    void __cdecl T4_StopRevive(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        s_t4BeingRevived[entref.entnum] = false;
    }

    void __cdecl T4_VisionSetLastStand(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        const unsigned int count = Scr_GetNumParam();
        if (count < 1 || count > 2)
        {
            Scr_Error("USAGE: player visionsetlaststand( <name>, <seconds> )");
            return;
        }
        const char *name = Scr_GetString(0);
        if (!*name || strlen(name) >= 64)
        {
            Scr_ParamError(0, "vision set name must contain 1 to 63 characters");
            return;
        }
        for (const char *p = name; *p; ++p)
        {
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')
                || (*p >= '0' && *p <= '9') || *p == '_'))
            {
                Scr_ParamError(0, "invalid vision set name");
                return;
            }
        }
        const float seconds = count == 2 ? Scr_GetFloat(1) : 1.0f;
        if (!std::isfinite(seconds) || seconds < 0.0f || seconds > 3600.0f)
        {
            Scr_ParamError(1, "vision transition must be between 0 and 3600 seconds");
            return;
        }
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE,
            va("t4laststandvision %s %i", name, static_cast<int>(seconds * 1000.0f)));
    }

    playerState_s *Player_GetScriptState(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_GENTITIES || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("player method requires a player entity");
            return nullptr;
        }
        return &g_entities[entref.entnum].client->ps;
    }

    void __cdecl PlayerCmd_IsThrowingGrenade(scr_entref_t entref)
    {
        if (const playerState_s *ps = Player_GetScriptState(entref))
            Scr_AddBool(ps->weaponstate >= WEAPON_OFFHAND_INIT && ps->weaponstate <= WEAPON_OFFHAND_END);
    }

    void __cdecl PlayerCmd_IsFiring(scr_entref_t entref)
    {
        const playerState_s *ps = Player_GetScriptState(entref);
        if (!ps) return;
        const weaponstate_t state = ps->weaponstate;
        // The campaign query includes weapon recovery and melee phases.
        Scr_AddBool(state == WEAPON_FIRING || state == WEAPON_RECHAMBERING || state == WEAPON_MELEE_INIT
            || state == WEAPON_MELEE_FIRE || state == WEAPON_MELEE_END);
    }

    void __cdecl PlayerCmd_IsMeleeing(scr_entref_t entref)
    {
        if (const playerState_s *ps = Player_GetScriptState(entref))
            Scr_AddBool(ps->weaponstate >= WEAPON_MELEE_INIT && ps->weaponstate <= WEAPON_MELEE_END);
    }

    void __cdecl PlayerCmd_GetCurrentWeaponClipAmmo(scr_entref_t entref)
    {
        if (const playerState_s *ps = Player_GetScriptState(entref))
            Scr_AddInt(ps->weapon ? ps->ammoclip[BG_ClipForWeapon(ps->weapon)] : 0);
    }

    void __cdecl PlayerCmd_GetPlayerViewHeight(scr_entref_t entref)
    {
        if (const playerState_s *ps = Player_GetScriptState(entref))
            Scr_AddFloat(ps->viewHeightCurrent);
    }

    void __cdecl PlayerCmd_EnableInvulnerability(scr_entref_t entref)
    {
        if (playerState_s *ps = Player_GetScriptState(entref)) ps->otherFlags |= 1u;
    }

    void __cdecl PlayerCmd_DisableInvulnerability(scr_entref_t entref)
    {
        if (playerState_s *ps = Player_GetScriptState(entref)) ps->otherFlags &= ~1u;
    }

    void __cdecl IW3Campaign_SetEQLerp(scr_entref_t entref)
    {
        if (!Player_GetScriptState(entref))
            return;

        const uint32_t count = Scr_GetNumParam();
        if (count < 1 || count > 2)
        {
            Scr_Error("seteqlerp requires a lerp and optional EQ index");
            return;
        }

        float lerp = Scr_GetFloat(0);
        if (!std::isfinite(lerp) || lerp < 0.0f || lerp > 1.0f)
        {
            Scr_Error("eq lerp must be between 0 and 1");
            return;
        }
        if (count == 2)
        {
            const int eqIndex = Scr_GetInt(1);
            if (eqIndex < 0 || eqIndex > 1)
            {
                Scr_Error("eqIndex must be between 0 and 1");
                return;
            }
            if (eqIndex == 1)
                lerp = 1.0f - lerp;
        }

        SV_GameSendServerCommand(entref.entnum, SV_CMD_CAN_IGNORE, va("eqLerp %g", lerp));
    }

    void __cdecl IW3Campaign_SetEQ(scr_entref_t entref)
    {
        if (!Player_GetScriptState(entref))
            return;
        if (Scr_GetNumParam() != 7)
        {
            Scr_Error("seteq requires channel, index, band, type, gain, frequency, and Q");
            return;
        }

        const char *channelName = Scr_GetString(0);
        if (SND_GetEntChannelFromName(channelName) < 0)
        {
            Scr_ParamError(0, "Unknown EQ channel name");
            return;
        }

        const int eqIndex = Scr_GetInt(1);
        if (eqIndex < 0 || eqIndex > 1)
        {
            Scr_ParamError(1, "eqIndex must be between 0 and 1");
            return;
        }
        const int band = Scr_GetInt(2);
        if (band < 0 || band > 2)
        {
            Scr_ParamError(2, "EQ band must be between 0 and 2");
            return;
        }

        const char *typeName = Scr_GetString(3);
        SND_EQTYPE eqType = SND_EQTYPE_INVALID;
        if (!I_stricmp(typeName, "lowpass")) eqType = SND_EQTYPE_LOWPASS;
        else if (!I_stricmp(typeName, "highpass")) eqType = SND_EQTYPE_HIGHPASS;
        else if (!I_stricmp(typeName, "lowshelf")) eqType = SND_EQTYPE_LOWSHELF;
        else if (!I_stricmp(typeName, "highshelf")) eqType = SND_EQTYPE_HIGHSHELF;
        else if (!I_stricmp(typeName, "bell")) eqType = SND_EQTYPE_BELL;
        else
        {
            Scr_Error("Unknown eq filter type\n");
            return;
        }

        const float gain = Scr_GetFloat(4);
        const float frequency = Scr_GetFloat(5);
        const float q = Scr_GetFloat(6);
        if (!std::isfinite(gain))
        {
            Scr_ParamError(4, "EQ gain must be finite");
            return;
        }
        if (!std::isfinite(frequency) || frequency < 0.0f || frequency > 20000.0f)
        {
            Scr_ParamError(5, "EQ frequency must be between 0 and 20000 Hz");
            return;
        }
        if (!std::isfinite(q) || q <= 0.0f)
        {
            Scr_ParamError(6, "EQ Q must be finite and greater than zero");
            return;
        }

        SV_GameSendServerCommand(entref.entnum, SV_CMD_CAN_IGNORE,
            va("eq \"%s\" %i %i %i %g %g %g", channelName, eqIndex,
                band, static_cast<int>(eqType), gain, frequency, q));
    }

    void __cdecl IW3Campaign_SetEQBands(scr_entref_t entref)
    {
        if (!Player_GetScriptState(entref))
            return;
        if (Scr_GetNumParam() != 14)
        {
            Scr_Error("seteqbands requires channel, index, and three type/gain/frequency/Q tuples");
            return;
        }

        const char *channelName = Scr_GetString(0);
        if (SND_GetEntChannelFromName(channelName) < 0)
        {
            Scr_ParamError(0, "Unknown EQ channel name");
            return;
        }

        const int eqIndex = Scr_GetInt(1);
        if (eqIndex < 0 || eqIndex > 1)
        {
            Scr_ParamError(1, "eqIndex must be between 0 and 1");
            return;
        }

        struct EqBand
        {
            SND_EQTYPE type;
            float gain;
            float frequency;
            float q;
        } bands[3]{};

        for (int band = 0; band < 3; ++band)
        {
            const int param = 2 + band * 4;
            const char *typeName = Scr_GetString(param);
            SND_EQTYPE type = SND_EQTYPE_INVALID;
            if (!I_stricmp(typeName, "lowpass")) type = SND_EQTYPE_LOWPASS;
            else if (!I_stricmp(typeName, "highpass")) type = SND_EQTYPE_HIGHPASS;
            else if (!I_stricmp(typeName, "lowshelf")) type = SND_EQTYPE_LOWSHELF;
            else if (!I_stricmp(typeName, "highshelf")) type = SND_EQTYPE_HIGHSHELF;
            else if (!I_stricmp(typeName, "bell")) type = SND_EQTYPE_BELL;
            if (type == SND_EQTYPE_INVALID)
            {
                Scr_ParamError(param, "Unknown EQ filter type");
                return;
            }

            const float gain = Scr_GetFloat(param + 1);
            const float frequency = Scr_GetFloat(param + 2);
            const float q = Scr_GetFloat(param + 3);
            if (!std::isfinite(gain))
            {
                Scr_ParamError(param + 1, "EQ gain must be finite");
                return;
            }
            if (!std::isfinite(frequency) || frequency < 0.0f || frequency > 20000.0f)
            {
                Scr_ParamError(param + 2, "EQ frequency must be between 0 and 20000 Hz");
                return;
            }
            if (!std::isfinite(q) || q <= 0.0f)
            {
                Scr_ParamError(param + 3, "EQ Q must be finite and greater than zero");
                return;
            }

            bands[band] = { type, gain, frequency, q };
        }

        // MW2 submits all three filter bands together. The shared campaign EQ
        // path stores each band independently, so send the validated tuple set
        // through the same client command used by seteq.
        for (int band = 0; band < 3; ++band)
        {
            const EqBand &filter = bands[band];
            SV_GameSendServerCommand(entref.entnum, SV_CMD_CAN_IGNORE,
                va("eq \"%s\" %i %i %i %g %g %g", channelName, eqIndex, band,
                    static_cast<int>(filter.type), filter.gain, filter.frequency, filter.q));
        }
    }

    void __cdecl IW3Campaign_DeactivateEQ(scr_entref_t entref)
    {
        if (!Player_GetScriptState(entref))
            return;
        const uint32_t count = Scr_GetNumParam();
        if (count < 1 || count > 3)
        {
            Scr_Error("deactivateeq accepts one to three parameters");
            return;
        }

        const int eqIndex = Scr_GetInt(0);
        if (eqIndex < 0 || eqIndex > 1)
        {
            Scr_ParamError(0, "eqIndex must be between 0 and 1");
            return;
        }
        if (count >= 2 && SND_GetEntChannelFromName(Scr_GetString(1)) < 0)
        {
            Scr_ParamError(1, "Unknown EQ channel name");
            return;
        }
        if (count == 3)
        {
            const int band = Scr_GetInt(2);
            if (band < 0 || band > 2)
            {
                Scr_ParamError(2, "EQ band must be between 0 and 2");
                return;
            }
        }
        if (count == 1)
            SV_GameSendServerCommand(entref.entnum, SV_CMD_CAN_IGNORE, va("deactivateeq %i", eqIndex));
        else if (count == 2)
            SV_GameSendServerCommand(entref.entnum, SV_CMD_CAN_IGNORE,
                va("deactivateeq %i \"%s\"", eqIndex, Scr_GetString(1)));
        else
            SV_GameSendServerCommand(entref.entnum, SV_CMD_CAN_IGNORE,
                va("deactivateeq %i \"%s\" %i", eqIndex, Scr_GetString(1), Scr_GetInt(2)));
    }

    void __cdecl T4_UnsupportedBerserker(scr_entref_t)
    {
        Scr_Error("WaW berserker gameplay is not implemented in the co-op runtime");
    }

    void __cdecl T4_SetBlur(scr_entref_t entref)
    {
        Campaign_SetBlurForPlayer(entref);
    }

    void __cdecl T4_SetDoubleVision(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("SetDoubleVision requires a co-op player entity");
            return;
        }
        if (Scr_GetNumParam() != 2)
        {
            Scr_Error("USAGE: <player> SetDoubleVision( <amount>, <duration seconds> )");
            return;
        }

        const float amount = Scr_GetFloat(0);
        const float durationSeconds = Scr_GetFloat(1);
        if (!std::isfinite(amount) || amount < 0.0f)
        {
            Scr_ParamError(0, "double-vision amount must be finite and nonnegative");
            return;
        }
        if (!std::isfinite(durationSeconds) || durationSeconds < 0.0f
            || durationSeconds > static_cast<float>((std::numeric_limits<int>::max)()) / 1000.0f)
        {
            Scr_ParamError(1, "duration must be finite, nonnegative, and within millisecond range");
            return;
        }

        // The Xbox SP handler sends command 0x34 with duration in milliseconds
        // and the target amount. Preserve that client contract for the native
        // AMD64 view effect.
        const int durationMilliseconds = static_cast<int>(durationSeconds * 1000.0f);
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE,
            va("%c %i %g", 0x34, durationMilliseconds, amount));
    }

    void __cdecl T4_StartCameraTween(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("StartCameraTween requires a co-op player entity");
            return;
        }
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("USAGE: <player> StartCameraTween( <duration seconds> )");
            return;
        }

        const float durationSeconds = Scr_GetFloat(0);
        if (!std::isfinite(durationSeconds) || durationSeconds < 0.0f
            || durationSeconds > static_cast<float>((std::numeric_limits<int>::max)()) / 1000.0f)
        {
            Scr_ParamError(0, "duration must be finite, nonnegative, and within millisecond range");
            return;
        }

        // The Xbox SP handler stores this duration in camera state so the
        // viewpoint can blend across the subsequent link or unlink transition.
        const int durationMilliseconds = static_cast<int>(durationSeconds * 1000.0f + 0.5f);
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE,
            va("%c %i", 0x35, durationMilliseconds));
    }

    void __cdecl IW3Campaign_AllowMelee(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_GENTITIES || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("allowMelee requires a player entity");
            return;
        }

        gclient_s *client = g_entities[entref.entnum].client;
        if (Scr_GetInt(0))
            client->ps.pm_flags &= ~PMF_SCRIPT_NO_MELEE;
        else
            client->ps.pm_flags |= PMF_SCRIPT_NO_MELEE;
    }

    void IW3Campaign_SetStancePermission(scr_entref_t entref, uint32_t noStanceFlag)
    {
        if (entref.classnum || entref.entnum >= MAX_GENTITIES || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("stance permission requires a player entity");
            return;
        }
        gclient_s *client = g_entities[entref.entnum].client;
        if (Scr_GetInt(0))
            client->ps.pm_flags &= ~noStanceFlag;
        else
            client->ps.pm_flags |= noStanceFlag;
    }

    void __cdecl IW3Campaign_AllowStand(scr_entref_t entref)
    {
        IW3Campaign_SetStancePermission(entref, PMF_SCRIPT_NO_STAND);
    }

    void __cdecl IW3Campaign_AllowCrouch(scr_entref_t entref)
    {
        IW3Campaign_SetStancePermission(entref, PMF_SCRIPT_NO_CROUCH);
    }

    void __cdecl IW3Campaign_AllowProne(scr_entref_t entref)
    {
        IW3Campaign_SetStancePermission(entref, PMF_SCRIPT_NO_PRONE);
    }

    void __cdecl IW3Campaign_AllowLean(scr_entref_t entref)
    {
        IW3Campaign_SetStancePermission(entref, PMF_SCRIPT_NO_LEAN);
    }

    void __cdecl IW3Campaign_SetVelocity(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_GENTITIES || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("setVelocity requires a player entity");
            return;
        }
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("setVelocity requires one vector");
            return;
        }
        Scr_GetVector(0, g_entities[entref.entnum].client->ps.velocity);
    }

    void __cdecl IW3Campaign_ForceViewmodelAnimation(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_GENTITIES || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("forceViewmodelAnimation requires a player entity");
            return;
        }
        if (Scr_GetNumParam() != 2)
        {
            Scr_Error("forceViewmodelAnimation requires a weapon and animation name");
            return;
        }

        const char *weaponName = Scr_GetString(0);
        const int weaponIndex = G_GetWeaponIndexForName(weaponName);
        Scr_VerifyWeaponIndex(weaponIndex, weaponName);
        const char *animationName = Scr_GetString(1);
        int weaponState;
        if (!I_stricmp(animationName, "reload"))
            weaponState = 7;
        else if (!I_stricmp(animationName, "fire"))
            weaponState = 5;
        else if (!I_stricmp(animationName, "NVG_up"))
            weaponState = 26;
        else if (!I_stricmp(animationName, "NVG_down"))
            weaponState = 25;
        else
        {
            Scr_Error(va("Animation name \"%s\" is not supported by this function.\n", animationName));
            return;
        }

        playerState_s &ps = g_entities[entref.entnum].client->ps;
        ps.weapFlags |= 0x400u;
        ps.forcedViewAnimWeaponIdx = static_cast<uint32_t>(weaponIndex);
        ps.forcedViewAnimWeaponState = weaponState;
        if (Dvar_GetBool("iw3_campaignIntroDiagnostics"))
            Com_Printf(CON_CHANNEL_SERVER,
                "IW3 intro forceviewmodel request: player %u weapon %u state %d flag 0x%08x current weapon %u/state %d/time %d.\n",
                entref.entnum, ps.forcedViewAnimWeaponIdx, ps.forcedViewAnimWeaponState,
                ps.weapFlags, ps.weapon, ps.weaponstate, ps.weaponTime);
    }

    void __cdecl IW3Campaign_EnableHealthShield(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_GENTITIES || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("enablehealthshield requires a player entity");
            return;
        }

        gclient_s *client = g_entities[entref.entnum].client;
        const bool enabled = Scr_GetInt(0) != 0;
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        {
            G_SetIW3CampaignHealthShield(entref.entnum, enabled);
            return;
        }
        if (enabled) client->ps.otherFlags |= 1u;
        else client->ps.otherFlags &= ~1u;
    }

    void __cdecl IW3Campaign_NotifyOnCommand(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_GENTITIES || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("notifyOnCommand requires a player entity");
            return;
        }
        if (Scr_GetNumParam() != 2)
        {
            Scr_Error("USAGE: <player> notifyOnCommand( <notify>, <command> )\n");
            return;
        }

        Cmd_RegisterNotification(Scr_GetString(1), Scr_GetString(0));
    }

    void __cdecl T4_UnsupportedStancePermission(scr_entref_t)
    {
        Scr_Error("WaW stance and lean permissions are not implemented for co-op player prediction");
    }

    void __cdecl T4_UnsupportedAchievement(scr_entref_t)
    {
        Scr_Error("WaW achievement awards are not implemented in the co-op runtime");
    }

    void __cdecl T4_ShowViewModel(scr_entref_t entref)
    {
        if (T4_ValidatePlayer(entref))
            SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, "t4viewmodel 1");
    }

    void __cdecl T4_HideViewModel(scr_entref_t entref)
    {
        if (!T4_ValidatePlayer(entref)) return;
        playerState_s *ps = &g_entities[entref.entnum].client->ps;
        const weaponstate_t state = ps->weaponstate;
        if (state == WEAPON_RELOADING || state == WEAPON_RELOAD_START || state == WEAPON_RELOAD_END
            || state == WEAPON_RELOAD_START_INTERUPT || state == WEAPON_RELOADING_INTERUPT)
            BG_AddPredictableEventToPlayerstate(EV_STOP_WEAPON_SOUND, state, ps);
        PM_ResetWeaponState(ps);
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, "t4viewmodel 0");
    }

    void __cdecl IW3Campaign_HideViewModel(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("hideViewModel requires a campaign player");
            return;
        }

        playerState_s *ps = &g_entities[entref.entnum].client->ps;
        const weaponstate_t state = ps->weaponstate;
        if (state == WEAPON_RELOADING || state == WEAPON_RELOAD_START || state == WEAPON_RELOAD_END
            || state == WEAPON_RELOAD_START_INTERUPT || state == WEAPON_RELOADING_INTERUPT)
            BG_AddPredictableEventToPlayerstate(EV_STOP_WEAPON_SOUND, state, ps);
        PM_ResetWeaponState(ps);
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, "hideViewModel");
    }

    void __cdecl IW3Campaign_ShowViewModel(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("showViewModel requires a campaign player");
            return;
        }
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, "showViewModel");
    }

    void __cdecl T4_UnsupportedArcadeLeaderboard(scr_entref_t)
    {
        Scr_Error("WaW arcade leaderboard access is not implemented in the co-op runtime");
    }
}

void GScr_ClearIW3CampaignCommandNotifies()
{
    while (s_iw3CampaignCommandNotifyRead != s_iw3CampaignCommandNotifyWrite)
    {
        IW3CampaignQueuedCommandNotify &queued = s_iw3CampaignQueuedCommandNotifies[
            s_iw3CampaignCommandNotifyRead % IW3_CAMPAIGN_QUEUED_COMMAND_NOTIFY_MAX];
        SL_RemoveRefToString(queued.notify);
        for (uint16_t i = 0; i < queued.argc; ++i)
            SL_RemoveRefToString(queued.args[i]);
        ++s_iw3CampaignCommandNotifyRead;
    }
    s_iw3CampaignCommandNotifyRead = 0;
    s_iw3CampaignCommandNotifyWrite = 0;
}

void G_AddIW3CampaignCommandNotify(uint16_t notify)
{
    iassert(Sys_IsMainThread());
    if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        return;

    if (s_iw3CampaignCommandNotifyWrite - s_iw3CampaignCommandNotifyRead
        >= IW3_CAMPAIGN_QUEUED_COMMAND_NOTIFY_MAX)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "Dropped CoD4 campaign command notify: queue is full.\n");
        return;
    }

    const int nesting = cmd_args.nesting;
    if (nesting < 0 || nesting >= CMD_MAX_NESTING)
        return;

    IW3CampaignQueuedCommandNotify &queued = s_iw3CampaignQueuedCommandNotifies[
        s_iw3CampaignCommandNotifyWrite % IW3_CAMPAIGN_QUEUED_COMMAND_NOTIFY_MAX];
    queued.notify = notify;
    SL_AddRefToString(notify);
    int argc = cmd_args.argc[nesting];
    if (argc > 10)
        argc = 10;
    queued.argc = static_cast<uint16_t>(argc);
    for (int i = 0; i < argc; ++i)
    {
        const uint32_t arg = SL_GetString(Cmd_Argv(i), 0);
        iassert(arg == static_cast<uint16_t>(arg));
        queued.args[i] = static_cast<uint16_t>(arg);
    }
    ++s_iw3CampaignCommandNotifyWrite;
}

void GScr_ProcessIW3CampaignCommandNotifies()
{
    if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || !Scr_IsSystemActive())
    {
        GScr_ClearIW3CampaignCommandNotifies();
        return;
    }

    bool processed = false;
    while (s_iw3CampaignCommandNotifyRead != s_iw3CampaignCommandNotifyWrite)
    {
        IW3CampaignQueuedCommandNotify &queued = s_iw3CampaignQueuedCommandNotifies[
            s_iw3CampaignCommandNotifyRead % IW3_CAMPAIGN_QUEUED_COMMAND_NOTIFY_MAX];
        for (uint16_t i = 0; i < queued.argc; ++i)
        {
            Scr_AddConstString(queued.args[i]);
            SL_RemoveRefToString(queued.args[i]);
        }
        Scr_Notify(&g_entities[0], queued.notify, queued.argc);
        SL_RemoveRefToString(queued.notify);
        ++s_iw3CampaignCommandNotifyRead;
        processed = true;
    }
    s_iw3CampaignCommandNotifyRead = 0;
    s_iw3CampaignCommandNotifyWrite = 0;

    if (processed)
        Scr_RunCurrentThreads();
}

bool T4Coop_IsBeingRevived(unsigned int clientNum)
{
    return DB_IsT4CoopSession() && clientNum < 64 && s_t4BeingRevived[clientNum];
}

void T4_ResetScoreMultiplier(unsigned int clientNum)
{
    if (clientNum < 64)
    {
        s_t4ScoreMultiplierSet[clientNum] = false;
        s_t4SessionStats[clientNum].clear();
        s_t4BeingRevived[clientNum] = false;
    }
}

void __cdecl PlayerCmd_giveWeapon(scr_entref_t entref)
{
    int32_t wasGivenWeapon; // eax
    byte weaponModel; // [esp+0h] [ebp-60h]
    gentity_s *pSelf; // [esp+4h] [ebp-5Ch]
    const char *weaponName; // [esp+8h] [ebp-58h]
    bool hadWeapon; // [esp+Ch] [ebp-54h]
    char svcmd[64]; // [esp+10h] [ebp-50h] BYREF
    int32_t weaponIndex; // [esp+54h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+58h] [ebp-8h]
    playerState_s *ps; // [esp+5Ch] [ebp-4h]
    int32_t parameterCount;
#ifdef KISAK_UNIFIED_RUNTIME
    const bool iw4Campaign = DB_IsIW4CampaignSession();
    bool dualWield = false;
#endif

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }

    weaponName = Scr_GetString(0);
    weaponIndex = G_GetWeaponIndexForName(weaponName);
#ifdef KISAK_UNIFIED_RUNTIME
    if (iw4Campaign)
        Scr_VerifyWeaponIndex(weaponIndex, weaponName);
#endif

    iassert(pSelf->client);
    ps = &pSelf->client->ps;
    iassert(ps);
    hadWeapon = Com_BitCheckAssert(ps->weapons, weaponIndex, 16);
    parameterCount = Scr_GetNumParam();
#ifdef KISAK_UNIFIED_RUNTIME
    if (iw4Campaign)
    {
        if (parameterCount > 3)
        {
            Scr_Error("USAGE: <player> giveWeapon( <weapon>, [modelIndex], [dualWield] )");
            return;
        }
        dualWield = parameterCount >= 3 && Scr_GetInt(2) != 0;
    }
#endif
    if (parameterCount == 2
#ifdef KISAK_UNIFIED_RUNTIME
        || (iw4Campaign && parameterCount >= 2)
#endif
        )
    {
        weapDef = BG_GetWeaponDef(weaponIndex);
#ifdef KISAK_UNIFIED_RUNTIME
        if (iw4Campaign)
        {
            const int32_t requestedModel = Scr_GetInt(1);
            weaponModel = requestedModel >= 0
                && requestedModel < ARRAY_COUNT(weapDef->gunXModel)
                && weapDef->gunXModel[requestedModel]
                ? static_cast<byte>(requestedModel) : 0;
        }
        else
#endif
        {
            weaponModel = static_cast<byte>(Scr_GetInt(1));
            if ((uint32_t)weaponModel >= 0x100)
            {
                weaponModel = 0;
                wasGivenWeapon = G_GivePlayerWeapon(&pSelf->client->ps, weaponIndex, 0);
                goto LABEL_20;
            }
            if (!weapDef->gunXModel[weaponModel])
                weaponModel = 0;
        }
    }
    else
    {
        weaponModel = 0;
    }
    wasGivenWeapon = G_GivePlayerWeapon(&pSelf->client->ps, weaponIndex, weaponModel);
LABEL_20:
#ifdef KISAK_UNIFIED_RUNTIME
    if (iw4Campaign)
        IW4Campaign_SetDualWieldWeaponChain(pSelf->client, weaponIndex, dualWield);
#endif
    if (DB_IsIW3CampaignSession() && Dvar_GetBool("iw3_campaignIntroDiagnostics"))
    {
        const bool ownsWeapon = weaponIndex > 0 && weaponIndex < 256
            && Com_BitCheckAssert(ps->weapons, weaponIndex, 16);
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 intro loadout giveweapon: player %u requested '%s' index %d model %u given %d owns %d current %d state %d viewmodel %u ammoClip %d ammoStock %d.\n",
            entref.entnum, weaponName ? weaponName : "<null>", weaponIndex, weaponModel,
            wasGivenWeapon, ownsWeapon, ps->weapon, ps->weaponstate, ps->viewmodelIndex,
            weaponIndex > 0 && weaponIndex < 256 ? ps->ammoclip[BG_ClipForWeapon(weaponIndex)] : -1,
            weaponIndex > 0 && weaponIndex < 256 ? ps->ammo[BG_AmmoForWeapon(weaponIndex)] : -1);
    }
    if (wasGivenWeapon)
    {
        _snprintf(svcmd, 0x40u, "%c \"%i\"", 74, 1);
        svcmd[63] = 0;
        SV_GameSendServerCommand(pSelf - g_entities, SV_CMD_CAN_IGNORE, svcmd);
        G_InitializeAmmo(pSelf, weaponIndex, weaponModel, hadWeapon);
    }
}

void __cdecl G_InitializeAmmo(gentity_s *pSelf, int32_t weaponIndex, uint8_t weaponModel, int32_t hadWeapon)
{
    gclient_s *client; // [esp+0h] [ebp-14h]
    int32_t numWeapons; // [esp+4h] [ebp-10h]
    int32_t startWeapon; // [esp+8h] [ebp-Ch]
    int32_t ammoGive; // [esp+Ch] [ebp-8h]
    WeaponDef *weapDef; // [esp+10h] [ebp-4h]

    startWeapon = weaponIndex;
    numWeapons = BG_GetNumWeapons();
    weapDef = BG_GetWeaponDef(weaponIndex);
    if (!weapDef)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 77, 0, "%s", "weapDef");
    if (!pSelf)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 79, 0, "%s", "pSelf");
    if (!pSelf->client)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 80, 0, "%s", "pSelf->client");
    do
    {
        ammoGive = G_GetNeededStartAmmo(pSelf, weapDef);
        if (ammoGive <= 0)
        {
            if (!hadWeapon)
                Fill_Clip(&pSelf->client->ps, weaponIndex);
        }
        else
        {
            Add_Ammo(pSelf, weaponIndex, weaponModel, ammoGive, hadWeapon == 0);
        }
        weaponIndex = weapDef->altWeaponIndex;
        weapDef = BG_GetWeaponDef(weaponIndex);
        if (!weapDef)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 92, 0, "%s", "weapDef");
        if (--numWeapons < 0)
            MyAssertHandler(
                ".\\game_mp\\g_client_script_cmd_mp.cpp",
                95,
                0,
                "%s\n\t(weapDef->szDisplayName) = %s",
                "(numWeapons >= 0)",
                weapDef->szDisplayName);
        if (!weaponIndex || weaponIndex == startWeapon || numWeapons < 0)
            break;
        client = pSelf->client;
        if (!client)
            MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_weapons.h", 229, 0, "%s", "ps");
    } while (Com_BitCheckAssert(client->ps.weapons, weaponIndex, 16));
}

int32_t __cdecl G_GetNeededStartAmmo(gentity_s *pSelf, WeaponDef *weapDef)
{
    WeaponDef *thisWeapDef; // [esp+0h] [ebp-14h]
    int32_t applicableOwnedAmmo; // [esp+8h] [ebp-Ch]
    uint32_t weapIndex; // [esp+Ch] [ebp-8h]
    gclient_s *ps; // [esp+10h] [ebp-4h]

    if (!pSelf)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 34, 0, "%s", "pSelf");
    if (!pSelf->client)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 35, 0, "%s", "pSelf->client");
    if (!weapDef)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 36, 0, "%s", "weapDef");
    ps = pSelf->client;
    applicableOwnedAmmo = ps->ps.ammo[weapDef->iAmmoIndex];
    for (weapIndex = 0; weapIndex <= bg_lastParsedWeaponIndex; ++weapIndex)
    {
        thisWeapDef = BG_GetWeaponDef(weapIndex);
        if (thisWeapDef->iAmmoIndex == weapDef->iAmmoIndex)
        {
            if (!ps)
                MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_weapons.h", 229, 0, "%s", "ps");
            if (Com_BitCheckAssert(ps->ps.weapons, weapIndex, 16))
            {
                if (weapDef != thisWeapDef)
                    applicableOwnedAmmo -= thisWeapDef->iStartAmmo - ps->ps.ammoclip[thisWeapDef->iClipIndex];
            }
        }
    }
    if (applicableOwnedAmmo < 0)
        applicableOwnedAmmo = 0;
    return weapDef->iStartAmmo - applicableOwnedAmmo;
}

void __cdecl PlayerCmd_takeWeapon(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-Ch]
    int32_t iWeaponIndex; // [esp+4h] [ebp-8h]
    const char *pszWeaponName; // [esp+8h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 151, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pszWeaponName = Scr_GetString(0);
    iWeaponIndex = G_GetWeaponIndexForName(pszWeaponName);
    BG_TakePlayerWeapon(&pSelf->client->ps, iWeaponIndex, 1);
#ifdef KISAK_UNIFIED_RUNTIME
    if (DB_IsIW4CampaignSession())
        IW4Campaign_SetDualWieldWeaponChain(pSelf->client, iWeaponIndex, false);
#endif
}

void __cdecl PlayerCmd_takeAllWeapons(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-8h]
    uint32_t weapIndex; // [esp+4h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 164, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pSelf->client->ps.weapon = 0;
    for (weapIndex = 1; weapIndex < BG_GetNumWeapons(); ++weapIndex)
        BG_TakePlayerWeapon(&pSelf->client->ps, weapIndex, 1);
#ifdef KISAK_UNIFIED_RUNTIME
    if (DB_IsIW4CampaignSession())
        memset(pSelf->client->campaignDualWieldWeapons, 0,
            sizeof(pSelf->client->campaignDualWieldWeapons));
#endif
}

void __cdecl PlayerCmd_getCurrentWeapon(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-10h]
    int32_t weapon; // [esp+4h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+8h] [ebp-8h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 192, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (ClientPlaying(pSelf) && (weapon = pSelf->client->ps.weapon, weapon > 0))
    {
        weapDef = BG_GetWeaponDef(weapon);
        Scr_AddString((char *)weapDef->szInternalName);
    }
    else
    {
        Scr_AddString("none");
    }
}

bool __cdecl ClientPlaying(gentity_s *pSelf)
{
    if (!pSelf->client)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 179, 0, "%s", "pSelf->client");
    if (pSelf->client->sess.connected == CON_DISCONNECTED)
        MyAssertHandler(
            ".\\game_mp\\g_client_script_cmd_mp.cpp",
            180,
            0,
            "%s",
            "pSelf->client->sess.connected != CON_DISCONNECTED");
    return pSelf->client->sess.sessionState == SESS_STATE_PLAYING;
}

void __cdecl PlayerCmd_getCurrentOffhand(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-8h]
    WeaponDef *weapDef; // [esp+4h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 218, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (ClientPlaying(pSelf) && pSelf->client->ps.offHandIndex > 0)
    {
        weapDef = BG_GetWeaponDef(pSelf->client->ps.offHandIndex);
        Scr_AddString((char *)weapDef->szInternalName);
    }
    else
    {
        Scr_AddString("none");
    }
}

void __cdecl PlayerCmd_setOffhandSecondaryClass(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+4h] [ebp-8h]
    int32_t sf_text; // [esp+8h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 242, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (Scr_GetNumParam() == 1)
    {
        sf_text = Scr_GetConstString(0);
        if (sf_text == scr_const.flash)
        {
            pSelf->client->ps.offhandSecondary = PLAYER_OFFHAND_SECONDARY_FLASH;
        }
        else if (sf_text == scr_const.smoke)
        {
            pSelf->client->ps.offhandSecondary = PLAYER_OFFHAND_SECONDARY_SMOKE;
        }
        else
        {
            Scr_Error("Must specify either 'smoke' or 'flash' class to set secondary offhand to.\n");
        }
    }
    else
    {
        Scr_Error("Incorrect number of parameters.\n");
    }
}

void __cdecl PlayerCmd_getOffhandSecondaryClass(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 265, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (pSelf->client->ps.offhandSecondary == PLAYER_OFFHAND_SECONDARY_FLASH)
    {
        Scr_AddConstString(scr_const.flash);
    }
    else
    {
        if (pSelf->client->ps.offhandSecondary)
            MyAssertHandler(
                ".\\game_mp\\g_client_script_cmd_mp.cpp",
                273,
                0,
                "%s",
                "pSelf->client->ps.offhandSecondary == PLAYER_OFFHAND_SECONDARY_SMOKE");
        Scr_AddConstString(scr_const.smoke);
    }
}

void __cdecl PlayerCmd_hasWeapon(scr_entref_t entref)
{
    const char *v1; // eax
    gclient_s *client; // [esp+0h] [ebp-10h]
    gentity_s *pSelf; // [esp+4h] [ebp-Ch]
    uint32_t iWeaponIndex; // [esp+8h] [ebp-8h]
    const char *pszWeaponName; // [esp+Ch] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 284, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pszWeaponName = Scr_GetString(0);
    iWeaponIndex = BG_FindWeaponIndexForName(pszWeaponName);
    if (!iWeaponIndex)
        goto LABEL_13;
    client = pSelf->client;
    if (!client)
        MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_weapons.h", 229, 0, "%s", "ps");
    if (Com_BitCheckAssert(client->ps.weapons, iWeaponIndex, 16))
        Scr_AddBool(1);
    else
        LABEL_13:
    Scr_AddBool(0);
}

void __cdecl PlayerCmd_switchToWeapon(scr_entref_t entref)
{
    gclient_s *client; // [esp+0h] [ebp-10h]
    gentity_s *pSelf; // [esp+4h] [ebp-Ch]
    uint32_t iWeaponIndex; // [esp+8h] [ebp-8h]
    const char *pszWeaponName; // [esp+Ch] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 301, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    pszWeaponName = Scr_GetString(0);
    iWeaponIndex = G_GetWeaponIndexForName(pszWeaponName);
    if (!iWeaponIndex)
    {
        Scr_ParamError(0, va("unknown weapon '%s'", pszWeaponName));
    }
    client = pSelf->client;
    if (!client)
        MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_weapons.h", 229, 0, "%s", "ps");
    if (Com_BitCheckAssert(client->ps.weapons, iWeaponIndex, 16))
    {
        G_SelectWeaponIndex(entref.entnum, iWeaponIndex);
        if (DB_IsIW3CampaignSession() && Dvar_GetBool("iw3_campaignIntroDiagnostics"))
            Com_Printf(CON_CHANNEL_SERVER,
                "IW3 intro loadout switchtoweapon: player %u requested '%s' index %u, current %u state %d time %d owns %d.\n",
                entref.entnum, pszWeaponName, iWeaponIndex, client->ps.weapon, client->ps.weaponstate,
                client->ps.weaponTime, Com_BitCheckAssert(client->ps.weapons, iWeaponIndex, 16));
        Scr_AddBool(1);
    }
    else
    {
        Scr_AddBool(0);
    }
}

void __cdecl PlayerCmd_switchToOffhand(scr_entref_t entref)
{
    gclient_s *client; // [esp+0h] [ebp-10h]
    gentity_s *pSelf; // [esp+4h] [ebp-Ch]
    int32_t iWeaponIndex; // [esp+8h] [ebp-8h]
    const char *pszWeaponName; // [esp+Ch] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    pszWeaponName = Scr_GetString(0);
    iWeaponIndex = G_GetWeaponIndexForName(pszWeaponName);
    if (!iWeaponIndex)
    {
        Scr_ParamError(0, va("unknown weapon '%s'", pszWeaponName));
    }
    client = pSelf->client;
    if (!client)
        MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_weapons.h", 229, 0, "%s", "ps");
    if (Com_BitCheckAssert(client->ps.weapons, iWeaponIndex, 16))
    {
        G_SetEquippedOffHand(entref.entnum, iWeaponIndex);
        Scr_AddBool(1);
    }
    else
    {
        Scr_AddBool(0);
    }
}

void __cdecl PlayerCmd_giveStartAmmo(scr_entref_t entref)
{
    const char *v1; // eax
    gclient_s *client; // [esp+0h] [ebp-10h]
    gentity_s *pSelf; // [esp+4h] [ebp-Ch]
    uint32_t iWeaponIndex; // [esp+8h] [ebp-8h]
    const char *pszWeaponName; // [esp+Ch] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pszWeaponName = Scr_GetString(0);
    iWeaponIndex = G_GetWeaponIndexForName(pszWeaponName);
    client = pSelf->client;
    if (!client)
        MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_weapons.h", 229, 0, "%s", "ps");
    if (Com_BitCheckAssert(client->ps.weapons, iWeaponIndex, 16))
        G_InitializeAmmo(pSelf, iWeaponIndex, pSelf->client->ps.weaponmodels[iWeaponIndex], 0);
}

void __cdecl PlayerCmd_giveMaxAmmo(scr_entref_t entref)
{
    gclient_s *client; // [esp+0h] [ebp-1Ch]
    gentity_s *pSelf; // [esp+4h] [ebp-18h]
    const char *weaponName; // [esp+8h] [ebp-14h]
    int32_t maxWeaponAmmo; // [esp+Ch] [ebp-10h]
    int32_t weaponIndex; // [esp+10h] [ebp-Ch]
    int32_t ammoGive; // [esp+14h] [ebp-8h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    weaponName = Scr_GetString(0);
    weaponIndex = G_GetWeaponIndexForName(weaponName);
    client = pSelf->client;
    if (!client)
        MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_weapons.h", 229, 0, "%s", "ps");
    if (Com_BitCheckAssert(client->ps.weapons, weaponIndex, 16))
    {
        maxWeaponAmmo = BG_GetAmmoPlayerMax(&pSelf->client->ps, weaponIndex, 0);
        ammoGive = maxWeaponAmmo - pSelf->client->ps.ammo[BG_GetWeaponDef(weaponIndex)->iAmmoIndex];
        if (ammoGive > 0)
            Add_Ammo(pSelf, weaponIndex, pSelf->client->ps.weaponmodels[weaponIndex], ammoGive, 0);
    }
}

void __cdecl PlayerCmd_getFractionStartAmmo(scr_entref_t entref)
{
    const char *v1; // eax
    gclient_s *client; // [esp+4h] [ebp-18h]
    gentity_s *pSelf; // [esp+8h] [ebp-14h]
    int32_t iWeaponIndex; // [esp+Ch] [ebp-10h]
    const char *pszWeaponName; // [esp+10h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+14h] [ebp-8h]
    float fAmmoFrac; // [esp+18h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pszWeaponName = Scr_GetString(0);
    iWeaponIndex = G_GetWeaponIndexForName(pszWeaponName);
    client = pSelf->client;
    if (!client)
        MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_weapons.h", 229, 0, "%s", "ps");
    if (Com_BitCheckAssert(client->ps.weapons, iWeaponIndex, 16)
        && (weapDef = BG_GetWeaponDef(iWeaponIndex), weapDef->iStartAmmo >= 1))
    {
        if (pSelf->client->ps.ammo[weapDef->iAmmoIndex] >= 1)
        {
            fAmmoFrac = (double)pSelf->client->ps.ammo[weapDef->iAmmoIndex] / (double)weapDef->iStartAmmo;
            Scr_AddFloat(fAmmoFrac);
        }
        else
        {
            Scr_AddFloat(0.0f);
        }
    }
    else
    {
        Scr_AddFloat(1.0f);
    }
}

void __cdecl PlayerCmd_getFractionMaxAmmo(scr_entref_t entref)
{
    const char *v1; // eax
    gclient_s *client; // [esp+4h] [ebp-18h]
    gentity_s *pSelf; // [esp+8h] [ebp-14h]
    int32_t iWeaponIndex; // [esp+Ch] [ebp-10h]
    const char *pszWeaponName; // [esp+10h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+14h] [ebp-8h]
    float fAmmoFrac; // [esp+18h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pszWeaponName = Scr_GetString(0);
    iWeaponIndex = G_GetWeaponIndexForName(pszWeaponName);
    client = pSelf->client;
    if (!client)
        MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_weapons.h", 229, 0, "%s", "ps");
    if (Com_BitCheckAssert(client->ps.weapons, iWeaponIndex, 16)
        && (weapDef = BG_GetWeaponDef(iWeaponIndex), weapDef->iMaxAmmo >= 1))
    {
        if (pSelf->client->ps.ammo[weapDef->iAmmoIndex] >= 1)
        {
            fAmmoFrac = (double)pSelf->client->ps.ammo[weapDef->iAmmoIndex] / (double)weapDef->iMaxAmmo;
            Scr_AddFloat(fAmmoFrac);
        }
        else
        {
            Scr_AddFloat(0.0f);
        }
    }
    else
    {
        Scr_AddFloat(1.0f);
    }
}

void __cdecl PlayerCmd_setOrigin(scr_entref_t entref)
{
    const char *v1; // eax
    float *v2; // [esp+4h] [ebp-18h]
    float *origin; // [esp+8h] [ebp-14h]
    gentity_s *pSelf; // [esp+Ch] [ebp-10h]
    float vNewOrigin[3]; // [esp+10h] [ebp-Ch] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 452, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    Scr_GetVector(0, vNewOrigin);
    SV_UnlinkEntity(pSelf);
    origin = pSelf->client->ps.origin;
    *origin = vNewOrigin[0];
    origin[1] = vNewOrigin[1];
    origin[2] = vNewOrigin[2];
    pSelf->client->ps.origin[2] = pSelf->client->ps.origin[2] + 1.0;
    pSelf->client->ps.eFlags ^= 2u;
    BG_PlayerStateToEntityState(&pSelf->client->ps, &pSelf->s, 1, 1u);
    v2 = pSelf->client->ps.origin;
    pSelf->r.currentOrigin[0] = *v2;
    pSelf->r.currentOrigin[1] = v2[1];
    pSelf->r.currentOrigin[2] = v2[2];
    SV_LinkEntity(pSelf);
}

void __cdecl PlayerCmd_GetVelocity(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 476, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    Scr_AddVector(pSelf->client->ps.velocity);
}

void __cdecl PlayerCmd_setAngles(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-10h]
    float angles[3]; // [esp+4h] [ebp-Ch] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 486, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    Scr_GetVector(0, angles);
    SetClientViewAngle(pSelf, angles);
    if (!pSelf->tagInfo)
        pSelf->r.currentAngles[0] = 0.0;
}

namespace
{
    gentity_s *BotCommand_GetPlayer(scr_entref_t entref)
    {
        if (entref.classnum)
        {
            Scr_ObjectError("not an entity");
            return nullptr;
        }
        if (entref.entnum >= MAX_GENTITIES)
        {
            Scr_ObjectError("player entity is out of range");
            return nullptr;
        }

        gentity_s *player = &g_entities[entref.entnum];
        if (!player->client)
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        return player;
    }

    bool BotCommand_IsBot(int clientNum)
    {
        if (clientNum < 0 || clientNum >= sv_maxclients->current.integer || !svs.clients
            || !svs.clients[clientNum].bIsTestClient)
            return false;

        // The campaign adapter may query the test client during ClientBegin,
        // before the MP netchan's address type is reliable. In campaign mode,
        // bIsTestClient is the authoritative bot classification; retain the
        // stricter NA_BOT requirement for ordinary MP sessions.
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
            return true;
        return svs.clients[clientNum].header.netchan.remoteAddress.type == NA_BOT;
    }
}

void __cdecl PlayerCmd_botaction(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    if (!player || Scr_GetNumParam() < 1)
        return;

    const char *action = Scr_GetString(0);
    if (!action || (action[0] != '+' && action[0] != '-' && action[0] != '~'))
        return;

    const char *name = action + 1;
    int button = 0;
    if (!strcmp(name, "fire") || !strcmp(name, "attack")) button = BUTTON_ATTACK;
    else if (!strcmp(name, "sprint")) button = BUTTON_SPRINT;
    else if (!strcmp(name, "melee")) button = BUTTON_MELEE;
    else if (!strcmp(name, "activate") || !strcmp(name, "use")) button = BUTTON_USE;
    else if (!strcmp(name, "reload")) button = BUTTON_RELOAD;
    else if (!strcmp(name, "goprone") || !strcmp(name, "prone")) button = BUTTON_PRONE;
    else if (!strcmp(name, "gocrouch") || !strcmp(name, "crouch")) button = BUTTON_CROUCH;
    else if (!strcmp(name, "gostand") || !strcmp(name, "jump")) button = BUTTON_JUMP;
    else if (!strcmp(name, "ads")) button = BUTTON_ADS;
    else if (!strcmp(name, "holdbreath") || !strcmp(name, "breath")) button = BUTTON_BREATH;
    else if (!strcmp(name, "frag")) button = BUTTON_FRAG;
    else if (!strcmp(name, "smoke")) button = BUTTON_SMOKE;

    if (!button)
        return;
    if (action[0] == '~')
        SV_BotToggleUsercmdButton(player->s.number, button);
    else
        SV_BotSetUsercmdButton(player->s.number, button, action[0] == '+');
}

void __cdecl PlayerCmd_botstop(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    if (player)
        SV_BotClearUsercmd(player->s.number);
}

void __cdecl PlayerCmd_botmovement(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    const int parameterCount = Scr_GetNumParam();
    if (!player || parameterCount < 1 || parameterCount > 2)
        return;

    if (parameterCount == 1)
    {
        if (Scr_GetType(0) != VAR_INTEGER || Scr_GetInt(0) != 0)
        {
            Scr_ParamError(0, "botmovementoverride with one parameter accepts only false");
            return;
        }
        SV_BotSetUsercmdMovement(player->s.number, 0, 0);
        return;
    }
    SV_BotSetUsercmdMovement(player->s.number, Scr_GetInt(0), Scr_GetInt(1));
}

void __cdecl PlayerCmd_botmantle(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    if (!player)
        return;
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("botmantleoverride requires one boolean");
        return;
    }
    SV_BotSetUsercmdButton(player->s.number, BUTTON_JUMP, Scr_GetInt(0) != 0);
}

void __cdecl PlayerCmd_campaignbotmode(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    Scr_AddBool(player && SV_IsCampaignPlayerBotModeEnabled(player->s.number));
}

void __cdecl PlayerCmd_campaignbotleader(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    Scr_AddInt(player ? SV_GetCampaignPlayerBotLeader(player->s.number) : -1);
}

void __cdecl PlayerCmd_campaignbotcanmove(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    Scr_AddBool(player && SV_CanCampaignPlayerBotMove(player->s.number));
}

void __cdecl PlayerCmd_campaignactorstate(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    if (!player || !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || Scr_GetNumParam() != 1)
        return;

    gentity_s *actorEntity = Scr_GetEntity(0);
    actor_s *actor = actorEntity ? actorEntity->actor : nullptr;
    if (!actor || !actor->ent)
    {
        Com_Printf(CON_CHANNEL_SERVER, "Campaign actor snapshot: entity=%d actor=unavailable.\n",
            actorEntity ? actorEntity->s.number : -1);
        return;
    }

    gentity_s *target = actor->sentient && actor->sentient->targetEnt.isDefined()
        ? actor->sentient->targetEnt.ent() : nullptr;
    Com_Printf(CON_CHANNEL_SERVER,
        "Campaign actor snapshot: entity=%d origin=[%.1f %.1f %.1f] health=%d pathNodes=%u "
        "codeGoal=[%.1f %.1f %.1f] codeGoalNode=%d scriptGoal=[%.1f %.1f %.1f] "
        "scriptGoalNode=%d scriptGoalEntity=%d stateLevel=%u state=%d substate=%d "
        "scriptState=%u lastScriptState=%u animMode=%d moveMode=%d safeToChangeScript=%d "
        "target=%d targetHealth=%d targetOrigin=[%.1f %.1f %.1f] targetClass=%s.\n",
        actor->ent->s.number, actor->ent->r.currentOrigin[0], actor->ent->r.currentOrigin[1],
        actor->ent->r.currentOrigin[2], actor->ent->health, actor->Path.wPathLen,
        actor->codeGoal.pos[0], actor->codeGoal.pos[1], actor->codeGoal.pos[2], actor->codeGoal.node != nullptr,
        actor->scriptGoal.pos[0], actor->scriptGoal.pos[1], actor->scriptGoal.pos[2], actor->scriptGoal.node != nullptr,
        actor->scriptGoalEnt.isDefined() ? 1 : 0, actor->stateLevel,
        static_cast<int>(actor->eState[actor->stateLevel]), static_cast<int>(actor->eSubState[actor->stateLevel]),
        actor->scriptState, actor->lastScriptState, static_cast<int>(actor->eAnimMode),
        static_cast<int>(actor->moveMode), actor->safeToChangeScript ? 1 : 0,
        target ? target->s.number : -1, target ? target->health : 0,
        target ? target->r.currentOrigin[0] : 0.0f, target ? target->r.currentOrigin[1] : 0.0f,
        target ? target->r.currentOrigin[2] : 0.0f,
        target && target->classname ? SL_ConvertToString(target->classname, SCRIPTINSTANCE_SERVER) : "<none>");
}

void __cdecl PlayerCmd_campaignpathfind(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    if (!player || !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        Scr_MakeArray();
        return;
    }
    if (Scr_GetNumParam() < 1 || Scr_GetNumParam() > 2)
    {
        Scr_Error("campaignpathfind requires a destination vector and optional trigger entity");
        return;
    }

#if defined(KISAK_T4_ACTOR_RUNTIME)
    float goal[3];
    Scr_GetVector(0, goal);
    gentity_s *goalTrigger = Scr_GetNumParam() == 2 ? Scr_GetEntity(1) : nullptr;

    // Keep this path private to the Bot Warfare player. Path_FindPath uses the
    // live authored campaign graph and its current dynamic-link state; it does
    // not claim nodes or overwrite any campaign actor's actor_s::Path.
    path_t route;
    Path_Begin(&route);
    route.eTeam = TEAM_ALLIES;
    bool found = Path_FindPath(&route, TEAM_ALLIES, player->r.currentOrigin, goal, true) != 0
        && route.wPathLen > 0;
    const auto hasWalkableNodeFloor = [player](const pathnode_t *node)
    {
        if (!node)
            return false;
        const float traceStart[3] = {
            node->constant.vOrigin[0], node->constant.vOrigin[1], node->constant.vOrigin[2] + 256.0f
        };
        const float traceEnd[3] = {
            node->constant.vOrigin[0], node->constant.vOrigin[1], node->constant.vOrigin[2] - 512.0f
        };
        trace_t floorTrace{};
        G_TraceCapsule(&floorTrace, traceStart, player->r.mins, player->r.maxs,
            traceEnd, player->s.number, MASK_PLAYERSOLID);
        const float groundOriginZ = traceStart[2]
            + (traceEnd[2] - traceStart[2]) * floorTrace.fraction;
        return floorTrace.fraction < 1.0f && floorTrace.normal[2] >= 0.65f
            && fabsf(node->constant.vOrigin[2] - groundOriginZ) <= 64.0f;
    };
    bool usedApproachNode = false;
    bool usedIntermediateNode = false;
    bool usedDirectTriggerApproach = false;
    int safeApproachCandidates = 0;
    float approachOrigin[3]{};
    float directTriggerApproach[3]{};
    if (!found)
    {
        // Campaign objective triggers can sit just outside the authored
        // player graph. Route to a nearby reachable allied node, then let the
        // existing movement controller make the short final approach to the
        // real trigger. Keep the height check so a nearby node on another
        // floor is never selected as a shortcut.
        pathsort_t candidates[64]{};
        int candidateCount = 0;
        Path_NearestNode(goal, candidates, -2, 768.0f, &candidateCount, 64,
            NEAREST_NODE_DO_HEIGHT_CHECK);
        safeApproachCandidates = candidateCount;
        for (int i = 0; i < candidateCount; ++i)
        {
            pathnode_t *candidate = candidates[i].node;
            if (!candidate)
                continue;
            const float horizontalX = candidate->constant.vOrigin[0] - goal[0];
            const float horizontalY = candidate->constant.vOrigin[1] - goal[1];
            const float vertical = candidate->constant.vOrigin[2] - goal[2];
            // The node search can return a reachable node on a lower street
            // level even with the engine's height-check flag. A route ending
            // more than 64 units below the grounded objective sent P1 below
            // the authored trigger floor on teams_split_up. Keep the fallback
            // inside the trigger's near horizontal area and on its floor.
            if (fabsf(vertical) > 64.0f
                || horizontalX * horizontalX + horizontalY * horizontalY > 280.0f * 280.0f)
                continue;
            if (!hasWalkableNodeFloor(candidate))
                continue;
            Path_Begin(&route);
            route.eTeam = TEAM_ALLIES;
            if (!Path_FindPath(&route, TEAM_ALLIES, player->r.currentOrigin,
                    candidate->constant.vOrigin, true) || route.wPathLen <= 0)
                continue;
            found = true;
            usedApproachNode = true;
            Vec3Copy(candidate->constant.vOrigin, approachOrigin);
            break;
        }
    }

    if ((!found || route.wPathLen <= 0) && goalTrigger
        && goalTrigger->r.absmin[0] < goalTrigger->r.absmax[0]
        && goalTrigger->r.absmin[1] < goalTrigger->r.absmax[1]
        && goalTrigger->r.absmin[2] < goalTrigger->r.absmax[2])
    {
        const float fromGoalX = goal[0] - player->r.currentOrigin[0];
        const float fromGoalY = goal[1] - player->r.currentOrigin[1];
        const float horizontalGap = sqrtf(fromGoalX * fromGoalX + fromGoalY * fromGoalY);
        if (horizontalGap > 32.0f && horizontalGap <= 320.0f
            && fabsf(goal[2] - player->r.currentOrigin[2]) <= 64.0f)
        {
            static constexpr float offsets[] = { 0.0f, 32.0f, 64.0f, 96.0f };
            for (float radius : offsets)
            {
                const int directionCount = radius == 0.0f ? 1 : 8;
                for (int direction = 0; direction < directionCount; ++direction)
                {
                    constexpr float pi = 3.14159265358979323846f;
                    const float angle = 2.0f * pi * static_cast<float>(direction) / 8.0f;
                    const float candidateX = goal[0] + cosf(angle) * radius;
                    const float candidateY = goal[1] + sinf(angle) * radius;
                    const float playerMinX = fabsf(player->r.mins[0]);
                    const float playerMaxX = fabsf(player->r.maxs[0]);
                    const float playerMinY = fabsf(player->r.mins[1]);
                    const float playerMaxY = fabsf(player->r.maxs[1]);
                    const float playerMarginX = playerMinX > playerMaxX ? playerMinX : playerMaxX;
                    const float playerMarginY = playerMinY > playerMaxY ? playerMinY : playerMaxY;
                    if (candidateX < goalTrigger->r.absmin[0] + playerMarginX
                        || candidateX > goalTrigger->r.absmax[0] - playerMarginX
                        || candidateY < goalTrigger->r.absmin[1] + playerMarginY
                        || candidateY > goalTrigger->r.absmax[1] - playerMarginY)
                        continue;

                    const float traceStart[3] = { candidateX, candidateY, goal[2] + 256.0f };
                    const float traceEnd[3] = { candidateX, candidateY, goal[2] - 512.0f };
                    trace_t floorTrace{};
                    G_TraceCapsule(&floorTrace, traceStart, player->r.mins, player->r.maxs,
                        traceEnd, player->s.number, MASK_PLAYERSOLID);
                    const float floorOriginZ = traceStart[2]
                        + (traceEnd[2] - traceStart[2]) * floorTrace.fraction;
                    if (floorTrace.fraction >= 1.0f || floorTrace.normal[2] < 0.65f
                        || fabsf(floorOriginZ - goal[2]) > 64.0f)
                        continue;

                    const float candidate[3] = { candidateX, candidateY, floorOriginZ };
                    const float candidateXFromPlayer = candidateX - player->r.currentOrigin[0];
                    const float candidateYFromPlayer = candidateY - player->r.currentOrigin[1];
                    const float progress = (fromGoalX * candidateXFromPlayer + fromGoalY * candidateYFromPlayer)
                        / horizontalGap;
                    const float candidateToGoalX = candidateX - goal[0];
                    const float candidateToGoalY = candidateY - goal[1];
                    const float candidateToGoal = sqrtf(candidateToGoalX * candidateToGoalX
                        + candidateToGoalY * candidateToGoalY);
                    if (progress < 16.0f || candidateToGoal + 16.0f >= horizontalGap)
                        continue;

                    trace_t approachTrace{};
                    G_TraceCapsule(&approachTrace, player->r.currentOrigin, player->r.mins, player->r.maxs,
                        candidate, player->s.number, MASK_PLAYERSOLID);
                    if (approachTrace.fraction < 1.0f)
                        continue;

                    Vec3Copy(candidate, directTriggerApproach);
                    Vec3Copy(candidate, approachOrigin);
                    found = true;
                    usedDirectTriggerApproach = true;
                    break;
                }
                if (usedDirectTriggerApproach)
                    break;
            }
        }
    }

    if (!found)
    {
        // Some War Pig stages are separated in the authored AI graph by a
        // dynamic path connection which only becomes available after an
        // earlier trigger. Do not hold the bot at a zero-point destination:
        // walk the target corridor in bounded 512-unit steps and route to the
        // furthest same-floor node that is currently reachable. The controller
        // will query again after reaching that intermediate node.
        float dx = goal[0] - player->r.currentOrigin[0];
        float dy = goal[1] - player->r.currentOrigin[1];
        const float horizontalLength = sqrtf(dx * dx + dy * dy);
        if (horizontalLength > 512.0f)
        {
            dx /= horizontalLength;
            dy /= horizontalLength;
            for (float distanceFromGoal = 0.0f; distanceFromGoal < horizontalLength;
                distanceFromGoal += 512.0f)
            {
                const float sample[3] = {
                    goal[0] - dx * distanceFromGoal,
                    goal[1] - dy * distanceFromGoal,
                    goal[2]
                };
                pathsort_t corridorCandidates[32]{};
                int corridorCandidateCount = 0;
                Path_NearestNode(sample, corridorCandidates, -2, 320.0f,
                    &corridorCandidateCount, 32, NEAREST_NODE_DO_HEIGHT_CHECK);
                const float corridorProgress = horizontalLength - distanceFromGoal - 64.0f;
                const float requiredProgress = corridorProgress > 96.0f ? corridorProgress : 96.0f;
                for (int i = 0; i < corridorCandidateCount; ++i)
                {
                    pathnode_t *candidate = corridorCandidates[i].node;
                    if (!candidate)
                        continue;
                    const float fromPlayerX = candidate->constant.vOrigin[0] - player->r.currentOrigin[0];
                    const float fromPlayerY = candidate->constant.vOrigin[1] - player->r.currentOrigin[1];
                    const float progress = fromPlayerX * dx + fromPlayerY * dy;
                    const float toSampleX = candidate->constant.vOrigin[0] - sample[0];
                    const float toSampleY = candidate->constant.vOrigin[1] - sample[1];
                    if (progress < requiredProgress
                        || toSampleX * toSampleX + toSampleY * toSampleY > 256.0f * 256.0f)
                        continue;
                    if (!hasWalkableNodeFloor(candidate))
                        continue;
                    Path_Begin(&route);
                    route.eTeam = TEAM_ALLIES;
                    if (!Path_FindPath(&route, TEAM_ALLIES, player->r.currentOrigin,
                            candidate->constant.vOrigin, true) || route.wPathLen <= 0)
                        continue;
                    found = true;
                    usedIntermediateNode = true;
                    Vec3Copy(candidate->constant.vOrigin, approachOrigin);
                    break;
                }
                if (found)
                    break;
            }
        }
    }

    if (!found)
    {
        static int lastSafeApproachFailureTime = -10000;
        if (level.time - lastSafeApproachFailureTime >= 5000)
        {
            lastSafeApproachFailureTime = level.time;
            Com_Printf(CON_CHANNEL_SERVER,
                "IW3 campaign path has no reachable same-floor approach: slot=%d start=[%.1f %.1f %.1f] goal=[%.1f %.1f %.1f] nearby_nodes=%d.\n",
                player->s.number, player->r.currentOrigin[0], player->r.currentOrigin[1],
                player->r.currentOrigin[2], goal[0], goal[1], goal[2], safeApproachCandidates);
        }
    }

    static bool reportedPathDiagnostic = false;
    if (!reportedPathDiagnostic)
    {
        pathsort_t startNodes[8]{};
        pathsort_t goalNodes[8]{};
        int startNodeCount = 0;
        int goalNodeCount = 0;
        const pathnode_t *startNode = Path_NearestNode(player->r.currentOrigin, startNodes, -2, 192.0f,
            &startNodeCount, 8, NEAREST_NODE_DO_HEIGHT_CHECK);
        const pathnode_t *goalNode = Path_NearestNode(goal, goalNodes, -2, 192.0f,
            &goalNodeCount, 8, NEAREST_NODE_DO_HEIGHT_CHECK);
        uint32_t linkedNodes = 0;
        uint32_t activeLinks = 0;
        if (gameWorldCurrent && gameWorldCurrent->path.nodes)
        {
            for (uint32_t i = 0; i < gameWorldCurrent->path.nodeCount; ++i)
            {
                const pathnode_t &node = gameWorldCurrent->path.nodes[i];
                if (node.constant.totalLinkCount)
                    ++linkedNodes;
                if (node.dynamic.wLinkCount > 0)
                    activeLinks += static_cast<uint32_t>(node.dynamic.wLinkCount);
            }
        }
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 campaign player path check: nodes=%u start_nearest=%s goal_nearest=%s route=%s points=%u approach_node=%d authored_link_nodes=%u active_links=%u\n",
            g_path.actualNodeCount, startNode ? "yes" : "no", goalNode ? "yes" : "no",
            found ? "yes" : "no", route.wPathLen, usedApproachNode ? 1 : 0, linkedNodes, activeLinks);
        reportedPathDiagnostic = true;
    }

    Scr_MakeArray();
    if (!found || (route.wPathLen <= 0 && !usedDirectTriggerApproach))
        return;

    const int pointCount = std::min<int>(route.wPathLen, 32);
    bool usedObstacleDetour = false;
    float obstacleDetour[3]{};
    if (route.wPathLen > 0)
    {
        // A* can return a valid graph route whose first authored waypoint is
        // hidden behind a local wall, vehicle, or other collision. Bot
        // Warfare's move-to controller then keeps pushing at that edge and
        // its random mantle recovery can repeat forever. Before returning the
        // route, look for one short, walkable capsule-clear step around the
        // blocked edge. The bot still follows the graph immediately after
        // this step; this does not bypass collision or any authored trigger.
        const float *firstWaypoint = route.pts[route.wPathLen - 1].vOrigPoint;
        trace_t firstEdgeTrace{};
        G_TraceCapsule(&firstEdgeTrace, player->r.currentOrigin, player->r.mins,
            player->r.maxs, firstWaypoint, player->s.number,
            MASK_PLAYERSOLID);
        const char *goalTriggerName = goalTrigger ? SL_ConvertToString(goalTrigger->targetname) : nullptr;
        if (goalTriggerName && !I_stricmp(goalTriggerName, "door_block_trigger"))
        {
            static int lastDoorRouteTraceTime = -10000;
            if (level.time - lastDoorRouteTraceTime >= 5000)
            {
                lastDoorRouteTraceTime = level.time;
                const float *secondWaypoint = route.wPathLen > 1
                    ? route.pts[route.wPathLen - 2].vOrigPoint : firstWaypoint;
                Com_Printf(CON_CHANNEL_SERVER,
                    "IW3 campaign door route trace: slot=%d start=[%.1f %.1f %.1f] first=[%.1f %.1f %.1f] second=[%.1f %.1f %.1f] points=%u fraction=%.3f hitType=%d hitId=%u contents=0x%x startsolid=%d allsolid=%d.\n",
                    player->s.number, player->r.currentOrigin[0], player->r.currentOrigin[1], player->r.currentOrigin[2],
                    firstWaypoint[0], firstWaypoint[1], firstWaypoint[2], secondWaypoint[0], secondWaypoint[1],
                    secondWaypoint[2], route.wPathLen, firstEdgeTrace.fraction, firstEdgeTrace.hitType,
                    firstEdgeTrace.hitId, firstEdgeTrace.contents, firstEdgeTrace.startsolid, firstEdgeTrace.allsolid);
            }
        }
        if (firstEdgeTrace.fraction < 1.0f)
        {
            const float goalDx = goal[0] - player->r.currentOrigin[0];
            const float goalDy = goal[1] - player->r.currentOrigin[1];
            const float goalLength = sqrtf(goalDx * goalDx + goalDy * goalDy);
            if (goalLength > 1.0f)
            {
                const float forwardX = goalDx / goalLength;
                const float forwardY = goalDy / goalLength;
                float bestProgress = 16.0f;
                static constexpr float pi = 3.14159265358979323846f;
                static constexpr float radii[] = { 32.0f, 64.0f, 96.0f, 128.0f, 160.0f };
                for (float radius : radii)
                {
                    for (int direction = 0; direction < 16; ++direction)
                    {
                        const float angle = 2.0f * pi * static_cast<float>(direction) / 16.0f;
                        const float candidateX = player->r.currentOrigin[0] + cosf(angle) * radius;
                        const float candidateY = player->r.currentOrigin[1] + sinf(angle) * radius;
                        const float progress = (candidateX - player->r.currentOrigin[0]) * forwardX
                            + (candidateY - player->r.currentOrigin[1]) * forwardY;
                        if (progress <= bestProgress)
                            continue;

                        const float traceStart[3] = {
                            candidateX, candidateY, player->r.currentOrigin[2] + 128.0f
                        };
                        const float traceEnd[3] = {
                            candidateX, candidateY, player->r.currentOrigin[2] - 256.0f
                        };
                        trace_t floorTrace{};
                        G_TraceCapsule(&floorTrace, traceStart, player->r.mins, player->r.maxs,
                            traceEnd, player->s.number, MASK_PLAYERSOLID);
                        const float candidateZ = traceStart[2]
                            + (traceEnd[2] - traceStart[2]) * floorTrace.fraction;
                        if (floorTrace.fraction >= 1.0f || floorTrace.normal[2] < 0.65f
                            || fabsf(candidateZ - player->r.currentOrigin[2]) > 64.0f
                            || fabsf(candidateZ - goal[2]) > 96.0f)
                            continue;

                        const float candidate[3] = { candidateX, candidateY, candidateZ };
                        trace_t detourTrace{};
                        G_TraceCapsule(&detourTrace, player->r.currentOrigin, player->r.mins,
                            player->r.maxs, candidate, player->s.number, MASK_PLAYERSOLID);
                        if (detourTrace.fraction < 1.0f)
                            continue;

                        Vec3Copy(candidate, obstacleDetour);
                        bestProgress = progress;
                        usedObstacleDetour = true;
                    }
                }
            }
        }
    }
    if (usedObstacleDetour)
    {
        Scr_AddVector(obstacleDetour);
        Scr_AddArray();
        static int lastObstacleDetourReportTime = -10000;
        if (level.time - lastObstacleDetourReportTime >= 3000)
        {
            lastObstacleDetourReportTime = level.time;
            Com_Printf(CON_CHANNEL_SERVER,
                "IW3 campaign path fallback: slot=%d kind=obstacle_detour point=[%.1f %.1f %.1f] first_waypoint=[%.1f %.1f %.1f].\n",
                player->s.number, obstacleDetour[0], obstacleDetour[1], obstacleDetour[2],
                route.pts[route.wPathLen - 1].vOrigPoint[0],
                route.pts[route.wPathLen - 1].vOrigPoint[1],
                route.pts[route.wPathLen - 1].vOrigPoint[2]);
        }
    }
    // Actor paths are stored destination first (pts[0]); player route
    // execution consumes points in travel order, from the start toward it.
    for (int point = pointCount - 1; point >= 0; --point)
    {
        Scr_AddVector(route.pts[point].vOrigPoint);
        Scr_AddArray();
    }
    if (usedDirectTriggerApproach)
    {
        Scr_AddVector(directTriggerApproach);
        Scr_AddArray();
        static int lastDirectTriggerApproachReportTime = -10000;
        if (level.time - lastDirectTriggerApproachReportTime >= 5000)
        {
            lastDirectTriggerApproachReportTime = level.time;
            Com_Printf(CON_CHANNEL_SERVER,
                "IW3 campaign path fallback: slot=%d kind=direct_trigger candidate=[%.1f %.1f %.1f] goal=[%.1f %.1f %.1f].\n",
                player->s.number, directTriggerApproach[0], directTriggerApproach[1],
                directTriggerApproach[2], goal[0], goal[1], goal[2]);
        }
    }
    if (!usedApproachNode && !usedIntermediateNode && !usedDirectTriggerApproach && route.wPathLen > 0)
    {
        // Path_FindPath may succeed to the nearest graph node without ending
        // at a non-node authored trigger. Keep its valid graph route, then
        // finish the short same-floor gap to the trigger instead of stopping
        // silently at the last node.
        const float endpointX = route.pts[0].vOrigPoint[0] - goal[0];
        const float endpointY = route.pts[0].vOrigPoint[1] - goal[1];
        const float endpointZ = route.pts[0].vOrigPoint[2] - goal[2];
        const float horizontalEndpointDistance = sqrtf(endpointX * endpointX + endpointY * endpointY);
        if (horizontalEndpointDistance > 64.0f && horizontalEndpointDistance <= 280.0f
            && fabsf(endpointZ) <= 64.0f)
        {
            Scr_AddVector(goal);
            Scr_AddArray();
            static int lastDirectFinalApproachReportTime = -10000;
            if (level.time - lastDirectFinalApproachReportTime >= 5000)
            {
                lastDirectFinalApproachReportTime = level.time;
                Com_Printf(CON_CHANNEL_SERVER,
                    "IW3 campaign path fallback: slot=%d kind=direct_final endpoint=[%.1f %.1f %.1f] goal=[%.1f %.1f %.1f] gap=%.1f.\n",
                    player->s.number, route.pts[0].vOrigPoint[0], route.pts[0].vOrigPoint[1],
                    route.pts[0].vOrigPoint[2], goal[0], goal[1], goal[2], horizontalEndpointDistance);
            }
        }
    }
    if (usedApproachNode || usedIntermediateNode)
    {
        const float dx = goal[0] - approachOrigin[0];
        const float dy = goal[1] - approachOrigin[1];
        const float dz = goal[2] - approachOrigin[2];
        const float remainingDistance = sqrtf(dx * dx + dy * dy + dz * dz);
        // Only append the authored trigger itself when this is the final
        // local approach. A corridor node is intentionally a temporary goal;
        // routing the long straight remainder would recreate the same failure.
        if (usedApproachNode && remainingDistance > 64.0f)
        {
            Scr_AddVector(goal);
            Scr_AddArray();
        }
        static int lastApproachReportTime = -10000;
        if (level.time - lastApproachReportTime >= 5000)
        {
            lastApproachReportTime = level.time;
            Com_Printf(CON_CHANNEL_SERVER,
                "IW3 campaign path fallback: slot=%d kind=%s goal=[%.1f %.1f %.1f] reachable_node=[%.1f %.1f %.1f] remaining=%.1f\n",
                player->s.number, usedApproachNode ? "trigger" : "corridor",
                goal[0], goal[1], goal[2], approachOrigin[0], approachOrigin[1],
                approachOrigin[2], remainingDistance);
        }
    }
#else
    Scr_MakeArray();
#endif
}

void __cdecl PlayerCmd_campaigntriggerapproach(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    if (!player || !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || Scr_GetNumParam() != 1)
    {
        Scr_AddVector(player ? player->r.currentOrigin : vec3_origin);
        return;
    }

    gentity_s *trigger = Scr_GetEntity(0);
    if (!trigger || trigger->r.absmin[0] >= trigger->r.absmax[0]
        || trigger->r.absmin[1] >= trigger->r.absmax[1]
        || trigger->r.absmin[2] >= trigger->r.absmax[2])
    {
        Scr_AddVector(player->r.currentOrigin);
        return;
    }

    // Trigger origins can be misleading: War Pig's split-up trigger spans an
    // underpass while a ground trace at its center lands on the upper street.
    // Trigger AABBs can be broad bounds around a non-box brush. Aim at the
    // authored brush center in XY, while retaining the player's current
    // walkable elevation inside the trigger's vertical span. A corner point
    // inside the AABB did not produce the map's waittill("trigger") event.
    float approach[3] = {
        (trigger->r.absmin[0] + trigger->r.absmax[0]) * 0.5f,
        (trigger->r.absmin[1] + trigger->r.absmax[1]) * 0.5f,
        player->r.currentOrigin[2]
    };
    const float minimumZ = trigger->r.absmin[2] + 24.0f;
    const float maximumZ = trigger->r.absmax[2] - 24.0f;
    approach[2] = std::clamp(approach[2], minimumZ, maximumZ);
    static int lastApproachReportTime = -10000;
    if (level.time - lastApproachReportTime >= 5000)
    {
        lastApproachReportTime = level.time;
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 campaign trigger approach: slot=%d trigger=%d player=[%.1f %.1f %.1f] bounds=[%.1f %.1f %.1f]-[%.1f %.1f %.1f] destination=[%.1f %.1f %.1f].\n",
            player->s.number, trigger->s.number,
            player->r.currentOrigin[0], player->r.currentOrigin[1], player->r.currentOrigin[2],
            trigger->r.absmin[0], trigger->r.absmin[1], trigger->r.absmin[2],
            trigger->r.absmax[0], trigger->r.absmax[1], trigger->r.absmax[2],
            approach[0], approach[1], approach[2]);
    }
    Scr_AddVector(approach);
}

void __cdecl PlayerCmd_campaignparticipantavoidance(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    if (!player || !player->client || !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || player->s.number < 0 || player->s.number >= MAX_CLIENTS || Scr_GetNumParam() != 1)
    {
        Scr_AddUndefined();
        return;
    }

    float routeGoal[3];
    Scr_GetVector(0, routeGoal);
    const float routeX = routeGoal[0] - player->r.currentOrigin[0];
    const float routeY = routeGoal[1] - player->r.currentOrigin[1];
    const float routeLength = sqrtf(routeX * routeX + routeY * routeY);
    float routeDirX = routeLength > 1.0f ? routeX / routeLength : 0.0f;
    float routeDirY = routeLength > 1.0f ? routeY / routeLength : 0.0f;

    gentity_s *blocker = nullptr;
    float blockerDistanceSq = 96.0f * 96.0f;
    for (int slot = 0; slot < player->s.number; ++slot)
    {
        gentity_s *candidate = &g_entities[slot];
        if (!candidate->r.inuse || !candidate->client || candidate->client->sess.sessionState != SESS_STATE_PLAYING)
            continue;
        const float dx = candidate->r.currentOrigin[0] - player->r.currentOrigin[0];
        const float dy = candidate->r.currentOrigin[1] - player->r.currentOrigin[1];
        const float dz = candidate->r.currentOrigin[2] - player->r.currentOrigin[2];
        const float distanceSq = dx * dx + dy * dy + dz * dz;
        if (distanceSq >= blockerDistanceSq || fabsf(dz) > 72.0f)
            continue;

        // Only yield when the higher-priority participant is actually in
        // this bot's immediate travel corridor. This avoids followers
        // scattering simply because teammates are standing nearby.
        const float forward = dx * routeDirX + dy * routeDirY;
        const float lateral = fabsf(dx * routeDirY - dy * routeDirX);
        if (routeLength > 1.0f && (forward < -32.0f || forward > 112.0f || lateral > 64.0f))
            continue;
        blockerDistanceSq = distanceSq;
        blocker = candidate;
    }
    if (!blocker)
    {
        Scr_AddUndefined();
        return;
    }

    // Choose a short, walkable sidestep away from the blocking teammate.
    // The trace ignores participant bodies only for selecting the sidestep;
    // world, player clip, glass, and vehicle collision remain authoritative.
    const float awayX = player->r.currentOrigin[0] - blocker->r.currentOrigin[0];
    const float awayY = player->r.currentOrigin[1] - blocker->r.currentOrigin[1];
    const float awayLength = sqrtf(awayX * awayX + awayY * awayY);
    if (awayLength > 1.0f)
    {
        routeDirX = awayX / awayLength;
        routeDirY = awayY / awayLength;
    }
    else
    {
        routeDirX = -routeDirX;
        routeDirY = -routeDirY;
    }

    float bestPoint[3]{};
    float bestScore = -FLT_MAX;
    constexpr int traceMask = MASK_PLAYERSOLID & ~CONTENTS_PLAYER;
    for (int direction = 0; direction < 16; ++direction)
    {
        constexpr float pi = 3.14159265358979323846f;
        const float angle = 2.0f * pi * static_cast<float>(direction) / 16.0f;
        const float candidateX = player->r.currentOrigin[0] + cosf(angle) * 112.0f;
        const float candidateY = player->r.currentOrigin[1] + sinf(angle) * 112.0f;
        const float candidateZ = player->r.currentOrigin[2];
        const float score = (candidateX - player->r.currentOrigin[0]) * routeDirX
            + (candidateY - player->r.currentOrigin[1]) * routeDirY;
        if (score < bestScore)
            continue;

        const float traceStart[3] = { player->r.currentOrigin[0], player->r.currentOrigin[1], player->r.currentOrigin[2] };
        const float candidate[3] = { candidateX, candidateY, candidateZ };
        trace_t trace{};
        G_TraceCapsule(&trace, traceStart, player->r.mins, player->r.maxs,
            candidate, player->s.number, traceMask);
        if (trace.fraction < 1.0f || trace.startsolid || trace.allsolid)
            continue;

        const float blockerX = candidateX - blocker->r.currentOrigin[0];
        const float blockerY = candidateY - blocker->r.currentOrigin[1];
        if (blockerX * blockerX + blockerY * blockerY < 96.0f * 96.0f)
            continue;
        bestScore = score;
        Vec3Copy(candidate, bestPoint);
    }
    if (bestScore == -FLT_MAX)
    {
        Scr_AddUndefined();
        return;
    }

    static int lastRightOfWayReportTime = -10000;
    if (level.time - lastRightOfWayReportTime >= 2000)
    {
        lastRightOfWayReportTime = level.time;
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 campaign participant right-of-way: yieldingSlot=%d blockerSlot=%d destination=[%.1f %.1f %.1f].\n",
            player->s.number, blocker->s.number, bestPoint[0], bestPoint[1], bestPoint[2]);
    }
    Scr_AddVector(bestPoint);
}

void __cdecl PlayerCmd_campaignactoravoidance(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    if (!player || !player->client || !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || Scr_GetNumParam() != 0)
    {
        Scr_AddUndefined();
        return;
    }

    actor_s *blocker = nullptr;
    float blockerForward = FLT_MAX;
    float blockerSide = 0.0f;
    float blockerDirX = 0.0f;
    float blockerDirY = 0.0f;
    for (int entityIndex = level.maxclients; entityIndex < level.num_entities; ++entityIndex)
    {
        gentity_s *candidate = &g_entities[entityIndex];
        actor_s *actor = candidate->actor;
        if (!candidate->r.inuse || !actor || !actor->inuse || !actor->Physics.bIsAlive)
            continue;

        const float dirX = actor->Path.wPathLen > 0
            ? actor->Path.lookaheadDir[0] : actor->codeGoal.pos[0] - candidate->r.currentOrigin[0];
        const float dirY = actor->Path.wPathLen > 0
            ? actor->Path.lookaheadDir[1] : actor->codeGoal.pos[1] - candidate->r.currentOrigin[1];
        const float dirLength = sqrtf(dirX * dirX + dirY * dirY);
        if (dirLength < 0.5f)
            continue;
        const float normalizedX = dirX / dirLength;
        const float normalizedY = dirY / dirLength;
        const float relativeX = player->r.currentOrigin[0] - candidate->r.currentOrigin[0];
        const float relativeY = player->r.currentOrigin[1] - candidate->r.currentOrigin[1];
        const float deltaZ = player->r.currentOrigin[2] - candidate->r.currentOrigin[2];
        const float forward = relativeX * normalizedX + relativeY * normalizedY;
        const float lateral = relativeX * normalizedY - relativeY * normalizedX;
        if (fabsf(deltaZ) > 72.0f || forward < -24.0f || forward > 128.0f
            || fabsf(lateral) > 72.0f || forward >= blockerForward)
            continue;

        blocker = actor;
        blockerForward = forward;
        blockerSide = lateral;
        blockerDirX = normalizedX;
        blockerDirY = normalizedY;
    }
    if (!blocker || !blocker->ent)
    {
        Scr_AddUndefined();
        return;
    }

    constexpr int traceMask = MASK_PLAYERSOLID & ~CONTENTS_PLAYER;
    const float preferredSide = blockerSide < 0.0f ? -1.0f : 1.0f;
    float destination[3]{};
    bool foundClearDestination = false;

    // A single preferred sidestep often points through a wall when a player
    // waits in a narrow campaign doorway. Try both sides at two usable offsets
    // before deciding that the actor has no safe right-of-way route.
    for (int attempt = 0; attempt < 5 && !foundClearDestination; ++attempt)
    {
        float directionX = 0.0f;
        float directionY = 0.0f;
        float distance = 128.0f;
        if (attempt < 4)
        {
            const float side = preferredSide * (attempt % 2 == 0 ? 1.0f : -1.0f);
            directionX = -blockerDirY * side;
            directionY = blockerDirX * side;
            distance = attempt < 2 ? 128.0f : 96.0f;
        }
        else
        {
            // If both lateral exits are blocked, yield behind the actor's
            // movement corridor rather than leave the player stationary in it.
            directionX = -blockerDirX;
            directionY = -blockerDirY;
            distance = 96.0f;
        }

        destination[0] = player->r.currentOrigin[0] + directionX * distance;
        destination[1] = player->r.currentOrigin[1] + directionY * distance;
        destination[2] = player->r.currentOrigin[2];
        trace_t trace{};
        G_TraceCapsule(&trace, player->r.currentOrigin, player->r.mins, player->r.maxs,
            destination, player->s.number, traceMask);
        foundClearDestination = trace.fraction >= 1.0f && !trace.startsolid && !trace.allsolid;
    }
    if (!foundClearDestination)
    {
        Scr_AddUndefined();
        return;
    }

    static int lastActorRightOfWayReportTime = -10000;
    if (level.time - lastActorRightOfWayReportTime >= 2000)
    {
        lastActorRightOfWayReportTime = level.time;
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 campaign actor right-of-way: yieldingSlot=%d actor=%d destination=[%.1f %.1f %.1f].\n",
            player->s.number, blocker->ent->s.number, destination[0], destination[1], destination[2]);
    }
    Scr_AddVector(destination);
}

void __cdecl PlayerCmd_campaignenemy(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    if (!player || !player->sentient || !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        Scr_AddUndefined();
        return;
    }

#if defined(KISAK_T4_ACTOR_RUNTIME)
    gentity_s *best = nullptr;
    float searchRange = 1800.0f;
    if (Scr_GetNumParam() > 0)
    {
        const float requestedRange = Scr_GetFloat(0);
        if (std::isfinite(requestedRange) && requestedRange > 0.0f)
            searchRange = requestedRange > 10000.0f ? 10000.0f : requestedRange;
    }
    const float searchRangeSq = searchRange * searchRange;
    float bestDistanceSq = searchRangeSq;
    const team_t hostileTeam = Sentient_EnemyTeam(static_cast<unsigned int>(player->sentient->eTeam));
    const dvar_s *combatDebugDvar = Dvar_FindVar("iw3_campaign_bot_warfare_debug");
    const bool combatDebug = combatDebugDvar
        && combatDebugDvar->type == DVAR_TYPE_BOOL
        && combatDebugDvar->current.enabled;
    int activeActors = 0;
    int activeSentients = 0;
    int hostileTeamActors = 0;
    int hostileAliveActors = 0;
    int hostileIgnoredActors = 0;
    int hostileAliveWithin1800 = 0;
    int hostileAliveUnignoredWithin1800 = 0;
    int validHostileTargets = 0;
    int nearestEntity = ENTITYNUM_NONE;
    int nearestTeam = TEAM_FREE;
    float nearestDistanceSq = FLT_MAX;
    int nearestHostileEntity = ENTITYNUM_NONE;
    float nearestHostileDistanceSq = FLT_MAX;
    for (int i = 0; i < MAX_GENTITIES; ++i)
    {
        gentity_s *candidate = &g_entities[i];
        sentient_s *sentient = candidate->sentient;
        if (combatDebug && candidate->r.inuse && candidate->actor)
        {
            ++activeActors;
            if (sentient && sentient->inuse)
            {
                ++activeSentients;
                if (sentient->eTeam == hostileTeam)
                {
                    ++hostileTeamActors;
                    if (candidate->health > 0)
                        ++hostileAliveActors;
                    if (sentient->bIgnoreMe || sentient->bIgnoreAll)
                        ++hostileIgnoredActors;
                }
                const float dx = candidate->r.currentOrigin[0] - player->r.currentOrigin[0];
                const float dy = candidate->r.currentOrigin[1] - player->r.currentOrigin[1];
                const float dz = candidate->r.currentOrigin[2] - player->r.currentOrigin[2];
                const float candidateDistanceSq = dx * dx + dy * dy + dz * dz;
                if (sentient->eTeam == hostileTeam)
                {
                    if (candidateDistanceSq < nearestHostileDistanceSq)
                    {
                        nearestHostileDistanceSq = candidateDistanceSq;
                        nearestHostileEntity = i;
                    }
                    if (candidateDistanceSq < searchRangeSq && candidate->health > 0)
                    {
                        ++hostileAliveWithin1800;
                        if (!sentient->bIgnoreMe && !sentient->bIgnoreAll)
                            ++hostileAliveUnignoredWithin1800;
                    }
                }
                if (candidateDistanceSq < nearestDistanceSq)
                {
                    nearestDistanceSq = candidateDistanceSq;
                    nearestEntity = i;
                    nearestTeam = sentient->eTeam;
                }
            }
        }
        if (candidate == player || !candidate->r.inuse || !candidate->actor || !sentient
            || !sentient->inuse || sentient->bIgnoreMe || sentient->bIgnoreAll
            || sentient->eTeam != hostileTeam || candidate->health <= 0)
            continue;

        const float dx = candidate->r.currentOrigin[0] - player->r.currentOrigin[0];
        const float dy = candidate->r.currentOrigin[1] - player->r.currentOrigin[1];
        const float dz = candidate->r.currentOrigin[2] - player->r.currentOrigin[2];
        const float distanceSq = dx * dx + dy * dy + dz * dz;
        if (combatDebug && distanceSq < searchRangeSq)
            ++validHostileTargets;
        if (distanceSq < bestDistanceSq)
        {
            bestDistanceSq = distanceSq;
            best = candidate;
        }
    }
    if (combatDebug && !best)
    {
        static int nextCampaignEnemyDiagnosticTime = 0;
        if (level.time >= nextCampaignEnemyDiagnosticTime)
        {
            nextCampaignEnemyDiagnosticTime = level.time + 1000;
            Com_Printf(CON_CHANNEL_SERVER,
                "IW3 campaign enemy scan: bot=%d botTeam=%d expectedHostile=%d searchRange=%.0f actors=%d sentients=%d hostileTeam=%d hostileAlive=%d hostileIgnored=%d hostileAliveInRange=%d hostileAliveUnignoredInRange=%d eligibleInRange=%d nearest=%d nearestTeam=%d nearestDistance=%.1f nearestHostile=%d hostileDistance=%.1f\n",
                player->s.number, player->sentient->eTeam, hostileTeam, searchRange, activeActors, activeSentients,
                hostileTeamActors, hostileAliveActors, hostileIgnoredActors, hostileAliveWithin1800,
                hostileAliveUnignoredWithin1800, validHostileTargets, nearestEntity, nearestTeam,
                nearestDistanceSq < FLT_MAX ? std::sqrt(nearestDistanceSq) : -1.0f,
                nearestHostileEntity,
                nearestHostileDistanceSq < FLT_MAX ? std::sqrt(nearestHostileDistanceSq) : -1.0f);
        }
    }
    if (best)
        Scr_AddEntity(best);
    else
        Scr_AddUndefined();
#else
    Scr_AddUndefined();
#endif
}

void __cdecl PlayerCmd_isbot(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    Scr_AddBool(player && BotCommand_IsBot(player->s.number));
}

void __cdecl PlayerCmd_ishost(scr_entref_t entref)
{
    gentity_s *player = BotCommand_GetPlayer(entref);
    if (!player)
    {
        Scr_AddBool(false);
        return;
    }

    const int clientNum = player->s.number;
    const bool isLoopbackHost = clientNum >= 0 && clientNum < sv_maxclients->current.integer
        && svs.clients
        && svs.clients[clientNum].header.netchan.remoteAddress.type == NA_LOOPBACK;
    Scr_AddBool(isLoopbackHost);
}

void __cdecl PlayerCmd_getAngles(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 498, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    Scr_AddVector(pSelf->client->ps.viewangles);
}

void __cdecl PlayerCmd_useButtonPressed(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 516, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (((pSelf->client->buttons | pSelf->client->buttonsSinceLastFrame) & (BUTTON_USE | BUTTON_USE_RELOAD)) != 0)
        Scr_AddInt(1);
    else
        Scr_AddInt(0);
}

void __cdecl PlayerCmd_attackButtonPressed(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 537, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (((pSelf->client->buttons | pSelf->client->buttonsSinceLastFrame) & BUTTON_ATTACK) != 0)
        Scr_AddInt(1);
    else
        Scr_AddInt(0);
}

void __cdecl PlayerCmd_adsButtonPressed(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 558, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (((pSelf->client->buttons | pSelf->client->buttonsSinceLastFrame) & BUTTON_ADS) != 0)
        Scr_AddInt(1);
    else
        Scr_AddInt(0);
}

void __cdecl PlayerCmd_meleeButtonPressed(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 579, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (((pSelf->client->buttons | pSelf->client->buttonsSinceLastFrame) & BUTTON_MELEE) != 0)
        Scr_AddInt(1);
    else
        Scr_AddInt(0);
}

void __cdecl PlayerCmd_fragButtonPressed(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 600, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (((pSelf->client->buttons | pSelf->client->buttonsSinceLastFrame) & BUTTON_FRAG) != 0)
        Scr_AddInt(1);
    else
        Scr_AddInt(0);
}

void __cdecl PlayerCmd_secondaryOffhandButtonPressed(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 621, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (((pSelf->client->buttons | pSelf->client->buttonsSinceLastFrame) & BUTTON_SMOKE) != 0)
        Scr_AddInt(1);
    else
        Scr_AddInt(0);
}

void __cdecl PlayerCmd_buttonPressedDEVONLY(scr_entref_t entref)
{
    Scr_AddInt(0);
}

void __cdecl PlayerCmd_buttonPressed(scr_entref_t entref)
{
    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        return;
    }
    if (entref.entnum >= MAX_GENTITIES)
    {
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1568, 0, "%s", "entref.entnum < MAX_GENTITIES");
        return;
    }

    gentity_s *player = &g_entities[entref.entnum];
    if (!player->client)
    {
        Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        return;
    }

    const char *keyName = Scr_GetString(0);
    if (!keyName || !*keyName)
        Scr_ParamError(0, "usage: buttonPressed(<button name>)");

    // CoD4 campaign scripts use this native to poll local physical keys
    // (for example, the authored vehicle dump/editor shortcuts). Preserve
    // the MP dev-only false result in ordinary multiplayer sessions.
    const bool pressed = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && CL_IsKeyPressed(0, keyName) != 0;
    Scr_AddInt(pressed ? 1 : 0);
}

void __cdecl PlayerCmd_playerADS(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+4h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 674, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    Scr_AddFloat(pSelf->client->ps.fWeaponPosFrac);
}

void __cdecl PlayerCmd_isOnGround(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 682, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if ((pSelf->client->ps.eFlags & 0x300) != 0 || pSelf->client->ps.groundEntityNum != ENTITYNUM_NONE)
        Scr_AddInt(1);
    else
        Scr_AddInt(0);
}

void __cdecl PlayerCmd_pingPlayer(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 710, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pSelf->client->ps.eFlags |= 0x400000u;
    pSelf->client->compassPingTime = level.time + 3000;
}

void __cdecl PlayerCmd_SetViewmodel(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-Ch]
    const char *modelName; // [esp+4h] [ebp-8h]
    int32_t modelIndex; // [esp+8h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    modelName = Scr_GetString(0);
    if (!modelName || !*modelName)
        Scr_ParamError(0, "usage: setviewmodel(<model name>)");
    modelIndex = G_ModelIndex((char*)modelName);
    if (modelIndex != (uint16_t)modelIndex)
        MyAssertHandler(
            ".\\game_mp\\g_client_script_cmd_mp.cpp",
            730,
            0,
            "%s",
            "modelIndex == (modelNameIndex_t) modelIndex");
    pSelf->client->sess.viewmodelIndex = modelIndex;
    if (DB_IsIW3CampaignSession() && Dvar_GetBool("iw3_campaignIntroDiagnostics"))
    {
        const XModel *resolvedModel = modelIndex > 0 ? G_GetModel(modelIndex) : nullptr;
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 intro loadout setviewmodel: player %u requested '%s' index %d; server model '%s' ptr %p bones %u roots %u; playerState viewmodel %u.\n",
            entref.entnum, modelName, modelIndex,
            resolvedModel && resolvedModel->name ? resolvedModel->name : "<null>",
            resolvedModel, resolvedModel ? resolvedModel->numBones : 0,
            resolvedModel ? resolvedModel->numRootBones : 0,
            pSelf->client->ps.viewmodelIndex);
    }
}

void __cdecl PlayerCmd_GetViewmodel(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-8h]
    uint32_t modelName; // [esp+4h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 750, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    modelName = G_ModelName(pSelf->client->sess.viewmodelIndex);
    Scr_AddConstString(modelName);
}

void __cdecl PlayerCmd_showScoreboard(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 768, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    Cmd_Score_f(pSelf);
}

void __cdecl PlayerCmd_setSpawnWeapon(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-Ch]
    int32_t iWeaponIndex; // [esp+4h] [ebp-8h]
    const char *pszWeaponName; // [esp+8h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pszWeaponName = Scr_GetString(0);
    iWeaponIndex = G_GetWeaponIndexForName(pszWeaponName);
    if (BG_IsWeaponValid(&pSelf->client->ps, iWeaponIndex))
    {
        pSelf->client->ps.weapon = iWeaponIndex;
        pSelf->client->ps.weaponstate = WEAPON_READY;
        Com_BitSetAssert(pSelf->client->ps.weaponold, iWeaponIndex, 16);
        G_SelectWeaponIndex(entref.entnum, iWeaponIndex);
    }
}

void __cdecl PlayerCmd_dropItem(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *v2; // eax
    gentity_s *pSelf; // [esp+8h] [ebp-18h]
    uint32_t iWeaponIndex; // [esp+Ch] [ebp-14h]
    const gitem_s *pItem; // [esp+10h] [ebp-10h]
    uint32_t dropTag; // [esp+14h] [ebp-Ch]
    gentity_s *pDroppedItem; // [esp+18h] [ebp-8h]
    const char *pszItemName; // [esp+1Ch] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pszItemName = Scr_GetString(0);
    iWeaponIndex = G_GetWeaponIndexForName(pszItemName);
    if (iWeaponIndex)
    {
        if (Scr_GetNumParam() <= 1)
        {
            v2 = Drop_Weapon(pSelf, iWeaponIndex, pSelf->client->ps.weaponmodels[iWeaponIndex], scr_const.tag_weapon_right);
        }
        else
        {
            dropTag = Scr_GetConstLowercaseString(1);
            v2 = Drop_Weapon(pSelf, iWeaponIndex, pSelf->client->ps.weaponmodels[iWeaponIndex], dropTag);
        }
        GScr_AddEntity(v2);
    }
    else
    {
        pItem = G_FindItem(pszItemName, 0);
        if (pItem)
        {
            pDroppedItem = Drop_Item(pSelf, pItem, 0.0, 0);
            GScr_AddEntity(pDroppedItem);
        }
        else
        {
            GScr_AddEntity(0);
        }
    }
}

void __cdecl PlayerCmd_finishPlayerDamage(scr_entref_t entref)
{
    uint16_t floatValue; // ax
    uint8_t v4; // al
    WeaponDef *WeaponDef; // eax
    float scale; // [esp+10h] [ebp-A4h]
    float *v7; // [esp+18h] [ebp-9Ch]
    float *damage_from; // [esp+20h] [ebp-94h]
    gentity_s *tent; // [esp+24h] [ebp-90h]
    gentity_s *attacker; // [esp+28h] [ebp-8Ch]
    int32_t damage; // [esp+2Ch] [ebp-88h]
    meansOfDeath_t mod; // [esp+30h] [ebp-84h]
    float damage_time; // [esp+34h] [ebp-80h]
    gentity_s *pSelf; // [esp+38h] [ebp-7Ch]
    int32_t knockback; // [esp+3Ch] [ebp-78h]
    int32_t t; // [esp+40h] [ebp-74h]
    float *dir; // [esp+44h] [ebp-70h]
    float localdir[3]; // [esp+48h] [ebp-6Ch] BYREF
    float vDir[3]; // [esp+54h] [ebp-60h] BYREF
    float knockbackMod; // [esp+60h] [ebp-54h]
    float vPoint[3]; // [esp+64h] [ebp-50h] BYREF
    float player_yaw; // [esp+70h] [ebp-44h]
    gentity_s *tempBulletHitEntity; // [esp+74h] [ebp-40h]
    int32_t iWeapon; // [esp+78h] [ebp-3Ch]
    int32_t t4ModelIndex = 0;
    int32_t psTimeOffset; // [esp+7Ch] [ebp-38h]
    int32_t dflags; // [esp+80h] [ebp-34h]
    float mass; // [esp+84h] [ebp-30h]
    float flinchYawDir; // [esp+88h] [ebp-2Ch]
    gentity_s *inflictor; // [esp+8Ch] [ebp-28h]
    hitLocation_t hitLoc; // [esp+90h] [ebp-24h]
    void(__cdecl * die)(gentity_s *, gentity_s *, gentity_s *, int, int, const int, const float *, const hitLocation_t, int); // [esp+94h] [ebp-20h]
    void(__cdecl * pain)(gentity_s *, gentity_s *, int, const float *, const int, const float *, const hitLocation_t, const int); // [esp+98h] [ebp-1Ch]
    float kvel[3]; // [esp+9Ch] [ebp-18h] BYREF
    float max_damage_time; // [esp+A8h] [ebp-Ch]
    const float *point; // [esp+ACh] [ebp-8h]
    float time_per_point; // [esp+B0h] [ebp-4h]

    inflictor = &g_entities[ENTITYNUM_WORLD];
    attacker = &g_entities[ENTITYNUM_WORLD];
    dir = 0;
    point = 0;
    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    tempBulletHitEntity = 0;
    if (!pSelf->client->lastStand || pSelf->client->lastStandTime <= level.time)
    {
        damage = Scr_GetInt(2);
        if (damage > 0)
        {
            if (Scr_GetType(0) && Scr_GetPointerType(0) == 20)
                inflictor = Scr_GetEntity(0);
            if (Scr_GetType(1) && Scr_GetPointerType(1) == 20)
                attacker = Scr_GetEntity(1);
            dflags = Scr_GetInt(3);
            mod = (meansOfDeath_t)G_MeansOfDeathFromScriptParam(4);
            iWeapon = G_GetWeaponIndexForName(Scr_GetString(5));
            if (Scr_GetType(6))
            {
                Scr_GetVector(6u, vPoint);
                point = vPoint;
            }
            if (Scr_GetType(7))
            {
                Scr_GetVector(7u, vDir);
                dir = vDir;
            }
            floatValue = Scr_GetConstString(8);
            hitLoc = (hitLocation_t)G_GetHitLocationIndexFromString(floatValue);
            if (DB_IsT4CoopSession())
            {
                // WaW passes model index before the time offset; IW3 MP has
                // only the time offset in this position.
                t4ModelIndex = Scr_GetInt(9);
                if (t4ModelIndex < 0 || t4ModelIndex > 19)
                {
                    Scr_ParamError(9, "damage model index is out of range");
                    return;
                }
                psTimeOffset = Scr_GetInt(10);
            }
            else
                psTimeOffset = Scr_GetInt(9);
            if (pSelf->client->ps.pm_type == PM_DEAD)
            {
                Scr_Error("Trying to do damage to a client that is already dead");
                return;
            }
            if (dir)
            {
                Vec3NormalizeTo(dir, localdir);
            }
            else
            {
                localdir[0] = 0.0f;
                localdir[1] = 0.0f;
                localdir[2] = 0.0f;
            }
            if ((pSelf->flags & 8) == 0 && (dflags & DAMAGE_NO_KNOCKBACK) == 0)
            {
                knockbackMod = 0.30000001f;
                if ((pSelf->client->ps.pm_flags & PMF_PRONE) != 0)
                {
                    knockbackMod = 0.02f;
                }
                else if ((pSelf->client->ps.pm_flags & PMF_DUCKED) != 0)
                {
                    knockbackMod = 0.15000001f;
                }
                knockback = (int)((float)damage * knockbackMod);
                if (knockback > 60)
                    knockback = 60;
                if (knockback)
                {
                    if ((pSelf->client->ps.eFlags & 0x300) == 0)
                    {
                        mass = 250.0f;
                        scale = (float)knockback * g_knockback->current.value / 250.0f;
                        Vec3Scale(localdir, scale, kvel);
                        Vec3Add(pSelf->client->ps.velocity, kvel, pSelf->client->ps.velocity);
                        if (!pSelf->client->ps.pm_time)
                        {
                            t = 2 * knockback;
                            if (2 * knockback < 50)
                                t = 50;
                            if (t > 200)
                                t = 200;
                            pSelf->client->ps.pm_time = t;
                            pSelf->client->ps.pm_flags |= PMF_TIME_KNOCKBACK;
                        }
                    }
                }
            }
            if ((pSelf->flags & 1) == 0)
            {
                if (iWeapon && BG_GetWeaponDef(iWeapon)->weapType == WEAPTYPE_BULLET && IsBulletImpactMOD(mod))
                {
                    tempBulletHitEntity = G_TempEntity(vPoint, 41);
                    tempBulletHitEntity->s.weapon = iWeapon;
                    v4 = DirToByte(localdir);
                    tempBulletHitEntity->s.eventParm = v4;
                    tempBulletHitEntity->s.un1.scale = hitLoc == HITLOC_HEAD;
                    tempBulletHitEntity->s.surfType = 7;
                    tempBulletHitEntity->s.otherEntityNum = attacker->s.number;
                    if (tempBulletHitEntity->r.clientMask[0])
                        MyAssertHandler(
                            ".\\game_mp\\g_client_script_cmd_mp.cpp",
                            1002,
                            0,
                            "%s",
                            "tempBulletHitEntity->r.clientMask[ 0 ] == 0");
                    if (tempBulletHitEntity->r.clientMask[1])
                        MyAssertHandler(
                            ".\\game_mp\\g_client_script_cmd_mp.cpp",
                            1003,
                            0,
                            "%s",
                            "tempBulletHitEntity->r.clientMask[ 1 ] == 0");
                    tempBulletHitEntity->r.clientMask[pSelf->client->ps.clientNum >> 5] |= 1 << (pSelf->client->ps.clientNum & 0x1F);
                    WeaponDef = BG_GetWeaponDef(iWeapon);
                    tent = G_TempEntity(vPoint, (WeaponDef->bRifleBullet != 0) + 42);
                    tent->s.weapon = iWeapon;
                    tent->s.surfType = 7;
                    tent->s.otherEntityNum = attacker->s.number;
                    tent->s.clientNum = pSelf->client->ps.clientNum;
                    tent->r.clientMask[0] = -1;
                    tent->r.clientMask[1] = -1;
                    tent->r.clientMask[pSelf->client->ps.clientNum >> 5] &= ~(1 << (pSelf->client->ps.clientNum & 0x1F));
                }
                pSelf->client->damage_blood += damage;
                if (dir)
                {
                    damage_from = pSelf->client->damage_from;
                    *damage_from = localdir[0];
                    damage_from[1] = localdir[1];
                    damage_from[2] = localdir[2];
                    pSelf->client->damage_fromWorld = 0;
                }
                else
                {
                    v7 = pSelf->client->damage_from;
                    *v7 = pSelf->r.currentOrigin[0];
                    v7[1] = pSelf->r.currentOrigin[1];
                    v7[2] = pSelf->r.currentOrigin[2];
                    pSelf->client->damage_fromWorld = 1;
                }
                if ((pSelf->flags & 2) != 0 && pSelf->health - damage <= 0)
                    damage = pSelf->health - 1;
                time_per_point = player_dmgtimer_timePerPoint->current.value;
                max_damage_time = player_dmgtimer_maxTime->current.value;
                damage_time = (double)damage * time_per_point;
                pSelf->client->ps.damageTimer += (int)damage_time;
                if (dir)
                {
                    flinchYawDir = vectoyaw(dir);
                    player_yaw = pSelf->client->ps.viewangles[1];
                    if (player_yaw < 0.0)
                        player_yaw = player_yaw + 360.0;
                    flinchYawDir = flinchYawDir - (double)(int)player_yaw;
                    if (flinchYawDir < 0.0)
                        flinchYawDir = flinchYawDir + 360.0;
                }
                else
                {
                    flinchYawDir = 0.0;
                }
                if (flinchYawDir < 315.0 && flinchYawDir >= 45.0)
                {
                    if (flinchYawDir < 135.0 || flinchYawDir >= 225.0)
                    {
                        if (flinchYawDir < 45.0 || flinchYawDir >= 135.0)
                            pSelf->client->ps.flinchYawAnim = 3;
                        else
                            pSelf->client->ps.flinchYawAnim = 2;
                    }
                    else
                    {
                        pSelf->client->ps.flinchYawAnim = 1;
                    }
                }
                else
                {
                    pSelf->client->ps.flinchYawAnim = 0;
                }
                if (max_damage_time < (double)pSelf->client->ps.damageTimer)
                    pSelf->client->ps.damageTimer = (int)max_damage_time;
                pSelf->client->ps.damageDuration = pSelf->client->ps.damageTimer;
                pSelf->health -= damage;
                if (DB_IsT4CoopSession())
                {
                    // SP-style scripts receive the complete damage event.
                    // The script callback provides the hit-location string;
                    // the original part tag is not otherwise available here.
                    DamageNotify(scr_const.damage, pSelf, attacker, dir,
                        const_cast<float *>(point), damage, mod, dflags,
                        static_cast<uint32_t>(t4ModelIndex), floatValue);
                    // A damage notify can synchronously finish the death or
                    // remove the entity before the native callback resumes.
                    if (!pSelf->r.inuse || !pSelf->client
                        || pSelf->handler == ENT_HANDLER_CLIENT_DEAD)
                        return;
                }
                else
                {
                    Scr_AddEntity(attacker);
                    Scr_AddInt(damage);
                    Scr_Notify(pSelf, scr_const.damage, 2u);
                }
                if (pSelf->health > 0)
                {
                    pain = entityHandlers[pSelf->handler].pain;
                    if (pain)
                        pain(pSelf, attacker, damage, point, mod, localdir, hitLoc, iWeapon);
                    goto LABEL_93;
                }
                if (!pSelf->client->lastStand && (pSelf->client->ps.perks & 0x80) != 0)
                {
                    pSelf->client->lastStand = 1;
                    pSelf->client->lastStandTime = level.time + 500;
                    Scr_PlayerLastStand(pSelf, inflictor, attacker, damage, mod, iWeapon, localdir, hitLoc, psTimeOffset);
                LABEL_93:
                    if (!pSelf->r.inuse)
                        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1166, 0, "%s", "pSelf->r.inuse");
                    pSelf->client->ps.stats[STAT_HEALTH] = pSelf->health;
                    return;
                }
                if (tempBulletHitEntity)
                    tempBulletHitEntity->s.un1.scale |= 2u;
                if (pSelf->health <= 0xFFFFFC18)
                    pSelf->health = -999;
                die = entityHandlers[pSelf->handler].die;
                if (die)
                    die(pSelf, inflictor, attacker, damage, mod, iWeapon, localdir, hitLoc, psTimeOffset);
                else if (pSelf->handler != ENT_HANDLER_CLIENT_DEAD)
                    Com_PrintError(CON_CHANNEL_ERROR, "No die handler for player handler %i\n", pSelf->handler);
                if (pSelf->r.inuse)
                    goto LABEL_93;
            }
        }
    }
}

bool __cdecl IsBulletImpactMOD(meansOfDeath_t mod)
{
    if ((uint32_t)mod >= MOD_NUM)
        MyAssertHandler(
            "c:\\trees\\cod3\\src\\game_mp\\../bgame/bg_public.h",
            961,
            0,
            "mod doesn't index MOD_NUM\n\t%i not in [0, %i)",
            mod,
            MOD_NUM);
    return mod == MOD_PISTOL_BULLET || mod == MOD_RIFLE_BULLET || mod == MOD_HEAD_SHOT;
}

void __cdecl PlayerCmd_Suicide(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1184, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pSelf->flags &= ~(FL_GODMODE | FL_DEMI_GODMODE);
    pSelf->health = 0;
    pSelf->client->ps.stats[STAT_HEALTH] = 0;
    player_die(pSelf, pSelf, pSelf, 100000, 12, 0, 0, HITLOC_NONE, 0);
}

void __cdecl PlayerCmd_OpenMenu(scr_entref_t entref)
{
    gentity_s *pSelf; // [esp+0h] [ebp-50h]
    uint32_t iMenuIndex; // [esp+4h] [ebp-4Ch]
    char svcmd[68]; // [esp+8h] [ebp-48h] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    if (pSelf->client->sess.connected == CON_CONNECTED)
    {
        const char *menuName = Scr_GetString(0);
        iMenuIndex = GScr_GetScriptMenuIndex(menuName);
        if (iMenuIndex >= 0x20)
            MyAssertHandler(
                ".\\game_mp\\g_client_script_cmd_mp.cpp",
                1203,
                0,
                "%s",
                "(iMenuIndex >= 0) && (iMenuIndex < MAX_SCRIPT_MENUS)");
        _snprintf(svcmd, 0x40u, "%c %i", 116, iMenuIndex);
        svcmd[63] = 0;
        if (DB_IsIW4WorldSession())
            Com_Printf(CON_CHANNEL_SERVER,
                "IW4 script menu: player %u requested menu '%s' (index %u, connection state %d).\n",
                entref.entnum, menuName, iMenuIndex, pSelf->client->sess.connected);
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, svcmd);
        Scr_AddInt(1);
    }
    else
    {
        Scr_AddInt(0);
    }
}

void __cdecl PlayerCmd_OpenMenuNoMouse(scr_entref_t entref)
{
    gentity_s *pSelf; // [esp+0h] [ebp-50h]
    uint32_t iMenuIndex; // [esp+4h] [ebp-4Ch]
    char svcmd[68]; // [esp+8h] [ebp-48h] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    if (pSelf->client->sess.connected == CON_CONNECTED)
    {
        iMenuIndex = GScr_GetScriptMenuIndex(Scr_GetString(0));
        if (iMenuIndex >= 0x20)
            MyAssertHandler(
                ".\\game_mp\\g_client_script_cmd_mp.cpp",
                1227,
                0,
                "%s",
                "(iMenuIndex >= 0) && (iMenuIndex < MAX_SCRIPT_MENUS)");
        _snprintf(svcmd, 0x40u, "%c %i 1", 116, iMenuIndex);
        svcmd[63] = 0;
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, svcmd);
        Scr_AddInt(1);
    }
    else
    {
        Scr_AddInt(0);
    }
}

void __cdecl PlayerCmd_CloseMenu(scr_entref_t entref)
{
    const char *v1; // eax
    char svcmd[68]; // [esp+4h] [ebp-48h] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1245, 0, "%s", "entref.entnum < MAX_GENTITIES");
        if (!g_entities[entref.entnum].client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    _snprintf(svcmd, 0x40u, "%c", 117);
    svcmd[63] = 0;
    SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, svcmd);
}

void __cdecl PlayerCmd_CloseInGameMenu(scr_entref_t entref)
{
    const char *v1; // eax
    char svcmd[32]; // [esp+4h] [ebp-24h] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1268, 0, "%s", "entref.entnum < MAX_GENTITIES");
        if (!g_entities[entref.entnum].client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    _snprintf(svcmd, 0x20u, "%c", 76);
    svcmd[31] = 0;
    SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, svcmd);
}

void __cdecl PlayerCmd_SetWeaponAmmoClip(scr_entref_t entref)
{
    const char *v1; // eax
    int32_t ammoCount; // [esp+0h] [ebp-18h]
    gentity_s *pSelf; // [esp+4h] [ebp-14h]
    const char *weapName; // [esp+8h] [ebp-10h]
    int32_t clipIndex; // [esp+Ch] [ebp-Ch]
    int32_t weapIndex; // [esp+10h] [ebp-8h]
    WeaponDef *weapDef; // [esp+14h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    weapName = Scr_GetString(0);
    ammoCount = Scr_GetInt(1);
    weapIndex = G_GetWeaponIndexForName(weapName);
    if (weapIndex)
    {
        clipIndex = BG_ClipForWeapon(weapIndex);
        if (clipIndex)
        {
            weapDef = BG_GetWeaponDef(weapIndex);
            if (ammoCount >= 0)
            {
                if (ammoCount > weapDef->iClipSize)
                    ammoCount = weapDef->iClipSize;
            }
            else
            {
                ammoCount = 0;
            }
            pSelf->client->ps.ammoclip[clipIndex] = ammoCount;
        }
    }
    else
    {
        Scr_AddInt(0);
    }
}

void __cdecl PlayerCmd_SetWeaponAmmoStock(scr_entref_t entref)
{
    VariableUnion v2; // [esp+0h] [ebp-38h]
    VariableUnion v3; // [esp+4h] [ebp-34h]
    VariableUnion v4; // [esp+8h] [ebp-30h]
    VariableUnion v5; // [esp+10h] [ebp-28h]
    int32_t ammoIdx; // [esp+14h] [ebp-24h]
    int32_t maxAmmo; // [esp+18h] [ebp-20h]
    int32_t clipIdx; // [esp+1Ch] [ebp-1Ch]
    gentity_s *pSelf; // [esp+20h] [ebp-18h]
    const char *weapName; // [esp+24h] [ebp-14h]
    int32_t weapIdx; // [esp+28h] [ebp-10h]
    playerState_s *ps; // [esp+2Ch] [ebp-Ch]
    WeaponDef *weapDef; // [esp+30h] [ebp-8h]
    int32_t newAmmoCnt; // [esp+34h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    weapName = Scr_GetString(0);
    newAmmoCnt = Scr_GetInt(1);
    weapIdx = G_GetWeaponIndexForName(weapName);
    ps = &pSelf->client->ps;
    if (weapIdx)
    {
        weapDef = BG_GetWeaponDef(weapIdx);
        if (BG_WeaponIsClipOnly(weapIdx))
        {
            clipIdx = BG_ClipForWeapon(weapIdx);
            if (clipIdx)
            {
                if (newAmmoCnt < weapDef->iClipSize)
                    v5.intValue = newAmmoCnt;
                else
                    v5.intValue = weapDef->iClipSize;
                if (v5.intValue > 0)
                    v3.intValue = v5.intValue;
                else
                    v3.intValue = 0;
                ps->ammoclip[clipIdx] = v3.intValue;
            }
        }
        else
        {
            ammoIdx = BG_AmmoForWeapon(weapIdx);
            if (ammoIdx)
            {
                maxAmmo = BG_GetAmmoPlayerMax(ps, weapIdx, 0);
                if (newAmmoCnt < maxAmmo)
                    v4.intValue = newAmmoCnt;
                else
                    v4.intValue = maxAmmo;
                if (v4.intValue > 0)
                    v2.intValue = v4.intValue;
                else
                    v2.intValue = 0;
                ps->ammo[ammoIdx] = v2.intValue;
            }
        }
    }
}

void __cdecl PlayerCmd_GetWeaponAmmoClip(scr_entref_t entref)
{
    gentity_s *pSelf; // [esp+0h] [ebp-10h]
    const char *weapName; // [esp+4h] [ebp-Ch]
    int32_t weapIdx; // [esp+8h] [ebp-8h]
    int32_t clipIdx; // [esp+Ch] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    weapName = Scr_GetString(0);
    weapIdx = G_GetWeaponIndexForName(weapName);
    if (weapIdx)
    {
        clipIdx = BG_ClipForWeapon(weapIdx);
        Scr_AddInt(pSelf->client->ps.ammoclip[clipIdx]);
    }
    else
    {
        Scr_AddInt(0);
    }
}

void __cdecl PlayerCmd_GetWeaponAmmoStock(scr_entref_t entref)
{
    int32_t ammoIdx; // [esp+0h] [ebp-14h]
    int32_t clipIdx; // [esp+4h] [ebp-10h]
    gentity_s *pSelf; // [esp+8h] [ebp-Ch]
    const char *weapName; // [esp+Ch] [ebp-8h]
    int32_t weapIdx; // [esp+10h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    weapName = Scr_GetString(0);
    weapIdx = G_GetWeaponIndexForName(weapName);
    if (weapIdx)
    {
        if (BG_WeaponIsClipOnly(weapIdx))
        {
            clipIdx = BG_ClipForWeapon(weapIdx);
            Scr_AddInt(pSelf->client->ps.ammoclip[clipIdx]);
        }
        else
        {
            ammoIdx = BG_AmmoForWeapon(weapIdx);
            Scr_AddInt(pSelf->client->ps.ammo[ammoIdx]);
        }
    }
    else
    {
        Scr_AddInt(0);
    }
}

void __cdecl PlayerCmd_AnyAmmoForWeaponModes(scr_entref_t entref)
{
    gentity_s *pSelf; // [esp+0h] [ebp-14h]
    const char *weapName; // [esp+4h] [ebp-10h]
    int32_t weapIdx; // [esp+8h] [ebp-Ch]
    uint32_t altWeapIdx; // [esp+Ch] [ebp-8h]
    int32_t totalAmmo; // [esp+10h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    weapName = Scr_GetString(0);
    weapIdx = G_GetWeaponIndexForName(weapName);
    Scr_VerifyWeaponIndex(weapIdx, weapName);
    totalAmmo = BG_WeaponAmmo(&pSelf->client->ps, weapIdx);
    altWeapIdx = BG_GetWeaponDef(weapIdx)->altWeaponIndex;
    if (altWeapIdx)
        totalAmmo += BG_WeaponAmmo(&pSelf->client->ps, altWeapIdx);
    if (totalAmmo)
        Scr_AddInt(1);
    else
        Scr_AddInt(0);
}

void __cdecl iclientprintln(scr_entref_t entref)
{
    const char *v1; // eax
    char svcmd[32]; // [esp+4h] [ebp-24h] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1435, 0, "%s", "entref.entnum < MAX_GENTITIES");
        if (!g_entities[entref.entnum].client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    _snprintf(svcmd, 0x20u, "%c", 102);
    svcmd[31] = 0;
    Scr_MakeGameMessage(entref.entnum, svcmd);
}

void __cdecl iclientprintlnbold(scr_entref_t entref)
{
    const char *v1; // eax
    char svcmd[32]; // [esp+4h] [ebp-24h] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1448, 0, "%s", "entref.entnum < MAX_GENTITIES");
        if (!g_entities[entref.entnum].client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    _snprintf(svcmd, 0x20u, "%c", 103);
    svcmd[31] = 0;
    Scr_MakeGameMessage(entref.entnum, svcmd);
}

void __cdecl PlayerCmd_spawn(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-1Ch]
    float spawn_angles[3]; // [esp+4h] [ebp-18h] BYREF
    float spawn_origin[3]; // [esp+10h] [ebp-Ch] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1462, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    Scr_GetVector(0, spawn_origin);
    Scr_GetVector(1u, spawn_angles);

    // WaW co-op starts players at the original script_struct array named
    // "initial_spawn_points". Its map thread positions clients after the
    // all_players_connected flag, while the retail first-spawn callback can
    // already call self Spawn(self.origin, ...) for a local one-player game.
    // In that narrow initial-spawn case, retain the retail map's authored
    // order and data instead of allowing the uninitialized origin to spawn at
    // world zero. Normal retail script-selected positions and later respawns
    // continue through unchanged.
    if (DB_IsT4CoopSession()
        && pSelf->client->ps.stats[STAT_SPAWN_COUNT] == 0
        && spawn_origin[0] * spawn_origin[0] + spawn_origin[1] * spawn_origin[1] + spawn_origin[2] * spawn_origin[2] < 0.01f)
    {
        const T4OatMapProviderView *mapView = DB_T4OatGetMapProviderView();
        if (mapView)
        {
            size_t initialSpawnOrdinal = 0;
            const T4OatSpawnPoint *initialSpawn = nullptr;
            for (const T4OatSpawnPoint &candidate : mapView->spawnPoints)
            {
                if (I_stricmp(candidate.className.c_str(), "script_struct")
                    || I_stricmp(candidate.targetName.c_str(), "initial_spawn_points"))
                    continue;

                if (initialSpawnOrdinal++ == static_cast<size_t>(pSelf->client->ps.clientNum))
                {
                    initialSpawn = &candidate;
                    break;
                }
            }

            if (initialSpawn)
            {
                std::memcpy(spawn_origin, initialSpawn->origin, sizeof(spawn_origin));
                std::memcpy(spawn_angles, initialSpawn->angles, sizeof(spawn_angles));
                Com_Printf(CON_CHANNEL_SERVER,
                    "T4 co-op initial spawn selected from original initial_spawn_points[%zu] (MapEnts entity %zu): origin [%.2f %.2f %.2f], angles [%.2f %.2f %.2f].\n",
                    initialSpawnOrdinal - 1, initialSpawn->sourceEntityIndex,
                    spawn_origin[0], spawn_origin[1], spawn_origin[2],
                    spawn_angles[0], spawn_angles[1], spawn_angles[2]);
            }
        }
    }

    ClientSpawn(pSelf, spawn_origin, spawn_angles);
}

void __cdecl PlayerCmd_setEnterTime(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1472, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pSelf->client->sess.enterTime = Scr_GetInt(0);
}

void __cdecl BodyEnd(gentity_s *ent)
{
    ent->s.lerp.eFlags &= ~0x80000u;
    ent->r.contents = CONTENTS_CORPSE;
    ent->r.svFlags = 0;
}

void __cdecl PlayerCmd_ClonePlayer(scr_entref_t entref)
{
    const char *v1; // eax
    gclient_s *client; // [esp+48h] [ebp-24h]
    gentity_s *pSelf; // [esp+4Ch] [ebp-20h]
    const DObj_s *dobj; // [esp+50h] [ebp-1Ch]
    XAnimTree_s *tree; // [esp+54h] [ebp-18h]
    gentity_s *body; // [esp+58h] [ebp-14h]
    int32_t deathAnimDuration; // [esp+5Ch] [ebp-10h]
    corpseInfo_t *corpseInfo; // [esp+64h] [ebp-8h]
    int32_t axis; // [esp+68h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1510, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    deathAnimDuration = Scr_GetInt(0);
    client = pSelf->client;
    if (!client)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1515, 0, "%s", "client");
    if (client->sess.connected == CON_DISCONNECTED)
        MyAssertHandler(
            ".\\game_mp\\g_client_script_cmd_mp.cpp",
            1516,
            0,
            "%s",
            "client->sess.connected != CON_DISCONNECTED");
    body = G_SpawnPlayerClone();
    body->s.clientNum = client->ps.clientNum;
    body->s.lerp.eFlags = body->s.lerp.eFlags & 2 | client->ps.eFlags & 0xFFFFFFFD | 0xA0000;
    G_SetOrigin(body, client->ps.origin);
    G_SetAngle(body, pSelf->r.currentAngles);
    body->s.lerp.pos.trType = TR_GRAVITY;
    body->s.lerp.pos.trTime = level.time;
    body->s.lerp.pos.trDelta[0] = client->ps.velocity[0];
    body->s.lerp.pos.trDelta[1] = client->ps.velocity[1];
    body->s.lerp.pos.trDelta[2] = client->ps.velocity[2];
    if ((COERCE_UNSIGNED_INT(body->s.lerp.pos.trDelta[0]) & 0x7F800000) == 0x7F800000
        || (COERCE_UNSIGNED_INT(body->s.lerp.pos.trDelta[1]) & 0x7F800000) == 0x7F800000
        || (COERCE_UNSIGNED_INT(body->s.lerp.pos.trDelta[2]) & 0x7F800000) == 0x7F800000)
    {
        MyAssertHandler(
            ".\\game_mp\\g_client_script_cmd_mp.cpp",
            1529,
            0,
            "%s",
            "!IS_NAN((body->s.lerp.pos.trDelta)[0]) && !IS_NAN((body->s.lerp.pos.trDelta)[1]) && !IS_NAN((body->s.lerp.pos.trDelta)[2])");
    }
    body->s.eType = ET_PLAYER_CORPSE;
    body->physicsObject = 1;
    dobj = Com_GetServerDObj(client->ps.clientNum);
    tree = DObjGetTree(dobj);
    for (axis = 0; axis < 2; ++axis)
    {
        if (g_clonePlayerMaxVelocity->current.value < (double)body->s.lerp.pos.trDelta[axis])
            body->s.lerp.pos.trDelta[axis] = g_clonePlayerMaxVelocity->current.value;
    }
    if ((COERCE_UNSIGNED_INT(body->s.lerp.pos.trDelta[0]) & 0x7F800000) == 0x7F800000
        || (COERCE_UNSIGNED_INT(body->s.lerp.pos.trDelta[1]) & 0x7F800000) == 0x7F800000
        || (COERCE_UNSIGNED_INT(body->s.lerp.pos.trDelta[2]) & 0x7F800000) == 0x7F800000)
    {
        MyAssertHandler(
            ".\\game_mp\\g_client_script_cmd_mp.cpp",
            1543,
            0,
            "%s",
            "!IS_NAN((body->s.lerp.pos.trDelta)[0]) && !IS_NAN((body->s.lerp.pos.trDelta)[1]) && !IS_NAN((body->s.lerp.pos.trDelta)[2])");
    }
    body->item[0].ammoCount = level.time;
    corpseInfo = &g_scr_data.playerCorpseInfo[G_GetFreePlayerCorpseIndex()];
    corpseInfo->entnum = body->s.number;
    corpseInfo->time = level.time;
    corpseInfo->falling = 1;
    if (client->ps.clientNum >= 0x40u)
        MyAssertHandler(
            ".\\game_mp\\g_client_script_cmd_mp.cpp",
            1551,
            0,
            "client->ps.clientNum doesn't index MAX_CLIENTS\n\t%i not in [0, %i)",
            client->ps.clientNum,
            64);
    memcpy(&corpseInfo->ci, &level_bgs.clientinfo[client->ps.clientNum], sizeof(corpseInfo->ci));
    corpseInfo->ci.pXAnimTree = corpseInfo->tree;
    XAnimCloneAnimTree(tree, corpseInfo->tree);
    body->s.groundEntityNum = ENTITYNUM_NONE;
    if (body->r.svFlags)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1559, 0, "%s", "!body->r.svFlags");
    body->r.svFlags = 2;
    body->r.mins[0] = pSelf->r.mins[0];
    body->r.mins[1] = pSelf->r.mins[1];
    body->r.mins[2] = pSelf->r.mins[2];
    body->r.maxs[0] = pSelf->r.maxs[0];
    body->r.maxs[1] = pSelf->r.maxs[1];
    body->r.maxs[2] = pSelf->r.maxs[2];
    body->r.absmin[0] = pSelf->r.absmin[0];
    body->r.absmin[1] = pSelf->r.absmin[1];
    body->r.absmin[2] = pSelf->r.absmin[2];
    body->r.absmax[0] = pSelf->r.absmax[0];
    body->r.absmax[1] = pSelf->r.absmax[1];
    body->r.absmax[2] = pSelf->r.absmax[2];
    body->s.legsAnim = client->ps.legsAnim;
    body->s.torsoAnim = client->ps.torsoAnim;
    body->clipmask = 65537;
    body->r.contents = 0x4004000;
    SV_LinkEntity(body);
    body->nextthink = deathAnimDuration + level.time;
    body->handler = ENT_HANDLER_PLAYER_CLONE;
    GScr_AddEntity(body);
}

void __cdecl PlayerCmd_SetClientDvar(scr_entref_t entref)
{
    uint32_t NumParam; // eax
    const char *v3; // eax
    char v4; // al
    const char *v5; // eax
    const char *pszDvar; // [esp+18h] [ebp-818h]
    const char *pszText; // [esp+1Ch] [ebp-814h]
    int32_t i; // [esp+24h] [ebp-80Ch]
    char szString[1024]; // [esp+28h] [ebp-808h] BYREF
    char szOutString[1024]; // [esp+428h] [ebp-408h] BYREF
    char *pCh; // [esp+82Ch] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        if (!g_entities[entref.entnum].client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    pszDvar = Scr_GetString(0);
    if (Scr_GetType(1) == 3)
    {
        NumParam = Scr_GetNumParam();
        Scr_ConstructMessageString(1, NumParam - 1, "Client Dvar Value", szString, 0x400u);
        pszText = szString;
    }
    else
    {
        pszText = Scr_GetString(1);
    }
    strlen(pszText);
    if (Dvar_IsValidName(pszDvar))
    {
        pCh = szOutString;
        memset((uint8_t *)szOutString, 0, sizeof(szOutString));
        for (i = 0; i < 1023 && pszText[i]; ++i)
        {
            v4 = I_CleanChar(pszText[i]);
            *pCh = v4;
            if (*pCh == 34)
                *pCh = 39;
            ++pCh;
        }
        v5 = va("%c %s \"%s\"", 118, pszDvar, szOutString);
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, v5);
    }
    else
    {
        v3 = va("Dvar %s has an invalid dvar name", pszDvar);
        Scr_Error(v3);
    }
}

void __cdecl PlayerCmd_SetClientDvars(scr_entref_t entref)
{
    const char *v1; // eax
    const char *v2; // eax
    uint8_t *c; // [esp+4h] [ebp-814h]
    char finalString[1024]; // [esp+8h] [ebp-810h] BYREF
    char tempString[1024]; // [esp+408h] [ebp-410h] BYREF
    const char *dvarName; // [esp+80Ch] [ebp-Ch]
    uint32_t i; // [esp+810h] [ebp-8h]
    const char *value; // [esp+814h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1636, 0, "%s", "entref.entnum < MAX_GENTITIES");
        if (!g_entities[entref.entnum].client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (Scr_GetNumParam() % 2)
        Scr_Error(
            "Not enough parameters to setclientdvar() - must be an even number of parameters (dvar, value, dvar, value, etc.)\n");
    strcpy(finalString, "v");
    for (i = 0; i < Scr_GetNumParam(); i += 2)
    {
        dvarName = Scr_GetString(i);
        value = Scr_GetString(i + 1);
        if (!Dvar_IsValidName(dvarName))
        {
            v2 = va("Dvar %s has an invalid dvar name", dvarName);
            Scr_Error(v2);
            return;
        }
        I_strncpyz(tempString, (char *)value, 1024);
        for (c = (uint8_t *)tempString; *c; ++c)
        {
            *c = I_CleanChar(*c);
            if (*c == 34)
                *c = 39;
        }
        I_strncat(finalString, 1024, " ");
        I_strncat(finalString, 1024, (char *)dvarName);
        I_strncat(finalString, 1024, " \"");
        I_strncat(finalString, 1024, tempString);
        I_strncat(finalString, 1024, "\"");
    }
    SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, finalString);
}

void __cdecl PlayerCmd_IsTalking(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-8h]
    int32_t elapsedTime; // [esp+4h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1688, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    elapsedTime = level.time - pSelf->client->lastVoiceTime;
    if (elapsedTime < 0 || elapsedTime >= g_voiceChatTalkingDuration->current.integer)
        Scr_AddInt(0);
    else
        Scr_AddInt(1);
}

void __cdecl PlayerCmd_FreezeControls(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1700, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pSelf->client->bFrozen = Scr_GetInt(0);
}

void __cdecl PlayerCmd_DisableWeapons(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1707, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pSelf->client->ps.weapFlags |= 0x80u;
}

void __cdecl PlayerCmd_EnableWeapons(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1714, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pSelf->client->ps.weapFlags &= ~0x80u;
}

void __cdecl PlayerCmd_SetReverb(scr_entref_t entref)
{
    const char *v1; // eax
    const char *v2; // eax
    float drylevel; // [esp+20h] [ebp-18h]
    float fadetime; // [esp+24h] [ebp-14h]
    float wetlevel; // [esp+28h] [ebp-10h]
    const char *pszReverb; // [esp+2Ch] [ebp-Ch]
    uint16_t prio_name; // [esp+30h] [ebp-8h]
    int32_t prio; // [esp+34h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1728, 0, "%s", "entref.entnum < MAX_GENTITIES");
        if (!g_entities[entref.entnum].client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    fadetime = 0.0;
    drylevel = 1.0;
    wetlevel = 0.5;
    switch (Scr_GetNumParam())
    {
    case 2u:
        goto $LN6_34;
    case 3u:
        goto $LN7_31;
    case 4u:
        goto $LN8_23;
    case 5u:
        fadetime = Scr_GetFloat(4);
    $LN8_23:
        wetlevel = Scr_GetFloat(3);
    $LN7_31:
        drylevel = Scr_GetFloat(2);
    $LN6_34:
        pszReverb = Scr_GetString(1);
        prio_name = Scr_GetConstString(0);
        prio = 1;
        if (prio_name == scr_const.snd_enveffectsprio_level)
        {
            prio = 1;
        }
        else if (prio_name == scr_const.snd_enveffectsprio_shellshock)
        {
            prio = 2;
        }
        else
        {
            Scr_Error("priority must be 'snd_enveffectsprio_level' or 'snd_enveffectsprio_shellshock'\n");
        }
        v2 = va("%c %i \"%s\" %g %g %g", 114, prio, pszReverb, drylevel, wetlevel, fadetime);
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, v2);
        break;
    default:
        Scr_Error(
            "USAGE: player setReverb(\"priority\", \"roomtype\", drylevel = 1.0, wetlevel = 0.5, fadetime = 0);\n"
            "Valid priorities are \"snd_enveffectsprio_level\" or \"snd_enveffectsprio_shellshock\", dry level is a float fro"
            "m 0 (no source sound) to 1 (full source sound), wetlevel is a float from 0 (no effect) to 1 (full effect), fadet"
            "ime is in sec and modifies drylevel and wetlevel\n");
        break;
    }
}

//void __cdecl PlayerCmd_DeactivateReverb(scr_entref_t *entref)
void __cdecl PlayerCmd_DeactivateReverb(scr_entref_t e)
{
    const uint16_t clientNum = e.entnum;
    if (e.classnum)
        Scr_ObjectError("not an entity");
    if (clientNum >= MAX_GENTITIES)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", __LINE__, 0, "%s", "clientNum < MAX_GENTITIES");
    if (!g_entities[clientNum].client)
        Scr_ObjectError(va("entity %i is not a player", clientNum));

    float fadeTime = 0.0f;
    const uint32_t numParams = Scr_GetNumParam();
    if (numParams != 1 && numParams != 2)
    {
        Scr_Error("Incorrect number of parameters\n");
        return;
    }
    if (numParams == 2)
        fadeTime = Scr_GetFloat(1);

    const uint32_t priorityName = Scr_GetConstString(0);
    int priority = 1;
    if (priorityName == scr_const.snd_enveffectsprio_shellshock)
        priority = 2;
    else if (priorityName != scr_const.snd_enveffectsprio_level)
        Scr_Error("priority must be 'snd_enveffectsprio_level' or 'snd_enveffectsprio_shellshock'\n");
    SV_GameSendServerCommand(clientNum, SV_CMD_RELIABLE, va("deactivatereverb %i %g", priority, fadeTime));
}

void __cdecl PlayerCmd_SetChannelVolumes(scr_entref_t entref)
{
    uint32_t NumParam; // [esp+8h] [ebp-18h]
    float fadetime; // [esp+10h] [ebp-10h]
    int32_t shockIndex; // [esp+14h] [ebp-Ch]
    uint16_t prio_name; // [esp+18h] [ebp-8h]
    int32_t prio; // [esp+1Ch] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1806, 0, "%s", "entref.entnum < MAX_GENTITIES");
        if (!g_entities[entref.entnum].client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    fadetime = 0.0;
    NumParam = Scr_GetNumParam();
    if (NumParam != 2)
    {
        if (NumParam != 3)
        {
            Scr_Error(
                "USAGE: player setchannelvolumes(\"priority\", \"shock name\", fadetime = 0);\n"
                "Valid priorities are \"snd_channelvolprio_holdbreath\", \"snd_channelvolprio_pain\", or \"snd_channelvolprio_she"
                "llshock\", fadetime is in sec\n");
            return;
        }
        fadetime = Scr_GetFloat(2);
    }
    shockIndex = G_FindConfigstringIndex(
        (char*)Scr_GetString(1),
        CS_SHELLSHOCKS,
        CS_SHELLSHOCKS_COUNT,
        0,
        0);
    prio_name = Scr_GetConstString(0);
    prio = 1;
    if (prio_name == scr_const.snd_channelvolprio_holdbreath)
    {
        prio = 1;
    }
    else if (prio_name == scr_const.snd_channelvolprio_pain)
    {
        prio = 2;
    }
    else if (prio_name == scr_const.snd_channelvolprio_shellshock)
    {
        prio = 3;
    }
    else
    {
        Scr_Error(
            "priority must be 'snd_channelvolprio_holdbreath', 'snd_channelvolprio_pain', or 'snd_channelvolprio_shellshock'\n");
    }

    SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE, va("%c %i %i %g", 69, prio, shockIndex, fadetime));
}

//void __cdecl PlayerCmd_DeactivateChannelVolumes(scr_entref_t *entref)
void __cdecl PlayerCmd_DeactivateChannelVolumes(scr_entref_t e)
{
    scr_entref_t *entref = &e; // HACK

    uint16_t v1; // r30
    const char *v2; // r3
    double Float; // fp31
    uint32_t NumParam; // r3
    int32_t ConstString; // r10

    v1 = e.entnum;
    if (e.classnum)
    {
        v2 = "not an entity";
    }
    else
    {
        if (g_entities[e.entnum].client)
            goto LABEL_6;
        v2 = va("entity %i is not a player", HIWORD(entref));
    }
    Scr_ObjectError(v2);
LABEL_6:
    Float = 0.0;
    NumParam = Scr_GetNumParam();
    if (NumParam != 1)
    {
        if (NumParam != 2)
        {
            Scr_Error(
                "USAGE: player deactivatechannelvolumes(\"priority\", fadetime = 0);\n"
                "Valid priorities are \"snd_channelvolprio_holdbreath\", \"snd_channelvolprio_pain\", or \"snd_channelvolprio_she"
                "llshock\", fadetime is the time spent fading to the next lowest active reverb priority level in seconds\n");
            return;
        }
        Float = Scr_GetFloat(1);
    }
    ConstString = Scr_GetConstString(0);
    if (ConstString != scr_const.snd_channelvolprio_holdbreath
        && ConstString != scr_const.snd_channelvolprio_pain
        && ConstString != scr_const.snd_channelvolprio_shellshock)
    {
        Scr_Error(
            "priority must be 'snd_channelvolprio_holdbreath', 'snd_channelvolprio_pain', or 'snd_channelvolprio_shellshock'\n");
    }
    SV_GameSendServerCommand(v1, SV_CMD_RELIABLE, va("%c %i \"%s\" %g %g %g", 70, Float));
}

void __cdecl ScrCmd_PlayLocalSound(scr_entref_t entref)
{
    const char *pszSoundName; // [esp+4h] [ebp-4Ch]
    char svcmd[64]; // [esp+8h] [ebp-48h] BYREF
    uint16_t soundIndex;

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);
        if (!g_entities[entref.entnum].client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    pszSoundName = Scr_GetString(0);
    if (DB_IsIW3CampaignSession() && !Com_FindSoundAlias(pszSoundName))
    {
        Scr_ParamError(0, va("unknown sound alias '%s'", pszSoundName));
        return;
    }
    soundIndex = G_SoundAliasIndex((char*)pszSoundName);
    // SP campaign radio scripts wait for the optional local-sound completion
    // notify. Carry the player entity to the client so it can report the
    // actual playback length through the existing sound-wait machinery.
    if (DB_IsIW3CampaignSession() && Scr_GetNumParam() >= 2)
    {
        if (Scr_GetNumParam() > 3)
        {
            Scr_Error("playlocalsound accepts a sound, notify, and optional stoppable flag");
            return;
        }
        const unsigned int notify = Scr_GetConstString(1);
        const int stoppable = Scr_GetNumParam() == 3 ? Scr_GetInt(2) : 0;
        G_RegisterSoundWait(&g_entities[entref.entnum], soundIndex, notify, stoppable);
        _snprintf(svcmd, 0x40u, "%c %i %i", 115, soundIndex, entref.entnum);
    }
    else
        _snprintf(svcmd, 0x40u, "%c %i", 115, soundIndex);
    svcmd[63] = 0;
    SV_GameSendServerCommand(entref.entnum, SV_CMD_CAN_IGNORE, svcmd);
}

void __cdecl ScrCmd_StopLocalSound(scr_entref_t entref)
{
    const char *pszSoundName; // [esp+4h] [ebp-4Ch]
    char svcmd[64]; // [esp+8h] [ebp-48h] BYREF
    uint16_t soundIndex;

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        if (!g_entities[entref.entnum].client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    pszSoundName = Scr_GetString(0);
    soundIndex = G_SoundAliasIndex((char*)pszSoundName);
    _snprintf(svcmd, 0x40u, "%c %i", 107, soundIndex);
    svcmd[63] = 0;
    SV_GameSendServerCommand(entref.entnum, SV_CMD_CAN_IGNORE, svcmd);
}

void __cdecl PlayerCmd_SayAll(scr_entref_t entref)
{
    const char *v1; // eax
    uint32_t NumParam; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-40Ch]
    char szString[1028]; // [esp+4h] [ebp-408h] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1934, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    NumParam = Scr_GetNumParam();
    Scr_ConstructMessageString(0, NumParam - 1, "Client Chat Message", &szString[1], 0x3FFu);
    szString[0] = 20;
    G_Say(pSelf, 0, 0, szString);
}

void __cdecl PlayerCmd_SayTeam(scr_entref_t entref)
{
    const char *v1; // eax
    uint32_t NumParam; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-40Ch]
    char szString[1028]; // [esp+4h] [ebp-408h] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1958, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    NumParam = Scr_GetNumParam();
    Scr_ConstructMessageString(0, NumParam - 1, "Client Chat Message", &szString[1], 0x3FFu);
    szString[0] = 20;
    G_Say(pSelf, 0, 1, szString);
}

void __cdecl PlayerCmd_AllowADS(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1969, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (Scr_GetNumParam() == 1)
    {
        if (Scr_GetInt(0))
        {
            pSelf->client->ps.weapFlags &= ~0x20u;
        }
        else
        {
            pSelf->client->ps.weapFlags |= 0x20u;
            PM_ExitAimDownSight(&pSelf->client->ps);
        }
    }
    else
    {
        Scr_Error("USAGE: <player> allowads( <boolean> )\n");
    }
}

void __cdecl PlayerCmd_AllowJump(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 1991, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (Scr_GetInt(0))
        pSelf->client->ps.pm_flags &= ~PMF_NO_JUMP;
    else
        pSelf->client->ps.pm_flags |= PMF_NO_JUMP;
}

void __cdecl PlayerCmd_AllowSprint(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2002, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (Scr_GetInt(0))
        pSelf->client->ps.pm_flags &= ~PMF_NO_SPRINT;
    else
        pSelf->client->ps.pm_flags |= PMF_NO_SPRINT;
}

void __cdecl PlayerCmd_SetSpreadOverride(scr_entref_t entref)
{
    const char *v1; // eax
    const char *v2; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-8h]
    int32_t value; // [esp+4h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2015, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (Scr_GetNumParam() == 1)
    {
        value = Scr_GetInt(0);
        if (value > 0)
        {
            if (value < 64)
            {
                pSelf->client->ps.spreadOverride = value;
                pSelf->client->ps.spreadOverrideState = PSOS_ENABLED;
            }
            else
            {
                v2 = va("setspreadoverride: spread must be < %d", 64);
                Scr_ParamError(0, v2);
            }
        }
        else
        {
            Scr_ParamError(0, "setspreadoverride: spread must be > 0");
        }
    }
    else
    {
        Scr_Error("USAGE: <player> setspreadoverride( <spread> )\n");
    }
}

void __cdecl PlayerCmd_ResetSpreadOverride(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2043, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    pSelf->client->ps.spreadOverrideState = PSOS_RESETTING;
    pSelf->client->ps.aimSpreadScale = 255.0;
    if (Scr_GetNumParam())
        Scr_Error("USAGE: <player> resetspreadoverride()\n");
}

void __cdecl PlayerCmd_AllowSpectateTeam(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-10h]
    uint16_t teamString; // [esp+8h] [ebp-8h]
    int32_t teamBit; // [esp+Ch] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2071, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    teamString = Scr_GetConstString(0);
    teamBit = 0;
    if (teamString == scr_const.axis)
    {
        teamBit = 2;
    }
    else if (teamString == scr_const.allies)
    {
        teamBit = 4;
    }
    else if (teamString == scr_const.none)
    {
        teamBit = 1;
    }
    else if (teamString == scr_const.freelook)
    {
        teamBit = 16;
    }
    else
    {
        Scr_ParamError(0, "team must be \"axis\", \"allies\", \"none\", or \"freelook\"");
    }
    if (Scr_GetInt(1))
        pSelf->client->sess.noSpectate &= ~teamBit;
    else
        pSelf->client->sess.noSpectate |= teamBit;
}

void __cdecl PlayerCmd_GetGuid(scr_entref_t entref)
{
    const char *v1; // eax
    char *Guid; // eax

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2098, 0, "%s", "entref.entnum < MAX_GENTITIES");
        if (!g_entities[entref.entnum].client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (Scr_GetNumParam())
        Scr_Error("USAGE: self getGuid()\n");
    Guid = SV_GetGuid(entref.entnum);
    Scr_AddString(Guid);
}

void __cdecl PlayerCmd_GetXuid(scr_entref_t entref)
{
    const char *v1; // eax

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2113, 0, "%s", "entref.entnum < MAX_GENTITIES");
        if (!g_entities[entref.entnum].client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (Scr_GetNumParam())
        Scr_Error("USAGE: self getXuid()\n");
    Scr_AddString("0");
}

void __cdecl PlayerCmd_BeginLocationSelection(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+10h] [ebp-14h]
    float radius; // [esp+14h] [ebp-10h]
    float radiusa; // [esp+14h] [ebp-10h]
    int32_t locSelIndex; // [esp+18h] [ebp-Ch]
    const char *locSelName; // [esp+1Ch] [ebp-8h]
    uint32_t radiusBits; // [esp+20h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2143, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (!pSelf->client)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2145, 0, "%s", "pSelf->client");
    if (pSelf->client->sess.connected == CON_DISCONNECTED)
        MyAssertHandler(
            ".\\game_mp\\g_client_script_cmd_mp.cpp",
            2146,
            0,
            "%s",
            "pSelf->client->sess.connected != CON_DISCONNECTED");
    locSelName = Scr_GetString(0);
    locSelIndex = GScr_GetLocSelIndex(locSelName);
    if (locSelIndex < 1 || locSelIndex > 4)
        MyAssertHandler(
            ".\\game_mp\\g_client_script_cmd_mp.cpp",
            2150,
            0,
            "locSelIndex not in [1, MAX_LOC_SEL_MTLS + 1]\n\t%i not in [%i, %i]",
            locSelIndex,
            1,
            4);
    if (Scr_GetNumParam() < 2)
    {
        radiusa = 0.15000001f;
    }
    else
    {
        radius = Scr_GetFloat(1);
        if (radius <= 0.0f)
            Scr_ParamError(1u, "Radius of location selector must be greater than zero\n");
        if (level.compassMapWorldSize[1] <= 0.0f || radius <= 0.0f)
            radiusa = radius / 1000.0f;
        else
            radiusa = radius / level.compassMapWorldSize[1];
        if (0.0f >= 1.0f) // ?????
            MyAssertHandler("c:\\trees\\cod3\\src\\universal\\com_math.h", 533, 0, "%s", "min < max");
        if (radiusa >= 0.0f)
        {
            if (radiusa > 1.0f)
                radiusa = 1.0f;
        }
        else
        {
            radiusa = 0.0f;
        }
    }
    radiusBits = SnapFloatToInt(radiusa * 63.0f);

    if (radiusBits >= 0x40)
        MyAssertHandler(
            ".\\game_mp\\g_client_script_cmd_mp.cpp",
            2173,
            0,
            "radiusBits doesn't index (1 << LOC_SEL_RADIUS_BITS)\n\t%i not in [0, %i)",
            radiusBits,
            64);
    pSelf->client->ps.locationSelectionInfo = locSelIndex | (4 * radiusBits);
}

void __cdecl PlayerCmd_EndLocationSelection(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2181, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    if (!pSelf->client)
        MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2183, 0, "%s", "pSelf->client");
    if (pSelf->client->sess.connected == CON_DISCONNECTED)
        MyAssertHandler(
            ".\\game_mp\\g_client_script_cmd_mp.cpp",
            2184,
            0,
            "%s",
            "pSelf->client->sess.connected != CON_DISCONNECTED");
    pSelf->client->ps.locationSelectionInfo = 0;
}

void __cdecl PlayerCmd_SetActionSlot(scr_entref_t entref)
{
    uint32_t weaponIdx; // [esp+0h] [ebp-10h]
    const char *str; // [esp+4h] [ebp-Ch]
    const char *stra; // [esp+4h] [ebp-Ch]
    gentity_s *pSelf; // [esp+8h] [ebp-8h]
    int32_t slot; // [esp+Ch] [ebp-4h]
    int32_t slota; // [esp+Ch] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    slot = Scr_GetInt(0);
    if (slot >= 1 && slot <= 4)
    {
        slota = slot - 1;
        str = Scr_GetString(1);
        if (I_stricmp(str, "weapon"))
        {
            if (I_stricmp(str, "altmode"))
            {
                if (I_stricmp(str, "nightvision"))
                {
                    if (I_stricmp(str, ""))
                        Scr_Error("Invalid option: expected \"weapon\", \"altweapon\", or \"nightvision\".\n");
                    else
                        pSelf->client->ps.actionSlotType[slota] = ACTIONSLOTTYPE_DONOTHING;
                }
                else
                {
                    pSelf->client->ps.actionSlotType[slota] = ACTIONSLOTTYPE_NIGHTVISION;
                }
            }
            else
            {
                pSelf->client->ps.actionSlotType[slota] = ACTIONSLOTTYPE_ALTWEAPONTOGGLE;
            }
        }
        else
        {
            stra = Scr_GetString(2);
            weaponIdx = BG_FindWeaponIndexForName(stra);
            if (weaponIdx)
            {
                pSelf->client->ps.actionSlotType[slota] = ACTIONSLOTTYPE_SPECIFYWEAPON;
                pSelf->client->ps.actionSlotParam[slota].specifyWeapon.index = weaponIdx;
            }
            else
            {
                Scr_ParamError(2, va("Unknown weapon name \"%s\".\n", stra));
            }
        }
    }
    else
    {
        Scr_Error(va("Invalid slot (%i) given, expecting 1 - %i\n", slot, 4));
    }
}

void __cdecl PlayerCmd_GetWeaponsList(scr_entref_t entref)
{
    const char *v1; // eax
    gclient_s *client; // [esp+0h] [ebp-14h]
    WeaponDef *weapDef; // [esp+4h] [ebp-10h]
    gentity_s *pSelf; // [esp+8h] [ebp-Ch]
    uint32_t weapCount; // [esp+Ch] [ebp-8h]
    uint32_t idx; // [esp+10h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2247, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    weapCount = BG_GetNumWeapons();
    Scr_MakeArray();
    for (idx = 1; idx < weapCount; ++idx)
    {
        client = pSelf->client;
        if (!client)
            MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_weapons.h", 229, 0, "%s", "ps");
        if (Com_BitCheckAssert(client->ps.weapons, idx, 16))
        {
            weapDef = BG_GetWeaponDef(idx);
            Scr_AddString((char *)weapDef->szInternalName);
            Scr_AddArray();
        }
    }
}

void __cdecl PlayerCmd_GetWeaponsListPrimaries(scr_entref_t entref)
{
    const char *v1; // eax
    gclient_s *client; // [esp+0h] [ebp-14h]
    WeaponDef *weapDef; // [esp+4h] [ebp-10h]
    gentity_s *pSelf; // [esp+8h] [ebp-Ch]
    uint32_t weapCount; // [esp+Ch] [ebp-8h]
    uint32_t idx; // [esp+10h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2271, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    weapCount = BG_GetNumWeapons();
    Scr_MakeArray();
    for (idx = 1; idx < weapCount; ++idx)
    {
        client = pSelf->client;
        if (!client)
            MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_weapons.h", 229, 0, "%s", "ps");
        if (Com_BitCheckAssert(client->ps.weapons, idx, 16))
        {
            weapDef = BG_GetWeaponDef(idx);
            if (weapDef->inventoryType == WEAPINVENTORY_PRIMARY)
            {
                Scr_AddString((char *)weapDef->szInternalName);
                Scr_AddArray();
            }
        }
    }
}

void __cdecl PlayerCmd_GetWeaponsListOffhands(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+8h] [ebp-Ch]
    uint32_t weapCount; // [esp+Ch] [ebp-8h]
    uint32_t idx; // [esp+10h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2271, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }

    weapCount = BG_GetNumWeapons();
    Scr_MakeArray();
    for (idx = 1; idx < weapCount; ++idx)
    {
        if (Com_BitCheckAssert(pSelf->client->ps.weapons, idx, 16))
        {
            WeaponDef *weaponDef = BG_GetWeaponDef(idx);
            if (weaponDef->inventoryType == WEAPINVENTORY_OFFHAND)
            {
                Scr_AddString((char *)weaponDef->szInternalName);
                Scr_AddArray();
            }
        }
    }
}

void __cdecl PlayerCmd_SetPerk(scr_entref_t entref)
{
    gentity_s *pSelf; // [esp+0h] [ebp-Ch]
    const char *perkName; // [esp+4h] [ebp-8h]
    uint32_t perkIndex; // [esp+8h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    perkName = Scr_GetString(0);
    perkIndex = BG_GetPerkIndexForName(perkName);
    if (perkIndex == PERK_UNKNOWN)
    {
        Scr_Error(va("Unknown perk: %s\n", perkName));
    }
    BG_SetPerk(&pSelf->client->ps.perks, perkIndex);
    BG_SetPerk(&pSelf->client->sess.cs.perks, perkIndex);
}

void __cdecl BG_SetPerk(int32_t *perks, uint32_t perkIndex)
{
    iassert(perks);
    bcassert(perkIndex, PERK_COUNT);

    *perks |= 1 << perkIndex;
}

void __cdecl PlayerCmd_HasPerk(scr_entref_t entref)
{
    int32_t perks; // [esp+0h] [ebp-10h]
    gentity_s *pSelf; // [esp+4h] [ebp-Ch]
    const char *perkName; // [esp+8h] [ebp-8h]
    uint32_t perkIndex; // [esp+Ch] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2337, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    perkName = Scr_GetString(0);
    perkIndex = BG_GetPerkIndexForName(perkName);
    if (perkIndex == PERK_UNKNOWN)
    {
        Scr_Error(va("Unknown perk: %s\n", perkName));
    }
    perks = pSelf->client->ps.perks;
    if (perkIndex >= PERK_COUNT)
        MyAssertHandler(
            "c:\\trees\\cod3\\src\\bgame\\../bgame/bg_perks_mp.h",
            40,
            0,
            "perkIndex doesn't index PERK_COUNT\n\t%i not in [0, %i)",
            perkIndex,
            PERK_COUNT);
    Scr_AddBool((perks & (1 << perkIndex)) != 0);
}

void __cdecl PlayerCmd_UnsetPerk(scr_entref_t entref)
{
    gentity_s *pSelf; // [esp+0h] [ebp-Ch]
    const char *perkName; // [esp+4h] [ebp-8h]
    uint32_t perkIndex; // [esp+8h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        iassert(entref.entnum < MAX_GENTITIES);

        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            Scr_ObjectError(va("entity %i is not a player", entref.entnum));
        }
    }
    perkName = Scr_GetString(0);
    perkIndex = BG_GetPerkIndexForName(perkName);
    if (perkIndex == PERK_UNKNOWN)
    {
        Scr_Error(va("Unknown perk: %s\n", perkName));
    }
    BG_UnsetPerk(&pSelf->client->ps.perks, perkIndex);
    BG_UnsetPerk(&pSelf->client->sess.cs.perks, perkIndex);
}

void __cdecl BG_UnsetPerk(int32_t *perks, uint32_t perkIndex)
{
    if (!perks)
        MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_perks_mp.h", 55, 0, "%s", "perks");
    if (perkIndex >= PERK_COUNT)
        MyAssertHandler(
            "c:\\trees\\cod3\\src\\bgame\\../bgame/bg_perks_mp.h",
            56,
            0,
            "perkIndex doesn't index PERK_COUNT\n\t%i not in [0, %i)",
            perkIndex,
            PERK_COUNT);
    *perks &= ~(1 << perkIndex);
}

void __cdecl PlayerCmd_ClearPerks(scr_entref_t entref)
{
    const char *v1; // eax
    gclient_s *client; // eax
    gclient_s *v3; // eax
    int32_t *v4; // [esp+0h] [ebp-Ch]
    int32_t *p_perks; // [esp+4h] [ebp-8h]
    gentity_s *pSelf; // [esp+8h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2388, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    client = pSelf->client;
    p_perks = &client->ps.perks;
    if (client == (gclient_s *)-1532)
        MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_perks_mp.h", 63, 0, "%s", "perks");
    *p_perks = 0;
    v3 = pSelf->client;
    v4 = &v3->sess.cs.perks;
    if (v3 == (gclient_s *)-12388)
        MyAssertHandler("c:\\trees\\cod3\\src\\bgame\\../bgame/bg_perks_mp.h", 63, 0, "%s", "perks");
    *v4 = 0;
}

void __cdecl PlayerCmd_UpdateScores(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-4Ch]
    char svcmd[68]; // [esp+4h] [ebp-48h] BYREF

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2409, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    _snprintf(svcmd, 0x40u, "%c %i", 72, level.teamScores[TEAM_ALLIES]);
    svcmd[63] = 0;
    SV_GameSendServerCommand(pSelf - g_entities, SV_CMD_CAN_IGNORE, svcmd);
    _snprintf(svcmd, 0x40u, "%c %i", 71, level.teamScores[TEAM_AXIS]);
    svcmd[63] = 0;
    SV_GameSendServerCommand(pSelf - g_entities, SV_CMD_CAN_IGNORE, svcmd);
}

void __cdecl PlayerCmd_UpdateDMScores(scr_entref_t entref)
{
    const char *v1; // eax
    int32_t i; // [esp+4h] [ebp-58h]
    gentity_s *pSelf; // [esp+8h] [ebp-54h]
    char svcmd[64]; // [esp+Ch] [ebp-50h] BYREF
    int32_t numSorted; // [esp+50h] [ebp-Ch]
    int32_t nextBestClientIndex; // [esp+54h] [ebp-8h]
    int32_t selfClientIndex; // [esp+58h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2437, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    selfClientIndex = pSelf - g_entities;
    nextBestClientIndex = -1;
    numSorted = level.numConnectedClients;
    for (i = 0; i < numSorted; ++i)
    {
        if (level.sortedClients[i] != selfClientIndex)
        {
            nextBestClientIndex = level.sortedClients[i];
            break;
        }
    }
    _snprintf(svcmd, 0x40u, "%c %i %i", 73, selfClientIndex, level.clients[selfClientIndex].sess.score);
    svcmd[63] = 0;
    SV_GameSendServerCommand(pSelf - g_entities, SV_CMD_CAN_IGNORE, svcmd);
    if (nextBestClientIndex >= 0)
    {
        _snprintf(svcmd, 0x40u, "%c %i %i", 73, nextBestClientIndex, level.clients[nextBestClientIndex].sess.score);
        svcmd[63] = 0;
        SV_GameSendServerCommand(pSelf - g_entities, SV_CMD_CAN_IGNORE, svcmd);
    }
}

void __cdecl PlayerCmd_SetRank(scr_entref_t entref)
{
    const char *v1; // eax
    const char *v2; // eax
    const char *v3; // eax
    gentity_s *pSelf; // [esp+0h] [ebp-Ch]
    int32_t prestige; // [esp+4h] [ebp-8h]
    int32_t rank; // [esp+8h] [ebp-4h]

    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        pSelf = 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_client_script_cmd_mp.cpp", 2483, 0, "%s", "entref.entnum < MAX_GENTITIES");
        pSelf = &g_entities[entref.entnum];
        if (!pSelf->client)
        {
            v1 = va("entity %i is not a player", entref.entnum);
            Scr_ObjectError(v1);
        }
    }
    rank = Scr_GetInt(0);
    if ((uint32_t)rank < 0x100)
    {
        pSelf->client->sess.cs.rank = rank;
        if (Scr_GetNumParam() >= 2)
        {
            prestige = Scr_GetInt(1);
            if ((uint32_t)prestige < 0x100)
            {
                pSelf->client->sess.cs.prestige = prestige;
            }
            else
            {
                v3 = va("'%i' is an illegal prestige value.  Must be less than %i.\n", prestige, 256);
                Scr_Error(v3);
            }
        }
    }
    else
    {
        v2 = va("'%i' is an illegal rank value.  Must be less than %i.\n", rank, 256);
        Scr_Error(v2);
    }
}

const BuiltinMethodDef methods[] =
{
  { "giveweapon", &PlayerCmd_giveWeapon, 0 },
  { "takeweapon", &PlayerCmd_takeWeapon, 0 },
  { "takeallweapons", &PlayerCmd_takeAllWeapons, 0 },
  { "getcurrentweapon", &PlayerCmd_getCurrentWeapon, 0 },
  { "getcurrentoffhand", &PlayerCmd_getCurrentOffhand, 0 },
  { "hasweapon", &PlayerCmd_hasWeapon, 0 },
  { "switchtoweapon", &PlayerCmd_switchToWeapon, 0 },
  { "switchtooffhand", &PlayerCmd_switchToOffhand, 0 },
  { "givestartammo", &PlayerCmd_giveStartAmmo, 0 },
  { "givemaxammo", &PlayerCmd_giveMaxAmmo, 0 },
  { "getfractionstartammo", &PlayerCmd_getFractionStartAmmo, 0 },
  { "getfractionmaxammo", &PlayerCmd_getFractionMaxAmmo, 0 },
  { "setorigin", &PlayerCmd_setOrigin, 0 },
  { "getvelocity", &PlayerCmd_GetVelocity, 0 },
  { "setplayerangles", &PlayerCmd_setAngles, 0 },
  { "getplayerangles", &PlayerCmd_getAngles, 0 },
  { "usebuttonpressed", &PlayerCmd_useButtonPressed, 0 },
  { "attackbuttonpressed", &PlayerCmd_attackButtonPressed, 0 },
  { "adsbuttonpressed", &PlayerCmd_adsButtonPressed, 0 },
  { "meleebuttonpressed", &PlayerCmd_meleeButtonPressed, 0 },
  { "fragbuttonpressed", &PlayerCmd_fragButtonPressed, 0 },
  {
    "secondaryoffhandbuttonpressed",
    &PlayerCmd_secondaryOffhandButtonPressed,
    0
  },
  { "playerads", &PlayerCmd_playerADS, 0 },
  { "isonground", &PlayerCmd_isOnGround, 0 },
  { "campaigncanspawncompanion", &PlayerCmd_campaignCanSpawnCompanion, 0 },
  { "pingplayer", &PlayerCmd_pingPlayer, 0 },
  { "setviewmodel", &PlayerCmd_SetViewmodel, 0 },
  { "getviewmodel", &PlayerCmd_GetViewmodel, 0 },
  { "setoffhandsecondaryclass", &PlayerCmd_setOffhandSecondaryClass, 0 },
  { "getoffhandsecondaryclass", &PlayerCmd_getOffhandSecondaryClass, 0 },
  { "beginlocationselection", &PlayerCmd_BeginLocationSelection, 0 },
  { "endlocationselection", &PlayerCmd_EndLocationSelection, 0 },
  { "buttonpressed", &PlayerCmd_buttonPressed, 0 },
  { "sayall", &PlayerCmd_SayAll, 0 },
  { "sayteam", &PlayerCmd_SayTeam, 0 },
  { "showscoreboard", &PlayerCmd_showScoreboard, 0 },
  { "setspawnweapon", &PlayerCmd_setSpawnWeapon, 0 },
  { "dropitem", &PlayerCmd_dropItem, 0 },
  { "finishplayerdamage", &PlayerCmd_finishPlayerDamage, 0 },
  { "suicide", &PlayerCmd_Suicide, 0 },
  { "openmenu", &PlayerCmd_OpenMenu, 0 },
  { "openmenunomouse", &PlayerCmd_OpenMenuNoMouse, 0 },
  { "closemenu", &PlayerCmd_CloseMenu, 0 },
  { "closeingamemenu", &PlayerCmd_CloseInGameMenu, 0 },
  { "freezecontrols", &PlayerCmd_FreezeControls, 0 },
  { "disableweapons", &PlayerCmd_DisableWeapons, 0 },
  { "enableweapons", &PlayerCmd_EnableWeapons, 0 },
  { "setreverb", &PlayerCmd_SetReverb, 0 },
  { "deactivatereverb", &PlayerCmd_DeactivateReverb, 0 },
  { "setchannelvolumes", &PlayerCmd_SetChannelVolumes, 0 },
  { "deactivatechannelvolumes", &PlayerCmd_DeactivateChannelVolumes, 0 },
  { "setweaponammoclip", &PlayerCmd_SetWeaponAmmoClip, 0 },
  { "setweaponammostock", &PlayerCmd_SetWeaponAmmoStock, 0 },
  { "getweaponammoclip", &PlayerCmd_GetWeaponAmmoClip, 0 },
  { "getweaponammostock", &PlayerCmd_GetWeaponAmmoStock, 0 },
  { "anyammoforweaponmodes", &PlayerCmd_AnyAmmoForWeaponModes, 0 },
  { "iprintln", &iclientprintln, 0 },
  { "iprintlnbold", &iclientprintlnbold, 0 },
  { "spawn", &PlayerCmd_spawn, 0 },
  { "setentertime", &PlayerCmd_setEnterTime, 0 },
  { "cloneplayer", &PlayerCmd_ClonePlayer, 0 },
  { "setclientdvar", &PlayerCmd_SetClientDvar, 0 },
  { "setclientdvars", &PlayerCmd_SetClientDvars, 0 },
  { "playlocalsound", &ScrCmd_PlayLocalSound, 0 },
  { "stoplocalsound", &ScrCmd_StopLocalSound, 0 },
  { "istalking", &PlayerCmd_IsTalking, 0 },
  { "allowspectateteam", &PlayerCmd_AllowSpectateTeam, 0 },
  { "getguid", &PlayerCmd_GetGuid, 0 },
  { "getxuid", &PlayerCmd_GetXuid, 0 },
  { "allowads", &PlayerCmd_AllowADS, 0 },
  { "allowjump", &PlayerCmd_AllowJump, 0 },
  { "allowsprint", &PlayerCmd_AllowSprint, 0 },
  { "setspreadoverride", &PlayerCmd_SetSpreadOverride, 0 },
  { "resetspreadoverride", &PlayerCmd_ResetSpreadOverride, 0 },
  { "setactionslot", &PlayerCmd_SetActionSlot, 0 },
  { "getweaponslist", &PlayerCmd_GetWeaponsList, 0 },
  { "getweaponslistprimaries", &PlayerCmd_GetWeaponsListPrimaries, 0 },
  { "setperk", &PlayerCmd_SetPerk, 0 },
  { "hasperk", &PlayerCmd_HasPerk, 0 },
  { "clearperks", &PlayerCmd_ClearPerks, 0 },
  { "unsetperk", &PlayerCmd_UnsetPerk, 0 },
  { "updatescores", &PlayerCmd_UpdateScores, 0 },
  { "updatedmscores", &PlayerCmd_UpdateDMScores, 0 },
  { "setrank", &PlayerCmd_SetRank, 0 },
  { "botaction", &PlayerCmd_botaction, 0 },
  { "botbuttonoverride", &PlayerCmd_botaction, 0 },
  { "botstop", &PlayerCmd_botstop, 0 },
  { "botclearoverride", &PlayerCmd_botstop, 0 },
  { "botmovement", &PlayerCmd_botmovement, 0 },
  { "botmovementoverride", &PlayerCmd_botmovement, 0 },
  { "botmantleoverride", &PlayerCmd_botmantle, 0 },
  { "campaignbotmode", &PlayerCmd_campaignbotmode, 0 },
  { "campaignbotleader", &PlayerCmd_campaignbotleader, 0 },
  { "campaignbotcanmove", &PlayerCmd_campaignbotcanmove, 0 },
  { "campaignactorstate", &PlayerCmd_campaignactorstate, 0 },
  { "campaignpathfind", &PlayerCmd_campaignpathfind, 0 },
  { "campaigntriggerapproach", &PlayerCmd_campaigntriggerapproach, 0 },
  { "campaignparticipantavoidance", &PlayerCmd_campaignparticipantavoidance, 0 },
  { "campaignactoravoidance", &PlayerCmd_campaignactoravoidance, 0 },
  { "campaignenemy", &PlayerCmd_campaignenemy, 0 },
  { "ishost", &PlayerCmd_ishost, 0 },
  { "isbot", &PlayerCmd_isbot, 0 }
}; // idb

static const BuiltinMethodDef coopPlayerMethods[] =
{
    { "isthrowinggrenade", PlayerCmd_IsThrowingGrenade, 0 },
    { "isfiring", PlayerCmd_IsFiring, 0 },
    { "ismeleeing", PlayerCmd_IsMeleeing, 0 },
    { "enableinvulnerability", PlayerCmd_EnableInvulnerability, 0 },
    { "disableinvulnerability", PlayerCmd_DisableInvulnerability, 0 },
};

void(__cdecl *__cdecl Player_GetMethod(const char **pName))(scr_entref_t)
{
    uint32_t i; // [esp+18h] [ebp-4h]

    const bool iw3Campaign = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"));
    const bool t4Coop = DB_IsT4CoopSession();
#ifdef KISAK_UNIFIED_RUNTIME
    const bool iw4Campaign = DB_IsIW4CampaignSession();
    if (iw4Campaign && !I_stricmp(*pName, "setvelocity"))
        return IW3Campaign_SetVelocity;
    if (iw4Campaign && !I_stricmp(*pName, "visionsetnakedforplayer"))
        return IW4Campaign_VisionSetNakedForPlayer;
    if (iw4Campaign && !I_stricmp(*pName, "giveachievement"))
        return +[](scr_entref_t entref) {
            if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
            {
                Scr_ObjectError("giveAchievement requires a campaign player");
                return;
            }
            if (Scr_GetNumParam() != 1)
            {
                Scr_ParamError(0, "giveachievement [name]");
                return;
            }
            // The CoD4 PC server's matching GiveAchievement builtin also
            // consumes the authored name with its platform award call disabled.
            // Keep MW2 scripts' control flow compatible without claiming or
            // fabricating a platform achievement in JSG.
            (void)Scr_GetString(0);
        };
    if (iw4Campaign && !I_stricmp(*pName, "mountvehicle"))
        return +[](scr_entref_t entref) {
            if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
            {
                Scr_ObjectError("mountVehicle requires a campaign player");
                return;
            }
            gentity_s *vehicle = Scr_GetEntity(0);
            if (!vehicle || !vehicle->scr_vehicle)
            {
                Scr_ObjectError("mountVehicle requires a script vehicle");
                return;
            }
            LinkPlayerToVehicle(vehicle, &g_entities[entref.entnum]);
        };
    if (iw4Campaign && !I_stricmp(*pName, "dismountvehicle"))
        return +[](scr_entref_t entref) {
            if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
            {
                Scr_ObjectError("dismountVehicle requires a campaign player");
                return;
            }
            gentity_s *player = &g_entities[entref.entnum];
            if ((player->client->ps.pm_flags & PMF_VEHICLE_ATTACHED) == 0)
                return;
            if (!player->r.ownerNum.isDefined())
            {
                Scr_ObjectError("dismountVehicle player has no owning vehicle");
                return;
            }
            gentity_s *vehicle = player->r.ownerNum.ent();
            if (!vehicle || !vehicle->scr_vehicle)
            {
                Scr_ObjectError("dismountVehicle player is not linked to a script vehicle");
                return;
            }
            G_VehUnlinkPlayer(vehicle, player);
        };
    if (iw4Campaign && !I_stricmp(*pName, "getplayerviewheight"))
        return PlayerCmd_GetPlayerViewHeight;
    if (iw4Campaign && !I_stricmp(*pName, "getcurrentweaponclipammo"))
        return PlayerCmd_GetCurrentWeaponClipAmmo;
    if (iw4Campaign && !I_stricmp(*pName, "getplayerweaponmodel"))
        return IW4Campaign_GetPlayerWeaponModel;
    if (iw4Campaign && !I_stricmp(*pName, "getplayerknifemodel"))
        return IW4Campaign_GetPlayerKnifeModel;
    if (iw4Campaign && !I_stricmp(*pName, "getcurrentprimaryweapon"))
        return IW4Campaign_GetCurrentPrimaryWeapon;
    if (iw4Campaign && !I_stricmp(*pName, "setoffhandprimaryclass"))
        return IW4Campaign_SetOffhandPrimaryClass;
    if (iw4Campaign && !I_stricmp(*pName, "isusingturret"))
        return IW4Campaign_IsUsingTurret;
    if (iw4Campaign && !I_stricmp(*pName, "getweaponslistall"))
        return PlayerCmd_GetWeaponsList;
    if (iw4Campaign && !I_stricmp(*pName, "getweaponslistoffhands"))
        return PlayerCmd_GetWeaponsListOffhands;
    if (iw4Campaign && !I_stricmp(*pName, "setwatersheeting"))
        return IW4Campaign_SetWaterSheeting;
    if (iw4Campaign && !I_stricmp(*pName, "enabledeathshield"))
        return IW4Campaign_EnableDeathShield;
    if (iw4Campaign && !I_stricmp(*pName, "isdualwielding"))
        return IW4Campaign_IsDualWielding;
    if (iw4Campaign && !I_stricmp(*pName, "notifyonplayercommand"))
        return IW3Campaign_NotifyOnCommand;
    if (iw4Campaign && !strcmp(*pName, "setblurforplayer"))
        return Campaign_SetBlurForPlayer;
    if (iw4Campaign && (!strcmp(*pName, "playersetstreamorigin")
        || !strcmp(*pName, "playerclearstreamorigin")))
        return IW4Campaign_StreamOriginNoOp;
    if (iw4Campaign && !strcmp(*pName, "disableweaponswitch"))
        return IW4Campaign_DisableWeaponSwitch;
    if (iw4Campaign && !strcmp(*pName, "enableweaponswitch"))
        return IW4Campaign_EnableWeaponSwitch;
    // Native T5 script compilation may reference the player usability
    // methods. The shared player-use path already honors this flag.
    if ((iw4Campaign || T5NativeScript::compileDepth) && !strcmp(*pName, "disableusability"))
        return IW4Campaign_DisableUsability;
    if ((iw4Campaign || T5NativeScript::compileDepth) && !strcmp(*pName, "enableusability"))
        return IW4Campaign_EnableUsability;
#endif
    const bool humanActorSession = DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS);
    bool campaignEqSession = iw3Campaign;
#ifdef KISAK_UNIFIED_RUNTIME
    campaignEqSession = campaignEqSession || iw4Campaign;
    if (iw4Campaign && !I_stricmp(*pName, "getnormalizedmovement"))
        return Campaign_GetNormalizedMovement;
#endif
    if (campaignEqSession)
    {
        if (!I_stricmp(*pName, "seteq")) return IW3Campaign_SetEQ;
        if (!I_stricmp(*pName, "seteqbands")) return IW3Campaign_SetEQBands;
        if (!I_stricmp(*pName, "deactivateeq")) return IW3Campaign_DeactivateEQ;
        if (!I_stricmp(*pName, "seteqlerp")) return IW3Campaign_SetEQLerp;
    }
    if ((iw3Campaign || t4Coop || humanActorSession)
        && !strcmp(*pName, "getnormalizedmovement"))
        return Campaign_GetNormalizedMovement;
    if (iw3Campaign && !strcmp(*pName, "iw3campaignsetreviveusepriority"))
    {
        *pName = "iw3campaignsetreviveusepriority";
        return [](scr_entref_t ref)
        {
            if (ref.classnum || ref.entnum >= MAX_CLIENTS || !g_entities[ref.entnum].client)
            {
                Scr_ObjectError("iw3campaignsetreviveusepriority requires a campaign player");
                return;
            }
            IW3Campaign_SetReviveUsePriority(ref.entnum, Scr_GetInt(0) != 0);
        };
    }
    if (iw3Campaign && !strcmp(*pName, "iw3campaignreviveplayer"))
    {
        *pName = "iw3campaignreviveplayer";
        return IW3Campaign_RevivePlayer;
    }
    if (iw3Campaign || t4Coop || humanActorSession)
    {
        for (const auto &method : coopPlayerMethods)
        {
            if (!strcmp(*pName, method.actionString))
            {
                *pName = method.actionString;
                return method.actionFunc;
            }
        }
    }
    // MW2 SP exposes these script controls on player entities as well. The
    // handler uses the same player-state bit that the shared turret-use path
    // checks, so retain it for the IW4 campaign session without enabling the
    // other CoD4-only player methods below.
    bool turretDismountCampaign = iw3Campaign;
#ifdef KISAK_UNIFIED_RUNTIME
    turretDismountCampaign = turretDismountCampaign || iw4Campaign;
#endif
    if (turretDismountCampaign
        && (!strcmp(*pName, "disableturretdismount") || !strcmp(*pName, "enableturretdismount")))
    {
        const bool disable = !strcmp(*pName, "disableturretdismount");
        return disable
            ? +[](scr_entref_t entref) {
                if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
                {
                    Scr_ObjectError("disableTurretDismount requires a campaign player");
                    return;
                }
                g_entities[entref.entnum].client->ps.weapFlags |= 0x800u;
            }
            : +[](scr_entref_t entref) {
                if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
                {
                    Scr_ObjectError("enableTurretDismount requires a campaign player");
                    return;
                }
                g_entities[entref.entnum].client->ps.weapFlags &= ~0x800u;
            };
    }
    if (iw3Campaign)
    {
        if (!strcmp(*pName, "nightvisionforceoff"))
            return +[](scr_entref_t entref) {
                if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
                {
                    Scr_ObjectError("nightVisionForceOff requires a campaign player");
                    return;
                }
                g_entities[entref.entnum].client->ps.weapFlags &= ~0x40u;
            };
        if (!strcmp(*pName, "hideviewmodel")) return IW3Campaign_HideViewModel;
        if (!strcmp(*pName, "showviewmodel")) return IW3Campaign_ShowViewModel;
        if (!strcmp(*pName, "getcurrentweaponclipammo")) return PlayerCmd_GetCurrentWeaponClipAmmo;
        if (!strcmp(*pName, "getplayerviewheight")) return PlayerCmd_GetPlayerViewHeight;
        if (!strcmp(*pName, "allowmelee")) return IW3Campaign_AllowMelee;
        if (!strcmp(*pName, "allowstand")) return IW3Campaign_AllowStand;
        if (!strcmp(*pName, "allowcrouch")) return IW3Campaign_AllowCrouch;
        if (!strcmp(*pName, "allowprone")) return IW3Campaign_AllowProne;
        if (!strcmp(*pName, "allowlean")) return IW3Campaign_AllowLean;
        if (!strcmp(*pName, "setvelocity")) return IW3Campaign_SetVelocity;
        if (!strcmp(*pName, "forceviewmodelanimation")) return IW3Campaign_ForceViewmodelAnimation;
        if (!strcmp(*pName, "enablehealthshield")) return IW3Campaign_EnableHealthShield;
        if (!I_stricmp(*pName, "notifyoncommand")) return IW3Campaign_NotifyOnCommand;
        // This is an optional platform leaderboard extension. CoD4's SP
        // server sends `upscore`, but its client-side leaderboard callback is
        // disabled in this PC build; keep it explicit if arcade mode invokes it.
        if (!strcmp(*pName, "uploadscore") || !strcmp(*pName, "getcurrentarcadehighscore"))
            return T4_UnsupportedArcadeLeaderboard;
    }
    if (humanActorSession)
    {
        if (!I_stricmp(*pName, "allowmelee")) return IW3Campaign_AllowMelee;
        if (!I_stricmp(*pName, "allowstand")) return IW3Campaign_AllowStand;
        if (!I_stricmp(*pName, "allowcrouch")) return IW3Campaign_AllowCrouch;
        if (!I_stricmp(*pName, "allowprone")) return IW3Campaign_AllowProne;
        if (!I_stricmp(*pName, "enablehealthshield")) return IW3Campaign_EnableHealthShield;
        if (!I_stricmp(*pName, "notifyoncommand")) return IW3Campaign_NotifyOnCommand;
    }
    if (humanActorSession
        && (!strcmp(*pName, "uploadscore") || !strcmp(*pName, "getcurrentarcadehighscore")))
        return T4_UnsupportedArcadeLeaderboard;
    if (t4Coop)
    {
        if (!strcmp(*pName, "stopusingturret")) return T4_StopUsingTurret;
        if (!strcmp(*pName, "disableweaponcycling")) return T4_DisableWeaponCycling;
        if (!strcmp(*pName, "enableweaponcycling")) return T4_EnableWeaponCycling;
        if (!strcmp(*pName, "islookingat")) return T4_IsLookingAt;
        if (!strcmp(*pName, "startcameratween")) return T4_StartCameraTween;
        if (!strcmp(*pName, "getscoremultiplier")) return T4_GetScoreMultiplier;
        if (!strcmp(*pName, "setscoremultiplier")) return T4_SetScoreMultiplier;
        if (!strcmp(*pName, "getstat")) return T4_GetStat;
        if (!strcmp(*pName, "setstat")) return T4_SetStat;
        if (!strcmp(*pName, "setstatbit")) return T4_SetStatBit;
        if (!strcmp(*pName, "reviveplayer")) return T4_RevivePlayer;
        if (!strcmp(*pName, "startrevive")) return T4_StartRevive;
        if (!strcmp(*pName, "stoprevive")) return T4_StopRevive;
        if (!strcmp(*pName, "visionsetlaststand")) return T4_VisionSetLastStand;
        if (!strcmp(*pName, "showviewmodel")) return T4_ShowViewModel;
        if (!strcmp(*pName, "hideviewmodel")) return T4_HideViewModel;
        // T4's native enablehealthshield toggles invulnerableEnabled. The MP
        // player-state adapter maps that state to otherFlags bit 0, which
        // G_DamageClient already honors for T4 co-op and IW3 campaign players.
        if (!strcmp(*pName, "enablehealthshield")) return IW3Campaign_EnableHealthShield;
        // The retail T4 SP handler toggles a different pm_flags bit than
        // CoD4. This unified runtime uses its own replicated no-melee flag,
        // which PM_Weapon_CheckForMelee checks on both client prediction and
        // the authoritative server. Share that runtime-facing adapter so the
        // script method affects actual player input instead of only server UI.
        if (!strcmp(*pName, "allowmelee")) return IW3Campaign_AllowMelee;
        if (!strcmp(*pName, "allowcrouch")) return IW3Campaign_AllowCrouch;
        if (!strcmp(*pName, "allowprone")) return IW3Campaign_AllowProne;
        if (!strcmp(*pName, "allowstand")) return IW3Campaign_AllowStand;
        if (!strcmp(*pName, "allowlean")) return IW3Campaign_AllowLean;
        if (!strcmp(*pName, "setblur")) return T4_SetBlur;
        if (!strcmp(*pName, "setdoublevision")) return T4_SetDoubleVision;
        if (!strcmp(*pName, "giveachievement")) return T4_UnsupportedAchievement;
        if (!strcmp(*pName, "uploadscore") || !strcmp(*pName, "getcurrentarcadehighscore"))
            return T4_UnsupportedArcadeLeaderboard;
        // The common script library includes optional death-card mechanics.
        // Linking the symbol lets unrelated scripts compile; invoking it is
        // still an explicit script error until its real behavior is ported.
        if (!strcmp(*pName, "enableberserker") || !strcmp(*pName, "disableberserker")
            || !strcmp(*pName, "visionsetberserker")) return T4_UnsupportedBerserker;
    }

    for (i = 0; i < sizeof(methods) / sizeof(methods[0]); ++i)
    {
        if (!strcmp(*pName, methods[i].actionString))
        {
            *pName = methods[i].actionString;
            return methods[i].actionFunc;
        }
    }
    return 0;
}

void __cdecl IW4Campaign_NotifyOnCommandGlobal()
{
    if (!DB_IsIW4CampaignSession())
    {
        Scr_Error("NotifyOnCommand is only available to the IW4 campaign provider");
        return;
    }
    if (Scr_GetNumParam() != 2)
    {
        Scr_Error("USAGE: NotifyOnCommand( <notify>, <command> )");
        return;
    }
    Cmd_RegisterNotification(Scr_GetString(1), Scr_GetString(0));
}

