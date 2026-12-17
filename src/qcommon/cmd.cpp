#include <universal/q_shared.h>
#include "cmd.h"

#include <universal/assertive.h>
#include <universal/q_parse.h>

#include "qcommon.h"
#include "mem_track.h"
#include "threads.h"

#include <database/database.h>
#include <win32/win_local.h>
#include <universal/com_files.h>
#include <script/scr_debugger.h>
#include <server/sv_game.h>
#include <universal/profile.h>
#include <universal/memfile.h>

#ifdef KISAK_MP
#include <script/scr_stringlist.h>
#include <script/scr_vm.h>
#include <game_mp/iw3_campaign_coop.h>
extern cmd_function_s IN_ForwardDown_VAR;
void G_AddIW3CampaignCommandNotify(uint16_t notify);
#endif

#ifdef KISAK_MP
static constexpr int CBUF_LOCAL_CLIENT_COUNT = CLIENT_OBSERVER_CONTEXT_COUNT;
#else
static constexpr int CBUF_LOCAL_CLIENT_COUNT = 1;
#endif

static cmd_function_s* cmd_functions = NULL;

// Keep a process-owned registry alongside the legacy linked list. The list is
// still rebuilt for code that expects cmd_function_s::next, while command
// dispatch uses these stable records so one damaged next/name field cannot
// turn an ordinary console command into an arbitrary pointer dereference.
static constexpr int CMD_REGISTRY_CAPACITY = 4096;
static constexpr int CMD_REGISTRY_NAME_SIZE = 128;
struct CmdRegistryEntry
{
    cmd_function_s *node = nullptr;
    void(__cdecl *function)() = nullptr;
    const char *autoCompleteDir = nullptr;
    const char *autoCompleteExt = nullptr;
    int nextIndex = -1;
    bool active = false;
    char name[CMD_REGISTRY_NAME_SIZE]{};
};

static CmdRegistryEntry s_cmdRegistry[CMD_REGISTRY_CAPACITY]{};
static int s_cmdRegistryCount = 0;
static int s_cmdRegistryHead = -1;
static unsigned int s_cmdRegistryCorruptionReports = 0;

static int Cmd_FindRegistryEntryByNode(const cmd_function_s *node)
{
    for (int index = 0; index < s_cmdRegistryCount; ++index)
    {
        if (s_cmdRegistry[index].active && s_cmdRegistry[index].node == node)
            return index;
    }
    return -1;
}

static void Cmd_RepairCommandList()
{
    cmd_function_s *expectedHead = nullptr;
    int index = s_cmdRegistryHead;
    int visited = 0;
    while (index >= 0 && visited++ < s_cmdRegistryCount)
    {
        if (index >= s_cmdRegistryCount || !s_cmdRegistry[index].active
            || !s_cmdRegistry[index].node)
        {
            if (s_cmdRegistryCorruptionReports < 8)
            {
                ++s_cmdRegistryCorruptionReports;
                Com_Printf(CON_CHANNEL_ERROR,
                    "Command registry metadata is invalid: index=%d count=%d head=%d.\n",
                    index, s_cmdRegistryCount, s_cmdRegistryHead);
            }
            break;
        }

        CmdRegistryEntry &entry = s_cmdRegistry[index];
        cmd_function_s *expectedNext = nullptr;
        if (entry.nextIndex >= 0 && entry.nextIndex < s_cmdRegistryCount
            && s_cmdRegistry[entry.nextIndex].active)
            expectedNext = s_cmdRegistry[entry.nextIndex].node;

        if (entry.node->name != entry.name || entry.node->function != entry.function
            || entry.node->autoCompleteDir != entry.autoCompleteDir
            || entry.node->autoCompleteExt != entry.autoCompleteExt
            || entry.node->next != expectedNext)
        {
            if (s_cmdRegistryCorruptionReports < 8)
            {
                ++s_cmdRegistryCorruptionReports;
                Com_Printf(CON_CHANNEL_ERROR,
                    "Repairing command registry node %u: name='%s' node=%p namePtr=%p next=%p expectedNext=%p function=%p expectedFunction=%p.\n",
                    s_cmdRegistryCorruptionReports, entry.name, entry.node,
                    entry.node->name, entry.node->next, expectedNext,
                    entry.node->function, entry.function);
            }
        }

        entry.node->name = entry.name;
        entry.node->function = entry.function;
        entry.node->autoCompleteDir = entry.autoCompleteDir;
        entry.node->autoCompleteExt = entry.autoCompleteExt;
        entry.node->next = expectedNext;
        if (!expectedHead)
            expectedHead = entry.node;
        index = entry.nextIndex;
    }

    if (index >= 0 && visited > s_cmdRegistryCount && s_cmdRegistryCorruptionReports < 8)
    {
        ++s_cmdRegistryCorruptionReports;
        Com_Printf(CON_CHANNEL_ERROR,
            "Command registry metadata contains a cycle: head=%d count=%d.\n",
            s_cmdRegistryHead, s_cmdRegistryCount);
    }
    if (cmd_functions != expectedHead && s_cmdRegistryCorruptionReports < 8)
    {
        ++s_cmdRegistryCorruptionReports;
        Com_Printf(CON_CHANNEL_ERROR,
            "Repairing command registry head: current=%p expected=%p.\n",
            cmd_functions, expectedHead);
    }
    cmd_functions = expectedHead;
}

static bool Cmd_HasRegisteredName(const cmd_function_s *cmd, const char *context)
{
    if (Cmd_FindRegistryEntryByNode(cmd) >= 0)
        return true;

    if (cmd && s_cmdRegistryCorruptionReports < 8)
    {
        ++s_cmdRegistryCorruptionReports;
        Com_Printf(CON_CHANNEL_ERROR,
            "Command registry contains unregistered node %u during %s: node=%p.\n",
            s_cmdRegistryCorruptionReports, context ? context : "<unknown>", cmd);
    }
    return false;
}


static cmd_function_s Cmd_Wait_f_VAR;
static cmd_function_s Cmd_List_f_VAR;
static cmd_function_s Cmd_Exec_f_VAR;
static cmd_function_s Cmd_Vstr_f_VAR;
static cmd_function_s Cmd_Dumpraw_f_VAR;

static void Cmd_ResetArgs(CmdArgs* args, CmdArgsPrivate* argsPriv)
{
	args->nesting = -1;
	argsPriv->totalUsedArgvPool = 0;
	argsPriv->totalUsedTextPool = 0;
}

CmdArgs sv_cmd_args;
CmdArgs cmd_args;
CmdArgsPrivate cmd_argsPrivate;
CmdArgsPrivate sv_cmd_argsPrivate;
CmdText sv_cmd_text;
CmdText cmd_textArray[CBUF_LOCAL_CLIENT_COUNT];
uint8_t cmd_text_buf[CBUF_LOCAL_CLIENT_COUNT][65536];
uint8_t sv_cmd_text_buf[65536];

int32_t  marker_cmd;
int32_t  cmd_wait[CBUF_LOCAL_CLIENT_COUNT];
bool cmd_insideCBufExecute[CBUF_LOCAL_CLIENT_COUNT];

static int32_t Cmd_CurrentLocalClientNum()
{
    if (cmd_args.nesting < 0)
        return 0;
    const int32_t localClientNum = cmd_args.localClientNum[cmd_args.nesting];
    return localClientNum >= 0 && localClientNum < CBUF_LOCAL_CLIENT_COUNT ? localClientNum : 0;
}


cmd_function_s *__cdecl _Cmd_FindCommand(const char *cmdName)
{
    if (!cmdName)
        return nullptr;

    Cmd_RepairCommandList();
    for (int index = s_cmdRegistryHead, visited = 0;
        index >= 0 && index < s_cmdRegistryCount && visited++ < s_cmdRegistryCount;
        index = s_cmdRegistry[index].nextIndex)
    {
        CmdRegistryEntry &entry = s_cmdRegistry[index];
        if (entry.active && !strcmp(cmdName, entry.name))
            return entry.node;
    }
    return 0;
}

const char **__cdecl Cmd_GetAutoCompleteFileList(const char *cmdName, int32_t  *fileCount)
{
    cmd_function_s *cmd; // [esp+0h] [ebp-4h]

    iassert( cmdName );
    iassert( fileCount );
    *fileCount = 0;
    cmd = _Cmd_FindCommand(cmdName);
    if (cmd && cmd->autoCompleteDir && cmd->autoCompleteExt)
        return FS_ListFiles(cmd->autoCompleteDir, cmd->autoCompleteExt, FS_LIST_PURE_ONLY, fileCount);
    else
        return 0;
}

