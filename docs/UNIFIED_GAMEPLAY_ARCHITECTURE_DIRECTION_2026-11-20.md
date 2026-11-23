# Unified Gameplay Architecture Direction

Date: 2026-11-20

## Current architecture

- The unified executable hosts separate CoD4 SP and MP runtimes. `coopmap bog_b` uses the MP server/client route, while campaign map scripts and SP assets are loaded into that route.
- MP contains a substantial actor runtime under `src/game_mp/actor_runtime`, including AI state, perception, navigation/pathnodes, combat, animation, sentients, and actor scripting. CoD4 campaign exposure is currently selected by campaign-map checks; parts of T4 actor support are compile-time gated. This is a reusable foundation, but player/NPC actor creation, update scheduling, and replication still need proof across ordinary MP.
- Vehicle script handling is split by runtime. MP's `Helicopter_GetMethod` supplies MP vehicle methods and calls shared vehicle handlers; CoD4 SP's separate `ScriptVehicle_GetMethod` also contains campaign path-vehicle and player-control methods. The shared handlers do not make the SP path graph implementation available to MP automatically.
- MP and SP use different client/entity layouts and lifecycle callbacks. Campaign compatibility needs explicit adapters for those seams; copying SP fields into MP structures is unsafe.
- Shared damage, weapons, entities, sentient/team concepts, and script VM facilities exist, but campaign actors and vehicles have not yet been shown to interact correctly with MP helicopters or ordinary MP players.

## Restrictions to classify

Keep game-specific mission rules, data formats, and ABI boundaries specialized. Treat campaign-map guards that expose otherwise mode-neutral actor methods as temporary gates to review after War Pig works. Missing MP actor scheduling, client actor rendering/replication, cross-faction perception, vehicle damage attribution, and campaign path vehicles are missing shared runtime capabilities, not reasons to permanently isolate the modes.

## Direction

Build common server-side entity capabilities with explicit adapters for player, actor, and vehicle ownership. Share perception, hostility, target selection, damage, and replication services where their data contracts match. Keep campaign, MP, and Zombies startup and scoring rules distinct. Preserve authentic CoD4 SP campaign behavior and CoD4 MP helicopter behavior while connecting them through tested interfaces.

## Immediate War Pig status

The isolated MP build compiles the campaign loader changes. A live run reached `bog_b` after the approved support fastfile was staged at the MP mod root, then stopped at script compilation on the missing MP global natives `setdebugangles` and `setdebugorigin` from CoD4 `maps/_debug.gsc`. The player lifecycle and team/class behavior remain unverified. Next: adapt these SP debug-camera natives coherently (or establish why their code is unreachable and safely exclude only that debug path), rebuild, and continue the single-player-free MP route without menu-response automation.
