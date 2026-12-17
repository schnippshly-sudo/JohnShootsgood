"""Resolve per-mission package inputs from a local IW3 raw asset tree."""

import argparse
import hashlib
import json
import re
import subprocess
from pathlib import Path


CATALOG = Path(__file__).with_name("campaign_catalog.json")


def resolve_character(raw, definition):
    script = raw / "character" / (definition + ".gsc")
    data = script.read_bytes()
    source = re.sub(r"//[^\n]*", "", data.decode("utf-8-sig"))
    main = re.search(r"\bmain\s*\(\s*\)\s*\{([^{}]*)\}", source)
    if not main:
        raise ValueError(f"{script}: expected a literal character main function")

    body = None
    attachments = []
    for statement in filter(None, map(str.strip, main[1].split(";"))):
        model = re.fullmatch(r'self\s+setModel\s*\(\s*"([\w/]+)"\s*\)', statement, re.I)
        attachment = re.fullmatch(
            r'self\s+attach\s*\(\s*"([\w/]+)"\s*,\s*"([\w]*)"\s*,\s*(true|false)\s*\)',
            statement, re.I,
        )
        if model and body is None and not attachments:
            body = model[1]
        elif attachment and body:
            attachments.append({
                "xmodel": attachment[1],
                "tag": attachment[2],
                "ignore_collision": attachment[3].lower() == "true",
            })
        elif not re.fullmatch(r'self\.voice\s*=\s*"\w+"', statement):
            raise ValueError(f"{script}: unsupported authored statement {statement!r}")

    if body is None:
        raise ValueError(f"{script}: missing authored body")
    return {
        "body": body,
        "attachments": attachments,
        "definition_sha256": hashlib.sha256(data).hexdigest(),
    }


def find_xmodel_sources(unlinker, zones, models):
    """Use OAT's asset table listing to find candidate source fastfiles."""
    sources = {model: [] for model in sorted(models)}
    for zone in zones:
        result = subprocess.run(
            [str(unlinker), "--no-color", "--list", str(zone)],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
        )
        if result.returncode or f"Zone '{zone.stem}' (IW3)" not in result.stdout:
            raise ValueError(f"could not list IW3 zone {zone}: {result.stderr.strip()}")
        for line in result.stdout.splitlines():
            asset_type, _, name = line.partition(",")
            name = name.strip()
            if asset_type.strip() == "xmodel" and name in sources:
                sources[name].append(str(zone))
    missing = [model for model, candidates in sources.items() if not candidates]
    if missing:
        raise ValueError("XModels absent from supplied IW3 zone listings: " + ", ".join(missing))
    return sources


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--retail-root", required=True, type=Path)
    parser.add_argument("--mission", required=True)
    parser.add_argument("--unlinker", type=Path, help="OAT Unlinker executable for listing source zones")
    parser.add_argument("--source-zone", type=Path, action="append", default=[],
                        help="Local IW3 fastfile to search for XModels. Repeat to search multiple zones.")
    args = parser.parse_args()
    if bool(args.unlinker) != bool(args.source_zone):
        parser.error("--unlinker and --source-zone must be supplied together")
    catalog = json.loads(CATALOG.read_text(encoding="utf-8"))
    if args.mission not in catalog["automatic_pools"]:
        parser.error(f"no verified automatic pool for {args.mission!r}")

    characters = {}
    hands = {}
    try:
        for package_id in catalog["automatic_pools"][args.mission]:
            entry = catalog["characters"][package_id]
            characters[package_id] = entry | resolve_character(
                args.retail_root / "raw", entry["definition"]
            )
            hand_package = entry["hands"]
            hands[hand_package] = catalog["hand_packages"][hand_package]
    except (OSError, ValueError) as error:
        parser.error(str(error))

    plan = {
        "schema_version": catalog["schema_version"],
        "mission": args.mission,
        "character_packages": characters,
        "hand_packages": hands,
    }
    if args.unlinker:
        models = set(hands.values())
        for character in characters.values():
            models.add(character["body"])
            models.update(attachment["xmodel"] for attachment in character["attachments"])
        try:
            plan["xmodel_source_candidates"] = find_xmodel_sources(args.unlinker, args.source_zone, models)
        except (OSError, ValueError) as error:
            parser.error(str(error))
    print(json.dumps(plan, indent=2))


if __name__ == "__main__":
    main()
