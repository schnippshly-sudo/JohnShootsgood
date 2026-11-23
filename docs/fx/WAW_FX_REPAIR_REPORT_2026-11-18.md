# World at War FX repair report — 2026-11-18

**Status: INCOMPLETE. The barrel-fire acceptance criterion is still failing.** This report records a fresh-process visual reproduction and a controlled distortion toggle. No source-level FX repair was proven, and distortion was restored to enabled.

**Evidence location:** raw screenshots and the large process log are retained outside the source tree. See [the archive note](ARCHIVED_RAW_EVIDENCE.md) and the local archive manifest for original filenames and hashes.

## Summary

I read the previous handoff and inspected the current project state before testing. No unified game process was active at the start, so there was no potentially correct live reference to preserve. The source worktree already contained many unrelated uncommitted project changes; I left them intact.

The first MCP-launched process used a stale development runtime. Its capture requests returned `unknown request`, while the legacy game `screenshot` command captured the desktop. I gracefully stopped that MCP-owned process, rebuilt the existing `session-roster-dev` Release solution, and launched a fresh unified MP process. The rebuilt runtime provided genuine D3D9 back-buffer PNG captures while keeping desktop focus and cursor unchanged.

At the established barrel view, repeated flame echoes were visible with `r_distortion 1`. A matched crop with `r_distortion 0` showed most of those echoes gone. I restored `r_distortion 1`; later frames alternated between a visible diagonal repetition and a much smaller flame pattern. This demonstrates that the distortion pass contributes strongly to the defect and that its appearance varies by frame. It does not identify the bad pixel’s exact draw or input, and disabling distortion remains an unacceptable workaround.

No renderer source was edited in this continuation. The native build incorporated the existing worktree edits. Because the comparison-image call closed the Game Control MCP transport, the test process exited before the requested map-transition and barricade tests could be run. No FX repair is claimed.

## Build and runtime evidence

- Source root: `C:\CODmashup\Sources\JohnShootsgood`.
- Build target: `session-roster-dev` CMake-generated Release solution; MSBuild succeeded with 0 warnings and 0 errors.
- Executable: `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\app\Release\KisakCOD-Unified.exe`.
- Active runtime: `KisakCOD-MpRuntime.dll`, SHA-256 `833B7383FCD31BBC97F2EF34710BC614DF8F6419C1F5C41D4C35981FB0707527`.
- Isolated session: `4678512f-13af-41d5-a8a1-24b170eb654c`, PID 43828, map `nazi_zombie_prototype`, first-person client active, D3D9 device available.
- Retail asset roots were the specified WaW and CoD4 installations. Launch used `--background-automation`, `--basepath`, `--wawpath`, and an isolated `--homepath`; the window did not activate and the cursor did not move.
- Reference camera command: `setviewpos -189 410 62 180 3` (origin, yaw, pitch).
- Captures report `renderStage=pre-present-backbuffer`, 1280×720 source. For the visual check, `r_distortion=1` and `r_zFeather=1`. Distortion was temporarily set to 0 for one diagnostic crop and restored to 1 immediately afterward. The isolated session’s default shared settings had `r_zFeather=0`; the capture run explicitly enabled it. `r_depthPrepass` remained 0.
- The rebuilt process completed fresh Nacht startup and showed visible FX. The screenshot cadence was frame-based but not a synchronized per-particle animation recording.

Key GPU captures, all under `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\4678512f-13af-41d5-a8a1-24b170eb654c\artifacts`:

