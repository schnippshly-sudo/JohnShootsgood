# Campaign Compatibility Audit — 2026-12-12

## Purpose and audit boundary

This is an investigation-only audit of the active unified AMD64 multiplayer runtime against original CoD4 SP, WaW/T4 campaign support, and retail MW2 Team Player (roadkill). It records compatibility needs for the implementation work already in progress. No production source, campaign script, build manifest, generated runtime, or authoritative runtime state was changed by this audit.

The project checkout was at commit **037b94de03da89e6266ff7215c0a4670e3448f06**. The working tree was dirty in about 80 tracked and untracked entries while the active implementation was changing source. The report describes that observed source snapshot; the commit alone does not identify every active edit. Read the live files before applying any recommendation if the checkout has moved.

The audit did not launch CoD4, MW2, or WaW, did not attach to or control JSG's runtime, and did not build or compile production code. A standalone lexical dependency and callsite pass was run against extracted raw script text. A compiler was not run: JSG's script compile error route reaches a non-recovering script-drop error, so a production compiler pass would stop on the first error and would not safely produce a multi-error inventory. The current report/tooling also found no captured Team Player compiler-error session from which to claim confirmation.

## Evidence and method

### Retail MW2 scripts

The retail source was **D:\\SteamLibrary\\steamapps\\common\\Call of Duty Modern Warfare 2**. The OpenAssetTools Unlinker at **C:\\CODmashup\\ThirdParty\\References\\x64_migration\\iw4x-x64-oat\\build\\bin\\Release_x64\\Unlinker.exe** was forced to the retail **IW4MS** format and used on read-only fastfiles. Relevant observed SHA-256 hashes:

| Fastfile | SHA-256 |
| --- | --- |
| roadkill.ff | 2E3EFF110894563BC8280174EB146E35FF6C0344858E1BFAC3180CE372337BA3 |
| common.ff | C12812294D7CBBAC61A4B74661D04797983795312FD252B493982CF63AD258E0 |

Raw script assets and analysis outputs were kept under **C:\\Users\\Pregga\\AppData\\Local\\Temp\\CampaignCompatibilityAudit_20261211** (roadkill_raw, common_raw, code_pre_gfx_raw, code_post_gfx_raw, patch_raw, and derived allraw), not copied into JSG. The extraction collected 353 unique GSC files from roadkill, common, and related campaign zones. A lexical pass following literal include/namespace references and using a broad actor/character/animation root set reached **253 candidate scripts**, recorded **1,701 unique call symbols**, and found **zero unresolved literal script-file dependencies** under that scan's rules. The roots deliberately over-approximate dynamic actor and animation loads; this is a broad compile candidate set rather than a proven runtime-reachable call graph.

The static language scan found 718 foreach occurrences, 55 dynamic-call forms, 4 thisthread forms, and 2 childthread forms in that candidate set. No dynamic script-file load expression matched the scanner. That result does not prove that all runtime-generated script names are visible to the scanner. A second native-inventory script adapted from the existing CoD4 campaign audit utility produced parser/optional-animation path warnings; it incorrectly treated the token return and a malformed tmaps//_utility path as script references and listed five optional actor animation scripts from an unrelated root inventory. None was confirmed as a missing required roadkill script.

The lexical scan and native-inventory script have different parsers and counting rules. Their candidate counts are not interchangeable. The adapted audit copy was **C:\\Users\\Pregga\\AppData\\Local\\Temp\\CampaignCompatibilityAudit_20261211\\roadkill-current-audit.mjs**, with JSON output in the same directory. The old ad-hoc field-vs-catalog count of 246 missing names is invalid and is excluded: its native catalog merge was not profile-aware. The CoD4 audit utility's static catalog comparison is useful for inventory leads, not compiler evidence or complete IW4 routing truth.

### Source and reference basis

Primary behavioral evidence was the current JSG implementation in src/game, src/game_mp, src/script, and src/database. The original CoD4 SP native tables and handler implementations in src/game were compared with the active MP resolver and provider gates in src/game_mp. The current IW4L catalog in ThirdParty/References/iw4-iw5-thirdperson was used only to corroborate IW4 native spellings. Its simulator handlers are not treated as retail engine authority. Retail Team Player raw scripts and the fastfile extraction provide the callsite evidence for the mission. The existing audit utility is tools/iw3_campaign_coop_audit.mjs.

