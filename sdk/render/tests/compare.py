#!/usr/bin/env python3
"""Check each linear RGBA32F SDK frame against its FX-only WARP capture."""

import argparse
import json
from pathlib import Path
import sys

import numpy as np


LARGE = (1950, 1097)
SMALL = (512, 288)
FRAMES = {
    **{f"click-{t}.f32": LARGE for t in (50, 100, 110, 120, 130, 140, 150, 180, 250, 450)},
    **{f"fixture-{t}.f32": LARGE for t in (50, 100, 120, 250, 450)},
    **{f"{name}.f32": LARGE for name in ("drag", "no-trail", "trail-only")},
    **{f"sequence-{i}.f32": SMALL for i in range(120)},
}
LIMITS = {
    LARGE: dict(linearRgbMae=0.002, alphaMae=0.001, srgb8Mae=0.04, pixelsOver32=128),
    SMALL: dict(linearRgbMae=0.002, alphaMae=0.001, srgb8Mae=0.35, pixelsOver32=32),
}


def check_inventory(root):
    names = {p.name for p in root.iterdir() if p.suffix.lower() == ".f32"}
    missing, extra = FRAMES.keys() - names, names - FRAMES.keys()
    if missing or extra:
        raise ValueError(f"{root}: missing {sorted(missing)}, unexpected {sorted(extra)}")


def read_frame(path, pixels):
    if path.stat().st_size != pixels * 16:
        raise ValueError(f"{path}: expected {pixels * 16} bytes")
    data = np.fromfile(path, dtype="<f4").reshape(pixels, 4)
    if not np.isfinite(data).all():
        raise ValueError(f"{path}: non-finite RGBA")
    return data


def preview(rgb):
    # Match tools/verify-golden-metrics.py: opaque black, no unpremultiply,
    # positive half values round up. Keep a signed type for subtraction.
    x = np.clip(rgb.astype(np.float64), 0.0, 1.0)
    encoded = np.where(x <= 0.0031308, 12.92 * x, 1.055 * x ** (1.0 / 2.4) - 0.055)
    return np.floor(255.0 * encoded + 0.5).astype(np.int16)


def compare_frame(name, size, reference, candidate):
    failures = []
    # Catch even one stale value after clearing, regardless of full-frame MAE.
    ref_visible = bool(preview(reference[:, :3].max()))
    got_visible = bool(preview(candidate[:, :3].max()))
    ref_active, got_active = reference.any(), candidate.any()
    if (ref_visible and not got_visible) or (ref_active and not got_active):
        failures.append("cleared")
    if (not ref_visible and got_visible) or (not ref_active and got_active):
        failures.append("residual")

    # Convert only changed pixels, but normalize sums by the full viewport.
    changed = (reference.view("<u4") != candidate.view("<u4")).any(axis=1)
    ref, got = reference[changed], candidate[changed]
    diff = np.abs(np.subtract(ref, got, dtype=np.float64))
    rgb = diff[:, :3]
    alpha = diff[:, 3]
    srgb = np.abs(preview(ref[:, :3]) - preview(got[:, :3]))
    count = len(reference)
    metrics = dict(
        linearRgbMae=float(rgb.sum() / (3 * count)),
        alphaMae=float(alpha.sum() / count),
        srgb8Mae=float(srgb.sum() / (3 * count)),
        pixelsOver32=int(np.count_nonzero((srgb > 32).any(axis=1))),
        linearRgbMax=float(rgb.max(initial=0)),
        alphaMax=float(alpha.max(initial=0)),
        srgb8Max=int(srgb.max(initial=0)),
    )
    failures.extend(k for k, limit in LIMITS[size].items() if metrics[k] > limit)
    return dict(name=name, exact=len(ref) == 0, visible=ref_visible, failures=failures, **metrics)


def compare(reference, candidate):
    if reference.samefile(candidate):
        raise ValueError("reference and candidate must be distinct directories")
    check_inventory(reference)
    check_inventory(candidate)
    frames = []
    for name, size in FRAMES.items():
        pixels = size[0] * size[1]
        frames.append(compare_frame(name, size, read_frame(reference / name, pixels),
                                    read_frame(candidate / name, pixels)))
    if not any(f["visible"] for f in frames):
        raise ValueError("entire reference set is blank")
    failed = sum(bool(f["failures"]) for f in frames)
    keys = frames[0].keys() - {"name", "exact", "visible", "failures"}
    summary = dict(frames=len(frames), exactFrames=sum(f["exact"] for f in frames),
                   failedFrames=failed, maxima={k: max(f[k] for f in frames) for k in sorted(keys)})
    return dict(status="failed" if failed else "passed", summary=summary, frames=frames)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", type=Path, required=True)
    parser.add_argument("--candidate", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    if args.report.suffix.lower() == ".f32":
        parser.error("report cannot overwrite a frame")
    try:
        result = compare(args.reference, args.candidate)
    except (OSError, ValueError) as error:
        result = dict(status="invalid", error=str(error))
    try:
        args.report.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    except OSError as error:
        print(error, file=sys.stderr)
        return 2
    print(result.get("summary", result))
    return {"passed": 0, "failed": 1, "invalid": 2}[result["status"]]


if __name__ == "__main__":
    sys.exit(main())