- [Fresh-process full gameplay frame, distortion enabled](C:/CODmashup/Build/JohnShootsgood/mcp-sessions/4678512f-13af-41d5-a8a1-24b170eb654c/artifacts/capture_000004_frame_00003323.png)
- [Barrel crop, distortion enabled; repeated flame pattern visible](C:/CODmashup/Build/JohnShootsgood/mcp-sessions/4678512f-13af-41d5-a8a1-24b170eb654c/artifacts/capture_000005_frame_00005445.png)
- [Matched barrel crop, temporary distortion-off diagnostic](C:/CODmashup/Build/JohnShootsgood/mcp-sessions/4678512f-13af-41d5-a8a1-24b170eb654c/artifacts/capture_000006_frame_00006754.png)
- [Distortion restored; later barrel crop](C:/CODmashup/Build/JohnShootsgood/mcp-sessions/4678512f-13af-41d5-a8a1-24b170eb654c/artifacts/capture_000007_frame_00007744.png)
- [Later enabled frame with diagonal repeated echoes](C:/CODmashup/Build/JohnShootsgood/mcp-sessions/4678512f-13af-41d5-a8a1-24b170eb654c/artifacts/capture_000008_frame_00008762.png)
- Additional short-sequence crops: `capture_000009_frame_00008777.png` through `capture_000012_frame_00008823.png`. Several are obscured by nearby player geometry, so they are not used as clean comparisons.

## Source and implementation findings

The current worktree has existing changes in `src/EffectsCore/fx_system.h`, `fx_system.cpp`, `fx_update.cpp`, `fx_draw.cpp`, and `src/gfx_d3d/r_t4_preview.cpp`, among many unrelated project files. Those changes were not newly authored here.

The prior handoff’s provenance remains accurate: most FX simulation, animation, geometry, and backend work is inherited from IW3/KisakCOD with a custom T4 bridge. `FX_RandomTableLowWord()` is a narrow BO1-derived compatibility correction matching BO1’s low-word extraction. The T4 LINE geometry branch matches BO1’s line geometry behavior, though the historical derivation is unknown. This continuation did not port new BO1 algorithms.

Runtime log evidence from this fresh session:

- `gfx_fxt_fx_distortion_heat` loaded as `distortion_zfeather.hlsl`; its code samplers were bound at registers 0 and 5.
- Its technique flags changed from `0x000000C1` to `0x000000E1` when the T4 code-image scan added the float-Z dependency.
- The barrel effect submitted `gfx_fxt_fire_anim_sm_add` geometry (2 triangles); the distortion material was also submitted by the FX backend.
- Float-Z coverage reported **672 material records, 672 mapped passes, 672 usable streams, 0 bound code-constant sets, 0 authored draws, 1,663 generic fallback draws**. The authored float-Z path therefore was not executing in this run.
- The engine logged wind-bearing T4 effects as running with neutral wind because the T4 wind provider is not implemented.
- The capture did not expose the actual distortion/float-Z render targets or correlate an offending draw to the exact bad pixels.

The BO1 references inspected were `EffectsCore/fx_draw.cpp`, `fx_update.cpp`, `fx_system.cpp`, `gfx_d3d/rb_draw3d.cpp`, `r_state.cpp`, and `r_draw_material.cpp`. BO1’s emissive callback initializes `framebufferRead` to `(0,0,1,1)` and its view resolves scene color before emissive draws. The current T4 material path uses the same full-frame rectangle and binds resolved scene and float-Z inputs. These source matches do not validate the current T4 float-Z surface contents, shader argument values, or the exact distortion pixels.

## Rendering and validation status

| Area | Status | Evidence and limit |
|---|---|---|
| Tiled barrel flames | **Unchanged; failing acceptance** | Repeated diagonal flame echoes are visible in fresh-process captures. They recur in some enabled frames and are reduced in others. |
| Square smoke/dust | **Unverified** | Ambient smoke appeared, but no controlled barricade-board destruction capture was completed. |
| Heat distortion | **Present but incorrect/intermittent** | The enabled/disabled diagnostic strongly implicates its pass. It was restored on. No authentic final behavior verified. |
| Float-Z depth fading | **Unverified; architecture gap remains** | `r_zFeather` was enabled for the captures, but authored float-Z drew 0/672 records; the generic fallback drew 1,663 records. |
| Fresh-launch FX presence | **Improved observation; not repeatability proof** | FX appeared in the fresh Nacht process. A second fresh launch was not completed. |
| FX animation | **Partially observed** | Short captures show changing patterns across frames, including intermittent echoes. No controlled same-particle progression proof. |
| Wind | **Missing** | Current T4 provider reports neutral wind for wind-bearing effects. BO1 looping-emitter scheduling uses global wind; no T4 global wind source or faithful mapping was established here. |
| Nacht → Castle → Nacht | **Unverified** | Not run. |
| Nacht → Nacht | **Unverified** | Not run in this continuation. |
| Barricade smoke/dust | **Unverified** | Board destruction was not triggered and captured. |
| CoD4 SP/MP regression | **Unverified** | No shared-code regression sequence was run. |
| Resource-lifecycle crashes | **Unverified** | The Game Control transport closed during image comparison and the owned process exited; no crash report was obtained, so this is not classified as an engine crash or a clean lifecycle pass. |
| Performance difference | **Not measured** | No comparable performance sample was collected. |