int Cmd_LocalClientNum()
{
    bcassert(cmd_args.nesting, CMD_MAX_NESTING);
    return 0;
}

/*
============
Cmd_Argc
============
*/
int32_t 	Cmd_Argc(void) {
	iassert(cmd_args.nesting >= 0 && cmd_args.nesting < 8);
	return cmd_args.argc[cmd_args.nesting];
}

/*
============
Cmd_Argv
============
*/
const char* Cmd_Argv(int32_t  arg) {
	iassert(cmd_args.nesting < 8);
	iassert(arg >= 0);

	if ((unsigned)arg >= cmd_args.argc[cmd_args.nesting])
	{
		return (char*)"";
	}
	return (char*)(cmd_args.argv[cmd_args.nesting][arg]);
}

int32_t  __cdecl SV_Cmd_Argc()
{
    if (sv_cmd_args.nesting >= 8u)
        MyAssertHandler(
            "c:\\trees\\cod3\\src\\game_mp\\../qcommon/cmd.h",
            167,
            0,
            "sv_cmd_args.nesting doesn't index CMD_MAX_NESTING\n\t%i not in [0, %i)",
            sv_cmd_args.nesting,
            8);

    return sv_cmd_args.argc[sv_cmd_args.nesting];
}

const char *__cdecl SV_Cmd_Argv(int32_t  argIndex)
{
    if (sv_cmd_args.nesting >= 8u)
        MyAssertHandler(
            "c:\\trees\\cod3\\src\\game_mp\\../qcommon/cmd.h",
            182,
            0,
            "sv_cmd_args.nesting doesn't index CMD_MAX_NESTING\n\t%i not in [0, %i)",
            sv_cmd_args.nesting,
            8);
    if (argIndex < 0)
        MyAssertHandler(
            "c:\\trees\\cod3\\src\\game_mp\\../qcommon/cmd.h",
            183,
            0,
            "%s\n\t(argIndex) = %i",
            "(argIndex >= 0)",
            argIndex);
    if (argIndex >= sv_cmd_args.argc[sv_cmd_args.nesting])
        return "";
    else
        return sv_cmd_args.argv[sv_cmd_args.nesting][argIndex];
}

/*
============
Cmd_Wait_f

Causes execution of the remainder of the command buffer to be delayed until
next frame.  This allows commands like:
bind g "cmd use rocket ; +attack ; wait ; -attack ; cmd use blaster"
============
*/
void Cmd_Wait_f(void) {
	const int32_t localClientNum = Cmd_CurrentLocalClientNum();
	if (Cmd_Argc() == 2) {
		cmd_wait[localClientNum] = atoi(Cmd_Argv(1));
	}
	else {
		cmd_wait[localClientNum] = 1;
	}
}
/*
===============
Cmd_Vstr_f

Inserts the current value of a variable as command text
===============
*/
void Cmd_Vstr_f(void) {

	if (Cmd_Argc() != 2) {
		Com_Printf(CON_CHANNEL_DONT_FILTER, "vstr <variablename> : execute a variable command\n");
		return;
	}

	const char* dvarName = Cmd_Argv(1);
	const dvar_s* dvar = Dvar_FindVar(dvarName);
	if (dvar)
	{
		if (dvar->type == DVAR_TYPE_STRING || dvar->type == DVAR_TYPE_ENUM)
		{
			const char* v0 = va("%s\n", dvar->current.string);
			Cbuf_InsertText(0, v0);
		}
		else
		{
			Com_Printf(CON_CHANNEL_DONT_FILTER, "%s is not a string-based dvar\n", dvar->name);
		}
	}
	else
	{
		Com_Printf(CON_CHANNEL_DONT_FILTER, "%s doesn't exist\n", dvarName);
	}
}

// avail add
#include <universal/com_files.h>
#include <format>
#include <filesystem>
#include <vector>
#include <sound/snd_local.h>
#include <universal/com_sndalias.h>

static void LoadXAssets()
{



#if 0
    zoneInfo[0].name = gfxCfg.codeFastFileName;
    zoneInfo[0].allocFlags = DB_ZONE_CODE;
    zoneInfo[0].freeFlags = 0;
    zoneCount = 1;
    if (gfxCfg.localizedCodeFastFileName)
    {
        zoneInfo[zoneCount].name = gfxCfg.localizedCodeFastFileName;
        zoneInfo[zoneCount].allocFlags = DB_ZONE_CODE_LOC;
        zoneInfo[zoneCount++].freeFlags = 0;
    }
    if (gfxCfg.uiFastFileName)
    {
        zoneInfo[zoneCount].name = gfxCfg.uiFastFileName;
        zoneInfo[zoneCount].allocFlags = DB_ZONE_GAME;
        zoneInfo[zoneCount++].freeFlags = 0;
    }
    zoneInfo[zoneCount].name = gfxCfg.commonFastFileName;
    zoneInfo[zoneCount].allocFlags = DB_ZONE_COMMON;
    zoneInfo[zoneCount++].freeFlags = 0;
    if (gfxCfg.localizedCommonFastFileName)
    {
        zoneInfo[zoneCount].name = gfxCfg.localizedCommonFastFileName;
        zoneInfo[zoneCount].allocFlags = DB_ZONE_COMMON_LOC;
        zoneInfo[zoneCount++].freeFlags = 0;
    }
    if (gfxCfg.modFastFileName)
    {
        zoneInfo[zoneCount].name = gfxCfg.modFastFileName;
        zoneInfo[zoneCount].allocFlags = DB_ZONE_MOD;
        zoneInfo[zoneCount++].freeFlags = 0;
    }
    DB_LoadXAssets(zoneInfo, zoneCount, 0);
#endif
}

// aislop
static void WriteWAVHeader(FILE *f, uint32_t dataSize, uint32_t sampleRate, uint16_t bits, uint16_t channels)
{
    uint32_t byteRate = sampleRate * channels * bits / 8;
    uint16_t blockAlign = channels * bits / 8;

    fwrite("RIFF", 1, 4, f);
    uint32_t chunkSize = 36 + dataSize;
    fwrite(&chunkSize, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);

    uint32_t subchunk1Size = 16;
    fwrite(&subchunk1Size, 4, 1, f);
    uint16_t audioFormat = 1;
    fwrite(&audioFormat, 2, 1, f);
    fwrite(&channels, 2, 1, f);
    fwrite(&sampleRate, 4, 1, f);
    fwrite(&byteRate, 4, 1, f);
    fwrite(&blockAlign, 2, 1, f);
    fwrite(&bits, 2, 1, f);

    fwrite("data", 1, 4, f);
    fwrite(&dataSize, 4, 1, f);
}


