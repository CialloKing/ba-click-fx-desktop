#!/usr/bin/env python3
"""Pair the installed SDK replay with local WebGL2 and optional WARP captures.

This is a diagnostic. Web pixels never substitute for a Unity Golden.
"""

from __future__ import annotations

import argparse
import base64
from collections import Counter
from dataclasses import asdict
import hashlib
import importlib
import json
import math
from pathlib import Path
import sys

golden = importlib.import_module("verify-golden-metrics")
VIEWPORT = [golden.CAPTURE_WIDTH, golden.CAPTURE_HEIGHT]
SEED = 20260716
CASES = [("click", age) for age in golden.AGES] + [("drag-trail", 140)]
ORIGIN = "https://replay.invalid/"


def load_sdk(payload):
    frames = {}
    for line in payload.decode("utf-8-sig").splitlines():
        frame = json.loads(line)
        key = frame["case"], frame["ageMs"]
        if key not in CASES or key in frames or type(key[1]) is not int:
            raise ValueError(f"unexpected or repeated SDK frame: {key}")
        if (frame["viewport"] != VIEWPORT or not all(type(n) is int for n in frame["viewport"])
                or frame["seed"] != SEED
                or type(frame["seed"]) is not int):
            raise ValueError(f"{key}: SDK viewport or seed mismatch")
        points = frame["trail"]["points"]
        vertices = frame["trail"]["vertices"]
        allowed = {(2, 12)} if key[0] == "drag-trail" else {(0, 0), (1, 0)}
        if type(points) is not int or type(vertices) is not int or (points, vertices) not in allowed:
            raise ValueError(f"{key}: invalid SDK trail geometry")
        kinds = Counter(sprite["kind"] for sprite in frame["sprites"])
        if not kinds or kinds.keys() - {"CenterDisk", "DissolveRing", "Triangle"}:
            raise ValueError(f"{key}: missing or unknown SDK sprites")
        frames[key] = dict(disk=kinds["CenterDisk"], ring=kinds["DissolveRing"],
                           triangle=kinds["Triangle"], trailPoints=points)
    if frames.keys() != set(CASES):
        raise ValueError("incomplete SDK replay")
    return frames


def native_revision(roots):
    revision = None
    for case, root in roots.items():
        manifest = golden._load_manifest(root)
        if manifest.get("case", {}).get("name", "click") != case:
            raise ValueError(f"expected {case} capture at {root}")
        current = manifest.get("revision")
        if (not isinstance(current, str) or not current.strip() or current == "unrecorded"
                or (revision and current != revision)):
            raise ValueError("use the same explicit --revision for both native captures")
        revision = current
    return revision


def web_sources(root):
    package = json.loads((root / "package.json").read_text(encoding="utf-8"))
    if package.get("name") != "ba-click-fx" or not (root / "src/fx.js").is_file():
        raise ValueError("--web-root must point to a ba-click-fx source checkout")
    # Serve only this snapshot of the JS modules, never a real HTTP listener.
    sources = {ORIGIN + "src/" + p.name: p.read_bytes()
               for p in sorted((root / "src").glob("*.js")) if not p.is_symlink()}
    digest = hashlib.sha256()
    for url, data in sources.items():
        digest.update(url.encode() + b"\0" + hashlib.sha256(data).digest())
    return sources, {"version": package["version"], "sourceSha256": digest.hexdigest()}


def capture(browser, sources, scenario, age):
    def serve(route):
        url = route.request.url
        if url == ORIGIN:
            route.fulfill(content_type="text/html", body="<!doctype html><body></body>")
        elif url in sources:
            route.fulfill(content_type="text/javascript", body=sources[url])
        else:
            route.abort()

    page = browser.new_page(viewport=dict(zip(("width", "height"), VIEWPORT)),
                            device_scale_factor=1, service_workers="block")
    try:
        page.route("**/*", serve)
        page.goto(ORIGIN)
        script = Path(__file__).with_name("web-replay.js").read_text(encoding="utf-8")
        return page.evaluate(script, {"case": scenario, "ageMs": age, "seed": SEED})
    finally:
        page.close()


def differences(web, native):
    # Particle angles differ across RNGs. Compare the envelope, not pixel identity.
    def l1(a, b):
        return sum(abs(x - y) for x, y in zip(a, b))

    return {
        "energyRelativeToWeb": golden._relative_error(native.display_energy, web.display_energy),
        "coverageRelativeToWeb": golden._relative_error(native.coverage_pixels, web.coverage_pixels),
        "centroidDistancePx": math.hypot(native.centroid_x - web.centroid_x,
                                         native.centroid_y - web.centroid_y),
        "radialHistogramL1": l1(native.radial_histogram, web.radial_histogram),
        "chromaticityL1": l1(native.chromaticity, web.chromaticity),
    }