## MCP results and remaining work

The Game Control integration was used to inspect process state, launch an isolated background MP session, queue the camera and dvar commands, and capture/crop genuine D3D9 back-buffer PNGs. The stale runtime mismatch was resolved by rebuilding the existing development target. `game_compare_images` then closed the MCP transport; later map-control and lifecycle operations were unavailable. No MCP source feature was added in this continuation.

The next evidence-backed step is to capture the exact distortion draw’s inputs and its scene-color/float-Z source pixels at the barrel artifact, then compare the T4 shader contract and provider values with BO1 and WaW data. The float-Z path needs its authored T4 passes to execute, or a proven-equivalent depth path, before soft-particle and heat-distortion correctness can be claimed. Wind requires an explicit T4 source/semantics mapping before applying BO1’s global-wind behavior. Repeat fresh launch, map transitions, barricade FX, and CoD4 regression tests after those corrections.

**Conclusion:** the goal remains unresolved. Distortion stays enabled, but the little barrel flames still form tiled/repeated patterns in captured frames. No success criterion for a completed repair has been met.

## Authored float-Z execution correction — later evidence

This section supersedes the earlier zero-authored-draw observation above. The T4 float-Z material labels c20 CODE_MESH_ARG_1, while the actual compiled vertex shader reflects depthFromClip and reads it with dp4. BO1 rb_depthprepass.cpp initializes DEPTH_FROM_CLIP to (0,0,0,1) before R_DrawSurfs. r_t4_preview.cpp now maps that T4 argument to DEPTH_FROM_CLIP only when shader reflection confirms the name and register. Scan-time validation and runtime binding use the same mapping.

The rebuilt Release development runtime in isolated session 7ce8f0c2-5339-45fb-b15c-8c8cd56fe080 (PID 43920) reported 672 mapped passes, 672 usable streams, 672 bound constant sets, 672 authored draws and 991 generic fallback draws. This establishes authored execution for that subset, not complete float-Z parity or a visual repair.

GPU evidence: C:\CODmashup\Build\JohnShootsgood\mcp-sessions\7ce8f0c2-5339-45fb-b15c-8c8cd56fe080\barrel-authored-floatz.bmp (frame 2794), with barrel-authored-floatz-preview.png and barrel-authored-floatz-detail.png derived from it and visually inspected. Fire is present, but this single frame cannot establish stable freedom from tiled echoes. Distortion and depth fading acceptance remain unverified; all earlier unmet lifecycle, wind and regression requirements remain open.

Temporary shader-disassembly and register-read dumps were subsequently removed from source. The captured binary predates that logging cleanup. No post-cleanup build or gameplay result is claimed here.

### Post-mapping multi-frame visual result

Captured and visually inspected authored-sequence-1.png through authored-sequence-3.png in session 7ce8f0c2-5339-45fb-b15c-8c8cd56fe080. Corresponding JSON files preserve frame metadata (last frame 13554, pre-present-backbuffer, Nazi). These are genuine GPU captures with the authored-pass mapping active. Repeated flame shapes remain visible beside/above the barrel; the visible defect is not repaired by enabling that authored float-Z subset. This changes the next diagnostic priority to the distortion draw and its scene-color sampling inputs rather than assuming zero authored coverage explains the artifact. The MCP transport remains closed; direct named-pipe capture succeeded without desktop input or focus changes.

### Distortion source comparison

