# `bog_a` Startup and Dvar Audit — 2026-11-28

## Startup fixes

The original CoD4 SP target subsystem was implemented in `src/game/g_targets.cpp` and registered as a family in `src/game/g_scr_main.cpp`; the unified MP script VM had no target manager or registrations. The unified MP runtime now has a native target manager, initializes its 32 campaign target slots, replicates target metadata in unused campaign configstrings, removes entries during entity free, and registers the complete target script family (`target_set`, `target_remove`, shader setters, queries, reticle lock, and attack-mode setters). No retail script call was removed.

The next two startup failures exposed more SP natives absent from the MP campaign VM:

- `WeaponLockStart` and its related lock methods now mirror CoD4 SP player-state flag behavior. Unified MP player state appends and serializes the two lock fields; the CoD4 campaign fire path honors finalized, too-close, and clearance flags. Ordinary MP firing remains unchanged.
- `PrecacheNightVisionCodeAssets` now matches the CoD4 SP implementation and sets `CS_NIGHTVISION` only during level initialization.

The authoritative Release build is the MP-only unified runtime. No SP DLL was added.

## Missing dvars

The 22 names are values exposed by retail CoD4's fastfile DevGui configs. A DevGui reference is not itself a dvar registration; the configs do not encode a type, initial value, flags, or code consumer. The distinctions below come from the CoD4 SP/MP source and current unified source.

| Dvar(s) | CoD4 purpose and definition evidence | Unified MP status and impact |
|---|---|---|
| `g_player_maxhealth` | Player max health; SP `g_main.cpp` registers int `100`, range `10..2000`, flags `0x62`. | Registered for CoD4 campaign in `G_RegisterDvars` with the same value/range/flags. The first DevGui read runs before server init; the post-map DevGui pass sees it. Gameplay is covered. |
| `player_meleeChargeScale` | Retail DevGui label is “Melee / Charge Scale.” No registration or named code consumer exists in the available CoD4 SP/MP source; the DevGui file does not specify type, default, or flags. | Not registered. No current unified consumer was found. The existing melee-charge state/logic is not controlled by this name. No dummy was added. |
| `g_entinfo` | Entity/AI debug display mode; SP/MP enum, default `off` (`0`), cheat flag `0x80`. | Registered by MP `G_RegisterDvars`; campaign diagnostics use it. Warning is early-only, before map initialization. Developer display only. |
| `ai_showPaths` | AI navigation path display; int `0`, range `0..2`, cheat `0x80`. | Registered by `T4Actor_RegisterDvars` for actor campaign maps; consumed by actor path debug drawing. Early DevGui read precedes registration; later pass sees it. Developer-only. |
| `ai_showNodes` | AI path-node display; int `0`, range `0..4`, cheat `0x80`. | Registered by `T4Actor_RegisterDvars`; path-node debug drawing consumes it. Early-only warning. Developer-only. |
| `ai_showNearestNode` | Number of nearest nodes to display; int `0`, range `0..64`, cheat `0x80`. | Registered by `T4Actor_RegisterDvars`; consumed by nearest-node debug drawing. Early-only warning. Developer-only. |
| `ai_showFriendlyChains` | Friendly path-chain visualization; int `0`, range `0..2`, cheat `0x80`. | Registered by `T4Actor_RegisterDvars`; consumed by path-chain visualization. Early-only warning. Developer-only. |
| `gpad_button_deadzone`, `gpad_stick_deadzone_min`, `gpad_stick_deadzone_max`, `gpad_stick_pressed`, `gpad_button_lstick_deflect_max`, `gpad_button_rstick_deflect_max`, `gpad_rumble` | Retail DevGui labels identify trigger/button dead zones, stick thresholds/deflection, and rumble. The retail DevGui reference does not carry registration metadata. | No CoD4 PC gameplay gamepad registration/input subsystem exists in this MP runtime. `gpad_button_rstick_deflect_max` is separately registered as float `1.0`, range `0..1`, no flags by the model-preview tool only; that is an editor slider, not gamepad input. The rest cannot be assigned source-backed defaults/flags and are not gameplay controls here. |
| `safeArea_horizontal`, `safeArea_vertical` | Safe-area ratios; Xbox source registers float `0.85`, range `0..1`, archive flag. | Registration is under `KISAK_XBOX`; the PC MP build intentionally uses a full viewport (`1.0`) and does not consume these dvars. DevGui references are inappropriate for this PC target; no registration added. |
| `visionSetsEnabled` | Retail DevGui label says “Vision Set Lock.” No dvar registration or direct code consumer under this name was found. The DevGui reference supplies no type/default/flags. | No master-lock control is implemented under this name. Existing script vision-set commands are separate functionality. This is a developer control, not needed to load or render the campaign. |
| `fx_draw` | Effect draw toggle; bool `true`, cheat flag `0x80`, registered by `FX_RegisterDvars`. | Real FX draw control exists and is read by FX update/draw code. Registration occurs in `FX_InitSystem` during client initialization, after the early DevGui config pass that warns about it. It is an initialization-order warning, not a missing runtime registration. |
| `sm_drawCasters` | Retail DevGui label says “Draw Casters.” No exact registration or consumer was found in the available CoD4 PC source; type/default/flags are not available from the DevGui entry. | No dvar-backed caster visualization under this name. Shadow rendering exists through other controls; this particular developer toggle has no current gameplay effect. |
| `r_filmSharpen` | Retail DevGui label says “Film Color / Sharpen.” No exact registration or consumer was found in the available source. | Film/color controls exist under other names, but no film-sharpen implementation consumes this one. Developer-only control is absent; no dummy added. |
| `r_lodBias`, `r_lodScale` | Retail DevGui exposes generic LOD bias/scale controls. The DevGui entry does not encode their type/default/flags. | Generic names have no registration/consumer. The renderer's real controls are `r_lodBiasRigid` and `r_lodBiasSkinned` (float `0`, unbounded, archive) plus `r_lodScaleRigid` and `r_lodScaleSkinned` (float `1`, minimum `0`, unbounded maximum, archive). Renderer code consumes these split controls. The generic DevGui references cannot control them. |

### NPC relevance and limits

`g_player_maxhealth`, `g_entinfo`, and the four `ai_show*` names are registered before campaign scripts start. Their early DevGui warnings do not indicate missing gameplay dvars. `g_player_maxhealth` controls player max health; the AI display dvars only affect diagnostics. The gamepad, safe-area, vision-lock, caster-display, film-sharpen, and generic LOD names are developer UI entries without a matching current PC gameplay consumer. No warnings were “fixed” by adding inert registrations.

The console still records one script-thread “potential infinite loop” kill after map startup; the server and client remain active and the mission is visibly running. That thread was not investigated because the requested manual NPC test takes priority.

The MP client does not yet parse the campaign target configstring range through CoD4's SP target HUD renderer. The native server-side target registration/removal and weapon lock state are present for script execution; target shader/marker presentation remains a client-side limitation of the MP-only route.