The source inventory resolves names, providers, and some preprocessor guards. It does not fully prove argument contracts, callback lifetime, runtime state equivalence, entity-class validity, dvar registration, script control-flow reachability, or native behavior. Those limits are called out below.

## Count summary

Counts below use explicit scopes so the audit does not turn a name-match into a claim of full parity.

| Measure | Count | Meaning |
| --- | ---: | --- |
| Compiler-confirmed outstanding blockers | 0 | No compiler or runtime compile was run. |
| Definite static native resolver gaps in the scanned Team Player candidate set | 6 names | Exact script calls have no matching registration on the active IW4 route in the current source. They are expected compile/link blockers when the containing scripts are compiled; they are not compiler-observed errors. |
| CoD4 SP interface names with no MP provider in the CoD4 campaign inventory | 29 | 11 globals and 18 methods; source audit classification B. This is not a corrected all-provider IW4 total. |
| Additional provider-gated or unsupported source inventory entries | 13 | 11 mode-gated rows and 2 unsupported rows. Some are false positives for a particular provider; see the corrections below. |
| Exact CoD4 SP actor field names absent from the MP actor tables | 6 | Two are directly read by scripts in the broad Team Player candidate set. |
| Genuine IW4-specific names/behavior in the requested shim list | 8 of 18 | Eight have no equivalent CoD4 SP native behavior/name. Ten map to existing SP/shared implementations or are SP names with changed provider behavior. |

The broader source utility saw 621 CoD4-style SP interface spellings (269 globals and 352 methods), 349 MP global names, 531 MP method/provider names, and 310 MP-only names. In its CoD4 campaign resolver model, 574 names resolve by name, 29 have no MP provider, 11 are mode-gated, 2 select an unsupported stub, and 5 overlap a script-defined name. The 42 unavailable/mode-gated rows are an inventory baseline, not an exact IW4 deficiency count. The resolver model does not fully model IW4 direct branches or MAP_CAPABILITY_HUMAN_ACTORS. For example, it marks setspawnerteam as T4-only, while the current MP method resolver exposes it for the human-actor capability that the IW4 database adapter enables. Do not count that row as an IW4 gap.

## Immediate Team Player implementation queue

### P0 — six static native resolution gaps

These six names are present as native calls in candidate scripts and do not resolve through the active IW4 gates identified in src/game_mp/g_scr_main_mp.cpp or src/game_mp/g_client_script_cmd_mp.cpp. The classification uses the user's A–H scheme. “Definite” here means a definite registration mismatch in the observed source snapshot. The compiler has not confirmed how far into the script load sequence each mismatch appears.