void Cmd_Dumpraw_f(void)
{
    auto DumpFileType = [](XAssetType type) -> void
    {
		auto rawDir = std::format("{}\\raw\\", fs_basepath->current.string);

        XAssetHeader files[10000]{ 0 };
		int read = DB_GetAllXAssetOfType_FastFile(type, files, 10000);
		for (auto file : files)
		{
			if (!file.data)
			{
				continue;
			}

			FILE* f;
            if (type == ASSET_TYPE_STRINGTABLE)
            {
                std::filesystem::path p(file.rawfile->name);
                auto dir = p.parent_path();
                std::filesystem::create_directories(rawDir / dir);

                fopen_s(&f, std::format("{}\\{}", rawDir, file.stringTable->name).c_str(), "w");
                for (int row = 0; row < file.stringTable->columnCount; row++)
                {
                    for (int col = 0; col < file.stringTable->rowCount; col++)
                    {
                        const char *str = StringTable_GetColumnValueForRow(file.stringTable, row, col);
                        fwrite(str, strlen(str), 1, f);
                        if (col < file.stringTable->rowCount - 1)
                        {
                            fwrite(",", 1, 1, f);
                        }
                    }
                    fwrite("\n", 1, 1, f);
                }

                fflush(f);
                fclose(f);
            }
            else if (type == ASSET_TYPE_SOUND)
            {
                if (file.sound->head)
                {
                    if (file.sound->head->soundFile->type == SAT_STREAMED)
                    {
                        char filename[128];
                        char realname[256];
                        Com_GetSoundFileName(file.sound->head, filename, 128);
                        Com_sprintf(realname, 256, "sound/%s", filename);

                        int f = 0;
                        FS_FOpenFileRead(realname, &f);

                        if (!f)
                        {
                            // these seem to all exist on-disk. 
                            iassert(0);
                        }

                        FS_FCloseFile(f);
                    }
                    else if (file.sound->head->soundFile->type == SAT_LOADED)
                    {
                        char filename[128];
                        char realname[256];
                        Com_GetSoundFileName(file.sound->head, filename, 128);
                        Com_sprintf(realname, 256, "sound/%s", filename);

                        // create nested folders
                        std::filesystem::path sndfilepath = std::format("{}\\{}", rawDir, realname);
                        sndfilepath.remove_filename();
                        std::filesystem::create_directories(sndfilepath);

                        fopen_s(&f, std::format("{}\\{}", rawDir, realname).c_str(), "wb");
                        // enjoy this long deref chain
                        WriteWAVHeader(f, file.sound->head->soundFile->u.loadSnd->sound.info.data_len,
                            file.sound->head->soundFile->u.loadSnd->sound.info.rate,
                            file.sound->head->soundFile->u.loadSnd->sound.info.bits,
                            file.sound->head->soundFile->u.loadSnd->sound.info.channels
                        );
                        fwrite(file.sound->head->soundFile->u.loadSnd->sound.data, 1, file.sound->head->soundFile->u.loadSnd->sound.info.data_len, f);
                        fflush(f);
                        fclose(f);
                    }
                    else
                    {
                        iassert(0);
                    }
                }
            }
            else if (type == ASSET_TYPE_LOADED_SOUND)
            {
                char realname[256];
                Com_sprintf(realname, 256, "sound/%s", file.loadSnd->name);

                // create nested folders
                std::filesystem::path sndfilepath = std::format("{}\\{}", rawDir, realname);
                sndfilepath.remove_filename();
                std::filesystem::create_directories(sndfilepath);

                fopen_s(&f, std::format("{}\\{}", rawDir, realname).c_str(), "wb");

                WriteWAVHeader(f, file.loadSnd->sound.info.data_len,
                    file.loadSnd->sound.info.rate,
                    file.loadSnd->sound.info.bits,
                    file.loadSnd->sound.info.channels
                );

                fwrite(file.loadSnd->sound.data, 1, file.loadSnd->sound.info.data_len, f);
                fflush(f);
                fclose(f);
            }
            else
            {
                fopen_s(&f, std::format("{}\\{}", rawDir, file.rawfile->name).c_str(), "wb");
                fwrite(file.rawfile->buffer, file.rawfile->len, 1, f);
                fflush(f);
                fclose(f);
            }
		}
    }; 

    auto zoneDir = std::format("{}\\zone\\english\\", fs_basepath->current.string);


    // just dump from common ff's
    if (Cmd_Argc() > 1)
    {
        int type = atoi(Cmd_Argv(1));
        DumpFileType((XAssetType)type);
        return;
    }

    for (const auto &entry : std::filesystem::directory_iterator(zoneDir))
    {
        DB_ResetZoneSize(0);

        XZoneInfo zinfo;

        std::string tmp = entry.path().filename().generic_string();
        size_t ext = tmp.find(".ff");
        if (ext == std::string::npos)
        {
            continue;
        }
        if (tmp.find("mp_") == std::string::npos)
        {
            continue;
        }
        tmp = tmp.substr(0, ext);
        zinfo.name = tmp.c_str();
        zinfo.allocFlags = DB_ZONE_DEV;
        zinfo.freeFlags = 0;

        Com_SyncThreads();

        DB_LoadXAssets(&zinfo, 1, 0);
        DB_SyncXAssets();
        DumpFileType(ASSET_TYPE_STRINGTABLE);
    }

    //DumpFileType(ASSET_TYPE_RAWFILE);
    //DumpFileType(ASSET_TYPE_MENU);
}
// avail end

void Cmd_Init()
{
	Cmd_ResetArgs(&cmd_args, &cmd_argsPrivate);
	Cmd_ResetArgs(&sv_cmd_args, &sv_cmd_argsPrivate);
	Cmd_AddCommandInternal("cmdlist", Cmd_List_f, &Cmd_List_f_VAR);
	Cmd_AddCommandInternal("exec", Cmd_Exec_f, &Cmd_Exec_f_VAR);
	Cmd_AddCommandInternal("vstr", Cmd_Vstr_f, &Cmd_Vstr_f_VAR);
	Cmd_AddCommandInternal("wait", Cmd_Wait_f, &Cmd_Wait_f_VAR);
    // avail add
    Cmd_AddCommandInternal("dumpraw", Cmd_Dumpraw_f, &Cmd_Dumpraw_f_VAR);
    // avail end
}

void Cmd_AddCommandInternal(const char* cmdName, void(__cdecl* function)(), cmd_function_s* allocedCmd)
{
	iassert(cmdName);
	iassert(allocedCmd);

	cmd_function_s* cmd = Cmd_FindCommand(cmdName);
	if (cmd)
	{
		iassert(cmd == allocedCmd);

		if (function)
		{
			Com_Printf(CON_CHANNEL_SYSTEM, "Cmd_AddCommand: %s already defined\n", cmdName);
		}
	}
	else
	{
		const size_t nameLength = strlen(cmdName);
		if (nameLength >= CMD_REGISTRY_NAME_SIZE)
			Com_Error(ERR_FATAL, "Cmd_AddCommandInternal: command name is too long (%u)",
				static_cast<unsigned int>(nameLength));
		if (s_cmdRegistryCount >= CMD_REGISTRY_CAPACITY)
			Com_Error(ERR_FATAL, "Cmd_AddCommandInternal: command registry capacity %d exceeded",
				CMD_REGISTRY_CAPACITY);

		const int index = s_cmdRegistryCount++;
		CmdRegistryEntry &entry = s_cmdRegistry[index];
		entry.node = allocedCmd;
		entry.function = function;
		entry.autoCompleteDir = nullptr;
		entry.autoCompleteExt = nullptr;
		entry.nextIndex = s_cmdRegistryHead;
		entry.active = true;
		I_strncpyz(entry.name, cmdName, sizeof(entry.name));
		s_cmdRegistryHead = index;
		Cmd_RepairCommandList();
	}
}

cmd_function_s* Cmd_FindCommand(const char* cmdName)
{
	return _Cmd_FindCommand(cmdName);
}

void __cdecl TRACK_cmd()
{
    track_static_alloc_internal(&cmd_args, 132, "cmd_args", 10);
    track_static_alloc_internal(&cmd_argsPrivate, 10280, "cmd_argsPrivate", 10);
    track_static_alloc_internal(cmd_textArray, sizeof(cmd_textArray), "cmd_textArray", 10);
    track_static_alloc_internal(cmd_text_buf, sizeof(cmd_text_buf), "cmd_text_buf", 10);
    track_static_alloc_internal(&sv_cmd_args, 132, "sv_cmd_args", 10);
    track_static_alloc_internal(&sv_cmd_argsPrivate, 10280, "sv_cmd_argsPrivate", 10);
    track_static_alloc_internal(&sv_cmd_text, 12, "sv_cmd_text", 10);
    track_static_alloc_internal(sv_cmd_text_buf, 0x10000, "sv_cmd_text_buf", 10);
}

void __cdecl _Cmd_Wait_f()
{
    const char *v0; // eax
    const int32_t localClientNum = Cmd_CurrentLocalClientNum();

    if (Cmd_Argc() == 2)
    {
        v0 = Cmd_Argv(1);
        cmd_wait[localClientNum] = atoi(v0);
    }
    else
    {
        cmd_wait[localClientNum] = 1;
    }
}

void __cdecl Cbuf_Init()
{
    int32_t  client; // [esp+0h] [ebp-4h]

    Sys_EnterCriticalSection(CRITSECT_CBUF);
    for (client = 0; client < CBUF_LOCAL_CLIENT_COUNT; ++client)
    {
        cmd_textArray[client].data = cmd_text_buf[client];
        cmd_textArray[client].maxsize = 0x10000;
        cmd_textArray[client].cmdsize = 0;
        cmd_insideCBufExecute[client] = 0;
        cmd_wait[client] = 0;
    }
    sv_cmd_text.data = sv_cmd_text_buf;
    sv_cmd_text.maxsize = 0x10000;
    sv_cmd_text.cmdsize = 0;
    Sys_LeaveCriticalSection(CRITSECT_CBUF);
}

void __cdecl Cbuf_AddText(int32_t  localClientNum, const char *text)
{
    CmdText *cmd_text; // [esp+0h] [ebp-8h]
    int32_t  length; // [esp+4h] [ebp-4h]

    Sys_EnterCriticalSection(CRITSECT_CBUF);
    if ((*text == 112 || *text == 80) && text[1] == 48)
    {
        localClientNum = text[1] - 48;
        for (text += 2; *text == 32; ++text)
            ;
    }
    iassert(localClientNum >= 0 && localClientNum < CBUF_LOCAL_CLIENT_COUNT);
    cmd_text = &cmd_textArray[localClientNum];
    length = strlen_noncrt(text);
    if (cmd_text->cmdsize + length < cmd_text->maxsize)
    {
        memcpy_noncrt(&cmd_text->data[cmd_text->cmdsize], text, length + 1);
        cmd_text->cmdsize += length;
        Scr_MonitorCommand(text);
    }
    else
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "Cbuf_AddText: overflow\n");
    }
    Sys_LeaveCriticalSection(CRITSECT_CBUF);
}

