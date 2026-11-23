# Player movement and view parity review

**Scope:** static comparison of the SP and MP input, movement, and view paths, paired with the already recorded four-map spawn evidence. No new gameplay run or motion telemetry was collected. Per the user's criterion, the first-person spawned player with visible weapon is accepted as evidence that basic movement and looking work unless contradicted.

## Source trace

- Both modes compile `src/bgame/bg_pmove.cpp` from the common source list (`scripts/common_files.cmake`). `Pmove` invokes `PM_UpdateViewAngles`, processes stance/timers, traces ground, then routes to linked/no-clip/spectator/intermission or normal walk/air movement (`src/bgame/bg_pmove.cpp:663-721`, `:1800-1970`).
- The shared file has intentional compile-time policy differences. SP applies linked-state view limits; MP handles intermission/spectator and last-stand states, while SP's state boundaries use `PM_DEAD`. The prone blockage path also differs between SP's `BG_CheckProneView` and MP's `BG_CheckProne` with the MP trace inputs (`src/bgame/bg_pmove.cpp:669-721`, `:1442-1506`, `:1811-1885`). These are mode semantics in shared movement code, not evidence that normal walking or mouse-look is missing.
- SP and MP use separate input translation units. `CL_CreateCmd` in both gathers buttons, keyboard movement, mouse movement, then finishes the user command (`src/client/cl_input.cpp:1595-1621`; `src/client_mp/cl_input.cpp:361-395`). The MP path is indexed by `localClientNum`, caps camera input by cgame max yaw/pitch speed, and suppresses attack/ADS/grenade buttons while driving a vehicle (`src/client_mp/cl_input.cpp:385-391`, `:641-705`). The SP desktop path is fixed to client zero and uses the corresponding sensitivity, mouselook/strafe, and aim-assist path (`src/client/cl_input.cpp:1254-1340`). These are observable source differences; they have not been exhaustively compared against every vehicle/cinematic control policy.
- SP and MP render views through separate `cg_view.cpp` and `cg_view_mp.cpp` implementations. This review did not classify cinematic, third-person, vehicle-camera, or spectator camera semantics as equivalent.

## Classification

**B — present, profile-specific, broader semantic parity incomplete.** Basic player movement and view input have implementations in MP and use the same core `Pmove` source. The separate SP/MP input and camera layers, plus the compile-time movement-state policies, require profile-aware comparison rather than a blanket equivalence claim. The four-map spawn captures show the active first-person player and weapon; under the user's stated acceptance rule, movement and looking count as working for those routes. This does not establish every command/button, vehicle restriction, view mode, or damage behavior.

## Evidence boundary

The existing bounded retest record and captures remain the runtime evidence: `post_checkpoint_scope_ordered_retest_20261123.txt` and the four `post_checkpoint_scope_*_20261123.jpg` images. No telemetry was collected because it is unnecessary under the user's acceptance rule. Source references are current as of the unified candidate source snapshot recorded in `source_timestamp_vs_candidate_2026-11-23.txt`.