| Native | Retail script evidence | Class | Existing implementation / current route | Recommended JSG work | Confidence |
| --- | --- | --- | --- | --- | --- |
| ClearAllCorpses | maps/roadkill.gsc:631 | D | Original SP Scr_ClearAllCorpses is in src/game/g_scr_main.cpp:678. Current IW3Campaign_ClearAllCorpses in src/game_mp/g_scr_main_mp.cpp:14029 removes unified actor corpses, but its registration is IW3 campaign-only. | Route the already shared actor-corpse clearing operation for the IW4 campaign capability, with an explicit provider guard. Confirm it clears the same corpse classes and resets counters expected by IW4 scripts. | High |
| Objective_String | maps/roadkill_code.gsc:4686,4732 | D | CoD4 SP has Scr_Objective_String and Scr_Objective_String_NoMessage at src/game/g_scr_main.cpp:517–518. MP has IW3Campaign_ObjectiveStringWithMessage/WithoutMessage and T4_ObjectiveString, but no IW4 branch in the resolver around src/game_mp/g_scr_main_mp.cpp:14995–15005. | Expose the campaign objective-text operation to IW4. Preserve MW2 objective text, notification, and network/UI update behavior; avoid selecting the T4 handler without checking its client command format. | High |
| objective_additionalposition | maps/_utility.gsc:17534 | D | CoD4 SP Scr_Objective_AdditionalPosition is registered at src/game/g_scr_main.cpp:521. Current T4_ObjectiveAdditionalPosition is selected for T4 or IW3 campaign at src/game_mp/g_scr_main_mp.cpp:14956–14960, not IW4. It validates objective and position indices, stores a vector, and sends objective-position state. | Reuse or adapt the SP position-storage contract behind a campaign capability route. Check IW4 objective HUD/network representation and the authored three-argument signature. | High |
| getNormalizedMovement | maps/_utility_code.gsc:1345 | D | Original PlayerCmd_getNormalizedMovement exists in src/game/g_client_script_cmd.cpp:1283 and its table at :4383. MP T4_GetNormalizedMovement exists in src/game_mp/g_client_script_cmd_mp.cpp, but is selected under the T4 player-method gate only. | Add an IW4 player-method route. Compare the SP implementation's client->pers.cmd sample with the T4 adapter's svs.clients[].lastUsercmd and normalize at signed byte [-127,127] to [-1,1]. This must be a player method, not a global. | High |
| AngleClamp180 | Called throughout the loaded animscript closure, including animscripts/snowmobile.gsc:584,593,667,676,810 and animscripts/cover_behavior.gsc:895,916 | D | Current T4Coop_ScrClampAngle180 is routed only for T4 in src/game_mp/g_scr_main_mp.cpp:14878. The current CoD4 SP table does not establish this as an original IW3 native; the local IW4 catalog and retail MW2 script calls establish it as an IW4 need. | Route a provider-neutral angle normalization helper for IW4, preserving the expected signed range and source spelling/case. Use the existing AngleNormalize180 primitive if the retail comparison confirms its wrap boundary. | High for mismatch; medium for exact edge semantics |
| AbsAngleClamp180 | animscripts/snowmobile.gsc:737 | D | Current T4Coop_ScrAbsAngleClamp180 is T4-gated at src/game_mp/g_scr_main_mp.cpp:14883. No IW4 route was found. | Add the matching absolute wrapped-angle helper beside AngleClamp180. Verify return type and behavior at exactly ±180 against a retail or trustworthy decompilation reference. | High for mismatch; medium for exact edge semantics |

There is a closely related gap outside the six-name count: objective_string_nomessage is also registered only for IW3 campaign or T4. It was not a direct call in the scanned roadkill closure; a loaded script that uses it will need the same objective adapter work. Likewise, getMapSunLight/getMapSunDirection have IW3 campaign routes but maps/_flare.gsc was not in the resolved roadkill candidate set, so they are recorded as provider backlog rather than an immediate Team Player blocker.

The following apparent gaps were checked and removed from the queue:

- setspawnerteam is registered for DB_IsT4CoopSession() or MAP_CAPABILITY_HUMAN_ACTORS at src/game_mp/g_scr_main_mp.cpp:16911. The IW4 adapter advertises MAP_CAPABILITY_HUMAN_ACTORS at src/database/db_t4_oat_adapter.cpp:3423,3505. The CoD4 handler GScr_SetSpawnerTeam remains available in src/game/g_scr_main.cpp:418, though the current shared T4 adapter should still be checked for team enum and spawner-object semantics.
- getallnodes, getnode, and getnodearray have human-actor capability dispatch in src/game_mp/g_scr_main_mp.cpp around :14536–14554. The IW4 map adapter enables that capability. They are not absent by name.
- GetVehicleNode and GetVehicleNodeArray route to the existing GScr_GetVehicleNode/GScr_GetVehicleNodeArray handlers for IW4 in src/game_mp/g_scr_main_mp.cpp:15094–15125. Retail calls include maps/roadkill.gsc:1160,1178,1308 and maps/roadkill_code.gsc:552,718,2709,3837,6074,6079,6224.
- UploadScore is explicitly unsupported for arcade mode in the shared method resolver, but its only observed calls are in maps/_arcademode.gsc, not Team Player. It is excluded from this mission's immediate queue.

### P1 — actor script fields

The current SP actor tables in src/game/actor_fields.cpp expose six names absent from the corresponding MP actor-owned fields: **engagemindist, engageminfalloffdist, engagemaxdist, engagemaxfalloffdist, anim_pose, and actor-ent takedamage**. The exact relevant tables are the SP aifields at src/game/actor_fields.cpp:22–117 and entfields at :133–143, and the MP tables at src/game_mp/actor_runtime/game/actor_fields.cpp:24–220.

