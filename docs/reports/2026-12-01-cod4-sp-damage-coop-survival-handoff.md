# CoD4 SP damage and cooperative survival handoff

Date: 2026-12-01

## Result

The campaign-specific damage and cooperative-survival changes are in the source and the unified Release build completed. The requested final foreground setup is running on Bog B with a four-view layout and three companion clients.

This is a partial implementation handoff, not gameplay acceptance. In this session there was no recorded native NPC hit that reduced a player's health. Last Stand presentation, held-use revival, autonomous bot revival, all-down failure, and the level restart were not exercised. I therefore cannot claim authentic SP damage parity or functional cooperative survival.

## Confirmed defect and source changes

The MP client-damage path ordinarily delegates client damage to the multiplayer script damage callback. The CoD4 campaign route did not load that ordinary MP callback. The campaign-specific branch in src/game_mp/g_combat_mp.cpp now handles campaign player damage before the ordinary MP callback path. It leaves the non-campaign MP and WaW paths in place.

That branch currently implements campaign eligibility checks, the ignoreRandomBulletDamage guard with intended-target and scripted-animation exceptions, same-team player damage blocking, difficulty damage dvars, knockback, godmode and demigod handling, configured death invulnerability, blood/direction feedback, health subtraction and STAT_HEALTH synchronization, DamageNotify, pain handling, and dispatch to the player Last Stand callback on lethal damage. The branch avoids an additional MP script damage callback for the same campaign hit.

src/game/bullet.cpp now selects the SP playerDamage and minPlayerDamage values for campaign player targets and retains the bullet falloff calculation. This is a source-level correction. It does not prove which package supplied a live WeaponDef or that those values reached a native NPC hit.

The campaign script registers a player Last Stand callback. Its GSC handler saves the active weapon, provides and switches to a Beretta, and leaves the player at one health. The damage branch uses the existing PM_LASTSTAND state and Scr_PlayerLastStand callback route. This uses existing engine hooks, with a new campaign cooperative policy around them; it does not establish that the required animation, firing, aim limits, or downed presentation work in-game.

The cooperative script adds:

- Human per-client HUD and held-use input for nearby downed teammates.
- Bot target selection, route-to-target behavior, and use-button holding through the Bot Warfare input API.
- A server-side revive command that checks active players, team, hold-use, distance, Last Stand state, and a configured restored-health fraction.
- An all-participants-down monitor, mission-failure wrapper call, and map_restart fallback.
- A health recovery loop intended to follow campaign recovery timing.

These are implementation details only. The revival GSC defaults are 96 units, four seconds of continuous use, and 50 percent of maximum health; the values are exposed as campaign dvars. No live revival was completed.

## Difficulty and weapon data

The campaign dvar setup defaults g_gameskill to 1 (Normal), a 100-point maximum-health pool, and exposes player_damageMultiplier, player_radiusDamageMultiplier, and player_meleeDamageMultiplier. Source review indicates Normal difficulty uses a 275-point survivability normalization (100 / 275 = 0.363636…). The running session used g_gameskill 1. The damage multiplier values were not measured during an NPC hit, and Easy, Hardened, and Veteran were not tested. Difficulty behavior and health regeneration are not runtime-verified.

The following are values from the OAT GDT exports at C:/CODmashup/Research/WeaponAnimType/source_data/bog_b.gdt and common_mp.gdt, not values logged from the running game. Values are shown as SP versus MP in the order damage / minimum damage / player damage; range is max-to-min damage range.

| Weapon | SP export | MP export | Other exported difference |
| --- | --- | --- | --- |
| AK47 | 100 / 85 / 50; 1024–2400 | 40 / 30 / 100; 1500–2000 | Melee 200 vs 135 |
| AK74U | 90 / 75 / 50; 1024–2400 | 40 / 20 / 100; 750–1000 | Melee 200 vs 135 |
| G3 | 160 / 100 / 100; 1500–3500 | 40 / 30 / 100; 1500–2000 | Melee 200 vs 135 |
| M4 | 68 / 50 / 100; 1024–2400 | 30 / 20 / 100; 1500–2000 | Melee 200 vs 135 |
| M16 | 68 / 50 / 100; 1024–2400 | 40 / 30 / 100; 1500–2000 | Melee 200 vs 135 |
| RPD | 130 / 90 / 70; 1024–2400 | 40 / 40 / 100; 1500–2000 | Melee 200 vs 135 |
| RPG | 400 / 0 / 0 | 1000 / 0 / 0 | SP explosion 400/50, radius 256; MP 160/30, radius 300 |

The source selects the SP player-damage fields for campaign player targets. Actual resolved asset name, fastfile/package provenance, hit-location multipliers, penetration, AI properties, and runtime damage values were not captured. Grenade comparison was not established from these exports. No claim is made that the full requested weapon set or all weapon properties have been verified.

## Build, recovery, and deployed identity

The unified Release target built successfully with the existing CMake build. The build log is C:/CODmashup/Build/JohnShootsgood/unified/mp-only-20261122/iw3campaign-soundvalidation-build-20261201.log. Existing compiler warnings remain; the final build completed successfully.

