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

## Sources and evidence

- Source root: C:\CODmashup\Sources\JohnShootsgood
- Unified MP-only Release reference: C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122
- Retail CoD4 zones: D:\SteamLibrary\steamapps\common\Call of Duty 4\zone\english\common.ff, common_mp.ff, bog_b.ff, mp_crash.ff
- Exact named composite from copied session zone: iw3_campaign_sp_actor_models.ff
- OAT summary JSON: evidence\skeleton_comparison.json, evidence\animation_track_comparison.json
- Full disposable exports and XAnim dumps: C:\CODmashup\Research\CharacterCompatibilityIW3\
- Format references: [COD Engine Research: CoD4 XModel](https://codresearch.dev/index.php/XModel_Asset_(CoD4)), [OpenAssetTools supported asset types](https://github.com/Laupetin/OpenAssetTools/blob/main/docs/SupportedAssetTypes.md)

