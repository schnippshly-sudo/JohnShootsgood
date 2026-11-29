#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include "g_public_mp.h"
#include <game/g_vehicle_path.h>

#include <game_mp/g_utils_mp.h>
#include <game_mp/iw3_campaign_coop.h>
#include <universal/com_files.h>

#include <script/scr_const.h>
#include <script/scr_vm.h>
#include <script/scr_stringlist.h>
#include <script/scr_variable.h>

#include <server/sv_game.h>
#include <server/sv_world.h>
#include <database/db_t4_oat_adapter.h>
#include <game/pathnode.h>
#include <game/sentient.h>
#if defined(KISAK_T4_ACTOR_RUNTIME)
#include <game_mp/actor_runtime/game/actor_fields.h>
#include <game_mp/actor_runtime/game/actor_grenade_campaign.h>
#include <game_mp/actor_runtime/game_mp/actor_mp.h>
#include <game_mp/actor_runtime/game/pathnode.h>
#include <game_mp/actor_runtime/game/sentient_fields.h>
#endif
#if defined(KISAK_UNIFIED_RUNTIME)
#include <game_mp/t4_path_data.h>
#endif

#include <array>
#include <algorithm>
#include <cctype>
#include <string>
#include <unordered_map>
#include <vector>

int32_t __cdecl G_LevelSpawnString(const char *key, const char *defaultString, const char **out)
{
    return G_SpawnString(&level.spawnVar, key, defaultString, out);
}

int32_t __cdecl G_SpawnFloat(const char *key, const char *defaultString, float *out)
{
    int32_t present; // [esp+0h] [ebp-8h]
    const char *s; // [esp+4h] [ebp-4h] BYREF

    present = G_LevelSpawnString(key, defaultString, &s);
    *out = atof(s);
    return present;
}

int32_t __cdecl G_SpawnInt(const char *key, const char *defaultString, int32_t *out)
{
    int32_t present; // [esp+0h] [ebp-8h]
    const char *s; // [esp+4h] [ebp-4h] BYREF

    present = G_LevelSpawnString(key, defaultString, &s);
    *out = atoi(s);
    return present;
}

void __cdecl Scr_ReadOnlyField(gentity_s *ent, int32_t i)
{
    Scr_Error("Tried to set a read only entity field");
}

const SpawnFuncEntry s_bspOrDynamicSpawns[6] =
{
  { "info_notnull", &SP_info_notnull },
  { "info_notnull_big", &SP_info_notnull },
  { "trigger_radius", &SP_trigger_radius },
  { "script_model", &SP_script_model },
  { "script_origin", &SP_script_origin },
  { "script_vehicle_collmap", &G_VehCollmapSpawner }
}; // idb
const SpawnFuncEntry s_bspOnlySpawns[16] =
{
  { "trigger_use", &trigger_use },
  { "trigger_use_touch", &trigger_use },
  { "trigger_multiple", &SP_trigger_multiple },
  { "trigger_disk", &SP_trigger_disk },
  { "trigger_hurt", &SP_trigger_hurt },
  { "trigger_once", &SP_trigger_once },
  { "trigger_damage", &SP_trigger_damage },
  { "trigger_lookat", &SP_trigger_lookat },
  { "light", &SP_light },
  { "misc_mg42", &SP_turret },
  { "misc_turret", &SP_turret },
  { "script_brushmodel", &SP_script_brushmodel },
  { "info_volume", &SP_info_volume },
  { "script_struct", &G_FreeEntity },
  { "script_vehicle_mp", &G_VehSpawner },
  { "info_grenade_hint", &SP_info_grenade_hint }
}; // idb

int32_t __cdecl G_CallSpawnEntity(gentity_s *ent)
{
    const gitem_s *item; // [esp+0h] [ebp-Ch]
    void(__cdecl * spawnFunc)(gentity_s *); // [esp+4h] [ebp-8h]
    const char *classname; // [esp+8h] [ebp-4h]

    iassert(!level.spawnVar.spawnVarsValid);

    if (!ent->classname)
    {
        Com_Printf(CON_CHANNEL_SERVER, "G_CallSpawnEntity: NULL classname\n");
        return 0;
    }

    classname = SL_ConvertToString(ent->classname);
    item = G_GetItemForClassname(classname, 0);
    if (item)
    {
        G_SpawnItem(ent, item);
        return 1;
    }

    spawnFunc = G_FindSpawnFunc(classname, s_bspOrDynamicSpawns, ARRAY_COUNT(s_bspOrDynamicSpawns));

    if (!spawnFunc)
    {
        Com_Printf(CON_CHANNEL_SERVER, "%s cannot be spawned dynamically\n", classname);
        return 0;
    }

    iassert(spawnFunc != G_FreeEntity);

    spawnFunc(ent);

    iassert(ent->r.inuse);

    return 1;

}

const gitem_s *__cdecl G_GetItemForClassname(const char *classname, uint8_t model)
{
    int32_t weapIndex; // [esp+0h] [ebp-8h]

    if (strncmp(classname, "weapon_", 7u))
        return 0;
    weapIndex = G_GetWeaponIndexForName(classname + 7);
    if (!weapIndex)
        return 0;
    BG_GetWeaponDef(weapIndex);
    return BG_FindItemForWeapon(weapIndex, model);
}

void(__cdecl *__cdecl G_FindSpawnFunc(
    const char *classname,
    const SpawnFuncEntry *spawnFuncArray,
    int32_t spawnFuncCount))(gentity_s *)
{
    int32_t spawnFuncIter; // [esp+14h] [ebp-4h]

    for (spawnFuncIter = 0; spawnFuncIter < spawnFuncCount; ++spawnFuncIter)
    {
        if (!strcmp(classname, spawnFuncArray[spawnFuncIter].classname))
            return spawnFuncArray[spawnFuncIter].callback;
    }
    return 0;
}

struct ent_field_t // sizeof=0x10
{                                       // ...
    const char *name;
    int32_t ofs;
    fieldtype_t type;
    void(__cdecl *callback)(gentity_s *, int);
};

const ent_field_t fields_1[14] =
{
  { "classname", 368, F_STRING, &Scr_ReadOnlyField },
  { "origin", 316, F_VECTOR, &Scr_SetOrigin },
  { "model", 360, F_MODEL, &Scr_ReadOnlyField },
  { "spawnflags", 380, F_INT, &Scr_ReadOnlyField },
  { "target", 370, F_STRING, NULL },
  { "targetname", 372, F_STRING, NULL },
  { "count", 428, F_INT, NULL },
  { "health", 416, F_INT, &Scr_SetHealth },
  { "dmg", 424, F_INT, NULL },
  { "angles", 328, F_VECTOR, &Scr_SetAngles },
  { "maxhealth", offsetof(gentity_s, maxHealth), F_INT, NULL },
  { "anglelerprate", offsetof(gentity_s, angleLerpRate), F_FLOAT, NULL },
  { "activator", offsetof(gentity_s, activator), F_ENTITY, &Scr_ReadOnlyField },
  { NULL, 0, F_INT, NULL }
}; // idb

namespace
{
    bool G_EntityStringFieldMatches(const uint16_t value, const uint16_t requestedValue)
    {
        if (value == requestedValue)
            return true;
        if (!DB_IsIW3CampaignSession() || !value || !requestedValue)
            return false;

        // CoD4 campaign and WaW co-op parse map fields into the MP host's
        // string table, while script literals are read from the VM's
        // canonical string table. Compare their text after the fast ID test
        // so authored targetname/classname/target lookups work across those
        // scopes without changing ordinary MP lookup behavior.
        const char *fieldText = SL_ConvertToString(value);
        const char *queryText = SL_ConvertToString(requestedValue);
        return fieldText && queryText && !strcmp(fieldText, queryText);
    }

    struct T4PathnodeScriptField
    {
        std::string name;
        std::string value;
    };

    struct T4PathnodeSpawnFields
    {
        uint32_t pathNodeIndex = 0;
        std::vector<T4PathnodeScriptField> fields;
    };

    std::vector<T4PathnodeSpawnFields> s_t4PathnodeSpawnFields;
    uint32_t s_actorPathnodeEntityCount = 0;

    void T4Coop_CapturePathnodeSpawnFields(const SpawnVar &spawnVar)
    {
        T4PathnodeSpawnFields record{};
        record.pathNodeIndex = s_actorPathnodeEntityCount++;
        record.fields.reserve(static_cast<size_t>(spawnVar.numSpawnVars));
        for (int i = 0; i < spawnVar.numSpawnVars; ++i)
        {
            const char *name = spawnVar.spawnVars[i][0];
            const char *value = spawnVar.spawnVars[i][1];
            if (name && value)
                record.fields.push_back({ name, value });
        }
        s_t4PathnodeSpawnFields.push_back(std::move(record));
    }

    // SP reserves this range for sentient fields. The team is gameplay state,
    // not the MP client's session team or an arbitrary script string.
    constexpr uint32_t T4_COOP_SENTIENT_TEAM_FIELD = 0x4000;

    const char *G_SentientTeamNameForScript(const gentity_s *ent)
    {
        if (!ent->sentient)
            return nullptr;
        switch (static_cast<int>(ent->sentient->eTeam))
        {
        case 1: return "axis";
        case 2: return "allies";
        case 3: return "neutral";
        case 4: return "dead";
        default: return nullptr;
        }
    }

