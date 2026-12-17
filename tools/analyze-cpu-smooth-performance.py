"""Summarize the private mission fixture's ABBA windows; no headset FPS claim."""
import argparse
import json
from pathlib import Path
import statistics


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def quantile(values, fraction):
    values = sorted(values)
    if not values:
        return None
    position = (len(values) - 1) * fraction
    lower = int(position)
    upper = min(lower + 1, len(values) - 1)
    return round(values[lower] + (values[upper] - values[lower]) * (position - lower), 3)


def distribution(values):
    return {name: quantile(values, q) for name, q in (("p50", .5), ("p95", .95), ("p99", .99))}


def summarize(folder):
    results = []
    runs = read_json(folder / "phases.json")
    if isinstance(runs, dict):
        runs = [runs]
    for run in runs:
        name = run.get("run", run["renderer"])
        frames = [json.loads(line) for line in (folder / f"{name}-ContractsVR-frame-times.jsonl").read_text().splitlines()]
        host = [json.loads(line) for line in (folder / f"{name}-host-frame-times.jsonl").read_text().splitlines()]
        status = read_json(folder / f"{name}-status.json")
        phases = []
        for phase in run["phases"]:
            begin, end = phase["beginTick"], phase["endTick"]
            source = [f for f in frames if begin <= f["tick"] < end and f["frameUs"] > 0]
            pairs = [f for f in host if begin <= f["tick"] < end and f["kind"] == 1 and f["eye"] == 0]
            all_eyes = [f for f in host if begin <= f["tick"] < end and f["kind"] == 1]
            intervals = [b["tick"] - a["tick"] for a, b in zip(pairs, pairs[1:])]
            skipped = sum(max(0, (b["frameId"] - a["frameId"]) // 2 - 1) for a, b in zip(pairs, pairs[1:]))
            span = (pairs[-1]["frameId"] - pairs[0]["frameId"]) // 2 + 1 if pairs else 0
            phases.append({
                "completedPairs": phase["pairs"],
                "wallSeconds": round((end - begin) / 1000, 3),
                "gamePresentsPerSecond": round(phase["gameFps"], 3),
                "tracedFrames": len(source),
                "gameFrameMs": distribution([f["frameUs"] / 1000 for f in source]),
                "captureMs": distribution([f["captureUs"] / 1000 for f in source]),
                "readbackMs": distribution([f["readbackUs"] / 1000 for f in source]),
                "completePairsConsumed": len(pairs),
                "completePairsPerSecond": round(len(pairs) * 1000 / (end - begin), 3),
                "pairIntervalMs": distribution(intervals),
                "skippedPairs": skipped,
                "sourcePairsSpanned": span,
                "sourceAgeAtHostCopyMs": distribution([f["sourceAgeMs"] for f in all_eyes if "sourceAgeMs" in f]),
                "eyeTimeGapMs": distribution([f["eyeGapMs"] for f in pairs if "eyeGapMs" in f]),
                "observedHostPollHz": sorted({f["pollHz"] for f in pairs if "pollHz" in f}),
                "health": phase["health"],
            })
        results.append({
            "run": name, "renderer": run["renderer"],
            "directPolicy": run.get("directPolicy", -1),
            "readback": run["readback"], "captureFailures": status["captureFailures"],
            "resolution": [status["sourceWidth"], status["sourceHeight"]], "phases": phases,
        })
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    results = summarize(args.folder)
    if args.output:
        args.output.write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    for run in results:
        for enabled in (False, True):
            phases = [p for p in run["phases"] if p["completedPairs"] == enabled]
            if phases:
                fps = statistics.mean(p["gamePresentsPerSecond"] for p in phases)
                pairs = statistics.mean(p["completePairsPerSecond"] for p in phases)
                p95 = statistics.mean(p["pairIntervalMs"]["p95"] for p in phases)
                rb = statistics.mean(p["readbackMs"]["p50"] for p in phases)
                print(f'{run["run"]} pairs={int(enabled)}: {fps:.2f} game/s, {pairs:.2f} pairs/s, pair p95 {p95:.2f} ms, readback p50 {rb:.2f} ms')


if __name__ == "__main__":
    main()
