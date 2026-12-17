# IW3 SP/MP Character Model Compatibility Investigation

Date: 2026-11-27  
Scope: CoD4 IW3 player and campaign actor compatibility in the unified MP runtime  
Disposition: Investigation only. No production code, scripts, fastfiles, installed game assets, or deployed build were changed.

## Executive finding

The companion’s reported spine distortion matches a confirmed skeleton-contract mismatch: the campaign model body_complete_sp_usmc_zach is evaluated by the MP player XAnim tree and MP player controller. The engine binds XAnim tracks to DObj bones by name. It does not retarget a track when a same-named bone has a different parent or local bind frame, and it skips tracks whose names are absent.

The Zach asset has none of the six MP player torso-control names: back_low, back_mid, back_up, neck, head, pelvis. MP player code computes view-pitch distribution for those names; on Zach, lookups fail and those rotations become no-ops. Zach’s j_spinelower also has a different parent and a derived local bind rotation 120.83° from the MP assault body, even though its model-space bind transform is effectively the same. A matching bind pose and bone name therefore do not make the rigs interchangeable.

This identifies the incompatibility that explains the symptom. The live upward-aim pose was not captured in this pass, so the exact frame where the visible twist first appears remains to be confirmed with pose matrices. The most likely sequence is MP XAnim data mapped onto Zach by name without bind-frame correction, followed by MP pitch distribution failing on absent controller bones.

## Scope, preservation, and current state

The authoritative source inspected was C:\CODmashup\Sources\JohnShootsgood; the unified MP-only Release reference remains C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122. The Bot Warfare script still selects body_complete_sp_usmc_zach (scripts/iw3_campaign_bot_warfare.gsc:31,125). No companion behavior or aim/shot logic was changed.

The source worktree already contained extensive unrelated and in-progress changes. This investigation added only this report and two JSON evidence files under docs/reports/iw3_sp_mp_character_model_compatibility_2026-11-27/. Full OAT exports and disposable analysis scripts are in the permitted, separate research directory C:\CODmashup\Research\CharacterCompatibilityIW3\.

Read-only Game Control status found an active MP bog_b process (PID 4288, frame 92240 at query time). I did not issue a command, capture, restart, or focus change. The session log identifies the unified runtime and companion script but contains no pose capture or bone matrices. The user’s gameplay report is accepted as the reproduction; this investigation did not independently reproduce upward aiming or compare it live against an MP body.