    struct EntityScriptFields
    {
        std::string scriptLinkname;
        std::string scriptNoteworthy;
        std::unordered_map<std::string, std::string> customFields;
    };

#if defined(KISAK_T4_ACTOR_RUNTIME)
void __cdecl T4Actor_DuplicateEntityFieldsImpl(gentity_s *dest, const gentity_s *source)
{
    iassert(dest);
    iassert(source);
    for (const ent_field_t *field = fields_1; field->name; ++field)
    {
        iassert(field->ofs >= 0 && static_cast<size_t>(field->ofs) < sizeof(gentity_s));
        unsigned char *to = reinterpret_cast<unsigned char *>(dest) + field->ofs;
        const unsigned char *from = reinterpret_cast<const unsigned char *>(source) + field->ofs;
        switch (field->type)
        {
        case F_INT:
            *reinterpret_cast<int32_t *>(to) = *reinterpret_cast<const int32_t *>(from);
            break;
        case F_MODEL:
            *reinterpret_cast<uint16_t *>(to) = *reinterpret_cast<const uint16_t *>(from);
            break;
        case F_FLOAT:
            *reinterpret_cast<float *>(to) = *reinterpret_cast<const float *>(from);
            break;
        case F_STRING:
            Scr_SetString(reinterpret_cast<uint16_t *>(to), *reinterpret_cast<const uint16_t *>(from));
            break;
        case F_VECTOR:
            Vec3Copy(reinterpret_cast<const float *>(from), reinterpret_cast<float *>(to));
            break;
        default:
            break;
        }
    }
}

void __cdecl T4Actor_DuplicateScriptFieldsImpl(gentity_s *dest, const gentity_s *source)
{
    iassert(dest && source);
    iassert(dest->s.number == dest - g_entities);
    iassert(source->s.number == source - g_entities);
    Scr_CopyEntityNum(source->s.number, dest->s.number, CLASS_NUM_ENTITY);
}
#endif

    std::array<EntityScriptFields, MAX_GENTITIES> s_entityScriptFields;
    std::vector<std::string> s_customEntityScriptFieldNames;
    std::unordered_map<std::string, uint32_t> s_t4CoopCustomScriptFieldOffsets;

    void T4Coop_DuplicateEntityScriptFieldStorage(const uint32_t destEntnum, const uint32_t sourceEntnum)
    {
        if (destEntnum >= s_entityScriptFields.size()
            || sourceEntnum >= s_entityScriptFields.size())
            return;

        // Script-visible campaign metadata such as script_noteworthy and
        // script_friendname lives beside, not inside, the VM entity object.
        // Dynamic actor spawns must inherit it along with Scr_CopyEntityNum;
        // otherwise isHero() misses Griggs and never starts his bullet shield.
        s_entityScriptFields[destEntnum] = s_entityScriptFields[sourceEntnum];
    }

    std::string T4Coop_NormalizeEntityFieldName(const char *fieldName)
    {
        std::string normalized = fieldName ? fieldName : "";
        std::transform(normalized.begin(), normalized.end(), normalized.begin(),
            [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return normalized;
    }

    std::string *T4Coop_GetEntityScriptFieldStorage(const uint32_t entnum, const uint32_t fieldOffset)
    {
        if (entnum >= s_entityScriptFields.size())
            return nullptr;
        switch (fieldOffset)
        {
        case GAME_ENTITY_SCRIPT_FIELD_SCRIPT_LINKNAME:
            return &s_entityScriptFields[entnum].scriptLinkname;
        case GAME_ENTITY_SCRIPT_FIELD_SCRIPT_NOTE_WORTHY:
            return &s_entityScriptFields[entnum].scriptNoteworthy;
        default:
            return nullptr;
        }
    }
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
// The implementation needs this translation unit's private T4 field table,
// while the actor spawner needs the engine's externally linked MP entrypoints.
void __cdecl G_DuplicateEntityFields(gentity_s *dest, const gentity_s *source)
{
    T4Actor_DuplicateEntityFieldsImpl(dest, source);
}

void __cdecl G_DuplicateScriptFields(gentity_s *dest, const gentity_s *source)
{
    T4Actor_DuplicateScriptFieldsImpl(dest, source);
    T4Coop_DuplicateEntityScriptFieldStorage(dest->s.number, source->s.number);
}
#endif

void G_T4Coop_ApplyPathnodeScriptFields()
{
#if defined(KISAK_T4_ACTOR_RUNTIME) && defined(KISAK_UNIFIED_RUNTIME)
    Com_Printf(CON_CHANNEL_SERVER,
        "T4 pathnode script metadata handoff entered: session=%d captured=%u.\n",
        DB_IsT4CoopSession() ? 1 : 0, s_actorPathnodeEntityCount);
    if (!DB_IsT4CoopSession())
        return;

    PathData *path = T4Path_Get();
    if (!path || !path->nodes)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER,
            "T4 pathnode script metadata was not applied: the live WaW path graph is unavailable.\n");
        return;
    }

    if (s_actorPathnodeEntityCount != path->nodeCount)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER,
            "T4 pathnode script metadata count mismatch: map entities %u, live path nodes %u.\n",
            s_actorPathnodeEntityCount, path->nodeCount);
    }

    uint32_t appliedFieldCount = 0;
    uint32_t appliedColorFieldCount = 0;
    uint32_t colorKeyRecords = 0;
    for (const T4PathnodeSpawnFields &record : s_t4PathnodeSpawnFields)
    {
        if (record.pathNodeIndex >= path->nodeCount)
            continue;
        pathnode_t *node = &path->nodes[record.pathNodeIndex];
        for (const T4PathnodeScriptField &field : record.fields)
        {
            if (!_stricmp(field.name.c_str(), "script_color_allies")
                || !_stricmp(field.name.c_str(), "script_color_axis"))
            {
                ++appliedColorFieldCount;
                ++colorKeyRecords;
                if (colorKeyRecords <= 8)
                    Com_Printf(CON_CHANNEL_SERVER,
                        "T4 pathnode color source: node %u %s='%s'.\n",
                        record.pathNodeIndex, field.name.c_str(), field.value.c_str());
            }
            G_ParsePathnodeScriptField(field.name.c_str(), const_cast<char *>(field.value.c_str()), node);
            ++appliedFieldCount;
        }
    }

    Com_Printf(CON_CHANNEL_SERVER,
        "T4 co-op pathnode script metadata: applied %u fields (%u AI color fields) to %u/%u retail nodes after script compilation.\n",
        appliedFieldCount, appliedColorFieldCount,
        static_cast<uint32_t>(s_t4PathnodeSpawnFields.size()), path->nodeCount);
#endif
}

void G_SetEntityScriptField(const uint32_t entnum, const uint32_t fieldOffset, const char *value)
{
    std::string *storage = T4Coop_GetEntityScriptFieldStorage(entnum, fieldOffset);
    if (!storage)
        return;
    if (value)
        *storage = value;
    else
        storage->clear();
}

const char *G_GetEntityScriptField(const uint32_t entnum, const uint32_t fieldOffset)
{
    const std::string *storage = T4Coop_GetEntityScriptFieldStorage(entnum, fieldOffset);
    return storage && !storage->empty() ? storage->c_str() : nullptr;
}

void G_ClearEntityScriptFields()
{
    for (EntityScriptFields &fields : s_entityScriptFields)
    {
        fields.scriptLinkname.clear();
        fields.scriptNoteworthy.clear();
        fields.customFields.clear();
    }
    s_customEntityScriptFieldNames.clear();
    s_t4CoopCustomScriptFieldOffsets.clear();
}

void G_SetEntityCustomScriptField(const uint32_t entnum, const char *fieldName, const char *value)
{
    if (entnum >= s_entityScriptFields.size() || !fieldName || !*fieldName)
        return;

    std::string normalized = T4Coop_NormalizeEntityFieldName(fieldName);
    if (normalized == "zombie_weapon_upgrade")
        Com_Printf(CON_CHANNEL_SERVER, "T4 field capture: entity %u zombie_weapon_upgrade='%s'\n", entnum, value ? value : "<null>");
    auto field = s_t4CoopCustomScriptFieldOffsets.find(normalized);
    if (field == s_t4CoopCustomScriptFieldOffsets.end())
    {
        const uint32_t offset = GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN + static_cast<uint32_t>(s_customEntityScriptFieldNames.size());
        if (offset >= 0x4000)
            Com_Error(ERR_DROP, "Too many WaW custom entity fields for the co-op script field table");
        s_customEntityScriptFieldNames.push_back(normalized);
        field = s_t4CoopCustomScriptFieldOffsets.emplace(normalized, offset).first;
    }

    if (value)
        s_entityScriptFields[entnum].customFields[normalized] = value;
    else
        s_entityScriptFields[entnum].customFields.erase(normalized);
}

void G_SetEntityCustomScriptFieldByOffset(const uint32_t entnum, const uint32_t fieldOffset, const char *value)
{
    if (fieldOffset < GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN)
        return;
    const uint32_t fieldIndex = fieldOffset - GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN;
    if (fieldIndex >= s_customEntityScriptFieldNames.size())
        return;
    G_SetEntityCustomScriptField(entnum, s_customEntityScriptFieldNames[fieldIndex].c_str(), value);
}

const char *G_GetEntityCustomScriptField(const uint32_t entnum, const uint32_t fieldOffset)
{
    if (entnum >= s_entityScriptFields.size() || fieldOffset < GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN)
        return nullptr;
    const uint32_t fieldIndex = fieldOffset - GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN;
    if (fieldIndex >= s_customEntityScriptFieldNames.size())
        return nullptr;
    const auto &fields = s_entityScriptFields[entnum].customFields;
    const auto value = fields.find(s_customEntityScriptFieldNames[fieldIndex]);
    return value == fields.end() ? nullptr : value->second.c_str();
}

const char *G_GetEntityCustomScriptFieldByName(const uint32_t entnum, const char *fieldName)
{
    if (!fieldName)
        return nullptr;
    const std::string normalized = T4Coop_NormalizeEntityFieldName(fieldName);
    const auto field = s_t4CoopCustomScriptFieldOffsets.find(normalized);
    if (field == s_t4CoopCustomScriptFieldOffsets.end())
        return nullptr;
    return G_GetEntityCustomScriptField(entnum, field->second);
}