The broad Team Player script set directly reads actor.engageMinDist and actor.engageMaxDist in animscripts/cover_behavior.gsc:792,794. The current MP actor fields do not contain either engagement field, so these are high-confidence actor combat runtime failures after compilation. The two engagement falloff fields, anim_pose, and actor-ent takedamage are table gaps with no direct read found in this candidate set; retain them in parity work without counting them as current mission callsite failures. The field name weapon has a current MP alias to aiweapon at src/game_mp/actor_runtime/game/actor_fields.cpp:1640–1652, so it is supported by name.

Current MP actor support has already restored fields that older parity notes called absent: followmin, followmax, chainfallback, chainnode, useable, name, and weapon aliasing. These were checked against the live dirty tree. Do not re-open them based only on stale field audits.

Add exact MP actor backing fields and getter behavior for the engagement values before AI combat-route verification. They are read-only in the CoD4 SP actor table. Confirm the MW2 actor state layout and update path before mapping an offset or adding sidecar values. Do not expose a same-named field backed by unrelated T4 data.

### P1 — GSC language and VM compatibility already present in the dirty source

The current dirty source has IW4-session-only lowering in src/script/scr_parser.cpp:1340–1363:

- foreach is lowered to a block and for-loop with getfirstarraykey/getnextarraykey helpers. The rewrite stores the source array once, assigns value and optional key variables, and deletes its temporary variable. The lexical candidate set contains 718 occurrences. Array mutation during iteration, key ordering, nested variable cleanup, empty arrays, and undefined values need comparison with IW4.
- childthread marks a call with SCR_CHILD_THREAD_FLAG; scr_vm.cpp:2979–2981 strips the marker and invokes VM_InheritEndons. The candidate set contains two forms. This preserves the current assumption that childthread inherits parent endon subscriptions. Compare parent cancellation, waittill/notify ordering, child return, and owner-thread cleanup with IW4.
- thisthread becomes __jsg_iw4_get_thisthread(). The helper returns scrVmPub.function_frame->fs.localId through Scr_AddThreadObject; scr_vm.cpp:4393–4404 increments the object reference. Four expressions were found. Verify identity after yield, script-function nesting, thread termination, and whether a returned thread handle is valid for the same operations as an IW4 handle.
- Dynamic call forms are lowered by removing the IW4 call token so the current function-pointer expression is parsed. Fifty-five forms were detected. The scanner only establishes source patterns. Verify receiver evaluation order, method-vs-global dispatch, argument and return stack handling, and reference ownership.
- File-scope literal constants are rewritten by IW4ScriptLowerFileScopeLiteralConstants. It supports booleans, undefined, strings, numeric literals, parenthesized arithmetic, and unmutated constant identifiers. The pass leaves computed arithmetic as script expressions rather than evaluating values. Validate initialization order and the mutability test against the full roadkill source.
- Developer statements and /# ... #/ blocks already have grammar/compiler support in scr_parser.cpp and scr_compiler2.cpp. The audit did not prove behavior under every developer setting or verify all MW2 developer-only branches.

These transformations are present but have not had an isolated IW4 script compiler or runtime parity run. They are not counted as outstanding compilation blockers in this source snapshot; they remain high-priority semantic validation items. The current compiler failure path in scr_parser.cpp/scr_compiler2.cpp unwinds through Com_Error(ERR_SCRIPT_DROP), so collecting many errors safely requires an isolated compiler harness that can reset all compiler/link state between files. Do not patch the authoritative runtime compiler solely to continue after a failed compile.

### P2 — native shim inventory from the recent IW4 work

The requested list contains 18 names. The table records the current handler, the CoD4 SP relationship, and the reuse decision. Exact spelling may be normalized by the compiler before dispatch; that assumption needs a targeted check because current resolver branches mix strcmp and I_stricmp.