Compared current rb_draw3d.cpp scene resolve ordering and r_state.cpp clip-space lookup construction with BO1. Both resolve scene color before emissive distortion; both calculate lookup scale as half the viewport divided by render-target dimensions, invert Y, and add a half-texel lookup offset. BO1 sets FRAMEBUFFER_READ=(0,0,1,1) in R_DrawEmissiveCallback; the T4 converted material currently supplies that same literal after reflection identifies framebufferRead. These source comparisons do not establish the runtime values or sampled texture contents, but provide no evidence for changing the formulas. The remaining diagnostic need is runtime draw-correlated capture of the resolved image, depth image and actual bound constants/samplers at the offending distortion draw.

### First bound distortion texture capture

The expanded R_DrawTessTechnique hook executed in PID 49180 and saved heat-input-{0,4,5}.dds in the existing build root. Inspected decoded previews: sampler 0 is coherent scene geometry at an early spawn view, sampler 4 is a populated 256x256 heat normal texture, sampler 5 is an R32F depth texture with finite first-level values 4.2013–336.5 and no zero values. The scene/depth DDS headers report 640x480, preceding the requested barrel view; this is not matched barrel-pixel evidence. Added a frame-1500 minimum to the temporary capture hook to avoid startup capture. This source revision is not yet built. No runtime sampling defect is concluded from the early capture.

### Settled barrel scene-color input

PID 36372 reached active gameplay and completed the barrel camera command before the delayed capture. Files were refreshed at 20:58:09, after this process started at 20:57:19. Sampler-0 DDS now reports 1280x720; visually inspected heat-input-0-settled.png shows the intended window/barrel scene without repeated flames in the source image. The resolved color therefore does not already contain the flame echoes in this sampled draw. This narrows the next investigation to distortion shader inputs/output or a separate FX layer; it does not yet correlate each erroneous final pixel to that draw. Source is intentionally captured before emissive FX and final post-processing, so missing flames and a bright sky in this intermediate image are not final-frame regressions.

### First complete before/after heat-draw attribution

Built and linked the paired hook and ran PID 42188. Gameplay was active at frame 704; barrel camera command was queued before the frame-1500 diagnostic. Captured heat-before.dds and heat-after.dds are 1280x720 matching barrel views. Visually inspected heat-before.png, heat-after.png and heat-difference.png. Exact RGB difference bounding box is (620,357)–(656,394), a 36x37 region over the barrel. This sampled heat draw produces only a small localized distortion, without broad diagonal flame echoes in that frame. It does not rule out other heat draws or time-dependent faulty inputs. Next attribution must cover the flame layers and later distortion draws rather than assuming the first heat draw produces every echo. Temporary capture hooks remain in rb_tess.cpp and rb_shade.cpp and must be removed after diagnosis.

### Per-layer capture extension

Linked bounded single-frame fire/heat capture, ran PID 1172, verified active Nacht at frame 845, queued barrel camera. Five fx-draw-XX-before/after.dds pairs were produced and inspected via fx-draw-contact.png. Targets are 640x480 but show the intended barrel scene; resolution requires reconciliation with final backbuffer before exact pixel correspondence is claimed. RGB difference boxes: draw1 (290,249)-(311,268), draw2 (285,219)-(347,293), draw3 (306,247)-(319,267), draw4 (277,209)-(351,309), draw5 (317,157)-(640,267). Fifth draw affects a broader region; material identity and detailed difference inspection remain pending. No repair conclusion follows from this capture yet.

### Pixel-to-material attribution established

Retrieved frame-2000 material labels from runtime log: 1 heat distortion, 2 small additive fire, 3 small additive fire, 4 large fire, 5 small additive fire. Visually inspected amplified per-draw RGB differences in fx-layer-differences.png (panels 1–4 in row order). Draw 2 ($t4fx/gfx_fxt_fire_anim_sm_add) directly adds repeated flame shapes; draw 4 ($t4fx/gfx_fxt_fire_anim_lg) directly adds the dense tilted grid. Draw 1 heat changes only a small patch and draw 3 contributes a localized flame. This is direct offending-pixel attribution to two flame draws, superseding the earlier assumption that the distortion draw itself creates the grid. It does not rule out distortion affecting the final appearance.

