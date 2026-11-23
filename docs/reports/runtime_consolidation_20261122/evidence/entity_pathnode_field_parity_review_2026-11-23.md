# SP/MP general entity and pathnode field registration review

Scope: direct source table declarations and registration paths for the SP `fields_1` general entity table and `fields_3` pathnode table, compared with MP equivalents at current dirty source HEAD `711f4a7`. This does not claim full accessor semantics or runtime parity.

## General entity

`src/game/g_spawn.cpp:19-36` declares 15 SP names plus a sentinel. `src/game_mp/g_spawn_mp.cpp:174-185` declares the first 10 names plus a sentinel. The shared first ten names have the same field type and callback (`Scr_ReadOnlyField`, `Scr_SetOrigin`, `Scr_SetHealth`, `Scr_SetAngles`, or no callback); offsets differ because `gentity_s` layouts differ. SP-only literal rows are `maxhealth`, `anglelerprate`, and `activator`.

MP's profile-gated additions are separate routes, not rows in that table. `GScr_AddFieldsForEntity` adds actor/sentient field tables for T4 co-op or `MAP_CAPABILITY_HUMAN_ACTORS` when the actor runtime is compiled. Actor registration contains `maxhealth`, but it is an actor-class field with a different owner/access route from SP's general entity field. `G_T4Coop_AddEntityCustomScriptFields` adds `script_linkname`, `script_noteworthy`, and authored custom field names after entity parsing for the T4 co-op/human-actor profiles; arbitrary custom fields are stored in a side table. `GScr_PostLoadScripts` additionally registers the two reserved names for human-actor profiles. These adaptations establish fields available through their intended MP routes, not complete SP entity layout parity.

## Pathnode

SP and MP tables in `src/game/pathnode.cpp:32-44` and `src/game_mp/actor_runtime/game/pathnode.cpp:42-54` declare the same 11 names in the same order. SP calls `GScr_AddFieldsForPathnode` during normal post-load (`src/game/g_scr_main.cpp:940`). MP registers the ordered names in `GScr_PostLoadScripts` only for T4 co-op or `MAP_CAPABILITY_HUMAN_ACTORS` (`src/game_mp/g_scr_main_mp.cpp:5681-5717`). This scope covers T4 Zombies and campaign actor profiles, but does not demonstrate registration in ordinary MP profiles.

The material representation difference is `spawnflags`: SP exposes the short-backed field as `F_SHORT`; MP supplies a getter that calls `Scr_AddInt` and marks the field `F_INT`, while retaining the short offset. Both tables use `Path_GetType` for `type`. The comparison therefore finds matching names/order and mostly matching shapes, with explicit conversion behavior for `spawnflags`; it does not prove all pathnode query/mutation semantics.

## Follow-up

Audit HUD fields and compare entity/pathnode handlers, class maps, and runtime script consumers before grading these as equivalent. This review is a correction to the broad CSV extractor, not a claim that the exhaustive Phase B field/native audit is complete.
