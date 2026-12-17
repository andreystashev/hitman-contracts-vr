"""Summarize real mission A/B traces; intentionally excludes movies/warm-up."""
import argparse
import csv
import json
import statistics
from pathlib import Path


def rows(path):
    with path.open(encoding="utf-8-sig") as stream:
        for line in stream:
            try:
                yield json.loads(line)
            except json.JSONDecodeError:
                pass  # A running writer may have an incomplete final line.


def stats(values):
    values = sorted(values)
    if not values:
        return None
    return {"samples": len(values), "meanMs": statistics.mean(values) / 1000,
            "p50Ms": statistics.median(values) / 1000,
            "p95Ms": values[int((len(values)-1)*.95)] / 1000,
            "p99Ms": values[int((len(values)-1)*.99)] / 1000,
            "maxMs": values[-1] / 1000}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    root = args.directory
    game = list(rows(root / "runtime-headless/ContractsVR-frame-times.jsonl"))
    host = list(rows(root / "runtime-headless/host-frame-times.jsonl"))
    result = {"conditions": {"renderer": "system D3D8", "resolution": [1600, 1200],
                            "mission": "C09-1 Hunter and Hunted", "headsetConnected": False,
                            "host": "production IPC readers and D3D11 uploads; fixed tracked pose",
                            "scope": "stationary mission with native smoke/effects; no controlled combat A/B",
                            "excluded": ["startup movie", "warm-up", "headset compositor/timewarp"]},
              "phases": []}
    for path in sorted(root.glob("phase-*.json")):
        phase = json.loads(path.read_text(encoding="utf-8-sig"))
        start, end = phase["startTick"], phase["endTick"]
        frames = [f for f in game if start <= f["tick"] < end]
        images = [f for f in host if start <= f["tick"] < end and f["kind"] == 1]
        if not frames or not images or any(f["direct"] != (phase["mode"] == "direct") for f in images):
            raise RuntimeError(f"Missing frames or mixed transport in {phase['label']}")
        elapsed = (end-start)/1000
        entry = {"label": phase["label"], "mode": phase["mode"], "seconds": elapsed,
                 "gamePresentsPerSecond": len(frames)/elapsed,
                 "freshImagesPerEyePerSecond": [sum(f["eye"] == eye for f in images)/elapsed for eye in range(2)],
                 "hostReadAndUpload": stats([f["readAndUploadUs"] for f in images]),
                 "observedDirectFraction": sum(f["direct"] for f in images)/len(images) if images else None,
                 "shots": phase["end"]["weaponShots"]-phase["begin"]["weaponShots"],
                 "health": [phase["begin"]["health"], phase["end"]["health"]]}
        for field in ("frameUs", "gameUs", "gameCpuUs", "captureUs", "readbackUs", "callbackUs", "presentUs"):
            entry[field] = stats([f[field] for f in frames])
        result["phases"].append(entry)
    observation = root / "combat-observed-status.json"
    if observation.exists():
        observed = json.loads(observation.read_text(encoding="utf-8-sig"))
        result["combatObservation"] = {
            "description": "Incoming police fire observed visually after the controlled phases; no repeated combat A/B",
            "damageReactionCalls": observed["nativeDamageReactionCalls"], "playerWeaponShots": observed["weaponShots"],
            "includedInControlledResults": False}
    result["interpretation"] = {
        "directUpload": "Removes one host pixel copy; lowers host read/upload wall time without a measured mission FPS increase",
        "presentation": "Stable 60 presents/s with about 8 ms inside native Present; investigate desktop presentation pacing independently",
        "readback": "CopyRects/LockRect stalls include unfinished GPU rendering; they are not pure PCIe transfer time",
        "nativePath": "Prioritize presentation pacing and remaining pixel copies while retaining system D3D8 and authored effects",
        "gpuOnlyCandidate": "Separate opt-in D3D8 -> d3d8to9 -> Microsoft D3D9On12 -> D3D12 shared textures/fences -> D3D11 host",
        "bloodMoneyReuse": "Port the D3D9On12 producer/consumer ring after exposing the underlying D3D9 device/backbuffer; cannot attach it directly to system D3D8",
        "requiredValidation": ["post-filter, shadows, fog, mirrors and alpha", "same GPU adapter", "texture/fence ownership",
                               "Reset/resize and retired generations", "menu/movie/scope fallback", "actual HMD and repeated combat timing"],
        "status": "GPU-only D3D8 translation path is a feasibility design, not an implemented or benchmarked backend",
        "sources": ["https://github.com/crosire/d3d8to9",
                    "https://microsoft.github.io/DirectX-Specs/d3d/TranslationLayerResourceInterop.html"]}
    (root / "mission-performance-results.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    with (root / "mission-performance-results.csv").open("w", newline="", encoding="utf-8-sig") as stream:
        writer = csv.writer(stream)
        writer.writerow(["phase", "mode", "seconds", "game presents/s", "fresh left/s", "fresh right/s",
                         "frame mean ms", "frame p95 ms", "readback mean ms", "present mean ms", "host read+upload mean ms"])
        for p in result["phases"]:
            writer.writerow([p["label"], p["mode"], p["seconds"], p["gamePresentsPerSecond"],
                             *p["freshImagesPerEyePerSecond"], p["frameUs"]["meanMs"], p["frameUs"]["p95Ms"],
                             p["readbackUs"]["meanMs"], p["presentUs"]["meanMs"],
                             p["hostReadAndUpload"]["meanMs"] if p["hostReadAndUpload"] else None])
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
