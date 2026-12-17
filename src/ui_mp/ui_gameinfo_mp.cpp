#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include "ui_mp.h"
#include <universal/q_parse.h>
#include <database/database.h>
#include <universal/com_files.h>

int ui_numArenas;
char *ui_arenaInfos[64];

int __cdecl UI_ParseInfos(const char *buf, int max, char **infos)
{
    uint8_t *v3; // eax
    char v5; // [esp+3h] [ebp-865h]
    char *v6; // [esp+8h] [ebp-860h]
    char *v7; // [esp+Ch] [ebp-85Ch]
    size_t allocationSize;
    char info[1024]; // [esp+58h] [ebp-810h] BYREF
    char key[1028]; // [esp+458h] [ebp-410h] BYREF
    const char *token; // [esp+860h] [ebp-8h]
    int count; // [esp+864h] [ebp-4h]

    count = 0;
    while (1)
    {
        token = (const char *)Com_Parse(&buf);
        if (!*token)
            return count;
        if (strcmp(token, "{"))
        {
            Com_Printf(CON_CHANNEL_UI, "Missing { in info file\n");
            return count;
        }
        if (count == max)
        {
            Com_Printf(CON_CHANNEL_UI, "Max infos exceeded\n");
            return count;
        }
        info[0] = 0;
        while (1)
        {
            token = (const char *)Com_Parse(&buf);
            if (!*token)
                break;
            if (!strcmp(token, "}"))
                goto LABEL_14;
            I_strncpyz(key, (char *)token, 1024);
            token = (const char *)Com_ParseOnLine(&buf);
            if (!*token)
                token = "<NULL>";
            Info_SetValueForKey(info, key, token);
        }
        Com_Printf(CON_CHANNEL_UI, "Unexpected end of info file\n");
    LABEL_14:
        allocationSize = strlen(info) + strlen(va("%d", 64)) + 6;
        v3 = UI_Alloc((uint32_t)allocationSize, 1);
        infos[count] = (char *)v3;
        if (infos[count])
        {
            v7 = info;
            v6 = infos[count];
            do
            {
                v5 = *v7;
                *v6++ = *v7++;
            } while (v5);
            ++count;
        }
    }
}

void __cdecl UI_LoadArenas()
{
    const char *v0; // eax
    const char *v1; // eax
    const char *v2; // eax
    const char *v3; // eax
    const char *pszText; // [esp+0h] [ebp-14h] BYREF
    const char *pszGameTypes; // [esp+4h] [ebp-10h]
    int i; // [esp+8h] [ebp-Ch]
    int n; // [esp+Ch] [ebp-8h]
    const char *pszToken; // [esp+10h] [ebp-4h]

    sharedUiInfo.mapCount = 0;
    UI_LoadArenasFromFile();
    for (n = 0; n < ui_numArenas; ++n)
    {
        mapInfo &map = sharedUiInfo.mapList[sharedUiInfo.mapCount];
        v0 = Info_ValueForKey(ui_arenaInfos[n], "map");
        map.mapLoadName = String_Alloc(v0);
        v1 = Info_ValueForKey(ui_arenaInfos[n], "longname");
        map.mapName = String_Alloc(v1);
        map.levelShot = 0;
        v2 = va("loadscreen_%s", map.mapLoadName);
        map.imageName = String_Alloc(v2);
        map.levelShot = Material_RegisterHandle((char *)map.imageName, IMAGE_TRACK_UI);
        pszGameTypes = Info_ValueForKey(ui_arenaInfos[n], "gametype");
        if (!pszGameTypes)
            goto LABEL_15;
        if (*pszGameTypes)
        {
            map.typeBits = 0;
            v3 = va(".arena files : %s", map.mapLoadName);
            Com_BeginParseSession(v3);
            pszText = pszGameTypes;
            while (1)
            {
                pszToken = (const char *)Com_Parse(&pszText);
                if (!pszToken || !*pszToken)
                    break;
                for (i = 0; i < sharedUiInfo.numGameTypes; ++i)
                {
                    if (!I_stricmp(pszToken, sharedUiInfo.gameTypes[i].gameType))
                        map.typeBits |= 1 << i;
                }
            }
            Com_EndParseSession();
        }
        else
        {
        LABEL_15:
            map.typeBits = -1;
        }
        if (++sharedUiInfo.mapCount >= 128)
            break;
    }
}

void UI_LoadArenasFromFile_LoadObj()
{
    char string[132]; // [esp+18h] [ebp-24A0h] BYREF
    char *entry; // [esp+9Ch] [ebp-241Ch]
    char listbuf[1024]; // [esp+A0h] [ebp-2418h] BYREF
    char buffer[8196]; // [esp+4A0h] [ebp-2018h] BYREF
    size_t fileNameLength;
    int fileCount;
    int len; // [esp+24A8h] [ebp-10h]
    int f; // [esp+24ACh] [ebp-Ch] BYREF
    int i;

    ui_numArenas = 0;
    fileCount = FS_GetFileList("mp", "arena", FS_LIST_PURE_ONLY, listbuf, sizeof(listbuf));
    entry = listbuf;
    for (i = 0; i < fileCount; ++i)
    {
        fileNameLength = strlen(entry);
        snprintf(string, ARRAYSIZE(string), "%s/%s", "mp", entry);
        len = FS_FOpenFileByMode(string, &f, FS_READ);
        if (f)
        {
            if (len < 0x2000)
            {
                FS_Read((uint8_t *)buffer, len, f);
                buffer[len] = 0;
                FS_FCloseFile(f);
                ui_numArenas += UI_ParseInfos(buffer, 64 - ui_numArenas, &ui_arenaInfos[ui_numArenas]);
            }
            else
            {
                Com_PrintError(CON_CHANNEL_UI, "file too large: %s is %i, max allowed is %i", string, len, 0x2000);
                FS_FCloseFile(f);
            }
        }
        else
        {
            Com_PrintError(CON_CHANNEL_UI, "file not found: %s\n", string);
        }
        entry += fileNameLength + 1;
    }
}

void UI_LoadArenasFromFile()
{
    if (IsFastFileLoad())
        UI_LoadArenasFromFile_FastFile();
    else
        UI_LoadArenasFromFile_LoadObj();
}

void UI_LoadArenasFromFile_FastFile()
{
    RawFile *rawfile; // [esp+8h] [ebp-8h]

    rawfile = DB_FindXAssetHeader(ASSET_TYPE_RAWFILE, "mp/cod2maps.arena").rawfile;
    if (rawfile)
        ui_numArenas = UI_ParseInfos(rawfile->buffer, 64 - ui_numArenas, &ui_arenaInfos[ui_numArenas]);
    else
        Com_PrintError(CON_CHANNEL_UI, "file not found: %s\n", "mp/cod2maps.arena");
}