void G_AddEntityCustomScriptFields()
{
    // Register after the entity lump has been parsed: the T4 session and its
    // script_noteworthy values are not available during the initial CoD4 VM
    // field setup pass.
    if (!DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        // IW3 campaign sessions register these reserved fields during script
        // post-load. T4 co-op adds them here because it does not use that path.
        Scr_AddClassField(CLASS_NUM_ENTITY, const_cast<char *>("script_linkname"), GAME_ENTITY_SCRIPT_FIELD_SCRIPT_LINKNAME);
        Scr_AddClassField(CLASS_NUM_ENTITY, const_cast<char *>("script_noteworthy"), GAME_ENTITY_SCRIPT_FIELD_SCRIPT_NOTE_WORTHY);
    }
    for (uint32_t i = 0; i < s_customEntityScriptFieldNames.size(); ++i)
    {
        std::string &name = s_customEntityScriptFieldNames[i];
        Scr_AddClassField(CLASS_NUM_ENTITY, const_cast<char *>(name.c_str()), GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN + i);
    }
}

void G_ClearEntityCustomScriptFields(const uint32_t entnum)
{
    if (entnum < s_entityScriptFields.size())
        s_entityScriptFields[entnum].customFields.clear();
}

void __cdecl GScr_AddFieldsForEntity()
{
    const ent_field_t *f; // [esp+0h] [ebp-4h]

    for (f = fields_1; f->name; ++f)
    {
        if (((f - fields_1) & 0xC000) != 0)
            MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 531, 0, "%s", "((f - fields) & ENTFIELD_MASK) == ENTFIELD_ENTITY");
        if (f - fields_1 != (uint16_t)(f - fields_1))
            MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 532, 0, "%s", "(f - fields) == (unsigned short)( f - fields )");
        Scr_AddClassField(CLASS_NUM_ENTITY, (char *)f->name, (uint16_t)(f - fields_1));
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        // Match the SP entity-field encoding for SP-derived co-op actors.
        // Actor and sentient fields occupy 0x8000 and 0x4000 respectively;
        // custom WaW entity fields stay below those reserved namespaces.
        GScr_AddFieldsForActor();
        if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
            GScr_AddFieldsForSentient();
        // CoD4 SP's animscripts and sentient AI use a string-valued `team`
        // entity field. Register it for campaign actors and players in the
        // same reserved sentient slot used by WaW co-op.
        Scr_AddClassField(CLASS_NUM_ENTITY, const_cast<char *>("team"), T4_COOP_SENTIENT_TEAM_FIELD);
    }
#endif
    GScr_AddFieldsForClient();
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        // MP client fields are registered after actor fields and share the
        // entity class map. Restore the actor-owned maxhealth route so a
        // campaign actor does not resolve its value through a null client.
        GScr_ReAddActorMaxHealthField();
    }
#endif
}

void __cdecl GScr_AddFieldsForRadiant()
{
	if (DB_IsT4CoopSession())
	{
		std::string keyDefinitions, source;
		if (!DB_T4OatReadRawFile("radiant/keys.txt", keyDefinitions, source))
			Com_Error(ERR_DROP, "WaW co-op fastfiles do not provide radiant/keys.txt");
		Com_Printf(CON_CHANNEL_SERVER, "T4 Radiant field definitions: %zu bytes from %s\n",
			keyDefinitions.size(), source.c_str());
		Scr_AddFieldsFromSource("radiant/keys.txt", keyDefinitions.c_str());
		return;
	}
    Scr_AddFields("radiant", "txt");
}

void __cdecl Scr_SetGenericField(uint8_t *b, fieldtype_t type, int32_t ofs)
{
    VariableUnion v3; // eax
    float vec[3]; // [esp+4h] [ebp-Ch] BYREF
    EntHandle *pEnt;

    switch (type)
    {
    case F_INT:
        *(int *)&b[ofs] = Scr_GetInt(0);
        break;
    case F_FLOAT:
        *(float *)&b[ofs] = Scr_GetFloat(0);
        break;
    case F_STRING:
        v3.intValue = Scr_GetConstStringIncludeNull(0);
        Scr_SetString((uint16_t *)&b[ofs], v3.stringValue);
        break;
    case F_VECTOR:
        Scr_GetVector(0, vec);
        *(float *)&b[ofs] = vec[0];
        *(float *)&b[ofs + 4] = vec[1];
        *(float *)&b[ofs + 8] = vec[2];
        break;
    case F_ENTITY:
        *(gentity_s **)&b[ofs] = Scr_GetEntityAllowNull(0);
        break;
    case F_ENTHANDLE:
        pEnt = (EntHandle *)&b[ofs];
        pEnt->setEnt(Scr_GetEntityAllowNull(0));
        break;
    case F_VECTORHACK:
        Scr_GetVector(0, vec);
        *(float *)&b[ofs] = vec[1];
        break;
    default:
        return;
    }
}

int32_t __cdecl Scr_SetObjectField(uint32_t classnum, uint32_t entnum, uint32_t offset)
{
    const char *v4; // eax

    if (classnum == CLASS_NUM_ENTITY)
        return Scr_SetEntityField(entnum, offset);
    if (classnum == CLASS_NUM_PATHNODE && DB_IsT4CoopSession())
    {
        if (offset != 5)
            Scr_Error("unknown WaW pathnode field");
        else
            Scr_Error("WaW pathnode origin is read-only");
        return 1;
    }
    if (classnum == CLASS_NUM_HUDELEM)
    {
        Scr_SetHudElemField(entnum, offset);
    }
    else if (!alwaysfails)
    {
        v4 = va("bad class num %u", classnum);
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 646, 0, v4);
    }
    return 1;
}

