"""Summarize the private same-process ABBA and uninstrumented mission run."""
import argparse
import json
import statistics
from pathlib import Path


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("directory",type=Path)
    args=parser.parse_args(); root=args.directory
    result={"conditions":{"mission":"C09-1 Hunter and Hunted, smoky starting room","gpu":"NVIDIA GeForce RTX 4060",
                          "resolution":[1600,1200],"headsetConnected":False,"tracking":"fixed head/hands",
                          "rendering":"alternating eye per game frame","controlledCombatComparison":False},
            "cause":"d3d8to9 stripped the application's explicit DISCARD request on small DYNAMIC buffers without WRITEONLY, serializing subsequent updates with queued GPU draws",
            "fix":"preserve explicit DISCARD for default-pool dynamic vertex buffers up to 4096 bytes; retain ordinary and readonly locks, descriptions and resource identities",
            "reference":"https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dlock","abba":[]}
    for name in ("a-off","b-on","b-on-repeat","a-off-repeat"):
        phase=read(root/(name+".profile.json")); status=read(root/(name+".status.json"))
        assert phase["flags"]&12==0,"Draw suppression must be off in accepted measurements"
        assert status["before"]["health"]>0 and status["after"]["health"]>0
        assert status["before"]["captured"]==status["after"]["captured"],"Unexpected CPU image readback"
        phase["name"]=name;phase["fixEnabled"]="b-on" in name
        phase["sourceEyeApproxFps"]=phase["fps"]*.5
        phase["cpuImageReadbacks"]=0
        # Timestamp queries include queue idle/waits; they are not busy time.
        phase["gpuQueueIntervalMs"]=phase.pop("gpuMeanMs")
        result["abba"].append(phase)
    release=root/"mission/phase-c09-release-discard.json"
    if release.exists():
        phase=read(release);frames=[]
        with (root/"mission/runtime-headless/ContractsVR-frame-times.jsonl").open(encoding="utf-8") as stream:
            for line in stream:
                try:frame=json.loads(line)
                except json.JSONDecodeError:continue
                if phase["startTick"]<=frame["tick"]<phase["endTick"]:frames.append(frame)
        assert frames and phase["begin"]["captured"]==phase["end"]["captured"]
        result["release"]={"seconds":phase["seconds"],"gamePresentFps":len(frames)/phase["seconds"],
                           "frameMeanMs":statistics.mean(f["frameUs"] for f in frames)/1000,
                           "frameP95Ms":sorted(f["frameUs"] for f in frames)[int((len(frames)-1)*.95)]/1000,
                           "cpuImageReadbacks":0,"readbackMeanMs":statistics.mean(f["readbackUs"] for f in frames)/1000,
                           "health":[phase["begin"]["health"],phase["end"]["health"]],
                           "device":phase["end"]["on12"]}
    result["checks"]=["actual GPU queued red/green/blue images survive explicit DISCARD renaming",
                      "ordinary partial writes and readonly bytes preserve positions/UVs",
                      "original buffer descriptor, Reset and CPU/GPU fallback/recovery",
                      "x86 D3D8 producer to production x64 GPU host: exact pixels/alpha/orientation",
                      "draw-suppression code is diagnostic-only and excluded from the player renderer"]
    result["limits"]=["No HMD/compositor/timewarp load in these measurements; source eye rate is not headset FPS",
                      "Same process/pose for ABBA; smoke/NPC state evolves over time",
                      "Rendering still alternates eyes. Both-eye rendering per simulation tick is not implemented by this fix."]
    path=root/"discard-performance-results.json";path.write_text(json.dumps(result,indent=2),encoding="utf-8")
    print(json.dumps(result,indent=2))


if __name__=="__main__":main()
