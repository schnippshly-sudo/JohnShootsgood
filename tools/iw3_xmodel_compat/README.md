# IW3 XModel compatibility converter

This offline converter uses NumPy/SciPy for bind-frame inspection, rewrites
XMODEL_EXPORT v6 bone hierarchy and skin-weight indices to a destination
skeleton profile, and emits a GDT model definition plus zone CSV for the
original Call of Duty 4 Mod Tools converter/linker. It never writes under the
game or Mod Tools installation. Generated intermediate and native cache files
go in a separate build staging project.

The original compiler is part of this design. The profiles choose the GDT model
type, `hitBoxModel`, collision LOD, controller/stabilizer entries, and physics
preset. In the supplied Mod Tools install, `source_data/partclassification_mp.csv`
and the MP controller/stabilizer tables exist, but the retail Zach and MP
assault GDT definitions are not present. The strict `multiplayer body` profile
currently fails the original converter with `no bone controller name specified
for head`. The runtime-tested prototype therefore uses the `animated` profile;
it is not asserted to carry MP `partClassification` data. Its player animation
compatibility comes from the emitted MP skeleton and the runtime's named-bone
controller path. This native metadata gap remains a production blocker.

## Zach to MP prototype

```powershell
$python = 'C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\compat-prototype\.venv\Scripts\python.exe'
& $python tools/iw3_xmodel_compat/convert.py `
  --source Research/CharacterCompatibilityIW3/deployed-sp-actor-zone/iw3_campaign_sp_actor_models/model_export/body_complete_sp_usmc_zach_lod0.xmodel_export `
  --profile tools/iw3_xmodel_compat/profiles/iw3_mp_usmc_assault_animated.json `
  --name body_complete_sp_usmc_zach_as_mp `
  --out Build/JohnShootsgood/unified/mp-only-20261122/compat-prototype/staging
```

The output contains `model_export/<name>_lodN.XMODEL_EXPORT`,
`model_export/<name>.gdt`, `zone_source/iw3_xmodel_compatibility.csv`, and a
machine-readable `<name>.conversion.json`. Copy these into an isolated
Mod-Tools-shaped workspace, run `converter.exe` there to generate native
`raw/xmodel`, `raw/xmodelparts`, and `raw/xmodelsurfs` cache files, then run
`linker_pc.exe -language english iw3_xmodel_compatibility`. The original retail
installation must remain read-only; use a disposable workspace with its own
cache directories and read-only links to source data/required zones.

When rebuilding an existing asset name, pass
`--invalidate-target-cache-root <mod-tools-project>` to `convert.py`. This
removes only target-cache files for that XModel and its LODs before the native
converter runs. Rebuild with the native converter and linker, and reject the
result if the linker log contains an error even when it leaves a fastfile on
disk. Read the emitted fastfile back and compare its vertex bounds with the
conversion manifest; the export manifest alone does not prove the fastfile
contains the converted geometry.

## Profiles and limits

`iw3_mp_usmc_assault.json` is the strict MP profile using the exported native
MP USMC assault skeleton and the Mod Tools multiplayer controller/stabilizer
definitions. Its current native conversion failure is recorded above.
`iw3_mp_usmc_assault_animated.json` is the compiled and runtime-tested
prototype profile using the same skeleton, generic animated GDT type, and
character hitbox-model reference. `iw3_sp_actor_zach.json` is the reverse
destination profile.

The MP animated profile routes SP player-driving weights through the native
controller names from `source_data/multiplayercontrollers.csv`: `j_mainroot`
to `pelvis`, the SP spine drivers to `back_low` and `back_mid`, and `j_neck`/
`j_head` to `neck`/`head`. These controller bones are collocated with their
source bind joints. The December 8 bog_b remap now has a linked fastfile and is
loaded by the unified campaign co-op route; live surface diagnostics confirm
the mapped controller influences. A live bog_b check now shows the campaign
Zach neck/collar connected at both ±85° aim and finite spine/neck/head matrices.
The strict native MP GDT profile still fails on missing controller metadata for
`head`; the runtime-tested profile uses generic `animated` GDT metadata. Exact
matched before/after framing and attachment, hit-location, ragdoll,
weapon-animation, and additional-character checks remain open.