int32_t __cdecl Scr_SetEntityField(uint32_t entnum, uint32_t offset)
{
    const ent_field_t *f; // [esp+0h] [ebp-8h]
    gentity_s *ent; // [esp+4h] [ebp-4h]

    if (entnum >= MAX_GENTITIES)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 561, 0, "%s", "(unsigned)entnum < MAX_GENTITIES");
    ent = &g_entities[entnum];
    if (!ent->r.inuse)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 564, 0, "%s\n\t(ent->s.number) = %i", "(ent->r.inuse)", ent->s.number);
    if ((DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && offset == T4_COOP_SENTIENT_TEAM_FIELD)
    {
        if (!ent->sentient)
            return 0;
        const char *team = Scr_GetString(0);
        if (!I_stricmp(team, "axis"))
            ent->sentient->eTeam = TEAM_AXIS;
        else if (!I_stricmp(team, "allies"))
            ent->sentient->eTeam = TEAM_ALLIES;
        else if (!I_stricmp(team, "neutral"))
            ent->sentient->eTeam = static_cast<team_t>(3);
        else
            Scr_Error(va("unknown team '%s', should be axis, allies, or neutral", team));
        return 1;
    }
    if ((DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && (offset == GAME_ENTITY_SCRIPT_FIELD_SCRIPT_LINKNAME || offset == GAME_ENTITY_SCRIPT_FIELD_SCRIPT_NOTE_WORTHY))
    {
        const uint32_t stringId = Scr_GetConstStringIncludeNull(0);
        G_SetEntityScriptField(entnum, offset, stringId ? SL_ConvertToString(stringId) : nullptr);
        return 1;
    }
    // Client script fields use the 0xC000 offset range. Keep those out of the
    // WaW map-authored custom-entity field range so aliases such as playername
    // still reach Scr_SetClientField/Scr_GetClientField below.
    if ((DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && offset >= GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN && offset < 0x4000)
    {
        const uint32_t stringId = Scr_GetConstStringIncludeNull(0);
        G_SetEntityCustomScriptFieldByOffset(entnum, offset, stringId ? SL_ConvertToString(stringId) : nullptr);
        return 1;
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        switch (offset & 0xC000)
        {
        case 0x8000:
            if (ent->actor)
            {
                Scr_SetActorField(ent->actor, offset & 0xFFFF3FFF);
                return 1;
            }
            return Scr_SetActorEntityFieldFallback(ent, offset & 0xFFFF3FFF);
        case 0x4000:
            if (!ent->sentient)
                return 0;
            Scr_SetSentientField(ent->sentient, offset & 0xFFFF3FFF);
            return 1;
        }
    }
#endif
    if ((offset & 0xC000) == 0xC000)
    {
        if (ent->client)
        {
            Scr_SetClientField(ent->client, offset & 0xFFFF3FFF);
            return 1;
        }
        else
        {
            return 0;
        }
    }
    else
    {
        if (offset >= 0xA)
            MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 576, 0, "%s", "(unsigned)offset < ARRAY_COUNT( fields ) - 1");
        f = &fields_1[offset];
        if (f->callback)
            f->callback(ent, offset);
        else
            Scr_SetGenericField((uint8_t *)ent, f->type, f->ofs);
        return 1;
    }
}

void __cdecl Scr_GetEntityField(uint32_t entnum, uint32_t offset)
{
    gentity_s *ent; // [esp+4h] [ebp-4h]

    if (entnum >= MAX_GENTITIES)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 664, 0, "%s", "(unsigned)entnum < MAX_GENTITIES");
    ent = &g_entities[entnum];
    if (!ent->r.inuse)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 667, 0, "%s\n\t(ent->s.number) = %i", "(ent->r.inuse)", ent->s.number);
    if ((DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && offset == T4_COOP_SENTIENT_TEAM_FIELD)
    {
        if (ent->sentient)
        {
            const char *team = G_SentientTeamNameForScript(ent);
            if (!team)
                Scr_Error("invalid sentient team");
            else
                Scr_AddString(team);
        }
        return;
    }
    if ((DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && (offset == GAME_ENTITY_SCRIPT_FIELD_SCRIPT_LINKNAME || offset == GAME_ENTITY_SCRIPT_FIELD_SCRIPT_NOTE_WORTHY))
    {
        const char *value = G_GetEntityScriptField(entnum, offset);
        if (value)
            Scr_AddString(value);
        return;
    }
    if ((DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && offset >= GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN && offset < 0x4000)
    {
        const char *value = G_GetEntityCustomScriptField(entnum, offset);
        if (value)
            Scr_AddString(value);
        return;
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        switch (offset & 0xC000)
        {
        case 0x8000:
            if (ent->actor)
                Scr_GetActorField(ent->actor, offset & 0xFFFF3FFF);
            else
                Scr_GetActorEntityFieldFallback(ent, offset & 0xFFFF3FFF);
            return;
        case 0x4000:
            if (ent->sentient)
                Scr_GetSentientField(ent->sentient, offset & 0xFFFF3FFF);
            return;
        }
    }
#endif
    if ((offset & 0xC000) == 0xC000)
    {
        if (ent->client)
            Scr_GetClientField(ent->client, offset & 0xFFFF3FFF);
    }
    else
    {
        if (offset >= 0xA)
            MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 679, 0, "%s", "(unsigned)offset < ARRAY_COUNT( fields ) - 1");
        Scr_GetGenericField((uint8_t *)ent, fields_1[offset].type, fields_1[offset].ofs);
    }
}

void __cdecl Scr_GetGenericField(uint8_t *b, fieldtype_t type, int32_t ofs)
{
    uint32_t value; // eax
    uint16_t str; // [esp+8h] [ebp-18h]
    float vec[3]; // [esp+10h] [ebp-10h] BYREF
    uint16_t id; // [esp+1Ch] [ebp-4h]
    EntHandle *pEnt;

    switch (type)
    {
    case F_INT:
        Scr_AddInt(*(uint32_t *)&b[ofs]);
        break;
    case F_FLOAT:
        Scr_AddFloat(*(float *)&b[ofs]);
        break;
    case F_LSTRING:
        Scr_AddString((char *)&b[ofs]);
        break;
    case F_STRING:
        str = *(_WORD *)&b[ofs];
        if (str)
            Scr_AddConstString(str);
        break;
    case F_VECTOR:
        Scr_AddVector((float *)&b[ofs]);
        break;
    case F_ENTITY:
        if (*(uint32_t *)&b[ofs])
            Scr_AddEntity(*(gentity_s **)&b[ofs]);
        break;
    case F_ENTHANDLE:
        pEnt = (EntHandle *)&b[ofs];
        if (pEnt->isDefined())
        {
            Scr_AddEntity(pEnt->ent());
        }
        break;
    case F_VECTORHACK:
        vec[0] = 0.0;
        vec[1] = *(float *)&b[ofs];
        vec[2] = 0.0;
        Scr_AddVector(vec);
        break;
    case F_OBJECT:
        id = *(_WORD *)&b[ofs];
        if (id)
            Scr_AddObject(id);
        break;
    case F_MODEL:
        value = G_ModelName(*(uint16_t *)&b[ofs]);
        Scr_AddConstString(value);
        break;
    default:
        return;
    }
}

void __cdecl Scr_FreeEntityConstStrings(gentity_s *pEnt)
{
    const ent_field_t *f; // [esp+4h] [ebp-8h]
    int32_t i; // [esp+8h] [ebp-4h]

    for (f = fields_1; f->name; ++f)
    {
        if (f->type == F_STRING)
            Scr_SetString((uint16_t *)((char *)pEnt + f->ofs), 0);
    }
    for (i = 0; i < ARRAY_COUNT(pEnt->attachModelNames); ++i)
    {
        pEnt->attachModelNames[i] = 0;
        Scr_SetString(&pEnt->attachTagNames[i], 0);
    }
}

void __cdecl Scr_FreeEntity(gentity_s *ent)
{
    if (!ent)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 803, 0, "%s", "ent");
    if (ent->s.number != ent - g_entities)
        MyAssertHandler(
            ".\\game_mp\\g_spawn_mp.cpp",
            804,
            0,
            "ent->s.number == ent - g_entities\n\t%i, %i",
            ent->s.number,
            ent - g_entities);
    if (!ent->r.inuse)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 805, 0, "%s\n\t(ent->s.number) = %i", "(ent->r.inuse)", ent->s.number);
    if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        G_SetEntityScriptField(ent->s.number, GAME_ENTITY_SCRIPT_FIELD_SCRIPT_LINKNAME, nullptr);
        G_SetEntityScriptField(ent->s.number, GAME_ENTITY_SCRIPT_FIELD_SCRIPT_NOTE_WORTHY, nullptr);
        G_ClearEntityCustomScriptFields(ent->s.number);
    }
    Scr_FreeEntityConstStrings(ent);
    Scr_FreeEntityNum(ent->s.number, CLASS_NUM_ENTITY);
}

void __cdecl Scr_AddEntity(gentity_s *ent)
{
    if (!ent)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 819, 0, "%s", "ent");
    if (ent->s.number != ent - g_entities)
        MyAssertHandler(
            ".\\game_mp\\g_spawn_mp.cpp",
            820,
            0,
            "ent->s.number == ent - g_entities\n\t%i, %i",
            ent->s.number,
            ent - g_entities);
    if (!ent->r.inuse)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 821, 0, "%s\n\t(ent->s.number) = %i", "(ent->r.inuse)", ent->s.number);
    Scr_AddEntityNum(ent->s.number, CLASS_NUM_ENTITY);
}

gentity_s *__cdecl Scr_GetEntityAllowNull(uint32_t index)
{
    scr_entref_t entref; // [esp+4h] [ebp-8h]

    if (!Scr_GetType(index))
        return 0;
    entref = Scr_GetEntityRef(index);
    if (entref.classnum)
        return 0;
    if (entref.entnum >= MAX_GENTITIES)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 844, 0, "%s", "entref.entnum < MAX_GENTITIES");
    return &g_entities[entref.entnum];
}

gentity_s *__cdecl Scr_GetEntity(uint32_t index)
{
    scr_entref_t entref; // [esp+4h] [ebp-4h]

    entref = Scr_GetEntityRef(index);
    if (entref.classnum)
    {
        Scr_ParamError(index, "not an entity");
        return 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 864, 0, "%s", "entref.entnum < MAX_GENTITIES");
        return &g_entities[entref.entnum];
    }
}

void __cdecl Scr_FreeHudElem(game_hudelem_s *hud)
{
    if (!hud)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 881, 0, "%s", "hud");
    if ((uint32_t)(hud - g_hudelems) >= 0x400)
        MyAssertHandler(
            ".\\game_mp\\g_spawn_mp.cpp",
            882,
            0,
            "hud - g_hudelems doesn't index MAX_HUDELEMS_TOTAL\n\t%i not in [0, %i)",
            hud - g_hudelems,
            1024);
    if (hud->elem.type == HE_TYPE_FREE)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 883, 0, "%s", "hud->elem.type != HE_TYPE_FREE");
    Scr_NotifyNum(hud - g_hudelems, CLASS_NUM_HUDELEM, scr_const.death, 0);
    Scr_FreeHudElemConstStrings(hud);
    Scr_FreeEntityNum(hud - g_hudelems, CLASS_NUM_HUDELEM);
}

void __cdecl Scr_AddHudElem(game_hudelem_s *hud)
{
    if (!hud)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 902, 0, "%s", "hud");
    if ((uint32_t)(hud - g_hudelems) >= 0x400)
        MyAssertHandler(
            ".\\game_mp\\g_spawn_mp.cpp",
            903,
            0,
            "hud - g_hudelems doesn't index MAX_HUDELEMS_TOTAL\n\t%i not in [0, %i)",
            hud - g_hudelems,
            1024);
    if (hud->elem.type == HE_TYPE_FREE)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 904, 0, "%s", "hud->elem.type != HE_TYPE_FREE");
    Scr_AddEntityNum(hud - g_hudelems, CLASS_NUM_HUDELEM);
}

uint16_t __cdecl Scr_ExecEntThread(gentity_s *ent, int32_t handle, uint32_t paramcount)
{
    if (!ent)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 937, 0, "%s", "ent");
    if (ent->s.number != ent - g_entities)
        MyAssertHandler(
            ".\\game_mp\\g_spawn_mp.cpp",
            938,
            0,
            "ent->s.number == ent - g_entities\n\t%i, %i",
            ent->s.number,
            ent - g_entities);
    if (!ent->r.inuse)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 939, 0, "%s\n\t(ent->s.number) = %i", "(ent->r.inuse)", ent->s.number);
    return Scr_ExecEntThreadNum(ent->s.number, CLASS_NUM_ENTITY, handle, paramcount);
}

void __cdecl Scr_Notify(gentity_s *ent, uint16_t stringValue, uint32_t paramcount)
{
    iassert(ent);
    iassert(ent->s.number == ent - g_entities);
    iassert(ent->r.inuse);

    Scr_NotifyNum(ent->s.number, CLASS_NUM_ENTITY, stringValue, paramcount);
}