void __cdecl memcpy_noncrt(void *dst, const void *src, uint32_t length)
{
    memcpy(dst, src, length);
}

int32_t  __cdecl strlen_noncrt(const char *str)
{
    int32_t  count; // [esp+0h] [ebp-4h]

    count = 0;
    while (*str)
    {
        ++count;
        ++str;
    }
    return count;
}

void __cdecl Cbuf_InsertText(int32_t  localClientNum, const char *text)
{
    uint32_t v2; // [esp+4h] [ebp-1Ch]
    CmdText *cmd_text; // [esp+14h] [ebp-Ch]
    int32_t  i; // [esp+18h] [ebp-8h]
    int32_t  length; // [esp+1Ch] [ebp-4h]

    iassert(localClientNum >= 0 && localClientNum < CBUF_LOCAL_CLIENT_COUNT);
    Sys_EnterCriticalSection(CRITSECT_CBUF);
    cmd_text = &cmd_textArray[localClientNum];
    v2 = strlen(text);
    length = v2 + 1;
    if ((int32_t )(cmd_text->cmdsize + v2 + 1) <= cmd_text->maxsize)
    {
        for (i = cmd_text->cmdsize - 1; i >= 0; --i)
            cmd_text->data[length + i] = cmd_text->data[i];
        memcpy(cmd_text->data, (uint8_t *)text, v2);
        cmd_text->data[v2] = 10;
        cmd_text->cmdsize += length;
        Sys_LeaveCriticalSection(CRITSECT_CBUF);
    }
    else
    {
        Com_PrintError(CON_CHANNEL_ERROR, "Cbuf_InsertText overflowed\n");
        Sys_LeaveCriticalSection(CRITSECT_CBUF);
    }
}

void __cdecl Cbuf_AddServerText_f()
{
    if (!alwaysfails)
        MyAssertHandler(".\\qcommon\\cmd.cpp", 309, 0, "Cbuf_AddServerText_f was called.");
}

static cmd_function_s *sv_cmd_functions;

void __cdecl Cmd_ExecuteServerString(char *text)
{
    const char *arg0; // [esp+0h] [ebp-Ch]

   // if (!PbTrapPreExecCmd(text)) // LWSS: Punk buster
    {
        SV_Cmd_TokenizeString(text);
        if (SV_Cmd_Argc())
        {
            arg0 = SV_Cmd_Argv(0);
            for (cmd_function_s *itr= sv_cmd_functions; itr; itr = itr->next)
            {
                if (!I_stricmp(arg0, itr->name))
                {
                    //*prev = cmd->next;
                    //cmd->next = sv_cmd_functions;
                    //sv_cmd_functions = cmd;
                    if (itr->function)
                        itr->function();
                    break;
                }
            }
        }
        SV_Cmd_EndTokenizedString();
    }
}

void __cdecl Cbuf_SV_Execute()
{
    char v0; // [esp+0h] [ebp-1010h]
    int32_t  count; // [esp+4h] [ebp-100Ch]
    uint32_t counta; // [esp+4h] [ebp-100Ch]
    char dst[4096]; // [esp+8h] [ebp-1008h] BYREF
    uint8_t *src; // [esp+100Ch] [ebp-4h]

    while (sv_cmd_text.cmdsize)
    {
        src = sv_cmd_text.data;
        v0 = 0;
        for (count = 0; count < sv_cmd_text.cmdsize; ++count)
        {
            if (src[count] == 34)
                ++v0;
            if ((v0 & 1) == 0 && src[count] == 59 || src[count] == 10 || src[count] == 13)
                break;
        }
        if (count >= 4095)
            count = 4095;
        memcpy((uint8_t *)dst, src, count);
        dst[count] = 0;
        if (count == sv_cmd_text.cmdsize)
        {
            sv_cmd_text.cmdsize = 0;
        }
        else
        {
            counta = count + 1;
            sv_cmd_text.cmdsize -= counta;
            memmove(src, &src[counta], sv_cmd_text.cmdsize);
        }
#ifndef KISAK_RADIANT
        SV_WaitServer();
        iassert( !com_inServerFrame );
#endif
        Cmd_ExecuteServerString(dst);
    }
}

void __cdecl Cmd_AddServerCommandInternal(const char *cmdName, void(__cdecl *function)(), cmd_function_s *allocedCmd)
{
    cmd_function_s *cmd; // [esp+14h] [ebp-4h]

    iassert( cmdName );
    for (cmd = sv_cmd_functions; ; cmd = cmd->next)
    {
        if (!cmd)
        {
            allocedCmd->name = cmdName;
            allocedCmd->function = function;
            allocedCmd->next = sv_cmd_functions;
            sv_cmd_functions = allocedCmd;
            return;
        }
        if (Cmd_HasRegisteredName(cmd, "remove") && !strcmp(cmdName, cmd->name))
            break;
    }
    iassert( cmd == allocedCmd );
    if (function)
        Com_Printf(CON_CHANNEL_SYSTEM, "Cmd_AddServerCommand: %s already defined\n", cmdName);
}

void __cdecl Cbuf_ExecuteBuffer(int32_t  localClientNum, int32_t  controllerIndex, const char *buffer)
{
    char v3; // [esp+10h] [ebp-1018h]
    int32_t  v4; // [esp+14h] [ebp-1014h]
    char dst[4100]; // [esp+18h] [ebp-1010h] BYREF
    uint32_t count; // [esp+1020h] [ebp-8h]
    uint8_t *src; // [esp+1024h] [ebp-4h]

    iassert( buffer );
    src = (uint8_t *)buffer;
    v4 = strlen(buffer);
    while (v4)
    {
        v3 = 0;
        for (count = 0; (int32_t )count < v4; ++count)
        {
            if (src[count] == 34)
                ++v3;
            if ((v3 & 1) == 0 && src[count] == 59 || src[count] == 10 || src[count] == 13)
                break;
        }
        if ((int32_t )count >= 4095)
            count = 4095;
        memcpy((uint8_t *)dst, src, count);
        dst[count] = 0;
        if (count != v4)
            ++count;
        src += count;
        v4 -= count;
        Cmd_ExecuteSingleCommand(localClientNum, controllerIndex, dst);
    }
}

void __cdecl Cbuf_Execute(int32_t  localClientNum, int32_t  controllerIndex)
{
    PROF_SCOPED("Cbuf_Execute");
    iassert(localClientNum >= 0 && localClientNum < CBUF_LOCAL_CLIENT_COUNT);
    if (cmd_insideCBufExecute[localClientNum])
        MyAssertHandler(
            ".\\qcommon\\cmd.cpp",
            583,
            0,
            "%s\n\t%s",
            "!cmd_insideCBufExecute[localClientNum]",
            "Nesting Cbuf_Execute() is not allowed.");
    cmd_insideCBufExecute[localClientNum] = 1;
    Cbuf_ExecuteInternal(localClientNum, controllerIndex);
    cmd_insideCBufExecute[localClientNum] = 0;
    Cbuf_SV_Execute();
}

