#include "sentient_fields.h"
#include "pathnode.h"
#include "script_instance_mp.h"
#include "actor_compat.h"
#include "actor_script_compat.h"
#include <universal/assertive.h>
#include <universal/q_shared.h>
#include <cstddef>
#include <script/scr_vm.h>
#include "sentient.h"
#include "../game_mp/g_spawn_mp.h"
#include <game_mp/g_public_mp.h>
#include <database/db_t4_oat_adapter.h>

#define SENTIENT_FIELD_OFFSET(member) static_cast<int>(offsetof(sentient_s, member))

const sentient_fields_s fields_2[20] =
{
  { "aiteam", SENTIENT_FIELD_OFFSET(eTeam), { 4 }, SF_INT, SentientScr_SetTeam, SentientScr_GetTeam },
  { "script_owner", SENTIENT_FIELD_OFFSET(scriptOwner), { 4 }, SF_ENTHANDLE, &SentientScr_ReadOnly, NULL },
  { "threatbias", SENTIENT_FIELD_OFFSET(iThreatBias), { 4 }, SF_INT, NULL, NULL },
  { "threatbiasgroup", SENTIENT_FIELD_OFFSET(iThreatBiasGroupIndex), { 4 }, SF_INT, &SentientScr_ReadOnly, NULL },
  { "attacker", SENTIENT_FIELD_OFFSET(lastAttacker), { 4 }, SF_ENTHANDLE, &SentientScr_SetAttacker, NULL },
  { "node", SENTIENT_FIELD_OFFSET(pClaimedNode), { 4 }, SF_PATHNODE, &SentientScr_ReadOnly, &SentientScr_GetPathNode },
  { "prevnode", SENTIENT_FIELD_OFFSET(pPrevClaimedNode), { 4 }, SF_PATHNODE, &SentientScr_ReadOnly, &SentientScr_GetPrevPathNode },
  { "enemy", SENTIENT_FIELD_OFFSET(targetEnt), { 4 }, SF_ENTHANDLE, &SentientScr_ReadOnly, NULL },
  { "scriptenemy", SENTIENT_FIELD_OFFSET(scriptTargetEnt), { 4 }, SF_ENTHANDLE, &SentientScr_ReadOnly, NULL },
  { "scriptenemytag", SENTIENT_FIELD_OFFSET(scriptTargetTag), { 2 }, SF_STRING, &SentientScr_ReadOnly, NULL },
  { "syncedmeleetarget", SENTIENT_FIELD_OFFSET(syncedMeleeEnt), { 4 }, SF_ENTHANDLE, NULL, NULL },
  { "ignoreme", SENTIENT_FIELD_OFFSET(bIgnoreMe), { 1 }, SF_BYTE, NULL, NULL },
  { "ignoreall", SENTIENT_FIELD_OFFSET(bIgnoreAll), { 1 }, SF_BYTE, NULL, NULL },
  { "ignoreforfriendlyfire", SENTIENT_FIELD_OFFSET(bIgnoreForFriendlyFire), { 1 }, SF_BYTE, NULL, NULL },
  { "maxvisibledist", SENTIENT_FIELD_OFFSET(maxVisibleDist), { 4 }, SF_FLOAT, NULL, NULL },
  { "attackeraccuracy", SENTIENT_FIELD_OFFSET(attackerAccuracy), { 4 }, SF_FLOAT, NULL, NULL },
  { "ignorerandombulletdamage", SENTIENT_FIELD_OFFSET(ignoreRandomBulletDamage), { 1 }, SF_BYTE, NULL, NULL },
  { "turretinvulnerability", SENTIENT_FIELD_OFFSET(turretInvulnerability), { 1 }, SF_BYTE, NULL, NULL },
  { "inmeleecharge", SENTIENT_FIELD_OFFSET(bInMeleeCharge), { 1 }, SF_BYTE, NULL, NULL },
  { NULL, 0, { 0 }, SF_INT, NULL, NULL }
};

#undef SENTIENT_FIELD_OFFSET


// Match BO1 GScr_GetGenericField(F_PATHNODE) and KisakCOD SP: an unset
// optional path-node field pushes no script value (and is therefore undefined).
void __cdecl SentientScr_GetPathNode(sentient_s *pSelf, const sentient_fields_s *pField)
{
    if (pSelf->pClaimedNode)
        Scr_AddPathnode(pSelf->pClaimedNode);
}

void __cdecl SentientScr_GetPrevPathNode(sentient_s *pSelf, const sentient_fields_s *pField)
{
    if (pSelf->pPrevClaimedNode)
        Scr_AddPathnode(pSelf->pPrevClaimedNode);
}

void __cdecl SentientScr_ReadOnly(sentient_s *pSelf, const sentient_fields_s *pField)
{
    const char *v2; // eax

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\sentient_fields.cpp", 67, 0, "%s", "pSelf") )
        __debugbreak();
    v2 = va("sentient property '%s' is read-only", pField->name);
    Scr_Error(v2, 0);
}

void __cdecl SentientScr_SetAttacker(sentient_s *pSelf, const sentient_fields_s *pField)
{
    if (!pSelf || !pField)
    {
        Scr_Error("sentient attacker assignment requires a valid sentient field", SCRIPTINSTANCE_SERVER);
        return;
    }
    if (!DB_IsT4CoopSession() && !DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        SentientScr_ReadOnly(pSelf, pField);
        return;
    }
    Scr_SetGenericField(reinterpret_cast<uint8_t *>(pSelf), F_ENTHANDLE, pField->ofs);
}

