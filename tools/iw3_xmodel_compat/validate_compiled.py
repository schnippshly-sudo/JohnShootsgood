#!/usr/bin/env python
"""Validate a compiled IW3 XModel readback against its converted export.

This checks static skeleton, attachment-tag, bind-frame, weight, and geometry
consistency. It does not claim animated, ragdoll, hit-location, or in-game
compatibility; those still require the live pose acceptance procedure.
"""

from __future__ import annotations

import argparse
import collections
import json
import sys
from pathlib import Path

import numpy as np
from scipy.spatial import cKDTree

sys.path.insert(0, str(Path(__file__).resolve().parent))
import convert


def fail(message: str) -> None:
    raise convert.ConversionError(message)


def read_export(path: Path):
    lines, bones, vert_i, face_i = convert.parse_xmodel(path)
    records, usage, sums = convert.parse_vertex_records(lines, vert_i, face_i, len(bones))
    convert.validate_faces(lines, face_i, len(records))
    faces: list[tuple[int, tuple[int, int, int]]] = []
    surface = None
    pending: list[int] = []
    for line in lines[face_i + 1 :]:
        if line.startswith("TRI "):
            if pending and len(pending) != 3:
                fail(f"{path}: triangle has {len(pending)} vertex references")
            surface = int(line.split()[1])
            pending = []
            faces.append((surface, (0, 0, 0)))
        elif line.startswith("VERT ") and surface is not None:
            pending.append(int(line.split()[1]))
            if len(pending) == 3:
                faces[-1] = (surface, tuple(pending))
                pending = []
    if pending:
        fail(f"{path}: final triangle has fewer than three vertex references")
    if any(len(indices) != 3 for _, indices in faces):
        fail(f"{path}: at least one triangle has no complete index triple")
    return lines, bones, records, usage, sums, faces


def bone_parent_names(bones) -> dict[str, str | None]:
    return {
        bone.name.casefold(): (bones[bone.parent].name.casefold() if bone.parent >= 0 else None)
        for bone in bones
    }


def bone_transforms(bones) -> dict[str, np.ndarray]:
    return {bone.name.casefold(): convert.bone_bind_matrix(bone) for bone in bones}


def position_signature(record) -> tuple[float, float, float]:
    return tuple(round(float(value), 6) for value in record["offset"])


def weight_signature(record, bones) -> dict[str, float]:
    return {
        bones[index].name.casefold(): float(weight)
        for index, weight in record["weights"]
    }


def compare_compiled_weights(export_records, export_bones, compiled_records, compiled_bones,
                             tolerance: float, position_tolerance: float):
    source_positions = np.asarray([record["offset"] for record in export_records], dtype=np.float64)
    compiled_positions = np.asarray([record["offset"] for record in compiled_records], dtype=np.float64)
    source_tree = cKDTree(source_positions)
    compiled_tree = cKDTree(compiled_positions)
    source_to_compiled_delta, _ = compiled_tree.query(source_positions, k=1)
    compiled_to_source_delta, compiled_to_source = source_tree.query(compiled_positions, k=1)
    max_position_delta = float(max(source_to_compiled_delta.max(), compiled_to_source_delta.max()))
    if max_position_delta > position_tolerance:
        fail(
            f"compiled vertex position delta {max_position_delta:.8f} exceeds "
            f"tolerance {position_tolerance:.8f}"
        )

    def coordinate_key(position):
        return tuple(round(float(value), 8) for value in position)

    source_by_position: dict[tuple[float, float, float], list[dict[str, float]]] = collections.defaultdict(list)
    compiled_by_position: dict[tuple[float, float, float], list[dict[str, float]]] = collections.defaultdict(list)
    source_keys = [coordinate_key(position) for position in source_positions]
    for index, record in enumerate(export_records):
        source_by_position[source_keys[index]].append(weight_signature(record, export_bones))
    for index, record in enumerate(compiled_records):
        source_key = source_keys[int(compiled_to_source[index])]
        compiled_by_position[source_key].append(weight_signature(record, compiled_bones))

    def best_weight_delta(source_weights, candidates):
        deltas = []
        for candidate in candidates:
            if source_weights.keys() == candidate.keys():
                deltas.append(max(abs(source_weights[name] - candidate[name]) for name in source_weights))
        return min(deltas) if deltas else None

    max_delta = 0.0
    compared = 0
    for position, source_group in source_by_position.items():
        compiled_group = compiled_by_position.get(position, [])
        if not compiled_group:
            fail(f"compiled model is missing the converted vertex position {position}")
        for source_weights in source_group:
            delta = best_weight_delta(source_weights, compiled_group)
            if delta is None:
                fail(f"compiled influence bones differ at vertex position {position}")
            if delta > tolerance:
                fail(f"compiled weight quantization {delta:.6f} exceeds tolerance {tolerance:.6f}")
            max_delta = max(max_delta, delta)
            compared += 1
    for position, compiled_group in compiled_by_position.items():
        source_group = source_by_position.get(position, [])
        for compiled_weights in compiled_group:
            delta = best_weight_delta(compiled_weights, source_group)
            if delta is None:
                fail(f"compiled model added skin influences at vertex position {position}")
            if delta > tolerance:
                fail(f"compiled weight quantization {delta:.6f} exceeds tolerance {tolerance:.6f}")
            max_delta = max(max_delta, delta)

    max_influences = max(len(record["weights"]) for record in compiled_records)
    return {
        "vertices_compared": compared,
        "max_weight_delta": max_delta,
        "max_position_delta": max_position_delta,
        "position_tolerance": position_tolerance,
        "max_influences": max_influences,
    }


