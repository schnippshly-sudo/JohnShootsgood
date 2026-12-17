#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include "cg_local_mp.h"
#include "cg_public_mp.h"
#include <client_mp/client_mp.h>
#include <database/database.h>
#include <universal/com_files.h>
#include <universal/com_sndalias.h>
#include <EffectsCore/fx_system.h>
#include <database/db_t4_oat_adapter.h>
#include <gfx_d3d/r_t4_preview.h>

struct EffectDefMap // sizeof=0x80
{                                       // ...
    char name[64];
    char filename[64];                  // ...
};

const dvar_t *cg_clientSideEffects;
int32_t g_clientEntSoundCount;
// Retail createfx content reaches 168 simultaneous authored sound aliases in
// village_assault. Keep the client sound entity range immediately after the
// normal entity range and size it for the largest original campaign map.
static constexpr int MAX_CLIENT_ENT_SOUNDS = 168;
ClientEntSound g_clientEntSounds[MAX_CLIENT_ENT_SOUNDS];

int32_t g_effectDefMapEntries;
static constexpr int MAX_CLIENT_EFFECT_DEFS = 128;
EffectDefMap g_effectDefMap[MAX_CLIENT_EFFECT_DEFS];

float zeroVec3[3];

void __cdecl CG_StartClientSideEffects(int32_t localClientNum)
{
    char fxfilename[256]; // [esp+0h] [ebp-108h] BYREF
    const char *mapname; // [esp+104h] [ebp-4h]

    if (!cg_clientSideEffects)
        MyAssertHandler(".\\cgame_mp\\cg_client_side_effects_mp.cpp", 554, 0, "%s", "cg_clientSideEffects");
    if (!localClientNum)
        g_clientEntSoundCount = 0;
    if (cg_clientSideEffects->current.enabled)
    {
        if (DB_IsT4WorldSession())
        {
            R_T4Preview_StartEffects(localClientNum);
            return;
        }
        mapname = Dvar_GetString("mapname");
        if (!mapname || !*mapname)
            MyAssertHandler(".\\cgame_mp\\cg_client_side_effects_mp.cpp", 563, 0, "%s", "mapname && mapname[0]");
        const char *mapFxNamespace = DB_IsIW3CampaignSession() ? "maps" : "maps/mp";
        Com_sprintf(fxfilename, sizeof(fxfilename), "%s/%s_fx.gsc", mapFxNamespace, mapname);
        CG_LoadClientEffectMapping(fxfilename);
        Com_sprintf(fxfilename, 0x100u, "maps/createfx/%s_fx.gsc", mapname);
        CG_LoadClientEffects(localClientNum, fxfilename);
    }
}

void __cdecl CG_LoadClientEffects_LoadObj(int32_t localClientNum, const char *filename)
{
    char *buffer; // [esp+0h] [ebp-8h] BYREF
    int32_t size; // [esp+4h] [ebp-4h]

    size = FS_ReadFile(filename, (void **)&buffer);
    if (size >= 0)
    {
        CG_ParseClientEffects(localClientNum, buffer);
        FS_FreeFile(buffer);
    }
    else
    {
        Com_PrintError(CON_CHANNEL_ERROR, "file not found: %s\n", filename);
    }
}

void __cdecl CG_LoadClientEffects(int32_t localClientNum, const char *filename)
{
    if (IsFastFileLoad())
        CG_LoadClientEffects_FastFile(localClientNum, filename);
    else
        CG_LoadClientEffects_LoadObj(localClientNum, filename);
}

const char *__cdecl CG_SkipClientExploderEntry(const char *line);
const char *__cdecl CG_SkipClientLoopEffectEntry(int32_t localClientNum, const char *line);
const char *__cdecl CG_SkipLineStartingWith(char *line, const char *skipLine);
char *__cdecl CG_SkipText(char *line, const char *skipText);
const char *__cdecl CG_ParseVec3Finish(char *line, float *origin);
const char *__cdecl CG_ParseStringFinish(char *line, char *text, uint32_t bufferSize);
const char *__cdecl CG_ParseFloatFinish(char *line, float *value);

