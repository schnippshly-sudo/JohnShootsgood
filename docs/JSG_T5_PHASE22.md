# JSG T5 Phase 22

## Audio integration

The native T5 sound adapter indexes the active world's sound banks and converts
loaded aliases into the shared mixer format. T5 format 7 is WMA. The inspected
loaded assets contain raw WMAv2 packets, channel and sample-rate metadata, and a
cumulative decoded-byte seek table. The filename suffix does not describe the
stored bytes. The x64 build decodes packets through the already linked FFmpeg
WMAv2 decoder and converts its output to signed 16-bit PCM. Spatial stereo
samples are folded to mono for OpenAL positioning. Converted buffers remain
owned by the adapter while voices can reference them.

The bank does not expose every WMAv2 codec parameter required by FFmpeg.
The adapter uses the observed packet layouts and FFmpeg's xWMA rate corrections
to select a decoder configuration. Sequential decoding does not require the
seek table. Small differences in decoded length can occur because of decoder
overlap. This is a compatibility implementation, with additional packet layouts
still needing validation. Streamed T5 assets are not implemented by this adapter.
The x86 fallback uses the existing T4 xWMA path.

Native weapon definitions supply fire, last shot, empty fire, reload, raise and
putaway aliases to the existing gameplay events. The client animation update
also maps native weapon notification names to their authored sound aliases.
That notification path is implemented and compiled, but individual reload
notifications were not observed in the captured run. The native menu script
play command uses the same local sound consumer. Other consumers can resolve
native aliases through the shared lookup, but footsteps, impacts, equipment,
death, ambience and announcements still require event-by-event validation.

The adapter currently maps native spatial and local sounds onto shared
channels and a default falloff curve. Full T5 bus, distance curve, mix and
speaker routing parity remains open. OpenAL provides positional playback.

## Verification

Build with `C:\CODmashup\BuildTools\jsg-phase21-x64.ps1 build`. The Windows
x64 Release host and MP runtime built successfully. Use a separate writable
home with legitimate installed content. Set `JSG_T5_AUDIO_TRACE=1` before
launching to log selected voice starts, advancing offsets, gains, spatial
positions and the output device. No system volume settings need to change.

Launch the unified executable with `--local-dev-control --homepath <test-home>
--basepath <CoD4-root> --wawpath <WaW-root> --map mp_nuked`. The test home
used the existing JSGTest profile. Through JohnShootsgood Game Control,
queue `snd_playLocal wpn_m16_fire_plr`, `snd_playLocal wpn_mp5_fire_plr`,
`snd_playLocal uin_navigation_click` and
`snd_playLocal uin_navigation_over`. Wait for command completion and inspect
the console log. Bot gameplay also produced spatial fire voices without
synthetic sound commands. Use `jsg_input attack 1800` and
`jsg_input reload 400` for synthetic input when gameplay is ready.

Observed native M16 player variations decoded to 16,384 or 18,432 stereo frames
at 48 kHz. MP5K player variations decoded to 32,768 or 34,816 stereo frames
at 48 kHz. The click decoded to 10,240 stereo frames and the hover to 4,096
frames at 48 kHz. The OpenAL Soft device reported playing voices with advancing
offsets and nonzero gain. Bot fire had distinct listener-relative positions.
The test included synthetic local sound commands and actual bot firing events.
The audio capture tool was unavailable for this model, so physical audibility
and perceived fidelity remain unverified.

The DirectSound initialization warning `0x88780078` came from the separate
group-voice microphone recording initialization in `src/groupvoice/record_dsound.cpp`.
OpenAL playback continued on its own device.

The WaW regression reached `nazi_zombie_prototype` and a native
`amb_vocals` voice advanced on the shared mixer. An initial frontend-to-map
transition crashed in the Bink memory reader. The decoder now owns a copy of
memory-backed movie input across zone transitions, and the retry reached the
map. CoD4 initialized its MP runtime and reported `mp_crash` active, but
the test did not obtain a confirmed advancing CoD4 voice. Its startup log
stopped during asset loading. CoD4 audio therefore remains unverified.

## Remaining presentation work

The native reticle and ammunition materials are resolved through the T5 UI
adapter. The complete authored HUD still needs its native producers,
scoreboard and match state integration. Shared HUD and UI behavior retains
IW3 semantics. The viewmodel uses native stance and movement fields and a
separate near plane, with visual validation still incomplete. Native firing
effects, impact effects and other FX need further integration and testing.
Progression, full classes and weapon variants remain separate work.
The included composed framebuffer shows the team menu and viewmodel during
the test, with earlier diagnostic warnings visible. It does not demonstrate
complete retail HUD or FX parity.

Reference structures come from the selected OpenAssetTools T5 asset headers.
The decoder configuration follows the publicly available
[FFmpeg xWMA demuxer](https://github.com/FFmpeg/FFmpeg/blob/master/libavformat/xwma.c).
No retail audio, executable, extracted assets or private decompilation is
included in the source or handoff.