def canonical_triangle_positions(faces, records) -> collections.Counter:
    return collections.Counter(
        tuple(sorted(position_signature(records[index]) for index in indices))
        for _, indices in faces
        if len(set(indices)) > 1
    )


def compare_compiled_geometry(export_faces, export_records, compiled_faces, compiled_records,
                              position_tolerance: float) -> dict:
    source_positions = np.asarray([record["offset"] for record in export_records], dtype=np.float64)
    compiled_positions = np.asarray([record["offset"] for record in compiled_records], dtype=np.float64)
    compiled_tree = cKDTree(compiled_positions)
    deltas, nearest_compiled = compiled_tree.query(source_positions, k=1)
    if float(deltas.max()) > position_tolerance:
        fail(
            f"compiled geometry position delta {float(deltas.max()):.8f} exceeds "
            f"tolerance {position_tolerance:.8f}"
        )

    def coordinate_key(position):
        return tuple(round(float(value), 8) for value in position)

    compiled_keys = [coordinate_key(position) for position in compiled_positions]
    source_keys = [compiled_keys[int(index)] for index in nearest_compiled]

    def signatures(faces, positions, keys):
        result = collections.Counter()
        ignored_zero_area = 0
        for _, indices in faces:
            points = positions[list(indices)]
            area_twice = float(np.linalg.norm(np.cross(points[1] - points[0], points[2] - points[0])))
            if area_twice <= 1e-12:
                ignored_zero_area += 1
                continue
            result[tuple(sorted(keys[index] for index in indices))] += 1
        return result, ignored_zero_area

    source_signatures, source_zero_area = signatures(export_faces, source_positions, source_keys)
    compiled_signatures, compiled_zero_area = signatures(compiled_faces, compiled_positions, compiled_keys)
    if source_signatures != compiled_signatures:
        missing = sum((source_signatures - compiled_signatures).values())
        added = sum((compiled_signatures - source_signatures).values())
        fail(f"compiled non-degenerate triangle geometry differs: missing={missing}, added={added}")
    return {
        "non_degenerate_triangles": sum(source_signatures.values()),
        "converted_zero_area_triangles": source_zero_area,
        "compiled_zero_area_triangles": compiled_zero_area,
        "max_position_delta": float(deltas.max()),
        "position_tolerance": position_tolerance,
    }


