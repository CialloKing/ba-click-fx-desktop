#!/usr/bin/env python3
"""Compare alternating runtime runs without treating interval quantiles as pooled samples."""
from __future__ import annotations

import argparse
from datetime import datetime
import hashlib
import importlib.util
import json
from pathlib import Path
import statistics
import sys

spec = importlib.util.spec_from_file_location("baseline_report", Path(__file__).with_name("report-performance-baseline.py"))
baseline = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = baseline
spec.loader.exec_module(baseline)

STAGES = ("FxMaterialsSubmit", "LoopWork", "FrameTotal", "Snapshot", "Simulation",
          "DiagnosticService", "ControlSnapshot", "RoiPrepare", "PresentCall", "WgcAcquire", "WgcClose",
          "WgcDrainInclusive", "WgcOwnedCopySubmit")
METRICS = tuple(f"Cpu.{stage}.{stat}" for stage in STAGES for stat in ("Average", "P95", "P99", "Max")) + (
    "DisplayInstance_1_.PresentInterval.P95", "DisplayInstance_1_.PresentInterval.P99",
    "DisplayInstance_1_.PresentInterval.Max", "Diagnostics.PreviousReportElapsedUs",
    "Process.Memory.WorkingSetBytes", "Process.Memory.PrivateCommitBytes")


