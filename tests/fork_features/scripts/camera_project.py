"""Round-trip real project persistence and classic baking against isolated engine fixtures."""
from pathlib import Path
from types import SimpleNamespace
import argparse, subprocess, os, re, json, sys
parser=argparse.ArgumentParser()
parser.add_argument('--build-dir',type=Path,default=Path('/tmp/hlae-camera-project-tests'))
parser.add_argument('--sanitize',action='store_true')
parser.add_argument('--project',type=Path,help='Optional real project to reproduce missing tracking coverage')
parser.add_argument('--baked',type=Path,help='Optional classic XML to verify through the collection loader')
parser.add_argument('--stock-ref',help='Compare newly baked mixed sequence with this unmodified HLAE revision')
args=parser.parse_args();root=Path(__file__).resolve().parents[3];out=args.build_dir.resolve();out.mkdir(parents=True,exist_ok=True)
# Reuse the native camera/aim adapter fixture, replacing only its fake path model
# with the real CamPathCollection. Generate it without invoking its separate tests.
script=(root/'tests/fork_features/scripts/scene_pose.py').read_text()
mock_process=SimpleNamespace(run=lambda *a,**k:SimpleNamespace(returncode=0,stdout='',stderr=''))
scope=dict(root=root,out=out,args=args,os=os,subprocess=mock_process)
exec(script[script.index('rig_source=(root/'):],scope)
s=(out/'camera_rig_adapter.cpp').read_text();s=s[:s.index('int main(){')]
s=s.replace('std::string MirvCam_BakeStatus(){return {};}', 'std::string MirvCam_BakeStatus();')
s=s.replace('namespace advancedfx {struct ICommandArgs {virtual int ArgC()=0;virtual const char*ArgV(int)=0;};}','')
a=s.index('struct PathKeys');b=s.index('#include <cstdarg>',a)
s=s[:a]+'''struct View{int LastWidth=1280,LastHeight=720;CamPath m_CamPath;CamPathCollection m_CamPaths{m_CamPath};double LastCameraOrigin[3]{1,2,3},LastCameraAngles[3]{},LastCameraFov=65;Input*m_MirvInput=&rigInput;void*GetGlobals(){return this;}}g_Hook_VClient_RenderView;
std::string MirvCam_BakeStatus();bool MirvCam_SaveProject(const wchar_t*);bool MirvCam_LoadProject(const wchar_t*);bool MirvCam_Bake(const wchar_t*,const char*,double,double,double);
'''+s[b:]
s='''#include "shared/CamPath.h"
#include "shared/CommandSystem.h"
#include <sstream>
#include <fstream>
#include <iomanip>
#include <set>
#include <codecvt>
#include <locale>
'''+s
s+='''
bool UTF8StringToWideString(const char*s,std::wstring&w){try{w=std::wstring_convert<std::codecvt_utf8<wchar_t>>{}.from_bytes(s);return true;}catch(...){return false;}}
bool StringIBeginsWith(const char*a,const char*b){return strncasecmp(a,b,strlen(b))==0;}
CommandSystem g_CommandSystem(nullptr,nullptr,nullptr);
bool Mirv_Tf2_SaveCamera(std::ostream&out,IMirvVecAngCalc*c){out<<"fixture-calc "<<c->Entity;for(double v:c->Shift)out<<' '<<v;out<<'\\n';return bool(out);}
IMirvVecAngCalc*Mirv_Tf2_LoadCamera(std::istream&in){std::string tag;if(!(in>>tag))return nullptr;int e=-1;double shift[3]{};if(tag=="fixture-calc"){if(!(in>>e>>shift[0]>>shift[1]>>shift[2]))return nullptr;}else{int mode;std::string name;bool calibrated,captured;double v;try{std::stoi(tag);}catch(...){return nullptr;}if(!(in>>mode>>std::quoted(name)>>calibrated>>captured))return nullptr;for(int i=0;i<9;++i)if(!(in>>v))return nullptr;for(double &x:shift)if(!(in>>x))return nullptr;}auto c=new IMirvVecAngCalc(e);for(int i=0;i<3;++i)c->Shift[i]=shift[i];return c;}

namespace AfxHookSource{namespace CameraOverlay{void FlushRecovery(){}void ResetProjectRecovery(){}bool SampleCameraScene(double time,advancedfx::SceneCache::Frame&f){for(const auto &sample:cameraFrames)if(std::abs(sample.ClientTime-time)<1e-6){f=sample;return true;}if(!cachedFrame)return false;f=*cachedFrame;return true;}}}
#include "AfxHookSource/CinematicProject.inl"
int main(){
 const auto file=(std::filesystem::temp_directory_path()/"hlae-project-roundtrip.hlae").wstring();
 const auto bake=(std::filesystem::temp_directory_path()/"hlae-project-bake.xml").wstring();
 auto &path=g_Hook_VClient_RenderView.m_CamPath;path.PositionInterpMethod_set(CamPath::DI_LINEAR);path.RotationInterpMethod_set(CamPath::QI_SLINEAR);path.FovInterpMethod_set(CamPath::DI_LINEAR);path.Add(0,CamPathValue(0,0,0,0,0,0,90));path.Add(10,CamPathValue(10,0,0,0,0,0,100));
 command({"mirv_cam","add","A \\"quoted\\" camera"});auto name=g_CameraRigName;auto id=g_CameraRigs.at(name).Id;
 advancedfx::CameraClip clip;clip.Time=0;clip.Target=id;assert(MirvCam_EditClip(clip));
 auto marker=g_CommandSystem.AddTickMarker(50,"A command","echo \\"hello\\"; echo next\\nline");assert(marker);g_CommandSystem.EnableTickMarkers(true);
 MirvCameraModifier persistedEffect;persistedEffect.Name="Persisted shake";persistedEffect.Settings.Begin=0;persistedEffect.Settings.End=10;persistedEffect.Settings.Amplitude[4]=2;assert(MirvCam_SetModifier(persistedEffect));assert(MirvCam_SetModifierLinks(g_CameraRigs.begin()->second.Id,{{persistedEffect.Id,.7,true}}));
 advancedfx::CameraClipModifier persistedLink;persistedLink.Id=persistedEffect.Id;persistedLink.Begin=.25;persistedLink.End=2;persistedLink.FadeIn=.25;persistedLink.FadeOut=.5;g_CameraClips.front().Modifiers.push_back(persistedLink);
 assert(MirvCam_SaveProject(file.c_str()));assert(MirvCam_SaveProject(file.c_str()));
 command({"mirv_cam","remove"});path.Clear();g_CommandSystem.ClearTickMarkers();
 assert(MirvCam_LoadProject(file.c_str()));assert(MirvCam_Modifiers().size()==1&&g_CameraRigs.at(name).Modifiers.size()==1&&g_CameraRigs.at(name).Modifiers[0].Influence==.7);assert(g_CameraRigs.count(name)&&g_CameraRigs.at(name).Id==id);assert(path.GetSize()==2&&g_CameraClips.size()==1);assert(g_CommandSystem.GetTickMarkers().size()==1&&!g_CommandSystem.TickMarkersEnabled()&&!path.Enabled_get());assert(!g_RigPreview&&!g_Hook_VClient_RenderView.m_CamPaths.CanUndo());
 assert(g_CameraClips.front().Modifiers.size()==1&&g_CameraClips.front().Modifiers[0].Begin==.25&&g_CameraClips.front().Modifiers[0].FadeOut==.5);g_CameraClips.front().Modifiers.clear();assert(g_CommandSystem.GetTickMarkers().front().Command.find("\\nline")!=std::string::npos);assert(MirvCam_SetModifierLinks(id,{}));
 const auto saved=g_CameraRigs.size();std::ofstream bad(std::filesystem::path(file),std::ios::trunc);bad<<"HLAE_CINEMATIC 99\\n";bad.close();assert(!MirvCam_LoadProject(file.c_str())&&g_CameraRigs.size()==saved&&path.GetSize()==2);
 assert(MirvCam_Bake(bake.c_str(),std::to_string(id).c_str(),0,1,.1));assert(MirvCam_BakeStatus().find("from camera #"+std::to_string(id))!=std::string::npos);CamPath baked;assert(baked.Load(bake.c_str()));assert(std::abs(baked.Eval(.5).X-1)<1e-6);
 {const auto before=path.CaptureState();path.SetOffset(25);assert(MirvCam_Bake(bake.c_str(),"campath",25+path.GetLowerBound(),25+path.GetUpperBound(),.1));CamPath exported;assert(exported.Load(bake.c_str()));assert(std::abs(exported.Eval(25.5).X-path.Eval(.5).X)<1e-6);path.RestoreState(before);}
 MirvCam_ClearCameraSelection();assert(g_CameraRigName.empty());assert(MirvCam_Bake(bake.c_str(),"sequence",0,1,.1));assert(MirvCam_BakeStatus().find("Sampled 1 of 1 sequence clips")!=std::string::npos);assert(MirvCam_BakeStatus().find("Clip #0 camera #")!=std::string::npos);
 // Selected-camera baking includes its timed clip effects, just like individual preview.
 {MirvCameraModifier effect;effect.Name="Bake test";effect.Settings.Type=CamPath::ModifierType::Oscillation;effect.Settings.Begin=0;effect.Settings.End=1;effect.Settings.FadeIn=effect.Settings.FadeOut=0;effect.Settings.Frequency=.5;effect.Settings.Amplitude[0]=10;assert(MirvCam_SetModifier(effect));
 auto &clip=g_CameraClips.front();advancedfx::CameraClipModifier link;link.Id=effect.Id;link.Begin=0;link.End=1;clip.Modifiers={link};
 assert(MirvCam_Bake(bake.c_str(),std::to_string(id).c_str(),0,1,.1));assert(baked.Load(bake.c_str()));g_CameraEvaluationTime=.5;advancedfx::CameraPose expected;assert(EvaluateIndividualCamera(g_CameraRigs.at(name),expected));assert(std::abs(baked.Eval(.5).X-expected.Position[0])<1e-6&&std::abs(expected.Position[0]-1)>1);
 clip.Modifiers.clear();assert(MirvCam_RemoveModifier(effect.Id));}
 // Bake blends and near-instant cuts using the common source evaluator.
 g_Hook_VClient_RenderView.LastCameraOrigin[0]=100;command({"mirv_cam","add","B"});advancedfx::CameraClip next;next.Time=.5;next.Blend=.2;next.Target=g_CameraRigs.at("B").Id;assert(MirvCam_EditClip(next));
 assert(MirvCam_Bake(bake.c_str(),"sequence",0,1,.1));assert(MirvCam_BakeStatus().find("from whole sequence")!=std::string::npos);assert(baked.Load(bake.c_str())&&baked.GetHold()&&std::abs(baked.Eval(.6).X-50.5)<.01);assert(MirvCam_BakeStatus().find("Sampled 2 of 2 sequence clips")!=std::string::npos);
 for(int curve=0;curve<3;++curve){next.BlendCurve=curve;assert(MirvCam_EditClip(next));g_CameraEvaluationTime=.55;advancedfx::CameraPose blendPose;assert(EvaluateSequence(.55,blendPose));const double u=.25,w=curve==1?u:curve==2?u*u*u*(u*(u*6-15)+10):u*u*(3-2*u);assert(std::abs(blendPose.Position[0]-(1+99*w))<1e-7);assert(MirvCam_Bake(bake.c_str(),"sequence",0,1,.05));assert(baked.Load(bake.c_str())&&std::abs(baked.Eval(.55).X-blendPose.Position[0])<1e-6);}
 next.Blend=0;assert(MirvCam_EditClip(next));assert(MirvCam_Bake(bake.c_str(),"sequence",0,1,.1));assert(baked.Load(bake.c_str())&&std::abs(baked.Eval(.499998).X-1)<.01&&std::abs(baked.Eval(.5).X-100)<.01);g_Hook_VClient_RenderView.LastCameraOrigin[0]=1;
 // Independent adjustment clips use the post-transition pose, not a source-local pose.
 {auto original=g_CameraClips[1];auto transition=original;transition.Blend=.2;transition.FreezeOutgoing=true;assert(MirvCam_EditClip(transition));
  MirvCameraModifier shift;shift.Name="Adjustment offset";shift.Settings.Type=CamPath::ModifierType::Remap;shift.Settings.FadeIn=shift.Settings.FadeOut=0;shift.Settings.Amplitude[0]=1;shift.Settings.Offset=10;assert(MirvCam_SetModifier(shift));
  auto scale=shift;scale.Id=0;scale.Name="Adjustment scale";scale.Settings.Offset=0;scale.Settings.Scale=2;assert(MirvCam_SetModifier(scale));
  advancedfx::SequenceModifierClip a;a.Definition=shift.Id;a.Begin=.2;a.End=.9;assert(MirvCam_EditSequenceModifier(a,nullptr));
  auto b=a;b.Id=~std::uint64_t(0);b.Definition=scale.Id;b.Track=1;assert(MirvCam_EditSequenceModifier(b,nullptr));
  auto bad=b;bad.Id=~std::uint64_t(0);assert(!MirvCam_EditSequenceModifier(bad,nullptr));bad.Track=8;assert(!MirvCam_EditSequenceModifier(bad,nullptr));
  bad.Track=2;bad.Begin=bad.End;assert(!MirvCam_EditSequenceModifier(bad,nullptr));
  advancedfx::CameraPose p;auto evaluate=[&](double t){g_CameraEvaluationTime=t;assert(EvaluateSequence(t,p));return p.Position[0];};
  assert(std::abs(evaluate(.1)-1)<1e-7);assert(std::abs(evaluate(.3)-22)<1e-7);
  // The previous composite must stay unadjusted at a frozen transition boundary.
  assert(std::abs(g_SequencePreviousPose.Position[0]-1)<1e-7);
  assert(std::abs(evaluate(.6)-121)<1e-7);assert(std::abs(evaluate(.8)-220)<1e-7);assert(std::abs(evaluate(.9)-100)<1e-7);
  // A live frozen boundary pose remains valid across backwards scrubs while the
  // demo, camera sources and transition definitions are unchanged.
  const auto frozenBoundary = g_SequenceFrozenPoses.at(transition.Id);
  assert(std::abs(evaluate(.3)-22)<1e-7);
  assert(g_SequenceFrozenPoses.count(transition.Id));
  assert(g_SequenceFrozenPoses.at(transition.Id).Start == frozenBoundary.Start);
  assert(std::abs(g_SequenceFrozenPoses.at(transition.Id).Pose.Position[0] -
                  frozenBoundary.Pose.Position[0]) < 1e-9);
  assert(std::abs(evaluate(.6)-121)<1e-7);
  assert(std::abs(evaluate(.4)-22)<1e-7);
  assert(std::abs(evaluate(.6)-121)<1e-7);
  // Entering a frozen transition without rendering its start must still freeze
  // the outgoing source at TransitionStart, not at the requested scrub time.
  {
   const auto originalSource=g_CameraClips[0];
   const auto originalTransition=g_CameraClips[1];
   auto outgoingPath=originalSource;
   outgoingPath.Campath=true;
   outgoingPath.Target=g_Hook_VClient_RenderView.m_CamPaths.GetId(0);
   g_CameraClips[0]=outgoingPath;
   auto frozenTransition=originalTransition;frozenTransition.FreezeOutgoing=true;
   g_CameraClips[1]=frozenTransition;
   const double boundary=frozenTransition.TransitionStart();
   const bool oldPreview=g_RigPreview;
   const auto oldCameraSource=g_CameraSource;
   g_RigPreview=true;g_CameraSource=CameraSource::Sequence;
   g_SequenceFrozenPoses.clear();g_SequencePreviousPose={};
   g_SequencePreviousTime=-std::numeric_limits<double>::infinity();
   g_CameraEvaluationTime=boundary+.1;
   assert(EvaluateSequence(boundary+.1,p));
   assert(g_SequenceFrozenPoses.count(frozenTransition.Id));
   assert(std::abs(g_SequenceFrozenPoses.at(frozenTransition.Id).Pose.Position[0]-boundary)<1e-7);
   // A forward demo seek can skip over the transition start. It must use the
   // same boundary pose as a preview entered directly inside the blend.
   g_RigPreview=false;g_CameraSource=CameraSource::Sequence;
   g_SequenceFrozenPoses.clear();g_SequencePreviousPose={};
   g_SequencePreviousTime=-std::numeric_limits<double>::infinity();
   g_CameraEvaluationTime=boundary-.4;
   assert(EvaluateSequence(boundary-.4,p));
   g_VEngineClient->Skipping=true;
   g_CameraEvaluationTime=boundary+.1;
   assert(EvaluateSequence(boundary+.1,p));
   g_VEngineClient->Skipping=false;
   assert(g_SequenceFrozenPoses.count(frozenTransition.Id));
   assert(std::abs(g_SequenceFrozenPoses.at(frozenTransition.Id).Pose.Position[0]-boundary)<1e-7);
   // Scrubbing backward and forward afterwards preserves the captured boundary.
   g_CameraEvaluationTime=boundary-.1;assert(EvaluateSequence(boundary-.1,p));
   g_CameraEvaluationTime=boundary+.1;assert(EvaluateSequence(boundary+.1,p));
   assert(std::abs(g_SequenceFrozenPoses.at(frozenTransition.Id).Pose.Position[0]-boundary)<1e-7);
   g_RigPreview=oldPreview;g_CameraSource=oldCameraSource;
   g_CameraClips[0]=originalSource;g_CameraClips[1]=originalTransition;
   g_SequenceFrozenPoses.clear();g_SequencePreviousPose={};
   g_SequencePreviousTime=-std::numeric_limits<double>::infinity();
  }
  // Scrubbing backward must not accumulate effects; moving the camera cut must not move either adjustment.
  auto moved=transition;moved.Time=.55;assert(MirvCam_EditClip(moved));assert(MirvCam_SequenceModifiers()[0]==a);assert(MirvCam_EditClip(transition));
  // Adjacent clips share a track. A disabled clip does no work; fades affect only their own instance.
  auto adjacent=a;adjacent.Id=~std::uint64_t(0);adjacent.Begin=.9;adjacent.End=1.1;adjacent.Enabled=false;assert(MirvCam_EditSequenceModifier(adjacent,nullptr));assert(std::abs(evaluate(1)-100)<1e-7);
  auto faded=a;faded.FadeIn=.2;assert(MirvCam_EditSequenceModifier(faded,nullptr));assert(std::abs(evaluate(.3)-12)<1e-7);
  assert(MirvCam_EditSequenceModifier(a,nullptr));
  // Each live gesture takes one chronological history entry, while preserving immediate changes.
  std::uint64_t gesture=0;auto adjusted=a;adjusted.Influence=.2;assert(MirvCam_EditSequenceModifier(adjusted,&gesture)&&gesture);const auto count=g_CameraUndo.size();adjusted.Influence=.6;assert(MirvCam_EditSequenceModifier(adjusted,&gesture)&&g_CameraUndo.size()==count&&MirvCam_HistoryIndex(false)==gesture);
  assert(MirvCam_HistoryUndo(false)&&MirvCam_SequenceModifiers()[0]==a);assert(MirvCam_HistoryUndo(true)&&MirvCam_SequenceModifiers()[0]==adjusted);
  assert(MirvCam_EditSequenceModifier(a,nullptr));
  auto unique=a;assert(MirvCam_MakeSequenceModifierUnique(a.Id,unique)&&unique.Definition!=a.Definition);assert(MirvCam_HistoryUndo(false)&&MirvCam_SequenceModifiers()[0]==a);assert(MirvCam_HistoryUndo(true)&&MirvCam_SequenceModifiers()[0]==unique);assert(MirvCam_HistoryUndo(false));
  // The whole sequence export uses the same adjustment stack, including hard range boundaries.
  assert(MirvCam_Bake(bake.c_str(),"sequence",0,1,.1));assert(baked.Load(bake.c_str()));assert(std::abs(baked.Eval(.3).X-22)<1e-6&&std::abs(baked.Eval(.8).X-220)<1e-6&&std::abs(baked.Eval(.9).X-100)<1e-6);
  const auto savedAdjustments=MirvCam_SequenceModifiers();auto &tempo=advancedfx::TimelineTimebase();tempo.Mode=2;tempo.BPM=127.5;tempo.Origin=420.125;tempo.OffsetMs=-3.25;tempo.Numerator=7;tempo.Denominator=8;tempo.Division=16;tempo.Tuplet=3;assert(MirvCam_SaveProject(file.c_str()));tempo={};assert(MirvCam_LoadProject(file.c_str()));assert(MirvCam_SequenceModifiers()==savedAdjustments&&tempo.Mode==2&&tempo.BPM==127.5&&tempo.Origin==420.125&&tempo.OffsetMs==-3.25&&tempo.Numerator==7&&tempo.Denominator==8&&tempo.Division==16&&tempo.Tuplet==3);
  // A v9 project has no adjustment section. Loading it retains the legacy links and clears independent adjustments.
  std::ifstream in(std::filesystem::path(file),std::ios::binary);std::string v11((std::istreambuf_iterator<char>(in)),{});in.close();
  {auto legacy=v11;auto end=legacy.rfind("END\\n");assert(end!=std::string::npos);auto pos=legacy.rfind('\\n',end-2)+1;legacy.erase(pos,end-pos);legacy.replace(0,18,"HLAE_CINEMATIC 10\\n");std::ofstream old(std::filesystem::path(file),std::ios::binary|std::ios::trunc);old<<legacy;old.close();assert(MirvCam_LoadProject(file.c_str())&&MirvCam_SequenceModifiers()==savedAdjustments&&tempo.Mode==0);}
  {auto legacy=v11;auto pos=legacy.rfind("END\\n");assert(pos!=std::string::npos);for(size_t i=0;i<savedAdjustments.size()+2;++i)pos=legacy.rfind('\\n',pos-2)+1;legacy.erase(pos,legacy.rfind("END\\n")-pos);legacy.replace(0,18,"HLAE_CINEMATIC 9\\n");std::ofstream old(std::filesystem::path(file),std::ios::binary|std::ios::trunc);old<<legacy;old.close();assert(MirvCam_LoadProject(file.c_str())&&MirvCam_SequenceModifiers().empty()&&tempo.Mode==0);}
  {std::ofstream restore(std::filesystem::path(file),std::ios::binary|std::ios::trunc);restore<<v11;restore.close();assert(MirvCam_LoadProject(file.c_str()));}
  // Explicit legacy conversion is atomic and can be undone. Source deletion leaves adjustments independent.
  auto base=g_CameraClips.front();advancedfx::CameraClipModifier legacy;legacy.Id=shift.Id;legacy.Begin=.05;legacy.End=.15;base.Modifiers={legacy};assert(MirvCam_EditClip(base));advancedfx::SequenceModifierClip converted;assert(MirvCam_ConvertClipModifier(base.Id,0,0,converted));assert(g_CameraClips.front().Modifiers.empty()&&std::abs(converted.Begin-(base.Time+legacy.Begin))<1e-9);assert(MirvCam_HistoryUndo(false)&&g_CameraClips.front().Modifiers==base.Modifiers);base.Modifiers.clear();assert(MirvCam_EditClip(base));
  assert(MirvCam_RemoveClip(original.Id));assert(MirvCam_SequenceModifiers()==savedAdjustments);assert(MirvCam_HistoryUndo(false));
  assert(MirvCam_RemoveModifier(shift.Id)&&MirvCam_SequenceModifiers().size()==1);assert(MirvCam_HistoryUndo(false)&&MirvCam_SequenceModifiers()==savedAdjustments);assert(MirvCam_RemoveModifier(shift.Id));assert(MirvCam_RemoveModifier(scale.Id));assert(MirvCam_SequenceModifiers().empty());assert(MirvCam_EditClip(original));
 }
 // Exercise the actual mixed camera -> path -> camera export, including rotation and FOV.
 auto changedCamera=g_CameraRigs.at("B").Rig.Pose;changedCamera.Rotation=Afx::Math::Quaternion::FromQREulerAngles(Afx::Math::QREulerAngles::FromQEulerAngles({0,90,0}));changedCamera.Fov=110;assert(MirvCam_EditCamera(g_CameraRigs.at("B").Id,changedCamera));
 advancedfx::CameraClip pathClip;pathClip.Campath=true;pathClip.Target=g_Hook_VClient_RenderView.m_CamPaths.GetId(0);pathClip.Time=1.2;pathClip.Blend=.1;assert(MirvCam_EditClip(pathClip));advancedfx::CameraClip returnClip;returnClip.Target=g_CameraRigs.at("B").Id;returnClip.Time=1.8;returnClip.Blend=.2;assert(MirvCam_EditClip(returnClip));if(!MirvCam_Bake(bake.c_str(),"sequence",-1,2,.05)){std::cerr<<MirvCam_BakeStatus()<<"\\n";std::abort();}assert(baked.Load(bake.c_str()));assert(std::abs(baked.Eval(-.5).X-1)<.01&&std::abs(baked.Eval(1.4).X-1.4)<.01&&std::abs(baked.Eval(1.9).X-50.95)<.02);assert(std::abs(baked.Eval(2).GetEulerAngles().Yaw-90)<.01&&std::abs(baked.Eval(2).Fov-110)<.01);assert(MirvCam_BakeStatus().find("All sampled poses are identical")==std::string::npos);
 // Full bake -> collection load -> key markers and evaluation, with a selected
 // camera and sequence playback still enabled. Snapshot expectations before
 // loading replaces the source path referenced by the original sequence.
 {auto &paths=g_Hook_VClient_RenderView.m_CamPaths;const auto before=paths.CaptureState();
 std::vector<std::pair<double,advancedfx::CameraPose>> expected;
 for(auto key=baked.GetBegin();key!=baked.GetEnd();++key){g_CameraEvaluationTime=key.GetTime();advancedfx::CameraPose pose;assert(EvaluateSequence(key.GetTime(),pose));expected.emplace_back(key.GetTime(),pose);}
 command({"mirv_cam","preview","B"});g_SequencePlaying=true;assert(paths.LoadOne(bake.c_str()));auto marker=path.GetBegin();
 for(const auto &sample:expected){assert(marker!=path.GetEnd()&&std::abs(marker.GetTime()-sample.first)<1e-9);const auto &value=marker.GetValue();const auto evaluated=path.Eval(sample.first);assert(std::abs(value.X-sample.second.Position[0])<1e-6&&std::abs(value.Y-sample.second.Position[1])<1e-6&&std::abs(value.Z-sample.second.Position[2])<1e-6);assert(std::abs(evaluated.X-value.X)<1e-6&&std::abs(evaluated.Fov-sample.second.Fov)<1e-6);assert(1-std::abs(Afx::Math::DotProduct(evaluated.R,sample.second.Rotation))<1e-9);++marker;}
 assert(marker==path.GetEnd());paths.RestoreState(before);g_SequencePlaying=false;MirvCam_EndRigPreview();}
 // Pose-local filters share the native campath filter math and survive projects.
 for(auto type:{CamPath::ModifierType::Limits,CamPath::ModifierType::Remap}){
 MirvCameraModifier filter;filter.Name="Filter test";filter.Settings.Type=type;filter.Settings.Begin=0;filter.Settings.End=2;filter.Settings.FadeIn=filter.Settings.FadeOut=0;filter.Settings.Amplitude[3]=1;filter.Settings.Lower=50;filter.Settings.Upper=80;filter.Settings.Softness=5;filter.Settings.Scale=.5;filter.Settings.Offset=3;assert(MirvCam_SetModifier(filter));
 CamPathValue pose(0,0,0,0,0,0,100);auto filtered=pose;assert(CamPath::ApplyPoseModifier(filtered,filter.Settings,1));CamPath native;native.PositionInterpMethod_set(CamPath::DI_LINEAR);native.RotationInterpMethod_set(CamPath::QI_SLINEAR);native.FovInterpMethod_set(CamPath::DI_LINEAR);native.Add(0,pose);native.Add(2,pose);assert(native.SetModifiers({filter.Settings}));assert(std::abs(native.Eval(1).Fov-filtered.Fov)<1e-6);
 assert(MirvCam_SaveProject(file.c_str()));assert(MirvCam_LoadProject(file.c_str()));assert(MirvCam_Modifiers().back().Settings.Type==type);assert(MirvCam_RemoveModifier(filter.Id));}
 assert(g_CameraClips[1].BlendCurve==2);
 // Overlapping envelopes: A -> B remains active while B -> path and path -> B begin.
 // Source-block edit points must not constrain transition duration.
 {auto oldB=g_CameraClips[1],oldPath=g_CameraClips[2],oldReturn=g_CameraClips[3];
 auto b=oldB;b.Blend=1.3;b.BlendCurve=1;assert(MirvCam_EditClip(b));
 auto p=oldPath;p.TransitionOffset=-.3;p.Blend=1.1;p.BlendCurve=1;p.RotationCurve=2;
 p.FovCurve=1;p.CurvedPath=true;p.HandleOut={{12,4,0}};p.HandleIn={{-8,3,0}};
 assert(MirvCam_EditClip(p));
 auto q=oldReturn;q.TransitionOffset=-.2;q.Blend=.8;q.BlendCurve=1;
 assert(MirvCam_EditClip(q));
 assert(g_CameraClips[1].TransitionStart()==.5&&std::abs(g_CameraClips[2].TransitionStart()-.9)<1e-9);
 assert(std::abs(g_CameraClips[3].TransitionStart()-1.6)<1e-9);
 auto wrong=p;wrong.TransitionOffset=-1.0;assert(!MirvCam_EditClip(wrong));
 wrong=p;wrong.HandleOut[0]=std::numeric_limits<double>::infinity();assert(!MirvCam_EditClip(wrong));
 const double t=1.7;g_CameraEvaluationTime=t;
 advancedfx::CameraPose expected,from,arrived,result;
 assert(EvaluateClipSource(g_CameraClips[0],t,expected));
 for(size_t i=1;i<g_CameraClips.size();++i)
 {const auto &c=g_CameraClips[i];assert(EvaluateClipSource(c,t,arrived));from=expected;
 assert(BlendCameraPoses(from,arrived,(t-c.TransitionStart())/c.Blend,result,c.BlendCurve,&c));expected=result;}
 assert(EvaluateSequence(t,result));
 assert(std::abs(result.Position[0]-expected.Position[0])<1e-7);
 assert(std::abs(result.Position[1]-expected.Position[1])<1e-7);
 assert(std::abs(result.Fov-expected.Fov)<1e-7);
 // Scrubbing with an explicit cached scene must sample the frozen outgoing pose
 // at the transition start, not borrow an arbitrary recently rendered pose.
 auto frame=std::make_shared<advancedfx::SceneCache::Frame>();cachedFrame=frame;g_BakingCamera=true;
 p.FreezeOutgoing=true;assert(MirvCam_EditClip(p));
 g_CameraEvaluationTime=t;advancedfx::CameraPose cachedFirst,cachedAfter,cachedAgain;
 assert(EvaluateSequence(t,cachedFirst));
 g_CameraEvaluationTime=1.95;assert(EvaluateSequence(1.95,cachedAfter));
 g_CameraEvaluationTime=t;assert(EvaluateSequence(t,cachedAgain));
 assert(std::abs(cachedFirst.Position[0]-cachedAgain.Position[0])<1e-7);
 g_BakingCamera=false;cachedFrame.reset();cached=false;
 // In-world dashed guide must sample the selected transition without
 // modifying live rigs, sequence history, or the current displayed pose.
 const auto originalRigState=g_CameraRigs.at("B").LastWorld;
 const auto originalPreviousTime=g_SequencePreviousTime;
 const auto originalPreviousPose=g_SequencePreviousPose;
 // Independently calculate the expected frozen release pose at the transition
 // boundary, using the same isolated evaluator state as the guide sampler.
 const auto guideRigsBefore=g_CameraRigs;
 for(auto &entry:g_CameraRigs) entry.second=CloneCameraDefinition(entry.second);
 const auto guideFrozenBefore=g_SequenceFrozenPoses;
 const auto guidePreviousPoseBefore=g_SequencePreviousPose;
 const auto guidePreviousTimeBefore=g_SequencePreviousTime;
 const bool guideInspectingBefore=g_InspectingSequence,guideBakingBefore=g_BakingCamera;
 const auto guideFrameBefore=g_BakeFrame;
 const double guideTimeBefore=g_CameraEvaluationTime;
 const int guideEvaluationFrameBefore=g_CameraEvaluationFrame;
 const auto guideFailureBefore=g_CameraFailureReason;
 g_SequenceFrozenPoses.clear();g_SequencePreviousPose={};
 g_SequencePreviousTime=-std::numeric_limits<double>::infinity();
 g_InspectingSequence=true;g_BakingCamera=false;g_BakeFrame.reset();
 g_CameraEvaluationFrame=-1;g_CameraEvaluationTime=p.TransitionStart();
 const auto guideClipIt=std::find_if(g_CameraClips.begin(),g_CameraClips.end(),
  [&](const auto &clip){return clip.Id==p.Id;});
 assert(guideClipIt!=g_CameraClips.end());
 const size_t guideClipIndex=size_t(guideClipIt-g_CameraClips.begin());
 advancedfx::CameraPose expectedGuideStart;
 assert(EvaluateSequenceComposite(p.TransitionStart(),guideClipIndex,expectedGuideStart,true));
 assert(ApplySequenceModifiers(p.TransitionStart(),expectedGuideStart));
 g_CameraRigs=guideRigsBefore;
 g_SequenceFrozenPoses=guideFrozenBefore;
 g_SequencePreviousPose=guidePreviousPoseBefore;
 g_SequencePreviousTime=guidePreviousTimeBefore;
 g_InspectingSequence=guideInspectingBefore;g_BakingCamera=guideBakingBefore;
 g_BakeFrame=guideFrameBefore;g_CameraEvaluationTime=guideTimeBefore;
 g_CameraEvaluationFrame=guideEvaluationFrameBefore;g_CameraFailureReason=guideFailureBefore;
 const auto dashes=MirvCam_TransitionGuideLines(p.Id);
 assert(dashes.size()==12);
 // Freeze outgoing must start at the actual outgoing composite, not (0,0,0).
 for(int axis=0;axis<3;++axis)
  assert(std::abs(dashes.front().A[axis]-expectedGuideStart.Position[axis])<1e-7);
 // The last visible dash must reach the actual moving source at envelope end.
 advancedfx::CameraPose endpoint;
 assert(EvaluateClipSource(p,p.TransitionStart()+p.Blend,endpoint));
 for(int axis=0;axis<3;++axis) assert(std::abs(dashes.back().B[axis]-endpoint.Position[axis])<1e-7);
 for(const auto &dash:dashes)for(int axis=0;axis<3;++axis)
  assert(std::isfinite(dash.A[axis])&&std::isfinite(dash.B[axis]));
 assert(g_SequencePreviousTime==originalPreviousTime);
 assert(g_SequencePreviousPose.Position[0]==originalPreviousPose.Position[0]);
 assert(g_CameraRigs.at("B").LastWorld.Position[0]==originalRigState.Position[0]);
 // The renderer builds at most one dirty guide per snapshot, then serves
 // cached geometry even if the playhead or selected clip changes.
 bool budget=true;
 auto guides=MirvCam_CachedTransitionGuides(p.Id,budget);
 assert(!budget&&guides.size()==1&&guides.front().Id==p.Id&&guides.front().Lines.size()==12);
 for(int i=0;i<2;++i){budget=true;guides=MirvCam_CachedTransitionGuides(p.Id,budget);assert(!budget);}
 budget=true;g_CameraEvaluationTime+=.123;guides=MirvCam_CachedTransitionGuides(q.Id,budget);
 assert(budget&&guides.size()==3);
 const auto oldOffset=path.GetOffset();assert(path.SetOffset(oldOffset+.1));
 budget=true;guides=MirvCam_CachedTransitionGuides(p.Id,budget);assert(!budget&&guides.size()==1&&guides.front().Id==p.Id);
 assert(std::abs(guides.front().Lines.back().B[0]-dashes.back().B[0])>.01);
 assert(path.SetOffset(oldOffset));
 budget=true;guides=MirvCam_CachedTransitionGuides(p.Id,budget);assert(!budget);
 auto edited=p;edited.HandleOut[0]+=20;assert(MirvCam_EditClip(edited));
 budget=true;guides=MirvCam_CachedTransitionGuides(p.Id,budget);assert(!budget&&guides.size()==1);
 assert(MirvCam_HistoryUndo(false));
 budget=true;guides=MirvCam_CachedTransitionGuides(p.Id,budget);assert(!budget&&guides.size()==1);
 // A growing scene cache must not recalculate already covered transitions.
 auto oldFrames=cameraFrames;auto oldFrame=cachedFrame;
 cameraFrames.clear();for(int i=0;i<=4;++i){advancedfx::SceneCache::Frame f;f.DemoTime=f.ClientTime=i;cameraFrames.push_back(f);}
 ++cameraFramesRevision;cached=true;cachedFrame=std::make_shared<advancedfx::SceneCache::Frame>();
 for(int i=0;i<3;++i){budget=true;guides=MirvCam_CachedTransitionGuides(p.Id,budget);assert(!budget);}
 assert(guides.size()==3);
 auto appended=cameraFrames.back();appended.DemoTime=appended.ClientTime=5;cameraFrames.push_back(appended);++cameraFramesRevision;
 budget=true;guides=MirvCam_CachedTransitionGuides(p.Id,budget);assert(budget&&guides.size()==3);
 cameraFrames.clear();cachedFrame.reset();++cameraFramesRevision;
 budget=true;guides=MirvCam_CachedTransitionGuides(p.Id,budget);assert(!budget&&guides.empty());
 cameraFrames=std::move(oldFrames);cachedFrame=oldFrame;cached=false;++cameraFramesRevision;
 assert(MirvCam_SaveProject(file.c_str()));assert(MirvCam_LoadProject(file.c_str()));
 assert(g_CameraClips[2].FreezeOutgoing&&g_CameraClips[2].CurvedPath&&
 std::abs(g_CameraClips[2].TransitionOffset+.3)<1e-9&&g_CameraClips[2].HandleOut[0]==12);
 assert(MirvCam_EditClip(oldB));assert(MirvCam_EditClip(oldPath));assert(MirvCam_EditClip(oldReturn));
 assert(MirvCam_SaveProject(file.c_str())); // Restore the original fixture for later tests.
 }
 // Attached/aimed settings and identity survive save/load with unavailable live entities.
 advancedfx::CameraPose target;target.Position[0]=100;targets[5]=target;playerUsers[5]=6;
 command({"mirv_cam","attach","5","-1","0","0","0"});const auto attached=g_CameraRigName;const auto identity=g_CameraRigs.at(attached).CacheIdentity;advancedfx::CameraMotion savedMotion;savedMotion.FollowHalfLife=.2;savedMotion.RotationHalfLife=.1;savedMotion.BoneHalfLife=.075;savedMotion.TurnRate=135;savedMotion.OrbitSpeed=30;savedMotion.PreserveFraming=true;savedMotion.FramingMargin=.2;savedMotion.BonePositionInfluence=.4;savedMotion.BoneRotationInfluence=.3;savedMotion.BonePositionLimit=6;savedMotion.BoneRotationLimit=15;assert(MirvCam_EditMotion(g_CameraRigs.at(attached).Id,savedMotion));savedMotion=g_CameraRigs.at(attached).Rig.Motion;MirvCameraCollisionSettings savedCollision;savedCollision.Radius=3.5;savedCollision.ReturnHalfLife=.67;assert(MirvCam_EditCollision(g_CameraRigs.at(attached).Id,savedCollision));
 assert(aimCommand({"mirv_aim","camera",name.c_str(),"entityIndex","5"}));assert(aimCommand({"mirv_aim","camera",name.c_str(),"active","1"}));assert(aimCommand({"mirv_aim","camera",name.c_str(),"snapTo","0"}));
 assert(MirvCam_SaveProject(file.c_str()));command({"mirv_cam","preview",attached.c_str()});targets.clear();assert(MirvCam_LoadProject(file.c_str())&&!g_RigPreview&&!nativePreview);assert(g_CameraRigs.at(attached).Rig.Attached&&g_CameraRigs.at(attached).CacheIdentity==identity);assert(g_CameraRigs.at(name).Aim->Active&&!g_CameraRigs.at(name).Aim->SnapTo&&g_CameraRigs.at(name).AimTarget);
 assert(g_CameraRigs.at(attached).Rig.CollisionOverride && *g_CameraRigs.at(attached).Rig.CollisionOverride==savedCollision.ForAttachment());
 assert(g_CameraRigs.at(attached).Rig.Motion==savedMotion&&g_CameraRigs.at(attached).HasBoneReference&&g_CameraRigs.at(attached).BoneReference.Valid());assert(!MirvCam_Bake(bake.c_str(),attached.c_str(),0,1,.1));
 auto frame=std::make_shared<advancedfx::SceneCache::Frame>();advancedfx::SceneCache::Entity e;e.Identity=identity;e.Origin[0]=500;frame->Entities.push_back(e);cachedFrame=frame;
 const auto previous= g_CameraRigs.at(attached).LastWorld.Position[0];assert(MirvCam_Bake(bake.c_str(),attached.c_str(),0,1,.1));assert(g_CameraRigs.at(attached).LastWorld.Position[0]==previous&&!g_BakingCamera);
 advancedfx::CameraPose observed;observed.Position[0]=123;observed.Rotation=Afx::Math::Quaternion::FromQREulerAngles(Afx::Math::QREulerAngles::FromQEulerAngles({10,30,0}));observed.Fov=80;frame->Cameras.push_back({g_CameraRigs.at(name).Id,g_CameraRigs.at(name).Definition,observed});assert(MirvCam_Bake(bake.c_str(),name.c_str(),0,1,.1));assert(baked.Load(bake.c_str())&&std::abs(baked.Eval(.5).X-123)<.01&&std::abs(baked.Eval(.5).GetEulerAngles().Yaw-30)<.01);frame->Cameras.clear();
 // Dense classic XML remains loadable independently of the drawing stress fixture.
 CamPath dense;dense.PositionInterpMethod_set(CamPath::DI_LINEAR);dense.RotationInterpMethod_set(CamPath::QI_SLINEAR);dense.FovInterpMethod_set(CamPath::DI_LINEAR);auto denseState=dense.CaptureState();for(int i=0;i<=4096;++i)denseState.Keys.emplace(i*.01,CamPathValue(i*.01,5*std::sin(i*.02),0,0,0,0,90));dense.RestoreState(denseState);assert(dense.ExportClassic(bake.c_str(),.01));CamPath denseLoaded;assert(denseLoaded.Load(bake.c_str())&&denseLoaded.GetSize()>=4097&&std::abs(denseLoaded.Eval(20).X-20)<1e-6);
 // Unsupported custom aim serialization and malformed/truncated input are transactional.
 std::ifstream savedInput(std::filesystem::path(file),std::ios::binary);std::string originalBytes((std::istreambuf_iterator<char>(savedInput)),{});savedInput.close();
 auto custom=new IMirvVecAngCalc(5);g_CameraRigs.at(name).Aim->Source_set(custom);assert(!MirvCam_SaveProject(file.c_str()));std::ifstream unchanged(std::filesystem::path(file),std::ios::binary);std::string unchangedBytes((std::istreambuf_iterator<char>(unchanged)),{});assert(unchangedBytes==originalBytes);unchanged.close();assert(MirvCam_LoadProject(file.c_str()));
 const auto countBefore=g_CameraRigs.size();for(size_t cut:{size_t(0),originalBytes.size()/2,originalBytes.size()-5}){std::ofstream truncated(std::filesystem::path(file),std::ios::binary|std::ios::trunc);truncated.write(originalBytes.data(),cut);truncated.close();assert(!MirvCam_LoadProject(file.c_str())&&g_CameraRigs.size()==countBefore&&path.GetSize()==2);}

 // Restore the valid fixture after malformed-file checks.
 {std::ofstream restored(std::filesystem::path(file),std::ios::binary|std::ios::trunc);restored.write(originalBytes.data(),originalBytes.size());}
 // Project replacement must clear both snapshots and chronological dispatch metadata.
 assert(MirvCam_LoadProject(file.c_str()));
 assert(g_CameraUndo.empty()&&g_CameraRedo.empty()&&g_CameraUndoIndices.empty()&&g_CameraRedoIndices.empty());
 assert(MirvCam_HistoryIndex(false)==0&&MirvCam_HistoryIndex(true)==0);
 auto fresh=g_CameraRigs.at(name).Rig.Pose;fresh.Fov+=1;assert(MirvCam_EditCamera(g_CameraRigs.at(name).Id,fresh));
 const auto freshEdit=MirvCam_HistoryIndex(false);assert(freshEdit&&MirvCam_HistoryUndo(false));assert(MirvCam_HistoryIndex(true)==freshEdit);
 assert(MirvCam_LoadProject(file.c_str())&&MirvCam_HistoryIndex(false)==0&&MirvCam_HistoryIndex(true)==0);
 // A disappearing outgoing target uses the same historical fallback during baking,
 // regardless of cached-preview state or the last live camera pose.
 MirvCam_ClearClips();cached=false;cachedFrame.reset();cameraFrames.clear();
 targets[5]=target;command({"mirv_cam","attach","5","-1","0","0","0"});
 auto &outgoing=g_CameraRigs.at(g_CameraRigName);const auto outgoingId=outgoing.Id;
 g_Hook_VClient_RenderView.LastCameraOrigin[0]=200;command({"mirv_cam","add","Fallback incoming"});
 advancedfx::CameraClip outgoingClip;outgoingClip.Target=outgoingId;outgoingClip.Time=0;assert(MirvCam_EditClip(outgoingClip));
 advancedfx::CameraClip incomingClip;incomingClip.Target=g_CameraRigs.at("Fallback incoming").Id;incomingClip.Time=1;incomingClip.Blend=1;assert(MirvCam_EditClip(incomingClip));
 // A tracked source without historical coverage must not be projected at
 // an unrelated live entity position in a past/future transition guide.
 assert(MirvCam_TransitionGuideLines(incomingClip.Id).empty());
 advancedfx::SceneCache::Frame historical;historical.ClientTime=.95;advancedfx::SceneCache::Entity historicalTarget;historicalTarget.Identity=outgoing.CacheIdentity;historicalTarget.Origin[0]=100;historical.Entities.push_back(historicalTarget);cameraFrames.push_back(historical);++cameraFramesRevision;
 cachedFrame=std::make_shared<const advancedfx::SceneCache::Frame>();targets.clear();outgoing.LastWorld.Position[0]=999;
 g_BakingCamera=true;g_BakeFrame=cachedFrame;g_CameraEvaluationTime=1.5;
 advancedfx::CameraPose expectedOff,expectedOn;assert(EvaluateSequence(1.5,expectedOff));cached=true;assert(EvaluateSequence(1.5,expectedOn));
 assert(std::abs(expectedOff.Position[0]-150)<1e-6&&std::abs(expectedOn.Position[0]-150)<1e-6);
 g_BakingCamera=false;g_BakeFrame.reset();
 for(bool preview:{false,true}){cached=preview;assert(MirvCam_Bake(bake.c_str(),"sequence",1.5,1.6,.05));assert(baked.Load(bake.c_str())&&std::abs(baked.Eval(1.5).X-150)<1e-6);}
 cached=false;
 std::filesystem::remove(std::filesystem::path(file));std::filesystem::remove(std::filesystem::path(bake));std::cout<<"Project persistence and classic bake checks passed\\n";
}
'''
if args.project:
 injected=r'''
 cachedFrame.reset();cached=false;assert(MirvCam_LoadProject(PROJECT));g_CameraDemoKey=g_SequenceDemo;
 const double first=g_CameraClips.front().Time,last=g_CameraClips.back().Time+g_CameraClips.back().Blend+1;
 auto previousFile=std::filesystem::path(bake);{std::ofstream sentinel(previousFile);sentinel<<"older export";}
 assert(!MirvCam_Bake(bake.c_str(),"sequence",first,last,.1));std::cout<<"Actual project without target coverage: "<<MirvCam_BakeStatus()<<"\n";assert(MirvCam_BakeStatus().find("Camera 1")!=std::string::npos);{std::ifstream retained(previousFile);std::string value;std::getline(retained,value);assert(value=="older export");}
 auto tracking=std::make_shared<advancedfx::SceneCache::Frame>();auto &trackedRig=g_CameraRigs.at("Camera 1");tracking->Cameras.push_back({trackedRig.Id,trackedRig.Definition,trackedRig.LastWorld});cachedFrame=tracking;
 assert(MirvCam_Bake(bake.c_str(),"sequence",first,last,.1));CamPath result;assert(result.Load(bake.c_str()));const auto start=result.Eval(first),end=result.Eval(last);assert(std::abs(start.X-end.X)>1);std::cout<<"Actual project with recorded camera coverage: "<<MirvCam_BakeStatus()<<"\n";
 // Reproduce the reported reduced setup: only the first fixed camera and its campath.
 assert(MirvCam_RemoveClip(g_CameraClips.back().Id));MirvCam_ClearCameraSelection();const auto &lastPath=g_Hook_VClient_RenderView.m_CamPath;const double reducedEnd=lastPath.GetOffset()+lastPath.GetUpperBound();cachedFrame.reset();assert(MirvCam_Bake(bake.c_str(),"sequence",first,reducedEnd,.1));assert(result.Load(bake.c_str()));assert(std::abs(result.Eval(first).X-result.Eval(reducedEnd).X)>1);assert(MirvCam_BakeStatus().find("Sampled 2 of 2 sequence clips")!=std::string::npos);
 std::filesystem::remove(previousFile);
 '''.replace('PROJECT','L'+json.dumps(str(args.project.resolve())))
 s=s.replace(' std::filesystem::remove(std::filesystem::path(file));',injected+' std::filesystem::remove(std::filesystem::path(file));',1)
