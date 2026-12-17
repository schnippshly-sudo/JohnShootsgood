#include <universal/q_shared.h>
#include "database.h"

void __cdecl Load_ScriptStringCustom(uint16_t *var)
{
#if defined(_M_X64)
    if (*var >= varXAssetList->stringList.count || !varXAssetList->stringList.strings)
        Com_Error(ERR_DROP, "Invalid IW3 script string index %u", static_cast<unsigned>(*var));
#endif
    *var = static_cast<uint16_t>(reinterpret_cast<uintptr_t>(varXAssetList->stringList.strings[*var]));
}

void __cdecl Mark_ScriptStringCustom(uint16_t *var)
{
    if (*var)
        SL_AddUser(*var, 4u);
}

