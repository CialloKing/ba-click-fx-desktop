#!/usr/bin/env python3
"""Compare alternating runtime runs without treating interval quantiles as pooled samples."""
from __future__ import annotations

import argparse
from datetime import datetime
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


SCENES = ("default-click", "dense-click", "continuous-trail")


def validate_matrix(manifest: dict, partial: bool) -> bool:
    pairs = manifest.get("pairs")
    duration = manifest.get("durationMilliseconds")
    if (manifest.get("scenario") != "runtime-performance-first-round" or manifest.get("schemaVersion") != 1
            or type(pairs) is not int or not 3 <= pairs <= 10
            or type(duration) is not int or not 30000 <= duration <= 60000
            or manifest.get("warmupMilliseconds", 0) not in (0, 10000)):
        raise ValueError("Unexpected runtime capture manifest")
    # Count distinct collector slots, not rows. Validate names before opening any files.
    remaining = {(scene, mode, pair, variant) for scene in SCENES for mode in baseline.MODE_DIRECTORIES
                 for pair in range(1, pairs + 1) for variant in ("A", "B")}
    for run in manifest["completed"]:
        key = (run["scene"], run["mode"], run["pair"], run["variant"])
        if (type(run["pair"]) is not int or key not in remaining
                or run["name"] != "-".join(map(str, key))):
            raise ValueError(f"Duplicate or invalid runtime capture: {key}")
        remaining.remove(key)
    if remaining and not partial:
        raise ValueError("Incomplete six-case matrix")
    return not remaining


def validate_path(intervals: list[dict], mode: str, directory: Path) -> None:
    # An active WGC session is not proof that the visible batch used its background.
    for window in intervals:
        frames = int(window["Window.FrameCount"])
        active = int(window["WGC.ActiveFrames"])
        participating = int(window["Background.ParticipatingFrames"])
        if frames == 0 and window.get("Window.Final") == "true":
            continue
        if frames <= 0:
            raise ValueError(f"Empty measurement window: {directory}")
        if mode == "background-aware":
            if (active != frames or participating != frames
                    or window.get("Background.CompositeStatus") != "participating"):
                raise ValueError(f"Background did not participate in every rendered frame: {directory}")
        elif active or participating:
            raise ValueError(f"Unexpected background capture in FX-only mode: {directory}")


def summarize(root: Path, partial: bool = False) -> dict:
    manifest = json.loads((root / "manifest.json").read_text(encoding="utf-8-sig"))
    complete = validate_matrix(manifest, partial)
    sessions = set()
    runs = []
    identities = set()
    for run in manifest["completed"]:
        directory = root / run["name"]
        exe_hash = baseline._sha256(directory / baseline.HOST_NAME)
        expected_hash = manifest["beforeSha256" if run["variant"] == "A" else "afterSha256"]
        if exe_hash.lower() != expected_hash.lower():
            raise ValueError(f"Executable changed: {directory}")
        config_path = directory / baseline.CONFIG_NAME
        if baseline._sha256(config_path) != run["configSha256"].lower():
            raise ValueError(f"Configuration changed: {directory}")
        events = baseline._load_events(directory / baseline.LOG_NAME)
        session = events[0]["Log.SessionId"]
        if session in sessions:
            raise ValueError(f"Reused log session: {directory}")
        sessions.add(session)
        intervals = [e for e in events if e.get("Event.Name") == "Performance.Interval"]
        if not intervals or intervals[-1].get("Window.Final") != "true":
            raise ValueError(f"Missing final window: {directory}")
        if not any(e.get("Event.Name") == "Process.Exited" for e in events):
            raise ValueError(f"Missing normal exit: {directory}")
        all_windows = intervals
        if manifest.get("warmupMilliseconds"):
            if len(intervals) < 2 or int(intervals[0]["Window.DurationUs"]) < 10_000_000:
                raise ValueError(f"Missing warmup: {directory}")
            intervals = intervals[1:]
        if sum(int(e["Window.DurationUs"]) for e in intervals) < (manifest["durationMilliseconds"] - 1000) * 1000:
            raise ValueError(f"Run shorter than requested: {directory}")
        config = baseline._load_json(config_path)
        effective_mode = baseline.EXPECTED_BACKGROUND_MODES[run["mode"]]
        if any(e.get("Background.Mode") != effective_mode for e in intervals):
            raise ValueError(f"Unexpected effective background mode: {directory}")
        if config["background"]["mode"] != effective_mode:
            raise ValueError(f"Final configuration disagrees with interval mode: {directory}")
        merged = {}
        for event in events:
            merged.update(event)
        identity = tuple(merged.get(k) for k in baseline.IDENTITY_FIELDS)
        if not all(identity):
            raise ValueError(f"Incomplete capture identity: {directory}")
        identities.add(identity)
        validate_path(intervals, run["mode"], directory)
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
        if frames <= 0:
            raise ValueError(f"No rendered frames: {directory}")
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
            sequences = [int(e["Window.Sequence"]) for e in all_windows]
            if sequences != list(range(1, len(all_windows) + 1)):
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
        # A partial capture may end mid-pair. Do not mix unpaired observations into either median.
        by_key = {(r["pair"], r["variant"]): r for r in group}
        paired = [i for i in range(1, manifest["pairs"] + 1) if (i, "A") in by_key and (i, "B") in by_key]
        if not paired:
            continue
        variants = {v: [by_key[i, v] for i in paired] for v in ("A", "B")}
        for a, b in zip(variants["A"], variants["B"]):
            if a["configuration"] != b["configuration"]:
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
    return {"completeMatrix": complete,
            "method": "per-run sample-weighted averages; median interval P95/P99 per run, then median across runs; not pooled percentiles",
            "identity": dict(zip(baseline.IDENTITY_FIELDS, next(iter(identities)))), "completedRuns": len(runs),
            "cases": cases, "runs": runs}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--allow-partial", action="store_true")
    args = parser.parse_args()
    report = summarize(args.root, args.allow_partial)
    (args.root / "comparison.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"Validated {report['completedRuns']} runs; complete={report['completeMatrix']}; {report['identity']}")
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