The current Release binaries are:

- KisakCOD-Unified.exe SHA-256: 582938FB818336A47FE18504643773E9A4FF0C887F3E24413D2298C02DE12BF1
- KisakCOD-MpRuntime.dll SHA-256: E6F223688AF2D9348DFB23987FE83580E57E8C84AE65A6FF76A714C6800C120B

Build number 59 is not a unique build identifier; use these hashes.

A pre-task recovery checkpoint, including HEAD, working-tree status, and a patch of the pre-existing dirty worktree, is at C:/CODmashup/Recovery/JohnShootsgood/SP-damage-coop-20261201-1230. The persistent profile backup is config_mp.before-profile-update.cfg in that directory. Existing unrelated edits were preserved; no reset or stash was performed.

## Runtime handoff

The final Game Control session is 6f06c218-f158-464e-9227-7bedd18117ec, PID 19516. The most recent status check reported the process online, MP runtime active, server and client active, D3D device available, and map bog_b at frame 31429. Desktop status reported the game window visible, not minimized, and foreground.

The persistent profile at C:/CODmashup/Build/JohnShootsgood/unified/mp-only-20261122/home/mp/mp/players/profiles/Pregga/config_mp.cfg has com_maxfps 30, r_mode 1280x720, r_fullscreen 0, and r_noborder 0. A four-view screenshot is at C:/CODmashup/Build/JohnShootsgood/mcp-sessions/6f06c218-f158-464e-9227-7bedd18117ec/artifacts/capture_000014_frame_00010893.png. Three Bot Warfare clients spawned and initialized; their autonomous navigation and combat were not accepted as verified by that fact alone.

Observed frame-rate means were 26.64 FPS over five seconds, 30.23 FPS over one 30-second sample, and 25.26 FPS over another 30-second sample. The persistent cap is set to 30, but the four-view session did not hold 30 FPS in every sample.

No physical keyboard, mouse, or desktop input was used. Temporary diagnostic dvars were set off before handoff; the game was left in the foreground. Only this final game process is intended to remain running.

## Validation results and remaining gaps

| Requested check | Evidence and status |
| --- | --- |
| Build and deploy | Release build succeeded; current binary hashes recorded above. |
| Normal Bog B and four views | Confirmed in the live session; screenshot recorded above. |
| Three companions | Slots spawned and initialized; autonomy was not demonstrated. |
| Native NPC damage to human or companion | Not confirmed. No NPC-inflicted health-loss record was captured. A prior bounded diagnostic stretch found actors but no hostile alive target in the checked span. |
| SP weapon values reaching live hit calculation | Not confirmed. Only GDT exports and source selection were inspected. |
| NPC-versus-NPC, bullet, explosive, melee, collateral, and hit-location behavior | Not validated in runtime. |
| Difficulty modifiers and regeneration | Normal selected and source paths reviewed; measured hit modifiers and other difficulty levels not tested. |
| Last Stand transition and presentation | Not tested. |
| Human held-use revival, cancellation, restored health, movement, and weapon state | Not tested. |
| Autonomous companion revival | Not tested. |
| One/two/three/four-player all-down condition and once-only failure | Not tested. |
| Mission-failure presentation, map_restart, and restored playable campaign | Not tested. |

The current damage debug output is cheat-protected, and no incoming hit occurred to produce the intended raw-damage, scale, applied-damage, and before/after-health record. A developer health-subtraction command was not used as proof.

The runtime still logged LocalSound errors for indices 0 and 800. The MP LocalSound parser was adjusted to accept the SP command's extra fields, and campaign playlocalsound now checks that an alias exists before use. The invalid indices remain unexplained and their effect is unknown.

Earlier foreground runs exited with 0xC0000409/BEX, without a usable stack or established cause. At the time this handoff was written, the final process had stayed alive during a debugger-attached observation of more than ten minutes and after detach. This was only a time-specific observation, not evidence that the earlier crash was fixed. Temporary WER LocalDumps values were removed after the observation.

## Later runtime update — 2026-12-01

The process described above subsequently exited abnormally in two later sessions (15:21:03 and 15:26:30 Phoenix time) with `0xC0000409`; the corresponding WER reports identify fast-fail parameter 0 as `5` (`FAST_FAIL_INVALID_ARG`). Neither session produced a retained dump or a symbolized game stack. No unified game process was running when the separate crash and four-view investigation resumed. See `2026-12-01-cod4-crash-four-view-diagnosis.md` for the consolidated evidence and current status.

The specifically requested Codex investigation titled “Native CoD4 SP NPC navigation and combat parity” was not located in the available history search, so it could not be read for this handoff.

## Conclusion

The campaign damage bypass and cooperative survival source work compiled and was deployed to the requested playable setup. The damage path is source-level implemented, but actual native NPC damage and full SP parity remain unverified. Cooperative Last Stand, revival, all-down failure, and restart remain unverified source implementations. Treat this build as a focused development handoff pending those gameplay checks, not as a completed functional acceptance.
