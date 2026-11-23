# CoD4 client/player script-field registration

The broad field classifier labeled the 17 names in `src/game/g_client_fields.cpp` as SP-only because it inferred profile ownership from the path `src/game`. That inference is wrong. The table is selected by preprocessor profile:

- `#ifdef KISAK_MP` defines `client_fields_s fields[18]` with 17 player/client fields.
- `#elif KISAK_SP` defines only an empty sentinel `fields[1]`.
- `GScr_AddFieldsForClient` registers the 17-entry table only under `KISAK_MP`.
- MP `GScr_AddFieldsForEntity` calls `GScr_AddFieldsForClient` at `src/game_mp/g_spawn_mp.cpp:522`.
- `src/game/g_client_fields.cpp` is in `scripts/common_files.cmake`; its path does not identify which conditional table is compiled.

Thus, the 17 field rows classified as SP-only in the legacy inventory are actually MP client-field table entries. This is a direct-table result; it does not prove that SP lacks every equivalent script-visible property through entity fields, methods, or other interfaces. The row-level signatures are recorded in `sp_mp_client_field_comparison_2026-11-23.csv`.

The fields are `name`, `sessionteam`, `sessionstate`, `maxhealth`, `score`, `deaths`, `statusicon`, `headicon`, `headiconteam`, `kills`, `assists`, `hasradar`, `spectatorclient`, `killcamentity`, `archivetime`, `psoffsettime`, and `pers`. Their set/get callbacks, field types, and MP table source lines are preserved in the CSV. This pass corrects compile-profile attribution only; it does not claim behavioral equivalence or a script-level gap for any of the names.

Regenerate the CSV from the current source with `node tools/generate_sp_mp_client_field_comparison.mjs`.
