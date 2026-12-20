#!/usr/bin/env python3
"""Check SDK RGBA32F captures directly against the external Unity reference PNGs."""
import argparse
from dataclasses import asdict
import hashlib
import json
from pathlib import Path
import runpy
import sys

import numpy as np

from compare import LARGE, preview, read_frame


ROOT = Path(__file__).absolute().parents[3]
golden = runpy.run_path(str(ROOT / "tools" / "verify-golden-metrics.py"))


def compare(captures, frames):
    manifest = json.loads((ROOT / "reference" / "unity-reference.json").read_text(encoding="utf-8"))
    hashes = {f["path"]: f["sha256"] for f in manifest["files"] if f["root"] == "runtime"}
    width, height = LARGE
    results = []
    for age in golden["AGES"]:
        name = f"FX_Touch_{age:04d}ms.png"
        source = captures / name
        if hashlib.sha256(source.read_bytes()).hexdigest().upper() != hashes[f"Reference/Captures/{name}"]:
            raise ValueError(f"Unexpected Unity capture: {name}")
        reference = golden["_read_png"](source)
        for case in ("click", "fixture"):
            fixed = case == "fixture"
            if fixed and age not in golden["UNITY_PARTICLE_FIXTURE_AGES"]:
                continue
            frame = frames / f"{case}-{age}.f32"
            pixels = read_frame(frame, width * height)
            rgb = preview(pixels[:, :3]).astype(np.uint8)
            image = golden["Image8"](width, height, rgb.tobytes())
            result = golden["compare_images"](age, reference, image, fixture_case=fixed)
            passed = result.passed_display and (not fixed or result.passed_pixels)
            results.append(dict(case=case, passed=passed, **asdict(result)))
    return dict(passed=all(row["passed"] for row in results), slices=results)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--unity-captures", required=True, type=Path)
    parser.add_argument("--frames", required=True, type=Path)
    parser.add_argument("--report", required=True, type=Path)
    args = parser.parse_args()
    if args.report.suffix.lower() != ".json":
        parser.error("choose a .json file for the report")
    try:
        report = compare(args.unity_captures, args.frames)
        args.report.write_text(json.dumps(report, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    except (OSError, ValueError, golden["ValidationError"]) as error:
        print(error, file=sys.stderr)
        return 2
    for row in report["slices"]:
        print("PASS" if row["passed"] else "FAIL", row["case"], row["age_ms"], "ms")
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
