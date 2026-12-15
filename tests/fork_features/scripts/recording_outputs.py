"""Exercise production Base/isolate/reference routing and mutation gates."""
from pathlib import Path
import argparse,os,subprocess,tempfile
p=argparse.ArgumentParser();p.add_argument('--sanitize',action='store_true');p.add_argument('--build-dir',type=Path,default=Path(tempfile.gettempdir())/'hlae-output-policy');a=p.parse_args();a.build_dir.mkdir(parents=True,exist_ok=True)
r=Path(__file__).resolve().parents[3];s=(r/'AfxHookSource/AfxStreams.cpp').read_text();h=(r/'AfxHookSource/AfxStreams.h').read_text()
# Verify recording post-processing waits for an ordered render-queue fence.
end2=s[s.index('void CAfxStreams::Console_Record_End2()'):s.index('void CAfxStreams::Console_AddStream(')]
engine_queue=s[s.index('void CAfxStreams::EngineThread_QueueCapture()'):s.index('void CAfxStreams::DrawingThread_CreateScreenCapture(')]
complete=s[s.index('void CAfxStreams::CompleteRecordingFinalization()'):s.index('void CAfxStreams::Console_Record_End()')]
pass_recording=s[s.index('bool CAfxStreams::Tf2PassRecording('):s.index('void CAfxStreams::EngineThread_PassBegin(')]
assert 'TryQueueRecordingFinalizationBarrier()' in end2
queue_cleanup=s[s.index('bool CAfxStreams::TryQueueRecordingFinalizationBarrier()'):s.index('void CAfxStreams::CompleteRecordingFinalization()')]
assert 'm_RecordPassCleanupPending' in queue_cleanup
assert 'm_RecordScreenCleanupPending' in queue_cleanup
assert 'CRecordingFinalizationBarrierFunctor' in queue_cleanup
assert 'm_RecordPassCleanupPending[i] = !MaterialSystem_ExecuteOnRenderThread' in end2
assert 'CRecordingFinalizationBarrierFunctor' in queue_cleanup
assert 'MergeRecordingAudioVideo' not in end2 and 'FinalizeRecordingFolder' not in end2
assert 'm_RecordFinalizationReady.exchange(false' in engine_queue
assert '!m_RecordFinalizationBarrierQueued' in engine_queue
assert 'm_RecordCaptureStopping' in engine_queue and 'CQueueCaptureFunctor' in engine_queue
assert 'MergeRecordingAudioVideo' in complete and 'FinalizeRecordingOutputFiles' in complete
merge=s[s.index('static bool MergeRecordingAudioVideo('):s.index('void CAfxStreams::CaptureRecordingNameMetadata()')]
assert 'L".mkv"' in merge and 'L".mp4"' in merge
assert 'L"matroska"' in merge and 'L"mp4"' in merge
assert 'L"-c:a flac"' in merge and 'L"-c:a aac -b:a 320k"' in merge
assert 'format.AudioOptions' in merge and 'format.Muxer' in merge
assert 'm_RecordMergeOutputFormatActive = m_RecordMergeOutputFormat' in start2
assert 'm_RecordMergeOutputFormatActive' in complete
assert 'm_RecordCaptureStopping.load' in pass_recording
start2=s[s.index('void CAfxStreams::Console_Record_Start2()'):s.index('bool CAfxStreams::TryQueueRecordingFinalizationBarrier()')]
prepare=s[s.index('bool CAfxStreams::PrepareRecordingOutputPath()'):s.index('void CAfxStreams::FinalizeRecordingOutputFiles()')]
rename_outputs=s[s.index('void CAfxStreams::FinalizeRecordingOutputFiles()'):s.index('void CAfxStreams::Console_Record_Start2()')]
assert start2.count('CaptureRecordingNameMetadata();') == 1
assert start2.index('CaptureRecordingNameMetadata();') < start2.index('PrepareRecordingOutputPath()')
assert 'm_RecordFolderTemplate' in prepare and 'ReserveRecordingOutputIndex' in prepare
assert 'm_RecordOutputDir' in prepare and 'm_TakeDir' in prepare
overlay=(r/'AfxHookSource/CameraOverlay.cpp').read_text()
assert 'RecordFolderTemplate' in overlay and 'SetOutputTemplates' in overlay
assert 'RecordMergeOutputFormat' in overlay
assert 'RecordMergeOutputFormat=%d' in overlay
assert 'Merged output format' in overlay and 'SetAudioVideoMergeOutputFormat' in overlay
assert 'Video file name' in overlay and 'Folder name' in overlay
assert 'Output organization and naming' not in overlay and 'Recording label' not in overlay
assert 'FinalizeRecordingOutputFiles' in complete
assert complete.index('MergeRecordingAudioVideo') < complete.index('FinalizeRecordingOutputFiles')
assert 'FinalizeRecordingFolder' not in s
assert 'm_RecordGroupByDemoActive' not in s and 'NormalizeRecordingDemoIdentity' not in s
assert 'IsRecordingImageFile' in rename_outputs and 'MoveFileExW' in rename_outputs
assert 'std::filesystem::remove_all' in rename_outputs and 'm_RecordOutputDir' in rename_outputs
methods=s[s.index('bool CAfxStreams::Tf2PassEnabled('):s.index('void CAfxStreams::EngineThread_PassBegin(')]
at=h.index('bool GetRecordScreenEnabled() const');end=h.index('\n\t}',at)+3;getter=h[at:end]
source=r'''
#include <atomic>
#include <cassert>
#include <iostream>
#include "AfxHookSource/Tf2RenderPass.h"
#include "shared/RecordingOutputNaming.h"
bool supported=true;bool Tf2RenderPassSupported(){return supported;}bool Hook_MaterialSystem(){return supported;}
struct Engine{bool Console=false;bool Con_IsVisible(){return Console;}}engine,*g_VEngineClient=&engine;
class CAfxStreams {public:
 struct Screen{bool Enabled=true;}screen;Screen*m_RecordScreen=&screen;
 bool m_Recording=false;std::atomic<bool>m_RecordCaptureStopping{false};std::atomic<bool>m_Tf2SeparateConfigured{false},m_Tf2FullReference{false};std::atomic<bool>m_Tf2PassEnabled[5]={};
 bool Tf2PassEnabled(Tf2RenderPass)const;bool SetTf2PassEnabled(Tf2RenderPass,bool);bool SetTf2FullReference(bool);bool ResetTf2Outputs();bool Tf2PassRecording(Tf2RenderPass)const;
'''+getter+r'''
};
'''+methods+r'''
int main(){
 CAfxStreams s;assert(s.GetRecordScreenEnabled()&&s.Tf2PassEnabled(Tf2RenderPass::World));
 assert(s.SetTf2PassEnabled(Tf2RenderPass::Players,false)&&!s.m_Tf2SeparateConfigured);
 assert(s.SetTf2PassEnabled(Tf2RenderPass::Hud,true));
 assert(s.m_Tf2SeparateConfigured&&s.Tf2PassEnabled(Tf2RenderPass::World)&&!s.GetRecordScreenEnabled());
 s.m_Recording=true;assert(s.Tf2PassRecording(Tf2RenderPass::World)&&s.Tf2PassRecording(Tf2RenderPass::Hud));
 s.m_RecordCaptureStopping=true;assert(!s.Tf2PassRecording(Tf2RenderPass::World));s.m_RecordCaptureStopping=false;
 assert(!s.SetTf2FullReference(true)&&!s.ResetTf2Outputs()&&!s.SetTf2PassEnabled(Tf2RenderPass::Hud,false));
 engine.Console=true;assert(!s.Tf2PassRecording(Tf2RenderPass::World));engine.Console=false;s.m_Recording=false;
 assert(s.SetTf2FullReference(true)&&s.GetRecordScreenEnabled());
 assert(s.SetTf2FullReference(false)&&!s.GetRecordScreenEnabled());
 assert(s.SetTf2PassEnabled(Tf2RenderPass::World,false)&&!s.Tf2PassEnabled(Tf2RenderPass::World)&&s.Tf2PassEnabled(Tf2RenderPass::Hud));
 assert(s.ResetTf2Outputs()&&!s.m_Tf2SeparateConfigured&&s.GetRecordScreenEnabled()&&!s.Tf2PassEnabled(Tf2RenderPass::Hud));
 supported=false;assert(!s.SetTf2PassEnabled(Tf2RenderPass::Players,true)&&!s.m_Tf2SeparateConfigured&&s.GetRecordScreenEnabled());

 {
  using namespace advancedfx::RecordingOutputNaming;
  Values values;values.Demo="demo name";values.Map="pl_badwater";values.StartTick="120";values.EndTick="480";
  values.Date="2026-12-15";values.Time="21-05-09";
  values.Index=FormatIndex(7);values.Stream="World";
  assert(values.Index=="7" && FormatIndex(1)=="1" && FormatIndex(10)=="10");
  assert(Expand("{index}{stream}",values)=="7_World");
  assert(Expand("{demo}_{map}_{startTick}-{endTick}_{date}_{time}",values)=="demo name_pl_badwater_120-480_2026-12-15_21-05-09");
  assert(Expand("{demo}_{startTick}-{endTick}",Values{"","","117","","",""})=="117");
  assert(Expand("{demo}_{startTick}-{endTick}",Values{}).empty());
  assert(Expand("{demo}_{unknown}",values)=="demo name_{unknown}");
  assert(ExpandAndSanitize("{demo}_{startTick}-{endTick}",Values{},"recording_2026-12-15_21-05-09")=="recording_2026-12-15_21-05-09");
  assert(ExpandAndSanitize("{demo}_{startTick}-{endTick}",Values{"demo","","120","480","",""},"recording_fallback")=="demo_120-480");
  assert(SanitizeComponent("a:b/c\\\\d?e*")=="a_b_c_d_e_");
  assert(SanitizeComponent("CON")=="_CON");
  assert(SanitizeComponent("name. ")=="name");
  assert(SanitizeComponent(std::string(180,'x')).size()==120);
 }

 std::cout<<"Production recording policy: complementary base by default, optional reference, isolate-only, normal reset, console and recording gates passed\n";
}
'''
f=a.build_dir/'outputs.cpp';f.write_text(source);cmd=['g++','-std=c++17','-O1','-g','-I'+str(r),str(f),'-o',str(a.build_dir/'outputs')]
if a.sanitize:cmd[1:1]=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
subprocess.run(cmd,check=True);subprocess.run([str(a.build_dir/'outputs')],check=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