void __cdecl CG_ParseClientEffects(int32_t localClientNum, char *buffer)
{
    char errorText[128]; // [esp+0h] [ebp-88h] BYREF
    const char *line; // [esp+84h] [ebp-4h]

    line = CG_SkipLine(buffer, "//_createfx generated. Do not touch!!");
    if (line)
    {
        line = CG_SkipLine((char *)line, "main()");
        if (line)
        {
            line = CG_SkipLine((char *)line, "{");
            if (line)
            {
                if (CG_MatchLineStartingWith(line, "//"))
                    line = CG_SkipLineStartingWith((char *)line, "//");
                while (line && *line != 125 && *line)
                {
                    if (CG_MatchLineStartingWith(line, "ent = maps\\mp\\_createfx::createLoopSound();") ||
                        CG_MatchLineStartingWith(line, "ent = maps\\_createfx::createLoopSound();"))
                    {
                        line = CG_ParseSound(localClientNum, (char *)line);
                        if (!line)
                            return;
                    }
                    else if (CG_MatchLineStartingWith(line, "ent = maps\\_utility::createExploder( "))
                    {
                        // Exploder entries register server-triggered effects. They are
                        // driven by the campaign script and are not client-side placements.
                        line = CG_SkipClientExploderEntry(line);
                        if (!line)
                            return;
                    }
                    else if (CG_MatchLineStartingWith(line, "ent = maps\\_utility::createLoopEffect( ") ||
                        CG_MatchLineStartingWith(line, "ent = maps\\mp\\_utility::createLoopEffect( "))
                    {
                        // The generated GSC runs on the authoritative server. Its
                        // _createfx::fx_init path turns loopfx entries into
                        // playLoopedFx entities, which are already replicated to
                        // this client as ET_LOOP_FX. Do not spawn a second local
                        // copy; consume the entry so later client effects parse.
                        line = CG_SkipClientLoopEffectEntry(localClientNum, line);
                        if (!line)
                            return;
                    }
                    else
                    {
                        if (!CG_MatchLineStartingWith(line, "ent = maps\\mp\\_utility::createOneshotEffect( ") &&
                            !CG_MatchLineStartingWith(line, "ent = maps\\_utility::createOneshotEffect( "))
                        {
                            I_strncpyz(errorText, (char *)line, 128);
                            Com_PrintError(
                                CON_CHANNEL_ERROR,
                                "Expected a supported client effect entry instead of '%s' in map's effect file\n",
                                errorText);
                            return;
                        }
                        line = CG_ParseEffect(localClientNum, (char *)line);
                        if (!line)
                            return;
                    }
                }
                line = CG_SkipLineStartingWith((char *)line, "}");
                if (line)
                {
                    if (*line)
                    {
                        I_strncpyz(errorText, (char *)line, 128);
                        Com_PrintError(CON_CHANNEL_ERROR, "Unexpected data after parsing '%s' map's effect file\n", errorText);
                    }
                }
            }
        }
    }
}

const char *__cdecl CG_SkipLine(char *line, const char *skipLine)
{
    char *linea; // [esp+8h] [ebp+8h]

    linea = CG_SkipText(line, skipLine);
    if (linea)
        return CG_SkipWhiteSpace(linea);
    else
        return 0;
}

const char *__cdecl CG_SkipWhiteSpace(const char *line)
{
    while (isspace(*line) && *line)
        ++line;
    return line;
}

char *__cdecl CG_SkipText(char *line, const char *skipText)
{
    char errorText[128]; // [esp+10h] [ebp-88h] BYREF
    int32_t lineLength; // [esp+94h] [ebp-4h]

    lineLength = strlen(skipText);
    if (!I_strncmp(skipText, line, lineLength))
        return &line[lineLength];
    I_strncpyz(errorText, line, 128);
    Com_PrintError(CON_CHANNEL_ERROR, "Unexpected text '%s' when trying to find '%s' in map's effect file\n", errorText, skipText);
    return 0;
}

