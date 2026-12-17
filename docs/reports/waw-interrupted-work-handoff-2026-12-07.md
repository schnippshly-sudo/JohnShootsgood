# Interrupted World at War Work Handoff — 2026-12-07

## Preservation checkpoint

The full interrupted JohnShootsgood working tree, including 495 changed or newly added project files, was preserved in the local Git commit `227e79ec94921b6df856c0f0b0740f66d1521011` (`Checkpoint interrupted WaW restoration work`). The commit is local on `backup/johnshootsgood-2026-11-28`; it was not pushed. The source tree is clean at the checkpoint. No retail game data, extracted fastfiles, generated WaW decompilation, or private Ghidra project was added.

The unified Release runtime was reconfigured and built from this checkpoint with the repository's documented CMake/MSVC workflow. `KisakCOD-MpRuntime.dll` and `KisakCOD-Unified.exe` linked successfully under `Build/JohnShootsgood/unified/mp-only-20261122/app/Release`. This confirms the checkpoint source compiles before subsequent third-person changes; it is not a runtime or gameplay validation.

## Verified WaW progress retained

- The official WaW 1.7 patch installer and its complete MSI payload were verified locally. The plaintext multiplayer payload matches the private input used by the completed PC 1.7 MP Ghidra/SirCarls export. The patch's SP executable remains wrapper-protected.
- Retail `pel1a.ff` was inspected privately with OAT. Its M2 flame weapon is authored as `gas`, references first- and third-person FlameTables, and provides flame FX, fuel/overheat, sound, and timing data. The parsed retail damage duration and interval are both 300 ms.
- The unified multiplayer runtime now recognizes WaW gas weapons and dispatches `m2_flamethrower` through `G_T4FlameWeaponFire`. The shared path accepts both the native T4 co-op provider and the T4 world with IW3 gameplay provider. WaW float timing fields are decoded at the T4 adapter boundary, and authored unlimited-ammo behavior is retained.
- A bounded developer input trace confirmed that `+attack` reached player 0 with `m2_flamethrower`, reduced clip ammo, advanced the fire event and set the WaW gas-state flag. A later trace confirmed entry to the shared T4 gas handler. These checks prove firing dispatch, not a successful flame contact, burn or damage result.
- The source retains native FlameTable data and the start of the flame stream/damage simulation, plus the shared sound-file cache change intended to avoid the shellshock audio blending fatal error.
- Native WaW references remain indexed at [`Research/WorldAtWarEngineReferences/README.md`](../../../../Research/WorldAtWarEngineReferences/README.md). Private decompilation remains under `%LOCALAPPDATA%\CODmashup\PrivateResearch\WorldAtWar\decomp-PC-1.7-mp`; search that export before repeating analysis.

## Open WaW work and known defects

- FlameTable rendering is unfinished. The direct generic particle-cloud adapter was rejected after a vertex declaration fatal. Follow the native `0x00633850` stream draw behavior and confirm a compatible renderer contract before attempting presentation.
- Flame collision/damage has not been validated against a successful target hit. The latest server trace's sampled capsules had no contact in that direction.
- There is a timing discrepancy to resolve before relying on repeated burns: the runtime trace reported 10,000 ms interval and 60,000 ms duration while the private retail export reports 300/300 ms.
- A snapshot encoding failure with an entity Z coordinate near `-32667` remains unresolved. It occurred after map reset and was not tied to flamethrower firing by evidence. Do not treat a running frame counter as proof that a modal-blocked session is usable.
- Campaign intro progression and broad WaW behavior are outside this handoff's validation. No successful flame stream visual or burn demonstration is claimed.

World at War development is tabled at this checkpoint. Preserve it for later work and do not expand the current `bog_b` third-person objective into WaW repairs.