void __cdecl Scr_GetEnt()
{
    gentity_s *result; // [esp+0h] [ebp-24h]
    uint16_t name; // [esp+8h] [ebp-1Ch]
    int32_t offset; // [esp+Ch] [ebp-18h]
    const char *key; // [esp+10h] [ebp-14h]
    gentity_s *ent; // [esp+18h] [ebp-Ch]
    int32_t i; // [esp+1Ch] [ebp-8h]
    uint16_t value; // [esp+20h] [ebp-4h]

    name = Scr_GetConstString(0);
    key = Scr_GetString(1);
    offset = Scr_GetOffset(0, key);
    if (offset >= 0)
    {
        if ((DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
            && (offset == GAME_ENTITY_SCRIPT_FIELD_SCRIPT_LINKNAME || offset == GAME_ENTITY_SCRIPT_FIELD_SCRIPT_NOTE_WORTHY
                || offset == T4_COOP_SENTIENT_TEAM_FIELD
                || (offset >= GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN && offset < 0x4000)))
        {
            const char *searchValue = SL_ConvertToString(name);
            result = nullptr;
            for (i = 0; i < level.num_entities; ++i)
            {
                ent = &g_entities[i];
                const char *value = nullptr;
                if (ent->r.inuse)
                    value = offset == T4_COOP_SENTIENT_TEAM_FIELD ? G_SentientTeamNameForScript(ent)
                        : offset >= GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN ? G_GetEntityCustomScriptField(i, offset)
                        : G_GetEntityScriptField(i, offset);
                if (value && searchValue && !strcmp(value, searchValue))
                {
                    if (result)
                    {
                        Scr_Error("getent used with more than one entity");
                        return;
                    }
                    result = ent;
                }
            }
            if (result)
                Scr_AddEntity(result);
            return;
        }
        if (offset >= 10)
            MyAssertHandler(
                ".\\game_mp\\g_spawn_mp.cpp",
                999,
                0,
                "%s",
                "offset >= 0 && offset < static_cast<int>( ARRAY_COUNT( fields ) - 1 )");
        if (fields_1[offset].type == F_STRING)
        {
            result = 0;
            i = 0;
            ent = g_entities;
            while (i < level.num_entities)
            {
                if (ent->r.inuse)
                {
                    value = *(_WORD *)((char *)&ent->s.number + fields_1[offset].ofs);
                    if (value)
                    {
                        if (G_EntityStringFieldMatches(value, name))
                        {
                            if (result)
                                Scr_Error("getent used with more than one entity");
                            result = ent;
                        }
                    }
                }
                ++i;
                ++ent;
            }
            // CoD4 animscripts/init.gsc performs getent("player", "classname")
            // during campaign actor initialization. The unified local client
            // owns that entity in the MP client slots; resolve that canonical
            // player directly if the generic field scan missed it.
            if (!result && DB_IsIW3CampaignSession() && offset == 0 && name == scr_const.player)
            {
                for (int clientNum = 0; clientNum < level.maxclients; ++clientNum)
                {
                    gentity_s *clientEnt = &g_entities[clientNum];
                    if (clientEnt->r.inuse && clientEnt->client && clientEnt->classname == scr_const.player)
                    {
                        result = clientEnt;
                        Com_Printf(CON_CHANNEL_SERVER,
                            "CoD4 campaign getent(classname=player) resolved local client entity %d after generic lookup missed.\n",
                            clientNum);
                        break;
                    }
                }
            }
            if (!result && offset == 5 && DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
            {
                static volatile LONG missingCampaignTargetnameCount = 0;
                const LONG diagnosticIndex = InterlockedIncrement(&missingCampaignTargetnameCount);
                if (diagnosticIndex <= 16)
                    Com_Printf(CON_CHANNEL_SERVER,
                        "Campaign getent targetname miss %ld: '%s' across %d entities.\n",
                        diagnosticIndex, SL_ConvertToString(name), level.num_entities);
            }
            if (result)
                Scr_AddEntity(result);
        }
    }
}

void __cdecl Scr_GetEntArray()
{
    uint16_t name; // [esp+4h] [ebp-1Ch]
    int32_t offset; // [esp+8h] [ebp-18h]
    const char *key; // [esp+Ch] [ebp-14h]
    gentity_s *ent; // [esp+14h] [ebp-Ch]
    gentity_s *enta; // [esp+14h] [ebp-Ch]
    int32_t i; // [esp+18h] [ebp-8h]
    int32_t ia; // [esp+18h] [ebp-8h]
    uint16_t value; // [esp+1Ch] [ebp-4h]
    int32_t matchedSpawnCount = 0;
    const char *queryName = nullptr;

    if (Scr_GetNumParam())
    {
        name = Scr_GetConstString(0);
        key = Scr_GetString(1);
        queryName = SL_ConvertToString(name);
        if (DB_IsT4WorldWithIW3Gameplay())
        {
            if (!strcmp(queryName, "mp_dm_spawn") || !strcmp(queryName, "mp_tdm_spawn"))
                Com_Printf(CON_CHANNEL_SERVER, "T4 DM getentarray query: classname '%s', key '%s'.\n", queryName, key);
        }
        offset = Scr_GetOffset(0, key);
        if (offset >= 0)
        {
            if ((DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
                && (offset == GAME_ENTITY_SCRIPT_FIELD_SCRIPT_LINKNAME || offset == GAME_ENTITY_SCRIPT_FIELD_SCRIPT_NOTE_WORTHY
                    || offset == T4_COOP_SENTIENT_TEAM_FIELD
                    || (offset >= GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN && offset < 0x4000)))
            {
                const char *searchValue = SL_ConvertToString(name);
                int32_t matches = 0;
                Scr_MakeArray();
                for (ia = 0; ia < level.num_entities; ++ia)
                {
                    enta = &g_entities[ia];
                    const char *scriptField = nullptr;
                    if (enta->r.inuse)
                        scriptField = offset == T4_COOP_SENTIENT_TEAM_FIELD ? G_SentientTeamNameForScript(enta)
                            : offset >= GAME_ENTITY_SCRIPT_FIELD_CUSTOM_BEGIN ? G_GetEntityCustomScriptField(ia, offset)
                            : G_GetEntityScriptField(ia, offset);
                    if (scriptField && searchValue && !strcmp(scriptField, searchValue))
                    {
                        ++matches;
                        Scr_AddEntity(enta);
                        Scr_AddArray();
                    }
                }
                Com_Printf(CON_CHANNEL_SERVER,
                    "T4 co-op getentarray query: field '%s', value '%s', matched %d entities.\n",
                    key, searchValue ? searchValue : "<null>", matches);
                return;
            }
            if (offset >= 10)
                MyAssertHandler(
                    ".\\game_mp\\g_spawn_mp.cpp",
                    1064,
                    0,
                    "%s",
                    "offset >= 0 && offset < static_cast<int>( ARRAY_COUNT( fields ) - 1 )");
            if (fields_1[offset].type == F_STRING)
            {
                Scr_MakeArray();
                ia = 0;
                enta = g_entities;
                while (ia < level.num_entities)
                {
                    if (enta->r.inuse)
                    {
                        value = *(_WORD *)((char *)&enta->s.number + fields_1[offset].ofs);
                        if (value)
                        {
                            if (G_EntityStringFieldMatches(value, name))
                            {
                                ++matchedSpawnCount;
                                Scr_AddEntity(enta);
                                Scr_AddArray();
                            }
                        }
                    }
                    ++ia;
                    ++enta;
                }
            }
            if (queryName && (!strcmp(queryName, "mp_dm_spawn") || !strcmp(queryName, "mp_tdm_spawn")))
                Com_Printf(CON_CHANNEL_SERVER, "T4 DM getentarray result: classname '%s' matched %d entities (field offset %d).\n", queryName, matchedSpawnCount, offset);

        }
    }
    else
    {
        Scr_MakeArray();
        i = 0;
        ent = g_entities;
        while (i < level.num_entities)
        {
            if (ent->r.inuse)
            {
                Scr_AddEntity(ent);
                Scr_AddArray();
            }
            ++i;
            ++ent;
        }
    }
}

void __cdecl SP_worldspawn()
{
    float yaw; // [esp+10h] [ebp-8h]
    const char *s; // [esp+14h] [ebp-4h] BYREF

    G_LevelSpawnString("classname", "", &s);

    if (I_stricmp(s, "worldspawn"))
        Com_Error(ERR_DROP, "SP_worldspawn: The first entity isn't worldspawn");

    SV_SetConfigstring(CS_GAME_VERSION, (char*)"cod");
    G_LevelSpawnString("ambienttrack", "", &s);

    if (*s)
    {
        SV_SetConfigstring(CS_AMBIENT, va("n\\%s", s));
    }
    else
    {
        SV_SetConfigstring(CS_AMBIENT, (char *)"");
    }

    G_LevelSpawnString("message", "", &s);
    SV_SetConfigstring(CS_MESSAGE, (char *)s);
    SV_SetConfigstring(CS_MOTD, (char *)g_motd->current.string);

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        const char *ambientText;
        const char *diffuseText;
        const char *sunlightText;
        const char *sunColorText;
        const char *sunDirectionText;
        float ambient = 0.0f;
        float diffuse = 0.0f;
        float sunlight = 1.0f;
        float sunColor[3] = { 1.0f, 1.0f, 1.0f };
        float sunDirectionAngles[3] = { 0.0f, 0.0f, 0.0f };
        G_LevelSpawnString("ambient", "0", &ambientText);
        G_LevelSpawnString("diffuseFraction", "0", &diffuseText);
        G_LevelSpawnString("sunLight", "1", &sunlightText);
        G_LevelSpawnString("sunColor", "1 1 1", &sunColorText);
        G_LevelSpawnString("sunDirection", "0 0 0", &sunDirectionText);
        ambient = static_cast<float>(atof(ambientText));
        diffuse = static_cast<float>(atof(diffuseText));
        sunlight = static_cast<float>(atof(sunlightText));
        sscanf(sunColorText, "%g %g %g", &sunColor[0], &sunColor[1], &sunColor[2]);
        sscanf(sunDirectionText, "%g %g %g", &sunDirectionAngles[0], &sunDirectionAngles[1], &sunDirectionAngles[2]);
        ColorNormalize(sunColor, sunColor);
        float scale = (sunlight - ambient) * (1.0f - diffuse);
        if (scale < 0.0f)
            scale = 0.0f;
        for (int i = 0; i < 3; ++i)
            g_iw3CampaignMapSunColor[i] = sunColor[i] * scale;
        AngleVectors(sunDirectionAngles, g_iw3CampaignMapSunDirection, nullptr, nullptr);
    }
    G_LevelSpawnString("gravity", "800", &s);

    iassert(g_gravity);

    Dvar_SetFloat((dvar_s *)g_gravity, atof(s));
    G_LevelSpawnString("northyaw", "", &s);
    if (*s)
    {
        SV_SetConfigstring(CS_NORTHYAW, (char *)s);
        yaw = DEG2RAD(atof(s));
        level.compassNorth[0] = cos(yaw);
        level.compassNorth[1] = sin(yaw);
    }
    else
    {
        SV_SetConfigstring(CS_NORTHYAW, (char*)"0");
        level.compassNorth[0] = 1.0;
        level.compassNorth[1] = 0.0;
    }
    G_LevelSpawnString("spawnflags", "0", &s);
    g_entities[ENTITYNUM_WORLD].spawnflags = atoi(s);
    g_entities[ENTITYNUM_WORLD].s.number = ENTITYNUM_WORLD;
    Scr_SetString(&g_entities[ENTITYNUM_WORLD].classname, scr_const.worldspawn);
    g_entities[ENTITYNUM_WORLD].r.inuse = 1;

    iassert(!g_entities[ENTITYNUM_WORLD].r.ownerNum.isDefined());
}

// LWSS ADD: Check Spawner Angles, and warn if they're not in the proper granularity.
// Spawners determine the exact starting viewangles of players.
// Viewangles are stored as a float on the server, however they're sent in the snapshot as a 16-bit delta angle.
// If the starting angle is not representable by the 16-bit delta (basically 360deg split into 65536 possible values), the Client and Server will have slightly different values. (Real example: 180.001f)
// Viewangles affect the direction of all movement, with a small desync, the velocity will round slightly differently in some cases, causing prediction errors.
// (Many of the original maps are not aligned, which is why this is a warning)
static int32_t s_offGridSpawns;

static void G_CheckSpawnAngles(const gentity_s *ent)
{
    const char *classname;
    G_LevelSpawnString("classname", "", &classname);
    if (strncmp(classname, "mp_", 3) && strcmp(classname, "info_player_start"))
        return;
    for (int32_t i = 0; i < 3; ++i)
    {
        const float a = ent->r.currentAngles[i];
        if ((float)(floor((double)a * (65536.0 / 360.0) + 0.5) * (360.0 / 65536.0)) != a)
        {
            if (!s_offGridSpawns++)
                Com_PrintWarning(CON_CHANNEL_SERVER, "%s at (%g %g %g) has angles (%.9g %.9g %.9g) off the 360/65536 network grid; players spawning there may mispredict\n",
                                 classname, ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2],
                                 ent->r.currentAngles[0], ent->r.currentAngles[1], ent->r.currentAngles[2]);
            return;
        }
    }
}
// LWSS END

void __cdecl G_SpawnEntitiesFromString()
{
	s_offGridSpawns = 0; // LWSS ADD
	G_T4Barrels_Reset();
	if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
		Actor_Grenade_ResetHints();
	if (DB_IsT4CoopSession())
	{
		s_t4PathnodeSpawnFields.clear();
		s_actorPathnodeEntityCount = 0;
		G_T4Coop_InitThreatBiasGroups();
	}
	if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
		G_ClearEntityScriptFields();
	
    if (!G_ParseSpawnVars(&level.spawnVar))
        Com_Error(ERR_DROP, "SpawnEntities: no entities");

    SP_worldspawn();
    
    uint32_t campaignSpawnVarCount = 0;
    while (G_ParseSpawnVars(&level.spawnVar))
    {
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && (++campaignSpawnVarCount % 100u) == 0)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "CoD4 campaign entity parse progress: %u map entries, %d allocated entities.\n",
                campaignSpawnVarCount, level.num_entities);
        }
        if ((Dvar_GetInt("developer") != 0) && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && campaignSpawnVarCount >= 101u && campaignSpawnVarCount <= 160u)
        {
            const char *classname = "(missing)";
            G_LevelSpawnString("classname", "(missing)", &classname);
            Com_Printf(CON_CHANNEL_SERVER,
                "CoD4 campaign entity %u begins: classname='%s', allocated=%d.\n",
                campaignSpawnVarCount, classname, level.num_entities);
        }
        G_CallSpawn();
        if ((Dvar_GetInt("developer") != 0) && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && campaignSpawnVarCount >= 101u && campaignSpawnVarCount <= 160u)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "CoD4 campaign entity %u completed: allocated=%d.\n",
                campaignSpawnVarCount, level.num_entities);
        }
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        Com_Printf(CON_CHANNEL_SERVER,
            "CoD4 campaign entity parse completed: %u map entries, %d allocated entities.\n",
            campaignSpawnVarCount, level.num_entities);
	if (DB_IsT4CoopSession())
	{
		Com_Printf(CON_CHANNEL_SERVER,
			"T4 pathnode entity capture complete: %u node_* entities.\n", s_actorPathnodeEntityCount);
	}
	else if (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
	{
		Com_Printf(CON_CHANNEL_SERVER,
			"IW3 campaign pathnode entity capture complete: %u node_* entities.\n", s_actorPathnodeEntityCount);
	}

    // Map-authored script fields are only known after parsing the entity lump.
    // Register their class offsets before G_InitGame executes script structs
    // and the retail map main thread.
    if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        G_AddEntityCustomScriptFields();
        
    G_ResetEntityParsePoint();
    
    // LWSS ADD
    #ifdef _DEBUG
    if (s_offGridSpawns)
        Com_PrintWarning(CON_CHANNEL_SERVER, "%i player spawns have angles off the 360/65536 network grid\n", s_offGridSpawns);
    #endif
    // LWSS END
}