const char *__cdecl CG_SkipLineStartingWith(char *line, const char *skipLine)
{
    char *linea; // [esp+8h] [ebp+8h]

    linea = CG_SkipText(line, skipLine);
    if (linea)
        return CG_SkipRestOfLine(linea);
    else
        return 0;
}

const char *__cdecl CG_SkipRestOfLine(const char *line)
{
    while (*line != 10 && *line != 13 && *line)
        ++line;
    return CG_SkipWhiteSpace(line);
}

bool __cdecl CG_MatchLineStartingWith(const char *line, const char *startLine)
{
    return I_strncmp(startLine, line, strlen(startLine)) == 0;
}

const char *__cdecl CG_SkipClientExploderEntry(const char *line)
{
    line = CG_SkipRestOfLine(line);
    while (line && *line && *line != '}' && !CG_MatchLineStartingWith(line, "ent = "))
        line = CG_SkipRestOfLine(line);
    return line;
}

const char *__cdecl CG_SkipClientLoopEffectEntry(int32_t localClientNum, const char *line)
{
    float origin[3];
    float angles[3];
    float delay;
    char fxDefName[256];
    char errorText[128];
    const char *field;

    (void)localClientNum;
    if (CG_MatchLineStartingWith(line, "ent = maps\\mp\\_utility::createLoopEffect( "))
        field = CG_SkipLineStartingWith((char *)line, "ent = maps\\mp\\_utility::createLoopEffect( ");
    else
        field = CG_SkipLineStartingWith((char *)line, "ent = maps\\_utility::createLoopEffect( ");
    if (!field)
        return 0;
    field = CG_SkipText((char *)field, "ent.v[ \"origin\" ] = (");
    if (!field)
        return 0;
    field = CG_ParseVec3Finish((char *)field, origin);
    if (!field)
        return 0;
    field = CG_SkipText((char *)field, "ent.v[ \"angles\" ] = (");
    if (!field)
        return 0;
    field = CG_ParseVec3Finish((char *)field, angles);
    if (!field)
        return 0;
    field = CG_SkipText((char *)field, "ent.v[ \"fxid\" ] = ");
    if (!field)
        return 0;
    field = CG_ParseStringFinish((char *)field, fxDefName, sizeof(fxDefName));
    if (!field)
        return 0;
    field = CG_SkipText((char *)field, "ent.v[ \"delay\" ] = ");
    if (!field)
        return 0;
    field = CG_ParseFloatFinish((char *)field, &delay);
    if (!field)
        return 0;

    if (CG_MatchLineStartingWith(field, "ent.v[ \"soundalias\" ] = "))
    {
        field = CG_SkipText((char *)field, "ent.v[ \"soundalias\" ] = ");
        if (!field)
            return 0;
        field = CG_ParseStringFinish((char *)field, fxDefName, sizeof(fxDefName));
        if (!field)
            return 0;
    }
    while (field && CG_MatchLineStartingWith(field, "//"))
        field = CG_SkipRestOfLine(field);
    if (field && CG_MatchLineStartingWith(field, "}"))
        return CG_SkipLineStartingWith((char *)field, "}");
    if (field && CG_MatchLineStartingWith(field, "ent = "))
        return field;
    if (field && *field)
    {
        I_strncpyz(errorText, (char *)field, sizeof(errorText));
        Com_PrintError(CON_CHANNEL_ERROR, "Unexpected data after parsing client loop effect entry '%s'\n", errorText);
        return 0;
    }
    return field;
}