def summarize(root: Path, partial: bool = False) -> dict:
    manifest = json.loads((root / "manifest.json").read_text(encoding="utf-8-sig"))
    runs = []
    identities = set()
    for run in manifest["completed"]:
        directory = root / run["name"]
        exe_hash = hashlib.sha256((directory / "ba-click-fx-desktop.exe").read_bytes()).hexdigest()
        expected_hash = manifest["beforeSha256" if run["variant"] == "A" else "afterSha256"]
        if exe_hash.lower() != expected_hash.lower():
            raise ValueError(f"Executable changed: {directory}")
        events = baseline._load_events(directory / baseline.LOG_NAME)
        intervals = [e for e in events if e.get("Event.Name") == "Performance.Interval"]
        if not intervals or intervals[-1].get("Window.Final") != "true":
            raise ValueError(f"Missing final window: {directory}")
        if not any(e.get("Event.Name") == "Process.Exited" for e in events):
            raise ValueError(f"Missing normal exit: {directory}")
        if sum(float(e["Window.DurationUs"]) for e in intervals) < 29_000_000:
            raise ValueError(f"Run shorter than 29 seconds: {directory}")
        config = json.loads((directory / baseline.CONFIG_NAME).read_text(encoding="utf-8-sig"))
        effective_mode = "light-background" if run["mode"] == "fx-only" else "background-aware"
        if any(e.get("Background.Mode") != effective_mode for e in intervals):
            raise ValueError(f"Unexpected effective background mode: {directory}")
        if config["background"]["mode"] != effective_mode:
            raise ValueError(f"Final configuration disagrees with interval mode: {directory}")
        merged = {}
        for event in events:
            merged.update(event)
        identity = tuple(merged.get(k) for k in baseline.IDENTITY_FIELDS)
        identities.add(identity)
        if run["mode"] == "background-aware" and sum(int(e.get("WGC.ActiveFrames", 0)) for e in intervals) == 0:
            raise ValueError(f"Background-aware run did not activate WGC: {directory}")
        values = {}
        for metric in METRICS:
            samples = [float(e[metric]) for e in intervals if metric in e]
            if not samples:
                continue
            # Average retains sample weighting; P95/P99 deliberately remain window medians.
            if metric.endswith(".Average"):
                count_key = metric.removesuffix("Average") + "Samples"
                weight = sum(int(e.get(count_key, 0)) for e in intervals)
                values[metric] = sum(float(e.get(metric, 0)) * int(e.get(count_key, 0)) for e in intervals) / weight if weight else None
            elif metric.endswith(".Max"):
                values[metric] = max(samples)
            else:
                values[metric] = statistics.median(samples)
        frames = sum(int(e["Window.FrameCount"]) for e in intervals)
        values["WGC.ActiveFrameFraction"] = sum(int(e.get("WGC.ActiveFrames", 0)) for e in intervals) / frames
        values["Window.PresentedFps"] = frames * 1_000_000 / sum(float(e["Window.DurationUs"]) for e in intervals)
        values["Materials.DrawCallsPerFrame"] = sum(int(e["Materials.DrawCalls"]) for e in intervals) / frames
        values["Materials.MapCallsPerFrame"] = sum(int(e["Materials.MapCalls"]) for e in intervals) / frames
        values["Diagnostics.Queue.MaxDelayUs"] = max(int(e.get("Diagnostics.Queue.DelayUs", 0)) for e in intervals)
        values["Diagnostics.Queue.DroppedReports"] = max(int(e.get("Diagnostics.Queue.DroppedReports", 0)) for e in intervals)
        values["Diagnostics.Queue.WorkerFailures"] = max(int(e.get("Diagnostics.Queue.WorkerFailures", 0)) for e in intervals)
        if run["variant"] == "B":
            if any(e.get("Diagnostics.AsyncEnabled") != "true" for e in intervals):
                raise ValueError(f"Async reporting unavailable: {directory}")
            sequences = [int(e["Window.Sequence"]) for e in intervals]
            if sequences != sorted(set(sequences)):
                raise ValueError(f"Window order is inconsistent: {directory}")
            startup = next(e for e in events if e["Event.Name"] == "Process.Startup")
            worker_threads = {e["Event.ThreadId"] for e in intervals}
            if len(worker_threads) != 1 or startup["Event.ThreadId"] in worker_threads:
                raise ValueError(f"Reports did not use a single background thread: {directory}")
            for e in intervals:
                write_ms = datetime.fromisoformat(e["Event.Utc"].replace("Z", "+00:00")).timestamp() * 1000
                if int(e["Window.CaptureEndUnixMs"]) > write_ms + 1:
                    raise ValueError(f"Write precedes capture: {directory}")
        runs.append(dict(run, metrics=values, windows=len(intervals), frames=frames,
                         configuration=config, effectiveBackgroundMode=effective_mode,
                         threadIds=sorted({e["Event.ThreadId"] for e in intervals})))
    if len(identities) != 1:
        raise ValueError("Capture identity changed across runs")
    cases = []
    for scene, mode in sorted({(r["scene"], r["mode"]) for r in runs}):
        group = [r for r in runs if r["scene"] == scene and r["mode"] == mode]
        variants = {v: [r for r in group if r["variant"] == v] for v in ("A", "B")}
        if any(len(rs) < manifest["pairs"] for rs in variants.values()) and not partial:
            raise ValueError(f"Incomplete case: {scene}/{mode}")
        if not variants["A"] or not variants["B"]:
            continue
        for a in variants["A"]:
            peers = [b for b in variants["B"] if b["pair"] == a["pair"]]
            if peers and a["configuration"] != peers[0]["configuration"]:
                raise ValueError(f"Paired configuration changed: {a['name']}")
        comparisons = {}
        for metric in variants["A"][0]["metrics"]:
            sides = [[r["metrics"][metric] for r in variants[v] if r["metrics"].get(metric) is not None] for v in ("A", "B")]
            if not all(sides):
                continue
            a, b = (statistics.median(side) for side in sides)
            delta = b - a
            comparisons[metric] = {"before": a, "after": b, "delta": delta,
                "percent": delta / a * 100 if a else None,
                "regressionGate": metric.endswith(".P99") and delta > 100 and b > a * 1.05}
        cases.append({"scene": scene, "mode": mode,
                      "runs": {v: len(rs) for v, rs in variants.items()}, "metrics": comparisons})
    if not partial and len(runs) != 12 * manifest["pairs"]:
        raise ValueError("Incomplete six-case matrix")
    return {"method": "per-run sample-weighted averages; median interval P95/P99 per run, then median across runs; not pooled percentiles",
            "identity": dict(zip(baseline.IDENTITY_FIELDS, next(iter(identities)))), "completedRuns": len(runs),
            "cases": cases, "runs": runs}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--allow-partial", action="store_true")
    args = parser.parse_args()
    report = summarize(args.root, args.allow_partial)
    (args.root / "comparison.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"Validated {report['completedRuns']} runs; {report['identity']}")
    for case in report["cases"]:
        print(f"{case['scene']} / {case['mode']} {case['runs']}")
        for metric in ("Cpu.FxMaterialsSubmit.Average", "Cpu.LoopWork.P99",
                       "DisplayInstance_1_.PresentInterval.P99", "Materials.DrawCallsPerFrame"):
            value = case["metrics"].get(metric)
            if value:
                print(f"  {metric}: {value['before']:.3f} -> {value['after']:.3f}")
        for metric, value in case["metrics"].items():
            if value["regressionGate"]:
                print(f"  REGRESSION GATE: {metric} +{value['delta']:.3f} us ({value['percent']:.2f}%)")


if __name__ == "__main__":
    main()