void __cdecl SentientScr_SetTeam(sentient_s *pSelf, const sentient_fields_s *pField)
{
    const char *v1; // eax
    const char *pszTeam; // [esp+0h] [ebp-4h]

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\sentient_fields.cpp", 79, 0, "%s", "pSelf") )
        __debugbreak();
    pszTeam = Scr_GetString(0, SCRIPTINSTANCE_SERVER);
    if ( I_stricmp(pszTeam, "axis") )
    {
        if ( I_stricmp(pszTeam, "allies") )
        {
            if ( I_stricmp(pszTeam, "spectator") )
            {
                if ( I_stricmp(pszTeam, "free") )
                {
                    v1 = va("unknown team '%s', should be axis, allies, or neutral\n", pszTeam);
                    Scr_Error(v1, 0);
                }
                else
                {
                    Sentient_SetTeam(pSelf, TEAM_FREE);
                }
            }
            else
            {
                Sentient_SetTeam(pSelf, TEAM_SPECTATOR);
            }
        }
        else
        {
            Sentient_SetTeam(pSelf, TEAM_ALLIES);
        }
    }
    else
    {
        Sentient_SetTeam(pSelf, TEAM_AXIS);
    }
}

void __cdecl SentientScr_GetTeam(sentient_s *pSelf, const sentient_fields_s *pField)
{
    if ( !pSelf
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\sentient_fields.cpp", 108, 0, "%s", "pSelf") )
    {
        __debugbreak();
    }
    if ( pSelf->eTeam >= (unsigned int)TEAM_NUM_TEAMS
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\sentient_fields.cpp",
                    110,
                    0,
                    "%s",
                    "pSelf->eTeam >= TEAM_FREE && pSelf->eTeam < TEAM_NUM_TEAMS") )
    {
        __debugbreak();
    }
    switch ( pSelf->eTeam )
    {
        case TEAM_FREE:
            Scr_AddString("free", SCRIPTINSTANCE_SERVER);
            break;
        case TEAM_AXIS:
            Scr_AddString("axis", SCRIPTINSTANCE_SERVER);
            break;
        case TEAM_ALLIES:
            Scr_AddString("allies", SCRIPTINSTANCE_SERVER);
            break;
        case TEAM_SPECTATOR:
            Scr_AddString("spectator", SCRIPTINSTANCE_SERVER);
            break;
        default:
            if ( !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\game\\sentient_fields.cpp",
                            139,
                            0,
                            "SentientScr_GetTeam: default case (shouldn't happen") )
                __debugbreak();
            break;
    }
}

void __cdecl GScr_AddFieldsForSentient()
{
    const sentient_fields_s *f; // [esp+4h] [ebp-4h]

    for ( f = fields_2; f->name; ++f )
    {
        if ( ((f - fields_2) & 0xC000) != 0
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\sentient_fields.cpp",
                        158,
                        0,
                        "%s",
                        "!((f - fields) & ENTFIELD_MASK)") )
        {
            __debugbreak();
        }
        if ( f - fields_2 != (unsigned __int16)(f - fields_2)
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\sentient_fields.cpp",
                        159,
                        0,
                        "%s",
                        "(f - fields) == (unsigned short)( f - fields )") )
        {
            __debugbreak();
        }
        Scr_AddClassField(0, (char *)f->name, (unsigned __int16)(f - fields_2) | 0x4000, SCRIPTINSTANCE_SERVER);
    }
}

void __cdecl Scr_SetSentientField(sentient_s *sentient, unsigned int offset)
{
    const sentient_fields_s *f; // [esp+0h] [ebp-4h]

    if ( !sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\sentient_fields.cpp", 175, 0, "%s", "sentient") )
    {
        __debugbreak();
    }
    if ( offset >= 0x13
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\sentient_fields.cpp",
                    176,
                    0,
                    "%s",
                    "(unsigned)offset < ARRAY_COUNT( fields ) - 1") )
    {
        __debugbreak();
    }
    f = &fields_2[offset];
    if ( f->setter )
        f->setter(sentient, f);
    else
        if (f->type == SF_BYTE) { *(uint8_t *)((uint8_t *)sentient + f->ofs) = (uint8_t)Scr_GetInt(0); } else Scr_SetGenericField((uint8_t *)sentient, (fieldtype_t)(f->type == SF_FLOAT ? F_FLOAT : f->type == SF_LSTRING ? F_LSTRING : f->type == SF_STRING ? F_STRING : f->type == SF_VECTOR ? F_VECTOR : f->type == SF_ENTITY ? F_ENTITY : f->type == SF_ENTHANDLE ? F_ENTHANDLE : F_INT), f->ofs);
}

void __cdecl Scr_GetSentientField(sentient_s *sentient, unsigned int offset)
{
    const sentient_fields_s *f; // [esp+0h] [ebp-4h]

    if ( !sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\sentient_fields.cpp", 199, 0, "%s", "sentient") )
    {
        __debugbreak();
    }
    if ( offset >= 0x13
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\sentient_fields.cpp",
                    200,
                    0,
                    "%s",
                    "(unsigned)offset < ARRAY_COUNT( fields ) - 1") )
    {
        __debugbreak();
    }
    f = &fields_2[offset];
    if ( f->getter )
        f->getter(sentient, f);
    else
        if (f->type == SF_BYTE) Scr_AddInt(*(uint8_t *)((uint8_t *)sentient + f->ofs)); else Scr_GetGenericField((uint8_t *)sentient, (fieldtype_t)(f->type == SF_FLOAT ? F_FLOAT : f->type == SF_LSTRING ? F_LSTRING : f->type == SF_STRING ? F_STRING : f->type == SF_VECTOR ? F_VECTOR : f->type == SF_ENTITY ? F_ENTITY : f->type == SF_ENTHANDLE ? F_ENTHANDLE : F_INT), f->ofs);
}