const char *__cdecl CG_ParseSound(int32_t localClientNum, char *line)
{
    float origin[3]; // [esp+0h] [ebp-11Ch] BYREF
    char soundalias[256]; // [esp+Ch] [ebp-110h] BYREF
    float angles[3]; // [esp+110h] [ebp-Ch] BYREF
    char *linea; // [esp+128h] [ebp+Ch]
    char *lineb; // [esp+128h] [ebp+Ch]
    char *linec; // [esp+128h] [ebp+Ch]
    char *lined; // [esp+128h] [ebp+Ch]
    char *linee; // [esp+128h] [ebp+Ch]
    char *linef; // [esp+128h] [ebp+Ch]
    const char *lineg; // [esp+128h] [ebp+Ch]

    if (CG_MatchLineStartingWith(line, "ent = maps\\mp\\_createfx::createLoopSound();"))
        linea = (char *)CG_SkipLine(line, "ent = maps\\mp\\_createfx::createLoopSound();");
    else
        linea = (char *)CG_SkipLine(line, "ent = maps\\_createfx::createLoopSound();");
    if (!linea)
        return 0;
    lineb = CG_SkipText(linea, "ent.v[ \"origin\" ] = (");
    if (!lineb)
        return 0;
    linec = (char *)CG_ParseVec3Finish(lineb, origin);
    if (!linec)
        return 0;
    lined = CG_SkipText(linec, "ent.v[ \"angles\" ] = (");
    if (!lined)
        return 0;
    linee = (char *)CG_ParseVec3Finish(lined, angles);
    if (!linee)
        return 0;
    linef = CG_SkipText(linee, "ent.v[ \"soundalias\" ] = ");
    if (!linef)
        return 0;
    lineg = CG_ParseStringFinish(linef, soundalias, 0x100u);
    if (!lineg)
        return 0;
    if (!localClientNum)
        CG_AddClientEntSound(origin, soundalias);
    return lineg;
}

void __cdecl CG_AddClientEntSound(const float *origin, const char *soundalias)
{
    ClientEntSound *v2; // [esp+0h] [ebp-4h]

    // Retail CreateFX writes "nil" for an intentionally absent sound. The
    // campaign _utility_code.gsc exploder handler treats that value as no-op.
    if (I_stricmp(soundalias, "nil") == 0)
        return;

    if (g_clientEntSoundCount >= MAX_CLIENT_ENT_SOUNDS)
    {
        Com_PrintError(CON_CHANNEL_ERROR, "Too many client ent sounds.  Increase MAX_CLIENT_ENT_SOUNDS.\n");
    }
    else
    {
        v2 = &g_clientEntSounds[g_clientEntSoundCount];
        v2->origin[0] = *origin;
        v2->origin[1] = origin[1];
        v2->origin[2] = origin[2];
        g_clientEntSounds[g_clientEntSoundCount++].aliasList = Com_FindSoundAlias(soundalias);
    }
}

const char *__cdecl CG_ParseVec3Finish(char *line, float *origin)
{
    char errorText[132]; // [esp+0h] [ebp-88h] BYREF

    if (sscanf(line, "%f, %f, %f", origin, origin + 1, origin + 2) == 3)
        return CG_SkipRestOfLine(line);
    I_strncpyz(errorText, line, 128);
    Com_PrintError(CON_CHANNEL_ERROR, "Expected 3 floats instead of '%s'\n", errorText);
    return 0;
}

const char *__cdecl CG_ParseStringFinish(char *line, char *text, uint32_t bufferSize)
{
    char *linea; // [esp+8h] [ebp+8h]

    linea = CG_ParseString(line, text, bufferSize);
    if (linea)
        return CG_SkipRestOfLine(linea);
    else
        return 0;
}

char *__cdecl CG_ParseString(char *line, char *text, uint32_t bufferSize)
{
    char errorText[128]; // [esp+0h] [ebp-88h] BYREF
    uint32_t charCount; // [esp+84h] [ebp-4h]

    if (*line != 34)
    {
        I_strncpyz(errorText, line, 128);
        Com_PrintError(CON_CHANNEL_ERROR, "Expected a quoted string instead of '%s'\n", errorText);
    }
    for (charCount = 0; line[charCount + 1] != 34 && line[charCount + 1] && charCount < bufferSize; ++charCount)
        text[charCount] = line[charCount + 1];
    if (charCount == bufferSize)
    {
        I_strncpyz(errorText, line, 128);
        Com_PrintError(CON_CHANNEL_ERROR, "String was longer than expected '%s'\n", errorText);
        return 0;
    }
    else
    {
        text[charCount] = 0;
        return &line[charCount + 2];
    }
}