| Name | CoD4 SP relationship | Current JSG handling and recommendation |
| --- | --- | --- |
| willNeverChange | No CoD4 SP equivalent found. IW4L describes a return-only entity marker. | IW4-only no-op in src/game_mp/g_scr_main_mp.cpp:16274. Keep profile-gated; check entity and parameter contract. |
| setDvarIfUninitialized | No same-name CoD4 SP native. | IW4 helper validates a dvar name, leaves an existing dvar unchanged, and calls GScr_SetDvar only when absent. Reuses the common setter and dvar store. Retail IW4L and Team Player common scripts confirm the two-argument pattern. |
| setDevDvarIfUninitialized | No same-name CoD4 SP native. | Same helper with developer registration type; it reuses the setter and dvar store. Preserve the dev-only registration bit. |
| openPopupMenu | IW4 spelling differs; CoD4 SP has openmenu. | IW4 name routes to existing PlayerCmd_OpenMenu. Reuse is already in place; compare menu stack and client command behavior. |
| closePopupMenu | IW4 spelling differs; CoD4 SP has closemenu. | IW4 name routes to existing PlayerCmd_CloseMenu. Reuse is already in place. |
| AddPitch | CoD4 SP has developer-only devaddpitch, not the same registration. | IW4-specific entity type gate uses the common G_SetAngle path. Share the angle mutation primitive with devadd* only if the IW4 entity-type and release-mode rules remain explicit. |
| AddYaw | CoD4 SP has developer-only devaddyaw. | Same as AddPitch; current handler uses shared axis mutation logic. |
| AddRoll | CoD4 SP has developer-only devaddroll. | Same as AddPitch; preserve axis order and link behavior. |
| SetDevDvar | No same-name CoD4 SP registration found; CoD4 SP has setdvar. | Already aliases GScr_SetDvar with developer type. Keep the same setter and explicit dev flag. |
| GetVehicleNode | Exact CoD4 SP global at src/game/g_scr_main.cpp:469. | Supported for IW4 and reuses GScr_GetVehicleNode. Verify accepted lookup keys/field names against IW4 vehicle node assets. |
| PhysicsLaunchClient | IW4 spelling differs from CoD4 SP physicslaunch. | IW4 client and server spellings route to ScriptEntCmd_PhysicsLaunch. Reuse is already in place; validate physics object initialization and server/client networking in the unified runtime. |
| missionSuccess | Exact CoD4 SP name and registration at src/game/g_scr_main.cpp:637, with different provider transition semantics. | IW4 wrapper calls GScr_LoadMap after accepting nextMap and optional persistent. Verify it actually honors the selected map and weapon-persistence flag. Keep save/transition policy provider-specific behind a shared transition service. |
| missionFailed | Exact CoD4 SP name at src/game/g_scr_main.cpp:638; checkpoint/dead-screen behavior is provider-specific. | IW4 wrapper schedules a map restart after 3 seconds. Source comment explicitly states it does not restore SP checkpoint state or display the MW2 dead screen. This is partial behavior, not parity. |
| IsBadGuy | No CoD4 SP equivalent found by this audit. | IW4 handler tests actor team as AXIS or SPECTATOR and returns an integer. Verify neutral/friendly mapping against MW2 team-mask behavior. |
| getDropToFloorPosition | No CoD4 SP equivalent found by this audit. | IW4 handler accepts zero or one origin vector, requires a sentient, and traces a capsule downward. Verify start/end, mask, collision, and no-hit return behavior against retail. |
| nearClaimNodeAndAngle | No same-name CoD4 SP method found. | T4 actor-runtime-gated IW4 handler tests the claimed node and a 20-degree angle tolerance. Compare Actor_PointNearNode and angle tolerance with retail MW2. |
| getCorpseArray | No same-name CoD4 SP function found. | IW4 global returns entities from the T4 actor corpse list and is compiled only with KISAK_T4_ACTOR_RUNTIME. Verify it includes the corpse types and ordering MW2 expects. |
| getPointInBounds | No same-name CoD4 SP method found. | IW4 handler takes three scale floats and returns entity origin plus the scaled bounding-box center/half extents. Verify bounds for movers, rotated entities, and zero-sized entities. |

On this name-based classification, **8 of 18 are genuinely new IW4-specific requirements**: willNeverChange, setDvarIfUninitialized, setDevDvarIfUninitialized, IsBadGuy, getDropToFloorPosition, nearClaimNodeAndAngle, getCorpseArray, and getPointInBounds. The three exact SP names and seven aliases reuse existing behavior or code paths. This count measures the requested shim inventory; it does not claim the eight implementations are behaviorally complete.

Additional reuse opportunities in the active source:

- IW4 getCentroid has a separate IW4Campaign_GetCentroid wrapper at src/game_mp/g_scr_main_mp.cpp:16515, while original ScrCmd_GetCentroid is already registered in the CoD4 SP table at src/game/g_scr_main.cpp:307. Compare argument/return semantics and route the same implementation if they match.
- The popup-menu aliases, PhysicsLaunchClient/Server aliases, SetDevDvar, and GetVehicleNode already call existing implementations. Keep these thin aliases and avoid copying their handlers into another provider.
- AddPitch/AddYaw/AddRoll should share an angle-update helper, while the developer-only CoD4 registration policy remains distinct.
- missionSuccess and missionFailed should call a shared campaign transition interface with provider callbacks for persistent inventory, checkpoint restoration, UI, and map switching. Their public script names can remain available per provider.

## Missing original CoD4 SP functionality

### Native and method registrations

The source inventory identified 29 original-SP-style names whose SP handler exists in src/game but whose name has no MP provider in the CoD4 campaign resolver model. This is category B: source implementation exists, unified MP access does not. The 11 global names are:

**amplify, amplifystop, cinematic, clearlocalizedstrings, drawcompassfriendlies, getfxvisibility, getnumvehicles, isnodeoccupied, setnodepriority, setturretnode, unsetturretnode.**

The 18 method names are:

**dumpanims, getanimassettype, getenemysqdist, getgoalspeedmph, getlightexponent, getlightfovinner, getlightfovouter, getlightradius, launch, locklightvis, setautopickup, setlightexponent, setlightfovrange, setlightradius, setsuppressiontime, setturretaccuracy, unlocklightvis, vehforcematerialspeed.**

The source utility also reports 11 mode-gated names: angleclamp180, getnormalizedmovement, hascollectible, haseq, iscoopepd, islookingat, newscorehudelem, oktospawn, setcollectible, setspawnerteam, and unsetcollectible. This is not a list of eleven confirmed IW4 defects:

- setspawnerteam is currently available through MAP_CAPABILITY_HUMAN_ACTORS, which the IW4 map adapter enables.
- getnormalizedmovement is still genuinely T4-only in the player method resolver and is included in the six immediate native gaps.
- angleclamp180 and absangleclamp180 are T4-routed math functions used by MW2 scripts; they are not evidence of missing original CoD4 SP functionality.
- The other mode-gated names need per-provider ownership review before being exposed to IW4.

Two source inventory rows select unsupported stubs: coopinfo and uploadscore. UploadScore is called only in the arcade-mode script among the observed candidates; it is not an immediate Team Player requirement.

The native/method inventory is a provider-registration comparison, not a claim that all 29 names belong in MW2 or every campaign profile. For example, cinematic, localized-string control, light accessors, turret-node controls, and vehicle utilities should be restored where the relevant campaign data/state exists. Keep developer tools and absent engine subsystems gated to their appropriate provider.

### Actor fields

The six direct SP actor field names absent from the corresponding MP actor-owned tables are listed above. This is category B: original field handlers/tables exist, but the MP actor runtime's registered field surface is incomplete. The highest-value two are engageMinDist and engageMaxDist because the scanned MW2 actor animation code reads them during combat. The remaining field rows are parity work until a reachable script call is found.

The current general MP entity fields and actor capability aliases already map several fields that older notes marked missing, including script_linkname/script_noteworthy through campaign field handling and weapon through the actor alias table. Pathnode spawnflags uses a different C type width in the current profiles; this can affect range/truncation and should be checked with retail pathnode values, but no Team Player failure was proven from static data.

### Resolver architecture gaps

Original CoD4 SP Scr_GetMethod at src/game/g_scr_main.cpp:11202–11232 tries Actor_GetMethod, Sentient_GetMethod, Player_GetMethod, ScriptEnt_GetMethod, ScriptVehicle_GetMethod, then BuiltIn_GetMethod. The MP Scr_GetMethod at src/game_mp/g_scr_main_mp.cpp:17003 onward routes Player, ScriptEnt, campaign vehicle, BuiltIn, and conditional Actor providers. It has no general Sentient_GetMethod call and does not inherit the KISAK_SP ScriptVehicle_GetMethod table. The MP vehicle provider is a selected campaign adapter rather than the complete SP script-vehicle registry.

This is a category B architectural gap. Some sentient and vehicle operations are available through direct MP handlers or CampaignVehicle_GetMethod, so the missing provider calls do not mean every SP method is absent. Compare actual callsites and signatures, then connect only compatible implementations. Team Player's vehicle path scripts make vehicle-method coverage a near-term verification item.