The broad draw-5 bounding box was misleading: amplified visible difference is essentially a localized flame, with small differences elsewhere. Do not prioritize it merely by bounding-box size. Next inspect the actual GPU vertices/UVs, bound atlas textures, and shader arguments for offending draws 2 and 4, comparing the same-material localized draw 3. Current clip lookup constants at capture are scale (0.5,-0.5,0,1), offset (0.500781,0.501042,0,0), framebuffer (0,0,1,1), consistent with a 640x480 target.

### Indexed GPU UV result and next source boundary

PID 17316 produced six vertex/index snapshots. Using logged baseIndex and triangle count, 16-bit indices, stream offset 256 and stride 32, decoded packed half UVs at vertex offset 20. Small-add draw 2 mixes correct 0.125-cell quads with a full 0–1 quad; draw 3 spans 0.5x0.5; draw 4 spans a correct 0.125 cell. Large-fire draw 5 mixes four correct cells with two full-sheet quads. Draw 6 small-add similarly includes full-sheet quads. This establishes inconsistent atlas extents in actual indexed GPU geometry, beyond the earlier partial correct-quad samples. Inspecting R_T4Preview_ConvertEffect shows atlas data is copied in the common prefix via memcpy; no atlas repair is justified until the responsible source elements and their authored metadata are identified. Next correlate those bad quads with FX_GetSpriteTexCoords element/effect identity and source atlas fields.

### Material provenance and batching audit

PID 7900 source-material trace confirms barrel effect entries retain expected bindings: elements 2/5/7 use large/large-add/small-add flame with 64 entries, elements 6/8 use smoke with four entries, elements 0/1/3 use glow/ember/debris with one entry, and element 4 uses heat. Thus source conversion does not directly assign a flame material to those nonanimated elements. Runtime UV trace independently reports those one/four-entry layouts. Their appearance among flame-labelled indexed draws shifts the next audit to submission/batching identity and shared buffer ranges. Current IW3 code-mesh batching mask includes materialSortedIndex at bits 29–39 and matches upstream IW3; BO1 uses a different mask consistent with its different draw-surface layout. Do not transplant BO1 mask numerically. R_AddCodeMeshDrawSurf copies material.info.drawSurf and asserts sortedMaterials identity; next correlate each submitted codeMesh objectId/material with the backend batch membership and actual indices, including sort timing.

Capture-validity correction: later runtime tracing finds cached offset zero but actual offset 256 after diagnostic D3DX saves. Earlier per-layer attribution and full-sheet UV claims are PROVISIONAL and potentially contaminated by diagnostic state mutation. State blocks alone did not restore the observed offset in PID 26140. Added explicit save/restore of stream-0 buffer/offset/stride around both helpers; not yet built or validated. Do not change authored atlas metadata based on contaminated captures.

### Withdrawal of contaminated UV/batching conclusions

PID 18224 runs explicit stream preservation around both D3DX diagnostic helpers. Re-decoding captured indexed flame vertices at their saved entry offset ZERO shows correct 0.125x0.125 cells for every sampled flame quad. The logged offset 256 was queried inside the helper AFTER D3DX texture/surface saves and before explicit restoration, not at the actual draw. Earlier conclusions asserting full-sheet flame UVs, incorrect authored atlas extents, and cross-material batching are withdrawn. They resulted from diagnostic mutation and decoding with the temporary offset. Source-to-native material bindings and CPU atlas metadata were correct in these samples. The original visible defect predates this probe and remains unresolved, but the contaminated captures cannot identify its cause.

Regular r_screenshot.cpp capture uses GetRenderTargetData; no D3DX save calls were found there, so no equivalent screenshot-induced mutation is established. The temporary probe requires post-restoration binding verification and fresh per-layer image inspection before new attribution claims. Active owned test PID 18224; explicit-restoration binary linked successfully. A Python process generating fx-restored-differences.png remains pending (exec session 44909); poll that handle rather than restarting it.

### Required Nacht reload test — failed

