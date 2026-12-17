"""Read existing launcher/host/performance logs; no game or headset is started."""
import argparse,json,re,statistics
from pathlib import Path

def analyze(folder):
    launcher=(folder/'ContractsVRLauncher.log').read_text(encoding='utf-8-sig',errors='replace')
    host=(folder/'ContractsVRHost.log').read_text(encoding='utf-8-sig',errors='replace')
    renderers=[(int(t),value) for t,value in re.findall(r'\[(\d+)\] Renderer requested: ([^\r\n]+)',launcher)]
    connections=[(int(t),name,float(hz)) for t,name,hz in re.findall(r'\[(\d+)\] PC VR compositor connected: (.*?); IPD [\d.]+ m; refresh ([\d.]+) Hz\.',host)]
    by_pid={}
    for line in (folder/'ContractsVR-performance.jsonl').read_text(encoding='utf-8-sig').splitlines():
        try:row=json.loads(line)
        except ValueError:continue
        by_pid.setdefault(row['pid'],[]).append(row)
    result=[]
    for pid,rows in by_pid.items():
        first=min(r['tick'] for r in rows)
        renderer=next((v for t,v in reversed(renderers) if t<=first),'unknown')
        connection=next(((name,hz) for t,name,hz in reversed(connections) if t<=first),('unknown',0))
        scene=[r for r in rows if r.get('panelFps',0)<=2 and min(r.get('sceneEyeFps',[0,0]))>=5]
        def mean(key):return round(statistics.mean(r[key] for r in scene),2) if scene else None
        result.append(dict(pid=pid,beginUtc=rows[0]['utc'],endUtc=rows[-1]['utc'],rendererRequested=renderer,
            connection='VD / OpenXR' if 'VirtualDesktop' in connection[0] else 'Meta',runtime=connection[0],refreshHz=connection[1],
            recordedSamples=len(rows),sceneSamples=len(scene),gamePresentsMean=mean('gamePresentFps'),
            sourceEyeImagesMean=round(statistics.mean(sum(r['sceneEyeFps'])/2 for r in scene),2) if scene else None,
            gamePresentRange=[min(r['gamePresentFps'] for r in scene),max(r['gamePresentFps'] for r in scene)] if scene else [],
            frameMsMean=mean('frameMs'),captureMsMean=mean('captureMs'),readbackMsMean=mean('gpuReadbackMs'),
            sceneReadbackNonzeroSamples=sum(r.get('gpuReadbackMs',0)>.05 for r in scene)))
    return dict(source=str(folder),filter='Recorded ~5-second samples with panelFps<=2 and both sceneEyeFps>=5; not controlled identical scenes.',
        meaning='Game presents and source eye images, not compositor refresh or headset displayed FPS.',runs=result)

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('folder',type=Path);p.add_argument('--output',type=Path);args=p.parse_args()
    result=analyze(args.folder)
    if args.output:args.output.write_text(json.dumps(result,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
    for r in result['runs']:
        print(f'{r["pid"]}: {r["connection"]} {r["rendererRequested"]}; {r["sceneSamples"]} samples; game {r["gamePresentsMean"]}/s, eye {r["sourceEyeImagesMean"]}/s, readback {r["readbackMsMean"]} ms')
