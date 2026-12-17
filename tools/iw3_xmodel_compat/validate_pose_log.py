#!/usr/bin/env python
"""Validate captured runtime pose diagnostics for an IW3 character model.

The pitch seam metric is nearest weighted-vertex proximity, not a watertight
mesh test. A pass here means the requested live pitch buckets were sampled and
their logged surfaces had valid finite skinning data within the chosen
proximity bound; it is not a full character-compatibility certification.
"""

from __future__ import annotations

import argparse
import json
import re
from pathlib import Path


PROXIMITY_RE = re.compile(
    r"Character converted torso/head proximity: .*?sample pitch bucket\s+(-?\d+)\s+\(([+-]?[0-9.]+) deg\),"
    r" torso candidates (\d+), head candidates (\d+), closest weighted-vertex distance ([0-9.]+)"
)


def validate(log_path: Path, model: str, required_buckets: set[int], max_distance: float) -> dict:
    if not required_buckets:
        raise ValueError("at least one required pitch bucket must be specified")
    if max_distance <= 0:
        raise ValueError("maximum seam-proximity distance must be positive")
    lines = log_path.read_text(encoding="utf-8", errors="replace").splitlines()
    markers = []
    for index, line in enumerate(lines):
        match = PROXIMITY_RE.search(line)
        if match:
            markers.append(
                {
                    "line": index,
                    "bucket": int(match.group(1)),
                    "pitch_degrees": float(match.group(2)),
                    "torso_candidates": int(match.group(3)),
                    "head_candidates": int(match.group(4)),
                    "closest_distance": float(match.group(5)),
                }
            )

    if not markers:
        raise ValueError("no converted torso/head pitch proximity samples found")

    sample_reports = []
    for marker_index, marker in enumerate(markers):
        start = markers[marker_index - 1]["line"] + 1 if marker_index else 0
        chunk = lines[start : marker["line"] + 1]
        target_model_line = f"'{model}'"
        model_was_evaluated = any(
            "Character geometry model:" in line and target_model_line in line and "bones 51" in line
            for line in chunk
        )
        surface_rows = [
            line
            for line in chunk
            if "Character transformed surface:" in line
            and target_model_line in line
            and "model 0 " in line
        ]
        surface_ids = set()
        invalid_rows = []
        for line in surface_rows:
            surface_match = re.search(r"LOD 0 surface (\d+)", line)
            if surface_match:
                surface_ids.add(int(surface_match.group(1)))
            invalid_match = re.search(r"invalid\s+(\d+),?\s+nonfinite\s+(\d+)", line)
            if (
                "skin-map valid" not in line
                or not invalid_match
                or int(invalid_match.group(1)) != 0
                or int(invalid_match.group(2)) != 0
            ):
                invalid_rows.append(line)

        marker["model_valid"] = model_was_evaluated
        marker["surfaces"] = sorted(surface_ids)
        marker["surface_rows"] = len(surface_rows)
        marker["invalid_surface_rows"] = len(invalid_rows)
        if not model_was_evaluated:
            marker["errors"] = ["converted 51-bone player model was not evaluated in this sample"]
        else:
            marker["errors"] = []
        missing_semantic_surfaces = sorted({0, 6} - surface_ids)
        if missing_semantic_surfaces:
            marker["errors"].append(f"missing expected torso/face surfaces {missing_semantic_surfaces}")
        if invalid_rows:
            marker["errors"].append(f"{len(invalid_rows)} surface rows report invalid skinning or non-finite vertices")
        if marker["torso_candidates"] <= 0 or marker["head_candidates"] <= 0:
            marker["errors"].append("no weighted torso or face seam candidates were measured")
        if marker["closest_distance"] > max_distance:
            marker["errors"].append(
                f"closest weighted-vertex distance {marker['closest_distance']:.4f} exceeds {max_distance:.4f}"
            )
        sample_reports.append(marker)

    latest_by_bucket = {}
    for sample in sample_reports:
        latest_by_bucket[sample["bucket"]] = sample
    missing_buckets = sorted(required_buckets - set(latest_by_bucket))
    if missing_buckets:
        raise ValueError(f"missing required pitch buckets: {missing_buckets}")

    endpoint_errors = []
    if abs(latest_by_bucket[min(required_buckets)]["pitch_degrees"]) < 84.0:
        endpoint_errors.append("lowest pitch bucket does not include an extreme supported-angle sample (|pitch| < 84°)")
    if abs(latest_by_bucket[max(required_buckets)]["pitch_degrees"]) < 84.0:
        endpoint_errors.append("highest pitch bucket does not include an extreme supported-angle sample (|pitch| < 84°)")

    selected = [latest_by_bucket[bucket] for bucket in sorted(required_buckets)]
    sample_errors = [
        {"bucket": sample["bucket"], "errors": sample["errors"]}
        for sample in selected
        if sample["errors"]
    ]
    status = "pass" if not endpoint_errors and not sample_errors else "fail"
    return {
        "status": status,
        "model": model,
        "log": str(log_path.resolve()),
        "metric_limit_model_units": max_distance,
        "method_limit": "Nearest weighted-vertex proximity is not a watertight seam closure proof.",
        "required_buckets": sorted(required_buckets),
        "missing_buckets": missing_buckets,
        "endpoint_errors": endpoint_errors,
        "sample_errors": sample_errors,
        "samples": selected,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--log", required=True, type=Path, help="persistent unified game console log")
    parser.add_argument("--model", default="body_complete_sp_usmc_zach_as_mp_hitbox")
    parser.add_argument("--required-buckets", default="-80,-60,-30,0,30,60,80")
    parser.add_argument("--max-distance", default=0.35, type=float)
    args = parser.parse_args()
    try:
        buckets = {int(item.strip()) for item in args.required_buckets.split(",") if item.strip()}
        result = validate(args.log, args.model, buckets, args.max_distance)
    except (OSError, ValueError) as exc:
        print(json.dumps({"status": "fail", "error": str(exc)}, indent=2))
        return 1
    print(json.dumps(result, indent=2, sort_keys=True))
    return 0 if result["status"] == "pass" else 1


if __name__ == "__main__":
    raise SystemExit(main())