The CoD4 installation at D:\SteamLibrary\steamapps\common\Call of Duty 4 contains the CoD4 tool/reference layout (sp_tool.exe, mp_tool.exe, raw, model_export, xanim_export) alongside retail game files. The local OpenAssetTools checkout is C:\CODmashup\Git Sources\OpenAssetTools, commit 2826174cf74dd6a94bcc0a1b96c1967aa3d8d760 (v0.34.0-25-g2826174); built Unlinker.exe and Linker.exe are in build\bin\Release_x86. Unlinker successfully listed and exported IW3 XModels and XAnimParts from read-only CoD4 retail zones and the copied campaign model zone. The local pinned build was verified by those exports. [OpenAssetTools supported asset types](https://github.com/Laupetin/OpenAssetTools/blob/main/docs/SupportedAssetTypes.md)

## Confirmed skeleton comparison

The comparison uses OpenAssetTools XMODEL_EXPORT v6 decoded from IW3 fastfiles:

- SP: the exact named body_complete_sp_usmc_zach asset in the copied iw3_campaign_sp_actor_models.ff session mod zone; two other SP bodies from bog_b.ff; and an SP/MP faction pair from the campaign zone and mp_crash.ff.
- MP: body_mp_usmc_assault and body_mp_usmc_recon from mp_crash.ff; body_mp_arab_regular_assault for the second faction pair.
- Native MP assembly reference: the CoD4 raw character definition selects body_mp_usmc_assault and attaches head_mp_usmc_tactical_mich.

| Asset | XModel bones | Shared names vs partner | Parent mismatches | Notable structure |
|---|---:|---:|---:|---|
| body_complete_sp_usmc_zach | 95 | 42 vs MP USMC assault | 10 | No pelvis; spine chain j_spinelower → j_spineupper → j_spine4; no torso_stabilizer, back_low, or back_mid |
| body_mp_usmc_assault | 51 | 42 vs SP Zach | 10 | j_mainroot → pelvis → torso_stabilizer → j_spinelower → back_low → j_spineupper → back_mid → j_spine4 |
| body_mp_usmc_recon | 51 | 42 vs SP Zach | 10 | Same broad MP USMC body-family spine/control pattern |
| body_complete_sp_usmc_mark | 103 | 45 vs MP USMC assault | 11 | SP actor-family hierarchy with extra facial/finger bones; lacks MP pelvis/back controls |
| body_complete_sp_usmc_vasquez | 104 | 43 vs MP USMC assault | 11 | Same broad SP actor-family distinction, with additional asset-specific differences |
| body_complete_sp_arab_regular_asad | 95 | 42 vs MP Arab assault | 10 | SP root/spine pattern; lacks MP pelvis/back controls |
| body_mp_arab_regular_assault | 54 | 42 vs SP Asad | 10 | MP pelvis and intermediate spine-control structure |

The native MP assault head asset contains 62 bones. The authored MP character pairs it with the 51-bone assault body, giving 113 source submodel bones before DObj duplicate-part mappings and weapon/equipment additions. This differs from the current single 95-bone Zach composite. DObjCreateDuplicateParts sums submodel bone counts, builds duplicate mappings by bone name, and enforces a 128-bone limit (src/xanim/dobj.cpp:203,227-345). The active bot’s runtime DObj submodel order was not queried.

The most diagnostic numeric result is j_spinelower on Zach versus MP assault:

- Model-space bind translation differs by about 0.00020 units and model-space bind rotation rounds to 0.000° in the OAT export.
- Parent differs: Zach uses j_mainroot; MP assault uses torso_stabilizer.
- Derived local translation differs by 7.31 units and local rotation by 120.83°.

So the two bones sit in almost the same model-space bind pose, while their parent-relative animation frames differ sharply. j_spineupper and j_spine4 also have different parent names because MP inserts back_low and back_mid; their derived bind transforms are nearly aligned in this pair. Other models show small limb-transform variations too.

The machine-readable comparison contains each bone’s index/name/parent, model-space bind basis and translation, derived local transform, tags, per-bone vertex-weight summaries, and shared/missing/extra/parent/transform comparisons:

- [Skeleton comparison JSON](evidence/skeleton_comparison.json)

OAT’s XMODEL_EXPORT writer emits model-space/global bind transforms, not local transforms. The JSON derives local transforms from the parent basis. Export values are rounded to six decimals. The weight summary reflects the exporter’s vertex merge rules.

### Attachments, classifications, collision, and ragdolls

Zach and MP assault both contain tag_weapon_left, tag_weapon_right, and tag_weapon_chest; their bind-space transforms are within about 0.001 units and 0.1°. That supports bind-pose attachment alignment, but does not prove correct placement through aim/reload. Zach lacks tag_inhand, tag_stowed_back, and tag_stowed_hip_rear, present on the MP assault body. The MP character has separate body/head submodels; Zach is one complete model.

The native XModel holds partClassification, boneInfo, collision-surface, physics-preset, and physics-geometry fields (src/xanim/xmodel.h; see also [COD Engine Research: CoD4 XModel](https://codresearch.dev/index.php/XModel_Asset_(CoD4))). XMODEL_EXPORT v6 omits retail partClassification, XBoneInfo, collision surfaces, and physics data. The JSON marks classification unavailable rather than substituting compile-time partclassification.csv guesses. DObj code uses partClassification and boneInfo during surface/bone computations (src/xanim/dobj.cpp:702-833), so a converter must preserve or author these fields from authoritative IW3 data. Hit-location behavior, collision traces, severing, and ragdoll setup are not verified for converted assets and must be acceptance gates.

## Confirmed engine path and first incompatibility boundary

### MP player animation and model assembly

1. BG_UpdatePlayerDObj takes clientInfo.model, adds the weapon and up to six named attachments, and creates/updates the player DObj (src/bgame/bg_animation_mp.cpp:2113-2180).
2. BG_PlayerAnimation updates MP legs and torso lerp frames (src/bgame/bg_animation_mp.cpp:1480-1498). CoD4’s raw/animtrees/multiplayer.atr explicitly separates torso-only pt_, legs-only pl_, and full-body pb_ tracks.
3. XAnimGetAnimMap maps each XAnim track to a DObj bone by script-string name. An absent name receives sentinel index 127; the function does not compare parent chains, bind axes, or transform motion (src/xanim/xanim.cpp:737-775). XAnimCalcLeaf evaluates the mapped channels (src/xanim/xanim_calc.cpp:716-772), then DObjCalcAnim evaluates the tree into DObj animation matrices (src/xanim/xanim_calc.cpp:1674-1720).
4. BG_Player_DoControllersInternal calculates torso/head pitch, yaw, and lean over six control slots (src/bgame/bg_animation_mp.cpp:1237-1450). Those names are exactly back_low, back_mid, back_up, neck, head, pelvis (src/game_mp/g_active_mp.cpp:29-37). Server and client resolve and apply them separately (G_PlayerController, src/game_mp/g_active_mp.cpp:1180-1210; CG_Player_PreControllers, src/cgame_mp/cg_ents_mp.cpp:52-74).
5. DObjGetBoneIndex writes 255 when a name is absent (src/xanim/dobj.cpp:1107-1151); DObjSetControlTagAngles treats 254/255 as absent and returns without applying a rotation (src/xanim/dobj_utils.cpp:226-237). Zach has none of the six names. The selected native MP assault body has five (pelvis, back_low, back_mid, neck, head); back_up is missing there too. MP aiming pitch is distributed over a named skeleton profile, not inferred from whichever bones a model happens to have.
6. Rendering consumes the evaluated pose through R_DObjCalcPose → CG_DObjCalcPose (src/gfx_d3d/r_model_pose.cpp:252-272). The renderer is downstream of the first known mismatch.

### Campaign actor path and reverse direction

Campaign actors retain their actor animation tree and state machine in the MP host. The generic human actor tree is obtained and installed when the actor DObj is created (src/game_mp/actor_runtime/game_mp/actor_mp.cpp:432-442,992-1028). Actor animation APIs update actor tree state (src/game_mp/actor_runtime/game/actor_animapi.cpp); actor root deltas and poses remain on the actor path. Replacing an actor’s XModel does not switch it to player movement.

The same name-only XAnim/DObj binding risk applies in reverse. An MP body assigned to an actor can lose actor tracks absent from that body or evaluate a shared-name local transform in an incompatible parent frame. This is not symmetric proof: SP→MP and MP→actor have different track sets, controllers, attachments, root-motion and death behavior.

### Root-cause confidence

**Confirmed:** the campaign Zach rig is being used with MP player animation/controller assumptions its skeleton does not satisfy. The first incompatibility boundary is name-only animation-to-DObj mapping, followed by controller lookups for absent bones.

**Strongly supported explanation:** local XAnim channels are interpreted without bind-frame retargeting, and torso-pitch distribution becomes a no-op on Zach’s missing control bones. This matches the reported upper-body and weapon-posture distortion when aiming up.

**Not isolated:** no per-frame capture shows the first malformed transform for neutral, horizontal, or upward aim. The visible contribution from animation tracks versus controller loss needs a same-frame pose trace.

## December 7 follow-up: current bog_b player conversion

The prior finding above describes the original 95-bone SP Zach source model. It does not describe the asset currently assigned to the human player. The current campaign script assigns `body_complete_sp_usmc_zach_as_mp_hitbox`; its loaded support fastfile has an OAT readback with the native MP USMC assault 51-bone hierarchy, including `pelvis`, `back_low`, `back_mid`, `neck`, and `head`. The old “missing controller bones” explanation therefore does not by itself explain the current head/neck gap.

A read-only 1280×720 bog_b capture at frame 44676 shows the character from below while aiming steeply upward, with the reported separation visible: `C:\CODmashup\Research\CharacterCompatibilityIW3\live-bog_b-current.png`. The live console confirms assignment of the converted Zach model. This is a visual reproduction only; the frame’s player pitch and bone matrices were not logged.

The current compatibility converter uses exact-name weight mapping by default. Its readback has no skin weights on the added MP controller bones: 328 influence records remain on `j_mainroot`, 788 on `j_spinelower`, 807 on `j_spineupper`, 37 on `j_neck`, and 1,016 on `j_head`. The native CoD4 `source_data/multiplayercontrollers.csv` maps the player-driving joints to `pelvis`, `back_low`, `back_mid`, `neck`, and `head`; the MP skeleton places these controls at the corresponding source bind joints. This is a concrete conversion mismatch and a stronger current candidate than the prior missing-bone diagnosis.

The reusable MP profile now applies that controller mapping, including routing facial skin groups through `head`. A generated candidate XMODEL_EXPORT was checked without touching the loaded fastfile; its weight records move onto `pelvis` (393), `back_low` (788), `back_mid` (807), `neck` (37), and `head` (1,500). The original runtime fastfile and assigned asset remain unchanged. The candidate has not been compiled by the native CoD4 converter, loaded into bog_b, or visually tested at pitch extremes. Do not treat the profile edit as a verified fix until those gameplay checks pass.

No player camera, weapon aim correction, pitch limits, campaign script, or map-specific model assignment was changed. Other SP-to-MP conversions using this profile may share the same weight-routing defect; no other character was changed or tested in this follow-up.

## Animation data and external precedents

OAT decoded representative CoD4 compiled clips:

- MP pb_stand_alert, pb_stand_ads, and pb_prone_aim from common_mp.ff each carry 103 bone-track names; each includes torso_stabilizer, absent from Zach.
- SP stand_aim_down from common.ff carries 102 track names and includes j_mainroot, j_spinelower, j_spineupper, and j_spine4, without torso_stabilizer.

The tree and clips show different authoring expectations. These are representative assets, not proof that a specific pb_* clip is active at the user’s reported frame. Animation evidence compares track names, not sampled quaternions or blend weights.

- [Animation track comparison JSON](evidence/animation_track_comparison.json)

External precedents:

- **IW4cine** explicitly documents that its IW4 SP/MP player models differ around the spine and interchange breaks animation. That supports the problem class; the local CoD4 comparison is the IW3 evidence. [IW4cine documentation](https://sortileges.github.io/iw4cine/help)
- **WaW research was skipped** at the user’s direction.
- **MWR to IW3** documents replacing CoD4 MP player models and world weapons with MWR models, and says it can be combined with animation mods. Its GitHub does not document rerigging or runtime retargeting; the linked raw-files Drive URL returned 404 during review. It is a model-porting precedent, not proof of universal compatibility. [MWR to IW3 README](https://github.com/Politohh/MWR_to_IW3/blob/main/README.md)
- **Killtube’s tutorial** is a CoD1 conversion article that describes replacing source bones with a target-game skeleton, scaling geometry, and repositioning hands. It illustrates manual rebind/rerig practice, not CoD4 runtime compatibility. [Killtube tutorial](https://killtube.org/archive/index.php/t-1946.html)
- **BetterBlenderCOD / BetterBetterBlenderCOD** import/export XModels and XAnims. The latter README describes cosmetic-bone support and normalization for over-weighted bones. These are authoring/inspection tools, not retargeters by themselves. [BetterBlenderCOD](https://github.com/marv7000/BetterBlenderCOD), [BetterBetterBlenderCOD](https://github.com/shiversoftdev/BetterBetterBlenderCOD)
- **CoD4 Rewrite** independently reimplements CoD4 MP and reads IW3 fastfiles/XModels. It is useful as a secondary format reference; it does not claim SP character models work with native MP player animation. [CoD4 Rewrite](https://github.com/Nilbong/COD4-Rewrite)
- The referenced **YouTube model tutorial** could not be fetched (YouTube throttled the request) and is not used as evidence. [CoD4 custom character tutorial](https://www.youtube.com/watch?v=RuDLv8CVk3Q)

## Solution architecture

| Approach | What it can fix | Benefits | Material risks | Assessment |
|---|---|---|---|---|
| Automated offline XModel conversion | Rebuild a source appearance on the destination entity family’s canonical rig; reparent/insert bones and transfer weights | Deterministic; no per-frame retarget cost; original assets remain immutable | Must preserve head/face bones, tags, weights, hit classification, collision, LOD, ragdoll and attachment data | Best first production architecture |
| Runtime animation retargeting | Convert source animation transforms to a different DObj skeleton at runtime | Retains original appearance rig; could support many profiles | Must handle hierarchy/bind frames, missing and one-to-many bones, translation, additive/delta/root motion, attachments, server/client determinism, caching, CPU and ownership | Possible later fallback; high complexity |
| Skeleton-aware procedural controllers | Route pitch/yaw/lean over a profile-specific set of bones | Small layer can restore controller distribution | Does not repair incompatible XAnim channels, bind frames, tags, weights, hit locations, or actor clips | Useful adapter only; insufficient alone |

**Recommendation:** generate immutable compatibility XModels on the target entity-family skeleton, backed by explicit IW3 skeleton profiles and a small profile-aware controller/attachment adapter where conversion alone does not normalize controls. Start with Zach→MP and verify the whole player pose sequence. Then handle MP body+head→campaign actor as a separate conversion and validation path. Preserve the source model and entity behavior. Do not rewrite the renderer, mutate shared source XModels, or alter Bot Warfare aim/shot logic.

The converter must use target-skeleton global bind matrices to derive destination local transforms and transfer weights by declared mapping. It must carry or rebuild every field affecting DObj, skinning, attachments, hit location, collision, and ragdolls. Keep facial/finger bones where safe, define an explicit mapping where not, and enforce the 128-bone limit for full body/head/weapon/equipment DObjs.

## Dependency-ordered implementation plan

1. **Freeze baselines and define profiles.** Record hashes for bot scripts, unified Release, SP body/head, MP body/head, player tree and actor tree. Add a read-only extractor for native and assembled skeletons: hierarchy, compressed and decoded local transforms, model-space bind transforms, classification, weights, tags, boneInfo, collision and submodels.
2. **Build offline pose fixtures.** Evaluate bind pose, pb_stand_alert, pb_stand_ads, movement, crouch/prone and fire/reload clips against MP assault and SP Zach. Capture the six controller outputs plus pre-animation/base matrices, post-DObjCalcAnim matrices, post-controller local/world matrices, active XAnim nodes/weights/time, DObj parents/names and tag transforms. Include true playerAngles and weapon direction. Compare server and client at the same frame.
3. **Prototype a separately named Zach→MP asset.** Preserve originals. Map Zach spine, pelvis, shoulder, head, wrist and weapon-tag geometry to the MP body/head profile. Emit a machine-readable conversion report and reject missing weights/tags, bone-limit overflow, or lost collision/classification data.
4. **Use the existing MP player path for behavior.** Select the generated appearance through the current player model route. Leave movement, MP animation tree, weapon handling, bot logic and campaign lifecycle unchanged. Verify all controller lookups and attachment tags on the generated DObj.
5. **Prove SP→MP gameplay and regression.** Run the complete matrix below with the autonomous bog_b companion and repeat ordinary CoD4 MP with native models.
6. **Implement MP→actor separately.** Convert an MP USMC body+head to an actor-profile asset. Keep actor state transitions, scripted clips, root motion, firing and death on the actor path. Validate on a campaign actor before generalizing.
7. **Expand profiles and harden ownership.** Add Gaz, Griggs, Price, enemy SP models, more MP factions, multiple bots and existing actors only after base acceptance. Key caches by immutable asset identity/profile version, invalidate DObj/animation/tag caches on replacement, register identical assets on server and clients, and measure multi-bot cost.
8. **Consider runtime retargeting only for unsupported rigs.** If some family cannot be converted without loss, add a profile-driven fallback with explicit additive/root-motion rules and paired server/client tests.

Primary implementation sources are src/xanim/xmodel.h, src/xanim/dobj.cpp, src/xanim/xanim.cpp, src/xanim/xanim_calc.cpp, src/bgame/bg_animation_mp.cpp, src/game_mp/g_active_mp.cpp, src/cgame_mp/cg_ents_mp.cpp, src/cgame_mp/cg_players_mp.cpp, src/gfx_d3d/r_model_pose.cpp, and src/game_mp/actor_runtime/.

## Future acceptance matrix

These are future implementation tests; none was run here. Each row must record local/world transforms, parent chains, tags and controller outputs for every pose.

| Entity behavior | Appearance rig | Required sequence | Additional criteria |
|---|---|---|---|
| Native MP player | Native MP body + head | Idle; horizontal/up/down aim; torso turn vs legs; walk/run; crouch/prone; ADS; fire/reload; transitions; death | Native tags, hit regions, collision, LOD and ragdoll |
| Native campaign actor | Native SP actor model | Idle/aim up/down; turn; walk/run; crouch/prone; fire/reload; scripted clips; root motion; death | Native actor state machine, attachment points, hit regions and ragdoll |
| MP player with SP model | Zach first, then Gaz/Griggs/Price and enemy models | Full player sequence, local and remote clients | bog_b companion still follows/navigates/targets/shoots and handles weapons; visual pose follows true view angles; campaign lifecycle unchanged |
| Campaign actor with MP model | MP assault body + tactical Mich head first | Full actor sequence including scripts/root motion | Native actor behavior, attachments/equipment, damage locations and death |

For all four combinations, separately verify weapon hand placement, weapon/stowed tags, muzzle effects, ADS/reload, hit-location classification, collision traces, severing/hidden parts if used, ragdoll initialization, LOD, shadows, model replacement, network registration, multiple bots and CPU/memory. Ordinary CoD4 MP remains the regression baseline.

## Remaining uncertainties and next instrumentation

- The live foreground process was intentionally left untouched. There is no independent pose capture for idle, horizontal/up/down aim, movement, stances, firing/reload, death, or a known-good MP comparison.
- The exact frame-local cause remains to be isolated. Log XAnim mapped indices and base transforms, DObjCalcAnim result, controller names/angles, post-controller local matrices, final world matrices, and tag_weapon_right/hand matrices. Capture server/client playerAngles and weapon direction together.
- Animation evidence compares track-name sets, not the live blend state or sampled quaternions. A follow-up should capture current XAnim nodes, weights, time, keyframe values, additive/delta flags, and actor/player tree routes.
- XMODEL_EXPORT omits native partClassification, boneInfo, collision surfaces, physics and complete DObj state. A read-only IW3 fastfile parser or runtime DObj dump must add these before a converter can be called lossless.
- The MP body/head pair comes from character_mp_usmc_assault.gsc; exact active bot DObj submodel order was not queried.
- Model replacement cache invalidation, network asset registration, script-string lifetime, 128-bone limits, and server/client pose parity remain implementation-time checks.
- No WaW assets or behavior were reviewed, per the user’s direction.

## Follow-up: native MP body round-trip and pose diagnostics

The earlier controller-remapped Zach fastfile was not treated as the authentic MP control. A separate round-trip was built from the extracted `body_mp_usmc_assault_lod0.xmodel_export` with the corrected converter invocation (`converter.exe -nocachedownload -single xmodel body_complete_sp_usmc_zach_as_mp_hitbox -verbose`, from the project `bin` directory), then linked as `iw3_xmodel_compatibility.ff`. OAT readback verified the round-tripped body has the native 51-bone hierarchy, 2,505 exported vertices, and 4,802 faces. The linked zone hash is `CCEB4E442B352074B57CC7EAE094BF9E3B39523B3C424C2087013B6E94F0BFDC`. This corrects the prior tool invocation issue: omitting the positional `xmodel` asset argument had caused an earlier link attempt to retain stale model data.

The control zone was staged into both campaign mod directories and the AMD64 Release zone directory. A fresh process loaded `iw3_xmodel_compatibility` and the runtime DObj diagnostics observed the control's 51-bone model, five surfaces, and 4,802 triangles. That confirms the control fastfile data was active for this run. The missing retail image warning and the test's one-model DObj limit the visual/material conclusions; the normal native MP body/head/equipment assembly was not reproduced as a control.

Controller diagnostics in that run showed all six player-controller angle vectors finite and zero at the sampled neutral state. The `j_spine4` animated quaternion and translation were finite, while `j_neck` and its descendants (`neck`, `j_head`, `head`) were already non-finite. This appeared in the authentic MP body round-trip as well as earlier Zach observations, so non-finite head-chain output alone does not establish a Zach-specific weight defect. It also does not prove an engine-wide defect: the standalone control DObj did not include the native player submodel assembly, and an explicit upward/downward pose sample was not obtained.

The relevant source chain is now narrowed to `CG_Player_PreControllers` in `src/cgame_mp/cg_ents_mp.cpp`, which resolves the six names (`back_low`, `back_mid`, `back_up`, `neck`, `head`, `pelvis`); `BG_Player_DoControllersSetup` / `BG_Player_DoControllersInternal` in `src/bgame/bg_animation_mp.cpp`, which derive and ease the angle vectors; `CG_Player_DoControllers` in `src/cgame_mp/cg_pose_mp.cpp`; `DObjSetControlTagAngles` / `DObjSetAngles` in `src/xanim/dobj_utils.cpp`; and XAnim/DObj skeletal composition in `src/xanim/xanim_calc.cpp` and `src/xanim/dobj_skel.cpp`. At the sampled state the controller vectors were not the source of the first invalid matrix. The exact producing XAnim part or DObj assembly interaction remains unisolated.

The best compiled Zach controller-remap candidate remains `candidate-full-controller-remap.ff` (SHA-256 `B2BB0569BE28AF4BCCE78A6F1233C38665D35C7DF12287BEEC0463E05EBA16B8`). Earlier gameplay observations attributed to this remap are not valid candidate evidence: startup had restaged the old 008B compatibility zone into the campaign home. The corrected B2BB fastfile is now loaded and its live surface weights are verified, but its visible seam acceptance remains pending. The later head-source remap has no accepted visual result either. Neither candidate may be described as a proven correction.

This follow-up does not complete the assignment. It did not prove the neck-gap root cause, produce a repaired original-looking Zach model, run the required posture/weapon/movement matrix, or leave a corrected-character acceptance capture. The next valid experiment must reconstruct the normal MP player DObj assembly (including its body/head and any attached models), capture pre-animation, post-animation, post-controller and final world matrices for matching neutral/up/down poses, and compare those results against the original Zach candidate at the affected seams. Conversion should not be generalized until that evidence identifies a repair that survives the live matrix.

## Sources and evidence

- Source root: C:\CODmashup\Sources\JohnShootsgood
- Unified MP-only Release reference: C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122
- Retail CoD4 zones: D:\SteamLibrary\steamapps\common\Call of Duty 4\zone\english\common.ff, common_mp.ff, bog_b.ff, mp_crash.ff
- Exact named composite from copied session zone: iw3_campaign_sp_actor_models.ff
- OAT summary JSON: evidence\skeleton_comparison.json, evidence\animation_track_comparison.json
- Full disposable exports and XAnim dumps: C:\CODmashup\Research\CharacterCompatibilityIW3\
- Format references: [COD Engine Research: CoD4 XModel](https://codresearch.dev/index.php/XModel_Asset_(CoD4)), [OpenAssetTools supported asset types](https://github.com/Laupetin/OpenAssetTools/blob/main/docs/SupportedAssetTypes.md)


## December 8 follow-up: native split-model assembly test

The earlier mapped single-model candidates remain rejected: the B2 controller-remapped fastfile and a later head-source remap both showed a visible gap in live gameplay. I tested the original retail SP pair as separate DObj models instead of flattening its head into the body. The test used the existing unified MP bog_b session, one human and no Bot Warfare clients; the temporary script selected `body_sp_usmc_zach` and attached `head_sp_usmc_zach_zach_body` at `j_spine4`, with player pitch set to -80 for stress observation. The test harness has now been restored in source and copied into the authoritative Release `campaign_scripts` staging directory.

Runtime diagnostics confirmed the loaded DObj contained three models: `body_sp_usmc_zach` (50 bones), the normal M4 world model, and `head_sp_usmc_zach_zach_body` (60 bones; parent tag `j_spine4`). At the extreme test pitch the body's duplicate `j_neck` and `j_head` matrices were non-finite, as they had also been in the authentic MP body's unused head chain. The SP body surface remained valid (3,988 triangles, 3,661 vertices, zero invalid influences and zero non-finite transformed vertices). The attached head's `j_spine4`, `j_neck`, and `j_head` matrices were finite, its bone map was 60/60, and the four head LOD0 surfaces emitted by the current diagnostic logger reported zero invalid influences and zero non-finite vertices. The retail head export has nine surfaces and four LODs; this logger did not emit all of them, so complete surface/LOD validation is still outstanding.

This supports an important structural distinction: the authored SP Zach is a 50-bone body plus a 60-bone head attached at `j_spine4`; flattening it into one 95-bone export changes its DObj relationship and makes head geometry depend on the body's duplicate neck chain. However, this is not yet a demonstrated root cause or accepted repair. A matching in-game visual seam check was not possible: the extreme-pitch third-person camera intersected the character and the screenshots show a close clipped body view. The inspection-only camera offset was reset to its prior `-120 0 14` value. No camera logic or aim limits were changed.

The existing converter supports one source XModel per invocation and has a separate attachment-root rebase profile for heads; it does not currently assemble and validate a body/head character pair as one compatibility unit. Thus, the structural test identifies a practical next experiment but does not prove that preserving the authored SP pair gives correct MP animation, hit locations, ragdoll, equipment, or full-aim-range behavior. The alternative of converting each geometry region onto its correct native MP body/head assembly also remains unproven. Do not promote the split-model test or either prior remap candidate as a repair.

The captured split-model gameplay frame is `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\2ac8b811-c966-4876-af58-7c19e221ccd3\artifacts\capture_000027_frame_00020687.png`; it is explicitly a clipped diagnostic view, not an acceptance capture. The current process had no engine or script errors, but no pose/weapon/movement acceptance matrix was run. The source and staged test script are restored to the prior converted-model assignment. The runtime is still running on bog_b with the diagnostic split model already resident; a fresh script/map load would be required to apply the restored assignment.

**Status:** The assignment remains incomplete. There is no verified visible correction, complete pose matrix, compiled repaired Zach asset, automated pair-aware validator, matching before/after capture, or corrected-character foreground handoff. Keep the separated authored-pair test as a strong structural lead and continue only after obtaining a clear external third-person view at repeatable pitch angles without changing the camera implementation.

## December 8 follow-up: corrected split-pair seam evidence and controller path

This section corrects the earlier December 8 note's interpretation of the first closest-vertex metric. The unfiltered 0.1044-unit closest pair came from the head's `mtl_eye_highlight` surface, so it was not evidence about the body/head seam. Filtering to the body and head skin surfaces still selected head surface 0 vertex 89, influenced by `j_helmet`; that 0.5589-unit value also was not a neck-specific measurement.

The improved diagnostic restricted candidate vertices by skin influence: body vertices with `j_spineupper` or `j_spine4` weights, and head vertices with `j_spine4` or `j_neck` weights, excluding the eye-highlight surface. At both tested extreme player pitches (+85 and -85 degrees), it found 1,905 body and 57 head candidates. The minimum was 0.1044 model units, pairing body surface 0 vertex 422 with head surface 2 vertex 1614. The player-controller diagnostic independently logged the tested -85-degree view as approximately -84.996 degrees in `back_up`, with -33.998 and -50.997 degrees in `back_low` and `back_mid`; on the original SP pair all six MP controller tags (`back_low`, `back_mid`, `back_up`, `neck`, `head`, `pelvis`) resolve to 255 and receive no procedural rotations. This is a filtered minimum-distance observation, not a complete seam-closure metric or proof of visually acceptable deformation.

The same run confirmed the SP body's duplicate `j_neck` and `j_head` transforms become nonfinite under this MP player tree, while the body's skin remains finite and the separately attached retail Zach head's `j_spine4`, `j_neck`, and `j_head` transforms remain finite. The head is attached to the body's `j_spine4`. This makes the separate authored SP assembly a useful isolation case: it avoids using the body's duplicate head chain for head geometry, but it still lacks the six MP controller names and has not passed a visual gameplay check.

The MP pre-controller path resolves those six names once in `CG_Player_PreControllers` (`src/cgame_mp/cg_ents_mp.cpp`) and `DObjSetControlTagAngles` silently ignores indices 254/255 (`src/xanim/dobj_utils.cpp`). A possible model-aware fallback would map MP torso controls to SP joints and resolve `neck`/`head` specifically on the attached head model; it has not been implemented because it could layer procedural rotations onto incompatible MP XAnim channels or double-apply motion. The source hierarchy and a bone name alone do not establish that such a mapping is behaviorally correct.

The current screenshot remains non-acceptance evidence: the third-person camera is clipped into nearby geometry at -85 degrees, so the character seam cannot be visually judged. Capture `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\d96851b1-1070-4e8a-bf6e-3203c1aee343\artifacts\capture_000035_frame_00015473.png` records the diagnostic frame. The temporary SP-pair model assignment, forced pitch and bot-count override were removed from the source GSC and its Release staging copy; both files now have SHA-256 `E6A81CFE538EED5DAB4F36450FC2E39AA16578BB46F09F058E50ECE3EDFC0616`. The running process still has the already-loaded diagnostic assembly until the next script/map reload.

### Compiled hierarchy cross-check

An earlier controller-remapped runtime log prints unexpected parent names for some local bones (`back_mid`→`j_coatfront_ri`, `j_spine4`→`j_coatrear_le`, `neck`→`j_hip_le`). That initially suggested the compiled candidate had a malformed hierarchy. A direct comparison now shows the 51 `BONE index parent name` declarations in the linked fastfile's OAT readback are byte-for-byte identical to those in the authentic `body_mp_usmc_assault` export, including `back_mid`→`j_spineupper`, `j_spine4`→`back_mid`, and `neck`→`j_neck`. The loaded zone hash matches the preserved `candidate-full-controller-remap.ff` provenance hash `B2BB0569BE28AF4BCCE78A6F1233C38665D35C7DF12287BEEC0463E05EBA16B8`.

The discrepancy between that compiled-fastfile readback and the earlier live diagnostic's parent names remains unexplained. It may be a runtime asset ownership/loader issue or an error in the diagnostic's interpretation of the loaded parent offsets; neither has been isolated. Therefore the live parent-name output is not currently valid evidence that the exported/compiled hierarchy itself is wrong. The next comparison must inspect the loaded `XModel::parentList` offsets and bone ordering directly and reconcile them with this exact fastfile before changing hierarchy or loader code.

**Status:** no corrected asset or controller adapter has been accepted. The remaining work is to make an external repeatable pose view, compare the converted Zach and authentic MP body/head under identical animation/controller state, fix and compile the actual offending asset or adapter, and complete the required pose, weapon, movement, attachment and regression matrix. Do not cite either earlier unfiltered metric as seam evidence.

## December 8 follow-up: compiled candidate influence audit

A direct parser count on the linked candidate's OAT readback export confirms that the converted model contains 3,388 vertices and 5,443 skin influences across 51 bones. The canonical `body_mp_usmc_assault` control export has 2,505 vertices and 4,438 influences across the same 51-bone hierarchy. The candidate routes 788 influences through `back_low`, 807 through `back_mid`, 37 through `neck`, and 825 through `head`; it has no `back_up` bone, matching the authentic assault profile. The native assault body instead has 337 `back_low`, 269 `back_mid`, 794 `j_spine4`, and 350 `pelvis` influences, with no `neck` or `head` influences on that body export. These counts demonstrate that the conversion readback has the intended named controller weights; they do not prove that the mapped regions deform compatibly.

The live max-up diagnostic on the converted candidate resolved `back_low`, `back_mid`, `neck`, `head`, and `pelvis` to controller tags 11, 18, 29, 36, and 2; `back_up` resolved to 255 as on the native assault profile. At approximately -84.996 degrees of player view pitch, the corresponding controller angles were -33.998, -50.997, +25.499, +59.497, and 0 degrees. The `head` alias's sampled animated transform was non-finite, while the skinning diagnostic reported zero non-finite output vertices for all seven candidate surfaces. The discrepancy is unresolved: the current surface diagnostic validates packed bone offsets but does not report per-bone compiled influence counts, so it cannot yet establish whether the bad alias participates in the affected surface output. Treat the NaN as a high-priority lead, not a demonstrated cause.

A temporary attempt to switch the live player to authentic `body_mp_usmc_assault` did not take effect: the session log continued to show the previous converted-Zach assignment, and the captured frame remained clipped. No MP control comparison was obtained. The forced-pitch source GSC driver has since been removed; source and Release staging copies now match SHA-256 `E6A81CFE538EED5DAB4F36450FC2E39AA16578BB46F09F058E50ECE3EDFC0616`. The live process still requires a script/map reload before that cleanup can affect its already-running script thread.

The candidate was compiled with the generic `animated` GDT profile. Its native 51-bone hierarchy and export weights survive the fastfile readback, but compatibility metadata such as MP bone classification and controller definitions have not been verified. The report's prior finding remains: mapped weights and matching hierarchy are necessary but not sufficient for an MP-compatible character. Do not accept the candidate until per-bone runtime surface usage, native control behavior, and a clear external visual comparison at supported pitch angles agree.

### December 8 follow-up: per-bone compiled-surface diagnostic

To resolve the export/runtime discrepancy, the runtime skinning diagnostic now counts each valid packed blend influence by local model bone and reports per-surface use for `pelvis`, `back_low`, `back_mid`, `back_up`, `neck`, `head`, `j_spine4`, `j_neck`, and `j_head` on the converted candidate. The existing authenticity and range checks remain in place. The AMD64 Release target `KisakCOD-Unified` built successfully at `C:\CODmashup\Build\JohnShootsgood\unified\native-x64-20261202`; the resulting executable SHA-256 is `1112CE1C872F4694625F3A7395E292F63480CD2363F6959E3DC7050E9556B699`.

This new executable has not yet been loaded by the running game. A same-map command caused a client reload but did not replace the already-loaded campaign script or produce a native assault player assignment; a queued `quit` command did not complete. The foreground process therefore remains the prior executable and its held diagnostic pose. Do not attribute the new per-bone measurements to the live process until it is launched with this executable and the surface-bone-use lines are present in its log.

For the next controlled run, load the authentic assault body as a comparison first, record its controller tags/angles and surface influence counts, then load the converted Zach with the same runtime and pitch. In particular, verify whether any head/neck output surface actually consumes the `head` alias whose animated pose was NaN. Keep the normal third-person camera unchanged, obtain a non-clipped external view, and restore the converted Zach assignment before ending the session. Until this comparison and the visual pitch test are complete, the cause and repair remain open.

## December 8 follow-up: campaign support-zone staging and remap load confirmation

The apparent compiled-export/runtime-weight mismatch was caused by the campaign support-zone staging source. `StageIW3CampaignSupportZone` copies `app-x64/zone/english/iw3_xmodel_compatibility.ff` into the shared home’s `mp/mods/iw3_campaign_coop` on every launch. Earlier manual copies into the home were therefore replaced by the old support-zone file from `Build/JohnShootsgood/unified/war-pig/app/zone/english` (SHA-256 `008B4E48F1B099A95CDBC3850B2142AFDB836B739E4E5F3DE75534624465DAE1`). This explains why the earlier remap gameplay run had continued to use stale bone assignments; it does not establish that the remapped model itself closes the extreme-pitch neck seam.

The generated controller-remap zone is `Build/JohnShootsgood/generated-campaign/sp-mp-controller-remap-native-test/zone/english/iw3_xmodel_compatibility.ff`, SHA-256 `B2BB0569BE28AF4BCCE78A6F1233C38665D35C7DF12287BEEC0463E05EBA16B8`. I changed the unified CMake default support-zone directory to this generated package, retained the four other campaign support fastfiles beside it, reconfigured with the pinned CMake 3.31.12 tool, and built `KisakCOD-Unified` successfully. The post-build app fastfile hash matches the generated input. The optional Cargoship Mark and Boris fastfiles were absent and continued to produce their pre-existing CMake warnings.

A fresh unified MP bog_b run loaded the candidate through the campaign co-op route. Runtime per-surface influence diagnostics from the same corrected fastfile show body LOD0 surface 0 using `pelvis` (517 compiled influences), `back_low` (1,758), and `back_mid` (1,762), while the former source aliases `j_mainroot`, `j_spinelower`, and `j_spineupper` have zero use there. Face surface 6 uses `j_spine4` (43), `neck` (38), and `head` (587); the old `j_neck` and `j_head` aliases have zero use. This confirms the compiled surface weights reached the loaded runtime model, not that their extreme-pitch deformation is visually acceptable.

For a controlled pitch attempt, a temporary staged-only GSC driver set and read back player pitch at 0, -85, and +85 degrees. The normal source and release-staged script were restored to SHA-256 `E6A81CFE538EED5DAB4F36450FC2E39AA16578BB46F09F058E50ECE3EDFC0616`. The temporary inspection offset was reset to the existing `camera_thirdPersonOffset -120 0 14`; no camera code or pitch limits were changed. The extreme-angle captures still do not provide a clear, matching view of the neck seam, so this run does not pass visible seam acceptance and is not a before/after repair demonstration.

The final foreground development session is unified MP on bog_b at 1280x720, process 3888, with the clean campaign script and corrected support fastfile staged in the shared home. Game Control diagnostics reported no recent engine or script errors. Capture `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\93b89910-3f8d-4aa6-9de0-16dffb238e28\artifacts\capture_000061_frame_00002505.png` is the neutral-pitch handoff frame.

**Status:** The asset staging root cause is fixed in the local unified build configuration, and the remapped model’s compiled influences are confirmed in the live renderer. The user-visible neck-seam correction is not yet proven. The before/after extreme-pitch comparison and the requested movement, weapon, attachment, ragdoll, character-selection, conversion-pipeline, and cross-character regression matrix remain incomplete. Do not mark this candidate as the accepted production repair until those checks pass and the native MP classification/controller metadata gap is resolved or justified.

## December 8 follow-up: live extreme-pitch seam check on the corrected remap

After removing an unsafe diagnostic string lookup from the pitch logger, the AMD64 Release `KisakCOD-MpRuntime.dll` rebuilt successfully (SHA-256 `A016B8900303C708CF5E06D2DD6A865638964F3F9E0EB7547C8D85A5893916AF`). A fresh Game Control owned unified MP session loaded `bog_b` at 1280×720 using that runtime. The session log confirms the campaign co-op route (`fs_game=mods/iw3_campaign_coop`), one local human in client slot 0, the authored `info_player_start`, and native campaign actors. No recent engine or script errors were reported by Game Control. The session assigned `body_complete_sp_usmc_zach_as_mp_hitbox`; its DObj local model is the 51-bone converted Zach. The CMake-selected support fastfile is the corrected remap package (SHA-256 `B2BB0569BE28AF4BCCE78A6F1233C38665D35C7DF12287BEEC0463E05EBA16B8`), not the stale `008B...` file previously staged by the `war-pig` build tree. Executable SHA-256 remains `1112CE1C872F4694625F3A7395E292F63480CD2363F6959E3DC7050E9556B699`.

The diagnostic GSC driver held controlled pitch samples at 0, ±30, ±60, and ±85 degrees without changing camera code or pitch limits. At −84.996° and +84.996°, the live snapshot reported `pm_type=0`, third person enabled, and finite evaluated transforms for `j_mainroot`, `pelvis`, `back_low`, `back_mid`, `j_spine4`, `neck`, and `head`. The MP controller table was active: at +85°, back_low/back_mid/back_up received +28.103°/+42.155°/+70.258°, while neck/head received −16.656°/−38.864°; at −85° the corresponding values were −28.303°/−42.454°/−70.756° and +16.955°/+39.562°. The remapped torso and head surface samples stayed close through the tested range: the logger's nearest weighted-vertex pair measured 0.1658 model units at −85° and 0.1939 at +85° in the frame-adjacent captures; intermediate samples ranged down to 0.0462 and up to 0.2640. This is a nearest-surface proximity heuristic, not a watertight seam test.

The existing pre-remap capture at `Research/CharacterCompatibilityIW3/captures/bog_b-neck-before-2026-12-07.png` visibly shows the separated head and neck. The new −85° capture at `Research/CharacterCompatibilityIW3/captures/bog_b-neck-after-remap-minus85-2026-12-08.png` shows the original campaign Marine geometry and a connected neck/collar silhouette where the prior capture showed the open gap. The +85° capture is `Research/CharacterCompatibilityIW3/captures/bog_b-neck-after-remap-plus85-2026-12-08.png`. These establish a strong live repair result for both extreme aim directions, but they are not a pixel-matched before/after pair: the original foreground process and its pose were no longer available after the prior diagnostic crash, so the new run starts at the authored spawn and the view is from behind rather than the exact original position/orientation. The current evidence does not justify claiming an exact pose reproduction.

The evidence now supports the rebind-to-authentic-MP-skeleton strategy (Approach B) as the practical route for Zach: the candidate retains the campaign appearance, uses the authentic assault 51-bone target hierarchy, has live MP upper-body pitch controllers, and its compiled campaign support fastfile is demonstrably loaded. The likely defect mechanism is the original SP spine/head influence routing being driven through a different MP control chain; remapping those weights to pelvis/back_low/back_mid/neck/head removes the previously reported SP-only influences from the body and head surfaces. The staging correction was also necessary: the earlier gameplay attempt had loaded the stale package, so it did not test the remap. Because the original failure pose was lost and no same-state authentic MP control was obtained, these facts do not fully isolate asset weights from assembly/controller contributions. Approach A is best treated as maintaining this explicit target-skeleton conversion profile, not patching one Zach mesh by eye. Approach C (keep 95 SP bones and add per-character controller retargeting) remains technically possible but would add a runtime mapping layer affecting masks, attachments, hit locations and ragdolls; no evidence currently requires that complexity.

The native converter's strict `multiplayer body` GDT still fails with `no bone controller name specified for head`; the tested asset was built with the generic `animated` profile. This run demonstrates actual MP named-bone controller behavior, but it does not certify native MP `partClassification`, attachment/hit-location metadata, all mesh LODs, or ragdoll behavior. The source and Release-staged campaign script were restored byte-for-byte to SHA-256 `E6A81CFE538EED5DAB4F36450FC2E39AA16578BB46F09F058E50ECE3EDFC0616`. I copied that clean source into the active isolated session and reloaded `bog_b`; the final foreground process is now using the clean script, with no temporary pitch thread.

The clean handoff is process 4976 in MCP session `50eb0dd9-11ea-404a-a6a5-5277a85799a5`, unified MP `bog_b`, 1280×720, foreground. Its current model assignment is still the converted Zach; campaign logs show one local human and native campaign actors. The loaded session-home support fastfile hash is B2BB above; the session-home script hash matches the source. The restored camera offset is `-120 0 14`, and campaign third person remains enabled. The neutral/normal-angle handoff capture is `Research/CharacterCompatibilityIW3/captures/bog_b-neck-clean-foreground-handoff-2026-12-08.png`. The game is left running for inspection.

**Updated status:** The corrected remap has passed a live ±85° skeletal-transform and visible-neck inspection on `bog_b`, and is now the leading repair candidate rather than an untested export. The clean-script foreground handoff is complete. The exact matched before/after pose, authentic MP control comparison, ADS shoulder states, movement/stance/weapon animation checks, first-person check, reusable animated validator and remaining asset/toolchain metadata audit still need completion. The local renderer instrumentation should remain opt-in and must not be used as a substitute for those checks.

## December 8 follow-up: compiled round-trip validator and current handoff

The previous paragraph's process 4976/session `50eb0dd9-11ea-404a-a6a5-5277a85799a5` was a temporary handoff and is no longer current. An attempt to reload `bog_b` to assign the authentic MP body as an in-game control hit a native breakpoint in `SL_RemoveRefToStringOfSize` during `SV_SpawnServer`, before the control model was assigned. No authentic MP gameplay comparison was obtained. I did not repeat the same-map reload after that failure.

The conversion and compiler pipeline is now reproducible for the tested Zach asset. Using the embedded Python 3.12.10 runtime with the declared NumPy/SciPy dependencies, I reran `tools/iw3_xmodel_compat/convert.py` against the staged retail SP Zach export and `iw3_mp_usmc_assault_animated.json`. The output was 51 bones and one converted LOD; converted export SHA-256 is `AA50A0F3EA43D6A191A12366FB7522AEEF1AD33111FBFD9DB244F8F8E5099510`, matching the provenance input used to build the corrected support fastfile. The generated GDT is `animated`; the strict native `multiplayer body` GDT still fails with `no bone controller name specified for head`. Therefore compilation does not restore the missing MP `partClassification`/controller metadata.

I added `tools/iw3_xmodel_compat/validate_compiled.py` and model-specific JSON contracts under `tools/iw3_xmodel_compat/contracts/`. It checks the converted and compiled skeleton against the destination skeleton, parent indices, bind transforms within native encoding tolerance, valid/normalized vertex weights, influence limits, expected controller and attachment bones, semantic face/torso surface influences, and the non-degenerate triangle-position multiset. It rejects missing/unweighted vertices, invalid indices/weights, missing contract bones/tags, and geometry or skeleton differences. The validator is static: its output explicitly says animated compatibility was not evaluated.

The validator passed on the authentic MP USMC assault round-trip: 51 bones, 2,505 vertices, 4,802 triangles, zero bind and weight delta, and all required controller/tag bones. It also passed on Zach against the linked-fastfile OAT readback: 51 bones, 3,388 vertices, four maximum influences, maximum weight quantization delta `0.003708` (below `1/255`), weight-sum delta about `0.000001`, and maximum bind-transform delta `0.003185` (contract tolerance `0.0035`). All non-degenerate triangles match by position. Native compilation split the four exported surfaces into seven and changed degenerate triangles from one to three; those two added degenerates are recorded, not counted as preserved geometry. The contracts and machine-readable results are:

- `tools/iw3_xmodel_compat/contracts/iw3_zach_mp_contract.json`
- `tools/iw3_xmodel_compat/contracts/iw3_mp_usmc_assault_roundtrip_contract.json`
- `Research/CharacterCompatibilityIW3/reproducible-conversion-2026-12-08/compiled_validation_zach_2026-12-08.json`
- `Research/CharacterCompatibilityIW3/reproducible-conversion-2026-12-08/compiled_validation_authentic_mp_2026-12-08.json`

The compiled validator is reusable static validation, not the requested animated-pose acceptance system. The runtime diagnostic still samples pitch buckets when explicitly enabled and records the currently evaluated DObj geometry; it does not drive movement, ADS, stance, weapon transitions, or declare a model fully compatible. No other current conversion profile targets a second SP campaign player body for this MP model family; the reverse actor profile and separate attachment profile have distinct use cases and are not certified by the Zach contract.

The latest clean foreground handoff is process **17552**, Game Control session **`a1e55ac3-a6b0-4d8b-a427-f08ab601a04d`**, unified MP `bog_b`, 1280×720, foreground and visible. The session manifest records `backgroundAutomation=false`; Game Control reports an active server/client, no recent engine or script errors, and the window as foreground. The corrected support fastfile is staged in the session home with SHA-256 `B2BB0569BE28AF4BCCE78A6F1233C38665D35C7DF12287BEEC0463E05EBA16B8`; the restored campaign script has SHA-256 `E6A81CFE538EED5DAB4F36450FC2E39AA16578BB46F09F058E50ECE3EDFC0616`, and `iw3_characterCompatibilityDiagnostics` is `0`. The startup log identifies the converted Zach model and requested idle bot count `0`; the capture shows native actors and the player in third person. Executable/runtime hashes remain `1112CE1C872F4694625F3A7395E292F63480CD2363F6959E3DC7050E9556B699` / `A016B8900303C708CF5E06D2DD6A865638964F3F9E0EB7547C8D85A5893916AF`. The current clean handoff frame is `Research/CharacterCompatibilityIW3/captures/bog_b-neck-clean-foreground-handoff-2026-12-08.png` (Game Control frame 49421).

**Updated status:** The rebind candidate has passed compiled static validation and live neutral/±85° controller, transform, and visible-neck checks, with the corrected asset confirmed loaded. The exact original failure view was lost when the earlier foreground process crashed, and a matched before/after capture is unavailable. The authentic MP gameplay control was blocked by the `SV_SpawnServer` breakpoint. The full required gameplay matrix (ADS shoulders, stance, movement, weapon switch/reload/fire/melee/grenade), broader attachment/hit-location/collision/ragdoll checks, and an automated animated compatibility validator remain open. Keep the current `bog_b` session running for user inspection; this assignment is not complete until those live requirements are addressed.
