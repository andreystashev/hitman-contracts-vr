"""Compare the recorded Original/On12 CPU/On12 GPU mission phases."""
import argparse
import csv
import json
import statistics
from pathlib import Path


def records(path):
    return [json.loads(line) for line in path.read_text(encoding="utf-8-sig").splitlines() if line.strip()]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("directory", type=Path)
    parser.add_argument("--package", type=Path, required=True)
    args = parser.parse_args()
    root = args.directory
    output = {"conditions": {"mission": "C00-1 Asylum Aftermath, starting corridor", "resolution": [1600, 1200],
                             "gpu": "NVIDIA GeForce RTX 4060", "headsetConnected": False,
                             "tracking": "fixed head and hands; production IPC readers and D3D11 GPU copies",
                             "headsetFpsMeasured": False, "controlledCombatComparison": False}, "phases": []}
    for label in ("original-control", "on12-cpu", "on12-gpu-a", "on12-gpu-b"):
        phase = json.loads((root/f"phase-{label}.json").read_text(encoding="utf-8-sig"))
        logs = root/"on12-logs" if label.startswith("on12") else root/"original-logs"
        frames = [f for f in records(logs/"ContractsVR-frame-times.jsonl") if phase["startTick"] <= f["tick"] < phase["endTick"]]
        images = [f for f in records(logs/"host-frame-times.jsonl") if phase["startTick"] <= f["tick"] < phase["endTick"] and f["kind"] == 1]
        before, after = phase["begin"], phase["end"]
        seconds = phase["seconds"]
        gpu = label.startswith("on12-gpu")
        assert frames and images
        assert all(bool(f.get("on12")) == gpu for f in images), f"Mixed transport in {label}"
        readbacks = after["captured"]-before["captured"]
        if gpu:
            assert readbacks == 0, f"Unexpected CPU readback in {label}"
        if label.startswith("on12"):
            assert all(s["on12"]["deviceVerified"] and s["on12"]["presentationInterval"] == 0x80000000 for s in phase["samples"])
        entry = {"mission": "C00-1", "label": label, "seconds": seconds, "gamePresentsPerSecond": len(frames)/seconds,
                 "frameMeanMs": statistics.mean(f["frameUs"] for f in frames)/1000,
                 "frameP95Ms": sorted(f["frameUs"] for f in frames)[int((len(frames)-1)*.95)]/1000,
                 "cpuReadbackFrames": readbacks, "gpuCopyFrames": after["on12"]["gpuCopies"]-before["on12"]["gpuCopies"],
                 "hostReadAndUploadMeanMs": statistics.mean(f["readAndUploadUs"] for f in images)/1000,
                 "hostAcceptedImagesPerEyePerSecond": [sum(f["eye"] == eye for f in images)/seconds for eye in range(2)],
                 "sourceSceneImagesPerEyeApproxFps": (after["sceneFrames"]-before["sceneFrames"])*500/(after["updatedTick"]-before["updatedTick"]),
                 "presentationIntervalVerified": "IMMEDIATE" if label.startswith("on12") else "not observed through D3D8 API",
                 "health": [before["health"], after["health"]], "playerShots": after["weaponShots"]-before["weaponShots"]}
        for key in ("gameUs", "captureUs", "readbackUs", "presentUs"):
            entry[key.replace("Us", "MeanMs")] = statistics.mean(f[key] for f in frames)/1000
        output["phases"].append(entry)
    output["verification"] = json.loads((args.package/"build-manifest.json").read_text(encoding="utf-8-sig"))["verification"]
    if (root/"phase-c09-cpu.json").exists() and (root/"phase-c09-gpu.json").exists():
        additional={"mission": "C09-1 Hunter and Hunted, smoky starting room", "exploratory": True,
                    "note": "Short sequential runs; smoke and NPC state continue evolving; no repeatable combat comparison", "phases": []}
        for label in ("c09-cpu", "c09-gpu"):
            phase=json.loads((root/f"phase-{label}.json").read_text(encoding="utf-8-sig"))
            logs=root/"c09-logs"
            frames=[f for f in records(logs/"ContractsVR-frame-times.jsonl") if phase["startTick"]<=f["tick"]<phase["endTick"]]
            entry={"mission":"C09-1","label":label,"seconds":phase["seconds"],"gamePresentsPerSecond":len(frames)/phase["seconds"],
                   "frameMeanMs":statistics.mean(f["frameUs"] for f in frames)/1000,
                   "frameP95Ms":sorted(f["frameUs"] for f in frames)[int((len(frames)-1)*.95)]/1000,
                   "cpuReadbackFrames":phase["end"]["captured"]-phase["begin"]["captured"],
                   "readbackMeanMs":statistics.mean(f["readbackUs"] for f in frames)/1000,
                   "gameWorkMeanMs":statistics.mean(f["gameUs"] for f in frames)/1000,
                   "presentMeanMs":statistics.mean(f["presentUs"] for f in frames)/1000,
                   "health":[phase["begin"]["health"],phase["end"]["health"]]}
            if label.endswith("gpu"):assert entry["cpuReadbackFrames"]==0
            additional["phases"].append(entry)
        output["additionalMission"]=additional
    output["interpretation"] = [
        "Original 60 FPS was not a verified VSync-off baseline; its window/driver pacing was not disabled by the old setting.",
        "On12 CPU versus On12 GPU keeps the same renderer and actual IMMEDIATE presentation: this isolates transport cost more closely.",
        "On12 GPU versus Original includes the effects of changing renderer/presentation as well as transport; do not attribute the entire gain to GPU sharing.",
        "Readback wall time includes waiting for prior GPU rendering, not just pixel transfer bandwidth.",
        "The benchmark host omits runtime compositor, timewarp and real HMD/controller load; these are not headset frame-rate measurements.",
        "Controlled phases used a stationary scene; combat and full effect compatibility require further headset testing."
    ]
    (root/"on12-performance-results.json").write_text(json.dumps(output, indent=2), encoding="utf-8")
    fields = ["mission", "label", "seconds", "gamePresentsPerSecond", "frameMeanMs", "frameP95Ms", "readbackMeanMs", "presentMeanMs", "hostReadAndUploadMeanMs", "cpuReadbackFrames", "gpuCopyFrames"]
    with (root/"on12-performance-results.csv").open("w", newline="", encoding="utf-8-sig") as stream:
        writer = csv.DictWriter(stream, fieldnames=fields, extrasaction="ignore")
        writer.writeheader(); writer.writerows(output["phases"])
        if "additionalMission" in output:writer.writerows(output["additionalMission"]["phases"])
    print(json.dumps(output, indent=2))


if __name__ == "__main__":
    main()