## Upcoming runtime compatibility requirements

The script closure indicates the following order of runtime risk once the native mismatches are fixed.

| Priority | System | Evidence and current support | Work needed / uncertainty |
| --- | --- | --- | --- |
| 1 | Actor combat and actor fields | Roadkill depends on many actor, aitype, character, and animscripts files. The current MP human-actor capability routes a number of CoD4 campaign actor and node interfaces; actor state rows are implemented. engageMinDist/engageMaxDist are absent. | Add those two field values and verify actor targeting, enemy team classification, suppression, weapon selection, pain/death and corpse transitions. The 253-file static superset does not prove all actor definitions load on the actual mission path. |
| 2 | Scripted vehicle paths | roadkill.gsc and roadkill_code.gsc repeatedly use GetVehicleNode; current route reuses GScr_GetVehicleNode. MP has CampaignVehicle_GetMethod and initialization/attachpath/startpath code. | Validate MW2 path-node data, vehicle ownership, attach/detach, startpath callbacks, scripted speed changes, collision, and player handoff. The original SP ScriptVehicle table is not inherited wholesale in MP. |
| 3 | Navigation and claim-node behavior | Shared script closure uses getallnodes/getnode/getnodearray, pathnode fields, and actor claim-node methods. The IW4 adapter enables human-actor/path-node capability routes. | Confirm the retail MW2 GameWorld/pathnode asset adapter produces matching node indices, links, angles, bad-place state, claim radius, and animation-arrival behavior. Current registration hits do not prove graph data equivalence. |
| 4 | Campaign objectives and HUD | Team Player calls Objective_String; shared utility calls objective_additionalposition. Existing MP objective state and reliable client updates support IW3/T4 profiles. | Add IW4 routing and validate localized text, completion/failure states, position/ring markers, and client update ordering. Keep MW2 UI format separate from the T4 network message when necessary. |
| 5 | Save, checkpoint, failure, restart | maps/_autosave.gsc is in the script candidate set and calls CommitSave at lines 232 and 365. Current IW3Campaign_CommitSave deliberately errors in src/game_mp/g_scr_main_mp.cpp:5395. IW4 missionFailed schedules a 3-second map restart and has no checkpoint restore or dead screen. | Implement the staged-save commit lifecycle over the campaign world-state archive, then connect MW2 checkpoint restore and failure UI. Verify missionSuccess's nextMap and persistent flag, which the current wrapper accepts but delegates to GScr_LoadMap. These are major progression blockers after compile. |
| 6 | Physics entities and debris | Team Player dependencies call PhysicsLaunchClient in roadkill_code.gsc:3187,6297 and shared scripts; current aliases route to ScriptEntCmd_PhysicsLaunch. | Verify client/server spawn, velocity, collision, entity lifetime, mover/network state, and repeated launches in the unified MP physics world. Name routing is already present. |
| 7 | Animation and authored notetracks | The closure includes hundreds of animation script references, traversal and vehicle-animation scripts, and #using_animtree declarations. The VM lowers common MW2 language forms. | Verify required animtrees, animation names, notetrack event delivery, thread ownership, player/actor animation locks, and fallback transitions. The optional missing animation-tree names from the secondary scanner were not proven required. |
| 8 | FX, sound, and dvars | Common create-FX and utility scripts use SetDevDvar, SetDvarIfUninitialized, AddPitch/AddYaw/AddRoll, willNeverChange, physics launches, and dynamic FX methods. Current source implements the listed routes. | Compare dvar defaults/registration and FX object types against MW2 assets. Static GSC strings cannot fully establish dynamic dvar availability, sound aliases, or renderer/physics side effects. |
| 9 | Corpse lifecycle | IW4 getCorpseArray reads the T4 actor corpse list; IW3 clearAllCorpses currently calls G_RemoveActorCorpses. | Validate corpse ordering, corpse entity type, stale references, and whether MW2 scripts expect all AI corpse types. Connect clear-all and array behavior through a shared lifecycle interface only after this comparison. |
| 10 | Scripted cameras and player control | Roadkill includes camera, animation, trigger and vehicle handoff helpers. General MP player and camera facilities exist, but this audit did not prove every retail call's state transition. | Validate control handoff, FOV, visibility, camera thread termination, input suppression, and retry behavior from the authored script sequence. Keep player control in the unified MP runtime. |