def compare_compiled_geometry_baseline(export_records, export_faces, compiled_records, compiled_faces,
                                       baseline_records, baseline_faces, position_tolerance: float) -> dict:
    """Require a rebuilt model to preserve its known compiled geometry exactly.

    Some legacy XModels already lose a small set of vertices when the native
    compiler serializes them. This mode keeps that source-to-binary delta
    visible while requiring the new package to reproduce the accepted binary
    geometry, including those existing omissions.
    """
    def position_multiset(records):
        return collections.Counter(position_signature(record) for record in records)

    def triangle_multiset(faces, records):
        return collections.Counter(
            tuple(sorted(position_signature(records[index]) for index in indices))
            for _, indices in faces
        )

    current_positions = position_multiset(compiled_records)
    baseline_positions = position_multiset(baseline_records)
    current_triangles = triangle_multiset(compiled_faces, compiled_records)
    baseline_triangles = triangle_multiset(baseline_faces, baseline_records)
    position_missing = sum((baseline_positions - current_positions).values())
    position_added = sum((current_positions - baseline_positions).values())
    triangle_missing = sum((baseline_triangles - current_triangles).values())
    triangle_added = sum((current_triangles - baseline_triangles).values())
    if position_missing or position_added or triangle_missing or triangle_added:
        fail(
            "compiled geometry differs from the accepted baseline: "
            f"vertices missing={position_missing}, added={position_added}; "
            f"triangles missing={triangle_missing}, added={triangle_added}"
        )

    source_positions = np.asarray([record["offset"] for record in export_records], dtype=np.float64)
    compiled_positions = np.asarray([record["offset"] for record in compiled_records], dtype=np.float64)
    source_to_compiled = cKDTree(compiled_positions).query(source_positions, k=1)[0]
    compiled_to_source = cKDTree(source_positions).query(compiled_positions, k=1)[0]
    unpaired_source = int(np.count_nonzero(source_to_compiled > position_tolerance))
    added_compiled = int(np.count_nonzero(compiled_to_source > position_tolerance))
    if added_compiled:
        fail(f"compiled model has {added_compiled} vertices outside the converted export")
    return {
        "status": "pass against accepted compiled baseline",
        "baseline_vertices": len(baseline_records),
        "compiled_vertices": len(compiled_records),
        "baseline_triangles": len(baseline_faces),
        "compiled_triangles": len(compiled_faces),
        "vertex_position_multiset_delta": {"missing": position_missing, "added": position_added},
        "triangle_position_multiset_delta": {"missing": triangle_missing, "added": triangle_added},
        "source_vertices_already_absent_from_baseline_binary": unpaired_source,
        "compiled_vertices_added_vs_source": added_compiled,
        "position_tolerance": position_tolerance,
    }


def compare_compiled_weights_to_export(export_records, export_bones, compiled_records, compiled_bones,
                                        tolerance: float, position_tolerance: float) -> dict:
    """Validate every emitted binary vertex; report source vertices absent in the compiler baseline."""
    source_positions = np.asarray([record["offset"] for record in export_records], dtype=np.float64)
    compiled_positions = np.asarray([record["offset"] for record in compiled_records], dtype=np.float64)
    source_tree = cKDTree(source_positions)
    distances, nearest_source = source_tree.query(compiled_positions, k=1)
    if float(distances.max()) > position_tolerance:
        fail(f"compiled vertex is {float(distances.max()):.8f} from converted geometry")

    source_groups: dict[tuple[float, float, float], list[dict[str, float]]] = collections.defaultdict(list)
    for record in export_records:
        source_groups[tuple(round(float(value), 8) for value in record["offset"])].append(
            weight_signature(record, export_bones)
        )

    max_delta = 0.0
    for index, record in enumerate(compiled_records):
        position = tuple(round(float(value), 8) for value in source_positions[int(nearest_source[index])])
        candidates = source_groups.get(position, [])
        observed = weight_signature(record, compiled_bones)
        deltas = [
            max(abs(observed[name] - expected[name]) for name in observed)
            for expected in candidates
            if observed.keys() == expected.keys()
        ]
        if not deltas:
            fail(f"compiled influence bones differ at emitted vertex position {position}")
        delta = min(deltas)
        if delta > tolerance:
            fail(f"compiled weight quantization {delta:.6f} exceeds tolerance {tolerance:.6f}")
        max_delta = max(max_delta, delta)

    return {
        "emitted_vertices_compared": len(compiled_records),
        "source_vertices": len(export_records),
        "max_weight_delta": max_delta,
        "max_position_delta": float(distances.max()),
        "compiled_weight_tolerance": tolerance,
        "position_tolerance": position_tolerance,
    }


def degenerate_face_count(faces) -> int:
    return sum(1 for _, indices in faces if len(set(indices)) == 1)


def surface_influences(faces, records, bones) -> dict[int, set[str]]:
    result: dict[int, set[str]] = collections.defaultdict(set)
    for surface, indices in faces:
        for vertex_index in indices:
            result[surface].update(
                bones[bone_index].name.casefold()
                for bone_index, weight in records[vertex_index]["weights"]
                if weight > 0.0
            )
    return result


