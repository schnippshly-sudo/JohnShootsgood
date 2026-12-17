# WaW T4 campaign audio integration status — 2026-12-09

## Scope

The unified KisakCOD executable runs the World at War integration through its multiplayer runtime. This work restores the T4 campaign audio path within that route and uses retail game data supplied by the user's local installation. It does not add retail audio assets to the repository.

## Current implementation

- T4 sound aliases are resolved and adapted into runtime records used by the shared sound system.
- T4 campaign events, weapon playback, alias chains, and playback notifications have T4-aware dispatch paths.
- T4 bus identity and voice allocation are handled in the shared runtime so T4 policy is not reduced to an approximate CoD4 channel mapping.
- OpenAL owns the runtime playback buffers; the adapter handles T4 asset data at the boundary.

## Verification and limits

An AMD64 Release smoke session reached an active Makin client and exercised authored campaign audio dispatch, including dialogue and layered weapon sounds. The observed playback establishes that the path loads and dispatches; it does not establish complete retail parity.

Further runtime comparison is still needed for full campaign progression, remote-player and actor playback coverage after the latest dispatch changes, map/frontend transitions, streaming and resource lifetime, spatial movement, and environmental processing. Treat those areas as unfinished until separately verified.

## Source and asset boundaries

The repository contains implementation code and this status summary. Retail assets, extracted files, private executable analysis, and generated diagnostics remain outside source control. Future changes should continue to keep the T4 path in the unified multiplayer runtime.
