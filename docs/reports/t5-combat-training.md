# Local T5 Team Deathmatch

Launch the unified Windows host with the retail roots and local development control. For example, from PowerShell using the x64 Release build

```powershell
& 'C:\CODmashup\Build\JohnShootsgood\unified\native-x64-20261202\app-x64\Release\KisakCOD-Unified.exe' `
  --basepath 'C:\Program Files (x86)\Steam\steamapps\common\Call of Duty 4' `
  --wawpath 'C:\Program Files (x86)\Steam\steamapps\common\Call of Duty World at War' `
  --homepath 'C:\CODmashup\Runtime\JohnShootsgood\home' --local-dev-control --map mp_nuked
```

Choose CIA or Spetsnaz and the SMG or Assault class in the team menu. Enter `team` in the console to reopen it. The local host starts three test clients by default. Use `jsg_t5_bot_difficulty` with values 0 through 3 to change reaction, aim and burst timings. These timings are adapted from the available bot reference. They still need comparison with retail Combat Training settings.

The console variables `jsg_t5_score_limit`, `jsg_t5_time_limit` in minutes, and `jsg_t5_intermission_time` in seconds control the fallback match. A zero time limit disables the timer. Set `jsg_t5_combat_debug 1` and `logfile 2` to record firing, damage, scores, deaths and respawns. The same map reloads after the result screen.

The server runs bot decisions independently of the fallback match callbacks. Bots submit ordinary movement, aim, attack and reload input to the shared player simulation. Navigation uses the current map collision and authored spawn points. Script-owned match callbacks retain ownership of damage and scoring when available.

This remains a compatibility implementation. The HUD and menu layout use shared UI drawing and input, the two supported classes use the shared weapon simulation, and the fallback owns scoring and respawn timing until T5 scripts are available. Full retail classes, weapon variants, authentic HUD assets, retail difficulty tuning and separate BO1 progression remain to be implemented.

## Windows x64 Release validation

The local host launched Nuketown with three bots. Live TDM testing exercised team and class selection, autonomous bot combat, player and bot eliminations, scoring, respawns, time and score limits, the result screen and same-map reload. Crash and the WaW `nazi_zombie_prototype` also reached the active client state through the unified multiplayer runtime.

The final build additionally verified a 30-round magazine and 90 reserve rounds on the local player. The earlier encounter recording used staged positions and normal player attack input for the human elimination. Bots also fought autonomously during the match. The encounter recording predates the ammunition pool correction.

The full event log and composed framebuffer captures are retained locally in `C:\CODmashup\Build\JohnShootsgood\phase20-combat-evidence`. The log includes attacker and victim slots, health transitions, scores, deaths and subsequent spawns.