void __cdecl Cbuf_ExecuteInternal(int32_t  localClientNum, int32_t  controllerIndex)
{
    char v2; // [esp+0h] [ebp-1014h]
    CmdText *v3; // [esp+4h] [ebp-1010h]
    int32_t  count; // [esp+8h] [ebp-100Ch]
    uint32_t counta; // [esp+8h] [ebp-100Ch]
    char dst[4096]; // [esp+Ch] [ebp-1008h] BYREF
    uint8_t *src; // [esp+1010h] [ebp-4h]

    iassert(localClientNum >= 0 && localClientNum < CBUF_LOCAL_CLIENT_COUNT);
    Sys_EnterCriticalSection(CRITSECT_CBUF);
    v3 = &cmd_textArray[localClientNum];
    while (v3->cmdsize)
    {
        if (cmd_wait[localClientNum])
        {
            --cmd_wait[localClientNum];
            break;
        }
        src = v3->data;
        v2 = 0;
        for (count = 0; count < v3->cmdsize; ++count)
        {
            if (src[count] == 34)
                ++v2;
            if ((v2 & 1) == 0 && src[count] == 59 || src[count] == 10 || src[count] == 13)
                break;
        }
        if (count >= 4095)
            count = 4095;
        memcpy((uint8_t *)dst, src, count);
        dst[count] = 0;
        if (localClientNum == 0)
        {
            const dvar_s *diagnostics = Dvar_FindVar("iw3_inputDiagnostics");
            if (diagnostics && diagnostics->type == DVAR_TYPE_BOOL && diagnostics->current.enabled
                && (!strncmp(dst, "jsg_nativekey", 13) || !strncmp(dst, "__jsg_mcp_complete", 18)
                    || !strncmp(dst, "+forward", 8) || !strncmp(dst, "-forward", 8)
                    || !strncmp(dst, "+attack", 7) || !strncmp(dst, "-attack", 7)))
                Com_Printf(CON_CHANNEL_SYSTEM, "IW3 inputdiag cbuf execute: local=0 text=%s\n", dst);
        }
        if (count == v3->cmdsize)
        {
            v3->cmdsize = 0;
        }
        else
        {
            counta = count + 1;
            v3->cmdsize -= counta;
            memmove(src, &src[counta], v3->cmdsize);
        }
        Sys_LeaveCriticalSection(CRITSECT_CBUF);
        Cmd_ExecuteSingleCommand(localClientNum, controllerIndex, dst);
        Sys_EnterCriticalSection(CRITSECT_CBUF);
    }
    Sys_LeaveCriticalSection(CRITSECT_CBUF);
}

void __cdecl _Cmd_Vstr_f()
{
    const char *v0; // eax
    const char *dvarName; // [esp+0h] [ebp-8h]
    const dvar_s *dvar; // [esp+4h] [ebp-4h]

    if (Cmd_Argc() == 2)
    {
        dvarName = Cmd_Argv(1);
        dvar = Dvar_FindVar(dvarName);
        if (dvar)
        {
            if (dvar->type == DVAR_TYPE_STRING || dvar->type == DVAR_TYPE_ENUM)
            {
                v0 = va("%s\n", dvar->current.string);
                Cbuf_InsertText(0, v0);
            }
            else
            {
                Com_Printf(CON_CHANNEL_DONT_FILTER, "%s is not a string-based dvar\n", dvar->name);
            }
        }
        else
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "%s doesn't exist\n", dvarName);
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "vstr <variablename> : execute a variable command\n");
    }
}

void __cdecl SVCmd_ArgvBuffer(int32_t  arg, char *buffer, int32_t  bufferLength)
{
    char *v3; // eax

    v3 = (char *)SV_Cmd_Argv(arg);
    I_strncpyz(buffer, v3, bufferLength);
}

void __cdecl Cmd_ArgsBuffer(int32_t  start, char *buffer, int32_t  bufLength)
{
    const char *src; // [esp+0h] [ebp-14h]
    int32_t  argIndex; // [esp+4h] [ebp-10h]
    const char **argv; // [esp+8h] [ebp-Ch]
    char *dst; // [esp+Ch] [ebp-8h]
    int32_t  argc; // [esp+10h] [ebp-4h]
    int32_t  bufLengtha; // [esp+24h] [ebp+10h]

    iassert( Sys_IsMainThread() );
    iassert( start >= 0 );
    if (cmd_args.nesting >= 8u)
        MyAssertHandler(
            ".\\qcommon\\cmd.cpp",
            775,
            0,
            "cmd_args.nesting doesn't index CMD_MAX_NESTING\n\t%i not in [0, %i)",
            cmd_args.nesting,
            8);
    iassert( buffer );
    iassert( bufLength >= 2 );
    dst = buffer;
    bufLengtha = bufLength - 1;
    argc = cmd_args.argc[cmd_args.nesting];
    argv = cmd_args.argv[cmd_args.nesting];
    for (argIndex = start; argIndex < argc; ++argIndex)
    {
        for (src = argv[argIndex]; *src; ++src)
        {
            *dst++ = *src;
            if (!--bufLengtha)
            {
                *dst = 0;
                return;
            }
        }
        if (bufLengtha == 1)
        {
            *dst = 0;
            return;
        }
        if (argIndex != argc - 1)
        {
            *dst++ = 32;
            --bufLengtha;
        }
    }
    *dst = 0;
}

void __cdecl Cmd_TokenizeStringWithLimit(char *text_in, int32_t  max_tokens)
{
    Cmd_TokenizeStringKernel(text_in, max_tokens, &cmd_args, &cmd_argsPrivate);
}

void __cdecl Cmd_TokenizeStringKernel(char *text_in, int32_t  max_tokens, CmdArgs *args, CmdArgsPrivate *argsPriv)
{
    if (max_tokens > 512 - argsPriv->totalUsedArgvPool)
        MyAssertHandler(
            ".\\qcommon\\cmd.cpp",
            989,
            0,
            "max_tokens <= MAX_TOKENS_SIZE - argsPriv->totalUsedArgvPool\n\t%i, %i",
            max_tokens,
            512 - argsPriv->totalUsedArgvPool);
    AssertCmdArgsConsistency(args, argsPriv);
    if (++args->nesting >= 8u)
        MyAssertHandler(
            ".\\qcommon\\cmd.cpp",
            994,
            0,
            "args->nesting doesn't index CMD_MAX_NESTING\n\t%i not in [0, %i)",
            args->nesting,
            8);
    argsPriv->usedTextPool[args->nesting] = -argsPriv->totalUsedTextPool;
    args->localClientNum[args->nesting] = -1;
    args->controllerIndex[args->nesting] = 0;
    args->argv[args->nesting] = &argsPriv->argvPool[argsPriv->totalUsedArgvPool];
    args->argc[args->nesting] = Cmd_TokenizeStringInternal(text_in, max_tokens, args->argv[args->nesting], argsPriv);
    argsPriv->totalUsedArgvPool += args->argc[args->nesting];
    argsPriv->usedTextPool[args->nesting] += argsPriv->totalUsedTextPool;
    AssertCmdArgsConsistency(args, argsPriv);
}

int32_t  __cdecl Cmd_TokenizeStringInternal(char *text_in, int32_t  max_tokens, const char **argv, CmdArgsPrivate *argsPriv)
{
    int32_t  v5; // [esp+0h] [ebp-44h]
    int32_t  v6; // [esp+4h] [ebp-40h]
    int32_t  v7; // [esp+8h] [ebp-3Ch]
    int32_t  v8; // [esp+Ch] [ebp-38h]
    int32_t  v9; // [esp+10h] [ebp-34h]
    int32_t  v10; // [esp+14h] [ebp-30h]
    uint8_t *text; // [esp+3Ch] [ebp-8h]
    const char *texta; // [esp+3Ch] [ebp-8h]
    const char *textb; // [esp+3Ch] [ebp-8h]
    int32_t  argc; // [esp+40h] [ebp-4h]

    iassert( text_in );
    argc = 0;
    text = (uint8_t *)text_in;
    while (1)
    {
        while (1)
        {
            while (1)
            {
                if (!*text)
                    return argc;
                if (!Cmd_IsWhiteSpaceChar(*text))
                    break;
                ++text;
            }
            if (*text == 47 && text[1] == 47)
                return argc;
            if (*text != 47 || text[1] != 42)
                break;
            for (texta = (const char *)(text + 2); *texta && (*texta != 42 || texta[1] != 47); ++texta)
                ;
            if (!*texta)
                return argc;
            text = (uint8_t *)(texta + 2);
        }
        argv[argc++] = &argsPriv->textPool[argsPriv->totalUsedTextPool];
        if (!--max_tokens)
            break;
        if (*text == 34)
        {
            for (textb = (const char *)(text + 1); *textb && *textb != 34; ++textb)
            {
                if (*textb == 92 && textb[1] == 34)
                    ++textb;
                argsPriv->textPool[argsPriv->totalUsedTextPool] = *textb;
                if (argsPriv->totalUsedTextPool + 1 < 8190)
                    v9 = argsPriv->totalUsedTextPool + 1;
                else
                    v9 = 8190;
                argsPriv->totalUsedTextPool = v9;
            }
            argsPriv->textPool[argsPriv->totalUsedTextPool] = 0;
            if (argsPriv->totalUsedTextPool + 1 < 8190)
                v8 = argsPriv->totalUsedTextPool + 1;
            else
                v8 = 8190;
            argsPriv->totalUsedTextPool = v8;
            if (!*textb)
                return argc;
            text = (uint8_t *)(textb + 1);
            if (!*text)
                return argc;
        }
        else
        {
            do
            {
                argsPriv->textPool[argsPriv->totalUsedTextPool] = *text;
                if (argsPriv->totalUsedTextPool + 1 < 8190)
                    v7 = argsPriv->totalUsedTextPool + 1;
                else
                    v7 = 8190;
                argsPriv->totalUsedTextPool = v7;
                if (!*++text)
                {
                    argsPriv->textPool[argsPriv->totalUsedTextPool] = 0;
                    if (argsPriv->totalUsedTextPool + 1 < 8190)
                        v6 = argsPriv->totalUsedTextPool + 1;
                    else
                        v6 = 8190;
                    argsPriv->totalUsedTextPool = v6;
                    return argc;
                }
            } while (!Cmd_IsWhiteSpaceChar(*text) && (*text != 47 || text[1] != 47 && text[1] != 42));
            argsPriv->textPool[argsPriv->totalUsedTextPool] = 0;
            if (argsPriv->totalUsedTextPool + 1 < 8190)
                v5 = argsPriv->totalUsedTextPool + 1;
            else
                v5 = 8190;
            argsPriv->totalUsedTextPool = v5;
        }
    }
    while (1)
    {
        argsPriv->textPool[argsPriv->totalUsedTextPool] = *text;
        v10 = argsPriv->totalUsedTextPool + 1 < 8190 ? argsPriv->totalUsedTextPool + 1 : 8190;
        argsPriv->totalUsedTextPool = v10;
        if (!*text)
            break;
        ++text;
    }
    return argc;
}

