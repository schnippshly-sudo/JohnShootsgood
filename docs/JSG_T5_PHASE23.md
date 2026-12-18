# Phase 23 — T5 multiplayer selection

## Lifecycle

Human clients enter the existing spectator session with no inventory, body or
selected class. Team selection records a faction slot and leaves the client in
spectator movement. Class zero is a valid selection. Only an accepted class
selection reaches `G_T5NativeSpawnClient` and the normal `ClientSpawn` path.
The selected class survives ordinary death and respawn. A team change removes
the old body and clears player state before another class can be selected.
An explicit spectator choice remains unarmed. T5 selection spectators use free
spectator movement so following another player cannot copy their inventory.

Test clients are identified by the server's test-client flag and bot address.
They select a team and class during `ClientBegin`. Bot simulation remains
separate from fallback match rules.

The snapshot carries selection state and an eight-bit response sequence.
The response's low bit records acceptance. The menu waits for a changed
sequence, then opens the class menu or closes after spawning. Rejection and
timeout leave the selection menu available.

## Native data and presentation

The server reads the map's team-set reference from its T5 script and resolves
the corresponding team-set rawfile through the active provider. The Nuketown
map references `_teamset_urbanspecops`. Its faction identifiers are
`usa_cia` and `rus_spet`, with `faction_128_specops` and
`faction_128_spetsnaz` icons. The authored short-name keys, colors and
voice prefixes are transported with the faction identities. The same
verified Nuketown profile is available when T5 gameplay uses a compatible
world without a T5 script provider. Other maps require their own native
team-set data. Character appearance support currently covers these two
factions.

The native `team_marinesopfor` and `changeclass` menus supply the layout,
actions, materials and text. The adapter evaluates the selection expressions
for dvars, team state, local variables, feature locks, selection and feeder
counts. Custom classes and prestige unlocks remain unavailable. Only the
supported SMG and Assault choices are accepted. The scoreboard uses the
title's faction names and icon materials.

## Reference comparison

- `C:\CODmashup\ThirdParty\References\KisakBlack\src\client_mp\g_client_mp.cpp`
  contains `ClientConnect`, `ClientBegin` and `ClientSpawn`. Its connection
  begins in spectator state and notifies the script system at begin.
- `KisakBlack\src\game_mp\g_active_mp.cpp` contains
  `SpectatorThink` and `SpectatorClientEndFrame`. The shared spectator
  movement is retained. T5 selection spectators avoid the follow-copy path.
- `KisakBlack\src\ui\ui_shared.cpp` contains `Menu_HandleKey` and
  item visibility handling. JSG uses its shared menu handler with adapted
  native expressions.
- `KisakBlack\src\cgame_mp\cg_scoreboard_mp.cpp` reads team name,
  icon and color dvars. T5 metadata now supplies the presentation values.
- The installed T5 map and team-set scripts establish the Nuketown pairing.
  Their retail source is private and is excluded from the handoff.

The retail script-owned multiplayer lifecycle remains incomplete.
`jsg_t5_native_scripts` is disabled by default and the fallback owns
selection, spawning and match rules in this path. The native menu evaluator
implements the operations needed by the inspected menus and approximates
feature-lock and focus state. Full progression, class customization,
announcer event dispatch and other faction character models remain open.
IW3 still supplies shared movement, UI drawing and scoreboard layout.

## Reproduction

Build using `C:\CODmashup\BuildTools\jsg-phase21-x64.ps1 build`.
Launch the unified Release host with an isolated home containing a valid
local profile, `--local-dev-control`, the legitimate CoD4 and WaW content
roots, and `--map mp_nuked`. The local development command
`team ui allies` or `team ui axis` activates the visible native menu
item. After acknowledgement, use `team ui assault_mp,0` or
`team ui smg_mp,0`. The command is restricted to local development and
explicitly enabled automation sessions.
`jsg_capture_frame` saves the composed framebuffer in the isolated home.

Server logs identify the selection, session, movement type, weapon, health,
link state, damageability and spawn count. Match restart currently reconnects
the client unassigned. Retail restart persistence still needs verification.