### Dvar and dynamic asset uncertainty

SetDvarIfUninitialized is used across many loaded common and map scripts. Its current handler correctly avoids overwriting an existing dvar and calls the typed common setter for a missing name. A complete available-dvar audit needs the actual runtime registration/default tables and a script pass that handles concatenated names and conditional setup. The static pass did not claim that every referenced dvar exists.

The scanner found no unresolved literal script-file dependency in its broad candidate graph. Dynamic calls, script function pointers, actor type selection, animation trees, and conditional compilation can still add files or callsites. MW2 and CoD4 asset roots must remain separate; do not resolve a MW2 name against the CoD4 or WaW raw asset directory.

## Shared campaign architecture recommendations

1. **Use provider capabilities for native availability.** The current tree has both provider-name gates and capability gates. IW4's MAP_CAPABILITY_HUMAN_ACTORS route correctly exposes getnode and setspawnerteam. Make the native audit consume the same capability table as runtime dispatch so it stops reporting these as absent. Keep engine-family-specific methods behind explicit provider behavior.
2. **Put reusable CoD4 SP behavior behind MP-callable adapters.** For a native whose implementation is in src/game but compiled for SP only, expose a narrow shared helper or write a small MP state adapter. Restore original SP functions such as GetNormalizedMovement, Objective_AdditionalPosition, and corpse operations through the campaign layer instead of naming them IW4 mechanics.
3. **Separate common data behavior from provider transitions.** Objective state, actor corpse lifetime, angle math, and dvar setting can share helpers. Mission success/failure, checkpoint policy, savegame persistence, HUD presentation, and map switching need provider callbacks because IW3, T4, and IW4 outcomes differ.
4. **Keep aliases thin and type-aware.** GetVehicleNode, menu aliases, PhysicsLaunchClient/Server, and SetDevDvar already reuse existing handlers. Add a canonical name/argument/type registry that records exact case behavior and entity receiver constraints; do not duplicate implementations when one handler already satisfies the contract.
5. **Share actor fields through verified storage.** CoD4 SP fields absent in the MP actor sidecar should be connected to real matching actor state or extension values. Add source/owner metadata per field so a T4-owned value does not silently impersonate an IW3/IW4 field.
6. **Build a separate compiler compatibility harness after the active source is ready.** Compile each script in a fresh isolated script/compiler context, record source path and location, and destroy compiler/link state after any failure. Continue with the running authoritative runtime only after compile inputs and static results are reviewable.

## Recommended next batch

1. Add the six native resolver names in one campaign adapter pass: ClearAllCorpses, Objective_String, objective_additionalposition, getNormalizedMovement, AngleClamp180, and AbsAngleClamp180. Reuse the existing corpse, objective, player-command, and angle helpers where their behavior matches.
2. Add real MP actor storage/getters for engageMinDist and engageMaxDist and verify the remaining four actor field differences.
3. Fix CommitSave and implement the checkpoint-aware IW4 mission failure/mission success transition contract before relying on natural mission progression.
4. Run a dedicated isolated native-name and GSC compiler harness against the 253 candidate files after the active source is stable; separate exact compiler errors from provider-gated runtime incompatibilities.
5. Validate vehicle path state and actor navigation from the authored Team Player sequence, using the unified MP session and its IW4 asset provider.

## Remaining uncertainties

- No script compiler or live Team Player run verified the six resolver gaps as emitted compile diagnostics. They are source-proven unresolved routes with exact retail callsites.
- The native source inventory's 42-row unavailable/mode-gated count models CoD4 campaign routing. It does not represent a fully corrected IW4 resolver, and its categories include at least one false positive for IW4 (setspawnerteam) and one T4-only angle helper incorrectly suggestive of original CoD4 parity.
- MW2's exact return values, argument coercions, edge conditions, method receiver types, and case behavior remain unverified for several added shims. IW4L catalog names corroborate spellings only.
- Compiler lowering for foreach, childthread, thisthread, dynamic calls, and file-scope constants has not been compared against retail IW4 bytecode/runtime semantics.
- Dvar existence, full dynamic script loading, runtime actor type reachability, vehicle path data equivalence, complete actor corpse behavior, checkpoints, mission failure UI, and overall mission completion remain unverified.

