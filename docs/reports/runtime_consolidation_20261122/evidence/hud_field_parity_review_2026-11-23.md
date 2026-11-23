# SP/MP HUD script-field registration review

Scope: `fields_0` and its registration, setter/getter dispatch, and profile-specific data shape in `src/game/g_hudelem.cpp` and `src/game/game_public.h`. This is a static source comparison; it does not prove runtime display parity for all HUD element types.

## Field surface

The HUD field table is shared source compiled for both `KISAK_SP` and `KISAK_MP`. It declares 18 common fields in the same order (`x`, `y`, `z`, `fontscale`, `font`, `alignx`, `aligny`, `horzalign`, `vertalign`, `color`, `alpha`, `label`, `sort`, `foreground`, `hidewhendead`, `hidewheninmenu`, `glowcolor`, `glowalpha`). A `KISAK_MP` conditional adds `archived` as a nineteenth field. `GScr_AddFieldsForHudElems` registers every row without a content-profile guard from `GScr_PostLoadScripts` in both runtime implementations.

`HEOFS` derives each field offset from the profile's `game_hudelem_s`. MP stores `elem`, `clientNum`, `team`, and `archived`; SP stores only `elem`. The field metadata structure is shared. The extra MP-only name is intentional to its MP HUD storage/network lifecycle, but it remains an interface difference for SP scripts that might attempt to use `archived`.

## Semantics visible in source

Most rows use common generic or field-specific handlers. One concrete behavioral difference is `label`: `HudElem_SetLocalizedString` accepts a numeric input and uses `Scr_GetIString` for MP, while SP constructs a message string with `Scr_ConstructMessageString`; matching registration names and setter symbol do not establish equivalent argument semantics. MP also initializes `fontScale` to 1 for T4/co-op and IW3 campaign sessions, but to 0 for ordinary CoD4 MP; SP initializes it to 1. These are explicit profile policy/format adaptations, not field registration differences.

Follow-up parity work should compare the shared HUD helper bodies and client replication/update paths against SP behavior for campaign HUD usages, including localized labels, archival lifetime, element allocation limits, timing, and interpolation. This table review is not a blanket HUD-equivalence grade.