def validate_contract(export_bones, compiled_bones, compiled_records, compiled_faces, contract: dict) -> dict:
    names = {bone.name.casefold() for bone in export_bones}
    required_controllers = [str(name).casefold() for name in contract.get("required_controller_bones", [])]
    missing_controllers = sorted(set(required_controllers) - names)
    if missing_controllers:
        fail(f"converted model is missing required controller bones: {', '.join(missing_controllers)}")
    root_name = str(contract.get("required_root_bone", "")).casefold()
    roots = [bone.name.casefold() for bone in export_bones if bone.parent == -1]
    if root_name and roots != [root_name]:
        fail(f"expected root {root_name!r}, found {roots}")

    parent_map = bone_parent_names(export_bones)
    for child, expected_parent in contract.get("required_parent_relations", {}).items():
        child_key, parent_key = child.casefold(), expected_parent.casefold()
        if child_key not in parent_map or parent_map[child_key] != parent_key:
            fail(f"required hierarchy edge {child!r} -> {expected_parent!r} is absent")

    attachment_tags = {str(name).casefold() for name in contract.get("required_attachment_tags", [])}
    missing_tags = sorted(attachment_tags - names)
    if missing_tags:
        fail(f"model is missing required attachment tags: {', '.join(missing_tags)}")

    influence_limit = int(contract.get("max_influences_per_vertex", 4))
    observed_limit = max(len(record["weights"]) for record in compiled_records)
    if observed_limit > influence_limit:
        fail(f"compiled model uses {observed_limit} influences, above supported limit {influence_limit}")

    compiled_surface_weights = surface_influences(compiled_faces, compiled_records, compiled_bones)
    surface_contract = {}
    for label, spec in contract.get("semantic_surfaces", {}).items():
        surface_id = int(spec["index"])
        required = {str(name).casefold() for name in spec.get("required_influences", [])}
        observed = compiled_surface_weights.get(surface_id, set())
        absent = sorted(required - observed)
        if absent:
            fail(f"compiled {label} surface {surface_id} lacks influences: {', '.join(absent)}")
        surface_contract[label] = {
            "surface": surface_id,
            "required_influences": sorted(required),
            "observed_influences": sorted(observed),
        }
    return {"required_controller_bones": required_controllers, "attachment_tags": sorted(attachment_tags),
            "surface_semantics": surface_contract, "max_influences": observed_limit}


