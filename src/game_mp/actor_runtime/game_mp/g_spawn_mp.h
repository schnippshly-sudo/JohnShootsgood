#pragma once

// Actor code is compiled into the unified MP game module, so share its owning
// declarations rather than redeclaring the older two-argument spawn ABI.
#include <game_mp/g_public_mp.h>

void __cdecl G_DuplicateEntityFields(gentity_s *dest, const gentity_s *source);
void __cdecl G_DuplicateScriptFields(gentity_s *dest, const gentity_s *source);
