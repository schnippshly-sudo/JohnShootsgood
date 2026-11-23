# Actor and sentient script-field comparison

This source-level comparison corrects a parser limitation in the broad `sp_mp_surface_classification_2026-11-23.csv` field rows. The earlier extractor did not recognize the MP `aifields` table's `ACTOR_FIELD_OFFSET(...)` initializer form and labeled MP `fields_2` sentient entries as actor entries. Its 141 grade-C field rows are therefore not evidence that all those SP fields are missing. Use `sp_mp_actor_field_comparison_2026-11-23.csv` for actor and sentient table names and registration gates; it still does not prove the handlers have equivalent behavior.

## Exact table comparison

| Receiver | CoD4 SP entries | MP entries and aliases | Literal comparison |
|---|---:|---:|---|
| Actor | 81 | 80 table entries plus 7 explicitly registered aliases | 68 same-name table entries, 1 SP name matched through an MP alias, 12 SP-only table names, and 18 MP-only names/aliases. |
| Sentient | 13 | 19 table entries plus the reserved `team` alias | 12 same-name table entries, 1 SP name matched through the MP alias, no SP-only names, and 7 MP-only names. |

The unified MP target defines `KISAK_T4_ACTOR_RUNTIME`. `GScr_AddFieldsForEntity` registers MP actor and sentient script fields only when the session is T4 co-op or has `MAP_CAPABILITY_HUMAN_ACTORS`. CoD4 campaign maps use the human-actor capability; T4 campaign/Zombies use the T4 profile. These counts are source table declarations, not claims about every map's runtime registrations or dynamic entity script variables.

The MP actor aliases explicitly map `weapon` to `aiweapon`, `damageTaken` to `damagetaken`, `damageLocation` to `damagelocation`, `damageYaw` to `damageyaw`, `damageWeapon` to `damageweapon`, `damageMod` to `damagemod`, and `maxHealth` to `maxhealth`. The MP reserved `team` entity field uses the T4 sentient-team slot. The CSV records these registrations separately from literal table entries.

## CoD4 SP actor-only names

The names below exist in the SP `aifields` table and have no same-name MP actor table entry or explicit MP alias:

| Field | Retail raw GSC evidence | Interpretation |
|---|---|---|
| `followmin`, `followmax` | `_spawner.gsc:1087,1093` | `_spawner.gsc` is in the static script closure of all 21 accepted CoD4 campaign roots. SP stores these in `actor_s::iFollowMin/iFollowMax` (`src/game/actor.h:304-305`); the MP actor struct/runtime has no matching member or actor field entry. The actor follow-range behavior is therefore a strong campaign-wide parity gap; no runtime failure is claimed. |
| `chainfallback`, `chainnode` | `_spawner.gsc:1276,2452-2453,2540-2542` | `_spawner.gsc` is in all 21 campaign closures. SP has `actor_s::chainFallback` (`src/game/actor.h:313`) and a pathnode-backed `chainnode` script field. MP has no `chainfallback` script field; `chainnode` also lacks an MP actor field entry, though MP actors do have claimed-node state. Exact chain behavior parity is unverified. |
| `engagemindist`, `engageminfalloffdist`, `engagemaxdist`, `engagemaxfalloffdist` | `sniperescape_code.gsc:237-240,266-269`; that script is in the `sniperescape` closure | SP stores these four floats in `actor_s` (`src/game/actor.h:348-351`). MP has corresponding values in a sidecar (`src/game_mp/actor_runtime/game_mp/actor_mp.h:52-55`) and script method adapters, but the direct field table names are absent. The Sniper Escape direct read/write path is not shown to access those adapters; field-level parity is unverified. |
| `keepnodeduringscriptedanim` | `scoutsniper.gsc:256` uses camel-case spelling `keepNodeDuringScriptedAnim` | Raw script spelling and SP table spelling differ in case. Do not treat the literal hit as conclusive proof of reachability or exact binding without the compiler's field-name normalization contract. |
| `name` | `ambush.gsc` and shared actor/dialogue scripts read or assign `self.name`; MP spawn code also reads a `name` value into actor metadata | MP has no literal actor-field-table entry. The separate spawn metadata and dynamic entity-field copy paths do not prove the same `self.name` getter/setter contract. |
| `useable` | `airlift.gsc:2785,2811`; `_spawner.gsc:2423-2437`; `sniperescape_code.gsc:2999` | SP registers a byte-backed actor field. MP's actor table has no matching entry. Some script uses may target generic entities, so call-site receiver and runtime reachability need per-map confirmation. |
| `anim_pose` | No literal dotted reference found in the installed retail raw GSC scan | Table difference only; no call-site or gameplay blocker is claimed. |

These are parity candidates, not permission to add fields in this audit. A script-only dynamic field can store a value without connecting that value to MP actor runtime state, so field existence and AI behavior must be assessed separately. The existing human-actor MP extension contains engagement-distance state APIs, but the retail direct-field reads above are not shown to call those APIs.

The closure evidence is from `iw3_campaign_map_script_closures_2026-11-23.json`: `_spawner.gsc` appears in every one of the 21 campaign roots, while `sniperescape_code.gsc` appears only in `sniperescape`. Static inclusion establishes profile exposure, not branch execution or runtime errors.

## MP-only additions

MP actor additions include explicit `isdog`/species access, `activatecrosshair`, `weaponaccuracy`, look-ahead and scripted animation parameters, `maxhealth`, and the aliases listed above. These additions are not automatically unnecessary divergences: several represent MP actor layout or profile-specific runtime behavior. The seven MP-only sentient names include script-owner/enemy tags, attacker metadata, friendly-fire filtering, and melee state. The CoD4 SP sentient table does not declare those names.

## Reproduction

Run `node tools/generate_sp_mp_actor_field_comparison.mjs` from the source tree. The generator parses the literal SP/MP actor and sentient arrays, adds only aliases explicitly found in MP registration code, and writes `sp_mp_actor_field_comparison_2026-11-23.csv`. It intentionally does not grade semantic equivalence or expand T4 dynamic entity fields.