if args.baked:
 injected=r'''
 CamPath direct;assert(direct.Load(BAKED));assert(g_Hook_VClient_RenderView.m_CamPaths.LoadOne(BAKED));assert(direct.CaptureState().Keys==g_Hook_VClient_RenderView.m_CamPath.CaptureState().Keys);auto &imported=g_Hook_VClient_RenderView.m_CamPath;assert(imported.GetSize()>2&&imported.CanEval());const auto importedFirst=imported.Eval(imported.GetLowerBound()),importedLast=imported.Eval(imported.GetUpperBound());assert(std::abs(importedFirst.X-importedLast.X)+std::abs(importedFirst.Y-importedLast.Y)+std::abs(importedFirst.Z-importedLast.Z)>1);std::cout<<"Supplied classic XML through collection loader: "<<imported.GetSize()<<" keys; first position "<<importedFirst.X<<", "<<importedFirst.Y<<", "<<importedFirst.Z<<"; last position "<<importedLast.X<<", "<<importedLast.Y<<", "<<importedLast.Z<<"\n";
 '''.replace('BAKED','L'+json.dumps(str(args.baked.resolve())))
 s=s.replace(' std::filesystem::remove(std::filesystem::path(file));',injected+' std::filesystem::remove(std::filesystem::path(file));',1)