bool __cdecl Cmd_IsWhiteSpaceChar(uint8_t letter)
{
    iassert( letter != '\\0' );
    return letter != 20 && letter != 21 && letter != 22 && letter <= 0x20u;
}

void __cdecl AssertCmdArgsConsistency(const CmdArgs *args, const CmdArgsPrivate *argsPriv)
{
    const char *v2; // eax
    int32_t  totalUsedTextPool; // [esp+0h] [ebp-10h]
    int32_t  totalUsedArgvPool; // [esp+4h] [ebp-Ch]
    int32_t  arg; // [esp+8h] [ebp-8h]
    int32_t  nesting; // [esp+Ch] [ebp-4h]
    int32_t  nestinga; // [esp+Ch] [ebp-4h]

    totalUsedArgvPool = 0;
    totalUsedTextPool = 0;
    for (nesting = 0; nesting <= args->nesting; ++nesting)
    {
        totalUsedArgvPool += args->argc[nesting];
        totalUsedTextPool += argsPriv->usedTextPool[nesting];
    }
    if (totalUsedArgvPool != argsPriv->totalUsedArgvPool)
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "About to assert totalUsedArgvPool\n");
        for (nestinga = 0; nestinga <= args->nesting; ++nestinga)
        {
            for (arg = 0; arg < args->argc[nestinga]; ++arg)
                Com_Printf(CON_CHANNEL_SYSTEM, "nesting %i, arg %i: '%s'\n", nestinga, arg, args->argv[nestinga][arg]);
        }
    }
    if (totalUsedArgvPool != argsPriv->totalUsedArgvPool)
    {
        v2 = va(
            "totalUsedArgvPool is %i, argsPriv->totalUsedArgvPool is %i, args->nesting is %i, args->argc[0] is %i, args->a"
            "rgc[1] is %i, args->argc[2] is %i, args->argc[3] is %i",
            totalUsedArgvPool,
            argsPriv->totalUsedArgvPool,
            args->nesting,
            args->argc[0],
            args->argc[1],
            args->argc[2],
            args->argc[3]);
        MyAssertHandler(".\\qcommon\\cmd.cpp", 979, 0, "%s\n\t%s", "totalUsedArgvPool == argsPriv->totalUsedArgvPool", v2);
    }
    if (totalUsedTextPool != argsPriv->totalUsedTextPool)
        MyAssertHandler(
            ".\\qcommon\\cmd.cpp",
            980,
            0,
            "totalUsedTextPool == argsPriv->totalUsedTextPool\n\t%i, %i",
            totalUsedTextPool,
            argsPriv->totalUsedTextPool);
}

void __cdecl Cmd_TokenizeString(char *text_in)
{
    Cmd_TokenizeStringWithLimit(text_in, 512 - cmd_argsPrivate.totalUsedArgvPool);
}

void __cdecl Cmd_EndTokenizedString()
{
    Cmd_EndTokenizedStringKernel(&cmd_args, &cmd_argsPrivate);
}

void __cdecl Cmd_EndTokenizedStringKernel(CmdArgs *args, CmdArgsPrivate *argsPriv)
{
    AssertCmdArgsConsistency(args, argsPriv);
    if (args->nesting >= 8u)
        MyAssertHandler(
            ".\\qcommon\\cmd.cpp",
            1014,
            0,
            "args->nesting doesn't index CMD_MAX_NESTING\n\t%i not in [0, %i)",
            args->nesting,
            8);
    argsPriv->totalUsedArgvPool -= args->argc[args->nesting];
    argsPriv->totalUsedTextPool -= argsPriv->usedTextPool[args->nesting--];
    AssertCmdArgsConsistency(args, argsPriv);
}

void __cdecl SV_Cmd_TokenizeString(char *text_in)
{
    Cmd_TokenizeStringKernel(text_in, 512 - sv_cmd_argsPrivate.totalUsedArgvPool, &sv_cmd_args, &sv_cmd_argsPrivate);
}

void __cdecl SV_Cmd_EndTokenizedString()
{
    Cmd_EndTokenizedStringKernel(&sv_cmd_args, &sv_cmd_argsPrivate);
}

void __cdecl Cmd_RemoveCommand(const char *cmdName)
{
	if (!cmdName)
		return;

	int previousIndex = -1;
	for (int index = s_cmdRegistryHead, visited = 0;
		index >= 0 && index < s_cmdRegistryCount && visited++ < s_cmdRegistryCount;)
	{
		CmdRegistryEntry &entry = s_cmdRegistry[index];
		const int nextIndex = entry.nextIndex;
		if (entry.active && !strcmp(cmdName, entry.name))
		{
			if (previousIndex < 0)
				s_cmdRegistryHead = nextIndex;
			else
				s_cmdRegistry[previousIndex].nextIndex = nextIndex;
			entry.active = false;
			entry.nextIndex = -1;
			Cmd_RepairCommandList();
			return;
		}
		previousIndex = index;
		index = nextIndex;
	}
}

void __cdecl Cmd_SetAutoComplete(const char *cmdName, const char *dir, const char *ext)
{
    cmd_function_s *cmd; // [esp+0h] [ebp-4h]

    iassert( cmdName );
    iassert( dir );
    iassert( ext );
    cmd = _Cmd_FindCommand(cmdName);
    iassert( cmd );
    iassert( cmd->autoCompleteDir == NULL );
    iassert( cmd->autoCompleteExt == NULL );
	const int registryIndex = Cmd_FindRegistryEntryByNode(cmd);
	if (registryIndex >= 0)
	{
		s_cmdRegistry[registryIndex].autoCompleteDir = dir;
		s_cmdRegistry[registryIndex].autoCompleteExt = ext;
	}
	Cmd_RepairCommandList();
}

void __cdecl Cmd_Shutdown()
{
    cmd_functions = 0;
    sv_cmd_functions = 0;
	s_cmdRegistryCount = 0;
	s_cmdRegistryHead = -1;
	s_cmdRegistryCorruptionReports = 0;
}

void __cdecl Cmd_ForEach(void(__cdecl *callback)(const char *))
{
	if (!callback)
		return;
	Cmd_RepairCommandList();
	for (int index = s_cmdRegistryHead, visited = 0;
		index >= 0 && index < s_cmdRegistryCount && visited++ < s_cmdRegistryCount;
		index = s_cmdRegistry[index].nextIndex)
	{
		const CmdRegistryEntry &entry = s_cmdRegistry[index];
		if (entry.active && Cmd_HasRegisteredName(entry.node, "foreach"))
			callback(entry.name);
	}
}

void __cdecl Cmd_ComErrorCleanup()
{
    int32_t  client; // [esp+0h] [ebp-4h]

    Cmd_ResetArgs(&cmd_args, &cmd_argsPrivate);
    Cmd_ResetArgs(&sv_cmd_args, &sv_cmd_argsPrivate);
    for (client = 0; client < CBUF_LOCAL_CLIENT_COUNT; ++client)
    {
        cmd_insideCBufExecute[client] = 0;
        cmd_wait[client] = 0;
    }
}