def web_image(output, name, encoded):
    path = output / (name + ".png")
    path.write_bytes(base64.b64decode(encoded, validate=True))
    image = golden._read_png(path)
    if [image.width, image.height] != VIEWPORT:
        raise ValueError(f"incorrect Web dimensions at {path}")
    return image


def trail_metrics(image, without):
    signal = golden._trail_delta_metrics(
        image, without, golden.TRAIL_SIGNAL_THRESHOLD, signal_only=True)
    if signal.negative_energy:
        raise ValueError("negative RGB delta in paired trail frames")
    return asdict(signal)


def compare_frame(output, roots, scenario, age, sdk, result):
    name = f"{scenario}-{age:04d}ms"
    web = web_image(output, name, result["png"])
    metrics = golden._display_metrics(web)
    counts = result["counts"]
    if (any(type(counts[k]) is not int or counts[k] < 0 for k in sdk)
            or (scenario == "drag-trail" and counts["trailPoints"] < 2)):
        raise ValueError(f"{name}: invalid Web counts")
    entry = {
        "case": scenario, "ageMs": age, "sdk": sdk, "web": counts,
        "spriteCountsMatch": all(sdk[k] == counts[k] for k in ("disk", "ring", "triangle")),
        "webDisplay": asdict(metrics),
    }
    if scenario == "drag-trail":
        without = web_image(output, name + "-no-trail", result["noTrailPng"])
        entry["webTrail"] = trail_metrics(web, without)
    if roots:
        directory = golden._find_age_directory(roots[scenario], age)
        native = golden._read_bound_preview(directory, "FinalOverlay")
        other = golden._display_metrics(native)
        entry["nativeDisplay"] = asdict(other)
        entry["difference"] = differences(metrics, other)
        if scenario == "drag-trail":
            without = golden._read_bound_preview(directory, "FinalOverlay_NoTrail")
            entry["nativeTrail"] = trail_metrics(native, without)
    return entry


def run(args, playwright):
    payload = args.sdk_frames.read_bytes()
    sdk = load_sdk(payload)
    roots = {"click": args.click_root, "drag-trail": args.drag_root} if args.click_root else {}
    revision = native_revision(roots)
    sources, web = web_sources(args.web_root)
    args.output.mkdir(parents=True, exist_ok=False)
    frames = []
    with playwright() as driver:
        browser = driver.chromium.launch(channel=args.channel, headless=True)
        web["browser"] = browser.version
        for case, age in CASES:
            result = capture(browser, sources, case, age)
            for key in ("gpu", "mode", "scale"):
                if web.setdefault(key, result[key]) != result[key]:
                    raise ValueError(f"{case} {age}ms: Web {key} changed during replay")
            entry = compare_frame(args.output, roots, case, age, sdk[case, age], result)
            frames.append(entry)
            print(f"{case} {age}ms: SDK {entry['sdk']} Web {entry['web']}", flush=True)
        browser.close()

    report = {
        "schemaVersion": 1,
        "scope": "sprite-count-check",
        "imagesDiagnosticOnly": True,
        "sdkFramesSha256": hashlib.sha256(payload).hexdigest(),
        "viewport": VIEWPORT,
        "seed": SEED,
        "trailThreshold": golden.TRAIL_SIGNAL_THRESHOLD,
        "web": web,
        "nativeRevision": revision,
        "frames": frames,
    }
    (args.output / "report.json").write_text(
        json.dumps(report, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    matched = sum(frame["spriteCountsMatch"] for frame in frames)
    print(f"{matched}/{len(frames)} sprite counts match. Images are diagnostic only.")
    return 0 if matched == len(frames) else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--web-root", type=Path, required=True)
    parser.add_argument("--sdk-frames", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True, help="New directory")
    parser.add_argument("--click-root", type=Path)
    parser.add_argument("--drag-root", type=Path)
    parser.add_argument("--channel", choices=["chromium", "msedge", "chrome"], default="chromium")
    args = parser.parse_args()
    if bool(args.click_root) != bool(args.drag_root):
        parser.error("provide both --click-root and --drag-root or neither")
    try:
        from playwright.sync_api import Error, sync_playwright
    except ImportError:
        parser.error("this optional tool needs Python Playwright and a Chromium browser")
    try:
        return run(args, sync_playwright)
    except (Error, OSError, ValueError, TypeError, KeyError, golden.ValidationError) as error:
        print(f"compare-web-replay: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
