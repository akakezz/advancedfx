#!/usr/bin/env python3
"""Compile the actual queued decal marker state machine with portable stubs."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parents[2] / "AfxHookSource/Tf2SceneSurfaces.inl")
parser.add_argument("--sanitize", action="store_true")
args = parser.parse_args()
source = args.source.read_text(encoding="utf-8")
start = source.index("struct QueuedDecalCapture {")
end = source.index("struct PendingDecal {", start)
production = source[start:end]
preamble = r"""
#include <atomic>
#include <map>
#include <memory>
#include <vector>
#include <cstdint>
#include <utility>
#include <cassert>
#include <thread>
struct NativeWorld{std::uint64_t World=0,Surfaces=0;int Count=0;};
static NativeWorld g_SurfaceWorld{1,2,3};
static std::uint64_t g_SurfaceGeneration=1;
static bool SurfaceSameWorld(const NativeWorld&a,const NativeWorld&b){return a.World==b.World&&a.Surfaces==b.Surfaces&&a.Count==b.Count;}
struct DecalObservation{int Value=0;};
class CMaterialSystemFunctor{public:virtual ~CMaterialSystemFunctor()=default;virtual void operator()()=0;};
"""
fixture = r"""
static auto sample(int tick=10){auto c=std::make_shared<QueuedDecalCapture>();c->World=g_SurfaceWorld;c->Generation=g_SurfaceGeneration;c->Tick=tick;g_SurfaceQueuedCaptures.push_back(c);++g_SurfaceCaptureIssued;return c;}
int main(){
    auto c=sample();std::atomic<bool> begun{false},finish{false};
    std::thread worker([&]{SurfaceCaptureMarker begin(c,true),end(c,false);begin();assert(g_SurfaceWorkerCapture==c);c->Observations[7]={42};begun=true;while(!finish.load())std::this_thread::yield();end();assert(!g_SurfaceWorkerCapture);});
    while(!begun.load())std::this_thread::yield();assert(SurfaceTakeCompletedCaptures(10).empty());assert(g_SurfaceQueuedCaptures.size()==1);finish=true;worker.join();
    auto got=SurfaceTakeCompletedCaptures(11);assert(got.size()==1&&got[0]->Observations.at(7).Value==42&&g_SurfaceCaptureCompleted==1);
    auto dropped=sample();{SurfaceCaptureMarker begin(dropped,true);}assert(dropped->State==3&&SurfaceTakeCompletedCaptures(10).empty());
    auto missingEnd=sample();{SurfaceCaptureMarker begin(missingEnd,true),end(missingEnd,false);begin();}assert(missingEnd->State==3&&SurfaceTakeCompletedCaptures(10).empty());
    auto newer=sample();{SurfaceCaptureMarker begin(newer,true),end(newer,false);begin();end();}assert(newer->State==2&&!g_SurfaceWorkerCapture);
    assert(SurfaceTakeCompletedCaptures(9).empty()&&g_SurfaceQueuedCaptures.empty());
    auto wrongWorld=sample();{SurfaceCaptureMarker begin(wrongWorld,true),end(wrongWorld,false);begin();end();}++g_SurfaceGeneration;assert(SurfaceTakeCompletedCaptures(10).empty());
    auto wrongThread=sample();SurfaceCaptureMarker begin(wrongThread,true);begin();std::thread misplaced([&]{SurfaceCaptureMarker end(wrongThread,false);end();});misplaced.join();assert(wrongThread->State==3&&SurfaceTakeCompletedCaptures(10).empty());
    auto reset=sample();SurfaceResetQueuedCaptures(false);assert(reset->State==3&&g_SurfaceCaptureIssued==7&&g_SurfaceCaptureCompleted==1);SurfaceResetQueuedCaptures(true);assert(g_SurfaceCaptureIssued==0&&g_SurfaceCaptureDropped==0);
}
"""
with tempfile.TemporaryDirectory(prefix="queued-decal-capture-") as tmp:
    cpp = Path(tmp) / "fixture.cpp"
    exe = Path(tmp) / "fixture"
    cpp.write_text(preamble + production + fixture, encoding="utf-8")
    cmd = [os.environ.get("CXX", "c++"), "-std=c++17", "-O1", "-g", "-pthread"]
    if args.sanitize:
        cmd += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    subprocess.run(cmd + [str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Queued decal capture marker lifecycle passed.")