void __cdecl Cmd_ExecuteSingleCommand(int32_t  localClientNum, int32_t  controllerIndex, char *text)
{
    const char *arg0; // [esp+20h] [ebp-Ch]
    cmd_function_s *itr; // [esp+28h] [ebp-4h]

    iassert( Sys_IsMainThread() );
    iassert(localClientNum >= 0 && localClientNum < CBUF_LOCAL_CLIENT_COUNT);
    //if (!PbTrapPreExecCmd(text))
    {
        Cmd_TokenizeString(text);
        if (Cmd_Argc())
        {
            cmd_args.localClientNum[cmd_args.nesting] = localClientNum;
            cmd_args.controllerIndex[cmd_args.nesting] = controllerIndex;
#if defined(KISAK_SP) || defined(KISAK_MP)
            Cmd_CheckNotify();
#endif
            arg0 = Cmd_Argv(0);
            const dvar_s *inputDiagnostics = Dvar_FindVar("iw3_inputDiagnostics");
            const bool traceInputDispatch = localClientNum == 0 && inputDiagnostics
                && inputDiagnostics->type == DVAR_TYPE_BOOL && inputDiagnostics->current.enabled
                && (arg0[0] == '+' || arg0[0] == '-' || !I_stricmp(arg0, "gocrouch")
                    || !I_stricmp(arg0, "goprone") || !I_stricmp(arg0, "weapnext"));
            bool inputCommandFound = false;
            bool forwardHandlerNodeVisited = false;
            Cmd_RepairCommandList();
            for (int registryIndex = s_cmdRegistryHead, visited = 0;
                registryIndex >= 0 && registryIndex < s_cmdRegistryCount
                    && visited++ < s_cmdRegistryCount;
                registryIndex = s_cmdRegistry[registryIndex].nextIndex)
            {
                CmdRegistryEntry &registered = s_cmdRegistry[registryIndex];
                itr = registered.node;
                if (!registered.active || !Cmd_HasRegisteredName(itr, "dispatch"))
                    continue;
                if (traceInputDispatch && !I_stricmp(arg0, "+forward")
                    && itr == &IN_ForwardDown_VAR)
                {
                    forwardHandlerNodeVisited = true;
                    Com_Printf(CON_CHANNEL_SYSTEM,
                        "IW3 inputdiag command node: local=0 name=+forward expectedNode=1 function=%d next=%d\n",
                        registered.function ? 1 : 0, registered.nextIndex >= 0 ? 1 : 0);
                }
                if (!I_stricmp(arg0, registered.name))
                {
                    inputCommandFound = true;
                    if (traceInputDispatch)
                        Com_Printf(CON_CHANNEL_SYSTEM,
                            "IW3 inputdiag command resolution: local=0 name=%s found=1 function=%d expectedForwardNode=%d\n",
                            arg0, registered.function ? 1 : 0, itr == &IN_ForwardDown_VAR ? 1 : 0);
                    //prev->next = cmd->next;
                    //cmd->next = cmd_functions;
                    //cmd_functions = cmd;
                    if (registered.function)
                    {
                        if (traceInputDispatch)
                            Com_Printf(CON_CHANNEL_SYSTEM,
                                "IW3 inputdiag command invoke: local=0 name=%s\n", arg0);
                        if (registered.function == Cbuf_AddServerText_f)
                        {
#ifndef KISAK_RADIANT
                            SV_WaitServer();
                            iassert( !com_inServerFrame );
#endif
                            Cmd_ExecuteServerString(text);
                        }
                        else
                        {
                            registered.function();
                        }
                        goto LABEL_26;
                    }
                    break;
                }
            }
            if (traceInputDispatch && !inputCommandFound)
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "IW3 inputdiag command resolution: local=0 name=%s found=0 forwardNodeVisited=%d forwardNodeIsTail=%d\n",
                    arg0, forwardHandlerNodeVisited ? 1 : 0,
                    IN_ForwardDown_VAR.name && !IN_ForwardDown_VAR.next ? 1 : 0);

            //if (!I_strnicmp(text, "pb_", 3))
            //{
            //    if (I_strnicmp(text + 3, "sv_", 3))
            //    {
            //        PbClAddEvent(14, strlen(text) + 1, text);
            //    }
            //    else
            //    {
            //        PbSvAddEvent(14, -1, strlen(text) + 1, text);
            //    }
            //}
            //else
            {
                if (!Dvar_Command() && (!com_sv_running || !com_sv_running->current.enabled || !SV_GameCommand()))
                {
#ifndef KISAK_RADIANT
                    CL_ForwardCommandToServer(localClientNum, text);
                    Cmd_EndTokenizedString();
                    return;
#endif
                }
            }

        }
    LABEL_26:
        Cmd_EndTokenizedString();
    }
}

void __cdecl SV_Cmd_ExecuteString(int32_t  localClientNum, int32_t  controllerIndex, char *text)
{
    Cmd_ExecuteSingleCommand(localClientNum, controllerIndex, text);
}

void __cdecl Cmd_List_f()
{
    const char *match; // [esp+0h] [ebp-Ch]
    int32_t  i; // [esp+4h] [ebp-8h]

    if (Cmd_Argc() <= 1)
        match = 0;
    else
        match = Cmd_Argv(1);
    i = 0;
    Cmd_RepairCommandList();
    for (int index = s_cmdRegistryHead, visited = 0;
        index >= 0 && index < s_cmdRegistryCount && visited++ < s_cmdRegistryCount;
        index = s_cmdRegistry[index].nextIndex)
    {
        const CmdRegistryEntry &entry = s_cmdRegistry[index];
        if (entry.active && Cmd_HasRegisteredName(entry.node, "list")
            && (!match || Com_Filter(match, const_cast<char *>(entry.name), 0)))
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "%s\n", entry.name);
            ++i;
        }
    }
    Com_Printf(CON_CHANNEL_DONT_FILTER, "%i commands\n", i);
}

void __cdecl Cmd_Exec_f()
{
    char *v0; // eax
    const char *v1; // eax
    char *pathname; // [esp+4h] [ebp-4Ch]
    char filename[64]; // [esp+8h] [ebp-48h] BYREF
    int32_t  localClientNum; // [esp+4Ch] [ebp-4h]

    if (Cmd_Argc() == 2)
    {
        v0 = (char *)Cmd_Argv(1);
        I_strncpyz(filename, v0, 64);
        Com_DefaultExtension(filename, 0x40u, ".cfg");
        localClientNum = 0;
        pathname = (char *)Com_GetFilenameSubString(filename);
#ifdef KISAK_MP
        if (I_stricmp(pathname, "config_mp.cfg"))
#elif KISAK_SP
        if (I_stricmp(pathname, "config.cfg"))
#elif defined(KISAK_RADIANT)
        if (I_stricmp(pathname, "config.cfg"))
#endif
        {
            if ((!IsFastFileLoad() || !Cmd_ExecFromFastFile(localClientNum, 0, filename))
                && !Cmd_ExecFromDisk(localClientNum, 0, filename))
            {
                v1 = Cmd_Argv(1);
                Com_PrintError(CON_CHANNEL_ERROR, "couldn't exec %s\n", v1);
            }
        }
        else
        {
            Cmd_ExecFromDisk(localClientNum, 0, filename);
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "exec <filename> : execute a script file\n");
    }
}

char __cdecl Cmd_ExecFromDisk(int32_t  localClientNum, int32_t  controllerIndex, const char *filename)
{
    char *text; // [esp+0h] [ebp-4h] BYREF

    FS_ReadFile(filename, (void **)&text);
    if (!text)
        return 0;
    Com_Printf(CON_CHANNEL_SYSTEM, "execing %s from disk\n", filename);
    Cbuf_ExecuteBuffer(localClientNum, controllerIndex, text);
    FS_FreeFile(text);
    return 1;
}

char __cdecl Cmd_ExecFromFastFile(int32_t  localClientNum, int32_t  controllerIndex, const char *filename)
{
    RawFile *rawfile; // [esp+4h] [ebp-4h]

#ifdef KISAK_MP
    if (!DB_IsMinimumFastFileLoaded())
        return 0;
#elif KISAK_SP
	if (!g_anyFastFileLoaded)
		return 0;
#endif

    rawfile = DB_FindXAssetHeader(ASSET_TYPE_RAWFILE, filename).rawfile;
    if (!rawfile)
        return 0;
    Com_Printf(CON_CHANNEL_SYSTEM, "execing %s from fastfile\n", filename);
    Cbuf_ExecuteBuffer(localClientNum, controllerIndex, (char *)rawfile->buffer);
    return 1;
}

void __cdecl SV_Cmd_ArgvBuffer(int32_t  arg, char *buffer, int32_t  bufferLength)
{
    char *v3; // eax

    v3 = (char *)SV_Cmd_Argv(arg);
    I_strncpyz(buffer, v3, bufferLength);
}

