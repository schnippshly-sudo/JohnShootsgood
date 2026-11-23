# CoD4 War Pig Script Dependency Audit

Generated 2026-11-20T17:44:37.252Z. This is a read-only source/registry preflight, not proof of script-link or runtime behavior.

## Load roots and dependency closure

`GScr_LoadScripts()` loads `codescripts/delete`, `codescripts/struct`, `maps/bog_b`, and the CoD4 human animscript table before the deferred map `main()` runs. This audit expands literal `#include` directives and namespace-qualified `path::function` references from those roots.

- Root GSC scripts: 25 (animscripts/combat, animscripts/concealment_crouch, animscripts/concealment_prone, animscripts/concealment_stand, animscripts/cover_arrival, animscripts/cover_crouch, animscripts/cover_left, animscripts/cover_prone, animscripts/cover_right, animscripts/cover_stand, animscripts/cover_wide_left, animscripts/cover_wide_right, animscripts/death, animscripts/flashed, animscripts/grenade_cower, animscripts/grenade_return_throw, animscripts/init, animscripts/move, animscripts/pain, animscripts/react, animscripts/scripted, animscripts/stop, codescripts/delete, codescripts/struct, maps/bog_b)
- Retail GSC files found in closure: 109
- Missing required dependency paths: 0. Missing optional animscript paths: 1 (animscripts/react).
- Distinct `#using_animtree` names: 5 (animated_props, desert_props, generic_human, script_model, vehicles)
- Dynamic script-load expressions found: 0

Dependency files:

- `animscripts/animmode.gsc`
- `animscripts/battlechatter.gsc`
- `animscripts/battlechatter_ai.gsc`
- `animscripts/combat.gsc`
- `animscripts/combat_utility.gsc`
- `animscripts/concealment_crouch.gsc`
- `animscripts/concealment_prone.gsc`
- `animscripts/concealment_stand.gsc`
- `animscripts/corner.gsc`
- `animscripts/cover_arrival.gsc`
- `animscripts/cover_behavior.gsc`
- `animscripts/cover_crouch.gsc`
- `animscripts/cover_left.gsc`
- `animscripts/cover_prone.gsc`
- `animscripts/cover_right.gsc`
- `animscripts/cover_stand.gsc`
- `animscripts/cover_wall.gsc`
- `animscripts/cover_wide_left.gsc`
- `animscripts/cover_wide_right.gsc`
- `animscripts/cqb.gsc`
- `animscripts/death.gsc`
- `animscripts/face.gsc`
- `animscripts/first_frame.gsc`
- `animscripts/flashed.gsc`
- `animscripts/grenade_cower.gsc`
- `animscripts/grenade_return_throw.gsc`
- `animscripts/init.gsc`
- `animscripts/look.gsc`
- `animscripts/melee.gsc`
- `animscripts/move.gsc`
- `animscripts/pain.gsc`
- `animscripts/predict.gsc`
- `animscripts/run.gsc`
- `animscripts/scripted.gsc`
- `animscripts/setposemovement.gsc`
- `animscripts/shared.gsc`
- `animscripts/shoot_behavior.gsc`
- `animscripts/squadmanager.gsc`
- `animscripts/stop.gsc`
- `animscripts/utility.gsc`
- `animscripts/walk.gsc`
- `animscripts/weaponlist.gsc`
- `codescripts/character.gsc`
- `codescripts/delete.gsc`
- `codescripts/struct.gsc`
- `common_scripts/utility.gsc`
- `maps/_ambient.gsc`
- `maps/_anim.gsc`
- `maps/_animatedmodels.gsc`
- `maps/_arcademode.gsc`
- `maps/_art.gsc`
- `maps/_autosave.gsc`
- `maps/_cagedchickens.gsc`
- `maps/_cheat.gsc`
- `maps/_colors.gsc`
- `maps/_compass.gsc`
- `maps/_createfx.gsc`
- `maps/_createfxmenu.gsc`
- `maps/_damagefeedback.gsc`
- `maps/_debug.gsc`
- `maps/_destructible.gsc`
- `maps/_destructible_types.gsc`
- `maps/_detonategrenades.gsc`
- `maps/_endmission.gsc`
- `maps/_equalizer.gsc`
- `maps/_friendlyfire.gsc`
- `maps/_fx.gsc`
- `maps/_gameskill.gsc`
- `maps/_global_fx.gsc`
- `maps/_helicopter_ai.gsc`
- `maps/_helicopter_globals.gsc`
- `maps/_hiding_door.gsc`
- `maps/_hud.gsc`
- `maps/_hud_util.gsc`
- `maps/_intelligence.gsc`
- `maps/_interactive_objects.gsc`
- `maps/_introscreen.gsc`
- `maps/_lights.gsc`
- `maps/_load.gsc`
- `maps/_loadout.gsc`
- `maps/_m1a1.gsc`
- `maps/_mg_penetration.gsc`
- `maps/_mgturret.gsc`
- `maps/_mi17.gsc`
- `maps/_mi17_noai.gsc`
- `maps/_mig29.gsc`
- `maps/_mortar.gsc`
- `maps/_names.gsc`
- `maps/_patrol.gsc`
- `maps/_quotes.gsc`
- `maps/_seaknight.gsc`
- `maps/_shellshock.gsc`
- `maps/_shutter.gsc`
- `maps/_spawner.gsc`
- `maps/_t72.gsc`
- `maps/_treadfx.gsc`
- `maps/_utility.gsc`
- `maps/_utility_code.gsc`
- `maps/_vehicle.gsc`
- `maps/_vehicle_aianim.gsc`
- `maps/_vehicledrive.gsc`
- `maps/_vehiclenames.gsc`
- `maps/_vehicletypes.gsc`
- `maps/bog_b.gsc`
- `maps/bog_b_amb.gsc`
- `maps/bog_b_anim.gsc`
- `maps/bog_b_fx.gsc`
- `maps/createart/bog_b_art.gsc`
- `maps/createfx/bog_b_fx.gsc`

Dynamic-load sites (review manually; a script-computed name is not statically resolved here):

- None found by the literal loader-call scan.

## Registry resolution chains

- SP globals: `Scr_GetFunction` → `Sentient_GetFunction` → `BuiltIn_GetFunction`.
- MP globals: campaign-specific `Scr_GetFunction` dispatch plus MP `Scr_GetFunction` and `BuiltIn_GetFunction`; no SP sentient-global fallback is present in this chain.
- SP methods: `Actor_GetMethod` → `Sentient_GetMethod` → `Player_GetMethod` → `ScriptEnt_GetMethod` → `ScriptVehicle_GetMethod` → `HudElem_GetMethod` → `BuiltIn_GetMethod`.
- MP methods: direct campaign/T4 dispatch → Player_GetMethod → ScriptEnt_GetMethod → HudElem_GetMethod → Helicopter_GetMethod → BuiltIn_GetMethod; CoD4 campaign adds an MP Actor_GetMethod fallback. MP has no SP Sentient_GetMethod or ScriptVehicle_GetMethod fallback.