bool G_GetIW3CampaignSpawnPoint(float *origin, float *angles)
{
    if (!origin || !angles || !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        return false;

    for (int entityNum = level.maxclients; entityNum < level.num_entities; ++entityNum)
    {
        const gentity_s &ent = g_entities[entityNum];
        if (!ent.r.inuse || !ent.classname || strcmp(SL_ConvertToString(ent.classname), "info_player_start"))
            continue;

        memcpy(origin, ent.r.currentOrigin, sizeof(ent.r.currentOrigin));
        memcpy(angles, ent.r.currentAngles, sizeof(ent.r.currentAngles));
        Com_Printf(CON_CHANNEL_SERVER,
            "CoD4 campaign player spawn selected authored info_player_start entity %d at [%.1f %.1f %.1f], angles [%.1f %.1f %.1f].\n",
            entityNum, origin[0], origin[1], origin[2], angles[0], angles[1], angles[2]);
        return true;
    }

    Com_PrintWarning(CON_CHANNEL_SERVER,
        "CoD4 campaign map %s has no authored info_player_start for automatic player initialization.\n",
        Dvar_GetString("mapname"));
    return false;
}

void G_CallSpawn()
{
    const gitem_s *item; // [esp+0h] [ebp-10h]
    void(__cdecl * spawnFunc)(gentity_s *); // [esp+4h] [ebp-Ch]
    const char *classname; // [esp+8h] [ebp-8h] BYREF
    gentity_s *ent; // [esp+Ch] [ebp-4h]

    if (!level.spawnVar.spawnVarsValid)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 437, 1, "%s", "level.spawnVar.spawnVarsValid");
    G_LevelSpawnString("classname", "", &classname);
    if (classname)
    {
        if (strncmp(classname, "dyn_", 4u))
        {
            // Keep the authored CoD4 SP player start intact. Campaign co-op
            // selects it directly when initializing its single player, with
            // no MP team-spawn emulation.
            if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
                && !strcmp(classname, "info_player_start"))
            {
                ent = G_Spawn();
                G_ParseEntityFields(ent);
                Com_Printf(CON_CHANNEL_SERVER,
                    "CoD4 campaign authored info_player_start preserved as entity %d at [%.1f %.1f %.1f].\n",
                    ent->s.number,
                    ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2]);
                return;
            }

            // WaW actor_* entities use the live WaW actor runtime. Bit 0 in
            // spawnflags selects a spawner; otherwise this is a direct actor.
            const bool actorSession = DB_IsT4CoopSession()
                || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS);
            if (actorSession && !strncmp(classname, "actor_", 6u))
            {
                const char *spawnFlags = "";
                G_LevelSpawnString("spawnflags", "", &spawnFlags);
                const bool isSpawner = (atoi(spawnFlags) & 1) != 0;
#if defined(KISAK_T4_ACTOR_RUNTIME)
                if ((Dvar_GetInt("developer") != 0))
                    Com_Printf(CON_CHANNEL_SERVER, "Co-op actor field parsing begins: next entity %d flags '%s'.\n",
                        level.num_entities, spawnFlags);
                ent = G_Spawn();
                if ((Dvar_GetInt("developer") != 0))
                    Com_Printf(CON_CHANNEL_SERVER, "Co-op actor field parsing allocated entity %u.\n", ent->s.number);
                G_ParseEntityFields(ent);
                if ((Dvar_GetInt("developer") != 0))
                    Com_Printf(CON_CHANNEL_SERVER, "Co-op actor field parsing completed for entity %u.\n", ent->s.number);
                if (isSpawner)
                {
                    // Preserve the original WaW map-spawner setup. SP_actor's
                    // wrapper has different SpawnVar lifecycle assumptions in
                    // this MP host, while the serialized actor-spawner state
                    // is identical here.
                    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
                        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
                        && !ent->count)
                    {
                        // CoD4 SP_actor_spawner defaults an omitted count to
                        // one but preserves an explicitly authored zero. This
                        // manual MP setup bypasses SP_actor_spawner, so mirror
                        // that distinction before SpawnActor consumes count.
                        bool countWasAuthored = false;
                        for (int i = 0; i < level.spawnVar.numSpawnVars; ++i)
                        {
                            const char *key = level.spawnVar.spawnVars[i][0];
                            if (key && !I_stricmp(key, "count"))
                            {
                                countWasAuthored = true;
                                break;
                            }
                        }
                        if (!countWasAuthored)
                            ent->count = 1;
                    }
                    ent->clipmask = 0;
                    ent->r.contents = 0;
                    ent->r.svFlags = 1;
                    ent->s.eType = static_cast<entityType_t>(0x12); // T4 ET_ACTOR_SPAWNER
                    ent->item[0].ammoCount = 0;
                    ent->item[0].clipAmmoCount = -1;
                    return;
                }

                // Direct actors use WaW's normal live-actor initializer.
                if ((Dvar_GetInt("developer") != 0))
                    Com_Printf(CON_CHANNEL_SERVER, "Co-op direct actor initialization begins: entity %u flags 0x%x.\n",
                    ent->s.number, ent->spawnflags);
                const int actorSpawned = SP_actor(ent, nullptr);
                if (actorSpawned
                    && !I_stricmp(Dvar_GetString("mapname"), "cargoship")
                    && Dvar_GetBool("iw3_campaignIntroDiagnostics")
                    && !strncmp(classname, "actor_ally", 10))
                {
                    const uint32_t modelString = ent->model ? G_ModelName(ent->model) : 0;
                    Com_Printf(CON_CHANNEL_SERVER,
                        "Crew Expendable passenger created: entity %u class '%s' targetname '%s' eType %d modelIndex %u model '%s' origin [%.1f %.1f %.1f] actor %p.\n",
                        ent->s.number, classname,
                        ent->targetname ? SL_ConvertToString(ent->targetname) : "<none>",
                        ent->s.eType, ent->model,
                        modelString ? SL_ConvertToString(modelString) : "<none>",
                        ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2], ent->actor);
                }
                if ((Dvar_GetInt("developer") != 0))
                    Com_Printf(CON_CHANNEL_SERVER, "Co-op direct actor initialization returned: entity %u result %d actor %p.\n",
                    ent->s.number, actorSpawned, ent->actor);
                if (!actorSpawned && ent->r.inuse)
                    G_FreeEntity(ent);
