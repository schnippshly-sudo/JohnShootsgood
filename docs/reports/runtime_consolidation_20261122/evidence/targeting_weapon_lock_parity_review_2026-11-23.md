# CoD4 targeting and weapon lock-on interface review

**Scope:** source-only MP parity review for the SP `target_*` globals and player `weaponlock*` methods. No implementation or gameplay experiment was performed. This records an unrelated campaign gap as required by the runtime-consolidation scope.

## Finding

The SP runtime registers twelve global `target_*` functions and five `Player` weapon-lock methods. The checked-in MP registries do not provide those names, and the MP build manifests omit the SP target server/client files. The generated native inventory independently marks all 17 registrations as missing on MP. The exact list and references are in `sp_mp_targeting_weapon_lock_comparison_2026-11-23.csv`.

The target API maintains up to 32 target entities, offsets, shader indices, and flags. SP server code publishes each slot through `CS_TARGETS`; SP client code consumes those configstrings and draws vehicle/Javelin reticles. Raw CoD4 development scripts use these calls in AC-130 target presentation, Cobra reticle/lock-on logic, and Javelin/Stinger screen tests. This is meaningful feature loss for those campaign vehicle/weapon sequences, but those systems are outside the current task's approved implementation boundary.

Weapon lock-on has partial shared plumbing: `playerState_s` still contains `weapLockFlags`/`weapLockedEntnum`; shared `bg_weapons.cpp` blocks weapons requiring lock-on when finalized/clearance bits are absent; MP cgame renders the invalid-command lock-on/too-close/clearance hints. However, the MP tree has no matching SP player-method registration/handler, target registry/configstring client path, or SP reticle overlay. These shared consumers do not constitute an operational campaign lock-on implementation.

## Evidence references

- SP global registration: `src/game/g_scr_main.cpp:525-536`.
- SP target registry/configstring lifecycle: `src/game/g_targets.cpp:13-24`, `:400-432`; target attack-mode/Javelin flag mutation: `:663-727`.
- SP player method registration: `src/game/g_client_script_cmd.cpp:4429-4433`; method bodies: `:3597-3811`.
- Shared player-state fields and weapon firing checks: `src/bgame/bg_local.h:1131-1132`, `src/bgame/bg_weapons.cpp:2936-2954`.
- SP Javelin reticle reads lock state and target list: `src/cgame/cg_vehicle_hud.cpp:604-648`; SP parses target configstrings in `src/cgame/cg_servercmds.cpp:266-279`.
- MP only has generic invalid-command lock-on hints at `src/cgame_mp/cg_newDraw_mp.cpp:2255-2262`.
- The checked-in SP manifest includes `cg_servercmds.cpp` and `cg_vehicle_hud.cpp`; the MP manifest contains its separate `CGAME_MP` list and no corresponding target HUD files (`scripts/sp/sp_files.cmake`, `scripts/mp/mp_files.cmake`).
- Retail-installed CoD4 raw reference callsites: `maps/ac130_credits_code.gsc:255-293`, `maps/_cobrapilot.gsc:1161,1299,1333,1379,1413,1434`, `maps/_javelin.gsc:21,28`, and `maps/_stinger.gsc:182,191`. Retail raw files are reference material; this is not proof of runtime script reachability in every map.

## Disposition

Document as missing campaign functionality; do not add these native families as part of the one-runtime goal. In particular, do not claim AC-130/Cobra/Javelin/Stinger target acquisition or lock-on behavior is preserved by the MP runtime. The four-map startup evidence and visible-player/weapon criterion do not exercise this subsystem. No movement/look telemetry was requested or collected.