char *__cdecl CG_ParseEffect(int32_t localClientNum, char *line)
{
    float delay; // [esp+0h] [ebp-288h] BYREF
    float fireRange;
    float origin[3]; // [esp+4h] [ebp-284h] BYREF
    char soundalias[256]; // [esp+10h] [ebp-278h] BYREF
    const FxEffectDef *fxDef; // [esp+110h] [ebp-178h]
    float angles[3]; // [esp+114h] [ebp-174h] BYREF
    char fxDefName[256]; // [esp+120h] [ebp-168h] BYREF
    char fxDefFileName[64]; // [esp+220h] [ebp-68h] BYREF
    float axis[3][3]; // [esp+264h] [ebp-24h] BYREF
    char *linea; // [esp+294h] [ebp+Ch]
    char *lineb; // [esp+294h] [ebp+Ch]
    char *linec; // [esp+294h] [ebp+Ch]
    char *lined; // [esp+294h] [ebp+Ch]
    char *linee; // [esp+294h] [ebp+Ch]
    char *linef; // [esp+294h] [ebp+Ch]
    char *lineg; // [esp+294h] [ebp+Ch]
    char *lineh; // [esp+294h] [ebp+Ch]
    char *linei; // [esp+294h] [ebp+Ch]
    char *linej; // [esp+294h] [ebp+Ch]

    if (CG_MatchLineStartingWith(line, "ent = maps\\mp\\_utility::createOneshotEffect( "))
        linea = (char *)CG_SkipLineStartingWith(line, "ent = maps\\mp\\_utility::createOneshotEffect( ");
    else
        linea = (char *)CG_SkipLineStartingWith(line, "ent = maps\\_utility::createOneshotEffect( ");
    if (!linea)
        return 0;
    lineb = CG_SkipText(linea, "ent.v[ \"origin\" ] = (");
    if (!lineb)
        return 0;
    linec = (char *)CG_ParseVec3Finish(lineb, origin);
    if (!linec)
        return 0;
    lined = CG_SkipText(linec, "ent.v[ \"angles\" ] = (");
    if (!lined)
        return 0;
    linee = (char *)CG_ParseVec3Finish(lined, angles);
    if (!linee)
        return 0;
    linef = CG_SkipText(linee, "ent.v[ \"fxid\" ] = ");
    if (!linef)
        return 0;
    lineg = (char *)CG_ParseStringFinish(linef, fxDefName, 0x100u);
    if (!lineg)
        return 0;
    lineh = CG_SkipText(lineg, "ent.v[ \"delay\" ] = ");
    if (!lineh)
        return 0;
    linei = (char *)CG_ParseFloatFinish(lineh, &delay);
    if (!linei)
        return 0;
    while (linei && *linei)
    {
        if (CG_MatchLineStartingWith(linei, "ent.v[ \"fire_range\" ] = "))
        {
            // The retail server script uses this activation radius. It does
            // not change the client's authored one-shot FX placement.
            linej = CG_SkipText(linei, "ent.v[ \"fire_range\" ] = ");
            if (!linej)
                return 0;
            linei = (char *)CG_ParseFloatFinish(linej, &fireRange);
            if (!linei)
                return 0;
        }
        else if (CG_MatchLineStartingWith(linei, "ent.v[ \"soundalias\" ] = "))
        {
            linej = CG_SkipText(linei, "ent.v[ \"soundalias\" ] = ");
            if (!linej)
                return 0;
            linei = (char *)CG_ParseStringFinish(linej, soundalias, sizeof(soundalias));
            if (!linei)
                return 0;
            if (!localClientNum)
                CG_AddClientEntSound(origin, soundalias);
        }
        else
            break;
    }
    if (CG_FindFileName(fxDefName, fxDefFileName, 64))
    {
        fxDef = FX_Register(fxDefFileName);
        AnglesToAxis(angles, axis);
        FX_SpawnOrientedEffect(localClientNum, fxDef, (int)(delay * 1000.0), origin, axis, ENTITYNUM_NONE);
    }
    return linei;
}