#else
                if (isSpawner)
                {
                    ent = G_Spawn();
                    G_ParseEntityFields(ent);
                    ent->clipmask = 0;
                    ent->r.contents = 0;
                    ent->r.svFlags = 1;
                    ent->s.eType = static_cast<entityType_t>(0x12); // T4 ET_ACTOR_SPAWNER
                    ent->item[0].ammoCount = 0;
                    ent->item[0].clipAmmoCount = -1;
                }
                else
                {
                    Com_PrintWarning(CON_CHANNEL_SERVER,
                        "T4 actor entity '%s' has no actor implementation (spawnflags=%s).\n",
                        classname, spawnFlags);
                }
#endif
                return;
            }

            if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
                && (!strcmp(classname, "info_vehicle_node")
                    || !strcmp(classname, "info_vehicle_node_rotate")))
            {
                SP_info_vehicle_node(!strcmp(classname, "info_vehicle_node_rotate"));
                return;
            }

            // CoD4 campaign scripts resolve these entities immediately during
            // level startup (for example Bog B binds level.abrams here). Land
            // vehicles use the shared MP vehicle component and authored path
            // motion. Aircraft have a separate scripted model/controller
            // contract and do not carry the wheel tags required by MP vehicle
            // presentation, so preserve those entities for their own scripts.
            if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
                && !strcmp(classname, "script_vehicle"))
            {
                ent = G_Spawn();
                G_ParseEntityFields(ent);
                const char *vehicleTypeName = nullptr;
                G_LevelSpawnString("vehicletype", "", &vehicleTypeName);
                const int vehicleInfo = vehicleTypeName && vehicleTypeName[0]
                    ? VEH_GetVehicleInfoFromName(vehicleTypeName) : -1;
                if (vehicleInfo >= 0
                    && (s_vehicleInfos[vehicleInfo].type == VEH_WHEELS_4
                        || s_vehicleInfos[vehicleInfo].type == VEH_TANK))
                {
                    G_VehSpawner(ent);
                    Com_Printf(CON_CHANNEL_SERVER,
                        "CoD4 campaign land vehicle initialized: entity %d targetname '%s', model '%s', type '%s'.\n",
                        ent->s.number,
                        ent->targetname ? SL_ConvertToString(ent->targetname) : "<unnamed>",
                        ent->model ? SL_ConvertToString(G_ModelName(ent->model)) : "<none>",
                        vehicleTypeName);
                }
                else
                {
                    Com_Printf(CON_CHANNEL_SERVER,
                        "CoD4 campaign scripted vehicle '%s' keeps its content-specific controller (type '%s').\n",
                        ent->targetname ? SL_ConvertToString(ent->targetname) : "<unnamed>",
                        vehicleTypeName ? vehicleTypeName : "<none>");
                }
                return;
            }

            item = G_GetItemForClassname(classname, 0);
            if (item)
            {
                ent = G_Spawn();
                G_ParseEntityFields(ent);
                G_SpawnItem(ent, item);
            }
            else
            {
                spawnFunc = G_FindSpawnFunc(classname, s_bspOrDynamicSpawns, ARRAY_COUNT(s_bspOrDynamicSpawns));
                if (!spawnFunc)
                    spawnFunc = G_FindSpawnFunc(classname, s_bspOnlySpawns, ARRAY_COUNT(s_bspOnlySpawns));
#if defined(KISAK_T4_ACTOR_RUNTIME)
                if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) && !strncmp(classname, "node_", 5))
                {
                    G_SpawnPathnodeDynamic(&level.spawnVar);
                    return;
                }
#endif
                // T4 co-op path nodes live in the imported path graph. IW3
                // gametypes (including imported competitive maps) query
                // spawn entities by classname even without a native callback.
                if (!spawnFunc && DB_IsT4CoopSession())
                {
                    if (!strncmp(classname, "node_", 5))
                    {
                        // WaW's fastfile path nodes carry script-defined
                        // fields (including script_color_allies/axis) outside
                        // pathnode_t. Preserve the entity-lump pairs now and
                        // attach them to the corresponding imported node after
                        // the map script has registered those field names.
#if defined(KISAK_T4_ACTOR_RUNTIME)
                        T4Coop_CapturePathnodeSpawnFields(level.spawnVar);
#endif
                        return;
                    }
                    if (strcmp(classname, "node_pathnode"))
                        Com_PrintWarning(CON_CHANNEL_SERVER,
                            "G_CallSpawn: '%s' has no spawn function; skipping entity.\n", classname);
                    return;
                }

                // SP leaves unsupported campaign classes in the lump without
                // consuming a live entity slot. Allocating an inert MP entity
                // for each one exhausts the network entity table on bog_b.
                if (!spawnFunc && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
                {
                    Com_PrintWarning(CON_CHANNEL_SERVER,
                        "CoD4 campaign entity '%s' has no MP spawn function; skipping it.\n", classname);
                    return;
                }

                const char *scriptStructTargetname = "";
                const bool campaignScriptStruct = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
                    && !strcmp(classname, "script_struct")
                    && G_LevelSpawnString("targetname", "", &scriptStructTargetname)
                    && scriptStructTargetname[0] != '\0';
                if (spawnFunc != G_FreeEntity || campaignScriptStruct)
                {
                    ent = G_Spawn();
                    G_ParseEntityFields(ent);
                    if (spawnFunc && !campaignScriptStruct)
                    {
                        spawnFunc(ent);
                        if (spawnFunc == SP_script_model)
                        {
                            const char *barrelRadius = "";
                            const char *requiresPlayer = "";
                            const char *selfIsAttacker = "";
                            G_LevelSpawnString("radius", "", &barrelRadius);
                            G_LevelSpawnString("script_requires_player", "", &requiresPlayer);
                            G_LevelSpawnString("script_selfisattacker", "", &selfIsAttacker);
                            G_T4Barrels_Register(ent, barrelRadius, requiresPlayer, selfIsAttacker);
                        }
                    }
                }
            }
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_SERVER, "G_CallSpawn: NULL classname\n");
    }
}

void __cdecl G_ParseEntityFields(gentity_s *ent)
{
    int32_t i; // [esp+0h] [ebp-4h]

    if (!level.spawnVar.spawnVarsValid)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 293, 0, "%s", "level.spawnVar.spawnVarsValid");
    if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        G_SetEntityScriptField(ent->s.number, GAME_ENTITY_SCRIPT_FIELD_SCRIPT_LINKNAME, nullptr);
        G_SetEntityScriptField(ent->s.number, GAME_ENTITY_SCRIPT_FIELD_SCRIPT_NOTE_WORTHY, nullptr);
        G_ClearEntityCustomScriptFields(ent->s.number);
    }
    for (i = 0; i < level.spawnVar.numSpawnVars; ++i)
        G_ParseEntityField(level.spawnVar.spawnVars[i][0], level.spawnVar.spawnVars[i][1], ent);
    // LWSS ADD     
#ifdef _DEBUG        
    G_CheckSpawnAngles(ent);
#endif
	// LWSS END	
    G_SetOrigin(ent, ent->r.currentOrigin);
    G_SetAngle(ent, ent->r.currentAngles);
}

