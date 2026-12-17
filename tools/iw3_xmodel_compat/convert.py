#!/usr/bin/env python
"""Offline IW3 XModel skeleton converter for the original CoD4 asset compiler.

The converter edits XMODEL_EXPORT geometry/weights and generates the GDT entry
that tells the original IW3 linker how to rebuild profile-specific model data.
It never writes into the retail installation. Native classifications, bounds,
and hitbox references are handled by the compiler from the generated GDT and
the selected Mod Tools source_data tables.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from dataclasses import dataclass
from pathlib import Path

import numpy as np
from scipy.spatial.transform import Rotation


class ConversionError(RuntimeError):
    pass


@dataclass
class Bone:
    index: int
    parent: int
    name: str
    transform: list[str]


def sha256(file: Path) -> str:
    h = hashlib.sha256()
    with file.open("rb") as f:
        for block in iter(lambda: f.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def invalidate_target_cache(cache_root: Path, asset_name: str) -> list[str]:
    """Remove stale Mod Tools target-cache entries for one generated XModel."""
    target_cache = cache_root.resolve() / "assettgtcache"
    if not target_cache.is_dir():
        return []

    asset_pattern = re.compile(rf"^{re.escape(asset_name)}(?:_lod\d+)?$", re.IGNORECASE)
    removed: list[str] = []
    for entry in target_cache.rglob("*"):
        if entry.is_file() and asset_pattern.fullmatch(entry.name):
            removed.append(str(entry.relative_to(cache_root.resolve())))
            entry.unlink()
    return sorted(removed)


def numeric3(line: str) -> np.ndarray:
    values = re.findall(r"[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?", line)
    if len(values) < 3:
        raise ConversionError(f"invalid vector line: {line}")
    return np.asarray([float(x) for x in values[:3]], dtype=np.float64)


def parse_xmodel(path: Path) -> tuple[list[str], list[Bone], int, int]:
    lines = path.read_text(encoding="utf-8-sig").splitlines()
    if "VERSION 6" not in [x.strip() for x in lines]:
        raise ConversionError(f"{path} is not an IW3 XMODEL_EXPORT v6 file")
    count_line = next((i for i, x in enumerate(lines) if x.startswith("NUMBONES ")), -1)
    if count_line < 0:
        raise ConversionError(f"{path} has no NUMBONES section")
    count = int(lines[count_line].split()[1])
    declaration = re.compile(r'^BONE\s+(\d+)\s+(-?\d+)\s+"((?:[^"\\]|\\.)*)"$')
    bones_by_index: dict[int, Bone] = {}
    i = count_line + 1
    while i < len(lines) and lines[i].startswith("BONE "):
        m = declaration.match(lines[i])
        if not m:
            raise ConversionError(f"malformed bone declaration at {path}:{i + 1}")
        ix, parent = int(m[1]), int(m[2])
        name = bytes(m[3], "utf-8").decode("unicode_escape")
        bones_by_index[ix] = Bone(ix, parent, name, [])
        i += 1
    if set(bones_by_index) != set(range(count)):
        raise ConversionError(f"{path} bone declaration count does not match NUMBONES {count}")
    if len({b.name.casefold() for b in bones_by_index.values()}) != count:
        raise ConversionError(f"{path} has duplicate bone names")
    for i, line in enumerate(lines):
        m = re.fullmatch(r"BONE\s+(\d+)", line.strip())
        if m and i + 5 < len(lines):
            ix = int(m[1])
            if ix < count and lines[i + 1].startswith("OFFSET "):
                bones_by_index[ix].transform = lines[i:i + 6]
    bones = [bones_by_index[i] for i in range(count)]
    if any(len(b.transform) != 6 for b in bones):
        raise ConversionError(f"{path} has incomplete global bind transforms")
    for b in bones:
        if b.parent >= b.index or b.parent < -1:
            raise ConversionError(f"invalid/non-topological parent index for {b.name}: {b.parent}")
    if sum(b.parent == -1 for b in bones) != 1:
        raise ConversionError(f"{path} must have exactly one root bone")
    vert_i = next((i for i, x in enumerate(lines) if x.startswith("NUMVERTS ")), -1)
    face_i = next((i for i, x in enumerate(lines) if x.startswith("NUMFACES ")), -1)
    if vert_i < 0 or face_i < vert_i:
        raise ConversionError(f"{path} has no valid vertex/face sections")
    expected = int(lines[vert_i].split()[1])
    found = sum(x.startswith("VERT ") for x in lines[vert_i + 1:face_i])
    if found != expected:
        raise ConversionError(f"{path} declares {expected} positions but contains {found}")
    validate_weights(lines, vert_i, face_i, count)
    validate_faces(lines, face_i, expected)
    return lines, bones, vert_i, face_i


def vertex_blocks(lines: list[str], vert_i: int, face_i: int) -> list[list[str]]:
    blocks: list[list[str]] = []
    current: list[str] = []
    for line in lines[vert_i + 1:face_i]:
        if line.startswith("VERT "):
            if current:
                blocks.append(current)
            current = [line]
        elif current:
            current.append(line)
    if current:
        blocks.append(current)
    return blocks


def parse_vertex_records(lines: list[str], vert_i: int, face_i: int, bone_count: int):
    expected = int(lines[vert_i].split()[1])
    blocks = vertex_blocks(lines, vert_i, face_i)
    if len(blocks) != expected:
        raise ConversionError(f"declares {expected} vertices but contains {len(blocks)} vertex blocks")
    records = []
    usage: dict[int, int] = {}
    weight_sums = []
    weight_line = re.compile(r"\s*BONE\s+(\d+)\s+([-+0-9.eE]+)\s*")
    for expected_index, block in enumerate(blocks):
        if not re.fullmatch(rf"VERT\s+{expected_index}", block[0]):
            raise ConversionError(f"vertex block {expected_index} has an invalid or reordered index: {block[0]}")
        offsets = [line for line in block if line.startswith("OFFSET ")]
        bone_headers = [i for i, line in enumerate(block) if line.startswith("BONES ")]
        if len(offsets) != 1 or len(bone_headers) != 1:
            raise ConversionError(f"vertex {expected_index} must have exactly one OFFSET and BONES block")
        offset = numeric3(offsets[0])
        header_index = bone_headers[0]
        influence_count = int(block[header_index].split()[1])
        if influence_count <= 0:
            raise ConversionError(f"vertex {expected_index} has no skinning influences")
        weights = []
        cursor = header_index + 1
        while cursor < len(block) and len(weights) < influence_count:
            if not block[cursor].strip():
                cursor += 1
                continue
            match = weight_line.fullmatch(block[cursor])
            if not match:
                raise ConversionError(f"invalid weight at vertex {expected_index}: {block[cursor]}")
            bone_index, weight = int(match[1]), float(match[2])
            if not 0 <= bone_index < bone_count or not np.isfinite(weight) or weight < 0:
                raise ConversionError(f"invalid bone weight at vertex {expected_index}")
            weights.append((bone_index, weight))
            usage[bone_index] = usage.get(bone_index, 0) + 1
            cursor += 1
        if len(weights) != influence_count:
            raise ConversionError(f"vertex {expected_index} declares {influence_count} influences but contains {len(weights)}")
        if any(line.lstrip().startswith("BONE ") for line in block[cursor:]):
            raise ConversionError(f"vertex {expected_index} contains undeclared extra skinning influences")
        total = sum(weight for _, weight in weights)
        if not np.isfinite(total) or abs(total - 1.0) > 0.002:
            raise ConversionError(f"vertex {expected_index} skin weights sum to {total:.6f}, expected 1.0")
        weight_sums.append(total)
        records.append({"index": expected_index, "offset": offset, "weights": weights})
    return records, usage, weight_sums


def validate_weights(lines: list[str], vert_i: int, face_i: int, bone_count: int) -> dict[int, int]:
    _, usage, _ = parse_vertex_records(lines, vert_i, face_i, bone_count)
    return usage


def validate_faces(lines: list[str], face_i: int, vertex_count: int) -> None:
    face_count = int(lines[face_i].split()[1])
    section = lines[face_i + 1:]
    triangles = [line for line in section if line.startswith("TRI ")]
    references = [line for line in section if line.startswith("VERT ")]
    if len(triangles) != face_count:
        raise ConversionError(f"declares {face_count} faces but contains {len(triangles)} triangle records")
    if len(references) != face_count * 3:
        raise ConversionError(f"contains {len(references)} triangle vertex references for {face_count} faces")
    for line in references:
        fields = line.split()
        if len(fields) != 2 or not 0 <= int(fields[1]) < vertex_count:
            raise ConversionError(f"invalid triangle vertex reference: {line}")


def bone_bind_matrix(bone: Bone) -> np.ndarray:
    matrix = np.eye(4, dtype=np.float64)
    scale = numeric3(bone.transform[2])
    basis = np.column_stack([numeric3(line) for line in bone.transform[3:6]]) @ np.diag(scale)
    matrix[:3, :3] = basis
    matrix[:3, 3] = numeric3(bone.transform[1])
    if not np.isfinite(matrix).all() or abs(np.linalg.det(matrix[:3, :3])) < 1e-8:
        raise ConversionError(f"singular or non-finite bind frame for {bone.name}")
    return matrix


def attachment_rebase(source_bones: list[Bone], target_bones: list[Bone], mapping: dict[int, int], profile: dict):
    attachment_root = profile.get("attachment_root_bone")
    if not attachment_root:
        return None, None
    matches = [bone for bone in source_bones if bone.name.casefold() == str(attachment_root).casefold()]
    if len(matches) != 1:
        raise ConversionError(f"attachment root {attachment_root!r} must name exactly one source bone")
    source_root = matches[0]
    if source_root.parent != -1:
        raise ConversionError(f"attachment root {source_root.name} must be the source model root")
    target_root = target_bones[mapping[source_root.index]]
    source_bind = bone_bind_matrix(source_root)
    target_bind = bone_bind_matrix(target_root)
    transform = target_bind @ np.linalg.inv(source_bind)
    details = {
        "source_model_root": source_root.name,
        "destination_attachment_bone": target_root.name,
        "source_root_bind_matrix": source_bind.tolist(),
        "destination_attachment_bind_matrix": target_bind.tolist(),
        "source_to_character_root_matrix": transform.tolist(),
        "space": "source attachment-local vertex coordinates to destination character-root coordinates",
    }
    return transform, details


def rewrite_vertex_data(lines: list[str], vert_i: int, face_i: int, mapping: dict[int, int], rebase: np.ndarray | None):
    output_section: list[str] = []
    weight_line = re.compile(r"\s*BONE\s+(\d+)\s+([-+0-9.eE]+)\s*")
    for block in vertex_blocks(lines, vert_i, face_i):
        rewritten: list[str] = []
        cursor = 0
        while cursor < len(block):
            line = block[cursor]
            if line.startswith("OFFSET ") and rebase is not None:
                position = numeric3(line)
                converted = rebase[:3, :3] @ position + rebase[:3, 3]
                rewritten.append("OFFSET " + ", ".join(f"{value:.6f}" for value in converted))
                cursor += 1
                continue
            if line.startswith("BONES "):
                count = int(line.split()[1])
                totals: dict[int, float] = {}
                cursor += 1
                consumed = 0
                while cursor < len(block) and consumed < count:
                    if not block[cursor].strip():
                        cursor += 1
                        continue
                    match = weight_line.fullmatch(block[cursor])
                    if not match:
                        raise ConversionError(f"cannot safely remap vertex weight: {block[cursor]}")
                    old_index, weight = int(match[1]), float(match[2])
                    if old_index not in mapping:
                        raise ConversionError(f"weight refers to unmapped source bone index {old_index}")
                    new_index = mapping[old_index]
                    totals[new_index] = totals.get(new_index, 0.0) + weight
                    consumed += 1
                    cursor += 1
                if consumed != count:
                    raise ConversionError(f"vertex declares {count} weights but only {consumed} are present")
                rewritten.append(f"BONES {len(totals)}")
                rewritten.extend(f"BONE {bone_index} {weight:.6f}" for bone_index, weight in totals.items())
                continue
            rewritten.append(line)
            cursor += 1
        output_section.extend(rewritten)
    return lines[:vert_i + 1] + output_section + lines[face_i:]


def geometry_summary(lines: list[str], vert_i: int, face_i: int, bone_count: int):
    vertices, usage, weight_sums = parse_vertex_records(lines, vert_i, face_i, bone_count)
    positions = np.asarray([vertex["offset"] for vertex in vertices], dtype=np.float64)
    influence_counts = [len(vertex["weights"]) for vertex in vertices]
    return {
        "vertex_count": len(vertices),
        "face_count": int(lines[face_i].split()[1]),
        "bounds_min": positions.min(axis=0).tolist(),
        "bounds_max": positions.max(axis=0).tolist(),
        "rigid_vertices": sum(count == 1 for count in influence_counts),
        "blended_vertices": sum(count > 1 for count in influence_counts),
        "max_influences_per_vertex": max(influence_counts, default=0),
        "weighted_bone_count": len(usage),
        "invalid_weighted_bones": 0,
        "weight_sum_range": [min(weight_sums), max(weight_sums)],
    }


def transform_delta(a: Bone, b: Bone) -> tuple[float, float]:
    ta = numeric3(a.transform[1])
    tb = numeric3(b.transform[1])
    translation = float(np.linalg.norm(ta - tb))
    # X, Y and Z lines describe the basis columns in XMODEL_EXPORT.
    ma = np.column_stack([numeric3(x) for x in a.transform[3:6]])
    mb = np.column_stack([numeric3(x) for x in b.transform[3:6]])
    relative = Rotation.from_matrix(ma).inv() * Rotation.from_matrix(mb)
    return translation, float(np.degrees(relative.magnitude()))


def make_mapping(source_bones: list[Bone], target_bones: list[Bone], profile: dict, used: dict[int, int]):
    target_index = {b.name.casefold(): b.index for b in target_bones}
    source_map = {str(k).casefold(): str(v).casefold() for k, v in profile.get("bone_map", {}).items()}
    source_by_ix = {b.index: b for b in source_bones}
    resolved: dict[int, int] = {}
    decisions: dict[str, str] = {}
    for b in source_bones:
        explicit = source_map.get(b.name.casefold())
        if not explicit:
            for rule in profile.get("bone_map_rules", []):
                if re.fullmatch(rule["pattern"], b.name.casefold()):
                    explicit = str(rule["destination"]).casefold()
                    break
        if explicit:
            target_name = explicit
            reason = "explicit reusable profile mapping"
        elif b.name.casefold() in target_index:
            target_name = b.name.casefold()
            reason = "matching semantic name; destination bind frame and hierarchy replace source values"
        else:
            parent = b.parent
            while parent >= 0 and source_by_ix[parent].name.casefold() not in target_index:
                parent = source_by_ix[parent].parent
            if parent < 0:
                if used.get(b.index, 0):
                    raise ConversionError(f"weighted bone {b.name} has no destination mapping or shared ancestor")
                decisions[b.name] = "dropped; unweighted and outside destination profile"
                continue
            target_name = source_by_ix[parent].name.casefold()
            if not profile.get("allow_parent_fallback", False) and used.get(b.index, 0):
                raise ConversionError(f"weighted bone {b.name} needs an explicit profile mapping (candidate ancestor: {target_name})")
            reason = f"inherited mapping from nearest shared ancestor {source_by_ix[parent].name}"
        if target_name not in target_index:
            raise ConversionError(f"bone mapping {b.name} -> {target_name} names no destination bone")
        resolved[b.index] = target_index[target_name]
        decisions[b.name] = f"{target_bones[target_index[target_name]].name}; {reason}"
    missing_usage = sorted(ix for ix in used if ix not in resolved)
    if missing_usage:
        raise ConversionError("weighted source bones were not mapped: " + ", ".join(source_by_ix[i].name for i in missing_usage))
    return resolved, decisions


def build_lod(source: Path, target_bones: list[Bone], mapping: dict[int, int], material_prefix_map: dict[str, str],
              out_file: Path, profile: dict):
    lines, src_bones, vert_i, face_i = parse_xmodel(source)
    if len(mapping) != len(src_bones):
        raise ConversionError(f"bone mapping/source skeleton mismatch for {source}")
    if any(ix >= len(target_bones) for ix in mapping.values()):
        raise ConversionError("weight remap index exceeds destination skeleton")
    source_geometry = geometry_summary(lines, vert_i, face_i, len(src_bones))
    vertex_rebase, rebase_details = attachment_rebase(src_bones, target_bones, mapping, profile)
    num_bones_i = next(i for i, x in enumerate(lines) if x.startswith("NUMBONES "))
    table_end = num_bones_i + 1
    while table_end < len(lines) and lines[table_end].startswith("BONE "):
        table_end += 1
    table = [f"NUMBONES {len(target_bones)}"] + [
        f'BONE {b.index} {b.parent} "{b.name.replace(chr(92), chr(92)*2).replace(chr(34), chr(92)+chr(34))}"'
        for b in target_bones
    ]
    lines[num_bones_i:table_end] = table
    vert_i = next(i for i, x in enumerate(lines) if x.startswith("NUMVERTS "))
    face_i = next(i for i, x in enumerate(lines) if x.startswith("NUMFACES "))
    transform_i = next((i for i, x in enumerate(lines) if x.strip() == "BONE 0"), -1)
    if transform_i < 0 or transform_i >= vert_i:
        raise ConversionError(f"cannot locate bind-transform section in {source}")
    transforms = []
    for b in target_bones:
        transforms.extend([f"BONE {b.index}", *b.transform[1:], ""])
    lines[transform_i:vert_i] = transforms
    vert_i = next(i for i, x in enumerate(lines) if x.startswith("NUMVERTS "))
    face_i = next(i for i, x in enumerate(lines) if x.startswith("NUMFACES "))
    lines = rewrite_vertex_data(lines, vert_i, face_i, mapping, vertex_rebase)
    material_line = re.compile(r'^(MATERIAL\s+\d+\s+")([^"]+)(".*)$')
    for i, line in enumerate(lines):
        match = material_line.match(line)
        if not match:
            continue
        name = match[2]
        for prefix, replacement in material_prefix_map.items():
            if name.startswith(prefix):
                name = replacement + name[len(prefix):]
                break
        lines[i] = f"{match[1]}{name}{match[3]}"
    out_file.parent.mkdir(parents=True, exist_ok=True)
    out_file.write_text("\n".join(lines) + "\n", encoding="utf-8")
    # Parse the generated file again; malformed outputs never receive a success manifest.
    output_lines, output_bones, output_vert_i, output_face_i = parse_xmodel(out_file)
    output_geometry = geometry_summary(output_lines, output_vert_i, output_face_i, len(output_bones))
    return {
        "source": source_geometry,
        "converted": output_geometry,
        "attachment_rebase": rebase_details,
    }


def q(value: str) -> str:
    escaped = value.replace("\\", "\\\\").replace('"', '\\"')
    escaped = escaped.replace("\r\n", "\n").replace("\n", "\\r\\n")
    return '"' + escaped + '"'


def gdt_entry(name: str, lods: list[tuple[str, float]], profile: dict) -> str:
    fields = {
        "type": profile["gdt_type"],
        "filename": lods[0][0],
        "highLodDist": str(lods[0][1]),
        "forceMediumLodRigid": "0", "mediumLod": "", "mediumLodDist": "0",
        "forceLowLodRigid": "0", "lowLod": "", "lowLodDist": "0",
        "forceLowestLodRigid": "0", "lowestLod": "", "lowestLodDist": "0",
        "groundLit": "0", "noRadialNormals": "0", "radialOriginX": "0", "radialOriginY": "0", "radialOriginZ": "0",
        "allowHidingAllParts": "0", "collisionLOD": profile.get("collision_lod", "None"),
        "hitBoxModel": profile.get("hit_box_model", "base_character\\multiPlayer_HitBoxModelChar.XMODEL_EXPORT"),
        "skinOverride": "", "boneControllers": "\n".join(profile.get("bone_controllers", [])),
        "boneStabilizers": "\n".join(profile.get("bone_stabilizers", [])), "physicsPreset": profile.get("physics_preset", ""),
    }
    if len(lods) > 1:
        for key, (filename, dist) in zip(("mediumLod", "lowLod", "lowestLod"), lods[1:4]):
            fields[key] = filename
            fields[key + "Dist"] = str(dist)
    lines = [f'\t"{name}" ( "xmodel.gdf" )', "\t{"]
    lines.extend(f"\t\t{q(k)} {q(v)}" for k, v in fields.items())
    lines.extend(["\t}"])
    return "\n".join(lines)


def convert(args):
    profile_file = args.profile.resolve()
    profile = json.loads(profile_file.read_text(encoding="utf-8"))
    target_file = (profile_file.parent / profile["target_skeleton_export"]).resolve()
    target_lines, target_bones, _, _ = parse_xmodel(target_file)
    canonical_path = profile.get("canonical_bone_names_export")
    if canonical_path:
        canonical_file = Path(canonical_path)
        if not canonical_file.is_absolute():
            canonical_file = (profile_file.parent / canonical_file).resolve()
        _, canonical_bones, _, _ = parse_xmodel(canonical_file)
        canonical_names = {b.name.casefold(): b.name for b in canonical_bones}
        for bone in target_bones:
            bone.name = canonical_names.get(bone.name.casefold(), bone.name)
    if not profile.get("destination_family") or profile["destination_family"] not in ("iw3_mp_player", "iw3_sp_actor"):
        raise ConversionError("destination_family must be iw3_mp_player or iw3_sp_actor")
    target_by_name = {b.name.casefold(): b for b in target_bones}
    if len(target_by_name) != len(target_bones):
        raise ConversionError("destination skeleton has duplicate case-insensitive bone names")
    source_files = [args.source.resolve(), *(p.resolve() for p in args.lod)]
    source_first = parse_xmodel(source_files[0])
    used = validate_weights(source_first[0], source_first[2], source_first[3], len(source_first[1]))
    mapping, decisions = make_mapping(source_first[1], target_bones, profile, used)
    for f in source_files[1:]:
        _, bones, _, _ = parse_xmodel(f)
        if [(b.name.casefold(), b.parent) for b in bones] != [(b.name.casefold(), b.parent) for b in source_first[1]]:
            raise ConversionError(f"LOD {f} does not share the primary source skeleton; multi-rig LOD assembly is unsupported")

    name = args.name
    if not re.fullmatch(r"[A-Za-z0-9_]+", name):
        raise ConversionError("--name accepts only letters, digits, and underscores")
    out = args.out.resolve()
    model_export_dir = out / "model_export"
    model_export_dir.mkdir(parents=True, exist_ok=True)
    lod_dists = profile.get("lod_distances", [300, 500, 1200, 1000000])
    material_prefix_map = {str(k): str(v) for k, v in profile.get("material_path_prefix_map", {}).items()}
    lod_files = []
    geometry_lods = []
    for lod_no, source in enumerate(source_files):
        filename = f"{name}_lod{lod_no}.XMODEL_EXPORT"
        geometry = build_lod(source, target_bones, mapping, material_prefix_map, model_export_dir / filename, profile)
        geometry["lod"] = lod_no
        geometry_lods.append(geometry)
        dist = float(lod_dists[min(lod_no, len(lod_dists) - 1)]) if lod_dists else 1000000.0
        lod_files.append((filename, dist))
    gdt_path = model_export_dir / f"{name}.gdt"
    gdt_path.write_text("{\n" + gdt_entry(name, lod_files, profile) + "\n}\n", encoding="utf-8")
    zone_source = out / "zone_source"
    zone_source.mkdir(parents=True, exist_ok=True)
    zone_name = profile.get("zone_name", "iw3_xmodel_compatibility")
    (zone_source / f"{zone_name}.csv").write_text(f"xmodel,{name}\n", encoding="ascii")

    src_by_name = {b.name.casefold(): b for b in source_first[1]}
    shared = sorted(set(src_by_name) & set(target_by_name))
    delta_rows = []
    for bone in shared:
        distance, angle = transform_delta(src_by_name[bone], target_by_name[bone])
        delta_rows.append({"bone": bone, "global_bind_translation_delta": distance, "global_bind_rotation_delta_degrees": angle,
                           "hierarchy_changed": src_by_name[bone].parent != target_by_name[bone].parent})
    manifest = {
        "tool": "iw3-xmodel-compat", "version": "0.4.0", "asset_name": name,
        "destination_family": profile["destination_family"], "profile": str(profile_file), "profile_sha256": sha256(profile_file),
        "source_lods": [{"path": str(p), "sha256": sha256(p), "bones": len(parse_xmodel(p)[1])} for p in source_files],
        "destination_skeleton": str(target_file), "destination_skeleton_sha256": sha256(target_file),
        "source_bone_count": len(source_first[1]), "destination_bone_count": len(target_bones),
        "converted_bone_count": len(target_bones), "source_weighted_bone_count": len(used),
        "source_to_destination_weight_map": decisions,
        "attachment_root_bone": profile.get("attachment_root_bone"),
        "geometry_lods": geometry_lods,
        "source_only_bones_dropped": [b.name for b in source_first[1] if b.name.casefold() not in target_by_name],
        "destination_only_bones_added": [b.name for b in target_bones if b.name.casefold() not in src_by_name],
        "shared_bind_frame_comparison": delta_rows,
        "weight_behavior": "source weights retained; only source bone indices are remapped; unmapped weighted bones are rejected",
        "material_path_prefix_map": material_prefix_map,
        "gdt_type": profile["gdt_type"],
        "native_metadata_rebuild": {
            "partClassification": ("MP table requested through GDT type; not independently dumped" if profile["gdt_type"] == "multiplayer body"
                                   else "animated GDT type selects the generic IW3 classification path; the output is not asserted MP-classified"),
            "boneInfo": "native converter generated a model cache from converted geometry; exact XBoneInfo values were not independently dumped",
            "collisionLOD": profile.get("collision_lod", "None"),
            "hitBoxModel": profile.get("hit_box_model", "base_character\\multiPlayer_HitBoxModelChar.XMODEL_EXPORT"),
            "boneControllers": profile.get("bone_controllers", []),
            "boneStabilizers": profile.get("bone_stabilizers", []),
            "physicsPreset": profile.get("physics_preset", ""),
        },
        "compile_required": True,
        "compiled_fastfile": None,
        "limitations": [
            "A successful XMODEL_EXPORT write is an intermediate result; use the original CoD4 Linker and validate the emitted fastfile before runtime use.",
            "Source-only facial/finger bones without a destination counterpart map to their nearest shared ancestor unless overridden; their articulation is reduced.",
            "The converter preserves source LOD geometry and weight values but does not synthesize additional detail LODs.",
            "DObj assembly bone limit and live player/actor animation behavior must be checked in the game runtime.",
        ],
    }
    manifest_path = out / f"{name}.conversion.json"
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return manifest_path, manifest


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, type=Path, help="primary source XMODEL_EXPORT v6 LOD")
    parser.add_argument("--lod", action="append", type=Path, default=[], help="additional source LOD (repeatable, same skeleton required)")
    parser.add_argument("--profile", required=True, type=Path, help="destination skeleton and native compiler metadata profile JSON")
    parser.add_argument("--name", required=True, help="new generated asset name")
    parser.add_argument("--out", required=True, type=Path, help="generated Mod Tools staging project directory")
    parser.add_argument("--invalidate-target-cache-root", type=Path,
                        help="Mod Tools project root; clear cached xmodel/xmodelparts/xmodelsurfs entries matching --name after export")
    args = parser.parse_args()
    try:
        manifest_path, manifest = convert(args)
        if args.invalidate_target_cache_root:
            manifest["target_cache_invalidation"] = {
                "root": str(args.invalidate_target_cache_root.resolve()),
                "removed_entries": invalidate_target_cache(args.invalidate_target_cache_root, manifest["asset_name"]),
            }
            manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    except (OSError, ValueError, KeyError, IndexError, ConversionError) as exc:
        print(f"conversion failed: {exc}", file=sys.stderr)
        return 2
    print(json.dumps({"manifest": str(manifest_path), "name": manifest["asset_name"],
                      "source_bones": manifest["source_bone_count"],
                      "destination_bones": manifest["destination_bone_count"],
                      "converted_lods": len(manifest["source_lods"]), "compile_required": True,
                      "target_cache_invalidation": manifest.get("target_cache_invalidation")}, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