PID 18224 was verified active on Nacht at frame 7003, then accepted command 3: map nazi_zombie_prototype. No shutdown was requested. After 20 seconds the pipe was unavailable and process inspection confirmed PID absent. Windows Application event 1000 at 2026-11-18 21:30:31 confirms access violation c0000005 in KisakCOD-MpRuntime.dll at RVA 0x0019ab44, process 0x4730 (18224), session-roster-dev Release. WER report 50144be4-2caa-4c42-a943-1b4630032f3b. This is an actual reload crash, not controlled termination. Test D FAILS. Next symbolize RVA against the matching linked PDB before further reload experiments. No active owned game remains.

### Reload crash symbol preparation

Enabled linker debug information in the generated session-roster-dev MP vcxproj and rebuilt the optimized Release runtime (no source optimization change). Generated matching KisakCOD-MpRuntime.pdb, 46,985,216 bytes at 21:32:44. DIA resolves previous RVA 0x19ab44 in this NEW layout to R_SetLightGridColors+0x794, rb_light.cpp:262. This is a lead only: old crash binary lacked a PDB, and relinking may change layout. Must reproduce the crash on the newly symbolized binary before claiming fault-function identity. No live game currently remains.

Symbolized runtime PID 37584 reached active Nacht at frame 1167, accepted reload command 2, and returned to active Nacht at frame 2531 with command 2 completed. No crash reproduced in this first repeat; this does not negate the confirmed previous crash or establish FX visual correctness. Second reload command queued for continued lifecycle reproduction.

### Confirmed symbolized reload crash

Second reload in PID 37584 terminated the process. Windows event 1000 at 21:34:44 reports c0000005 in MP runtime timestamp 0x6afe7bec, RVA 0x001f1554, report fb07bd86-a058-4b38-8938-479903d7c4e7. Matching current PDB resolves R_ComparePixelConsts+0x234, r_material_load_obj.cpp:6440, dereferencing literal-constant values during material comparison. This supersedes the speculative old-address light-grid lead. Investigate literal argument ownership and material sort lifetime across reload before adding guards; null checks would conceal invalid lifetime rather than repair it. No active game remains.

### Literal-sort correction and failed reload verification

Replaced R_RegisterShaderConst's erroneous DWORD pointer arithmetic over uint16_t dest[] and incorrect shifts with insertion using dest[index-1]/value[index-1]. Both runtimes built and linked. PID 30912 reached active Nacht at frame 1176; first reload command 2 then crashed. Windows event reports c0000005 at RVA 0x1f1554 in MP runtime timestamp 0x6afe7ccc, report ff0406e3-c608-4386-8ca6-b0347904e2ea. Thus this verified source defect correction does NOT resolve the reload crash. Next inspect crash memory/arguments to locate the invalid literal pointer rather than assuming insertion sorting was its sole cause. No active game remains; second reload was not sent because pipe was unavailable.

### Owned shader literal storage

T4NativeMaterial now owns copies of source literal vertex/pixel arguments in a reserved vector of float4 arrays. Previously converted arguments borrowed source-zone literal pointers. Existing generated/default literals retain their material-owned arrays. Both Release runtimes compiled and linked. PID 12640 reached active Nacht at frame 1223, accepted reload 2 and returned active at frame 1992 with command 2 complete. One reload passed; this is insufficient to establish the intermittent crash fixed or FX visual acceptance. Keep pursuing repeated loads and matched images. Current owned process PID 12640 remains active.

### Owned-literal transition results

Same PID 12640 completed second Nacht reload command 3 and returned active at frame 3835. Then completed map mp_castle command 4, active at frame 4825; then map nazi_zombie_prototype command 5, active at frame 6140. This establishes survival and active client/server state across two Nacht reloads plus Nacht→Castle→Nacht in this process. Visual FX acceptance was not assessed at every stage, and this bounded run does not establish all intermittent crashes eliminated. Next capture matched barrel animation after the return, preserving distortion/soft particles. Process remains active on Nacht.

### Post-Castle visual presence failure