## Actor, sentient, animation, and turret coverage

- Actor: CoD4 campaign has a scoped Actor_GetMethod fallback into the MP actor runtime; actor methods are checked separately from generic entity methods.
- Sentient: MP has no Sentient_GetMethod or Sentient_GetFunction fallback. Threat-bias and sentience globals use explicit campaign adapters; any other SP sentient-only method needs its own MP-safe adapter.
- Vehicle: MP already exposes MP-supported vehicle methods through Helicopter_GetMethod (including shared handlers such as setspeed, setvehgoalpos, and turret targeting). The larger CoD4 SP ScriptVehicle_GetMethod table also contains path-graph and player-control methods that have no MP implementation; the inventory identifies those individual retail callsites.
- Animation: campaign methods from the shared XAnim adapter table are routed only on CoD4 campaign maps. Scripted actor animation methods have separate handlers; animrelative remains a T4-only unsupported route.
- Turret/cover campaign methods currently registered: canuseturret, clearturrettarget, findbestcovernode, getturret, getturretowner, getturrettarget, isfiringturret, isingoal, maketurretunusable, maketurretusable, setturretignoregoals, setturrettargetent, shootturret, startfiring, stopfiring, stopuseturret, usecovernode, useturret.

Provider counts below are collected from the tables and direct lookup branches named in those chains. A registry hit means only that name lookup resolves; it does not establish equivalent runtime behavior.

- SP global names: 269; MP global names: 288; campaign-gated globals: 40.
- SP method names: 352; MP method/provider names: 419; campaign-routed methods: 83; T4-only methods: 47.
- Recognized static call candidates (includes script-defined names; parser ambiguity remains): 3620 global names and 790 entity-method names. This is a candidate count, not an exhaustive list of valid GSC calls.

## CoD4 native compatibility review inventory

This inventory combines names from historical MP compiler errors with reachable CoD4 SP-native calls whose current MP path is campaign-specific, T4-only, missing, or an actor fallback. `P1` means the current route is missing or points at an unsupported stub; `P2` means the name resolves but its CoD4 behavior still needs runtime/semantic confirmation.