const char *__cdecl CG_ParseFloatFinish(char *line, float *value)
{
    char errorText[132]; // [esp+0h] [ebp-88h] BYREF

    if (sscanf(line, "%f", value) == 1)
        return CG_SkipRestOfLine(line);
    I_strncpyz(errorText, line, 128);
    Com_PrintError(CON_CHANNEL_ERROR, "Expected a float instead of '%s'\n", errorText);
    return 0;
}

char __cdecl CG_FindFileName(const char *name, char *filename, int32_t size)
{
    int32_t i; // [esp+0h] [ebp-4h]

    for (i = 0; i < g_effectDefMapEntries; ++i)
    {
        if (!I_strcmp(g_effectDefMap[i].name, name))
        {
            I_strncpyz(filename, g_effectDefMap[i].filename, size);
            return 1;
        }
    }
    Com_PrintError(CON_CHANNEL_ERROR, "Couldn't find '%s' in _fx.gsc map.\n", name);
    return 0;
}

void __cdecl CG_LoadClientEffects_FastFile(int32_t localClientNum, const char *filename)
{
    RawFile *rawfile; // [esp+4h] [ebp-4h]

    rawfile = DB_FindXAssetHeader(ASSET_TYPE_RAWFILE, filename).rawfile;
    if (rawfile)
        CG_ParseClientEffects(localClientNum, (char *)rawfile->buffer);
    else
        Com_PrintError(CON_CHANNEL_ERROR, "file not found: %s\n", filename);
}

void __cdecl CG_LoadClientEffectMapping_LoadObj(const char *filename)
{
    char *buffer; // [esp+0h] [ebp-8h] BYREF
    int32_t size; // [esp+4h] [ebp-4h]

    size = FS_ReadFile(filename, (void **)&buffer);
    if (size >= 0)
    {
        CG_ParseClientEffectMapping(buffer);
        FS_FreeFile(buffer);
    }
    else
    {
        Com_PrintError(CON_CHANNEL_ERROR, "file not found: %s\n", filename);
    }
}

void __cdecl CG_LoadClientEffectMapping(const char *filename)
{
    if (IsFastFileLoad())
        CG_LoadClientEffectMapping_FastFile(filename);
    else
        CG_LoadClientEffectMapping_LoadObj(filename);
}

static bool CG_EvaluateClientEffectMappingCondition(const char *line, bool *known)
{
    *known = false;
    const char *condition = strstr(line, "getdvarint");
    if (!condition)
        return true;

    const char *ifStart = CG_SkipWhiteSpace(line);
    if (!CG_MatchLineStartingWith(ifStart, "if"))
        return true;
    const char *expression = ifStart + 2;
    while (*expression == '(' || isspace(*expression))
        ++expression;
    if (expression != condition)
        return true;

    const char *nameStart = strchr(condition, '"');
    const char *nameEnd = nameStart ? strchr(nameStart + 1, '"') : nullptr;
    if (!nameStart || !nameEnd || nameEnd == nameStart + 1
        || static_cast<size_t>(nameEnd - nameStart - 1) >= 64)
        return true;

    const char *callEnd = strchr(nameEnd + 1, ')');
    if (!callEnd)
        return true;
    const char *afterCondition = CG_SkipWhiteSpace(callEnd + 1);
    if (*afterCondition == ')')
        afterCondition = CG_SkipWhiteSpace(afterCondition + 1);
    if (*afterCondition && *afterCondition != '{')
        return true;

    char dvarName[64];
    const size_t nameLength = static_cast<size_t>(nameEnd - nameStart - 1);
    memcpy(dvarName, nameStart + 1, nameLength);
    dvarName[nameLength] = '\0';
    const dvar_s *dvar = Dvar_FindVar(dvarName);
    if (!dvar)
        return true;

    if (dvar->type == DVAR_TYPE_BOOL)
    {
        *known = true;
        return dvar->current.enabled;
    }
    if (dvar->type == DVAR_TYPE_INT || dvar->type == DVAR_TYPE_ENUM)
    {
        *known = true;
        return dvar->current.integer != 0;
    }
    return true;
}

