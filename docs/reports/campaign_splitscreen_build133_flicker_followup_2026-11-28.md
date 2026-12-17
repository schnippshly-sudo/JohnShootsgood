# Campaign split-screen Build 133 flicker follow-up

**Result:** the two-renderer-frame architecture is preserved. The confirmed static-model drops were caused by the static-model lighting cache exhausting its 2,048-entry region while both view cameras were active. Build 133 reserves the full 4,096 entries already backed by the cache arrays. No static-model allocation failures or engine errors appeared during the Build 133 dual-view sample.

## Changes

- `SCR_UpdateFrame` still renders Player 1 and Player 2 into separate `GfxBackEndData` frames, suppresses P1 presentation, waits for the renderer before reusing shared scene state, and presents after P2.
- `R_ToggleSmpFrame` no longer advances the shared model-lighting epoch after the no-present P1 frame. It advances once after the combined display frame.
- The warning text `Too many visible static models - not drawing static model` is emitted when `R_AllocStaticModelLighting` has `assignedCount == capacity` and no freeable handle. The allocator marked the failing world static-model indices invisible (`visData[index] = 0`). Build 132 diagnostics showed both clients failing with `assigned=2048`, `capacity=2048`, `freeable=0`. The counter persists across views by design; freeable handles are recalculated by lighting-frame age. The 2,048 limit was too small for the active two-camera set.
- Static lighting capacity is now capped at the existing 4,096-entry backing arrays. No warning suppression or unbounded buffer growth was added.
- Repeated weapon-registration logs are now behind `iw3_campaign_splitScreenDiagnostics` (default off), emitted only on first registration. Viewmodel logs occur only on state change. Build 133 diagnostics showed 28 distinct weapons registered once each (IDs 1–28), plus one viewmodel-state change; the registration work itself was not repeating each frame.

## Evidence and limits

- Build 131 capture `capture_000195_frame_00014628.png` showed malformed triangles across P1's vehicle. Build 133's 12 captured Bog B frames span host frames 4145–4673; the sampled images show both viewports and no malformed vehicle triangles. Camera logs kept P1's origin at approximately `[6007.90, 1311.89, 75.23]` and predicted origin/angles stable; P2's camera was similarly stable.
- Build 133 log: 0 static-model allocation warnings, 0 static-model allocation failures, 56 accepted observer packets, and 0 engine errors during the observed run. A subsequent P1-only capture returned to a full-height view without errors.
- Game Control returned one screenshot about every 0.5–1 second (roughly 35–66 host frames apart), not consecutive presented frames. It cannot establish that sub-second flicker or every NPC visibility transition is gone. Specific NPC entity IDs were not traced through server snapshot, CGame DObj, DPVS, and draw-surface stages. Manual observation remains necessary for the user's intermittent NPC complaint.

## Build and handoff

- Build 133, `Release|Win32`, unified MP runtime; authoritative output: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release`.
- `KisakCOD-MpRuntime.dll` SHA-256: `A503115D678146907ED15203AA0085044F629DC21285997D0B80B0515D8805C2`.
- The normal one-view transition was visually checked. An interactive Bog B dual-view session is left open in the foreground for immediate manual testing; splitscreen remains opt-in and diagnostics remain off by default.
- Dual-view input independence, per-player ammunition HUD behavior, and five-minute stability were not re-tested in this focused follow-up.