PID 12640 accepted restored barrel camera command 6, r_distortion 1 command 7 and r_zFeather 1 command 8 after return to Nacht. Direct GPU capture post-castle-1.png is 640x480 (not assumed 1280x720); corrected detail post-castle-detail-1.png was visually inspected and shows no visible barrel flames. This is one failed presence observation despite active gameplay; it does not prove particles were not spawned. The attempted four-frame crop sequence stopped on the first frame because fixed 1280-based crop bounds exceeded this actual target; only the first full frame is valid. Next capture multiple frames with dimension-aware crops and inspect FX registration/spawn/submission state after reload. Lifecycle survival does not establish visual Test C/D pass.

Post-return diagnostic: CreateFX reports continue with 97 instantiated placements, 97 active native effects and 350–420 live particles (latest samples 371 and 364). Thus absent barrel flame is not evidence of complete FX initialization failure or no particles globally. Must isolate barrel-specific definition/particle class and backend submission before any lifecycle restart fix.

Four dimension-aware return-sequence-{1..4}.png GPU frames and detail crops were captured and inspected after Castle return in PID 12640; all show no visible barrel flame. Last metadata: frame 11469, 640x480, pre-present-backbuffer. Added barrel-definition per-element particle-count reporting to next source build; unbuilt.

Per-barrel diagnostic built and linked. Fresh PID 31616 target barrel at (-552.565,404.588,21.5665), time15564: element counts 1,1,6,2,1,0,2,4,2 (elements0–8). Thus fresh target has six large-line flame particles and four small-add particles in this sample. Castle command queued to compare after return.

### Missing visual state narrowed to rendering/visibility

PID 31616 completed Castle (active frame2654) and returned to active Nacht (frame4062). Target barrel source origin (-552.565,404.588,21.5665) retained element2 large-flame counts6 then5 and element7 small-flame counts4 then3 after return (times15504/25511). Restored camera and inspected actual GPU capture barrel-particles-alive-post-castle.png, frame4657, 1280x720: no visible flame. Therefore this missing state occurs despite live target-specific flame particles. Focus next on culling/submission, material readiness and backend visibility, not global respawn/reset. Capture JSON saved alongside PNG. PID31616 remains active.

### Culling diagnostic restores missing FX

In live PID31616, temporarily set fx_cull_elem_draw 0 (command5), captured barrel-cull-off.png (frame6113,1280x720), visually inspected flame and ambient smoke restored, then queued restoration fx_cull_elem_draw 1 (command6). Previous same-camera capture had no visible fire despite live particles. This directly implicates particle draw culling in the missing-FX state. It is a diagnostic only; permanent culling disable is not the repair. Next inspect FX camera/frustum inputs and sprite/tail rejection against BO1, including camera update order after setviewpos/map transition. Distortion/soft particle functionality not disabled by this test.

### Fire visible again with culling restored

PID31616 remained online on `nazi_zombie_prototype`; status showed command6 completed. Queried `fx_cull_elem_draw` in the game console and the log reported value `1` (enabled). A later genuine pre-present GPU capture at frame12810, `C:\CODmashup\Build\JohnShootsgood\barrel-current-user-report.png`, shows the barrel flame and ambient smoke visible with culling restored. Short later samples (`cull-on-sample-2.png` through `cull-on-sample-4.png`, frames23447–23545) also show the flame while culling remains enabled, although the player viewpoint moves between samples. This proves the cvar was not left disabled; it does not prove the earlier failure was repaired or isolate why the same-camera post-transition frame4657 culled the live particles. The off/on toggle is correlated with recovery, but its persistence mechanism is unknown.

Direct BO1 comparison found another sprite-cull difference: BO1 expands the sphere for authored billboard pivots and transforms the cull position through the reflection Z mapping; current `FX_CullElementForDraw_Sprite` uses only maximum visual size and `posWorld`. However, current `FxElemDef` has no billboard-pivot field and current `FxDrawState` has no reflection parameters, while BO1's structures include both. This is an architectural parity gap and a candidate for over-aggressive culling, not yet proven to affect the Nacht barrel element. No source change was made from this comparison because the necessary values are not represented in the current runtime structures and the barrel element's pivot/reflection data has not been established.

### Direct-launch clean frame with authored float-Z active