void __cdecl CG_ParseClientEffectMapping(const char *buffer)
{
    char filename[64]; // [esp+0h] [ebp-88h] BYREF
    char name[64]; // [esp+40h] [ebp-48h] BYREF
    const char *line; // [esp+84h] [ebp-4h]
    struct MappingBranch
    {
        bool inElse;
        bool bodyClosed;
        bool parentActive;
        bool conditionKnown;
        bool conditionValue;
        bool active;
    } branches[32]{};
    int branchDepth = 0;

    g_effectDefMapEntries = 0;
    line = CG_SkipWhiteSpace(buffer);
    while (line && *line)
    {
        const bool isElse = CG_MatchLineStartingWith(line, "else")
            && (line[4] == '\0' || isspace(line[4]) || line[4] == '{');
        while (branchDepth && branches[branchDepth - 1].bodyClosed
            && (!isElse || branches[branchDepth - 1].inElse))
        {
            --branchDepth;
        }

        if (CG_MatchLineStartingWith(line, "if") && (line[2] == '(' || isspace(line[2])))
        {
            // Resolve simple getdvarint branches from registered client dvars so
            // mutually exclusive retail mappings do not collide. Unknown GSC
            // conditions still contribute both branches without running script code.
            if (branchDepth >= sizeof(branches) / sizeof(branches[0]))
            {
                Com_PrintError(CON_CHANNEL_ERROR, "Over-nested conditional in client effect mapping: '%s'\n", line);
                return;
            }
            bool conditionKnown = false;
            const bool conditionValue = CG_EvaluateClientEffectMappingCondition(line, &conditionKnown);
            MappingBranch branch{};
            branch.parentActive = branchDepth == 0 || branches[branchDepth - 1].active;
            branch.conditionKnown = conditionKnown;
            branch.conditionValue = conditionValue;
            branch.active = branch.parentActive && (!conditionKnown || conditionValue);
            branches[branchDepth++] = branch;
            line = CG_SkipRestOfLine(line);
            continue;
        }
        if (isElse)
        {
            if (!branchDepth || branches[branchDepth - 1].inElse)
            {
                Com_PrintError(CON_CHANNEL_ERROR, "Unmatched else in client effect mapping: '%s'\n", line);
                return;
            }
            branches[branchDepth - 1].inElse = true;
            branches[branchDepth - 1].bodyClosed = false;
            branches[branchDepth - 1].active = branches[branchDepth - 1].parentActive
                && (!branches[branchDepth - 1].conditionKnown || !branches[branchDepth - 1].conditionValue);
            line = CG_SkipRestOfLine(line);
            continue;
        }
        if (*line == '}' && branchDepth)
        {
            branches[branchDepth - 1].bodyClosed = true;
            line = CG_SkipRestOfLine(line);
            continue;
        }

        if (branchDepth && !branches[branchDepth - 1].active)
        {
            line = CG_SkipRestOfLine(line);
            continue;
        }

        if (CG_MatchLineStartingWith(line, "level._effect["))
        {
            line = CG_SkipText((char *)line, "level._effect[");
            if (!line)
                return;
            line = CG_SkipWhiteSpace(line);
            line = CG_ParseString((char *)line, name, 0x40u);
            if (!line)
                return;
            line = CG_SkipWhiteSpace(line);
            line = CG_SkipText((char *)line, "]");
            if (!line)
                return;
            line = CG_SkipWhiteSpace(line);
            if (CG_MatchLineStartingWith(line, "["))
            {
                // Nested campaign effect dictionaries are consumed by the GSC
                // runtime. The client mapping table only stores flat effect IDs.
                line = CG_SkipRestOfLine(line);
                continue;
            }
            line = CG_SkipText((char *)line, "=");
            if (!line)
                return;
            line = CG_SkipWhiteSpace(line);
            line = CG_SkipText((char *)line, "loadfx");
            if (!line)
                return;
            line = CG_SkipWhiteSpace(line);
            line = CG_SkipText((char *)line, "(");
            if (!line)
                return;
            line = CG_SkipWhiteSpace(line);
            line = CG_ParseStringFinish((char *)line, filename, 0x40u);
            if (!line)
                return;
            CG_AddPairToMap(name, filename);
        }
        else
        {
            line = CG_SkipRestOfLine(line);
        }
    }
}