if args.stock_ref:
 s=s.replace(' // Full bake -> collection load', ' std::filesystem::copy_file(std::filesystem::path(bake), std::filesystem::path(STOCKFILE),std::filesystem::copy_options::overwrite_existing);\n // Full bake -> collection load'.replace('STOCKFILE','L'+json.dumps(str(out/'mixed-sequence.xml'))))
# Keep this symbol check in a separate translation unit. A same-TU test
# accidentally passed when the guide function had internal/anonymous linkage.
s=s.replace('int main(){','extern "C" bool VerifyTransitionGuideExternalLink();\nint main(){assert(VerifyTransitionGuideExternalLink());',1)
link_probe=out/'transition_guide_link_probe.cpp'
link_probe.write_text('''#include <shared/CameraRig.h>
#include <cstdint>
#include <vector>
std::vector<advancedfx::CameraGuideLine> MirvCam_TransitionGuideLines(std::uint64_t);
extern "C" bool VerifyTransitionGuideExternalLink() {
    return MirvCam_TransitionGuideLines(~std::uint64_t(0)).empty();
}
''')
source=out/'project.cpp';source.write_text(s)
cmd=['g++','-std=c++17','-O1','-g','-Dabstract=','-include',str(root/'tests/fork_features/support/msvc_crt_compat.h'),'-I'+str(root),'-I'+str(root/'AfxHookSource'),str(source),str(root/'shared/CamPath.cpp'),str(root/'shared/AfxMath.cpp'),str(root/'shared/CommandSystem.cpp'),str(root/'shared/AfxConsole.cpp'),'-o',str(out/'project')]
if args.sanitize:cmd[1:1]=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
# Cache the large shared translation units between iterations; always rebuild
# the adapter because it includes the implementation being tested.
base=cmd[:cmd.index(str(source))];objects=[]
headers=max(p.stat().st_mtime for p in (root/'shared').rglob('*.h') if p.name not in ('SceneCache.h','CameraRig.h'))
for arg in cmd[cmd.index(str(source))+1:cmd.index('-o')]:
 path=Path(arg);obj=out/(path.name+('.asan.o' if args.sanitize else '.o'))
 if not obj.exists() or obj.stat().st_mtime<max(path.stat().st_mtime,headers):
  r=subprocess.run(base+['-c',str(path),'-o',str(obj)],capture_output=True,text=True)
  if r.returncode:print(r.stderr[-8000:]);raise SystemExit(r.returncode)
 objects.append(str(obj))
cmd=base+[str(source),str(link_probe)]+objects+['-o',str(out/'project')]
r=subprocess.run(cmd,capture_output=True,text=True)
if r.returncode:print(r.stderr[-8000:]);raise SystemExit(r.returncode)
r=subprocess.run([str(out/'project')],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'));print(r.stdout+r.stderr)
if r.returncode==0 and args.stock_ref:
 subprocess.run([sys.executable,str(root/'tests/fork_features/scripts/stock_bake.py'),str(out/'mixed-sequence.xml'),'--ref',args.stock_ref],check=True)
raise SystemExit(r.returncode)
