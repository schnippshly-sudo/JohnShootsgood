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

## Profiles and limits

`iw3_mp_usmc_assault.json` is the strict MP profile using the exported native
MP USMC assault skeleton and the Mod Tools multiplayer controller/stabilizer
definitions. Its current native conversion failure is recorded above.
`iw3_mp_usmc_assault_animated.json` is the compiled and runtime-tested
prototype profile using the same skeleton, generic animated GDT type, and
character hitbox-model reference. `iw3_sp_actor_zach.json` is the reverse
destination profile.

The converter retains every source vertex and face and preserves weight values.
Each source weight bone maps by exact semantic name, an explicit profile map,
or (when enabled by the profile) its nearest shared ancestor. Source-only
facial, finger, clothing and tag bones are not inserted into the destination
rig, keeping the primary MP result at the native 51-bone profile count. The
profiles map facial groups to `j_head`, fingers to the corresponding wrist,
and coat bones to `pelvis` before the ancestor fallback. The manifest lists
each reduction and selected mapping. Facial expressions and finger
articulation can therefore be reduced. The one-LOD Zach source remains one
LOD; the tool does not fabricate lower-detail meshes.

The reverse profile uses the same conversion code and can receive all MP source
LODs with repeatable `--lod` arguments. It is not evidence that MP-to-actor
animation, scripted movement, collision or ragdoll behavior works until tested
in the game.

The CLI rejects malformed bone tables, invalid weights, non-topological
hierarchies, unmatched weighted bones, inconsistent LOD skeletons, and invalid
generated exports. The manifest records source/profile hashes so generated
variants can later be invalidated deterministically. Automatic loading-time
conversion and runtime retargeting are not implemented.