typedef uint16_t modelNameIndex_t;
void __cdecl G_ParseEntityField(const char *key, char *value, gentity_s *ent)
{
    const ent_field_t *f; // [esp+Ch] [ebp-14h]
    float vec[3]; // [esp+10h] [ebp-10h] BYREF
    int32_t modelIndex; // [esp+1Ch] [ebp-4h]

    if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        if (!I_stricmp(key, "script_linkname"))
        {
            G_SetEntityScriptField(ent->s.number, GAME_ENTITY_SCRIPT_FIELD_SCRIPT_LINKNAME, value);
            return;
        }
        if (!I_stricmp(key, "script_noteworthy"))
        {
            G_SetEntityScriptField(ent->s.number, GAME_ENTITY_SCRIPT_FIELD_SCRIPT_NOTE_WORTHY, value);
            return;
        }
    }

    for (f = fields_1; ; ++f)
    {
        if (!f->name)
        {
            if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
            {
                int32_t type = 0;
                const uint32_t fieldIndex = Scr_FindField(key, &type);
                if (!fieldIndex)
                {
                    G_SetEntityCustomScriptField(ent->s.number, key, value);
                    return;
                }
            }
            G_SetEntityScriptVariable(key, value, ent);
            return;
        }
        if (!I_stricmp(f->name, key))
            break;
    }

    switch (f->type)
    {
    case F_INT:
        *(int32_t *)((char *)ent + f->ofs) = atoi(value);
        break;
    case F_FLOAT:
        *(float *)((char *)ent + f->ofs) = atof(value);
        break;
    case F_STRING:
        Scr_SetString((uint16_t *)((char *)ent + f->ofs), 0);
        *(_WORD *)((char *)ent + f->ofs) = G_NewString(value);
        break;
    case F_VECTOR:
        vec[0] = 0.0;
        vec[1] = 0.0;
        vec[2] = 0.0;
        sscanf(value, "%f %f %f", vec, &vec[1], &vec[2]);
        *(float *)((char *)ent + f->ofs) = vec[0];
        *(float *)((char *)ent + f->ofs + 4) = vec[1];
        *(float *)((char *)ent + f->ofs + 8) = vec[2];
        break;
    case F_MODEL:
        if (*value == 42)
        {
            modelIndex = atoi(value + 1);
            iassert(modelIndex == (modelNameIndex_t)modelIndex);
            ent->s.index.brushmodel = (uint16_t)modelIndex;
        }
        else
        {
            if (Com_IsLegacyXModelName(value))
                value += 7;
            G_SetModel(ent, value);
        }
        break;
    default:
        return;
    }
}

void __cdecl GScr_SetDynamicEntityField(gentity_s *ent, uint32_t index)
{
    Scr_SetDynamicEntityField(ent->s.number, 0, index);
}

void __cdecl G_SetEntityScriptVariable(const char *key, char *value, gentity_s *ent)
{
    uint32_t index; // [esp+0h] [ebp-4h]

    index = G_SetEntityScriptVariableInternal(key, value);
    if (index)
        GScr_SetDynamicEntityField(ent, index);
}

uint32_t __cdecl G_SetEntityScriptVariableInternal(const char *key, char *value)
{
    uint32_t index; // [esp+Ch] [ebp-14h]
    int32_t type; // [esp+10h] [ebp-10h] BYREF
    float vec[3]; // [esp+14h] [ebp-Ch] BYREF

    index = Scr_FindField(key, &type);
    if (!index)
        return 0;
    switch (type)
    {
    case 2:
        Scr_AddString(value);
        break;
    case 4:
        vec[0] = 0.0;
        vec[1] = 0.0;
        vec[2] = 0.0;
        sscanf(value, "%f %f %f", vec, &vec[1], &vec[2]);
        Scr_AddVector(vec);
        break;
    case 5:
        Scr_AddFloat(atof(value));
        break;
    case 6:
        Scr_AddInt(atoi(value));
        break;
    default:
        if (!alwaysfails)
        {
            MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 191, 0, va("G_SetEntityScriptVariableInternal: bad case %d", type));
        }
        break;
    }
    return index;
}

void __cdecl G_LoadStructs()
{
    uint16_t hThread; // [esp+14h] [ebp-8h]
    const char *classname; // [esp+18h] [ebp-4h] BYREF

    if (!g_scr_data.initstructs)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 1185, 0, "%s", "g_scr_data.initstructs");
    hThread = Scr_ExecThread(g_scr_data.initstructs, 0);
    Scr_FreeThread(hThread);
    while (G_ParseSpawnVars(&level.spawnVar))
    {
        G_LevelSpawnString("classname", "", &classname);
        if (!strcmp("script_struct", classname))
            G_SpawnStruct();
    }
    G_ResetEntityParsePoint();
}

int32_t G_SpawnStruct()
{
    int32_t result; // eax
    uint32_t index; // [esp+0h] [ebp-Ch]
    int32_t i; // [esp+4h] [ebp-8h]
    uint32_t structId; // [esp+8h] [ebp-4h]

    if (!level.spawnVar.spawnVarsValid)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 315, 0, "%s", "level.spawnVar.spawnVarsValid");
    if (!g_scr_data.createstruct)
        MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 317, 0, "%s", "g_scr_data.createstruct");
    Scr_AddExecThread(g_scr_data.createstruct, 0);
    structId = Scr_GetObject(0);
    for (i = 0; ; ++i)
    {
        result = i;
        if (i >= level.spawnVar.numSpawnVars)
            break;
        index = G_SetEntityScriptVariableInternal(level.spawnVar.spawnVars[i][0], level.spawnVar.spawnVars[i][1]);
        if (index)
            Scr_SetStructField(structId, index);
    }
    return result;
}

void __cdecl Scr_GetObjectField(uint32_t classnum, int entnum, int offset)
{
    const char *v3; // eax

    // IW3 campaign maps run in the shared MP VM, but their pathnode objects
    // still use the IW3 GameWorld path array. T4 actor capability can be
    // enabled alongside those maps; that must not redirect pathnode reads to
    // the separate WaW GameWorldSp provider (which may have no pathnodes).
    if (classnum == CLASS_NUM_PATHNODE
        && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        Scr_GetPathnodeField(static_cast<uint32_t>(entnum), static_cast<uint32_t>(offset));
        return;
    }

    if (classnum == CLASS_NUM_PATHNODE && DB_IsT4CoopSession())
    {
        const T4OatMapProviderView *mapView = DB_T4OatGetMapProviderView();
        if (!mapView || !mapView->pathNodes || entnum < 0
            || static_cast<uint32_t>(entnum) >= mapView->pathNodeCount)
        {
            Scr_Error("WaW pathnode query is outside the loaded retail path data");
            return;
        }

        const auto *nodes = static_cast<const pathnode_t *>(mapView->pathNodes);
        const pathnode_t &node = nodes[entnum];
        if (offset >= 0 && offset <= 4)
        {
            const uint16_t *sourceString = nullptr;
            switch (offset)
            {
            case 0: sourceString = &node.constant.targetname; break;
            case 1: sourceString = &node.constant.target; break;
            case 2: sourceString = &node.constant.animscript; break;
            case 3: sourceString = &node.constant.script_linkName; break;
            case 4: sourceString = &node.constant.script_noteworthy; break;
            }
            if (*sourceString)
            {
                const char *value = nullptr;
                if (!DB_T4OatGetPathNodeScriptString(*sourceString, &value) || !value)
                {
                    Scr_Error(va("WaW pathnode %u references invalid script string %u", entnum, *sourceString));
                    return;
                }
                Scr_AddString(value);
            }
            return;
        }
        switch (offset)
        {
        case 5:
        {
            // Scripts and navigation must see the same floor-adjusted node.
            const PathData *livePath = T4Path_Get();
            if (!livePath || static_cast<uint32_t>(entnum) >= livePath->nodeCount)
            {
                Scr_Error("WaW live pathnode data is unavailable");
                return;
            }
            Scr_AddVector(livePath->nodes[entnum].constant.vOrigin);
            return;
        }
        case 6:
        {
            const float angles[3] = { 0.0f, node.constant.fAngle, 0.0f };
            Scr_AddVector(angles);
            return;
        }
        case 7:
            Scr_AddFloat(node.constant.fRadius);
            return;
        case 8:
            Scr_AddFloat(node.constant.minUseDistSq);
            return;
        case 9:
            Scr_AddInt(node.constant.spawnflags);
            return;
        case 10:
        {
            static const char *const nodeTypes[] = {
                "BAD NODE", "Path", "Cover Stand", "Cover Crouch", "Cover Crouch Window", "Cover Prone",
                "Cover Right", "Cover Left", "Cover Wide Right", "Cover Wide Left", "Conceal Stand",
                "Conceal Crouch", "Conceal Prone", "Reacquire", "Balcony", "Scripted", "Begin", "End",
                "Turret", "Guard"
            };
            const PathData *livePath = T4Path_Get();
            if (!livePath || static_cast<uint32_t>(entnum) >= livePath->nodeCount)
            {
                Scr_Error("WaW live pathnode data is unavailable");
                return;
            }
            const uint32_t type = static_cast<uint32_t>(livePath->nodes[entnum].constant.type);
            if (type >= ARRAY_COUNT(nodeTypes))
            {
                Scr_Error(va("WaW pathnode %u has invalid type %u", entnum, type));
                return;
            }
            Scr_AddString(nodeTypes[type]);
            return;
        }
        default:
            Scr_Error(va("unknown WaW pathnode field offset %d", offset));
            return;
        }
    }

    if (classnum == CLASS_NUM_VEHICLENODE)
    {
        GScr_GetVehicleNodeField(static_cast<uint32_t>(entnum), static_cast<uint32_t>(offset));
        return;
    }

    if (classnum != CLASS_NUM_ENTITY)
    {
        if (classnum == CLASS_NUM_HUDELEM)
        {
            Scr_GetHudElemField(entnum, offset);
        }
        else if (!alwaysfails)
        {
            v3 = va("bad class num %u", classnum);
            MyAssertHandler(".\\game_mp\\g_spawn_mp.cpp", 760, 0, v3);
        }
    }
    else
    {
        Scr_GetEntityField(entnum, offset);
    }
}
