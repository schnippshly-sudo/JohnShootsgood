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
| `followmin`, `followmax` | `_spawner.gsc:1087,1093` | Common campaign spawner scripts assign the actor follow range. The MP actor table has no matching fields; effect on MP campaign actor behavior is unverified. |
| `chainfallback`, `chainnode` | `_spawner.gsc:1276,2452-2453,2540-2542` | Common spawner/chain behavior reads or assigns these fields. MP has no matching actor table entries; chain behavior parity is unverified. |
| `engagemindist`, `engageminfalloffdist`, `engagemaxdist`, `engagemaxfalloffdist` | `sniperescape_code.gsc:237-240,266-269` | Sniper Escape scripts read and adjust engagement distances. MP has separate actor-extension setter/getter routes in C++, but no direct actor script-field table entries under these names; equivalence to the retail script path is unverified. |
| `keepnodeduringscriptedanim` | `scoutsniper.gsc:256` uses camel-case spelling `keepNodeDuringScriptedAnim` | Raw script spelling and SP table spelling differ in case. Do not treat the literal hit as conclusive proof of reachability or exact binding without the compiler's field-name normalization contract. |
| `name` | `ambush.gsc` and shared actor/dialogue scripts read or assign `self.name`; MP spawn code also reads a `name` value into actor metadata | MP has no literal actor-field-table entry. The separate spawn metadata and dynamic entity-field copy paths do not prove the same `self.name` getter/setter contract. |
| `useable` | `airlift.gsc:2785,2811`; `_spawner.gsc:2423-2437`; `sniperescape_code.gsc:2999` | SP registers a byte-backed actor field. MP's actor table has no matching entry. Some script uses may target generic entities, so call-site receiver and runtime reachability need per-map confirmation. |
| `anim_pose` | No literal dotted reference found in the installed retail raw GSC scan | Table difference only; no call-site or gameplay blocker is claimed. |

These are parity candidates, not permission to add fields in this audit. A script-only dynamic field can store a value without connecting that value to MP actor runtime state, so field existence and AI behavior must be assessed separately. The existing human-actor MP extension contains engagement-distance state APIs, but the retail direct-field reads above are not shown to call those APIs.

## MP-only additions

MP actor additions include explicit `isdog`/species access, `activatecrosshair`, `weaponaccuracy`, look-ahead and scripted animation parameters, `maxhealth`, and the aliases listed above. These additions are not automatically unnecessary divergences: several represent MP actor layout or profile-specific runtime behavior. The seven MP-only sentient names include script-owner/enemy tags, attacker metadata, friendly-fire filtering, and melee state. The CoD4 SP sentient table does not declare those names.

## Reproduction

Run `node tools/generate_sp_mp_actor_field_comparison.mjs` from the source tree. The generator parses the literal SP/MP actor and sentient arrays, adds only aliases explicitly found in MP registration code, and writes `sp_mp_actor_field_comparison_2026-11-23.csv`. It intentionally does not grade semantic equivalence or expand T4 dynamic entity fields.