The converter retains every source vertex and face and preserves aggregate
weight for every destination bone after the rig mapping.
Each source weight bone maps by exact semantic name, an explicit profile map,
or (when enabled by the profile) its nearest shared ancestor. Source-only
facial, finger, clothing and tag bones are not inserted into the destination
rig, keeping the primary MP result at the native 51-bone profile count. The
profiles map facial groups to the `head` controller, fingers to the corresponding
wrist, and coat bones to `pelvis` before the ancestor fallback. The manifest lists
each reduction and selected mapping. Facial expressions and finger
articulation can therefore be reduced. The one-LOD Zach source remains one
LOD; the tool does not fabricate lower-detail meshes.

### Separate model attachments

When a source XModel is an attachment rather than a complete character, the
profile may set `attachment_root_bone` to the source model's root bone. The
converter then transforms every vertex from that attachment-local bind frame
into the mapped destination bone's character-root bind frame before replacing
the hierarchy. It records source and converted bounds, rigid and blended
vertex counts, weight sums, and the transform in the conversion manifest.
For example, SP heads rooted at `j_spine4` use
`profiles/iw3_mp_usmc_assault_spine4_attachment.json`. A complete body rooted
at `tag_origin` continues to use the ordinary MP profile and keeps its authored
character-root coordinates.

The reverse profile uses the same conversion code and can receive all MP source
LODs with repeatable `--lod` arguments. It is not evidence that MP-to-actor
animation, scripted movement, collision or ragdoll behavior works until tested
in the game.

### Compiled-export validation

`validate_compiled.py` compares a converted XMODEL_EXPORT with an OAT readback
from the linked fastfile. It checks the destination skeleton and bind frames,
vertex weights and influence limits, required MP controller bones and
attachment tags, model-specific surface semantics, and non-degenerate triangle
geometry. Contracts live under `contracts/`; they state the model family and
semantic surface expectations instead of treating every valid MP model as
identical. The validator allows the measured native compiler precision for
bind transforms and 8-bit skin weights. It does not test animated poses,
attachments in motion, hit locations, collision, ragdolls, or runtime player
assembly.

Keep strict source-to-binary validation as the default. When refreshing an
existing package whose compiler readback already differs from its converted
source, supply `--compiled-baseline <accepted-readback.xmodel_export>` to also
validate a geometry-preserving rebuild. This mode still reports the source to
binary discrepancy, verifies that every emitted vertex has valid mapped
weights, and requires the rebuilt compiled position and triangle multisets to
match the accepted compiled baseline exactly. It labels inherited missing
source vertices explicitly; it does not call them source-roundtrip passes.
Use a baseline captured from the accepted fastfile, not an intermediate export.

The December 8 baseline validated both an authentic MP assault body round-trip
and the compiled Zach remap. Results are preserved outside the source tree in
`Research/CharacterCompatibilityIW3/reproducible-conversion-2026-12-08/`.
Re-run the Zach check after compiling and reading back the support fastfile:

```powershell
$python = 'C:\CODmashup\BuildTools\ReverseEngineering\python-3.12.10-embed-amd64\python.exe'
$repo = 'C:\CODmashup\Sources\JohnShootsgood'
& $python "$repo\tools\iw3_xmodel_compat\validate_compiled.py" `
  --export 'C:\CODmashup\Research\CharacterCompatibilityIW3\reproducible-conversion-2026-12-08\model_export\body_complete_sp_usmc_zach_as_mp_hitbox_lod0.XMODEL_EXPORT' `
  --compiled-export 'C:\CODmashup\Build\JohnShootsgood\generated-campaign\sp-mp-controller-remap-native-test\readback-with-retail\model_export\body_complete_sp_usmc_zach_as_mp_hitbox_lod0.xmodel_export' `
  --profile "$repo\tools\iw3_xmodel_compat\profiles\iw3_mp_usmc_assault_animated.json" `
  --contract "$repo\tools\iw3_xmodel_compat\contracts\iw3_zach_mp_contract.json"
```

The authentic baseline contract is
`contracts/iw3_mp_usmc_assault_roundtrip_contract.json`. Keep it as a compiler
round-trip check; passing it does not establish live player-animation
compatibility.

The CLI rejects malformed bone tables, invalid weights, non-topological
hierarchies, unmatched weighted bones, inconsistent LOD skeletons, and invalid
generated exports. The manifest records source/profile hashes so generated
variants can later be invalidated deterministically. Automatic loading-time
conversion and runtime retargeting are not implemented.