| Symbol | Type | Evidence | SP implementation | Current MP campaign availability | Retail dependency callsites | Priority | Proposed solution |
|---|---|---|---|---|---|---|---|
| `assertex` | `global` | `compiler-observed` | `Scr_GetFunction` | `MP generic` | `animscripts/cover_arrival.gsc:1591, animscripts/death.gsc:289, animscripts/death.gsc:568, animscripts/death.gsc:596` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `badplace_arc` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/_vehicle.gsc:3767` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `badplace_brush` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/bog_b.gsc:1693` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `badplace_cylinder` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter` | `maps/_load.gsc:682, maps/_vehicle.gsc:3768, maps/_vehicle.gsc:5950, animscripts/combat_utility.gsc:1588` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `badplace_delete` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter` | `maps/bog_b.gsc:1712, animscripts/combat_utility.gsc:1595, maps/_destructible.gsc:1114` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `bulletSpread` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `animscripts/utility.gsc:1458` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `bullettracepassed` | `global` | `compiler-observed` | `Scr_GetFunction` | `MP generic` | `maps/_spawner.gsc:3146, maps/_spawner.gsc:4076, animscripts/look.gsc:95` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `canspawnturret` | `global` | `compiler-observed` | `Scr_GetFunction` | `MP generic` | `animscripts/cover_wall.gsc:29` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `changelevel` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (IW3Campaign_ChangeLevel)` | `maps/_load.gsc:1810, maps/_endmission.gsc:117, maps/_endmission.gsc:123, maps/_endmission.gsc:129` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `cinematicingamesync` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/_introscreen.gsc:525, maps/_introscreen.gsc:555, maps/_introscreen.gsc:583, maps/_introscreen.gsc:695` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `commitSave` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/_autosave.gsc:186, maps/_autosave.gsc:288` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `createthreatbiasgroup` | `global` | `compiler-observed` | `Sentient_GetFunction` | `campaign adapter (T4Coop_CreateThreatBiasGroup)` | `maps/_utility.gsc:4880` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getAiArray` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (IW3Campaign_GetAIArray)` | `maps/bog_b.gsc:131, maps/bog_b.gsc:318, maps/bog_b.gsc:345, maps/bog_b.gsc:377` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getaispeciesarray` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (T4Coop_GetAISpeciesArray)` | `maps/_utility.gsc:2785, maps/_utility.gsc:2786, maps/_autosave.gsc:437, maps/_debug.gsc:1080` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getAllNodes` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (T4Coop_GetAllNodes)` | `maps/_load.gsc:1312, maps/_spawner.gsc:1857, animscripts/battlechatter.gsc:2624, maps/_debug.gsc:44` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getallvehiclenodes` | `global` | `static closure candidate` | `Scr_GetFunction` | `T4-only route (T4Coop_GetAllVehicleNodes)` | `maps/_vehicle.gsc:2754, maps/_vehicle.gsc:3089` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `getdebugdvar` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (T4Coop_GetDebugDvar)` | `animscripts/cover_arrival.gsc:1600, animscripts/death.gsc:150, animscripts/init.gsc:570, animscripts/init.gsc:601` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getDebugDvarInt` | `global` | `static closure candidate` | `Scr_GetFunction` | `campaign adapter (T4Coop_GetDebugDvarInt)` | `animscripts/pain.gsc:945, animscripts/pain.gsc:968, animscripts/utility.gsc:429, animscripts/utility.gsc:435` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getdifficulty` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (T4Coop_GetDifficulty)` | `maps/_vehicle.gsc:3210, maps/_vehicle_aianim.gsc:1643, maps/_mgturret.gsc:877, maps/_mgturret.gsc:926` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getdvarint` | `global` | `compiler-observed` | `Scr_GetFunction` | `MP generic` | `animscripts/death.gsc:114, animscripts/init.gsc:273, animscripts/init.gsc:297, animscripts/pain.gsc:60` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getKeyBinding` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/_gameskill.gsc:2070` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `getnode` | `global` | `static closure candidate` | `Scr_GetFunction` | `campaign adapter (T4Coop_GetNode)` | `maps/bog_b.gsc:965, maps/bog_b.gsc:966, maps/bog_b.gsc:1426, maps/bog_b.gsc:1593` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getnodearray` | `global` | `static closure candidate` | `Scr_GetFunction` | `campaign adapter (T4Coop_GetNodeArray)` | `maps/bog_b.gsc:2060, maps/_load.gsc:252, maps/_load.gsc:253, maps/_spawner.gsc:1352` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `GetReflectionLocs` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter` | `maps/_debug.gsc:831` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getSpawnerArray` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (T4Coop_GetSpawnerArray)` | `maps/bog_b.gsc:179, maps/_utility.gsc:5897, maps/_vehicle.gsc:2974, maps/_spawner.gsc:114` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `GetSpawnerTeamArray` | `global` | `static closure candidate` | `Scr_GetFunction` | `campaign adapter (IW3Campaign_GetSpawnerTeamArray)` | `maps/bog_b.gsc:130, maps/_load.gsc:3164` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getstartangles` | `global` | `static closure candidate` | `Scr_GetFunction` | `campaign adapter (T4Coop_GetStartAngles)` | `maps/_anim.gsc:852, maps/_anim.gsc:2654, maps/_anim.gsc:2660, maps/_vehicle.gsc:4559` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getStartOrigin` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (T4Coop_GetStartOrigin)` | `maps/_anim.gsc:851, maps/_anim.gsc:1553, maps/_anim.gsc:1596, maps/_anim.gsc:1615` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getThreatBias` | `global` | `static closure candidate` | `Sentient_GetFunction` | `campaign adapter (T4Coop_GetThreatBias)` | `maps/_helicopter_globals.gsc:223, animscripts/combat_utility.gsc:586, maps/_debug.gsc:1851, maps/_debug.gsc:1852` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getVehicleNode` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/bog_b.gsc:329, maps/bog_b.gsc:360, maps/bog_b.gsc:363, maps/bog_b.gsc:490` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `getWeaponClipModel` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (T4Coop_GetWeaponClipModel)` | `animscripts/init.gsc:38, animscripts/shared.gsc:1437, animscripts/weaponlist.gsc:206, animscripts/weaponlist.gsc:225` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `giveachievement` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/_utility.gsc:8371` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `isAI` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (GScr_IsAI)` | `maps/_utility.gsc:1432, maps/_utility.gsc:1449, maps/_utility.gsc:4587, maps/_utility.gsc:6860` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `isarray` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `animscripts/utility.gsc:2406` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `IsGodMode` | `global` | `static closure candidate` | `Scr_GetFunction` | `T4-only route (T4Coop_IsGodMode)` | `maps/_gameskill.gsc:2103` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `issaverecentlyloaded` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (IW3Campaign_IsSaveRecentlyLoaded)` | `maps/_autosave.gsc:156, maps/_autosave.gsc:252, maps/_cheat.gsc:43` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `issavesuccessful` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/_autosave.gsc:202, maps/_autosave.gsc:345` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `issentient` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (IW3Campaign_IsSentient)` | `animscripts/combat.gsc:681, maps/_utility.gsc:1558, maps/_utility.gsc:1564, maps/_utility.gsc:1575` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `isturretactive` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter` | `maps/_mgturret.gsc:846` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `isValidEnemy` | `global` | `compiler-observed` | `script-defined` | `script-defined` | `animscripts/combat.gsc:1735, animscripts/cover_arrival.gsc:170, animscripts/cover_arrival.gsc:546, animscripts/cover_arrival.gsc:735` | `P2` | `Keep the loaded GSC function binding and verify the receiver and arguments at its retail callsite.` |
| `magicBullet` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter` | `maps/_helicopter_globals.gsc:479` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `missionfailed` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (IW3Campaign_MissionFailed)` | `maps/_utility.gsc:4418, animscripts/weaponlist.gsc:239, maps/_arcademode.gsc:269` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `missionsuccess` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (IW3Campaign_MissionSuccess)` | `maps/_endmission.gsc:98, maps/_endmission.gsc:111, maps/_arcademode.gsc:1473` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `precachevehicle` | `global` | `static closure candidate` | `Scr_GetFunction` | `T4-only route (T4Coop_PrecacheVehicle)` | `maps/_vehicle.gsc:5182` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `println` | `global` | `compiler-observed` | `Scr_GetFunction` | `MP generic` | `maps/bog_b.gsc:1773, animscripts/combat.gsc:84, animscripts/combat.gsc:170, animscripts/combat.gsc:1365` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `saveGame` | `global` | `static closure candidate` | `Scr_GetFunction` | `T4-only route (T4Coop_ScrSaveGame)` | `maps/_utility.gsc:609, maps/_load.gsc:3281, maps/_autosave.gsc:48, maps/_introscreen.gsc:529` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `saveGameNoCommit` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/_autosave.gsc:151, maps/_autosave.gsc:153, maps/_autosave.gsc:242` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setblur` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/_utility.gsc:6984, maps/_gameskill.gsc:1318, maps/_gameskill.gsc:1320` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setdebugangles` | `global` | `static closure candidate` | `Scr_GetFunction` | `campaign adapter` | `maps/_debug.gsc:1204` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setdebugorigin` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter` | `maps/_debug.gsc:1205` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setIgnoreMeGroup` | `global` | `static closure candidate` | `Sentient_GetFunction` | `T4-only route (T4Coop_SetIgnoreMeGroup)` | `maps/_utility.gsc:5316, maps/_utility.gsc:5317` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setMissionDvar` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (IW3Campaign_SetMissionDvar)` | `maps/_endmission.gsc:195, maps/_endmission.gsc:384, maps/_endmission.gsc:385, maps/_endmission.gsc:390` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setsaveddvar` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (IW3Campaign_SetSavedDvar)` | `maps/bog_b.gsc:10, maps/_utility.gsc:7493, maps/_utility.gsc:7497, maps/_utility.gsc:8365` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setSunLight` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/_utility.gsc:79, maps/_utility.gsc:82` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setthreatbias` | `global` | `static closure candidate` | `Sentient_GetFunction` | `campaign adapter (T4Coop_SetThreatBias)` | `maps/_utility.gsc:4903, maps/_utility.gsc:6074, maps/_utility.gsc:6075` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `settimescale` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (T4Coop_SetTimeScale)` | `maps/_load.gsc:3245, maps/_cheat.gsc:444, maps/_cheat.gsc:453, maps/_cheat.gsc:507` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `spawnVehicle` | `global` | `static closure candidate` | `Scr_GetFunction` | `missing` | `maps/_vehicle.gsc:1430, maps/_vehicle.gsc:2764, maps/_vehicle.gsc:2766` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `threatbiasgroupexists` | `global` | `static closure candidate` | `Sentient_GetFunction` | `campaign adapter (T4Coop_ThreatBiasGroupExists)` | `maps/_utility.gsc:5314, maps/_utility.gsc:5315` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `UpdateGamerProfile` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter (IW3Campaign_UpdateGamerProfile)` | `maps/_endmission.gsc:80, maps/_arcademode.gsc:1927, maps/_intelligence.gsc:148` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `WeaponFightDist` | `global` | `compiler-observed` | `Scr_GetFunction` | `campaign adapter` | `animscripts/init.gsc:330` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `AddVehicleToCompass` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `missing` | `maps/_vehicle.gsc:3979` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `allowCrouch` | `method` | `static closure candidate` | `Player_GetMethod` | `T4-only stub/unsupported (T4_UnsupportedStancePermission)` | `maps/_load.gsc:1236, maps/_load.gsc:1261, maps/_load.gsc:1263, maps/_load.gsc:3124` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `allowMelee` | `method` | `compiler-observed` | `Player_GetMethod` | `campaign adapter (IW3Campaign_AllowMelee)` | `maps/_cheat.gsc:368, maps/_cheat.gsc:374` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `allowProne` | `method` | `static closure candidate` | `Player_GetMethod` | `T4-only stub/unsupported (T4_UnsupportedStancePermission)` | `maps/_load.gsc:1235, maps/_load.gsc:1266, maps/_load.gsc:1268, maps/_load.gsc:3123` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `allowStand` | `method` | `static closure candidate` | `Player_GetMethod` | `T4-only stub/unsupported (T4_UnsupportedStancePermission)` | `maps/_load.gsc:1237, maps/_shellshock.gsc:56, maps/_shellshock.gsc:71` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `animscripted` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_AnimScripted)` | `maps/_anim.gsc:645, maps/_anim.gsc:862, maps/_vehicle.gsc:577, maps/_vehicle.gsc:4630` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `attachPath` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `missing` | `maps/bog_b.gsc:330, maps/bog_b.gsc:361, maps/_vehicle.gsc:1093, maps/_vehicle.gsc:2767` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `canSee` | `method` | `compiler-observed` | `not found` | `campaign actor fallback` | `animscripts/combat.gsc:774, animscripts/combat.gsc:792, animscripts/combat.gsc:1088, animscripts/combat.gsc:1300` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `canuseturret` | `method` | `compiler-observed` | `not found` | `campaign adapter (IW3Campaign_CanUseTurret)` | `maps/_mgturret.gsc:859` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `ChangeFontScaleOverTime` | `method` | `compiler-observed` | `HudElem_GetMethod` | `campaign adapter (HECmd_IW3CampaignChangeFontScaleOverTime)` | `maps/_gameskill.gsc:1574, maps/_arcademode.gsc:1348, maps/_arcademode.gsc:1355, maps/_arcademode.gsc:2241` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `checkCoverExitPosWithPath` | `method` | `compiler-observed` | `not found` | `campaign adapter (IW3Campaign_CheckCoverExitPosWithPath)` | `animscripts/cover_arrival.gsc:1417` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `clearanim` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:188, animscripts/combat.gsc:219, animscripts/combat.gsc:222, animscripts/combat.gsc:223` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `cleartargetentity` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_ClearTurretTargetEntity)` | `maps/_spawner.gsc:2377, maps/_mgturret.gsc:180, maps/_mgturret.gsc:604, maps/_mgturret.gsc:758` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `clearTurretTarget` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `campaign adapter (IW3Campaign_ClearTurretTarget)` | `maps/bog_b.gsc:585, maps/bog_b.gsc:605, maps/bog_b.gsc:761, maps/bog_b.gsc:1269` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `connectpaths` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_ConnectPaths)` | `maps/bog_b.gsc:978, maps/bog_b.gsc:1096, maps/_utility.gsc:1836, maps/_utility.gsc:1874` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `deactivateeq` | `method` | `static closure candidate` | `Player_GetMethod` | `missing` | `maps/_ambient.gsc:216, maps/_ambient.gsc:223` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `disconnectPaths` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_DisconnectPaths)` | `maps/bog_b.gsc:962, maps/bog_b.gsc:1100, maps/_utility.gsc:1876, maps/_vehicle.gsc:1114` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `dodamage` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_DoDamage)` | `maps/bog_b.gsc:1334, maps/bog_b.gsc:1339, animscripts/pain.gsc:707, animscripts/pain.gsc:785` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `dontInterpolate` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `missing` | `maps/_vehicle.gsc:4720` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `dospawn` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_DoSpawn)` | `maps/_utility.gsc:6291, maps/_utility.gsc:6919, maps/_vehicle.gsc:439, maps/_spawner.gsc:367` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `enablehealthshield` | `method` | `compiler-observed` | `Player_GetMethod` | `campaign adapter (IW3Campaign_EnableHealthShield)` | `maps/_vehicle.gsc:1791, maps/_vehicle.gsc:1796, maps/_vehicledrive.gsc:238, maps/_vehicledrive.gsc:245` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `EnableInvulnerability` | `method` | `compiler-observed` | `Player_GetMethod` | `campaign adapter (T4_EnableInvulnerability)` | `maps/_endmission.gsc:41, maps/_arcademode.gsc:2079` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `eqoff` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_EqOff)` | `maps/_load.gsc:2068, maps/_load.gsc:2137, maps/_load.gsc:2200, maps/_spawner.gsc:1001` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `eqOn` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_EqOn)` | `maps/_load.gsc:2117, maps/_load.gsc:2167, maps/_load.gsc:2195` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `freevehicle` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `missing` | `maps/_vehicle.gsc:1929, maps/_vehicle.gsc:1994` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `getAnimTime` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/cover_arrival.gsc:1218, animscripts/move.gsc:98, animscripts/move.gsc:109, maps/_vehicle.gsc:2820` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getAttachPos` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `missing` | `maps/_vehicle.gsc:4664` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `GetClosestEnemySqDist` | `method` | `static closure candidate` | `Sentient_GetMethod` | `campaign actor fallback` | `animscripts/combat_utility.gsc:18, animscripts/melee.gsc:234` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getCurrentWeaponClipAmmo` | `method` | `static closure candidate` | `Player_GetMethod` | `missing` | `animscripts/combat_utility.gsc:1691` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `GetDebugEye` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `missing` | `animscripts/utility.gsc:1187` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `getEntNum` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_GetEntNum)` | `animscripts/cover_arrival.gsc:375, animscripts/cover_arrival.gsc:970, animscripts/cover_arrival.gsc:978, animscripts/cover_arrival.gsc:986` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getKeepWeapons` | `method` | `compiler-observed` | `script-defined` | `script-defined` | `maps/_endmission.gsc:117, maps/_endmission.gsc:123, maps/_endmission.gsc:129, maps/_endmission.gsc:137` | `P2` | `Keep the loaded GSC function binding and verify the receiver and arguments at its retail callsite.` |
| `getLightColor` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `missing` | `maps/_lights.gsc:367` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `getLightIntensity` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `T4-only route (T4Coop_GetLightIntensity)` | `maps/_lights.gsc:39, maps/_lights.gsc:87, maps/_lights.gsc:180, maps/_lights.gsc:268` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `GetPlayerViewHeight` | `method` | `static closure candidate` | `Player_GetMethod` | `missing` | `maps/_utility.gsc:7360` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `getshootatpos` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_GetShootAtPosition)` | `animscripts/combat.gsc:792, animscripts/combat.gsc:792, animscripts/combat.gsc:1462, animscripts/cover_arrival.gsc:187` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getTagOrigin` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `MP provider` | `maps/bog_b.gsc:161, maps/bog_b.gsc:1649, maps/bog_b.gsc:1650, animscripts/combat.gsc:160` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getthreatbiasgroup` | `method` | `static closure candidate` | `Sentient_GetMethod` | `campaign adapter (T4Coop_GetThreatBiasGroup)` | `maps/_utility.gsc:4871, maps/_utility.gsc:4894, maps/_helicopter_globals.gsc:223, animscripts/combat_utility.gsc:583` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getturret` | `method` | `compiler-observed` | `not found` | `campaign adapter (IW3Campaign_GetTurret)` | `maps/_vehicle_aianim.gsc:1649, animscripts/battlechatter.gsc:613` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getturretowner` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_GetTurretOwner)` | `maps/_spawner.gsc:1652, maps/_mgturret.gsc:954, maps/_mgturret.gsc:1013, maps/_mgturret.gsc:1013` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getturrettarget` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_GetTurretTarget)` | `maps/_mgturret.gsc:1034, maps/_mgturret.gsc:1079` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getVehicleOwner` | `method` | `compiler-observed` | `ScriptVehicle_GetMethod` | `campaign adapter (IW3Campaign_GetVehicleOwner)` | `maps/_friendlyfire.gsc:96, maps/_vehicledrive.gsc:34` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `getwheelsurface` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `missing` | `maps/_vehicle.gsc:3831` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `isFiring` | `method` | `static closure candidate` | `Player_GetMethod` | `T4-only route (T4_IsFiring)` | `maps/_autosave.gsc:371` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `isFiringTurret` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_IsFiringTurret)` | `maps/_mgturret.gsc:245` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `isingoal` | `method` | `compiler-observed` | `not found` | `campaign adapter (ActorCmd_IsInGoal)` | `animscripts/combat.gsc:1080, animscripts/utility.gsc:1272, animscripts/combat_utility.gsc:1553, animscripts/melee.gsc:309` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `isMeleeing` | `method` | `static closure candidate` | `Player_GetMethod` | `T4-only route (T4_IsMeleeing)` | `maps/_autosave.gsc:359` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `isthrowinggrenade` | `method` | `static closure candidate` | `Player_GetMethod` | `T4-only route (T4_IsThrowingGrenade)` | `maps/_load.gsc:909, maps/_load.gsc:912, maps/_autosave.gsc:365` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `isTurretReady` | `method` | `compiler-observed` | `ScriptVehicle_GetMethod` | `MP provider` | `maps/_vehicledrive.gsc:295, maps/_vehicledrive.gsc:303` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `iswaitingonsound` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `missing` | `maps/_utility.gsc:2050` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `joltbody` | `method` | `compiler-observed` | `ScriptVehicle_GetMethod` | `MP provider` | `maps/_vehicle.gsc:5988, maps/_interactive_objects.gsc:960` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `magicGrenadeManual` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_MagicGrenadeManual)` | `animscripts/pain.gsc:1136, maps/_spawner.gsc:4775, animscripts/combat_utility.gsc:1376, maps/_cheat.gsc:189` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `makefakeai` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_MakeFakeAI)` | `maps/_spawner.gsc:4549, maps/_vehicle_aianim.gsc:1756` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `maketurretunusable` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_MakeTurretUnusable)` | `maps/_vehicle.gsc:3209, maps/_mgturret.gsc:1939` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `maketurretusable` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_MakeTurretUsable)` | `maps/_mgturret.gsc:1948, animscripts/cover_wall.gsc:527` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `makevehicleunusable` | `method` | `compiler-observed` | `ScriptVehicle_GetMethod` | `MP provider` | `maps/_vehicledrive.gsc:21` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `notifyOnCommand` | `method` | `compiler-observed` | `Player_GetMethod` | `campaign adapter (IW3Campaign_NotifyOnCommand)` | `maps/_cheat.gsc:295, maps/_cheat.gsc:296` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `playerlinkto` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `T4-only stub/unsupported (T4Coop_UnsupportedPlayerLink)` | `maps/_utility.gsc:6653, maps/_utility.gsc:6658, maps/_utility.gsc:6663, maps/_utility.gsc:6667` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `playerlinktoabsolute` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign stub/unsupported (IW3Campaign_UnsupportedPlayerLink)` | `maps/_debug.gsc:1540` | `P2` | `Implement a real MP absolute-link adapter with camera/rotation semantics; the SP handler cannot be copied because MP lacks its link-angle state.` |
| `playerlinktodelta` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `T4-only stub/unsupported (T4Coop_UnsupportedPlayerLink)` | `maps/_utility.gsc:6724, maps/_utility.gsc:6729, maps/_utility.gsc:6734, maps/_utility.gsc:6738` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `RemoveVehicleFromCompass` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `missing` | `maps/_vehicle.gsc:3987` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `restoredefaultdroppitch` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_RestoreDefaultDropPitch)` | `maps/_mgturret.gsc:1347, maps/_mgturret.gsc:1401, maps/_mgturret.gsc:1778` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setanim` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:220, animscripts/combat.gsc:221, animscripts/combat.gsc:1212, animscripts/combat.gsc:1229` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setanimknob` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:1153, maps/_anim.gsc:452, maps/_anim.gsc:2334, animscripts/setposemovement.gsc:764` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setAnimKnobAll` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:1132, animscripts/cover_prone.gsc:55, animscripts/cover_prone.gsc:305, animscripts/pain.gsc:631` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setAnimKnobAllRestart` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:1382, animscripts/cover_arrival.gsc:1531, animscripts/cover_prone.gsc:292, animscripts/cover_wall.gsc:59` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setAnimKnobLimited` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:247, animscripts/combat.gsc:248, animscripts/combat.gsc:249, animscripts/combat.gsc:250` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setanimknobrestart` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `maps/_anim.gsc:2219, maps/_anim.gsc:2307, maps/_anim.gsc:2348` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setAnimLimited` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:1138, animscripts/combat.gsc:1148, animscripts/combat.gsc:1200, animscripts/combat.gsc:1217` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setanimrestart` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:1478, animscripts/cover_arrival.gsc:1263, maps/_utility.gsc:7154, maps/_utility.gsc:7160` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setanimtime` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `maps/_anim.gsc:2776, maps/_vehicle.gsc:2906, maps/_vehicle_aianim.gsc:1032, maps/_cagedchickens.gsc:22` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setdefaultdroppitch` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_SetDefaultDropPitch)` | `maps/_vehicle_aianim.gsc:1639, maps/_mgturret.gsc:1940, animscripts/cover_wall.gsc:528` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setenginevolume` | `method` | `compiler-observed` | `ScriptVehicle_GetMethod` | `missing` | `maps/_vehicle.gsc:5901, maps/_vehicle.gsc:5915, maps/_vehicle.gsc:5927, maps/_vehicle.gsc:5936` | `P1` | `Add a campaign vehicle-method adapter using the MP vehicle representation.` |
| `seteq` | `method` | `static closure candidate` | `Player_GetMethod` | `missing` | `maps/_ambient.gsc:214` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `seteqlerp` | `method` | `static closure candidate` | `Player_GetMethod` | `missing` | `maps/_ambient.gsc:466, maps/_ambient.gsc:496` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setFlaggedAnim` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `maps/bog_b.gsc:1361, maps/_anim.gsc:2751` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setflaggedanimknob` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/pain.gsc:370, animscripts/pain.gsc:408, animscripts/pain.gsc:424, animscripts/pain.gsc:640` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `SetFlaggedAnimKnobAll` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:1670, animscripts/combat.gsc:1672, animscripts/death.gsc:60, animscripts/death.gsc:65` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setFlaggedAnimKnobAllRestart` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:88, animscripts/combat.gsc:147, animscripts/combat.gsc:1368, animscripts/combat.gsc:1511` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setFlaggedAnimKnobLimitedRestart` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:1140, animscripts/corner.gsc:690, animscripts/cover_wall.gsc:354` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setflaggedanimknobrestart` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter` | `maps/bog_b.gsc:1369, animscripts/pain.gsc:658, animscripts/pain.gsc:669, animscripts/pain.gsc:678` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setflaggedanimlimited` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/combat.gsc:186, animscripts/cover_prone.gsc:74` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setflaggedanimrestart` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter` | `animscripts/animmode.gsc:26` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setFriendlyChain` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `missing` | `maps/_utility.gsc:3525, maps/_utility.gsc:6445` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setLightColor` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `missing` | `maps/_lights.gsc:23, maps/_lights.gsc:378, maps/_lights.gsc:387, maps/_lights.gsc:400` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setLightIntensity` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `T4-only route (T4Coop_SetLightIntensity)` | `maps/_utility.gsc:7628, maps/_lights.gsc:35, maps/_lights.gsc:54, maps/_lights.gsc:67` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setmode` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_SetTurretMode)` | `maps/_vehicle.gsc:3217, maps/_vehicle.gsc:3277, maps/_vehicle.gsc:3279, maps/_vehicle.gsc:3301` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setProneAnimNodes` | `method` | `compiler-observed` | `not found` | `campaign adapter (IW3Campaign_SetProneAnimNodes)` | `animscripts/cover_prone.gsc:47, animscripts/stop.gsc:166, animscripts/utility.gsc:56, animscripts/setposemovement.gsc:924` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setshadowhint` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `missing` | `maps/_vehicle.gsc:3213` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `SetSoundBlend` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `missing` | `maps/_utility.gsc:8165, maps/_utility.gsc:8188, maps/_fx.gsc:639, maps/_fx.gsc:640` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setspeedimmediate` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `missing` | `maps/_vehicle.gsc:1099` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setstance` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `T4-only route (T4Coop_SetStance)` | `maps/_introscreen.gsc:766` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setSwitchNode` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `missing` | `maps/_vehicle.gsc:340, maps/_vehicle.gsc:359` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setTargetEntity` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_SetTurretTargetEntity)` | `maps/_spawner.gsc:1661, maps/_spawner.gsc:1674, maps/_spawner.gsc:1723, maps/_mgturret.gsc:176` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setthreatbiasgroup` | `method` | `compiler-observed` | `Sentient_GetMethod` | `campaign adapter (T4Coop_SetThreatBiasGroup)` | `maps/_utility.gsc:4885, maps/_utility.gsc:4923, maps/_spawner.gsc:1029, maps/_spawner.gsc:1032` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setturretignoregoals` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_SetTurretIgnoreGoals)` | `maps/_vehicle_aianim.gsc:1645` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setturrettargetent` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `campaign adapter (IW3Campaign_SetTurretTargetEntity)` | `maps/bog_b.gsc:603, maps/bog_b.gsc:1635, maps/bog_b.gsc:1643, maps/bog_b.gsc:1950` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setTurretTeam` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `missing` | `maps/_vehicle.gsc:3305, maps/_vehicle.gsc:3307` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setvehiclelookattext` | `method` | `compiler-observed` | `ScriptVehicle_GetMethod` | `MP provider` | `maps/_vehiclenames.gsc:54, maps/_vehiclenames.gsc:82, maps/_vehiclenames.gsc:107` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `setWaitNode` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `missing` | `maps/bog_b.gsc:364, maps/bog_b.gsc:1406, maps/bog_b.gsc:1865, maps/bog_b.gsc:1893` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `setwaitspeed` | `method` | `compiler-observed` | `ScriptVehicle_GetMethod` | `MP provider` | `maps/_vehicle_aianim.gsc:494` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `ShootTurret` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_ShootTurret)` | `maps/_mgturret.gsc:292, maps/_mgturret.gsc:1001` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `stalingradSpawn` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_StalingradSpawn)` | `maps/bog_b.gsc:410, maps/_utility.gsc:6918, maps/_vehicle.gsc:437, maps/_spawner.gsc:365` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `startFiring` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_StartFiring)` | `maps/_spawner.gsc:1663, maps/_spawner.gsc:1676, maps/_mgturret.gsc:346, maps/_mgturret.gsc:382` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `startpath` | `method` | `static closure candidate` | `ScriptVehicle_GetMethod` | `missing` | `maps/_vehicle.gsc:1164, maps/_vehicle.gsc:2783` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `stopanimscripted` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_StopAnimScripted)` | `maps/_utility.gsc:7557, maps/_patrol.gsc:274` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `stopFiring` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (IW3Campaign_StopFiring)` | `maps/_mgturret.gsc:340, maps/_mgturret.gsc:349, maps/_mgturret.gsc:389, maps/_mgturret.gsc:1019` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `stopsounds` | `method` | `static closure candidate` | `BuiltIn_GetMethod` | `T4-only route (T4Coop_StopSounds)` | `animscripts/death.gsc:27, maps/_utility.gsc:2100` | `P3` | `Confirm the loaded War Pig call path reaches this native before adding a campaign adapter.` |
| `stopuseturret` | `method` | `compiler-observed` | `not found` | `campaign adapter (IW3Campaign_StopUseTurret)` | `maps/_spawner.gsc:1823, maps/_spawner.gsc:2430, maps/_spawner.gsc:2564, maps/_mgturret.gsc:1567` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `updatePlayerSightAccuracy` | `method` | `compiler-observed` | `not found` | `campaign adapter (IW3Campaign_UpdatePlayerSightAccuracy)` | `animscripts/combat_utility.gsc:201, animscripts/run.gsc:146, animscripts/run.gsc:160` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `UpdateProne` | `method` | `compiler-observed` | `not found` | `campaign adapter (IW3Campaign_UpdateProne)` | `animscripts/cover_prone.gsc:82, animscripts/pain.gsc:265, animscripts/combat_utility.gsc:479` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `UploadScore` | `method` | `compiler-observed` | `Player_GetMethod` | `campaign stub/unsupported (T4_UnsupportedArcadeLeaderboard)` | `maps/_arcademode.gsc:1878, maps/_arcademode.gsc:1917` | `P2` | `Replace the placeholder with CoD4 SP behavior or confirm from the retail call path that it is unreachable.` |
| `UseAnimTree` | `method` | `compiler-observed` | `BuiltIn_GetMethod` | `campaign adapter (T4Coop_UseAnimTree)` | `maps/bog_b.gsc:923, maps/bog_b.gsc:1360, maps/_utility.gsc:2374, maps/_anim.gsc:1714` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `usecovernode` | `method` | `compiler-observed` | `not found` | `campaign adapter (IW3Campaign_UseCoverNode)` | `animscripts/combat_utility.gsc:1408, animscripts/combat_utility.gsc:1494, maps/_mgturret.gsc:863` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |
| `useTurret` | `method` | `compiler-observed` | `not found` | `campaign adapter (IW3Campaign_UseTurret)` | `maps/_spawner.gsc:1693, maps/_spawner.gsc:2523, maps/_spawner.gsc:2536, maps/_vehicle_aianim.gsc:1650` | `P2` | `Keep the route and verify argument, state, and lifecycle semantics against the CoD4 SP provider.` |

## Historical compiler expressions

Prior isolated session logs matching the CoD4 campaign path contain 76 unique unresolved-call expressions. These expressions are historical evidence, not a report of current source state; the inventory above checks each extracted name against today’s resolver.

| Compiler expression | Prior evidence |
|---|---|
| `ai = getAiArray();` | `bea99881-564b-4833-be38-df3c9a222124/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `ai = getaispeciesarray( "all", "all" );` | `56d0e9c3-ec82-4e01-b724-25c989a9540d/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `ai magicGrenadeManual( prevorigin, velocity, timer );` | `69f423b1-d160-44f8-9937-8e5bc9df80f6/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `assertex (issentient (self), "addToSquad attempted to add a non-sentient member to a squad");` | `7014e08a-cfae-4ce3-8f96-db64c2fb154b/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `badplace_cylinder( uniqueName, 0, self.origin, badplaceRadius, 128, "allies", "axis" );` | `22f7b502-5426-453c-9765-37c7988ff3e8/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `badplace_delete( uniqueName );` | `861c05e1-cf76-4223-836f-ca28586ca054/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `changelevel( "blackout", level.missionSettings getKeepWeapons( levelIndex ) );` | `a2f1e8db-3580-4833-857b-212973031926/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `createthreatbiasgroup( "allies" );` | `beba585d-23cd-4844-8ea9-0648087df255/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `difficulty = getdifficulty();` | `f2394080-3a17-49e8-a77e-754986ee2565/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `door_clip connectpaths();` | `9397213a-3f67-4eee-9622-2463867b2ab3/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `drone makefakeai();` | `e9653c15-a2a8-40bb-9140-b9733b395479/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `drone UseAnimTree( #animtree );` | `10fccc07-6114-4ef6-9925-f2eb4fa79c49/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `fakeai = spawner stalingradSpawn();` | `cad3d82e-84b5-497c-8189-a36bbd0b3d40/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `hud_pointpulse ChangeFontScaleOverTime( 0.15 );` | `3f15ca04-5a02-447c-881d-71b9f9de2179/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if ( !(ai[i] usecovernode(node)) )` | `c92fc545-f38c-4a39-a858-aecd73123a7c/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if ( !isExposedApproach && !( self checkCoverExitPosWithPath( exitPos ) ) )` | `e2133ad4-5521-4b18-8d21-44778b8a251b/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if ( !isValidEnemy( self.enemy ) \|\| !self canSee( self.enemy ) )` | `5a5370eb-74cc-4666-b529-5ebc14d75bb9/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if ( (self.weapon == "saw" \|\| self.weapon == "rpd") && isDefined( self.node.turretInfo ) && canspawnturret() )` | `49f5e261-c09e-440d-945d-aec6412746a5/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if ( ai[i] isingoal(node.origin) && ai[i] canuseturret(turret) )` | `1dcb37de-01dc-412d-bb35-7fbc1476a424/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if ( isAI( self.enemy ) && isdefined( self.enemy.a.script ) && (self.enemy.a.script == "cover_stand" \|\| self.enemy.a.script == "cover_crouch") )` | `8e2f43fb-c46f-4695-bd9a-b563f3c98c5f/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if ( issaverecentlyloaded() )` | `c7af63cf-062f-4775-bf2d-695939b2ac69/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if ( self useTurret( turret ) )` | `d39a4160-22ab-447a-bdbd-4714a4ddd4e0/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if (getdebugdvar ("debug_lastsightpos") != "on")` | `c5b18706-1e35-4216-8d7e-08da0348b6e1/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if (self isFiringTurret() && (duration <= 0))` | `52284f16-85bb-48eb-a16d-0defbd120122/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if (threat == level.player \|\| !isdefined (threat getturret()))` | `e81834e4-d16e-457a-a611-dac97d82245e/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if(!bullettracepassed(self getshootatpos(), spot, false, undefined) && (ignoreLOS == false))` | `417523d5-385c-4596-b3a7-27ec8ca2d1d0/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `if(!self isTurretReady())` | `e15744ee-4843-4812-ae2b-bcc5db70d3f9/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `level.player allowMelee( false );` | `79940b94-f019-4445-9f64-7c3a101cfb98/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `level.player enablehealthshield(false);` | `eb02334d-6d0d-4644-96c0-ba2bbae9a947/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `level.player EnableInvulnerability();` | `9d92d3ec-64c4-4129-8f8f-ab50efc42b17/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `level.player notifyOnCommand( "_cheat_player_press_slowmo", "+melee" );` | `dbe7ec93-6f5d-4b72-b95a-e315a5bc15ad/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `level.player setthreatbiasgroup( "allies" );` | `cbb435f0-d970-46e0-8c8a-af268ec5b007/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `level.player UploadScore( 18, getdvarint( dvar ) );` | `0ca46f8e-68a3-4545-8626-89b63cc5e68b/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `magicBullet( weaponName, self getTagOrigin( tags[ nextMissileTag ] ), eTarget.origin );` | `690efd57-8b84-4d64-9cfe-c15673d728a0/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `mg42 setmode("auto_ai"); // auto, auto_ai, manual` | `e9f0af83-bd97-43ae-8c46-f707d6d06c3b/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `missionfailed();` | `dd476773-a72a-46f6-89c1-67e29ea629f5/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `missionsuccess( "killhouse" );` | `d98d4280-3fd9-4483-bec1-6a3dcf5ba121/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `model = getWeaponClipModel( weapon );` | `9a73f0cf-7141-41ce-a523-c59cc6cdcca8/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `nodes = getAllNodes();` | `c9bf2464-d461-4901-86bd-208c8bfa5fd2/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `org = getStartOrigin ( spot.origin, spot.angles, setup_anim );` | `958c76fa-5d55-4bac-957a-1d97f85c681f/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `owner = attacker getVehicleOwner();` | `ee438616-995e-44e9-8b23-8617ab7c7011/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `player playerlinktoabsolute( origin );` | `bc53d88e-7511-468e-9143-15c7710f3237/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `println( "^1Warning: AI at " + self.origin + ", entnum " + self getEntNum() + ", export " + self.export + " trying to shoot but has no gun" );` | `5c20880d-b1e9-40e8-81f2-37a3b6d8d1a5/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `reflection_locs = GetReflectionLocs();` | `4e382fe0-c3b1-4040-a5e3-5e55b1ba6c9b/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self animscripted( "setup_done", spot.origin, spot.angles, setup_anim );` | `4764f832-a75f-4c54-832b-ad40e5beaf4d/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self cleartargetentity();` | `475652fd-afe1-4a85-8ff9-0793d928fed2/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self dodamage( ( self.health * 0.5 ), ( 0, 0, 0 ) );` | `22d817c5-900f-42c3-b622-9a5b112cdaa0/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self eqoff();` | `677b00cf-01a8-44a6-acd5-418ea3e5bbf9/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self joltbody( ( self.origin + ( 23, 33, 64 ) ), 3 );` | `1e983614-5d4b-4daf-a7e9-5dde136e5971/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self maketurretusable();` | `ef3769be-181b-48e3-b989-958c5a15376a/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self makevehicleunusable();` | `f648711e-c11e-44a2-9d89-a4408f1f374b/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self restoredefaultdroppitch();` | `a412dd84-8157-4585-b8a2-9c9ddfaf9d73/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self setanim(%combatrun_head_4,0,0);` | `91fe732d-5759-42aa-ac6d-2fe8af332708/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self setdefaultdroppitch(0);` | `9fc02db1-93e2-4df7-b541-0d45fefbea72/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self setenginevolume( i / timer );` | `f657296e-9de1-4507-99d4-035cefa9e6a3/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self setflaggedanimknobrestart("animscript faceanim", facialanim, 1, .1, 1);` | `a21e6f52-55fa-4fc3-88aa-103ed7080cba/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self setProneAnimNodes( -45, 45, %prone_legs_down, %exposed_modern, %prone_legs_up );` | `3b0abf1b-de6e-4577-8690-1f7a856ad6d8/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self setvehiclelookattext (vehiclename,level.vehicletypefancy[self.vehicletype] );` | `1732f7e7-5edc-4771-8441-3fb19d55f04d/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self setwaitspeed(0);` | `0de3a627-2cc9-4c8d-8876-d881145ed29b/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self ShootTurret();` | `90aec9e9-5c3f-4d1f-8c91-89bf9ed68bbb/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self stopuseturret();` | `d1f1556c-cd79-4e09-b568-0a9efa10af41/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self updatePlayerSightAccuracy();` | `e4523d4a-b798-4fb5-b98c-fe543ac0525a/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self UpdateProne( %prone_aim_feet_45up, %prone_aim_feet_45down, 1, time, 1 );` | `6d4b8849-59d0-4e80-951f-a85267cf7ed6/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self.fightDist = WeaponFightDist(self.weapon);` | `8edc90aa-1293-4786-ae30-51c3bf220a92/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `self.turret stopFiring();` | `45424897-c2a8-4867-8137-9e75e80d6ce6/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `setdebugorigin( camera.origin +( 0, 0, -60 ) );` | `09910219-9133-437b-8e8e-bb40708f621c/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `setMissionDvar( dvar, string );` | `36593aab-00ab-4152-8ad4-32c98ac81bdc/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `setsaveddvar( "ui_nextMission", "0" );` | `81f6b1b6-dd8b-4fd8-beee-fc19bfbf9989/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `settimescale( self.speed_current );` | `1d24cb75-4b8b-4a9c-b638-d450d8c86088/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `spawners = getSpawnerArray();` | `af777512-b9ad-4be7-a2ca-0dcbbc45a35e/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `turret setTargetEntity( ent );` | `8fb78c9a-93ab-4852-9e0a-529ee9e8c659/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `turret setturretignoregoals( true );` | `088125f9-01c0-4de0-8ba3-fdfb47f725d8/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `turretowner = self getturretowner();` | `099309fe-3d6a-4803-9df4-8fde4aaf2adb/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `turrettarget = self getturrettarget();` | `71a9ea69-9d3a-41a7-ac4e-79031aa288b2/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `UpdateGamerProfile();` | `5a985620-6fa8-4122-af57-0a8c25e26345/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |
| `while( !(isturretactive(turret)) )` | `7d85e63d-5078-41ed-9c13-2ab72d63d8c0/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` |

## Scope and limits

- The audit uses the retail raw GSC tree plus the actual MP loader roots and human animscript list found in source. It expands static includes and namespace calls; it cannot resolve script-generated names or every function pointer stored in arrays/structs.
- The symbol-to-registry comparison reads the SP and MP native table declarations and direct lookup branches. It does not run the engine compiler and does not establish handler semantics, asset availability, actor initialization, or mission behavior.
- `playerlinktoabsolute` is an MP incompatibility, not a safe alias: CoD4 SP depends on per-client angle-lock fields that the MP `gclient_s` lacks. It requires a deliberate MP implementation or remains a blocking method; the attempted direct copy was removed after the isolated build rejected those fields.
- Use the unresolved inventory to plan coherent batches, then run one compiler/preflight pass. Gameplay validation remains separate and is required before claiming a playable mission.