void __cdecl CG_AddPairToMap(char *name, char *filename)
{
    int32_t i; // [esp+0h] [ebp-4h]

    for (i = 0; i < g_effectDefMapEntries; ++i)
    {
        if (!I_strcmp(g_effectDefMap[i].name, name))
        {
            if (I_strcmp(g_effectDefMap[i].filename, filename))
                Com_PrintError(
                    CON_CHANNEL_ERROR,
                    "Tried to remap '%s' to '%s' previously mapped to '%s'\n",
                    g_effectDefMap[i].name,
                    g_effectDefMap[i].filename,
                    filename);
            return;
        }
    }
    if (g_effectDefMapEntries >= MAX_CLIENT_EFFECT_DEFS)
    {
        Com_PrintError(CON_CHANNEL_ERROR, "Failed to added mapping from '%s' to '%s'.  Increase MAX_CLIENT_EFFECT_DEFS.\n", name, filename);
    }
    else
    {
        I_strncpyz(g_effectDefMap[g_effectDefMapEntries].name, name, 64);
        I_strncpyz(g_effectDefMap[g_effectDefMapEntries].filename, filename, 64);
        ++g_effectDefMapEntries;
    }
}

void __cdecl CG_LoadClientEffectMapping_FastFile(const char *filename)
{
    RawFile *rawfile; // [esp+4h] [ebp-4h]

    rawfile = DB_FindXAssetHeader(ASSET_TYPE_RAWFILE, filename).rawfile;
    if (rawfile)
        CG_ParseClientEffectMapping(rawfile->buffer);
    else
        Com_PrintError(CON_CHANNEL_ERROR, "file not found: %s\n", filename);
}

void __cdecl CG_ClientSideEffectsRegisterDvars()
{
    cg_clientSideEffects = Dvar_RegisterBool("clientSideEffects", 1, DVAR_CHEAT, "Enable loading _fx.gsc files on the client");
}

void __cdecl CG_AddClientSideSounds(int32_t localClientNum)
{
    int32_t i; // [esp+0h] [ebp-4h]

    for (i = 0; i < g_clientEntSoundCount; ++i)
        CG_AddClientSideSound(localClientNum, i, &g_clientEntSounds[i]);
}

void __cdecl CG_AddClientSideSound(int32_t localClientNum, int32_t index, const ClientEntSound *sound)
{
    if (index < 0 || index >= MAX_CLIENT_ENT_SOUNDS)
        MyAssertHandler(
            ".\\cgame_mp\\cg_client_side_effects_mp.cpp",
            586,
            0,
            "%s",
            "soundClientEntIndex < MAX_SOUND_ENTITIES");
    CG_PlaySoundAlias(localClientNum, index + MAX_GENTITIES, sound->origin, sound->aliasList);
}

void __cdecl CG_CopyClientSideSoundEntityOrientation(
    uint32_t clientSoundEntIndex,
    float *origin_out,
    float (*axis_out)[3])
{
    ClientEntSound *v3; // edx

    if (clientSoundEntIndex >= g_clientEntSoundCount)
        MyAssertHandler(
            ".\\cgame_mp\\cg_client_side_effects_mp.cpp",
            603,
            0,
            "clientSoundEntIndex doesn't index g_clientEntSoundCount\n\t%i not in [0, %i)",
            clientSoundEntIndex,
            g_clientEntSoundCount);
    AnglesToAxis(zeroVec3, axis_out);
    *origin_out = g_clientEntSounds[clientSoundEntIndex].origin[0];
    v3 = &g_clientEntSounds[clientSoundEntIndex];
    origin_out[1] = v3->origin[1];
    origin_out[2] = v3->origin[2];
}