#ifdef KISAK_SP
#include <script/scr_vm.h>
#include <game/g_local.h>

struct CmdScriptNotify
{
    uint16_t command;   // SL stringID, lowercased
    uint16_t notify;    // SL stringID, raw
};

constexpr int CMD_NOTIFY_MAX = 64;

CmdScriptNotify cmd_notify[CMD_NOTIFY_MAX]{ 0 };
int cmd_notifyCount = 0;

void Cmd_RegisterNotification(const char *commandString, const char *notifyString)
{
    uint32_t commandID = SL_GetLowercaseString(commandString, 0);
    uint32_t notifyID  = SL_GetString(notifyString, 0);

    // Already registered? Drop the extra refs and bail.
    for (int i = 0; i < cmd_notifyCount; ++i)
    {
        if (cmd_notify[i].command == commandID && cmd_notify[i].notify == notifyID)
        {
            SL_RemoveRefToString(commandID);
            SL_RemoveRefToString(notifyID);
            return;
        }
    }

    if (cmd_notifyCount >= CMD_NOTIFY_MAX)
    {
        Scr_Error(va("Cannot currently register more than %i commands\n", CMD_NOTIFY_MAX));
        return;
    }

    iassert(commandID == (uint16_t)commandID);
    iassert(notifyID  == (uint16_t)notifyID);

    cmd_notify[cmd_notifyCount].command = (uint16_t)commandID;
    cmd_notify[cmd_notifyCount].notify  = (uint16_t)notifyID;
    ++cmd_notifyCount;
}

void Cmd_CheckNotify()
{
    iassert(Sys_IsMainThread());

    if (cmd_notifyCount == 0)
        return;
    if (cl_paused->current.integer)
        return;

    uint32_t commandID = SL_FindLowercaseString(Cmd_Argv(0));

    if (!commandID)
        return;

    for (int i = 0; i < cmd_notifyCount; ++i)
    {
        if (cmd_notify[i].command == commandID)
            G_AddCommandNotify(cmd_notify[i].notify);
    }
}

void Cmd_LoadNotifications(MemoryFile *memFile)
{
    int count = 0;

    cmd_notifyCount = 0;
    MemFile_ReadData(memFile, 4, (unsigned char *)&count);

    for (int i = 0; i < count; ++i)
    {
        uint32_t commandID = SL_GetString(MemFile_ReadCString(memFile), 0);
        iassert(commandID == (uint16_t)commandID);
        cmd_notify[i].command = (uint16_t)commandID;

        uint32_t notifyID = SL_GetString(MemFile_ReadCString(memFile), 0);
        iassert(notifyID == (uint16_t)notifyID);
        cmd_notify[i].notify = (uint16_t)notifyID;
    }
    cmd_notifyCount = count;
}

void Cmd_SaveNotifications(MemoryFile *memFile)
{
    int count = cmd_notifyCount;
    MemFile_WriteData(memFile, 4, &count);

    for (int i = 0; i < cmd_notifyCount; ++i)
    {
        MemFile_WriteCString(memFile, SL_ConvertToString(cmd_notify[i].command));
        MemFile_WriteCString(memFile, SL_ConvertToString(cmd_notify[i].notify));
    }
}

void Cmd_UnregisterAllNotifications()
{
    iassert(Sys_IsMainThread());

    for (int i = 0; i < cmd_notifyCount; ++i)
    {
        SL_RemoveRefToString(cmd_notify[i].command);
        SL_RemoveRefToString(cmd_notify[i].notify);
    }
    cmd_notifyCount = 0;
}
#endif

#ifdef KISAK_MP
namespace
{
struct IW3CampaignCmdScriptNotify
{
    uint16_t command;
    uint16_t notify;
};

constexpr int IW3_CAMPAIGN_CMD_NOTIFY_MAX = 64;
IW3CampaignCmdScriptNotify iw3CampaignCmdNotify[IW3_CAMPAIGN_CMD_NOTIFY_MAX]{};
int iw3CampaignCmdNotifyCount = 0;
}

void Cmd_RegisterNotification(const char *commandString, const char *notifyString)
{
    if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        return;

    const uint32_t commandID = SL_GetLowercaseString(commandString, 0);
    const uint32_t notifyID = SL_GetString(notifyString, 0);

    for (int i = 0; i < iw3CampaignCmdNotifyCount; ++i)
    {
        if (iw3CampaignCmdNotify[i].command == commandID && iw3CampaignCmdNotify[i].notify == notifyID)
        {
            SL_RemoveRefToString(commandID);
            SL_RemoveRefToString(notifyID);
            return;
        }
    }

    if (iw3CampaignCmdNotifyCount >= IW3_CAMPAIGN_CMD_NOTIFY_MAX)
    {
        Scr_Error(va("Cannot currently register more than %i campaign commands\n", IW3_CAMPAIGN_CMD_NOTIFY_MAX));
        SL_RemoveRefToString(commandID);
        SL_RemoveRefToString(notifyID);
        return;
    }

    iassert(commandID == static_cast<uint16_t>(commandID));
    iassert(notifyID == static_cast<uint16_t>(notifyID));
    iw3CampaignCmdNotify[iw3CampaignCmdNotifyCount++] = {
        static_cast<uint16_t>(commandID), static_cast<uint16_t>(notifyID)
    };
}

void Cmd_CheckNotify()
{
    if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || iw3CampaignCmdNotifyCount == 0)
        return;

    iassert(Sys_IsMainThread());
    const uint32_t commandID = SL_FindLowercaseString(Cmd_Argv(0));
    if (!commandID)
        return;

    for (int i = 0; i < iw3CampaignCmdNotifyCount; ++i)
    {
        if (iw3CampaignCmdNotify[i].command == commandID)
            G_AddIW3CampaignCommandNotify(iw3CampaignCmdNotify[i].notify);
    }
}

void Cmd_UnregisterAllNotifications()
{
    iassert(Sys_IsMainThread());
    for (int i = 0; i < iw3CampaignCmdNotifyCount; ++i)
    {
        SL_RemoveRefToString(iw3CampaignCmdNotify[i].command);
        SL_RemoveRefToString(iw3CampaignCmdNotify[i].notify);
    }
    iw3CampaignCmdNotifyCount = 0;
}

void Cmd_LoadNotifications(MemoryFile *memFile)
{
    if (!memFile)
        Com_Error(ERR_DROP, "Cmd_LoadNotifications: missing save memory file");

    Cmd_UnregisterAllNotifications();
    int count = 0;
    MemFile_ReadData(memFile, sizeof(count), reinterpret_cast<unsigned char *>(&count));
    if (memFile->memoryOverflow || count < 0 || count > IW3_CAMPAIGN_CMD_NOTIFY_MAX)
    {
        Com_Error(ERR_DROP, "Cmd_LoadNotifications: invalid campaign notification count");
        return;
    }

    for (int i = 0; i < count; ++i)
    {
        const char *commandText = MemFile_ReadCString(memFile);
        const char *notifyText = MemFile_ReadCString(memFile);
        if (memFile->memoryOverflow || !commandText || !notifyText)
        {
            Com_Error(ERR_DROP, "Cmd_LoadNotifications: truncated campaign notification record");
            Cmd_UnregisterAllNotifications();
            return;
        }

        const uint32_t commandID = SL_GetLowercaseString(commandText, 0);
        const uint32_t notifyID = SL_GetString(notifyText, 0);
        if (commandID > UINT16_MAX || notifyID > UINT16_MAX)
        {
            SL_RemoveRefToString(commandID);
            SL_RemoveRefToString(notifyID);
            Com_Error(ERR_DROP, "Cmd_LoadNotifications: campaign notification string is out of range");
            Cmd_UnregisterAllNotifications();
            return;
        }
        iw3CampaignCmdNotify[i] = {
            static_cast<uint16_t>(commandID), static_cast<uint16_t>(notifyID)
        };
        ++iw3CampaignCmdNotifyCount;
    }
}

void Cmd_SaveNotifications(MemoryFile *memFile)
{
    if (!memFile)
    {
        Com_Error(ERR_DROP, "Cmd_SaveNotifications: missing save memory file");
        return;
    }
    const int count = iw3CampaignCmdNotifyCount;
    MemFile_WriteData(memFile, sizeof(count), &count);
    for (int i = 0; i < count; ++i)
    {
        MemFile_WriteCString(memFile, SL_ConvertToString(iw3CampaignCmdNotify[i].command));
        MemFile_WriteCString(memFile, SL_ConvertToString(iw3CampaignCmdNotify[i].notify));
    }
}
#endif