def validate(export_path: Path, compiled_path: Path, profile_path: Path, contract_path: Path,
             compiled_baseline_path: Path | None = None) -> dict:
    profile = json.loads(profile_path.read_text(encoding="utf-8"))
    contract = json.loads(contract_path.read_text(encoding="utf-8"))
    target_path = (profile_path.parent / profile["target_skeleton_export"]).resolve()
    if not target_path.is_file():
        fail(f"profile target skeleton does not exist: {target_path}")

    _, target_bones, _, _, _, _ = read_export(target_path)
    _, export_bones, export_records, _, export_sums, export_faces = read_export(export_path)
    _, compiled_bones, compiled_records, _, compiled_sums, compiled_faces = read_export(compiled_path)
    baseline_records = baseline_faces = None
    if compiled_baseline_path is not None:
        _, baseline_bones, baseline_records, _, _, baseline_faces = read_export(compiled_baseline_path)
        if ([bone.name.casefold() for bone in baseline_bones] != [bone.name.casefold() for bone in compiled_bones]
                or [bone.parent for bone in baseline_bones] != [bone.parent for bone in compiled_bones]):
            fail("compiled baseline skeleton names/order or parent indices differ from current compiled model")

    for label, bones in (("converted export", export_bones), ("compiled readback", compiled_bones)):
        if len(bones) != len(target_bones):
            fail(f"{label} has {len(bones)} bones, target contract has {len(target_bones)}")
        if [bone.name.casefold() for bone in bones] != [bone.name.casefold() for bone in target_bones]:
            fail(f"{label} bone names/order differ from the target skeleton")
        if [bone.parent for bone in bones] != [bone.parent for bone in target_bones]:
            fail(f"{label} parent indices differ from the target skeleton")

    target_transforms, export_transforms, compiled_transforms = map(
        bone_transforms, (target_bones, export_bones, compiled_bones)
    )
    bind_delta = 0.0
    bind_tolerance = float(contract.get("bind_transform_tolerance", 1e-4))
    for name in target_transforms:
        expected = target_transforms[name]
        export_delta = float(np.max(np.abs(expected - export_transforms[name])))
        compiled_delta = float(np.max(np.abs(expected - compiled_transforms[name])))
        bind_delta = max(bind_delta, export_delta, compiled_delta)
        if export_delta > bind_tolerance or compiled_delta > bind_tolerance:
            fail(f"bind transform mismatch for {name}: export={export_delta:.6f}, compiled={compiled_delta:.6f}")

    weight_tolerance = float(contract.get("compiled_weight_tolerance", 1.0 / 255.0 + 1e-5))
    position_tolerance = float(contract.get("compiled_position_tolerance", 1e-5))
    if compiled_baseline_path is None:
        weight_metrics = compare_compiled_weights(
            export_records, export_bones, compiled_records, compiled_bones,
            weight_tolerance, position_tolerance,
        )
        geometry_metrics = compare_compiled_geometry(
            export_faces, export_records, compiled_faces, compiled_records, position_tolerance,
        )
        geometry_metrics["source_to_binary_status"] = "strict source comparison passed"
    else:
        weight_metrics = compare_compiled_weights_to_export(
            export_records, export_bones, compiled_records, compiled_bones,
            weight_tolerance, position_tolerance,
        )
        geometry_metrics = compare_compiled_geometry_baseline(
            export_records, export_faces, compiled_records, compiled_faces,
            baseline_records, baseline_faces, position_tolerance,
        )
        try:
            source_geometry_metrics = compare_compiled_geometry(
                export_faces, export_records, compiled_faces, compiled_records, position_tolerance,
            )
            geometry_metrics["source_to_binary_status"] = "strict source comparison passed"
            geometry_metrics["source_to_binary_metrics"] = source_geometry_metrics
        except convert.ConversionError as exc:
            geometry_metrics["source_to_binary_status"] = "pre-existing compiler/readback delta reproduced from baseline"
            geometry_metrics["source_to_binary_detail"] = str(exc)

    contract_metrics = validate_contract(export_bones, compiled_bones, compiled_records, compiled_faces, contract)
    compiled_surface_count = len({surface for surface, _ in compiled_faces})
    return {
        "status": "pass",
        "animated_compatibility": "not evaluated by this static validator",
        "target_skeleton": str(target_path),
        "converted_export": str(export_path.resolve()),
        "compiled_readback": str(compiled_path.resolve()),
        "compiled_geometry_baseline": str(compiled_baseline_path.resolve()) if compiled_baseline_path else None,
        "source_bones": len(export_bones),
        "vertices": len(export_records),
        "converted_faces": len(export_faces),
        "compiled_faces": len(compiled_faces),
        "converted_degenerate_faces": degenerate_face_count(export_faces),
        "compiled_degenerate_faces": degenerate_face_count(compiled_faces),
        "compiled_surface_count": compiled_surface_count,
        "max_bind_transform_delta": bind_delta,
        "weight_validation": weight_metrics,
        "geometry_validation": geometry_metrics,
        "contract_validation": contract_metrics,
        "weight_sums": {
            "converted_max_delta_from_one": max(abs(value - 1.0) for value in export_sums),
            "compiled_max_delta_from_one": max(abs(value - 1.0) for value in compiled_sums),
        },
        "face_comparison": "non-degenerate triangles match after nearest-vertex mapping within the declared native-compiler tolerance",
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--export", required=True, type=Path, help="converted XMODEL_EXPORT")
    parser.add_argument("--compiled-export", required=True, type=Path, help="OAT XMODEL_EXPORT read back from the linked fastfile")
    parser.add_argument("--profile", required=True, type=Path, help="destination skeleton conversion profile")
    parser.add_argument("--contract", required=True, type=Path, help="model-specific compatibility contract JSON")
    parser.add_argument("--compiled-baseline", type=Path,
                        help="optional accepted compiled XMODEL_EXPORT used to verify geometry-preserving rebuilds")
    args = parser.parse_args()
    try:
        result = validate(args.export, args.compiled_export, args.profile, args.contract, args.compiled_baseline)
    except (convert.ConversionError, OSError, KeyError, ValueError, json.JSONDecodeError) as exc:
        print(json.dumps({"status": "fail", "error": str(exc)}, indent=2))
        return 1
    print(json.dumps(result, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