A later fresh direct-launch process (PID 39168) is still active in `nazi_zombie_prototype` through the unified MP runtime. I captured its actual pre-present D3D9 frame at frame 13299 to `C:\CODmashup\Build\JohnShootsgood\fx-good-state-20261118.png` (640x480). The barrel is lit and the captured view has no visible tiled flame square. This is one clean frame, not a repeatability or animation acceptance pass.

The session config and console log confirm `r_distortion=1`, `r_zFeather=1`, and `fx_cull_elem_draw=1`. The same session's float-Z coverage report is now **672 material records, 672 mapped passes, 672 usable streams, 672 bound code-constant sets, 672 authored draws, and 991 generic fallback draws**. This differs from the earlier run that had zero authored draws. The authored path is now executing for the 672 eligible world records, alongside fallback for the remaining records; the clean image is therefore not evidence that all materials use authored passes, nor proof that float-Z alone removed the distortion artifact.

The target sprite trace remains a separate concern: barrel-element culling reports `cameraValid=0` and zeroed camera/frustum data around draw time 21000, with the tested sprites passing because zero planes reject nothing. An earlier trace in the same session showed an invalid camera with a stale forward plane and a sprite incorrectly rejected. These samples provide a plausible explanation for why the same FX can disappear or reappear, but they are not tied to the exact screenshot frame and do not identify the tiled distortion draw. Keep the good frame and this session alive as a reference while diagnosing the camera snapshot and distortion output.

### Matched-view regression capture after the camera-snapshot build

After building the camera snapshot change, PID 36700 reached active Nacht on the MP runtime in a new isolated home. At the established view `(-189, 410, 62), yaw 180, pitch 3`, pre-present GPU capture `C:\CODmashup\Build\JohnShootsgood\fx-camera-snapshot-after.png` (frame 4356, 1280x720) again shows a diagonal repeated flame/heat pattern above the barrel. The same session reports 672 authored float-Z draws and 991 generic fallbacks, while `r_distortion=1` and `r_zFeather=1` load from their defaults/config. This refutes the idea that authored float-Z execution alone explains the clean 640x480 frame; view, frame timing, or distortion inputs still matter.

The new runtime's element-7 traces still show `cameraValid=0`, zero origin, zero frustum planes, and no cull rejection at draw times around 19508–21048. The camera snapshot fix has therefore not yet been verified on the traced path. Next add a pointer/source trace to distinguish the non-sprite worker path from sprite generation and confirm which camera object each target draw actually receives before revising the handoff again.

### Camera snapshot verified; distortion echo reproduced and correlated

A fresh Release rebuild compiled the FX camera snapshot change and additional source diagnostics. PID 35600 reached `nazi_zombie_prototype` in active MP gameplay. At the reference barrel view, actual 1280x720 pre-present captures were taken at frames 10772 (distortion on), 10876 (diagnostic off), and 10986 (restored on):

- `C:\CODmashup\Build\JohnShootsgood\barrel-distortion-on.png`
- `C:\CODmashup\Build\JohnShootsgood\barrel-distortion-off.png`
- `C:\CODmashup\Build\JohnShootsgood\barrel-distortion-restored.png`

The diagonal repetition above the barrel was visibly reduced with `r_distortion=0` and returned after `r_distortion=1` was restored. `r_zFeather=1` and `fx_cull_elem_draw=1` were enabled for the sequence. This is causal evidence that the distortion path contributes to the artifact, not an acceptable final repair. Captures are adjacent frames with the reference view command reapplied; zombie positions changed between them, but the barrel and repeated pattern are clear in all three.

The new camera diagnostic confirms target draws use a valid copied camera (`cameraValid=1`, `cameraIsSystem=0`) instead of the mutable shared `FxSystem::camera`. Early startup samples are at the initial spawn camera; later samples carry the live camera origin. This verifies the corrected draw path has a stable camera snapshot, though map-transition and repeated-launch acceptance remain outstanding.

The same process reported 672 authored float-Z draws and 991 generic fallbacks. Therefore, authored depth drawing is now operational for its mapped world records, with soft-particle feathering enabled, while the distortion artifact remains. The earlier clean frame is best explained by a less revealing view/animation moment; float-Z activation alone did not eliminate the echo.
