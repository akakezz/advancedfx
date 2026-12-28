from pathlib import Path
import subprocess,re,os
import argparse,tempfile
parser=argparse.ArgumentParser(description="Run the actual overlay UI headlessly with Dear ImGui, using fake engine services.")
parser.add_argument("--imgui-dir",type=Path,required=True)
parser.add_argument("--build-dir",type=Path,default=Path(tempfile.gettempdir())/"hlae-paper-ui-tests")
parser.add_argument("--sanitize",action="store_true")
args=parser.parse_args()
root=Path(__file__).resolve().parents[3];imgui=args.imgui_dir.resolve();out=args.build_dir.resolve();out.mkdir(parents=True,exist_ok=True)
from overlay_source_extract import braced_region, marker_at, marker_before, source_region
s=(root/'AfxHookSource/CameraOverlay.cpp').read_text();s=s[re.search(r'namespace AfxHookSource\s*\{\s*namespace CameraOverlay\s*\{',s).start():]
# Test-only tracing for adjustment group resize diagnosis. This instruments the
# generated headless translation unit, never the production source on disk.
s=s.replace(
 "      groupDragEdge = edge;\n      groupDragging = true;",
 "      groupDragEdge = edge;\n      if (selectedGroup.size() > 1) { ::g_TestAdjustmentGroupResizeStarted = true; ::g_TestAdjustmentGroupResizeEdge = edge; }\n      std::fprintf(stderr, \"[ADJUSTMENT GROUP START] count=%zu edge=%d mouse=%d first=%.9f..%.9f\\n\", selectedGroup.size(), edge, mouseTick, selectedGroup.front().Begin, selectedGroup.front().End);\n      groupDragging = true;",
 1)
s=s.replace(
 "const int deltaTicks = mouseTick - groupMouseStart;",
 "const int deltaTicks = mouseTick - groupMouseStart;\n     std::fprintf(stderr, \"[ADJUSTMENT GROUP DRAG] count=%zu edge=%d mouse=%d start=%d deltaTicks=%d\\n\", groupOriginal.size(), groupDragEdge, mouseTick, groupMouseStart, deltaTicks);",
 1)
s=s.replace(
 "const double clampedDelta = std::clamp(targetDemo - anchorDemo, minDelta, maxDelta);",
 "const double clampedDelta = std::clamp(targetDemo - anchorDemo, minDelta, maxDelta);\n      std::fprintf(stderr, \"[ADJUSTMENT GROUP DELTA] anchor=%.9f target=%.9f min=%.9f max=%.9f clamped=%.9f\\n\", anchorDemo, targetDemo, minDelta, maxDelta, clampedDelta);",
 1)
s=s.replace(
 "label.c_str(), &hovered, true, selected || ghost, -1, false, !ghost, interactiveSelectionId);",
 "label.c_str(), &hovered, true, selected || ghost, -1, false, !ghost, interactiveSelectionId);\n   if (clip.Id >= 501 && clip.Id <= 503 && ImGui::IsMouseClicked(0)) std::fprintf(stderr, \"[ADJUSTMENT SPAN CLICK] id=%llu begin=%d end=%d choose=%d hovered=%d haveMouse=%d mouseTick=%d inspector=%llu selectedBefore=%d selectedSpan=%d mouse=%.1f,%.1f\\n\", (unsigned long long)clip.Id, begin, end, choose, hovered, haveMouse, mouseTick, (unsigned long long)g_SelectedSequenceModifier, selected, ImGui::NeoIsTimelineSpanSelected(spanSelectionId), ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y);",
 1)

# Append the actual Demo Library implementation source to the generated test TU.
# Production compiles it independently; the headless harness instruments its ImGui calls.
module_source = (root/'AfxHookSource/CameraOverlayDemoLibrary.cpp').read_text()
recording_module_source = (root/'AfxHookSource/CameraOverlayRecording.cpp').read_text()
work_range_track_source = (root/'AfxHookSource/CameraOverlayWorkRangeTrack.cpp').read_text()
command_marker_track_source = (root/'AfxHookSource/CameraOverlayCommandMarkerTrack.cpp').read_text()
demo_event_track_source = (root/'AfxHookSource/CameraOverlayDemoEventTrack.cpp').read_text()
player_repair_track_source = (root/'AfxHookSource/CameraOverlayPlayerRepairTrack.cpp').read_text()
native=(root/'AfxHookSource/MirvCommands.cpp').read_text()
fix_api=source_region(native, '// TF2 demo interpolation controls.', '// End TF2 demo interpolation controls.', 'TF2 demo interpolation controls')
repair_api=source_region(native, '// TF2 manual player repair.', '// End TF2 manual player repair.', 'TF2 manual player repair')
pov_api=source_region(native, '// TF2 POV deathcam control.', '// End TF2 POV deathcam control.', 'TF2 POV deathcam control')
cache_at=marker_at(native,'CON_COMMAND(mirv_cache,','native demo cache command');cache_open=marker_at(native,'{','native demo cache command body',cache_at);cache_end=marker_at(native,'CON_COMMAND(mirv_campath,','native demo cache command end',cache_open);cache_body=native[cache_open:cache_end];cache_native_command='void TestNativeCacheCommand(advancedfx::ICommandArgs *args)'+cache_body+'\n'
pov_command=source_region(native, '// TF2 POV deathcam command.', '// End TF2 POV deathcam command.', 'TF2 POV deathcam command')
fix_command=source_region(native, '// TF2 interpolation command.', '// End TF2 interpolation command.', 'TF2 interpolation command')
repair_command=source_region(native, '// TF2 player repair command.', '// End TF2 player repair command.', 'TF2 player repair command')
fix_command='void callFix(std::initializer_list<const char*> words){struct Args{std::vector<const char*> V;int ArgC(){return (int)V.size();}const char*ArgV(int i){return V[i];}} data;data.V=words;auto *args=&data;int argc=args->ArgC();const char *cmd1=args->ArgV(1);'+repair_command+pov_command+fix_command+'}\n'
demo_time=source_region(native, 'bool GetCurrentDemoTime(double &outDemoTime)', 'bool GetDemoTickFromClientTime(', 'current demo time helper').replace('GetCurrentDemoTime(', 'ActualGetCurrentDemoTime(',1)
marker_observer=source_region(native, '// Observe the native demo_gototick', 'void MirvCampath_ObserveDemoSeeks', 'native demo seek observer')
main_source=(root/'AfxHookSource/main.cpp').read_text();clock_at=marker_at(main_source,'g_CommandSystem.UpdateTickMarkers','command marker update');clock_start=marker_before(main_source,'\t\tif (g_VEngineClient)','engine frame guard',clock_at);clock_end=marker_at(main_source,'g_CommandSystem.OnExecuteCommands();','command marker execution end',clock_at)+len('g_CommandSystem.OnExecuteCommands();')
if clock_end <= clock_start: raise RuntimeError('Overlay test found an invalid engine marker update range.')
marker_clock='void MarkerEngineFrame(){'+main_source[clock_start:clock_end]+'}\n'
native=source_region(native, '// Campath preview uses', 'CON_COMMAND(mirv_cache,', 'campath preview native controls')
view=(root/'AfxHookSource/RenderView.cpp').read_text();view=source_region(view,'case Override_Input:','case Override_Aim:','preview view override stage');view=view.replace('case Override_Input:','').replace('break;','')
view='void applyPreviewView(float&Tx,float&Ty,float&Tz,float&Rx,float&Ry,float&Rz,float&Fov){auto*m_MirvInput=&input;float m_LastFrameTime=0.016f;bool originOrAnglesOverriden=false;auto&m_CamPath=g_Hook_VClient_RenderView.m_CamPath;bool collisionFree=false;const void*attachedIdentity=nullptr;float collisionInputX=Tx,collisionInputY=Ty,collisionInputZ=Tz;const CamPath*collisionPath=nullptr;double collisionTime=0;'+view+'}\n'
preview_marker='// Shared campath preview controls';preview_api=source_region((root/'AfxHookSource/RenderView.h').read_text(),preview_marker,'// Hook_VClient_RenderView','shared campath preview declarations')[len(preview_marker):]
preview_api=preview_marker+preview_api
preamble=r'''
#include "shared/CamPath.h"
#include "AfxHookSource/Tf2RenderPass.h"
#include "shared/CameraModifier.h"
#include "shared/RecordingLog.h"
#include "shared/CameraRig.h"
#include "shared/CommandSystem.h"
#include "shared/DemoTimeline.h"
#include "shared/DemoLibrary.h"
#include "shared/DemoBookmarks.h"
#include "shared/DemoCollections.h"
namespace advancedfx { namespace DemoTimeline {
void EnrichEntityState(const std::filesystem::path &, Index &, const std::atomic_bool &, std::atomic<float> &, bool) {}
void EnrichNetworkEventContext(Index &) {}
}}
bool MirvTime_Tf2CinematicEnabled(){return false;}
const char *MirvTime_Tf2CinematicStatus(){return "Unavailable in headless overlay test";}
#include <future>
#include <codecvt>
#include <locale>
#include "AfxHookSource/CameraOverlay.h"
#include "AfxHookSource/CameraOverlayRecording.h"
#include "AfxHookSource/CameraOverlayPlayerRepairTrack.h"
#include "AfxHookSource/CameraOverlayWorkRangeTrack.h"
#include "AfxHookSource/CameraOverlayCommandMarkerTrack.h"
#include "AfxHookSource/CameraOverlayDemoEventTrack.h"
#include "shared/DemoPlaybackClock.h"
#include "shared/DemoSeekState.h"
#include "AfxHookSource/CameraOverlayDemoLibraryContext.h"
#include "AfxHookSource/CameraOverlayDemoLibrary.h"
#include "AfxHookSource/CameraOverlaySequencer.h"
#include "AfxHookSource/CampathLabelLayout.h"
#include "shared/PlayerRepair.h"
void MirvFix_PlayerRepairNewDemo(const char*);
void MirvFix_PlayerAngleTraceEnd();
#include "AfxHookSource/MaterialSystemHooks.h"
bool sceneEntityAvailable=false,scenePoseCaptureSuccess=true;int scenePoseCaptures=0,scenePoseDraws=0;
std::shared_ptr<const advancedfx::SceneCache::Pose> sceneTestPose;std::shared_ptr<const advancedfx::SceneCache::Pose> sceneLastDrawn;
bool Mirv_Tf2_GetSceneEntity(int,float*origin,float*angles,float*mins,float*maxs){for(int i=0;i<3;++i){origin[i]=angles[i]=mins[i]=0;maxs[i]=10;}return sceneEntityAvailable;}
bool Mirv_Tf2_CaptureScenePose(int,advancedfx::SceneCache::Entity&entity,std::string&status,void*observedObject=nullptr){++scenePoseCaptures;if(!scenePoseCaptureSuccess){status="Pose unavailable";return false;}entity.ModelPose=sceneTestPose;status="Pose captured";return true;}
bool sceneQueueAvailable=true,sceneQueueDeferred=false;std::vector<std::unique_ptr<CMaterialSystemFunctor>> sceneQueued;
bool Mirv_Tf2_DrawScenePose(const advancedfx::SceneCache::Entity&entity,std::string&status,const advancedfx::SceneCache::Entity*owner=nullptr){if(!sceneQueueAvailable){status="Material-system render queue unavailable";return false;}++scenePoseDraws;sceneLastDrawn=entity.ModelPose;status="Pose drawn";return true;}
bool MaterialSystem_ExecuteOnRenderThread(CMaterialSystemFunctor*functor){std::unique_ptr<CMaterialSystemFunctor>owned(functor);if(!sceneQueueAvailable)return false;if(sceneQueueDeferred)sceneQueued.push_back(std::move(owned));else (*owned)();return true;}
bool testMuteArmed=false;bool MirvFix_ArmRecorderSoundMute(bool enabled){testMuteArmed=enabled;return true;}
bool MirvFix_GetRecorderSoundMute(){return false;}
bool MirvFix_SetRecorderSoundMute(bool b){return !b;}
const char*MirvFix_RecorderSoundStatus(){return "Unavailable in UI harness";}
void MirvFix_RecorderSoundUpdate(){}
// Existing static-prop fade controls need a fixture in the headless overlay test.
bool testNoStaticPropFade=false;
bool MirvFix_StaticPropFadeSupported(){return true;}
bool MirvFix_GetNoStaticPropFade(){return testNoStaticPropFade;}
bool MirvFix_SetNoStaticPropFade(bool b){testNoStaticPropFade=b;return true;}
bool g_Tf2RecorderSoundMute=false;bool Tf2RecorderSoundPov(){return false;}
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui.h"
#include "imgui_internal.h"
#include "shared/overlay/third_party/imgui_filebrowser/imfilebrowser.h"
#include "shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_sequencer.h"
#include "shared/overlay/third_party/imguizmo/ImGuizmo.h"
#include <algorithm>
#include <atomic>
#include <thread>
#include <mutex>
#include <cfloat>
#include <climits>
#include <cerrno>
#include <cstdarg>
#include <set>
#include <cstddef>
#include <cstdint>
using INT_PTR = std::intptr_t;
#define __fastcall
#define __thiscall
#define __cdecl
#define AFX_ENABLE_GUI 1
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <cmath>
#include <chrono>
#include <limits>
#include <filesystem>
#include <fstream>
#include <map>
#include <bitset>
#include <tuple>
#include <sstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>
#define MAX_PATH 260
#define CP_UTF8 65001
#define SW_SHOWNORMAL 1
const char*GetHlaeFolder(){return ".";}
const wchar_t*GetHlaeFolderW(){return L".";}
const wchar_t*GetHlaeRoamingAppDataFolderW(){return L".";}
int GetWindowsDirectoryA(char*,int){return 0;}
int MultiByteToWideChar(int,int,const char*,int,wchar_t*,int){return 0;}
void* ShellExecuteW(void*,const wchar_t*,const wchar_t*,void*,void*,int){return nullptr;}
void* ShellExecuteW(void*,const wchar_t*,const char*,void*,void*,int){return nullptr;}
template<size_t N,class... Args>int sprintf_s(char(&b)[N],const char*f,Args...a){return snprintf(b,N,f,a...);}
template<size_t N>void strncpy_s(char(&b)[N],const char*s,size_t){snprintf(b,N,"%s",s);}
bool UTF8StringToWideString(const char*s,std::wstring&w){try{w=std::wstring_convert<std::codecvt_utf8<wchar_t>>{}.from_bytes(s);return true;}catch(...){return false;}}
bool StringIBeginsWith(const char*a,const char*b){return strncasecmp(a,b,strlen(b))==0;}
struct MirvInput{int MovementClears=0;void ClearMovementInput(){++MovementClears;}void ResetCameraSmoothing(){}int CollisionAdoptions=0;void AdoptCollisionPosition(float x,float y,float z){++CollisionAdoptions;Pose[0]=x;Pose[1]=y;Pose[2]=z;}bool Override(float,float&x,float&y,float&z,float&a,float&b,float&c,float&f){x=y=z=a=b=c=f=-999;return true;}bool Camera=false;float Pose[7]={};double Sens=1;bool GetCameraControlMode(){return Camera;}void SetCameraControlMode(bool b){Camera=b;}void SetTx(float x){Pose[0]=x;}void SetTy(float x){Pose[1]=x;}void SetTz(float x){Pose[2]=x;}void SetRx(float x){Pose[3]=x;}void SetRy(float x){Pose[4]=x;}void SetRz(float x){Pose[5]=x;}void SetFov(float x){Pose[6]=x;}double GetKeyboardSensitivty(){return Sens;}void SetKeyboardSensitivity(double x){Sens=x;}} input;
struct WrpGlobals{double absoluteframetime_get(){return 1.0/60;}int framecount_get(){return 1;}double curtime_get(){return 1;}double interval_per_tick_get(){return 1.0/66;}double interpolation_amount_get(){return 0;}} globals;
struct FakeView{CamPath m_CamPath;CamPathCollection m_CamPaths{m_CamPath};MirvInput*m_MirvInput=&input;double LastCameraOrigin[3]={100,-100,50},LastCameraAngles[3]={0,135,0},LastCameraFov=130;int LastWidth=1600,LastHeight=1000;bool Menu=false,GlobalsAvailable=true,Installed=true;bool IsInstalled(){return Installed;}bool IsMenuActive(){return Menu;}bool IsSourceUiActive(){return Menu;}WrpGlobals*GetGlobals(){return GlobalsAvailable?&globals:nullptr;}}g_Hook_VClient_RenderView;
struct CCampathDrawer{bool Names=true,Holds=true,Durations=true;bool GetDrawNames(){return Names;}bool GetDrawHolds(){return Holds;}bool GetDrawDurations(){return Durations;}void SetDrawNames(bool v){Names=v;}void SetDrawHolds(bool v){Holds=v;}void SetDrawDurations(bool v){Durations=v;}bool Draw=false;float Index=18;bool Draw_get(){return Draw;}void Draw_set(bool b){Draw=b;}float GetDrawKeyframeIndex(){return Index;}void SetDrawKeyframeIndex(float x){Index=x;}}g_CampathDrawer;
struct Clock{double Time=10;double GetTime(){return Time;}int PreviewFrame=-1;int GetFrameCount(){return PreviewFrame>=0?PreviewFrame:int(Time*100);}}g_MirvTime;
std::vector<std::string> commands;
struct CommandExecutor:IExecuteClientCmdForCommandSystem{void ExecuteClientCmd(const char*s)override{commands.emplace_back(s);}}markerExecutor;
CommandSystem g_CommandSystem(&markerExecutor,nullptr,nullptr);
std::function<void()> nativeDemoAction;void NativeDemoAction(const void*){if(nativeDemoAction)nativeDemoAction();}
struct DemoInfo{int TotalTicks=12000;int GetDemoPlaybackTick(){return int(g_MirvTime.Time*66);}int GetDemoPlaybackTotalTicks(){return TotalTicks;}float GetDemoPlaybackTimeScale(){return 1;}}demo;
using WrpVEngineClientDemoInfoEx=DemoInfo;
struct Engine{bool ConsoleVisible=false;bool Con_IsVisible(){return ConsoleVisible;}bool Playing=true,Hltv=true,HaveInfo=true,Loading=false,InGame=true;bool IsInGame(){return InGame;}int Local=1;int GetLocalPlayer(){return Local;}bool Paused=false,Skipping=false;bool IsPaused(){return Paused;}bool IsSkippingDemo(){return Skipping;}std::string GameDirectory="/workspace/scratch";const char*GetGameDirectory(){return GameDirectory.c_str();}const char*GetLevelName(){return "maps/cp_gullywash.bsp";}bool IsPlayingDemo(){return Playing;}bool IsDrawingLoadingImage(){return Loading;}bool IsHLTV(){return Hltv;}DemoInfo*GetDemoInfoEx(){return HaveInfo?&demo:nullptr;}void ClientCmd_Unrestricted(const char*c){commands.emplace_back(c);}}engine;Engine*g_VEngineClient=&engine;
bool GetCurrentDemoTick(int&n){n=int(g_MirvTime.Time*66);return true;}bool GetCurrentDemoTime(double&t){t=g_MirvTime.Time;return true;}bool GetDemoTickFromClientTime(double,double t,int&n){n=int(t*66);return true;}
void* diagnosticObject=nullptr;float diagnosticRender[3]={0,0,0};
void Mirv_Tf2_ReadDiagnosticFields(int,const void*object,const int*offsets,float*values,int count,float*render){if(object!=diagnosticObject||!object)return;for(int i=0;i<count;++i)if(offsets[i]>=0)std::memcpy(values+i,static_cast<const char*>(object)+offsets[i],sizeof(float));std::copy(diagnosticRender,diagnosticRender+3,render);}
int repairTestUser=42,repairTestMaxPlayers=1;int Mirv_Tf2_GetMaxPlayers(){return repairTestMaxPlayers;}bool Mirv_Tf2_GetPlayerInfo(int i,char*b,int n,int*u){if(i<1||i>repairTestMaxPlayers)return false;if(b&&n>0)snprintf(b,n,"%s",i==1?"Scout":"Medic");*u=i==1?repairTestUser:99;return true;}
enum {MIRV_TF2_ENTITY_PLAYER, MIRV_TF2_ENTITY_PROJECTILE,MIRV_TF2_ENTITY_WEAPON,MIRV_TF2_ENTITY_COSMETIC,MIRV_TF2_ENTITY_OTHER,MIRV_TF2_ENTITY_RAGDOLL,MIRV_TF2_ENTITY_GIB,MIRV_TF2_ENTITY_BUILDING,MIRV_TF2_ENTITY_PROP};
struct MirvTf2SceneEntity {int Index=-1;void*ObservedObject=nullptr;advancedfx::SceneCache::Entity Snapshot;};
std::vector<MirvTf2SceneEntity> sceneExtraEntities;
void Mirv_Tf2_CollectSceneEntities(bool projectiles,bool weapons,bool cosmetics,bool ragdolls,bool gibs,bool buildings,bool props,std::vector<MirvTf2SceneEntity>&out){out.clear();if(sceneEntityAvailable){MirvTf2SceneEntity row;row.Index=1;row.Snapshot.Identity=repairTestUser;for(auto&v:row.Snapshot.Maxs)v=10;out.push_back(row);}for(auto&row:sceneExtraEntities)if(row.Snapshot.Category==0||(row.Snapshot.Category==1&&projectiles)||(row.Snapshot.Category==2&&weapons)||(row.Snapshot.Category==3&&cosmetics)||(row.Snapshot.Category==5&&ragdolls)||(row.Snapshot.Category==6&&gibs)||(row.Snapshot.Category==7&&buildings)||(row.Snapshot.Category==8&&props))out.push_back(row);}
void Mirv_Tf2_ReleaseSceneMaterials(){}
void Mirv_Tf2_SceneRenderFrame(){}
void Mirv_Tf2_SceneRenderStatus(unsigned &pending,unsigned &peak){pending=peak=0;}

constexpr int MIRV_TF2_MAX_BONES=256;
struct MirvTf2BoneName_t{char name[64];int parent;};
int diagnosticNameCount=2;int Mirv_Tf2_GetBoneNames(int entity,MirvTf2BoneName_t*out){if(entity!=1)return 0;snprintf(out[0].name,64,"root");snprintf(out[1].name,64,"bip_head");out[0].parent=-1;out[1].parent=0;return diagnosticNameCount;}
// Read-only animation diagnostic metadata (Kind: 0=float, 1=int32, 2=byte, 3=int16).
// A nonnegative VectorOffset describes a bounded CUtlVector element, not a root offset.
struct MirvTf2DiagnosticField
{
	int Offset = -1, Kind = 0, VectorOffset = -1, Element = 0, Stride = 0, Maximum = 0;
};
void *Mirv_Tf2_DiagnosticEntity(int entity);
void Mirv_Tf2_ReadAnimationDiagnostic(int entity, const void *object,
    const MirvTf2DiagnosticField *fields, int count, double *values, int *status, float origin[3]);
struct MirvTf2DiagnosticBones
{
	int Count = 0, Mask = 0, Frame = -1, Generation = 0;
	float Time = 0, ClientTime = 0;
	bool Success = false, Output = false;
	unsigned long long Call = 0;
	float Matrix[MIRV_TF2_MAX_BONES][12];
};
// Observes natural SetupBones calls; never requests additional evaluations.
int Mirv_Tf2_DiagnosticBoneConfigure(int entity, int &generation);
bool Mirv_Tf2_DiagnosticBonePop(MirvTf2DiagnosticBones &out);
unsigned long long Mirv_Tf2_DiagnosticBoneDropped();
void Mirv_Tf2_DiagnosticBoneStop();
struct MirvTf2DiagnosticModel
{
	char Name[260]{};
	int Bones = 0, Poses = 0;
	int BoneFlags[MIRV_TF2_MAX_BONES]{};
	char PoseNames[24][64]{};
	float PoseStart[24]{}, PoseEnd[24]{}, PoseLoop[24]{};
};
bool Mirv_Tf2_DiagnosticModel(int entity, MirvTf2DiagnosticModel &out);

void *Mirv_Tf2_DiagnosticEntity(int){return diagnosticObject;}
void Mirv_Tf2_ReadAnimationDiagnostic(int,const void*object,const MirvTf2DiagnosticField*f,int count,double*values,int*status,float*origin){if(!object||object!=diagnosticObject)return;for(int i=0;i<count;++i)if(f[i].Offset>=0&&f[i].Kind==0){float v;std::memcpy(&v,static_cast<const char*>(object)+f[i].Offset,4);values[i]=v;status[i]=0;}std::fill(origin,origin+3,0);}
int diagnosticBoneCount=0;std::vector<MirvTf2DiagnosticBones> diagnosticBones;
int Mirv_Tf2_DiagnosticBoneConfigure(int,int&gen){gen=1;return diagnosticBoneCount;}
bool Mirv_Tf2_DiagnosticBonePop(MirvTf2DiagnosticBones&out){if(diagnosticBones.empty())return false;out=diagnosticBones.back();diagnosticBones.pop_back();return true;}
unsigned long long Mirv_Tf2_DiagnosticBoneDropped(){return 0;}
void Mirv_Tf2_DiagnosticBoneStop(){diagnosticBones.clear();}
bool Mirv_Tf2_DiagnosticModel(int,MirvTf2DiagnosticModel&){return false;}
int MirvCam_GetAttachMode(){return 2;}
bool testSequencePreview=false,testSeqLeft=false,testSeqRight=false;double testSequenceTime=0;
bool MirvCam_SequencePreviewActive(){return testSequencePreview;}double MirvCam_SequencePreviewTime(){return testSequenceTime;}bool MirvCam_SequencePreviewRange(double &a,double &b){a=0;b=100;return true;}bool MirvCam_SetSequencePreviewTime(double t){testSequenceTime=t;return true;}void MirvCam_UpdateSequencePreview(double dt){if(testSequencePreview)testSequenceTime+=dt*(int(testSeqRight)-int(testSeqLeft));}size_t MirvCam_CameraCount();
bool testRigPreview=false,testRigNavigation=false;int rigSteps=0;
std::vector<advancedfx::CameraInfo>testCameras;std::vector<std::pair<std::string,std::uint64_t>>cameraActions;
std::vector<advancedfx::CameraInfo> MirvCam_Cameras(bool=false){auto result=testCameras;std::sort(result.begin(),result.end(),[](const auto&a,const auto&b){return a.Id<b.Id;});for(size_t i=0;i<result.size();++i){result[i].Index=i;result[i].BasePose=result[i].Pose;}return result;}size_t MirvCam_CameraCount(){return testCameras.size();}
void MirvCam_ClearCameraSelection(){for(auto &c:testCameras)c.Selected=false;testRigPreview=false;}
bool MirvCam_SelectCamera(std::uint64_t id){bool present=false;for(auto &c:testCameras)if(c.Id==id)present=true;if(!present)return false;for(auto &c:testCameras)c.Selected=c.Id==id;return true;}
bool MirvCam_CameraAction(const char*action,std::uint64_t id){cameraActions.emplace_back(action,id);if(!std::strcmp(action,"remove"))testCameras.erase(std::remove_if(testCameras.begin(),testCameras.end(),[&](const auto&c){return c.Id==id;}),testCameras.end());return true;}
int cameraUndoCalls=0;bool cameraRedoRequested=false;std::vector<advancedfx::CameraClip>testCameraClips;bool testSequence=false;
std::vector<advancedfx::CameraClip>MirvCam_Clips(){return testCameraClips;}
bool MirvCam_EditClip(advancedfx::CameraClip&c){if(c.Id==~std::uint64_t(0))c.Id=testCameraClips.size();auto found=std::find_if(testCameraClips.begin(),testCameraClips.end(),[&](const auto&v){return v.Id==c.Id;});if(found==testCameraClips.end())testCameraClips.push_back(c);else *found=c;return true;}
bool MirvCam_EditClipLive(advancedfx::CameraClip &c,std::uint64_t*){return MirvCam_EditClip(c);}
bool MirvCam_EditClips(const std::vector<advancedfx::CameraClip> &edits){if(edits.empty())return false;auto candidate=testCameraClips;for(const auto &edit:edits){auto found=std::find_if(candidate.begin(),candidate.end(),[&](const auto &item){return item.Id==edit.Id;});if(found==candidate.end())return false;*found=edit;}std::sort(candidate.begin(),candidate.end(),[](const auto&a,const auto&b){return a.Time<b.Time;});testCameraClips=std::move(candidate);return true;}
bool MirvCam_RemoveClips(const std::vector<std::uint64_t> &ids){if(ids.empty())return false;auto candidate=testCameraClips;candidate.erase(std::remove_if(candidate.begin(),candidate.end(),[&](const auto&item){return std::find(ids.begin(),ids.end(),item.Id)!=ids.end();}),candidate.end());if(candidate.size()+ids.size()!=testCameraClips.size())return false;testCameraClips=std::move(candidate);return true;}
std::vector<advancedfx::SequenceModifierClip> testAdjustments;
std::vector<advancedfx::SequenceModifierClip> MirvCam_SequenceModifiers(){return testAdjustments;}
bool MirvCam_EditSequenceModifier(advancedfx::SequenceModifierClip &c,std::uint64_t*){if(!c.Valid())return false;for(const auto &other:testAdjustments)if(other.Id!=c.Id&&c.Overlaps(other))return false;static std::uint64_t next=0;if(c.Id==~std::uint64_t(0)){c.Id=next++;testAdjustments.push_back(c);return true;}for(auto &other:testAdjustments)if(other.Id==c.Id){other=c;return true;}return false;}
bool MirvCam_EditSequenceModifiers(const std::vector<advancedfx::SequenceModifierClip> &edits){if(edits.empty())return false;auto candidate=testAdjustments;for(const auto &edit:edits){if(!edit.Valid())return false;auto found=std::find_if(candidate.begin(),candidate.end(),[&](const auto&item){return item.Id==edit.Id;});if(found==candidate.end())return false;*found=edit;}for(size_t i=0;i<candidate.size();++i)for(size_t j=i+1;j<candidate.size();++j)if(candidate[i].Overlaps(candidate[j]))return false;testAdjustments=std::move(candidate);return true;}
bool MirvCam_RemoveSequenceModifier(std::uint64_t id){auto n=testAdjustments.size();testAdjustments.erase(std::remove_if(testAdjustments.begin(),testAdjustments.end(),[&](const auto&c){return c.Id==id;}),testAdjustments.end());return n!=testAdjustments.size();}
bool MirvCam_ConvertClipModifier(std::uint64_t parent,size_t index,int track,advancedfx::SequenceModifierClip &c){for(auto &clip:testCameraClips)if(clip.Id==parent&&index<clip.Modifiers.size()){auto m=clip.Modifiers[index];c.Definition=m.Id;c.Track=track;c.Begin=clip.Time+m.Begin;c.End=clip.Time+m.End;c.FadeIn=m.FadeIn;c.FadeOut=m.FadeOut;c.Enabled=m.Enabled;c.Influence=m.Influence;if(!MirvCam_EditSequenceModifier(c,nullptr))return false;clip.Modifiers.erase(clip.Modifiers.begin()+index);return true;}return false;}
void MirvCam_ClearClips(){testCameraClips.clear();}bool MirvCam_RemoveClip(std::uint64_t){return false;}bool MirvCam_EnableSequence(bool v){testSequence=v;return true;}std::string MirvCam_BakeStatus(){return {};}bool MirvCam_SaveProject(const wchar_t*){return false;}bool MirvCam_LoadProject(const wchar_t*){return false;}bool MirvCam_Bake(const wchar_t*,const char*,double,double,double){return false;}void MirvCam_BeginFreeCamera(){}void MirvCam_CaptureCameras(double,int,double,std::vector<advancedfx::SceneCache::CameraSample>&){}bool MirvCam_SequenceEnabled(){return testSequence;}bool MirvCam_ResumeSequencePreview(){return false;}
std::vector<std::uint64_t> testCameraUndoIndices,testCameraRedoIndices;
std::uint64_t testCameraRedoGeneration=0;
void TestCameraEdit(){testCameraUndoIndices.push_back(CinematicNewEditIndex());testCameraRedoIndices.clear();testCameraRedoGeneration=CinematicRedoGeneration();}
std::uint64_t MirvCam_HistoryIndex(bool redo){const auto &indices=redo?testCameraRedoIndices:testCameraUndoIndices;if(redo&&testCameraRedoGeneration!=CinematicRedoGeneration())return 0;return indices.empty()?0:indices.back();}
bool MirvCam_HistoryUndo(bool redo){if(!MirvCam_HistoryIndex(redo))return false;auto &from=redo?testCameraRedoIndices:testCameraUndoIndices;auto &to=redo?testCameraUndoIndices:testCameraRedoIndices;to.push_back(from.back());from.pop_back();++cameraUndoCalls;cameraRedoRequested=redo;return true;}
bool MirvCam_EditCameras(const std::vector<std::uint64_t>&ids,const std::function<bool(std::uint64_t)>&edit){auto before=testCameras;for(auto id:ids)if(!edit(id)){testCameras=before;return false;}return !ids.empty();}
std::vector<MirvCameraModifier> testModifiers;std::vector<MirvCameraModifier> MirvCam_Modifiers(){return testModifiers;}
bool MirvCam_SetModifier(MirvCameraModifier&m){if(!m.Id){m.Id=testModifiers.size()+1;testModifiers.push_back(m);return true;}for(auto&v:testModifiers)if(v.Id==m.Id){v=m;return true;}return false;}
bool MirvCam_SetModifierLive(MirvCameraModifier &m,std::uint64_t*){return MirvCam_SetModifier(m);}
bool MirvCam_MakeSequenceModifierUnique(std::uint64_t id,advancedfx::SequenceModifierClip &c){for(auto &clip:testAdjustments)if(clip.Id==id){for(auto m:testModifiers)if(m.Id==clip.Definition){m.Id=0;m.Name+=" copy";if(!MirvCam_SetModifier(m))return false;clip.Definition=m.Id;c=clip;return true;}return false;}return false;}
bool MirvCam_RemoveModifier(std::uint64_t id){testAdjustments.erase(std::remove_if(testAdjustments.begin(),testAdjustments.end(),[&](const auto&c){return c.Definition==id;}),testAdjustments.end());for(auto&c:testCameraClips)c.Modifiers.erase(std::remove_if(c.Modifiers.begin(),c.Modifiers.end(),[&](const auto&l){return l.Id==id;}),c.Modifiers.end());for(auto&c:testCameras)c.Modifiers.erase(std::remove_if(c.Modifiers.begin(),c.Modifiers.end(),[&](const auto&l){return l.Id==id;}),c.Modifiers.end());testModifiers.erase(std::remove_if(testModifiers.begin(),testModifiers.end(),[&](const auto&m){return m.Id==id;}),testModifiers.end());return true;}
bool testProjectDirty=false;
bool MirvCam_ProjectDirty(){return testProjectDirty;}
bool MirvCam_ClearProjectContent(bool clearCameras,bool clearEffects,bool clearCameraClips,
 bool clearSequenceAdjustments,const std::vector<std::uint64_t>&removedCampaths)
{
 bool changed=false;
 if(clearCameras&&!testCameras.empty()){testCameras.clear();changed=true;}
 if(clearEffects)
 {
  changed|=!testModifiers.empty();
  testModifiers.clear();
  for(auto&camera:testCameras)if(!camera.Modifiers.empty()){camera.Modifiers.clear();changed=true;}
  for(auto&clip:testCameraClips)if(!clip.Modifiers.empty()){clip.Modifiers.clear();changed=true;}
  if(!testAdjustments.empty()){testAdjustments.clear();changed=true;}
 }
 if(clearCameraClips&&!testCameraClips.empty()){testCameraClips.clear();changed=true;}
 else if(clearCameras||!removedCampaths.empty())
 {
  const auto before=testCameraClips.size();
  testCameraClips.erase(std::remove_if(testCameraClips.begin(),testCameraClips.end(),[&](const auto&clip){
   return (clearCameras&&!clip.Campath)||
    (clip.Campath&&std::find(removedCampaths.begin(),removedCampaths.end(),clip.Target)!=removedCampaths.end());
  }),testCameraClips.end());
  changed|=before!=testCameraClips.size();
 }
 if(clearSequenceAdjustments&&!testAdjustments.empty()){testAdjustments.clear();changed=true;}
 return changed;
}
bool MirvCam_SetModifierLinks(std::uint64_t id,const std::vector<advancedfx::CameraModifierLink>&links){for(auto&c:testCameras)if(c.Id==id){c.Modifiers=links;return true;}return false;}
bool MirvCam_EditAttachment(std::uint64_t id,int entity,const char*bone,int mode){for(auto &c:testCameras)if(c.Id==id){c.Attached=true;c.EntityAddress=entity;c.AttachMode=mode;c.BoneIndex=std::atoi(bone);c.BoneName.clear();return true;}return false;}
bool MirvCam_EditCollision(std::uint64_t id,const std::optional<MirvCameraCollisionSettings>&v){if(v&&!v->Valid())return false;for(auto&c:testCameras)if(c.Id==id){c.CollisionOverride=v;return true;}return false;}
bool MirvCam_EditMotion(std::uint64_t id,const advancedfx::CameraMotion&m){if(!m.Valid())return false;for(auto &c:testCameras)if(c.Id==id&&c.Attached){c.Motion=m;return true;}return false;}
bool MirvCam_EditCamera(std::uint64_t id,const advancedfx::CameraPose&pose){if(!pose.Valid())return false;for(auto &c:testCameras)if(c.Id==id){c.Pose=pose;return true;}return false;}
bool MirvCam_SelectedCameraAction(const char*action){if(!std::strcmp(action,"add")){advancedfx::CameraInfo c;c.Id=testCameras.empty()?0:testCameras.back().Id+1;c.Name="Camera "+std::to_string(c.Id);for(auto &p:testCameras)p.Selected=false;c.Selected=true;testCameras.push_back(c);}return true;}
bool MirvCam_RenameCamera(std::uint64_t id,const char*name){for(auto &c:testCameras)if(c.Id==id){c.Name=name;return true;}return false;}
bool MirvCam_RigPreviewActive(){return testRigPreview;}bool MirvCam_RigNavigation(){return testRigNavigation;}
void MirvCam_SetRigNavigation(bool v){testRigNavigation=v;}
bool MirvCam_RigViewActive(){return testRigPreview;}
void MirvCam_EndRigPreview(){testRigPreview=false;testSequencePreview=false;testSeqLeft=testSeqRight=false;}
std::string MirvCam_PreviewLabel(){return testSequencePreview?"Sequence | Camera -> Path":"Cameras | 2: Hero [fixed]";}
bool MirvCam_PreviewKey(unsigned int key,bool down,bool repeat){if(!testRigPreview)return false;if(testSequencePreview&&(key==0x25||key==0x27)){(key==0x25?testSeqLeft:testSeqRight)=down;return true;}if(down&&!repeat)++rigSteps;return true;}
bool MirvCampathPreview_SetActive(bool);
bool MirvCam_SetPreviewNavigation(bool cameras){testRigPreview=false;testSequencePreview=false;testRigNavigation=false;MirvCampathPreview_SetActive(false);if(testSequence&&!testCameraClips.empty()){testSequencePreview=testRigPreview=true;testSequenceTime=g_MirvTime.GetTime();return true;}if(!cameras&&!g_Hook_VClient_RenderView.m_CamPath.GetSize())cameras=true;if(cameras&&testCameras.empty())cameras=false;if(!cameras&&!g_Hook_VClient_RenderView.m_CamPath.GetSize())return false;testRigNavigation=cameras;if(cameras)testRigPreview=true;else MirvCampathPreview_SetActive(true);return true;}
bool MirvCam_TogglePreviewNavigation(){return MirvCam_SetPreviewNavigation(!testRigNavigation);}
void MirvCam_NotifyDemoFile(const char*,const char*){}

int tracedEntity=1;bool traceAvailable=true;
bool Mirv_Tf2_TraceEntity(const double*,const double*,int&out){out=tracedEntity;return traceAvailable;}
using LONG=long;using PVOID=void*;constexpr LONG NO_ERROR=0;LONG povHookError=0;int povHookCommits=0;
void*GetCurrentThread(){return nullptr;}LONG DetourTransactionBegin(){return povHookError;}LONG DetourUpdateThread(void*){return 0;}LONG DetourAttach(PVOID*,PVOID){return 0;}LONG DetourTransactionAbort(){return 0;}LONG DetourTransactionCommit(){++povHookCommits;return 0;}
using UINT=unsigned int;using DWORD=unsigned long;using WPARAM=uintptr_t;using LPARAM=intptr_t;
constexpr UINT WM_KEYDOWN=0x100,WM_KEYUP=0x101,WM_SYSKEYDOWN=0x104,WM_SYSKEYUP=0x105;
constexpr UINT VK_LSHIFT=0xA0,VK_RSHIFT=0xA1,VK_LCONTROL=0xA2,VK_LMENU=0xA4,VK_RMENU=0xA5,VK_LWIN=0x5B,VK_RWIN=0x5C,VK_BACK=8,VK_F4=0x73,VK_F8=0x77,VK_SNAPSHOT=0x2C,VK_CANCEL=3,MAPVK_VK_TO_VSC=0;
UINT MapVirtualKeyA(UINT key,UINT){return key;}
int GetKeyNameTextA(LPARAM,char*name,int size){return snprintf(name,size,"Test key")>0;}
constexpr UINT VK_MENU=0x12,VK_TAB=9,VK_ESCAPE=0x1B,VK_DELETE=0x2E,VK_F1=0x70,VK_INSERT=0x2D,VK_HOME=0x24,VK_END=0x23,VK_PRIOR=0x21,VK_NEXT=0x22,VK_LEFT=0x25,VK_UP=0x26,VK_RIGHT=0x27,VK_DOWN=0x28,VK_CONTROL=0x11,VK_SHIFT=0x10,VK_RCONTROL=0xA3;
bool controlHeld=false,shiftHeld=false,altHeld=false;
short GetKeyState(UINT key){return ((key==VK_CONTROL&&controlHeld)||(key==VK_SHIFT&&shiftHeld)||(key==VK_MENU&&altHeld))?short(0x8000):0;}
DWORD testTick=0;DWORD GetTickCount(){return testTick+=16;}
struct PreviewClock{bool GetDemoTickFromClientTime(double,double t,int&tick){return ::GetDemoTickFromClientTime(0,t,tick);}}g_MirvCampath_Time;
#define _stricmp strcasecmp
std::string fixMessages;
void FixMessage(const char*f,va_list a){char b[2048];vsnprintf(b,sizeof(b),f,a);fixMessages+=b;}
void Tier0_Msg(const char*f,...){va_list a;va_start(a,f);FixMessage(f,a);va_end(a);}
void Tier0_Warning(const char*f,...){va_list a;va_start(a,f);FixMessage(f,a);va_end(a);}
enum{SourceSdkVer_TF2=1,SourceSdkVer_TF2Classified=2};int g_SourceSdkVer=SourceSdkVer_TF2;
struct FakeConVar{float Value=0,Maximum=-1;bool Writable=true;float GetFloat(){return Value;}void SetValue(float value){if(Writable)Value=Maximum<0?value:(std::min)(Maximum,value);}};
struct FakeCvar{std::map<std::string,FakeConVar> Vars{{"cl_interpolate",{1}},{"cl_interp",{.015f}},{"cl_interp_ratio",{1}}};FakeConVar *FindVar(const char*name){auto it=Vars.find(name);return it==Vars.end()?nullptr:&it->second;}}fakeCvar;
namespace AfxHookSource{namespace CameraOverlay{void NotifyDemoPlaybackFile(const char*);}}
namespace SOURCESDK{struct matrix3x4_t{float m_flMatVal[3][4];};struct CCommand_004{int Count=2;const char*File="";int ArgC()const{return Count;}const char*Arg(int)const{return File;}};namespace CSS{FakeCvar*g_pCVar=&fakeCvar;}namespace L4D2{FakeCvar*g_pCVar=nullptr;}}
bool testRecording=false;
#include "AfxHookSource/RecordingResolution.h"
namespace RecordingResolution { State GetState(){State s;s.Supported=true;s.Windowed=true;s.MaxWidth=8192;s.MaxHeight=8192;return s;} bool CanStart(){return true;} bool FitPresentation(void *){return false;} }
std::string previewHudText;void TestRecordHudText(const std::string&t){previewHudText=t;}
bool testThirdPerson=false;bool MirvPovSpectate_ThirdPerson(){return testThirdPerson;}
void MirvSpectate_ReleaseView(){MirvCampathPreview_SetActive(false);for(size_t i=0;i<g_Hook_VClient_RenderView.m_CamPaths.GetCount();++i)g_Hook_VClient_RenderView.m_CamPaths.GetPath(i)->Enabled_set(false);input.SetCameraControlMode(false);}
bool MirvPovSpectate_SetPlayer(int){return true;}const char *MirvPovSpectate_Status(){return "Test native spectator";}
namespace AfxHookSource{namespace Gui{bool SetOverlayOpen(bool b){CameraOverlay::SetOpen(b);return true;}}namespace CameraOverlay{namespace Recording{
bool testGpuCapture=false;
bool testWavAudio=true,testMergeAudioVideo=false,testScreenEnabled=true;
std::string testFolderTemplate,testVideoFileTemplate;
bool GpuCaptureEnabled(){return testGpuCapture;}
bool SetGpuCaptureEnabled(bool enabled){if(testRecording)return false;testGpuCapture=enabled;return true;}
unsigned testPassBackground=0xff00ff00;bool testPassAlpha=false;bool PassAlpha() { return testPassAlpha; } bool SetPassAlpha(bool value) { if(testRecording)return false;testPassAlpha=value;return true; }
unsigned PassBackground(){return testPassBackground;}bool SetPassBackground(unsigned color){if(testRecording)return false;testPassBackground=0xff000000u|color;return true;}
bool testPasses[5]={};bool testConfigured=false;bool SeparatePassSupported(){return true;}bool SeparateConfigured(){return testConfigured;}bool testReference=false;bool FullReference(){return testReference;}bool SetFullReference(bool v){if(testRecording)return false;testReference=v;return true;}bool ResetSeparateOutputs(){if(testRecording)return false;testReference=false;testConfigured=false;for(auto&v:testPasses)v=false;return true;}
bool PassEnabled(unsigned p){return p<5&&(p==0&&!testConfigured?true:testPasses[p]);}bool SetPassEnabled(unsigned p,bool v){if(testRecording||p>=5)return false;if(!testConfigured){testConfigured=true;testPasses[0]=true;}testPasses[p]=v;return true;}
std::string testRecordName="test";const char*GetName(){return testRecordName.c_str();}void SetName(const char*name){if(name)testRecordName=name;}
bool ScreenEnabled(){return testScreenEnabled;}
bool SupportsAudioVideoMerge(const char*){return true;}
bool WavAudioEnabled(){return testWavAudio;}
bool SetWavAudioEnabled(bool value){if(testRecording)return false;testWavAudio=value;return true;}
bool AudioVideoMerge(){return testMergeAudioVideo;}
void SetAudioVideoMerge(bool value){testMergeAudioVideo=value;}
void SetOutputTemplates(const char*folder,const char*video){
 testFolderTemplate=folder?folder:"";testVideoFileTemplate=video?video:"";
}
bool SetScreenEnabled(bool value){if(testRecording)return false;testScreenEnabled=value;return true;}
bool IsActive(){return testRecording;}
std::map<std::string,advancedfx::RecordingProfileInfo> registry;
std::string chosen="afxSampler30";
void initializeProfiles(){if(!registry.empty())return;
	advancedfx::RecordingProfileInfo sampler;sampler.Name="afxSampler30";sampler.Protected=true;
	sampler.Type=advancedfx::RecordingProfileInfo::Kind::Sampler;sampler.OutputSettings="afxDefault";sampler.OutputFps=30;
	registry.emplace(sampler.Name,sampler);
	advancedfx::RecordingProfileInfo ffmpeg;ffmpeg.Name="afxFfmpegLosslessFast";ffmpeg.Protected=true;
	ffmpeg.Type=advancedfx::RecordingProfileInfo::Kind::Ffmpeg;ffmpeg.FfmpegOptions="-c:v libx264rgb";registry.emplace(ffmpeg.Name,ffmpeg);
	advancedfx::RecordingProfileInfo def;def.Name="afxDefault";def.Protected=true;registry.emplace(def.Name,def);
}
std::vector<std::string>GetProfiles(){initializeProfiles();std::vector<std::string>result;for(auto&v:registry)result.push_back(v.first);return result;}
std::string CurrentProfile(){initializeProfiles();return chosen;}
bool SetProfile(const char*name){initializeProfiles();if(testRecording||!name||!registry.count(name))return false;chosen=name;return true;}
bool GetProfileInfo(const char*name,advancedfx::RecordingProfileInfo&out){initializeProfiles();auto it=registry.find(name?name:"");if(it==registry.end())return false;out=it->second;return true;}
bool DuplicateProfile(const char*src,const char*name){initializeProfiles();if(testRecording||!src||!name||!*name||registry.count(name))return false;
	auto it=registry.find(src);if(it==registry.end()||it->second.Type==advancedfx::RecordingProfileInfo::Kind::Other)return false;
	auto copy=it->second;copy.Name=name;copy.Protected=false;registry.emplace(name,copy);return true;}
bool ApplyProfileEdits(const advancedfx::RecordingProfileInfo&info){initializeProfiles();auto it=registry.find(info.Name);if(testRecording||it==registry.end()||it->second.Protected||info.OutputFps<=0||info.Exposure<0||info.Exposure>1)return false;it->second=info;return true;}
bool RemoveProfile(const char*name){initializeProfiles();for(const auto &entry:registry)if(entry.second.Type==advancedfx::RecordingProfileInfo::Kind::Sampler&&entry.second.OutputSettings==(name?name:""))return false;auto it=registry.find(name?name:"");if(testRecording||it==registry.end()||it->second.Protected||chosen==name)return false;registry.erase(it);return true;}
}}}
template<class T> struct CapturedMap : std::map<std::string,T> { T& at(const std::string &key) { auto found=this->find(key);if(found==this->end())throw std::runtime_error("Missing captured control: "+key);return found->second; } };
struct Rect{ImVec2 Min,Max;ImGuiID Id=0;ImVec2 ClipMin{},ClipMax{};bool Disabled=false;};CapturedMap<Rect>widgets;CapturedMap<int>intValues;CapturedMap<double>doubleValues;
std::map<std::string,std::string> widgetOwners;
std::map<std::string,std::string> timelineOwners;
ImGuiID expectedItemId=0;
bool expectedItemClicked=false;
struct ItemTrace{ImVec2 Mouse{},Min{},Max{};bool Hovered=false,Active=false,Clicked=false,MouseDown=false;ImGuiID ActiveId=0,HoveredId=0;std::string CurrentWindow,HoveredWindow;};
ItemTrace expectedItemTrace;
void trackItem(const char*l,bool activated=false){
 ImGuiID id=ImGui::GetItemID();ImVec2 min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
 ImGuiWindow *owner=GImGui?GImGui->CurrentWindow:nullptr;
 const ImVec2 clipMin=owner&&owner->DrawList?owner->DrawList->GetClipRectMin():ImVec2(0,0);
 const ImVec2 clipMax=owner&&owner->DrawList?owner->DrawList->GetClipRectMax():ImVec2(0,0);
 const std::string ownerName=owner?owner->Name:"";
 std::string key=l;
 if(widgets.count(key)){
  const std::string base=std::string(l)+"##window:"+ownerName;
  key=base;
  for(unsigned suffix=2;widgets.count(key);++suffix)
   key=base+"#"+std::to_string(suffix);
 }
 widgets[key]={min,max,id,clipMin,clipMax,(ImGui::GetItemFlags()&ImGuiItemFlags_Disabled)!=0};
 widgetOwners[key]=ownerName;
 const bool hovered=ImGui::IsItemHovered(),active=ImGui::IsItemActive();
 const bool clicked=ImGui::IsItemClicked(ImGuiMouseButton_Left);
 if(id==expectedItemId){
  if(clicked)expectedItemClicked=true;
  const auto&io=ImGui::GetIO();
  if(io.MousePos.x>=min.x&&io.MousePos.x<=max.x&&io.MousePos.y>=min.y&&io.MousePos.y<=max.y&&(!expectedItemClicked||clicked)){
   auto*current=GImGui?GImGui->CurrentWindow:nullptr;auto*under=GImGui?GImGui->HoveredWindow:nullptr;
   expectedItemTrace={io.MousePos,min,max,hovered,active,clicked,io.MouseDown[0],GImGui?GImGui->ActiveId:0,GImGui?GImGui->HoveredId:0,current?current->Name:"<none>",under?under->Name:"<none>"};
  }
 }
}
bool trackDouble(const char*l,double*v,double step=0,double fast=0,const char*format="%.6f",ImGuiInputTextFlags flags=0){bool b=ImGui::InputDouble(l,v,step,fast,format,flags);doubleValues[l]=*v;trackItem(l,b);return b;}
bool trackFloat(const char*l,float*v,float step=0,float fast=0,const char*format="%.3f",ImGuiInputTextFlags flags=0){bool b=ImGui::InputFloat(l,v,step,fast,format,flags);trackItem(l,b);return b;}
bool trackTree(const char*l){bool b=ImGui::TreeNode(l);trackItem(l,b);return b;}
bool trackHeader(const char*l,ImGuiTreeNodeFlags flags=0){bool b=ImGui::CollapsingHeader(l,flags);trackItem(l,b);return b;}
bool trackCheckbox(const char*l,bool*v){bool b=ImGui::Checkbox(l,v);trackItem(l,b);return b;}
bool trackButton(const char*l,const ImVec2&s=ImVec2(0,0)){bool b=ImGui::Button(l,s);trackItem(l,b);return b;}
bool trackSeekMenuItem(const char*l){bool b=ImGui::MenuItem(l);trackItem(l,b);return b;}
bool trackTab(const char*l,bool*p=nullptr,ImGuiTabItemFlags f=0){bool b=ImGui::BeginTabItem(l,p,f);trackItem(l,b);return b;}
ImGuiWindow *findActiveComboPopup(){if(!GImGui||GImGui->OpenPopupStack.empty())return nullptr;auto *window=GImGui->OpenPopupStack.back().Window;return window&&window->Active?window:nullptr;}
ImGuiWindow *findWindowByNameSuffix(const char *suffix){
 if(!GImGui||!suffix)return nullptr;
 for(int i=0;i<GImGui->Windows.Size;++i){
  ImGuiWindow *window=GImGui->Windows[i];
  if(window&&std::string(window->Name).find(suffix)!=std::string::npos)return window;
 }
 return nullptr;
}
bool trackInvisible(const char*l,const ImVec2&s,ImGuiButtonFlags f=0){bool b=ImGui::InvisibleButton(l,s,f);trackItem(l,b);return b;}
std::map<int,int> sequencerLabels;std::map<int,ImVec2> sequencerKeyPoints;void TestRecordNeoLabel(int tick,int index,ImVec2 point){sequencerLabels[tick]=index;sequencerKeyPoints[tick]=point;}
int tooltipSpanTick=-1;void TestRecordSpanTooltip(int tick){tooltipSpanTick=tick;}
namespace ImGui{void TestSetNeoView(float zoom,int offset);bool TestIsNeoTimelineSpanSelected(std::uint64_t id);bool TestNeoIsSelecting();ImVec2 TestNeoPlayheadPoint(double tick);double TestNeoDisplayFrame();}
int seqEnd=0,viewStart=0,viewEnd=0,timelineSelected=0;Rect seqRect,graphRect;
struct Span{int Begin,End;ImU32 Color;std::string Caption;std::uint64_t SelectionId;};std::vector<Span> spans;
struct NeoMarqueeTrace{std::uint64_t Id;ImVec2 SpanMin,SpanMax,MarqueeMin,MarqueeMax;bool Overlaps,Ctrl,Shift,SelectedAfter;int SelectionCount;};std::vector<NeoMarqueeTrace> neoMarqueeTrace;void TestRecordNeoMarqueeSpan(std::uint64_t id,ImVec2 spanMin,ImVec2 spanMax,ImVec2 marqueeMin,ImVec2 marqueeMax,bool overlaps,bool ctrl,bool shift,bool selected,int selectionCount){if(id)neoMarqueeTrace.push_back({id,spanMin,spanMax,marqueeMin,marqueeMax,overlaps,ctrl,shift,selected,selectionCount});}
std::map<std::string,ImVec2> spanPoints;std::map<std::string,Rect> spanBounds;std::map<std::uint64_t,Rect> spanSelectionBounds;std::map<std::uint64_t,Rect> spanHitSelectionBounds;std::map<std::uint64_t,bool> spanHovered;std::map<int,ImVec2> playerSamplePoints;bool g_TestAdjustmentGroupResizeStarted=false;int g_TestAdjustmentGroupResizeEdge=-99;void TestRecordNeoSpanBounds(std::uint64_t id,ImVec2 min,ImVec2 max){if(id){spanHitSelectionBounds[id].Min=min;spanHitSelectionBounds[id].Max=max;}}void TestRecordNeoSpanHover(std::uint64_t id,bool hover){if(id)spanHovered[id]=hover;}
bool trackSpan(int begin,int end,ImU32 color,const char*caption=nullptr,bool*hovered=nullptr,bool block=false,bool selected=false,int blendEnd=-1,bool groupHeader=false,bool interactive=true,std::uint64_t selectionId=0){spans.push_back({begin,end,color,caption?caption:"",selectionId});auto*d=ImGui::GetWindowDrawList();int n=d->VtxBuffer.Size;bool clicked=ImGui::NeoTimelineSpan(begin,end,color,caption,hovered,block,selected,blendEnd,groupHeader,interactive,selectionId);if(caption&&(selectionId||begin==end||block)&&d->VtxBuffer.Size>=n+4){ImVec2 low(FLT_MAX,FLT_MAX),high(-FLT_MAX,-FLT_MAX);for(int i=n;i<d->VtxBuffer.Size;++i){auto p=d->VtxBuffer[i].pos;low.x=std::min(low.x,p.x);low.y=std::min(low.y,p.y);high.x=std::max(high.x,p.x);high.y=std::max(high.y,p.y);}spanPoints[caption]={(low.x+high.x)/2,(low.y+high.y)/2};spanBounds[caption]={{low.x,low.y},{high.x,high.y}};if(selectionId)spanSelectionBounds[selectionId]={{low.x,low.y},{high.x,high.y}};if(std::string(caption)=="Original player sample")playerSamplePoints[begin]=spanPoints[caption];}if(caption&&*caption)trackItem(caption,clicked);return clicked;}
bool trackSequencer(const char*id,int32_t*frame,int32_t*start,int32_t*end,const ImVec2&size,ImGuiNeoSequencerFlags flags){seqEnd=*end;seqRect={ImGui::GetCursorScreenPos(),ImGui::GetCursorScreenPos()+size};bool b=ImGui::BeginNeoSequencer(id,frame,start,end,size,flags);trackItem(id,b);if(b)ImGui::GetNeoSequencerView(&viewStart,&viewEnd);return b;}
bool trackSelectable(const char*l,bool selected=false,ImGuiSelectableFlags flags=0,const ImVec2&size=ImVec2(0,0)){bool b=ImGui::Selectable(l,selected,flags,size);trackItem(l,b);return b;}
void trackKeyframe(int32_t*value){ImGui::NeoKeyframe(value);timelineSelected+=ImGui::IsNeoKeyframeSelected();}
bool trackGroup(const char *l,bool *open){bool b=ImGui::BeginNeoGroup(l,open);auto min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();ImGuiWindow *owner=GImGui?GImGui->CurrentWindow:nullptr;trackItem(l,b);
 // Neo Sequencer submits the disclosure arrow and group label as two different
 // ImGui items. The item left behind by BeginNeoGroup is the label, not the
 // privately-ID'd arrow, so this rectangle is consumed by groupDisclosure().
 const std::string arrowKey=std::string(l)+"##collapse";
 widgets[arrowKey]={{min.x-ImGui::GetFontSize(),min.y},{min.x,min.y+ImGui::GetFontSize()},0};
 widgetOwners[arrowKey]=owner?owner->Name:"";return b;}
bool trackTimeline(const char*l,bool*open=nullptr,ImGuiNeoTimelineFlags flags=0){bool b=ImGui::BeginNeoTimelineEx(l,open,flags);trackItem(l,b);ImGuiWindow *owner=GImGui?GImGui->CurrentWindow:nullptr;timelineOwners[l]=owner?owner->Name:"";return b;}
bool trackArrayCombo(const char*l,int*v,const char*const items[],int count,int height=-1){bool b=ImGui::Combo(l,v,items,count,height);trackItem(l,b);return b;}
bool trackArrayCombo(const char*l,int*v,const char*items,int height=-1){bool b=ImGui::Combo(l,v,items,height);trackItem(l,b);return b;}
bool trackSlider(const char*l,float*v,float min,float max,const char*format,ImGuiSliderFlags flags=0){bool b=ImGui::SliderFloat(l,v,min,max,format,flags);trackItem(l,b);return b;}
bool trackCombo(const char*l,const char*p,ImGuiComboFlags f=0){bool b=ImGui::BeginCombo(l,p,f);trackItem(l,b);return b;}
'''
preamble+=r"""
bool trackInt(const char*l,int*v,int step=1,int fast=100,ImGuiInputTextFlags f=0){bool b=ImGui::InputInt(l,v,step,fast,f);intValues[l]=*v;trackItem(l,b);return b;}
bool trackText(const char*l,char*v,size_t n,ImGuiInputTextFlags f=0,ImGuiInputTextCallback cb=nullptr,void*u=nullptr){bool b=ImGui::InputText(l,v,n,f,cb,u);trackItem(l,b);return b;}
bool trackMultiline(const char*l,char*v,size_t n,const ImVec2&size=ImVec2(0,0),ImGuiInputTextFlags f=0){bool b=ImGui::InputTextMultiline(l,v,n,size,f);trackItem(l,b);return b;}
"""
s=s.replace('ImGui::InputInt(', 'trackInt(')
s=s.replace('ImGui::InputText(', 'trackText(').replace('ImGui::InputTextMultiline(', 'trackMultiline(')
s=s.replace('ImGui::InputDouble(', 'trackDouble(').replace('ImGui::Checkbox(', 'trackCheckbox(').replace('ImGui::Button(', 'trackButton(').replace('ImGui::SmallButton(', 'trackButton(').replace('ImGui::BeginTabItem(', 'trackTab(').replace('ImGui::BeginNeoSequencer(', 'trackSequencer(').replace('ImGui::BeginNeoGroup(', 'trackGroup(').replace('ImGui::Selectable(', 'trackSelectable(').replace('ImGui::BeginCombo(', 'trackCombo(').replace('ImGui::InvisibleButton(', 'trackInvisible(').replace('ImGui::Combo(', 'trackArrayCombo(').replace('ImGui::SliderFloat(', 'trackSlider(').replace('ImGui::BeginNeoTimelineEx(', 'trackTimeline(').replace('ImGui::NeoKeyframe(', 'trackKeyframe(')
s=s.replace('ImGui::NeoTimelineSpan(', 'trackSpan(')
s=s.replace('ImGui::MenuItem("Enable selected")','trackSeekMenuItem("Enable selected")')
s=s.replace('ImGui::MenuItem("Disable selected")','trackSeekMenuItem("Disable selected")')
s=s.replace('ImGui::MenuItem("Enable selected effects")','trackSeekMenuItem("Enable selected effects")')
s=s.replace('ImGui::MenuItem("Disable selected effects")','trackSeekMenuItem("Disable selected effects")')
s=s.replace('ImGui::MenuItem("Unlink selected effects")','trackSeekMenuItem("Unlink selected effects")')
s=s.replace('ImGui::MenuItem(action.c_str())','trackSeekMenuItem(action.c_str())')
s=s.replace('ImGui::MenuItem("Go to")','trackSeekMenuItem("Go to")').replace('ImGui::MenuItem("Go to with lead-in")','trackSeekMenuItem("Go to with lead-in")')
s=s.replace('ImGui::MenuItem("Edit")','trackSeekMenuItem("Edit")').replace('ImGui::MenuItem("Remove")','trackSeekMenuItem("Remove")')
s=s.replace('ImGui::TextUnformatted(text.c_str());','TestRecordHudText(text); ImGui::TextUnformatted(text.c_str());',1)
s=s.replace('ImGui::TreeNode("Bounding box filters")','trackTree("Bounding box filters")')
s=s.replace('ImGui::TreeNode("Trail categories")','trackTree("Trail categories")')
s=s.replace('ImGui::TreeNode("Animation diagnostics")','trackTree("Animation diagnostics")')
s=s.replace('ImGui::CollapsingHeader(', 'trackHeader(').replace('ImGui::TreeNode("Player filter (optional)")','trackTree("Player filter (optional)")')
def instrument_overlay_module(source):
    replacements = (
        ('ImGui::InputInt(', 'trackInt('),
        ('ImGui::InputText(', 'trackText('),
        ('ImGui::InputTextMultiline(', 'trackMultiline('),
        ('ImGui::InputDouble(', 'trackDouble('),
        ('ImGui::InputFloat(', 'trackFloat('),
        ('ImGui::Checkbox(', 'trackCheckbox('),
        ('ImGui::Button(', 'trackButton('),
        ('ImGui::SmallButton(', 'trackButton('),
        ('ImGui::BeginTabItem(', 'trackTab('),
        ('ImGui::BeginNeoSequencer(', 'trackSequencer('),
        ('ImGui::BeginNeoGroup(', 'trackGroup('),
        ('ImGui::Selectable(', 'trackSelectable('),
        ('ImGui::BeginCombo(', 'trackCombo('),
        ('ImGui::InvisibleButton(', 'trackInvisible('),
        ('ImGui::Combo(', 'trackArrayCombo('),
        ('ImGui::SliderFloat(', 'trackSlider('),
        ('ImGui::BeginNeoTimelineEx(', 'trackTimeline('),
        ('ImGui::NeoKeyframe(', 'trackKeyframe('),
        ('ImGui::NeoTimelineSpan(', 'trackSpan('),
        ('ImGui::CollapsingHeader(', 'trackHeader('),
        ('ImGui::MenuItem("Go to")', 'trackSeekMenuItem("Go to")'),
        ('ImGui::MenuItem("Go to with lead-in")', 'trackSeekMenuItem("Go to with lead-in")'),
        ('ImGui::MenuItem("Edit")', 'trackSeekMenuItem("Edit")'),
        ('ImGui::MenuItem("Remove")', 'trackSeekMenuItem("Remove")'),
        ('ImGui::TreeNode("Bounding box filters")', 'trackTree("Bounding box filters")'),
        ('ImGui::TreeNode("Trail categories")', 'trackTree("Trail categories")'),
        ('ImGui::TreeNode("Player filter (optional)")', 'trackTree("Player filter (optional)")'),
        ('ImGui::TreeNode("Animation diagnostics")', 'trackTree("Animation diagnostics")'),
    )
    for original, replacement in replacements:
        source = source.replace(original, replacement)
    return '#include "tests/fork_features/support/overlay_test_hooks.h"\n' + source

module_source = instrument_overlay_module(module_source)
recording_module_source = instrument_overlay_module(recording_module_source)
# Exercise MSVC's Windows macro environment after headers, including the
# cache diagnostics and held-key controls, rather than relying on MinGW defaults.
s=s.replace('namespace AfxHookSource', '#define min(a,b) (((a)<(b))?(a):(b))\n#define max(a,b) (((a)>(b))?(a):(b))\nnamespace AfxHookSource',1)
s=s.replace('static bool g_ShowCurveEditor', '#undef min\n#undef max\nstatic bool g_ShowCurveEditor',1)
s=s.replace('void Draw()\n{', '#define min(a,b) (((a)<(b))?(a):(b))\n#define max(a,b) (((a)>(b))?(a):(b))\nvoid Draw()\n{',1)
s+='\n#undef min\n#undef max\n'
# Keep Windows' min/max macros active around the field editor, even on non-Windows hosts.
s=s.replace('static bool ModifierField(', '#define min(a,b) (((a)<(b))?(a):(b))\n#define max(a,b) (((a)>(b))?(a):(b))\nstatic bool ModifierField(')
s=s.replace('static void ApplyModifierFields(', '#undef min\n#undef max\nstatic void ApplyModifierFields(')

s=s.replace('struct CurveSamples\n{', 'static size_t curveSampleBuilds=0;\nstruct CurveSamples\n{').replace('\t\tRevision = path.GetGeometryRevision();', '\t\t++curveSampleBuilds; Revision = path.GetGeometryRevision();',1)
# Count actual recovery I/O in the real editor source, without production instrumentation.
s=s.replace('static bool g_Autosave = true;', 'static size_t recoveryWrites=0, recoveryRemoves=0;\nstatic bool g_Autosave = true;')
s=s.replace('std::filesystem::remove(g_RecoveryFile, error);', '++recoveryRemoves; std::filesystem::remove(g_RecoveryFile, error);')
s=s.replace('!paths.SaveAll(g_RecoveryFile.wstring().c_str(), true)', '!(++recoveryWrites, paths.SaveAll(g_RecoveryFile.wstring().c_str(), true))')
s=s.replace('static void DrawSpeedProfile(', 'static std::vector<double> drawnSpeedKeyProgress;\nstatic void DrawSpeedProfile(').replace('const auto keyProgress = path.GetSpeedKeyProgress();', 'const auto keyProgress = path.GetSpeedKeyProgress(); drawnSpeedKeyProgress=keyProgress;')
s=s.replace('// Background + border', 'graphRect = {p0,p1};\n// Background + border')
# Exercise the actual CPU/render queue with a fake D3D device that rejects producer-thread calls.
collision_header=(root/'AfxHookSource/MirvCalcs.h').read_text()
collision_header=source_region(collision_header,'// Optional TF2 camera collision.','// End optional TF2 camera collision.','TF2 camera collision declarations')
collision_source=(root/'AfxHookSource/MirvCalcs.cpp').read_text()
collision_abi=source_region(collision_source,'struct alignas(16) MirvTf2Ray_t','bool Mirv_Tf2_TraceEntity(','TF2 collision ABI types')
collision_core=source_region(collision_source,'// Optional camera collision implementation.','// End optional camera collision implementation.','camera collision implementation')
# Low-level traces explicitly supply sample times; emulate an unavailable native demo clock.
collision_core=collision_core.replace('GetCurrentDemoTime', 'CollisionDemoTime')
collision_core='bool CollisionDemoTime(double&){return false;}\n'+collision_core
collision_command=(root/'AfxHookSource/MirvCam.cpp').read_text()
collision_command=source_region(collision_command,'// Camera collision console command.','// End camera collision console command.','camera collision console command')
collision_stub=r"""
#include <mutex>
std::vector<std::pair<void*,const char*>> collisionClasses;
namespace SOURCESDK { namespace TF2 {using HTOOLHANDLE=size_t;constexpr HTOOLHANDLE HTOOLHANDLE_INVALID=0;struct IClientTools {
 void*GetLocalPlayer(){return (void*)1;}bool IsPlayer(void*p){return p==(void*)1||p==(void*)2;}
 int GetEntIndex(void*p){return int(size_t(p));}HTOOLHANDLE GetToolHandleForEntityByIndex(int i){return i;}
 HTOOLHANDLE AttachToEntity(void*p){return size_t(p);}void DetachFromEntity(void*){}
 const char*GetClassname(HTOOLHANDLE h){for(auto v:collisionClasses)if(size_t(v.first)==h)return v.second;return "prop_dynamic";}
};}};
bool collisionToolsAvailable=true,collisionFactoryAvailable=true;
struct CClientToolsTf2{static CClientToolsTf2*Instance(){static CClientToolsTf2 t;return collisionToolsAvailable?&t:nullptr;}SOURCESDK::TF2::IClientTools*GetClientTools(){static SOURCESDK::TF2::IClientTools t;return &t;}};
void*CollisionFactory(const char*,int*);
void*(*g_AppSystemFactory)(const char*,int*)=CollisionFactory;
struct IWrpCommandArgs{virtual int ArgC()=0;virtual const char*ArgV(int)=0;};
"""
collision_fake=r"""
struct CollisionBox {double Min[3],Max[3];void*Entity=nullptr;};
struct CollisionFakeTrace:CMirvTf2EngineTrace{
 std::vector<CollisionBox>Boxes;int Queries=0;unsigned Mask=0;bool IsRay=true;float Radius=0;
 void _UNUSED_GetPointContents()override{}void _UNUSED_GetPointContents_Collideable()override{}
 void ClipRayToEntity(const MirvTf2Ray_t&r,unsigned mask,void*entity,MirvTf2Trace_t*out)override{
  struct Only:CMirvTf2TraceFilter{void*Entity;Only(void*p):CMirvTf2TraceFilter(nullptr),Entity(p){}bool ShouldHitEntity(void*p,int)override{return p==Entity;}}only(entity);
  auto boxes=Boxes;Boxes.erase(std::remove_if(Boxes.begin(),Boxes.end(),[&](const CollisionBox&b){return b.Entity!=entity;}),Boxes.end());
  TraceRay(r,mask,&only,out);Boxes=boxes;
 }
 void _UNUSED_ClipRayToCollideable()override{}
 void TraceRay(const MirvTf2Ray_t&r,unsigned mask,CMirvTf2TraceFilter*f,MirvTf2Trace_t*out)override{
  ++Queries;Mask=mask;IsRay=r.isRay;Radius=r.extents[0];*out={};out->fraction=1;
  for(const auto&box:Boxes){if(box.Entity&&!f->ShouldHitEntity(box.Entity,mask))continue;
   double lo[3],hi[3];bool inside=true,endInside=true;
   for(int a=0;a<3;++a){lo[a]=box.Min[a]-r.extents[a];hi[a]=box.Max[a]+r.extents[a];inside&=r.start[a]>lo[a]+1e-6&&r.start[a]<hi[a]-1e-6;endInside&=r.start[a]+r.delta[a]>lo[a]&&r.start[a]+r.delta[a]<hi[a];}
   if(inside){out->startSolid=true;out->allSolid=endInside;out->fraction=0;continue;}
   double enter=0,leave=1;int axis=-1;double sign=0;bool hit=true;
   for(int a=0;a<3;++a){if(std::abs(r.delta[a])<1e-12){if(r.start[a]<=lo[a]||r.start[a]>=hi[a])hit=false;continue;}
    double t0=(lo[a]-r.start[a])/r.delta[a],t1=(hi[a]-r.start[a])/r.delta[a];double n=-1;if(t0>t1){std::swap(t0,t1);n=1;}
    if(t0>=enter){enter=t0;axis=a;sign=n;}leave=(std::min)(leave,t1);if(enter>leave)hit=false;}
   if(hit&&axis>=0&&enter>=0&&enter<=out->fraction&&leave>=0){out->fraction=(float)enter;out->plane={};out->plane.normal[axis]=(float)sign;out->entity=box.Entity;}
  }
 }
}collisionTrace;
void*CollisionFactory(const char*name,int*){return collisionFactoryAvailable&&!strcmp(name,"EngineTraceClient003")?&collisionTrace:nullptr;}
void collisionCommand(std::initializer_list<const char*>v){struct Args:IWrpCommandArgs{std::vector<const char*>V;int ArgC()override{return V.size();}const char*ArgV(int i)override{return V[i];}}a;a.V=v;if(a.V.size()>1&&!strcmp(a.V[1],"attach"))MirvCameraAttachFollowCommand(&a);else MirvCameraCollisionCommand(&a);}
"""
collision_code=collision_header+collision_stub+collision_abi+collision_core+collision_command+collision_fake
collision_stage=(root/'AfxHookSource/RenderView.cpp').read_text()
collision_stage=source_region(collision_stage,'// Collision correction is the last position stage','// End collision correction stage.','camera collision correction stage')
collision_code+='void CollisionView(bool collisionFree,const CamPath*collisionPath,double curTime,double collisionTime,const double*LastCameraOrigin,float&Tx,float&Ty,float&Tz,const double*inputOrigin=nullptr){auto*m_MirvInput=&input;float collisionInputX=inputOrigin?inputOrigin[0]:Tx,collisionInputY=inputOrigin?inputOrigin[1]:Ty,collisionInputZ=inputOrigin?inputOrigin[2]:Tz;'+collision_stage+'}\n'

attached_view_prefix=r"""
void AttachedView(const void*identity,void*entity,const double*pivot,const double*root,double time,int mode,bool useAim,const double*aimFrom,const double*target,float&Tx,float&Ty,float&Tz,float outAngles[3],const float*cachedAimAngles=nullptr,bool softAim=false){
 float Fov=90;int LastWidth=1600,LastHeight=900;
 const void*attachedIdentity=identity;void*attachedEntity=entity;const double*attachedPivot=pivot;const double*attachedRoot=root;
 const int MIRV_TF2_BONEMODE_WORLD=3;int attachedMode=mode;const void*aimAttachment=useAim?identity:nullptr;const void*aimAngleAttachment=(useAim||softAim)?identity:nullptr;
 const double*aimCameraOrigin=aimFrom;float aimCameraAngles[3];for(int i=0;i<3;++i)aimCameraAngles[i]=cachedAimAngles?cachedAimAngles[i]:outAngles[i];
 struct Flags{bool m_SourceUseXRotation=true,m_SourceUseYRotation=true,m_SourceUseZRotation=true;}g_MirvCam;
 struct Aim{Afx::Math::Vector3 target;const Afx::Math::Vector3&GetLastTargetOrigin()const{return target;}}g_Aiming{{target[0],target[1],target[2]}};
 struct Time{double time;double GetCurTime(){return time;}}g_MirvTime{time};
 float&Rx=outAngles[0];float&Ry=outAngles[1];float&Rz=outAngles[2];
"""
attached_stage=(root/'AfxHookSource/RenderView.cpp').read_text()
attached_stage=source_region(attached_stage,'// Attached camera follow and framing.','// End attached camera follow and framing.','attached camera follow stage')
collision_code+=attached_view_prefix+attached_stage+'}\n'


renderer=(root/'AfxHookSource/Gui.cpp').read_text()
renderer=source_region(renderer,'class CImGuiRenderCacheManager','} m_ImGuiRernderCacheManager;','ImGui render cache manager')+'};'
constants=sorted(set(re.findall(r'\bD3D[A-Z_0-9]+\b',renderer))-{'D3DVIEWPORT9','D3DMATRIX','D3DSURFACE_DESC'})
render_preamble=r"""
#include <thread>
#include <functional>
#include <memory>
#include <mutex>
#include <list>
namespace RenderCacheTest {
using DWORD=unsigned int;using LONG=long;using D3DCOLOR=ImU32;
struct RECT{LONG left,top,right,bottom;};struct D3DMATRIX{float m[4][4];};struct D3DVIEWPORT9{DWORD X,Y,Width,Height;float MinZ,MaxZ;};
struct CUSTOMVERTEX{float pos[3];D3DCOLOR col;float uv[2];};
static constexpr int TRUE=1,FALSE=0;
std::thread::id renderThread;std::atomic<int> wrongThread{0},calls{0};
void gpu(){++calls;if(std::this_thread::get_id()!=renderThread)++wrongThread;}
struct Buffer{std::vector<unsigned char> Bytes;bool Locked=false;bool *Fail=nullptr;Buffer(size_t n,bool*f):Bytes(n),Fail(f){}int Lock(unsigned,unsigned,void**out,int){gpu();if(Fail&&*Fail){*Fail=false;return -1;}Locked=true;*out=Bytes.data();return 0;}void Unlock(){gpu();Locked=false;}void Release(){gpu();delete this;}};
using IDirect3DVertexBuffer9=Buffer;using IDirect3DIndexBuffer9=Buffer;using LPDIRECT3DVERTEXBUFFER9=Buffer*;using LPDIRECT3DINDEXBUFFER9=Buffer*;
struct D3DSURFACE_DESC{DWORD Width=1600,Height=1000;};
bool SUCCEEDED(int hr){return hr>=0;}
struct IDirect3DSurface9{int References=1,Writes=0;D3DSURFACE_DESC Desc{};int GetDesc(D3DSURFACE_DESC*d){gpu();*d=Desc;return 0;}void Release(){gpu();--References;}};
struct IDirect3DStateBlock9{std::function<int()>Save,Restore;int Capture(){gpu();return Save();}int Apply(){gpu();return Restore();}void Release(){gpu();delete this;}};
struct IDirect3DDevice9{
 bool FailVertex=false,FailIndex=false,FailCapture=false,FailTransform=false,FailTarget=false;int Draws=0,Frames=0;float FirstX=0;Buffer*VB=nullptr,*IB=nullptr;
 using StateMap=std::map<std::pair<int,int>,uintptr_t>;StateMap States;std::map<int,D3DMATRIX>Transforms;
 IDirect3DSurface9 Back,Offscreen;IDirect3DSurface9*Target=&Back;
 int GetRenderTarget(int,IDirect3DSurface9**out){gpu();if(FailTarget)return -1;*out=Target;++Target->References;return 0;}
 int GetBackBuffer(int,int,int,IDirect3DSurface9**out){gpu();*out=&Back;++Back.References;return 0;}
 int CreateVertexBuffer(unsigned n,int,int,int,Buffer**out,void*){gpu();*out=new Buffer(n,&FailVertex);return 0;}
 int CreateIndexBuffer(unsigned n,int,int,int,Buffer**out,void*){gpu();*out=new Buffer(n,&FailIndex);return 0;}
 int CreateStateBlock(int,IDirect3DStateBlock9**out){gpu();++Frames;auto saved=std::make_shared<StateMap>();
  *out=new IDirect3DStateBlock9{[this,saved]{if(FailCapture)return -1;*saved=States;return 0;},[this,saved]{States=*saved;return 0;}};return 0;}
 void SetStreamSource(int,Buffer*v,int,unsigned){gpu();VB=v;States[{1,0}]=(uintptr_t)v;}void SetIndices(Buffer*v){gpu();IB=v;States[{1,1}]=(uintptr_t)v;}
 void DrawIndexedPrimitive(int,int,int,unsigned,int,unsigned){gpu();++Draws;++Target->Writes;FirstX=reinterpret_cast<CUSTOMVERTEX*>(VB->Bytes.data())->pos[0];}
 void SetFVF(int v){gpu();States[{1,2}]=v;}void SetViewport(D3DVIEWPORT9*v){gpu();States[{1,3}]=v->Width;}
 void SetRenderState(int k,int v){gpu();States[{2,k}]=v;}void SetPixelShader(void*v){gpu();States[{3,0}]=(uintptr_t)v;}
 void SetVertexShader(void*v){gpu();States[{3,1}]=(uintptr_t)v;}void SetTextureStageState(int stage,int k,int v){gpu();States[{4,stage*1000+k}]=v;}
 void SetSamplerState(int stage,int k,int v){gpu();States[{5,stage*1000+k}]=v;}
 void SetTransform(int k,const D3DMATRIX*m){gpu();Transforms[k]=*m;}
 int GetTransform(int k,D3DMATRIX*m){gpu();if(FailTransform)return -1;*m=Transforms[k];return 0;}
 void SetTexture(int k,void*v){gpu();States[{6,k}]=(uintptr_t)v;}void SetScissorRect(const RECT*v){gpu();States[{7,0}]=v->left;}
};
static void*g_FontTexture=nullptr;
"""
render_code=render_preamble+'\n'.join('constexpr int '+name+'='+str(i+1)+';' for i,name in enumerate(constants))+'\n'+renderer+'\n}\n'
# Real ownership/cursor hooks, with fake Win32 state. Hot callbacks must not query Source.
gui_source=(root/'AfxHookSource/Gui.cpp').read_text()
a=marker_at(gui_source,'bool g_OverlayWindowFocused','overlay window ownership state')
owner=gui_source[a:marker_at(gui_source,'} // namespace','overlay window ownership namespace end',a)]
a=marker_at(gui_source,'bool OnSetCursorPos(','overlay cursor position hook')
hooks=gui_source[a:marker_at(gui_source,'bool GetWorldGlyph','overlay cursor hook end',a)]
hooks=re.sub(r'\b__(?:in_opt|in|out)\b','',hooks)
a=marker_at(gui_source,'// WM_SETCURSOR is a hot/reentrant','overlay cursor window message handler')
message=gui_source[a:marker_at(gui_source,'if (msg == WM_KILLFOCUS','overlay focus message handler boundary',a)]
cursor_preamble=r"""
namespace CursorInputTest {
using HCURSOR=void*;using HWND=void*;using BOOL=bool;
struct POINT{int x=0,y=0;};using LPPOINT=POINT*;struct RECT{int left=0,top=0,right=1600,bottom=1000;};
constexpr bool TRUE=true,FALSE=false;constexpr UINT WM_SETCURSOR=0x20,HTCLIENT=1;
unsigned LOWORD(LPARAM v){return unsigned(v)&65535;}
bool Supported=true;bool IsSupported(){return Supported;}
bool NativeCaptured=false;void NativeInput_SetCapture(bool b){NativeCaptured=b;}
namespace CameraOverlay{bool Open=true,Look=false;int Finishes=0;bool IsOpen(){return Open;}bool IsMouseLook(){return Look;}void FinishEdit(){++Finishes;}}
struct Input{int Clears=0;void ClearMovementInput(){++Clears;}}cursorInput;
struct View{bool Menu=false,Visible=false;int Queries=0;Input*m_MirvInput=&cursorInput;void UiCursorStatus(bool&a,bool&v){++Queries;a=true;v=Visible;}bool IsSourceUiActive(){++Queries;return Menu;}}g_Hook_VClient_RenderView;
int Releases=0;void MirvCampathPreview_ReleaseKeys(){++Releases;}
HWND g_hWnd=reinterpret_cast<HWND>(1);void*g_FontTexture=reinterpret_cast<void*>(1);
constexpr auto IDC_ARROW="arrow";
HCURSOR LoadCursor(void*,const char*){return reinterpret_cast<HCURSOR>(5);}
HCURSOR Hardware=reinterpret_cast<HCURSOR>(2),m_GameCursor=nullptr;HWND Capture=g_hWnd;
POINT Physical{200,250},m_GameCursorPos;RECT Clip;
int Display=-1,OsCalls=0,CursorSets=0;
bool GetCursorPos(POINT*p){++OsCalls;*p=Physical;return true;}HCURSOR GetCursor(){++OsCalls;return Hardware;}
HCURSOR SetCursor(HCURSOR c){++OsCalls;++CursorSets;auto old=Hardware;Hardware=c;return old;}
HWND GetCapture(){++OsCalls;return Capture;}HWND SetCapture(HWND c){++OsCalls;auto old=Capture;Capture=c;return old;}
bool ReleaseCapture(){++OsCalls;Capture=nullptr;return true;}
bool GetClipCursor(RECT*r){++OsCalls;*r=Clip;return true;}bool ClipCursor(const RECT*r){++OsCalls;Clip=r?*r:RECT{};return true;}
int ShowCursor(bool show){++OsCalls;return Display+=show?1:-1;}
bool SetCursorPos(int x,int y){++OsCalls;Physical={x,y};return true;}bool ScreenToClient(HWND,POINT*){++OsCalls;return true;}
"""
cursor_code=cursor_preamble+owner+hooks+'bool CursorMessage(UINT msg, LPARAM lParam){'+message+'return false;}\n}\n'
test=r'''
int checks=0;void check(bool b,const char*m){++checks;if(!b)throw std::runtime_error(m);}
void checkImGuiScopes(const char*phase){
 auto *ctx=ImGui::GetCurrentContext();
 std::ostringstream detail;
 detail<<phase<<": ImGui scope stacks: windows="<<ctx->CurrentWindowStack.Size
       <<", currentWindow="<<(ctx->CurrentWindow?ctx->CurrentWindow->Name:"<none>")
       <<", tables="<<(ctx->CurrentTable?1:0)
       <<", tableTemp="<<ctx->TablesTempDataStacked
       <<", tabBars="<<ctx->CurrentTabBarStack.Size
       <<", currentTabBar="<<(ctx->CurrentTabBar?1:0)
       <<", popups="<<ctx->BeginPopupStack.Size;
 // NewFrame() opens ImGui's implicit Debug##Default fallback window. It is
 // the only valid window scope before Render(); Render()/EndFrame() closes it.
 const bool beforeRender=std::string(phase)=="before Render";
 const bool expectedWindowState=beforeRender
     ? ctx->CurrentWindowStack.Size==1&&ctx->CurrentWindow!=nullptr&&
           std::string(ctx->CurrentWindow->Name)=="Debug##Default"
     : ctx->CurrentWindowStack.Size==0&&ctx->CurrentWindow==nullptr;
 check(expectedWindowState,detail.str().c_str());
 check(ctx->CurrentTable==nullptr&&ctx->TablesTempDataStacked==0,detail.str().c_str());
 check(ctx->CurrentTabBarStack.Size==0&&ctx->CurrentTabBar==nullptr,detail.str().c_str());
 check(ctx->BeginPopupStack.Size==0,detail.str().c_str());
}
std::function<void()> extraUi;
static int debugFrameCount=0; void frame(ImVec2 mouse=ImVec2(-100,-100),bool down=false,float wheel=0,bool middle=false,bool right=false){++debugFrameCount;neoMarqueeTrace.clear();auto&io=ImGui::GetIO();io.DeltaTime=1.0f/60;io.MousePos=mouse;io.MouseDown[0]=down;io.MouseDown[2]=middle;io.MouseDown[1]=right;io.MouseWheel=wheel;widgets.clear();widgetOwners.clear();timelineOwners.clear();spans.clear();spanBounds.clear();spanSelectionBounds.clear();spanHitSelectionBounds.clear();spanHovered.clear();sequencerLabels.clear();timelineSelected=0;ImGui::NewFrame();AfxHookSource::CameraOverlay::Draw();if(extraUi)extraUi();checkImGuiScopes("before Render");ImGui::Render();checkImGuiScopes("after Render");check(ImGui::GetDrawData()!=nullptr,"UI produces draw data");}
bool widgetFitsClip(const char *label,float margin=1.0f){
 auto it=widgets.find(label);if(it==widgets.end())return false;
 const Rect&r=it->second;
 return r.Min.x>=r.ClipMin.x-margin&&r.Min.y>=r.ClipMin.y-margin&&
        r.Max.x<=r.ClipMax.x+margin&&r.Max.y<=r.ClipMax.y+margin;
}
// Selectable item rectangles include half ItemSpacing on each side by design.
// Dear ImGui clips both their draw commands and mouse-hover tests to the current
// window clip, so a padded rectangle may extend beyond the clip while remaining
// fully safe. Test the visible intersection instead of requiring the raw rect
// to be contained by the clip.
bool widgetIntersectsClip(const char *label){
 auto it=widgets.find(label);if(it==widgets.end())return false;
 const Rect&r=it->second;
 return std::min(r.Max.x,r.ClipMax.x)>std::max(r.Min.x,r.ClipMin.x)&&
        std::min(r.Max.y,r.ClipMax.y)>std::max(r.Min.y,r.ClipMin.y);
}
bool clickWidgetAtVisibleRightEdge(const char *label){
 auto found=widgets.find(label);if(found==widgets.end())return false;
 const std::string owner=widgetOwners.count(label)?widgetOwners.at(label):std::string();
 if(!owner.empty()){ImGui::SetWindowFocus(owner.c_str());frame();}
 found=widgets.find(label);if(found==widgets.end())return false;
 const Rect target=found->second;
 const float visibleMinX=(std::max)(target.Min.x,target.ClipMin.x);
 const float visibleMaxX=(std::min)(target.Max.x,target.ClipMax.x);
 const float visibleMinY=(std::max)(target.Min.y,target.ClipMin.y);
 const float visibleMaxY=(std::min)(target.Max.y,target.ClipMax.y);
 const float required=ImGui::CalcTextSize(label).x+2.0f*ImGui::GetStyle().FramePadding.x;
 if(visibleMaxX-visibleMinX<required||visibleMaxY<=visibleMinY)return false;
 const ImVec2 point(visibleMaxX-2.0f,(visibleMinY+visibleMaxY)*0.5f);
 expectedItemId=target.Id;expectedItemClicked=false;
 frame(point,false);frame(point,true);frame(point,false);frame();
 const bool clicked=expectedItemClicked;
 expectedItemId=0;
 return clicked;
}
// Bring a known resource row into the viewport of its own scrollable child.
// This keeps tests from clicking coordinates belonging to a clipped/stale item.
bool scrollWidgetIntoView(const char *label){
 for(int attempt=0;attempt<8;++attempt){
  auto found=widgets.find(label);if(found==widgets.end())return false;
  const std::string owner=widgetOwners.count(label)?widgetOwners.at(label):std::string();
  ImGuiWindow *window=owner.empty()?nullptr:ImGui::FindWindowByName(owner.c_str());
  if(!window)return false;
  const Rect target=found->second;
  if(target.Min.y>=target.ClipMin.y-1.0f&&target.Max.y<=target.ClipMax.y+1.0f)return true;
  const bool needsDown=target.Max.y>target.ClipMax.y;
  ImGuiWindow *scrollWindow=nullptr;
  for(ImGuiWindow *candidate=window;candidate;candidate=candidate->ParentWindow){
   const bool canMove=needsDown
      ? candidate->ScrollMax.y>candidate->Scroll.y+0.5f
      : candidate->Scroll.y>0.5f;
   if(canMove){scrollWindow=candidate;break;}
  }
  if(!scrollWindow)return target.Min.y>=target.ClipMin.y-1.0f&&target.Max.y<=target.ClipMax.y+1.0f;
  const float delta=needsDown?target.Max.y-target.ClipMax.y+2.0f:target.Min.y-target.ClipMin.y-2.0f;
  ImGui::SetScrollY(scrollWindow,scrollWindow->Scroll.y+delta);
  frame(); // SetScrollY is applied by the next NewFrame, not immediately.
 }
 auto found=widgets.find(label);if(found==widgets.end())return false;
 const Rect&r=found->second;
 return r.Min.y>=r.ClipMin.y-1.0f&&r.Max.y<=r.ClipMax.y+1.0f;
}
bool widgetDisabled(const char *label){auto found=widgets.find(label);return found!=widgets.end()&&found->second.Disabled;}
void buttonKey(const std::string &key,const char *displayLabel){
 if(!widgets.count(key))throw std::runtime_error(std::string("Missing UI control: ")+displayLabel);
 const std::string owner=widgetOwners.count(key)?widgetOwners.at(key):std::string();
 if(!owner.empty()){ImGui::SetWindowFocus(owner.c_str());frame();}
 const Rect target=widgets.at(key);if(!target.Id)throw std::runtime_error(std::string("Control has no ImGui ID: ")+displayLabel);
 const ImVec2 p((target.Min.x+target.Max.x)/2,(target.Min.y+target.Max.y)/2);
 expectedItemId=target.Id;expectedItemClicked=false;frame(p,false);frame(p,true);frame(p,false);frame();
 if(!expectedItemClicked){std::ostringstream detail;detail<<"Simulated click did not activate '"<<displayLabel<<"' (id="<<target.Id<<", owner="<<owner<<", rect="<<target.Min.x<<","<<target.Min.y<<".."<<target.Max.x<<","<<target.Max.y<<", clip="<<target.ClipMin.x<<","<<target.ClipMin.y<<".."<<target.ClipMax.x<<","<<target.ClipMax.y<<")";for(const auto &entry:widgets)if(entry.first.compare(0,std::string(displayLabel).size(),displayLabel)==0){auto own=widgetOwners.find(entry.first);detail<<" candidate="<<entry.first<<"@"<<(own==widgetOwners.end()?"":own->second);}expectedItemId=0;check(false,detail.str().c_str());}
 expectedItemId=0;
}
bool timelineInWindow(const char *label,const char *ownerNeedle){
 auto found=timelineOwners.find(label);
 return found!=timelineOwners.end()&&found->second.find(ownerNeedle)!=std::string::npos;
}
bool widgetInWindow(const char *label,const char *ownerNeedle){
 const std::string prefix=std::string(label)+"##window:";
 for(const auto &entry:widgets){
  const bool sameLabel=entry.first==label||entry.first.compare(0,prefix.size(),prefix)==0;
  auto owner=widgetOwners.find(entry.first);
  if(sameLabel&&owner!=widgetOwners.end()&&owner->second.find(ownerNeedle)!=std::string::npos)return true;
 }
 return false;
}
std::string widgetKeyInWindow(const char *label,const char *ownerNeedle){
 const std::string prefix=std::string(label)+"##window:";
 for(const auto &entry:widgets){
  const bool sameLabel=entry.first==label||entry.first.compare(0,prefix.size(),prefix)==0;
  auto owner=widgetOwners.find(entry.first);
  if(sameLabel&&owner!=widgetOwners.end()&&owner->second.find(ownerNeedle)!=std::string::npos)return entry.first;
 }
 return {};
}
void buttonInWindow(const char *label,const char *ownerNeedle){
 std::string key;
 const std::string prefix=std::string(label)+"##window:";
 for(const auto &entry:widgets){
  const std::string &candidate=entry.first;
  if(candidate==label||candidate.compare(0,prefix.size(),prefix)==0){
   auto owner=widgetOwners.find(candidate);
   if(owner!=widgetOwners.end()&&owner->second.find(ownerNeedle)!=std::string::npos)key=candidate;
  }
 }
 if(key.empty())throw std::runtime_error(std::string("Missing UI control '")+label+"' in window '"+ownerNeedle+"'");
 buttonKey(key,label);
}
void ensureHeaderOpenInWindow(const char *header,const char *content,const char *ownerNeedle){
 if(!widgetInWindow(header,ownerNeedle))throw std::runtime_error(std::string("Missing header '")+header+"' in window '"+ownerNeedle+"'");
 scrollWidgetIntoView(header);
 if(!widgetInWindow(content,ownerNeedle))buttonInWindow(header,ownerNeedle);
 frame();
 if(!widgetInWindow(content,ownerNeedle))throw std::runtime_error(std::string("Opening header '")+header+"' did not reveal '"+content+"'");
}
std::string resourceWidgetKey(const char *label){
 const std::string prefix=std::string(label)+"##window:";
 for(const auto &entry:widgets){
  const bool sameLabel=entry.first==label||entry.first.compare(0,prefix.size(),prefix)==0;
  auto owner=widgetOwners.find(entry.first);
  if(sameLabel&&owner!=widgetOwners.end()&&owner->second.find("resource_project_browser_list")!=std::string::npos)
   return entry.first;
 }
 return {};
}
void resourceButton(const char *label){
 const std::string key=resourceWidgetKey(label);
 if(key.empty())throw std::runtime_error(std::string("Missing resource navigation item: ")+label);
 if(!scrollWidgetIntoView(key.c_str()))throw std::runtime_error(std::string("Could not scroll resource item fully into view: ")+label);
 buttonKey(key,label);
}
bool clickResourceAtVisibleRightEdge(const char *label){
 std::string key=resourceWidgetKey(label);
 if(key.empty()||!scrollWidgetIntoView(key.c_str()))return false;
 const std::string owner=widgetOwners[key];
 ImGui::SetWindowFocus(owner.c_str());frame();
 key=resourceWidgetKey(label);
 if(key.empty()||!scrollWidgetIntoView(key.c_str()))return false;
 const Rect target=widgets.at(key);
 const float visibleMinX=(std::max)(target.Min.x,target.ClipMin.x);
 const float visibleMaxX=(std::min)(target.Max.x,target.ClipMax.x);
 const float visibleMinY=(std::max)(target.Min.y,target.ClipMin.y);
 const float visibleMaxY=(std::min)(target.Max.y,target.ClipMax.y);
 const float required=ImGui::CalcTextSize(label).x+2.0f*ImGui::GetStyle().FramePadding.x;
 if(visibleMaxX-visibleMinX<required||visibleMaxY<=visibleMinY)return false;
 const ImVec2 point(visibleMaxX-2.0f,(visibleMinY+visibleMaxY)*0.5f);
 expectedItemId=target.Id;expectedItemClicked=false;
 frame(point,false);frame(point,true);frame(point,false);frame();
 const bool clicked=expectedItemClicked;
 expectedItemId=0;
 return clicked;
}
bool widgetRowsDoNotOverlap(const char *upper,const char *lower){
 auto a=widgets.find(upper),b=widgets.find(lower);
 return a!=widgets.end()&&b!=widgets.end()&&a->second.Max.y<=b->second.Min.y+1.0f;
}
bool widgetRectsDoNotOverlap(const char *first,const char *second){
 auto a=widgets.find(first),b=widgets.find(second);
 if(a==widgets.end()||b==widgets.end())return false;
 const Rect&x=a->second;const Rect&y=b->second;
 const bool separateX=x.Max.x<=y.Min.x+1.0f||y.Max.x<=x.Min.x+1.0f;
 const bool separateY=x.Max.y<=y.Min.y+1.0f||y.Max.y<=x.Min.y+1.0f;
 return separateX||separateY;
}
bool widgetTextFits(const char *label,float margin=1.0f){
 auto it=widgets.find(label);if(it==widgets.end())return false;
 const float required=ImGui::CalcTextSize(label).x+2.0f*ImGui::GetStyle().FramePadding.x;
 return it->second.Max.x-it->second.Min.x+margin>=required;
}
bool clickWidgetAtRightEdge(const char *label){
 auto found=widgets.find(label);if(found==widgets.end())return false;
 const std::string owner=widgetOwners.count(label)?widgetOwners.at(label):std::string();
 if(!owner.empty()){ImGui::SetWindowFocus(owner.c_str());frame();}
 found=widgets.find(label);if(found==widgets.end())return false;
 const Rect target=found->second;
 const float required=ImGui::CalcTextSize(label).x+2.0f*ImGui::GetStyle().FramePadding.x;
 if(target.Max.x-target.Min.x<required||target.Max.y<=target.Min.y)return false;
 const ImVec2 point(target.Max.x-2.0f,(target.Min.y+target.Max.y)*0.5f);
 expectedItemId=target.Id;expectedItemClicked=false;
 frame(point,false);frame(point,true);frame(point,false);frame();
 const bool clicked=expectedItemClicked;
 expectedItemId=0;
 return clicked;
}
void button(const char*l){buttonKey(l,l);}
void clickSpanSelection(std::uint64_t selectionId,bool ctrl=false,bool shift=false,bool right=false){
 auto found=spanSelectionBounds.find(selectionId);
 if(found==spanSelectionBounds.end())throw std::runtime_error("Missing selectable span rectangle for ID "+std::to_string(selectionId));
 ImGui::SetWindowFocus("HLAE Sequencer");frame();
 found=spanSelectionBounds.find(selectionId);
 if(found==spanSelectionBounds.end())throw std::runtime_error("Selectable span disappeared after Sequencer focus");
 const Rect target=found->second;
 const ImVec2 point((target.Min.x+target.Max.x)*0.5f,(target.Min.y+target.Max.y)*0.5f);
 if(ctrl)ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl,true);
 if(shift)ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift,true);
 if(right){frame(point,false);frame(point,false,0,false,true);frame();}
 else{frame(point,false);frame(point,true);frame(point,false);frame();}
 if(ctrl)ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl,false);
 if(shift)ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift,false);
 frame();
}

void boxSelectSpans(const std::vector<std::uint64_t> &selectionIds){
 if(selectionIds.empty())throw std::runtime_error("Box selection requires at least one span");
 ImGui::SetWindowFocus("HLAE Sequencer");frame();frame();
 auto *childWindow=findWindowByNameSuffix("demo_seq_child_wrapper");
 if(!childWindow)throw std::runtime_error("Sequencer child window missing during box-selection test");
 auto readBounds=[&](float &minX,float &minY,float &maxX,float &maxY){
  minX=minY=FLT_MAX;maxX=maxY=-FLT_MAX;
  for(const auto id:selectionIds){
   auto found=spanHitSelectionBounds.find(id);
   if(found==spanHitSelectionBounds.end())throw std::runtime_error("Missing Neo hit-test bounds for box-select span ID "+std::to_string(id));
   minX=std::min(minX,found->second.Min.x);minY=std::min(minY,found->second.Min.y);
   maxX=std::max(maxX,found->second.Max.x);maxY=std::max(maxY,found->second.Max.y);
  }
 };
 float minX,minY,maxX,maxY;readBounds(minX,minY,maxX,maxY);
 const auto initialClip=childWindow->ClipRect;
 // Prime the Sequencer child with a no-button pointer move. On the first
 // hovered frame ImGui may settle its nested timeline layout, shifting row Y
 // coordinates; do not reuse hit rectangles collected before this frame.
 float startX=maxX+8.0f,startY=minY-2.0f;
 if(startX>initialClip.Max.x-2.0f)startX=minX-8.0f;
 if(!initialClip.Contains(ImVec2(startX,startY)))
  throw std::runtime_error("Cannot prime marquee input inside the Sequencer child viewport");
 const ImVec2 start(startX,startY);
 frame(start,false);
 childWindow=findWindowByNameSuffix("demo_seq_child_wrapper");
 if(!childWindow)throw std::runtime_error("Sequencer child window disappeared after marquee hover priming");
 const auto &clip=childWindow->ClipRect;
 readBounds(minX,minY,maxX,maxY);
 // The pointer is already at start in the settled layout. Enclose the freshly
 // measured hit rectangles, not the previous frame's draw-list geometry.
 float finishX=minX-2.0f,finishY=maxY+2.0f;
 if(start.x<maxX+1.0f||start.y>minY-1.0f){
  throw std::runtime_error("Marquee priming point is no longer outside the settled span bounds");
 }
 if(!clip.Contains(start)||!clip.Contains(ImVec2(finishX,finishY))){
  std::ostringstream detail;
  detail<<"Settled marquee endpoints must remain inside the Sequencer child viewport; childClip=("
    <<clip.Min.x<<","<<clip.Min.y<<".."<<clip.Max.x<<","<<clip.Max.y<<") start=("
    <<start.x<<","<<start.y<<") finish=("<<finishX<<","<<finishY<<") spans=("
    <<minX<<","<<minY<<".."<<maxX<<","<<maxY<<")";
  throw std::runtime_error(detail.str());
 }
 const ImVec2 finish(finishX,finishY);
 std::cerr << "[MARQUEE PRIMED] start=" << start.x << "," << start.y << " finish=" << finish.x << "," << finish.y << " clip=" << clip.Min.x << "," << clip.Min.y << ".." << clip.Max.x << "," << clip.Max.y << "\\n";
 for(const auto id:selectionIds){const auto &r=spanHitSelectionBounds.at(id);std::cerr << "[MARQUEE PRIMED BOUNDS] id=" << id << " rect=" << r.Min.x << "," << r.Min.y << ".." << r.Max.x << "," << r.Max.y << "\\n";}
 frame(start,true);
 if(!ImGui::TestNeoIsSelecting())
  throw std::runtime_error("Pressing inside the Sequencer child viewport did not start marquee selection");
 frame(finish,true);
 for(const auto &trace:neoMarqueeTrace)std::cerr << "[MARQUEE FRAME TRACE] id=" << trace.Id << " span=" << trace.SpanMin.x << "," << trace.SpanMin.y << ".." << trace.SpanMax.x << "," << trace.SpanMax.y << " box=" << trace.MarqueeMin.x << "," << trace.MarqueeMin.y << ".." << trace.MarqueeMax.x << "," << trace.MarqueeMax.y << " overlaps=" << trace.Overlaps << " ctrl=" << trace.Ctrl << " shift=" << trace.Shift << " selectedAfter=" << trace.SelectedAfter << " count=" << trace.SelectionCount << "\\n";
 for(const auto id:selectionIds){auto it=spanHitSelectionBounds.find(id);std::cerr << "[MARQUEE FRAME BOUNDS] id=" << id << " selected=" << ImGui::TestIsNeoTimelineSpanSelected(id);if(it!=spanHitSelectionBounds.end())std::cerr << " rect=" << it->second.Min.x << "," << it->second.Min.y << ".." << it->second.Max.x << "," << it->second.Max.y;std::cerr << "\\n";}
 if(!ImGui::TestNeoIsSelecting())
  throw std::runtime_error("Moving inside the Sequencer child viewport prematurely ended marquee selection");
 frame(finish,false);frame();
}
void groupDisclosure(const char*l,bool&open){
  auto found=widgets.find(l);
  if(found==widgets.end())throw std::runtime_error(std::string("Missing Neo Sequencer disclosure: ")+l);
  const std::string owner=widgetOwners.count(l)?widgetOwners.at(l):std::string();
  if(!owner.empty()){ImGui::SetWindowFocus(owner.c_str());frame();}
  found=widgets.find(l);
  if(found==widgets.end())throw std::runtime_error(std::string("Missing Neo Sequencer disclosure after focus: ")+l);
  const Rect target=found->second;
  const ImVec2 p((target.Min.x+target.Max.x)/2,(target.Min.y+target.Max.y)/2);
  const bool before=open;
  frame(p,false);frame(p,true);frame(p,false);frame();
  if(open==before){
   std::ostringstream detail;
   detail<<"Neo Sequencer disclosure click did not toggle '"<<l<<"'; openBefore="<<before
         <<" openAfter="<<open<<"; mouse=("<<p.x<<","<<p.y<<")"
         <<"; rect=("<<target.Min.x<<","<<target.Min.y<<".."<<target.Max.x<<","<<target.Max.y<<")";
   throw std::runtime_error(detail.str());
  }
 }

Tf2FixClientClass *povClasses=nullptr;
Tf2FixClientClass *PovGetClasses(void*){return povClasses;}
float repairReceived=0;void RepairOriginal(const Tf2FixProxyData*d,void*,void*out){repairReceived=d->Value.Float;if(out)*static_cast<float*>(out)=repairReceived;}
int povProxyCalls=0,povObserved=-1;const Tf2FixProxyData*povSeenData=nullptr;void*povSeenObject=nullptr,*povSeenOut=nullptr;
void PovOriginal(const Tf2FixProxyData*d,void*object,void*out){++povProxyCalls;povObserved=d?d->Value.Int:-1;povSeenData=d;povSeenObject=object;povSeenOut=out;}
int main(){try{ImGui::CreateContext();auto&io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize=ImVec2(1600,1000);unsigned char*pixels;int w,h;io.Fonts->AddFontDefault();io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
 using namespace AfxHookSource::CameraOverlay;auto &sequencerState=GetSequencerTimeline();g_Autosave=false;
 {
  // Cache-backed client/demo time conversion shares the SceneCache mutation lock.
  {
   std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
   g_SceneCache.Clear();
   advancedfx::SceneCache::Frame first,second;
   first.DemoTime=1.0;first.ClientTime=10.0;
   second.DemoTime=2.0;second.ClientTime=12.0;
   check(g_SceneCache.Append(first)&&g_SceneCache.Append(second),"Cinematic clock fixture creates ordered cached time samples");
  }
  double mapped=0;
  check(CinematicClock(11.0,true,mapped)&&std::abs(mapped-1.5)<1e-9,"Cached client-to-demo clock mapping interpolates between recorded samples");
  check(CinematicClock(1.5,false,mapped)&&std::abs(mapped-11.0)<1e-9,"Cached demo-to-client clock mapping interpolates in the reverse direction");
  check(CinematicClock(10.0,true,mapped)&&std::abs(mapped-1.0)<1e-9,"Cached clock mapping preserves exact sample boundaries");
  check(CinematicClock(9.0,true,mapped)&&std::abs(mapped-0.0)<1e-9,"Cached clock mapping extrapolates from the nearest sample before coverage");
  check(CinematicClock(3.0,false,mapped)&&std::abs(mapped-13.0)<1e-9,"Cached clock mapping extrapolates from the nearest sample after coverage");
  {
   std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
   g_ScenePreview=true;
   g_SceneCursor=1.5;
  }
  const auto sceneSnapshot=GetSceneCacheTimelineSnapshot();
  check(sceneSnapshot.Preview&&sceneSnapshot.HasFrames&&std::abs(sceneSnapshot.Cursor-1.5)<1e-9&&
        std::abs(sceneSnapshot.FirstClientTime-10.0)<1e-9&&std::abs(sceneSnapshot.LastClientTime-12.0)<1e-9,
        "Scene Cache UI snapshot captures preview cursor and clock bounds under one lock");
  {
   std::lock_guard<std::recursive_mutex> lock(g_SceneMutex);
   g_ScenePreview=false;
   g_SceneCursor=0;
   g_SceneCache.Clear();
  }
 }
 {
 using namespace CursorInputTest;
 auto&io=ImGui::GetIO();const bool originalDraw=io.MouseDrawCursor;
 UpdateGraphInputOwnership();check(m_GraphInputOwned&&!io.MouseDrawCursor&&Hardware==LoadCursor(nullptr,IDC_ARROW),"Overlay uses the native cursor without drawing a second software cursor");
 auto os=OsCalls,sets=CursorSets,queries=CursorInputTest::g_Hook_VClient_RenderView.Queries;bool virtualCorrect=true;
 auto arrow=reinterpret_cast<HCURSOR>(3),ibeam=reinterpret_cast<HCURSOR>(4);
 for(int i=0;i<2000;++i){HCURSOR previous=nullptr,current=nullptr;POINT point;int count;
  virtualCorrect&=OnSetCursor(i%2?ibeam:arrow,previous)&&OnGetCursor(current)&&current==(i%2?ibeam:arrow);
  virtualCorrect&=OnSetCursorPos(i,i+1)&&OnGetCursorPos(&point)&&point.x==i&&point.y==i+1;
  virtualCorrect&=OnShowCursor(true,count)&&OnShowCursor(false,count);
 }
 check(virtualCorrect&&OsCalls==os&&CursorInputTest::g_Hook_VClient_RenderView.Queries==queries,"Busy cursor hooks preserve game state without OS calls or re-entering Source");
 for(int i=0;i<2000;++i)virtualCorrect&=CursorMessage(WM_SETCURSOR,HTCLIENT);
 check(virtualCorrect&&CursorSets==sets+2000&&Hardware==LoadCursor(nullptr,IDC_ARROW)&&CursorInputTest::g_Hook_VClient_RenderView.Queries==queries,"WM_SETCURSOR keeps the native overlay cursor without querying Source");
 double fieldValue=1;ImVec2 target;for(int frame=0;frame<3;++frame){io.DeltaTime=1.f/60;if(frame)io.MousePos=target;ImGui::NewFrame();ImGui::SetNextWindowPos({20,20});ImGui::Begin("Cursor hover test");ImGui::InputDouble("Value",&fieldValue);target=ImGui::GetItemRectMin()+ImVec2(25,8);if(frame==2)check(ImGui::GetMouseCursor()==ImGuiMouseCursor_TextInput,"Text fields still request the I-beam shape for the native cursor backend");ImGui::End();ImGui::Render();}
 check(CursorSets==sets+2000,"Rendering numeric inputs does not issue additional native cursor calls");
 CursorInputTest::g_Hook_VClient_RenderView.Menu=true;UpdateGraphInputOwnership();check(m_GraphInputOwned&&!io.MouseDrawCursor&&Hardware==LoadCursor(nullptr,IDC_ARROW)&&NativeCaptured,"Overlay retains cursor and input ownership above Source menus");
 CameraOverlay::Open=false;UpdateGraphInputOwnership();check(!m_GraphInputOwned&&io.MouseDrawCursor==originalDraw&&Hardware==ibeam&&Display==-1,"Closing above a Source menu restores its latest cursor and display count");HCURSOR ignored=nullptr;check(!OnSetCursor(arrow,ignored)&&!OnGetCursor(ignored),"Game cursor APIs pass through after close");CameraOverlay::Open=true;
 CursorInputTest::g_Hook_VClient_RenderView.Menu=false;UpdateGraphInputOwnership();CameraOverlay::Look=true;UpdateGraphInputOwnership();check(!m_GraphInputOwned&&!io.MouseDrawCursor,"Freecam mouse-look disables the software cursor");
 CameraOverlay::Look=false;UpdateGraphInputOwnership();g_OverlayWindowFocused=false;UpdateGraphInputOwnership();check(!m_GraphInputOwned&&!io.MouseDrawCursor,"Losing focus releases cursor ownership");
 CameraOverlay::Open=false;Supported=false;check(!OnGetCursor(ignored),"Cursor hooks pass through outside supported overlay ownership");io.MousePos={-100,-100};
 }

 g_GizmoDrag.HasModel=g_GizmoDrag.WasUsing=true;g_GizmoDrag.KeyTime=10;FinishEdit();check(!g_GizmoDrag.HasModel&&!g_GizmoDrag.WasUsing,"Ending an edit clears pending gizmo state even when its key is hidden");



 { // Scene visibility reads byte-sized life state and inherited property offsets without repair hooks.
 struct VisibilityPlayer {unsigned char Padding[8]{};unsigned char Life=0,Pad[3]{};int Effects=0,Team=2;std::uint32_t MoveParent=0xffffffff;int CollisionGroup=0;} player;
 Tf2FixRecvProp fields[5]{};fields[4].Name="m_CollisionGroup";fields[4].Type=0;fields[4].Offset=16;fields[3].Name="moveparent";fields[3].Type=0;fields[3].Offset=12;fields[0].Name="m_lifeState";fields[0].Type=0;fields[0].Offset=0;fields[1].Name="m_fEffects";fields[1].Type=0;fields[1].Offset=4;fields[2].Name="m_iTeamNum";fields[2].Type=0;fields[2].Offset=8;
 Tf2FixRecvTable base{};base.Name="DT_BasePlayer";base.Props=fields;base.Count=5;Tf2FixRecvProp inherited{};inherited.Name="baseclass";inherited.Type=6;inherited.Offset=8;inherited.Table=&base;Tf2FixRecvTable derived{};derived.Name="DT_TFPlayer";derived.Count=1;derived.Props=&inherited;Tf2FixClientClass schema{};schema.Table=&derived;
 for(int group:{1,2,3}){player.CollisionGroup=group;check(Mirv_Tf2_SceneDebris(&player,&schema),"All standard debris groups are recognized independently of model names");}player.CollisionGroup=13;check(!Mirv_Tf2_SceneDebris(&player,&schema),"Live projectile collision groups remain separate from gib debris");player.CollisionGroup=0; std::uint32_t observedParent=123;MirvFix_InitializeTf2Client(nullptr);check(Mirv_Tf2_SceneMoveParent(&player,&schema,observedParent)&&observedParent==0xffffffff,"Detached gear exposes an invalid render-parent handle");player.MoveParent=(6<<12)|2050;check(Mirv_Tf2_SceneMoveParent(&player,&schema,observedParent)&&observedParent==player.MoveParent,"Attachment discovery preserves parent slot and serial");check(!Mirv_Tf2_SceneMoveParent(&player,nullptr,observedParent),"Missing parent metadata uses the ownership fallback");
 MirvFix_InitializeTf2Client(nullptr);check(Mirv_Tf2_ScenePlayerVisible(&player,&schema),"Alive player passes read-only cache visibility");player.Pad[0]=255;check(Mirv_Tf2_ScenePlayerVisible(&player,&schema),"Life state is read as a byte without adjacent storage");
 for(unsigned char life:{1,2,3}){player.Life=life;check(!Mirv_Tf2_ScenePlayerVisible(&player,&schema),"Dead/dying player cannot leave a cached body");}player.Life=0;player.Effects=0x20;check(!Mirv_Tf2_SceneEntityVisible(&player,&schema),"Hidden detached gear is excluded independently of gameplay ownership");check(!Mirv_Tf2_ScenePlayerVisible(&player,&schema),"EF_NODRAW hides a cached player even if ShouldDraw returns true");player.Effects=0x8;check(Mirv_Tf2_ScenePlayerVisible(&player,&schema),"Unrelated effects do not hide players");player.Team=1;check(!Mirv_Tf2_ScenePlayerVisible(&player,&schema),"Spectator body is omitted");player.Team=3;check(Mirv_Tf2_ScenePlayerVisible(&player,&schema),"Respawn restores capture visibility");
 check(Mirv_Tf2_ScenePlayerVisible(&player,nullptr),"Missing schema retains native render visibility fallback");MirvFix_InitializeTf2Client(nullptr);fields[0].Offset=70000;fields[1].Offset=-1;fields[2].Offset=70000;player.Life=2;check(Mirv_Tf2_ScenePlayerVisible(&player,&schema),"Invalid offsets are never dereferenced");MirvFix_InitializeTf2Client(nullptr);inherited.Table=&derived;check(Mirv_Tf2_ScenePlayerVisible(&player,&schema),"Cyclic base-table metadata is bounded");MirvFix_InitializeTf2Client(nullptr);
 }

 { // Real receive-table discovery, proxy controller and command body; fake OS detour transaction only.
 bool wasHltv=engine.Hltv;engine.Hltv=false;void*vf[9]{};vf[8]=(void*)PovGetClasses;void**iface=vf;
 Tf2FixRecvProp property{};property.Name="m_iObserverMode";property.Type=0;property.Proxy=PovOriginal;
 Tf2FixRecvTable base{};base.Name="DT_BasePlayer";base.Props=&property;base.Count=1;
 Tf2FixRecvProp inherited{};inherited.Name="baseclass";inherited.Type=6;inherited.Table=&base;
 Tf2FixRecvTable playerTable{};playerTable.Name="DT_TFPlayer";playerTable.Props=&inherited;playerTable.Count=1;
 Tf2FixClientClass playerClass{};playerClass.Table=&playerTable;povClasses=&playerClass;
 MirvFix_InitializeTf2Client(nullptr);check(!MirvFix_SetPovDeathcam(true),"POV fix rejects a missing client interface");
 MirvFix_InitializeTf2Client(&iface);povHookError=5;check(!MirvFix_SetPovDeathcam(true)&&!MirvFix_GetPovDeathcam()&&!g_Tf2ObserverProxy,"Failed hook installation does not enable POV suppression");povHookError=0;
 callFix({"mirv_fix","povDeathcam","1"});check(MirvFix_GetPovDeathcam()&&povHookCommits==1,"POV command resolves inherited receive table and installs once");
 Tf2FixProxyData data{};data.Prop=&property;data.Value.Type=0;data.ObjectId=engine.Local;data.Value.Int=2;int object=7,out=9;
 Tf2FixObserverMode(&data,&object,&out);check(povObserved==7&&data.Value.Int==2&&povProxyCalls==1&&povSeenObject==&object&&povSeenOut==&out,"Local POV freeze mode becomes roaming without changing incoming data or forwarded objects");
 data.Value.Int=1;Tf2FixObserverMode(&data,&object,&out);check(povObserved==7&&g_Tf2DeathcamBlocked==2,"Recorder death camera is suppressed before freeze camera");
 for(int mode:{0,3,4,5,6,7}){data.Value.Int=mode;Tf2FixObserverMode(&data,&object,&out);check(povObserved==mode&&povSeenData==&data,"Ordinary observer modes forward original data");}
 data.Value.Int=2;data.ObjectId=engine.Local+1;Tf2FixObserverMode(&data,&object,&out);check(povObserved==2,"Remote players keep original observer modes");data.ObjectId=engine.Local;
 engine.Hltv=true;Tf2FixObserverMode(&data,&object,&out);check(povObserved==2,"STV playback bypasses POV suppression");engine.Hltv=false;
 engine.Playing=false;Tf2FixObserverMode(&data,&object,&out);check(povObserved==2,"Live play bypasses POV suppression");engine.Playing=true;
 g_SourceSdkVer=0;Tf2FixObserverMode(&data,&object,&out);check(povObserved==2,"Another Source game bypasses POV suppression");g_SourceSdkVer=SourceSdkVer_TF2;
 g_SourceSdkVer=SourceSdkVer_TF2Classified;Tf2FixObserverMode(&data,&object,&out);check(povObserved==7,"TF2C uses its verified roaming mode for the local POV recorder");
 check(MirvFix_SetPovDeathcam(true),"TF2C accepts the VClient017 observer proxy control");g_SourceSdkVer=SourceSdkVer_TF2;
 check(MirvFix_SetPovDeathcam(true)&&povHookCommits==1,"Repeated enable does not stack hooks");
 callFix({"mirv_fix","povDeathcam","0"});Tf2FixObserverMode(&data,&object,&out);check(!MirvFix_GetPovDeathcam()&&povObserved==2,"Disabled POV hook forwards original freeze mode");
 callFix({"mirv_fix","povDeathcam","2"});check(!MirvFix_GetPovDeathcam(),"Invalid POV command does not enable suppression");
 engine.Hltv=wasHltv;MirvFix_InitializeTf2Client(nullptr);
 }
 check(MirvFix_PlayerInterpolationAvailable(),"TF2 interpolation reports available engine variables");const float originalInterpolation=fakeCvar.Vars["cl_interp"].Value;
 callFix({"mirv_fix","playerInterpolation","0.1"});check(std::abs(MirvFix_GetPlayerInterpolation()-.1)<1e-6&&fakeCvar.Vars["cl_interp_ratio"].Value==2,"One command enables native movement interpolation");
 callFix({"mirv_fix","playerInterpolation","nan"});check(std::abs(MirvFix_GetPlayerInterpolation()-.1)<1e-6,"Invalid interpolation command retains active settings");
 callFix({"mirv_fix","playerInterpolation","0.2"});callFix({"mirv_fix","playerInterpolation","default"});check(fakeCvar.Vars["cl_interp"].Value==originalInterpolation&&fakeCvar.Vars["cl_interp_ratio"].Value==1,"Changing the repair window retains the original restore values");
 fakeCvar.Vars["cl_interp"].Maximum=.05;check(!MirvFix_SetPlayerInterpolation(.2)&&fakeCvar.Vars["cl_interp"].Value==originalInterpolation,"Engine-clamped interpolation rejects and rolls back atomically");fakeCvar.Vars["cl_interp"].Maximum=-1;
 check(MirvFix_SetPlayerInterpolation(.1),"Interpolation enables before lifecycle check");engine.Playing=false;MirvFix_Update();check(MirvFix_GetPlayerInterpolation()<0&&fakeCvar.Vars["cl_interp"].Value==originalInterpolation,"Ending a demo restores native interpolation settings");engine.Playing=true;
 MirvFix_SetPlayerInterpolation(.1);fakeCvar.Vars["cl_interp"].Value=.04f;MirvFix_Update();check(MirvFix_GetPlayerInterpolation()<0&&fakeCvar.Vars["cl_interp"].Value==.04f&&fakeCvar.Vars["cl_interp_ratio"].Value==1,"Manual cvar edits are preserved when releasing interpolation ownership");fakeCvar.Vars["cl_interp"].Value=originalInterpolation;

 check(MirvFix_SetPlayerInterpolation(.1),"Enable movement control before a backward-seek reload");
 engine.Loading=true;engine.Playing=false;MirvFix_Update();
 check(MirvFix_GetPlayerInterpolation()>=0&&fakeCvar.Vars["cl_interp"].Value==.1f,"Loading gap preserves interpolation ownership and cvars");
 check(!MirvFix_PlayerInterpolationAvailable()&&!MirvFix_SetPlayerInterpolation(.2),"Loading rejects new edits without discarding active control");
 fixMessages.clear();callFix({"mirv_fix","playerInterpolation","status"});
 check(fixMessages.find("waiting for reload")!=std::string::npos&&fixMessages.find("native settings: match")!=std::string::npos,"Status distinguishes reload from demo ending and verifies native values");
 engine.Loading=false;engine.Playing=true;MirvFix_Update();check(MirvFix_GetPlayerInterpolation()>=0,"Control survives completed reload");
 engine.Loading=true;engine.Playing=false;check(MirvFix_SetPlayerInterpolation(-1)&&MirvFix_GetPlayerInterpolation()<0,"Explicit default remains available during reload");engine.Loading=false;engine.Playing=true;
 MirvFix_SetPlayerInterpolation(.1);fakeCvar.Vars["cl_interp"].Value=.04f;
 check(MirvFix_SetPlayerInterpolation(.2)&&MirvFix_SetPlayerInterpolation(-1)&&fakeCvar.Vars["cl_interp"].Value==.04f,"An immediate edit preserves intervening manual values for restoration");fakeCvar.Vars["cl_interp"].Value=originalInterpolation;
 MirvFix_SetPlayerInterpolation(.1);fakeCvar.Vars["cl_interp"].Writable=false;
 check(!MirvFix_SetPlayerInterpolation(-1)&&MirvFix_GetPlayerInterpolation()>=0,"Rejected restoration retains ownership for retry");
 fakeCvar.Vars["cl_interp"].Writable=true;check(MirvFix_SetPlayerInterpolation(-1)&&fakeCvar.Vars["cl_interp"].Value==originalInterpolation,"Restoration succeeds once the engine accepts it");
 engine.Hltv=false;MirvFix_SetPlayerInterpolation(.1);fixMessages.clear();callFix({"mirv_fix","playerInterpolation","status"});
 check(fixMessages.find("POV/other demo")!=std::string::npos&&fixMessages.find("Native cl_interpolate=1")!=std::string::npos,"POV status reports native settings without claiming measured delay");
 engine.Hltv=true;fixMessages.clear();callFix({"mirv_fix","playerInterpolation","status"});check(fixMessages.find("STV/HLTV")!=std::string::npos,"STV context is distinct in diagnostics");MirvFix_SetPlayerInterpolation(-1);
 SOURCESDK::CSS::g_pCVar=nullptr;SOURCESDK::L4D2::g_pCVar=&fakeCvar;check(MirvFix_SetPlayerInterpolation(.1),"TF2's alternate registered cvar interface is supported");MirvFix_SetPlayerInterpolation(-1);SOURCESDK::L4D2::g_pCVar=nullptr;SOURCESDK::CSS::g_pCVar=&fakeCvar;
 g_SourceSdkVer=0;check(!MirvFix_SetPlayerInterpolation(.1),"Interpolation repair does not affect another game");g_SourceSdkVer=SourceSdkVer_TF2;
 double demoTime=-1;engine.HaveInfo=false;check(!ActualGetCurrentDemoTime(demoTime)&&demoTime==-1,"Demo time rejects absent demo information without dereferencing it");engine.HaveInfo=true;g_Hook_VClient_RenderView.GlobalsAvailable=false;check(!ActualGetCurrentDemoTime(demoTime),"Demo time rejects absent globals");g_Hook_VClient_RenderView.GlobalsAvailable=true;check(ActualGetCurrentDemoTime(demoTime),"Demo time works with valid engine services");
 auto&closedPath=g_Hook_VClient_RenderView.m_CamPath;BeginEdit();closedPath.Add(1,CamPathValue(0,0,0,0,0,0,90));FinishEdit();check(CampathPreview_Enter(),"Native preview enters with overlay closed");controlHeld=true;check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,'Z',0),"Preview owns undo chord");check(closedPath.GetSize()==0,"History records first console edit before overlay opens");MirvCampathPreview_Update();check(g_CampathPreviewActive,"Preview stays active on empty path so the first capture can be redone");check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,'Z',1LL<<30)&&closedPath.GetSize()==0,"Held undo does not repeat");controlHeld=false;check(MirvCampathPreview_KeyEvent(WM_KEYUP,'Z',0),"Undo consumes matching release after Ctrl is released");controlHeld=shiftHeld=true;check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,'Z',0),"Preview owns redo chord");check(closedPath.GetSize()==1,"Closed-overlay edit redoes");controlHeld=shiftHeld=false;MirvCampathPreview_KeyEvent(WM_KEYUP,'Z',0);CampathPreview_Exit();check(!MirvCampathPreview_KeyEvent(WM_KEYDOWN,'Z',0),"Z passes through outside preview");closedPath.Clear();UpdateHistory();
 BeginEdit();closedPath.PositionInterpMethod_set(CamPath::DI_CUSTOM);closedPath.RotationInterpMethod_set(CamPath::QI_CUSTOM);closedPath.FovInterpMethod_set(CamPath::DI_CUSTOM);closedPath.Add(1,CamPathValue(0,0,0,0,0,0,90));closedPath.Add(3,CamPathValue(20,0,0,0,20,0,90));FinishEdit();
 check(CampathPreview_Enter(),"Enter native preview for Ctrl+E insertion");MirvCampathPreview_SetTime(2);controlHeld=true;
 check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,'E',0),"Native preview owns Ctrl+E");check(closedPath.GetSize()==3&&closedPath.CaptureState().Keys.count(2),"Ctrl+E inserts at the preview cursor rather than capturing demo time");check(std::abs(closedPath.CaptureState().Keys.at(2).X-10)<1e-6,"Ctrl+E uses the interpolated path pose");
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,'E',1LL<<30);check(closedPath.GetSize()==3,"Held Ctrl+E does not repeat insertion");controlHeld=false;check(MirvCampathPreview_KeyEvent(WM_KEYUP,'E',0),"Ctrl+E consumes its release after Ctrl is released");HistoryUndo(false);check(closedPath.GetSize()==2,"Ctrl+E insertion is one undoable edit");CampathPreview_Exit();closedPath.Clear();UpdateHistory();
 advancedfx::CameraInfo hudCamera;hudCamera.Id=2;hudCamera.Name="Hero";testCameras.push_back(hudCamera);
 closedPath.Add(0,CamPathValue(0,0,0,0,0,0,90));closedPath.Add(2,CamPathValue(2,0,0,0,20,0,90));check(CampathPreview_Enter(),"Enter keyframe preview for HUD labels");altHeld=true;check(!MirvCampathPreview_KeyEvent(WM_SYSKEYDOWN,VK_TAB,0)&&!testRigPreview,"Alt-Tab does not switch preview navigation");altHeld=false;check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_TAB,0)&&testRigPreview&&testRigNavigation&&!g_CampathPreviewActive,"Tab switches Keys to Cameras with overlay closed");MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_TAB,1LL<<30);check(testRigPreview,"Held Tab does not toggle repeatedly");check(MirvCampathPreview_KeyEvent(WM_KEYUP,VK_TAB,0),"Tab owns its matching release");MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_TAB,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_TAB,0);check(!testRigPreview&&!testRigNavigation&&g_CampathPreviewActive,"Tab switches Cameras back to Keys");MirvCampathPreview_SetTime(1);frame();check(previewHudText.find("Keys")!=std::string::npos&&previewHudText.find("#0 -> #1")!=std::string::npos,"HUD identifies the keyframe interval being viewed");CampathPreview_Exit();closedPath.Clear();UpdateHistory();
 // HUD is independent of the main overlay and cannot capture mouse/keyboard input.
 testRigPreview=true;testRigNavigation=true;SetPreviewHud(true);frame();
 auto*hud=ImGui::FindWindowByName("##camera_preview_hud");check(hud&&hud->Active&&PreviewHudVisible(),"Camera preview HUD draws with overlay closed");
 check((hud->Flags&ImGuiWindowFlags_NoInputs)==ImGuiWindowFlags_NoInputs&&hud->Size.y<60,"Preview HUD is compact and noninteractive");
 check(previewHudText.find("Cameras | 2: Hero")!=std::string::npos,"HUD identifies camera ID, name and navigation mode");testRecording=true;frame();check(!PreviewHudVisible(),"Preview HUD stays out of recorded output");testRecording=false;frame();ResetPreviewHudFrame();check(!PreviewHudVisible(),"Skipping an overlay frame clears HUD visibility");frame();
 SetPreviewHud(false);frame();check(!PreviewHudVisible(),"HUD can be disabled without ending preview");
 SetPreviewHud(true);testRigPreview=false;testRigNavigation=false;frame();check(!PreviewHudVisible(),"HUD disappears when preview ends");
 // Generic preview chooses a sequence and its wall-clock navigation does not seek the frozen demo.
 testSequence=true;testCameraClips.push_back({});const double frozenDemoTime=g_MirvTime.Time;const auto commandsBeforeSequence=commands.size();check(MirvCampathPreview_SetActive(true)&&testSequencePreview,"Generic preview automatically selects the enabled sequence");check(MirvCampathPreview_SetTime(12)&&testSequenceTime==12,"Existing preview cursor can scrub a sequence");g_MirvTime.PreviewFrame=1;MirvCampathPreview_Update();MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RIGHT,0);for(int i=0;i<5;++i){++g_MirvTime.PreviewFrame;MirvCampathPreview_Update();}check(testSequenceTime>12&&g_MirvTime.Time==frozenDemoTime&&commands.size()==commandsBeforeSequence,"Sequence arrows advance while demo time is frozen without seeking it");MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RIGHT,0);const double releasedCursor=testSequenceTime;++g_MirvTime.PreviewFrame;MirvCampathPreview_Update();check(testSequenceTime==releasedCursor,"Sequence arrow release stops travel");frame();check(previewHudText.find("Sequence")!=std::string::npos,"HUD identifies sequence preview");MirvCampathPreview_SetActive(false);testSequence=false;testCameraClips.clear();g_MirvTime.PreviewFrame=-1;testCameras.clear();SetOpen(true);g_Docking=false;frame();frame();check(widgets.count("Add point"),"Campath is the default tab");check(ImGui::FindWindowByName("HLAE Inspector")&&ImGui::FindWindowByName("HLAE Inspector")->WasActive,"Persistent Inspector opens with the editor workspace");
  // Exercise every top-level workspace from Demos; an unmatched EndTabItem
  // used to leave Playback Tools and Capture unreachable until Editor was selected.
  button("Demo Library");check(widgets.count("Add demo folder..."),"Demo Library opens directly without a redundant Library subtab");
  button("Events");check(widgets.count("Automatically index opened demos"),"Current-demo event browsing is available in HLAE Inspector");
  button("Playback Tools");check(widgets.count("Detach")&&widgets.count("Capture relative framing"),"Playback Tools remains reachable beside Demo Library");
  button("Demo Library");button("Capture");check(widgets.count("Start Recording")&&widgets.count("Stop"),"Capture remains reachable beside Demo Library");
  button("Demo Library");button("Editor");check(widgets.count("Add point"),"Editor remains reachable after workspace switching");
  // Force a long shared help tooltip and verify that it stays within the viewport.
  {
    const auto previousExtraUi = extraUi;
    std::string longTooltipText;
    for (int i = 0; i < 64; ++i) longTooltipText += "This long help message must wrap inside the visible desktop work area. ";
    extraUi = [&]() { AfxHookSource::CameraOverlay::DrawOverlayTooltip(longTooltipText.c_str()); };
    frame(ImVec2(20.0f, 20.0f));
    ImGuiWindow *tooltipWindow = nullptr;
    for (ImGuiWindow *window : GImGui->Windows)
      if (window && window->Active && (window->Flags & ImGuiWindowFlags_Tooltip))
        tooltipWindow = window;
    const ImGuiViewport *tooltipViewport = ImGui::GetMainViewport();
    const float tooltipWorkWidth = tooltipViewport ? tooltipViewport->WorkSize.x : ImGui::GetIO().DisplaySize.x;
    const float tooltipLimit = (std::max)(1.0f, (std::min)(640.0f,
      tooltipWorkWidth - 2.0f * ImGui::GetStyle().DisplaySafeAreaPadding.x));
    check(tooltipWindow && tooltipWindow->Size.x <= tooltipLimit + 1.0f,
      "Long help tooltips wrap without extending beyond the viewport width");
    extraUi = previousExtraUi;
    frame();
  }resourceButton("Cameras");check(g_OverlayPaths.editorWorkspaceTab==1&&g_OverlayPaths.editorInspectorContext==1,"Cameras resource selects the Camera Inspector context");
 auto *cameraManagerWindow=ImGui::FindWindowByName("HLAE Studio");check(cameraManagerWindow!=nullptr,"Camera manager shares the Studio window");
 const ImVec2 originalCameraManagerSize=cameraManagerWindow?cameraManagerWindow->Size:ImVec2(1120,740);
 ImGui::SetWindowSize("HLAE Studio",ImVec2(680,580),ImGuiCond_Always);frame();frame();
 check(widgets.count("Add camera")&&widgets.count("Select all cameras")&&widgets.count("Deselect cameras"),"Compact Cameras page retains its add and selection actions");
 check(widgetFitsClip("Add camera")&&widgetFitsClip("Select all cameras")&&widgetFitsClip("Deselect cameras"),"Compact Cameras page keeps list actions inside the Studio content bounds");
 ImGui::SetWindowSize("HLAE Studio",originalCameraManagerSize,ImGuiCond_Always);frame();frame();
 button("Camera");check(widgets.count("Camera pose")&&widgets.count("Attachment")&&widgets.count("Motion")&&widgets.count("Aiming"),"Shared Inspector keeps Camera categories visible without a selected camera");button("Collision");frame();check(g_OverlayPaths.cameraInspectorTab==5&&widgets.count("Minimum subject distance (units)")&&widgets.count("Attached near-plane depth (0 disables)"),"Camera collision inspector can be selected without a camera");button("Draw collision diagnostics");check(MirvCameraCollisionGet().Debug,"Collision diagnostic UI uses the shared settings backend");button("Collision");check(!widgets.count("Camera modifiers"),"Camera management no longer hosts the modifier library");
 resourceButton("Effects");check(g_OverlayPaths.editorWorkspaceTab==2&&g_OverlayPaths.editorInspectorContext==5,"Effects resource selects the Effect Inspector context");
check(widgetFitsClip("Create modifier from preset")&&widgetFitsClip("New modifier")&&widgetFitsClip("Duplicate modifier")&&widgetTextFits("Create modifier from preset")&&widgetTextFits("New modifier")&&widgetTextFits("Duplicate modifier"),"Effects resource buttons retain their full captions within the Editor pane");button("New modifier");frame();
check(testModifiers.size()==1,"Creating a reusable effect adds one shared definition");
check(g_OverlayPaths.editorInspectorContext==5,"Creating a reusable effect selects the Effect Inspector context");
check(g_ShowEditorInspector,"Selecting a reusable effect reopens a hidden Inspector");
check(widgets.count("Modifier type"),"The selected Effect Inspector renders its live modifier editor");
check(!widgets.count("Apply shared modifier"),"Shared effect editing no longer requires a separate Apply action");button("Delete modifier");frame();check(testModifiers.empty()&&!widgets.count("Modifier type"),"Delete removes the library record, not just its editor");button("New modifier");frame();check(testModifiers.size()==1,"A deleted modifier can be recreated");
auto chooseCameraEffectType=[&](int item){button("Modifier type");auto *popup=findActiveComboPopup();check(popup&&popup->Active,"Camera effect type chooser opens");ImVec2 p(popup->DC.CursorStartPos.x+50,popup->DC.CursorStartPos.y+item*ImGui::GetTextLineHeightWithSpacing()+ImGui::GetTextLineHeight()/2);frame(p);frame(p,true);frame(p,false);frame();};
chooseCameraEffectType(1);check(testModifiers.front().Name=="Oscillation","Changing effect type updates an automatic modifier name without Apply");
chooseCameraEffectType(0);check(testModifiers.front().Name=="Shake","Automatic names follow type changes in either direction");
auto customNamedEffect=testModifiers.front();customNamedEffect.Name="Handheld A";MirvCam_SetModifier(customNamedEffect);frame();chooseCameraEffectType(1);check(testModifiers.front().Name=="Handheld A","Changing type preserves a custom effect name");chooseCameraEffectType(0);customNamedEffect.Name="Shake";MirvCam_SetModifier(customNamedEffect);frame();
button("Create modifier from preset");frame();check(testModifiers.size()==2&&testModifiers.back().Name=="Handheld","Camera presets create shared modifier definitions");CamPath::Modifier nativeHandheld;check(CamPath::MakeModifierPreset("handheld",0,1,nativeHandheld)&&testModifiers.back().Settings==nativeHandheld,"Camera handheld preset reuses the existing campath preset factory");check(widgets.count("Phase (cycles)")&&widgets.count("Roughness"),"Camera presets expose the existing additive controls");button("Delete modifier");frame();check(testModifiers.size()==1,"Preset definitions use the same deletion workflow");
button("Camera modifier preset");auto *cameraPresetPopup=findActiveComboPopup();check(cameraPresetPopup&&cameraPresetPopup->Active,"Camera preset chooser opens");ImVec2 fovPresetPoint(cameraPresetPopup->DC.CursorStartPos.x+50,cameraPresetPopup->DC.CursorStartPos.y+6*ImGui::GetTextLineHeightWithSpacing()+ImGui::GetTextLineHeight()/2);frame(fovPresetPoint);frame(fovPresetPoint,true);frame(fovPresetPoint,false);frame();button("Create modifier from preset");frame();CamPath::Modifier nativePunch;check(CamPath::MakeModifierPreset("zoom-punch",0,1,nativePunch)&&testModifiers.back().Name=="FOV punch"&&testModifiers.back().Settings==nativePunch,"Camera FOV punch uses the common preset factory");button("Delete modifier");frame();check(testModifiers.size()==1,"New gesture presets use shared deletion");button("New modifier");chooseCameraEffectType(2);frame();check(widgets.count("Lower bound")&&widgets.count("Softness"),"Camera limits expose native filter controls");check(testModifiers.back().Settings.Type==CamPath::ModifierType::Limits,"Camera limits apply through shared modifier edits");chooseCameraEffectType(3);frame();check(widgets.count("Scale")&&widgets.count("Pivot"),"Camera remap exposes native controls");check(testModifiers.back().Settings.Type==CamPath::ModifierType::Remap,"Camera remap applies through shared modifier edits");button("Delete modifier");frame();
frame();
button("Camera");frame();
check(!widgets.count("Project and export"),"Camera editor keeps project IO in its separate utility window");
check(widgets.count("Transitions")&&widgets.count("Display"),"Camera Inspector exposes the shared transition and display sections");button("Project tools");
check(g_ShowProjectWindow,"Project tools sets the Project utility window open");
auto *projectUtilityWindow = ImGui::FindWindowByName("HLAE Project");
check(projectUtilityWindow != nullptr,"Project utility window is created");
check(projectUtilityWindow && projectUtilityWindow->Active,"Project utility window is active in the current frame");
check(testCameras.empty(),"Opening Project tools does not modify camera resources");
check(widgets.count("Campath files"),"Project utility exposes the Campath files section");
check(widgets.count("Export sequence as classic campath"),"Project utility exposes whole-sequence export");
 button("Export sequence as classic campath");const int earlyBakeEnd=intValues.at("Bake end tick");advancedfx::CameraClip bakeFirst,bakeLast;bakeFirst.Time=10000;bakeLast.Time=10010;testCameraClips={bakeFirst,bakeLast};frame();check(intValues.at("Bake end tick")>earlyBakeEnd,"Default sequence export range follows clips created after opening export");
 auto bakeEndRect=widgets.at("Bake end tick");ImVec2 bakeEndPoint(bakeEndRect.Min.x+25,(bakeEndRect.Min.y+bakeEndRect.Max.y)/2);frame(bakeEndPoint);frame(bakeEndPoint,true);frame(bakeEndPoint,false);io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);frame();io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8("12345");frame();io.AddKeyEvent(ImGuiKey_Enter,true);frame();io.AddKeyEvent(ImGuiKey_Enter,false);frame();testCameraClips.back().Time=10020;frame();check(intValues.at("Bake end tick")==12345,"Authored export ranges survive sequence changes");testCameraClips.clear();button("Use sequence range");button("Export sequence as classic campath");
 // The Project utility is deliberately independent and may remain open. Hide it
 // so the following global widget inventory measures only the Cameras editor.
 g_ShowProjectWindow=false;frame();
 resourceButton("Cameras");check(widgets.count("Add camera")&&widgets.count("Display"),"Dedicated Cameras tab exposes management and guides");button("Add camera");button("Add camera");check(testCameras.size()==2,"Camera tab adds independent cameras");check(!widgets.count("Save cinematic project..."),"Camera editing stays separate from Project IO");const char *cameraZeroRow="0: Camera 0 [stationary]";check(widgets.count(cameraZeroRow)&&widgetIntersectsClip(cameraZeroRow)&&widgetTextFits(cameraZeroRow),"Camera list row is visible and its label fits within the child clipping region");check(clickWidgetAtVisibleRightEdge(cameraZeroRow)&&testCameras[0].Selected&&!testCameras[1].Selected,"Camera list row remains clickable at the visible right edge of its child clip");button("1: Camera 1 [stationary]");io.AddKeyEvent(ImGuiMod_Ctrl,true);frame();button("0: Camera 0 [stationary]");check(widgets.count("Remove selected cameras"),"Ctrl-click adds another camera to the selection");io.AddKeyEvent(ImGuiMod_Ctrl,false);frame();button("1: Camera 1 [stationary]");io.AddKeyEvent(ImGuiMod_Shift,true);frame();button("0: Camera 0 [stationary]");check(widgets.count("Remove selected cameras"),"Shift-click selects a contiguous camera range");io.AddKeyEvent(ImGuiMod_Shift,false);frame();button("1: Camera 1 [stationary]");button("0: Camera 0 [stationary]");check(testCameras[0].Selected&&!testRigPreview,"Selecting a list item does not enable preview");button("0: Camera 0 [stationary]");check(std::none_of(testCameras.begin(),testCameras.end(),[](const auto &c){return c.Selected;}),"Clicking the selected camera deselects it");check(!widgets.count("Camera name"),"Deselecting hides camera property fields");button("0: Camera 0 [stationary]");
 check(!widgets.count("Modifier stack"),"New modifier instances belong to clips rather than each camera");
 // The adjustment clip inspector creates independent clips even before a camera sequence exists.
 {g_SelectedModifierDefinition=testModifiers.front().Id;
 const bool sequencerWasVisible=g_ShowSequencer;g_ShowSequencer=true;frame();frame();
 button("Editor");button("Adjustments");button("Add modifier clip at playhead");check(testAdjustments.size()==1&&testCameraClips.empty()&&g_SelectedSequenceModifier==testAdjustments.front().Id&&g_OverlayPaths.editorInspectorContext==4,"Adjustment creation routes its selected clip into the shared Inspector");button("Adjustment enabled");check(!testAdjustments.front().Enabled,"Adjustment mute applies immediately");button("Adjustment enabled");check(testAdjustments.front().Enabled,"Adjustment can be re-enabled immediately");button("Duplicate adjustment at playhead");check(testAdjustments.size()==2&&testAdjustments[0].Track!=testAdjustments[1].Track,"Overlapping adjustment duplication picks another track");button("Remove adjustment");check(testAdjustments.size()==1,"Adjustment removal does not delete its effect");testAdjustments.clear();g_SelectedSequenceModifier=~std::uint64_t(0);g_FocusCameraClipsResources=false;g_FocusModifierLibrary=false;g_ShowSequencer=sequencerWasVisible;frame();}
 // Exercise multi-select from actual NeoTimelineSpan mouse clicks, not pre-populated selection IDs.
 {
  advancedfx::SequenceModifierClip a,b,c;
  a.Id=501;a.Definition=testModifiers.front().Id;a.Track=0;a.Begin=10.0;a.End=10.2;a.Enabled=true;
  b=a;b.Id=502;b.Begin=10.5;b.End=10.7;
  c=a;c.Id=503;c.Begin=11.0;c.End=11.2;
  testAdjustments={a,b,c};g_SelectedSequenceModifier=~std::uint64_t(0);
  const auto aid=a.Id^(std::uint64_t(1)<<62),bid=b.Id^(std::uint64_t(1)<<62),cid=c.Id^(std::uint64_t(1)<<62);
  g_ShowSequencer=true;g_LockKeyTimes=false;
  // Fit the synthetic clips away from the demo-wide default view. At the default
  // zoom these 0.2-second spans are narrower than the six-pixel fade-handle hit
  // regions, so a Ctrl-click at the body center is intercepted as a fade edit.
  ImGui::TestSetNeoView(100,650);frame();frame();
  const auto spanWidth=[&](std::uint64_t id){const auto &bounds=spanSelectionBounds.at(id);return bounds.Max.x-bounds.Min.x;};
  check(spanWidth(aid)>16.0f&&spanWidth(bid)>16.0f&&spanWidth(cid)>16.0f,
        "Adjustment selection fixtures leave a distinct clip body between fade-handle hit regions");
  clickSpanSelection(aid);
  check(ImGui::TestIsNeoTimelineSpanSelected(aid),"Plain-clicking an adjustment clip retains its selection after EndNeoSequencer");
  clickSpanSelection(bid,true);
  check(ImGui::TestIsNeoTimelineSpanSelected(aid)&&ImGui::TestIsNeoTimelineSpanSelected(bid),
        "Ctrl-click adds another adjustment clip to the real Sequencer selection");
  clickSpanSelection(aid);
  check(ImGui::TestIsNeoTimelineSpanSelected(aid)&&ImGui::TestIsNeoTimelineSpanSelected(bid),
        "Plain-clicking a selected adjustment member preserves the group");
  clickSpanSelection(bid,true);
  check(ImGui::TestIsNeoTimelineSpanSelected(aid)&&!ImGui::TestIsNeoTimelineSpanSelected(bid),
        "Ctrl-click toggles an adjustment member out of the selection");
  clickSpanSelection(bid,true);clickSpanSelection(cid,false,true);
  check(ImGui::TestIsNeoTimelineSpanSelected(aid)&&ImGui::TestIsNeoTimelineSpanSelected(bid)&&
        ImGui::TestIsNeoTimelineSpanSelected(cid),"Shift-click extends adjustment selection without losing prior members");
  clickSpanSelection(aid,false,false,true);
  check(ImGui::IsPopupOpen("Clip options",ImGuiPopupFlags_AnyPopupId),
        "Right-clicking a selected adjustment opens its context menu");
  button("Disable selected");
  check(std::none_of(testAdjustments.begin(),testAdjustments.end(),[](const auto &item){return item.Enabled;}),
        "Disable selected applies to every real selected adjustment clip atomically");
  clickSpanSelection(aid,false,false,true);button("Enable selected");
  check(std::all_of(testAdjustments.begin(),testAdjustments.end(),[](const auto &item){return item.Enabled;}),
        "Enable selected restores every selected adjustment clip atomically");
  const auto oldA=testAdjustments[0],oldB=testAdjustments[1],oldC=testAdjustments[2];
  auto bounds=spanSelectionBounds.at(aid);const ImVec2 dragPoint((bounds.Min.x+bounds.Max.x)*.5f,(bounds.Min.y+bounds.Max.y)*.5f);
  frame(dragPoint,false);frame(dragPoint,true);frame({dragPoint.x+25,dragPoint.y},true);frame({dragPoint.x+25,dragPoint.y},false);frame();
  check(testAdjustments[0].Begin>oldA.Begin&&testAdjustments[1].Begin>oldB.Begin&&testAdjustments[2].Begin>oldC.Begin,
        "Dragging one selected adjustment moves the entire group");
  check(std::abs((testAdjustments[0].Begin-oldA.Begin)-(testAdjustments[1].Begin-oldB.Begin))<1e-6&&
        std::abs((testAdjustments[1].Begin-oldB.Begin)-(testAdjustments[2].Begin-oldC.Begin))<1e-6,
        "Group-moved adjustments retain their relative timing offsets");
  check(std::abs((testAdjustments[0].End-testAdjustments[0].Begin)-(oldA.End-oldA.Begin))<1e-6&&
        std::abs((testAdjustments[1].End-testAdjustments[1].Begin)-(oldB.End-oldB.Begin))<1e-6&&
        std::abs((testAdjustments[2].End-testAdjustments[2].Begin)-(oldC.End-oldC.Begin))<1e-6,
        "Group movement preserves every adjustment duration");
   check(ImGui::TestIsNeoTimelineSpanSelected(aid)&&ImGui::TestIsNeoTimelineSpanSelected(bid)&&ImGui::TestIsNeoTimelineSpanSelected(cid),
         "Group selection remains available after moving the selected adjustments");
   const auto beforeResizeA=testAdjustments[0],beforeResizeB=testAdjustments[1],beforeResizeC=testAdjustments[2];
   // Match the real span-click helper: activate the owning Sequencer window
   // before moving the pointer to the resize edge. Context-menu actions above
   // can otherwise leave another UI window as ImGui's hover target.
   ::g_TestAdjustmentGroupResizeStarted=false;::g_TestAdjustmentGroupResizeEdge=-99;
   ImGui::SetWindowFocus("HLAE Sequencer");frame();bounds=spanHitSelectionBounds.at(aid);
   const ImVec2 resizePoint(bounds.Max.x-1.0f,(bounds.Min.y+bounds.Max.y)*0.5f);
   check(resizePoint.x>=bounds.Min.x&&resizePoint.x<bounds.Max.x,
         "Adjustment resize fixture places the pointer inside Neo Sequencer hit bounds");
   std::cerr << "[ADJUSTMENT RESIZE INPUT] bounds=" << bounds.Min.x << "," << bounds.Min.y << ".." << bounds.Max.x << "," << bounds.Max.y
     << " point=" << resizePoint.x << "," << resizePoint.y << " view=" << viewStart << ".." << viewEnd
     << " widths=" << (spanSelectionBounds.at(aid).Max.x-spanSelectionBounds.at(aid).Min.x) << "\\n";
   frame(resizePoint,false);frame(resizePoint,true);
   check(spanHovered.at(aid),"Right-edge adjustment resize pointer is reported hovered by Neo Sequencer");
   check(::g_TestAdjustmentGroupResizeStarted&&::g_TestAdjustmentGroupResizeEdge==1,
         "Right-edge gesture starts the selected adjustment group resize path");
   frame({resizePoint.x+25,resizePoint.y},true);frame({resizePoint.x+25,resizePoint.y},false);frame();
   const double resizeDeltaA=testAdjustments[0].End-beforeResizeA.End;
   const double resizeDeltaB=testAdjustments[1].End-beforeResizeB.End;
   const double resizeDeltaC=testAdjustments[2].End-beforeResizeC.End;
   std::cerr << "[ADJUSTMENT RESIZE RESULT] "
     << "deltas=" << resizeDeltaA << "," << resizeDeltaB << "," << resizeDeltaC
     << " A=" << beforeResizeA.Begin << ".." << beforeResizeA.End << " -> " << testAdjustments[0].Begin << ".." << testAdjustments[0].End
     << " B=" << beforeResizeB.Begin << ".." << beforeResizeB.End << " -> " << testAdjustments[1].Begin << ".." << testAdjustments[1].End
     << " C=" << beforeResizeC.Begin << ".." << beforeResizeC.End << " -> " << testAdjustments[2].Begin << ".." << testAdjustments[2].End
     << " selected=" << ImGui::TestIsNeoTimelineSpanSelected(aid) << "," << ImGui::TestIsNeoTimelineSpanSelected(bid) << "," << ImGui::TestIsNeoTimelineSpanSelected(cid)
     << " inspector=" << g_SelectedSequenceModifier << " status=" << g_DocumentStatus << "\\n";
   check(resizeDeltaA>0&&std::abs(resizeDeltaA-resizeDeltaB)<1e-6&&std::abs(resizeDeltaB-resizeDeltaC)<1e-6,
         "Dragging one selected adjustment right edge resizes every selected clip by the same amount");
   check(std::abs(testAdjustments[0].Begin-beforeResizeA.Begin)<1e-6&&
         std::abs(testAdjustments[1].Begin-beforeResizeB.Begin)<1e-6&&
         std::abs(testAdjustments[2].Begin-beforeResizeC.Begin)<1e-6,
         "Group right-edge resize preserves every selected adjustment start");
  testAdjustments.clear();g_SelectedSequenceModifier=~std::uint64_t(0);g_ShowSequencer=false;frame();
 }
 advancedfx::CameraClip modifierClip;modifierClip.Id=0;modifierClip.Target=0;modifierClip.Time=g_MirvTime.GetTime();testCameraClips={modifierClip};g_SelectedCameraClip=0;
 // Exercise clip editing through the Resources clip manager and shared Inspector.
 const bool clipSequencerWasVisible=g_ShowSequencer;
 g_ShowSequencer=true;
 g_FocusCameraClipsResources=true;
 frame();frame();
 check(g_OverlayPaths.editorInspectorContext==3,"Selected camera clip uses the shared Inspector Clip context");button("Clip modifiers");button("Link modifier");button("Shake");check(testCameraClips[0].Modifiers.size()==1,"Clip stack links an existing shared definition");
 button("Link modifier");button("Shake");check(testCameraClips[0].Modifiers.size()==1,"Reapplying a shared effect re-enables its existing clip instance");
 check(widgets.count("Modifier start tick")&&widgets.count("Fade in (ticks)"),"Clip modifier envelope exposes explicit tick controls");
 const double endBeforeTyping=testCameraClips[0].Modifiers[0].End;const int editedEnd=intValues.at("Modifier end tick")+30;
 auto endField=widgets.at("Modifier end tick");ImVec2 endFieldPoint(endField.Min.x+25,(endField.Min.y+endField.Max.y)/2);
 frame(endFieldPoint);frame(endFieldPoint,true);frame(endFieldPoint,false);io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);frame();io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8(std::to_string(editedEnd).c_str());frame();
 check(testCameraClips[0].Modifiers[0].End==endBeforeTyping,"Typing an incomplete range does not prematurely overwrite clip timing");io.AddKeyEvent(ImGuiKey_Enter,true);frame();io.AddKeyEvent(ImGuiKey_Enter,false);frame();check(testCameraClips[0].Modifiers[0].End>endBeforeTyping,"Enter commits the explicit modifier end tick");


 const bool sequencerWasVisible=g_ShowSequencer;g_ShowSequencer=true;frame();frame();button("Frame selection");frame();frame();

 const auto clipsBeforeCollapse=testCameraClips;groupDisclosure("Camera sources##collapse",g_SequencerSourcesOpen);check(!g_SequencerSourcesOpen,"Camera source disclosure collapses its child lanes");
  bool closedHeader=false,closedChild=false;for(const auto &span:spans){closedHeader|=span.Caption=="Camera 0";closedChild|=span.Caption=="Fade in end";}
  check(closedHeader&&!closedChild,"Collapsed group keeps its source clips visible and hides modifier rows");groupDisclosure("Camera sources##collapse",g_SequencerSourcesOpen);check(g_SequencerSourcesOpen&&testCameraClips==clipsBeforeCollapse,"Expanding a group changes only editor layout");
 check(spanPoints.count("Fade in end")&&spanPoints.count("Fade out start"),"Only the selected clip exposes its modifier envelope lane");
 const auto modifierPoint=(spanPoints.at("Fade in end")+spanPoints.at("Fade out start"))*.5f;const double originalModifierDuration=testCameraClips[0].Modifiers[0].End-testCameraClips[0].Modifiers[0].Begin;
 const auto sequencerPosBeforeModifier=ImGui::FindWindowByName("HLAE Sequencer")->Pos;
 frame(modifierPoint);frame(modifierPoint,true);frame({modifierPoint.x+30,modifierPoint.y},true);frame({modifierPoint.x+30,modifierPoint.y},false);
 check(testCameraClips[0].Modifiers[0].Begin>0&&std::abs(testCameraClips[0].Modifiers[0].End-testCameraClips[0].Modifiers[0].Begin-originalModifierDuration)<1e-6,"Dragging a clip modifier moves its local envelope without changing its duration");
 check(ImGui::FindWindowByName("HLAE Sequencer")->Pos.x==sequencerPosBeforeModifier.x,"Dragging a modifier envelope does not move the sequencer window");
 frame();const auto cancellationPoint=(spanPoints.at("Fade in end")+spanPoints.at("Fade out start"))*.5f;
 frame(cancellationPoint);frame(cancellationPoint,true);const double retainedBegin=testCameraClips[0].Modifiers[0].Begin;testCameraClips[0].Modifiers[0].Influence=.3;
 frame({cancellationPoint.x+30,cancellationPoint.y},true);frame({cancellationPoint.x+30,cancellationPoint.y},false);
 check(testCameraClips[0].Modifiers[0].Influence==.3&&testCameraClips[0].Modifiers[0].Begin==retainedBegin,"An external edit cancels the envelope drag without overwriting it");
 button("Fit demo");g_ShowSequencer=sequencerWasVisible;frame();
 const auto unlinkRect=widgets.at("Unlink");check(unlinkRect.Min.x>=0&&unlinkRect.Max.x<=io.DisplaySize.x,"Clip effect action buttons remain within the inspector viewport");
 button("Unlink");frame();check(testCameraClips[0].Modifiers.empty(),"Unlink removes the clip instance");button("Link modifier");button("Shake");check(testCameraClips[0].Modifiers.size()==1,"An unlinked effect can be linked again");
 resourceButton("Effects");frame();button("Shake");button("Delete modifier");frame();check(testModifiers.empty()&&testCameraClips[0].Modifiers.empty(),"Deleting a definition removes its clip instances");button("New modifier");frame();check(testModifiers[0].Name=="Shake","Recreating a deleted modifier reuses the available default name");
  // The Effect Inspector is active after recreating the definition. Restore the
  // Clip context by selecting this clip in the production Sequencer list.
  g_ShowSequencer=true;g_FocusCameraClipsResources=true;frame();frame();
  auto clipEntry=std::find_if(widgets.begin(),widgets.end(),[](const auto&entry){return entry.first.find("##camera_clip_0")!=std::string::npos;});
  check(clipEntry!=widgets.end(),"Recreated effect test finds the clip in the Resources camera-clip list");
  const std::string clipEntryLabel=clipEntry->first;
  button(clipEntryLabel.c_str());
  check(g_OverlayPaths.editorInspectorContext==3,"Selecting the camera clip in Resources restores the Clip Inspector context");
  button("Link modifier");button("Shake");check(testCameraClips[0].Modifiers.size()==1,"Recreating and applying after deletion restores a clip link");
  // Nested camera-clip effect instances get the same real selection semantics.
  auto secondEffectDefinition=testModifiers.front();secondEffectDefinition.Id=777;secondEffectDefinition.Name="Shake B";testModifiers.push_back(secondEffectDefinition);
  auto secondEffectLink=testCameraClips[0].Modifiers.front();secondEffectLink.Id=777;const double effectDuration=secondEffectLink.End-secondEffectLink.Begin;secondEffectLink.Begin+=0.5;secondEffectLink.End=secondEffectLink.Begin+effectDuration;secondEffectLink.FadeIn=secondEffectLink.FadeOut=0;testCameraClips[0].Modifiers.push_back(secondEffectLink);
  frame();frame();
  const auto effectA=CameraClipModifierSpanSelectionId(testCameraClips[0].Id,0),effectB=CameraClipModifierSpanSelectionId(testCameraClips[0].Id,1);
  check(spanSelectionBounds.count(effectA)&&spanSelectionBounds.count(effectB),"Nested camera-clip effects register real selectable span IDs");
  boxSelectSpans({effectA,effectB});
  check(ImGui::TestIsNeoTimelineSpanSelected(effectA)&&ImGui::TestIsNeoTimelineSpanSelected(effectB),"Marquee selection selects nested camera-clip effects across their rows");
  clickSpanSelection(effectA);check(ImGui::TestIsNeoTimelineSpanSelected(effectA),"Plain-click selects a nested camera-clip effect span");
  clickSpanSelection(effectB,true);check(ImGui::TestIsNeoTimelineSpanSelected(effectA)&&ImGui::TestIsNeoTimelineSpanSelected(effectB),"Ctrl-click adds a second nested camera-clip effect span");
  clickSpanSelection(effectA);check(ImGui::TestIsNeoTimelineSpanSelected(effectA)&&ImGui::TestIsNeoTimelineSpanSelected(effectB),"Plain-click preserves a nested effect selection group");
  clickSpanSelection(effectA,false,false,true);check(ImGui::IsPopupOpen("Clip effect options",ImGuiPopupFlags_AnyPopupId),"Right-click opens nested effect group actions");
  button("Disable selected effects");check(!testCameraClips[0].Modifiers[0].Enabled&&!testCameraClips[0].Modifiers[1].Enabled,"Disable selected effects updates every linked instance");
  clickSpanSelection(effectA,false,false,true);button("Enable selected effects");check(testCameraClips[0].Modifiers[0].Enabled&&testCameraClips[0].Modifiers[1].Enabled,"Enable selected effects restores every linked instance");
  const auto originalEffect0=testCameraClips[0].Modifiers[0],originalEffect1=testCameraClips[0].Modifiers[1];
  auto effectBounds=spanSelectionBounds.at(effectA);const ImVec2 effectDragPoint((effectBounds.Min.x+effectBounds.Max.x)*.5f,(effectBounds.Min.y+effectBounds.Max.y)*.5f);
  frame(effectDragPoint,false);frame(effectDragPoint,true);frame({effectDragPoint.x+25,effectDragPoint.y},true);frame({effectDragPoint.x+25,effectDragPoint.y},false);frame();
  check(testCameraClips[0].Modifiers[0].Begin>originalEffect0.Begin&&testCameraClips[0].Modifiers[1].Begin>originalEffect1.Begin,"Dragging one nested effect moves every selected effect");
  check(std::abs((testCameraClips[0].Modifiers[0].Begin-originalEffect0.Begin)-(testCameraClips[0].Modifiers[1].Begin-originalEffect1.Begin))<1e-6,"Nested effect group move preserves relative offsets");
  check(std::abs((testCameraClips[0].Modifiers[0].End-testCameraClips[0].Modifiers[0].Begin)-(originalEffect0.End-originalEffect0.Begin))<1e-6&&std::abs((testCameraClips[0].Modifiers[1].End-testCameraClips[0].Modifiers[1].Begin)-(originalEffect1.End-originalEffect1.Begin))<1e-6,"Nested effect group move preserves durations");
   const auto beforeEffectResize0=testCameraClips[0].Modifiers[0],beforeEffectResize1=testCameraClips[0].Modifiers[1];
   frame();effectBounds=spanSelectionBounds.at(effectA);
   const ImVec2 effectResizePoint(effectBounds.Max.x-1.0f,(effectBounds.Min.y+effectBounds.Max.y)*0.5f);
   frame(effectResizePoint,false);frame(effectResizePoint,true);frame({effectResizePoint.x+25,effectResizePoint.y},true);frame({effectResizePoint.x+25,effectResizePoint.y},false);frame();
   const double effectResizeDelta0=testCameraClips[0].Modifiers[0].End-beforeEffectResize0.End;
   const double effectResizeDelta1=testCameraClips[0].Modifiers[1].End-beforeEffectResize1.End;
   check(effectResizeDelta0>0&&std::abs(effectResizeDelta0-effectResizeDelta1)<1e-6,
         "Dragging one selected nested effect right edge resizes all selected effect instances equally");
   check(std::abs(testCameraClips[0].Modifiers[0].Begin-beforeEffectResize0.Begin)<1e-6&&
         std::abs(testCameraClips[0].Modifiers[1].Begin-beforeEffectResize1.Begin)<1e-6,
         "Nested effect group right-edge resize preserves all selected starts");
  clickSpanSelection(effectA,false,false,true);button("Unlink selected effects");check(testCameraClips[0].Modifiers.empty(),"Unlink selected effects removes all selected nested instances in one parent edit");
  testModifiers.erase(std::remove_if(testModifiers.begin(),testModifiers.end(),[](const auto &m){return m.Id==777;}),testModifiers.end());
 testCameraClips.clear();g_SelectedCameraClip=~std::uint64_t(0);g_FocusCameraClipsResources=false;g_ShowSequencer=clipSequencerWasVisible;frame();
 // Clearing a selected clip does not implicitly restore the camera Inspector
 // context. Return through the actual editor and Inspector tabs before the
 // camera-only actions below.
 resourceButton("Cameras");button("Camera");
 check(g_OverlayPaths.editorInspectorContext==1,"Returning from Clip to Camera uses the shared Inspector tab");
 button("Preview camera");check(cameraActions.back()==std::make_pair(std::string("preview"),std::uint64_t(0)),"Camera preview targets the selected stable ID");button("Edit camera");button("Recapture camera");check(!widgets.count("Camera FOV"),"Camera pose fields stay contextual while Collision is selected");button("Camera pose");check(widgets.count("Camera FOV")&&widgets.count("Apply camera pose")&&widgets.count("Reset camera fields"),"Camera tab exposes numeric pose editing");
 auto *cameraInspectorWindow=ImGui::FindWindowByName("HLAE Inspector");check(cameraInspectorWindow!=nullptr,"Camera Inspector window is available for responsive layout checks");
 const ImVec2 originalCameraInspectorSize=cameraInspectorWindow?cameraInspectorWindow->Size:ImVec2(430,760);
 ImGui::SetWindowSize("HLAE Inspector",ImVec2(320,620),ImGuiCond_Always);frame();frame();
 check(widgets.count("Camera name")&&widgets.count("Rename camera")&&widgets.count("Preview camera")&&widgets.count("Edit camera")&&widgets.count("Recapture camera"),"Narrow Camera Inspector retains every name and camera action control");
 check(widgetFitsClip("Camera name")&&widgetFitsClip("Rename camera")&&widgetFitsClip("Preview camera")&&widgetFitsClip("Edit camera")&&widgetFitsClip("Recapture camera"),"Narrow Camera Inspector keeps name and camera actions inside the content bounds");
 check(widgets.at("Camera name").Max.y < widgets.at("Camera pose").Min.y && widgets.at("Rename camera").Max.y < widgets.at("Camera pose").Min.y,"Camera name and rename controls are positioned above the Camera subtabs");
 check(widgetRowsDoNotOverlap("Preview camera","Edit camera")&&widgetRowsDoNotOverlap("Edit camera","Recapture camera"),"Narrow Camera Inspector stacks camera actions without overlap");
 check(widgetFitsClip("Camera FOV")&&widgetFitsClip("Apply camera pose")&&widgetFitsClip("Reset camera fields"),"Narrow Camera Inspector keeps pose inputs and buttons inside the content bounds");
 const float cameraTestScale=g_UiScale;g_UiScale=2.0f;
 // Exercise the Editor resource rail before the separate Inspector high-DPI
 // assertions below, so a failure in those controls cannot mask rail regressions.
 auto *studioRailWindow=ImGui::FindWindowByName("HLAE Studio");
 check(studioRailWindow!=nullptr,"Studio window is available for high-DPI resource-rail checks");
 const ImVec2 originalStudioRailSize=studioRailWindow?studioRailWindow->Size:ImVec2(1120,740);
 ImGui::SetWindowSize("HLAE Studio",ImVec2(940,760),ImGuiCond_Always);frame();frame();
 resourceButton("Cameras");
 const bool campathRightEdgeClicked=clickResourceAtVisibleRightEdge("Campath");
 const std::string campathResourceKey=resourceWidgetKey("Campath");
check(campathRightEdgeClicked&&g_OverlayPaths.editorWorkspaceTab==0&&widgetIntersectsClip(campathResourceKey.c_str())&&widgetTextFits(campathResourceKey.c_str()),"2x UI scale keeps the full Campath resource item visible and clickable across its width");
 resourceButton("Effects");
 const bool camerasRightEdgeClicked=clickResourceAtVisibleRightEdge("Cameras");
 const std::string camerasResourceKey=resourceWidgetKey("Cameras");
 check(camerasRightEdgeClicked&&g_OverlayPaths.editorWorkspaceTab==1&&widgetIntersectsClip(camerasResourceKey.c_str())&&widgetTextFits(camerasResourceKey.c_str()),"2x UI scale keeps the full Cameras resource item visible and clickable across its width");
 resourceButton("Campath");
 const bool effectsRightEdgeClicked=clickResourceAtVisibleRightEdge("Effects");
 const std::string effectsResourceKey=resourceWidgetKey("Effects");
 check(effectsRightEdgeClicked&&g_OverlayPaths.editorWorkspaceTab==2&&widgetIntersectsClip(effectsResourceKey.c_str())&&widgetTextFits(effectsResourceKey.c_str()),"2x UI scale keeps the full Effects resource item visible and clickable across its width");
 resourceButton("Cameras");
 ImGui::SetWindowSize("HLAE Studio",originalStudioRailSize,ImGuiCond_Always);frame();frame();
 ImGui::SetWindowSize("HLAE Inspector",ImVec2(420,760),ImGuiCond_Always);frame();frame();
 check(widgetFitsClip("Preview camera")&&widgetFitsClip("Edit camera")&&widgetFitsClip("Recapture camera"),"2x UI scale keeps Camera actions inside the Inspector bounds");
 check(widgetTextFits("Preview camera")&&widgetTextFits("Edit camera")&&widgetTextFits("Recapture camera"),"2x UI scale preserves full Camera action captions");
 check(widgetFitsClip("Camera FOV")&&widgetFitsClip("Apply camera pose")&&widgetFitsClip("Reset camera fields"),"2x UI scale keeps pose fields and actions inside the Inspector bounds");
 button("Collision");const char *collisionFields[]={"##overlay_field:Camera clearance (units)","##overlay_field:Maximum return speed (units/s)","##overlay_field:Minimum subject distance (units)","##overlay_field:Attached near-plane depth (0 disables)"};for(const char *label:collisionFields){check(scrollWidgetIntoView(label),"2x UI scale keeps each long collision field reachable in the Inspector scroll area");check(widgetFitsClip(label),"2x UI scale keeps each wrapped collision input fully inside the visible Inspector clip");}
 check(scrollWidgetIntoView("Camera pose"),"Camera pose tab remains reachable after scrolling through collision fields");button("Camera pose");g_UiScale=cameraTestScale;
 ImGui::SetWindowSize("HLAE Inspector",ImVec2(320,620),ImGuiCond_Always);frame();frame();
 check(widgetRectsDoNotOverlap("Apply camera pose","Reset camera fields"),"Narrow Camera Inspector keeps pose actions separated without overlap");
 button("Display");
 check(widgets.count("Show camera guides")&&widgets.count("Camera frustums"),"Narrow Camera Inspector retains both Display toggles");
 check(widgetFitsClip("Show camera guides")&&widgetFitsClip("Camera frustums")&&widgetRowsDoNotOverlap("Show camera guides","Camera frustums"),"Narrow Camera Inspector stacks Display toggles inside the content bounds");
 button("Camera pose");
 ImGui::SetWindowSize("HLAE Inspector",originalCameraInspectorSize,ImGuiCond_Always);frame();frame();check(cameraActions.back()==std::make_pair(std::string("capture"),std::uint64_t(0)),"Recapture targets the selected camera");const auto fovRect=widgets.at("Camera FOV");const ImVec2 fovPoint(fovRect.Min.x+25,(fovRect.Min.y+fovRect.Max.y)/2);expectedItemId=fovRect.Id;expectedItemClicked=false;frame(fovPoint);frame(fovPoint,true);const bool fovInputFocused=expectedItemClicked&&expectedItemTrace.Active;if(!fovInputFocused)std::cerr<<"DEBUG FOV INPUT focus failed rect=("<<fovRect.Min.x<<","<<fovRect.Min.y<<".."<<fovRect.Max.x<<","<<fovRect.Max.y<<") mouse=("<<fovPoint.x<<","<<fovPoint.y<<") hovered="<<expectedItemTrace.Hovered<<" active="<<expectedItemTrace.Active<<" clicked="<<expectedItemTrace.Clicked<<" hoveredWindow="<<expectedItemTrace.HoveredWindow<<" currentWindow="<<expectedItemTrace.CurrentWindow<<"\\n";frame(fovPoint,false);expectedItemId=0;check(fovInputFocused,"Camera FOV input receives pointer focus before keyboard editing");io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);frame(fovPoint);io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8("110");frame(fovPoint);io.AddKeyEvent(ImGuiKey_Enter,true);frame();io.AddKeyEvent(ImGuiKey_Enter,false);frame();check(testCameras[0].Pose.Fov==90,"Typing pose fields does not modify a camera before Apply");button("Apply camera pose");check(testCameras[0].Pose.Fov==110,"Applying numeric fields updates the selected stable camera ID");
 g_Hook_VClient_RenderView.m_CamPaths.FinishEdit();TestCameraEdit();const auto cameraUndoBefore=cameraUndoCalls;auto campathBeforeCameraUndo=closedPath.CaptureState();button("Undo");check(cameraUndoCalls==cameraUndoBefore+1&&!cameraRedoRequested,"Undo routes to the newest camera edit");button("Redo");check(cameraRedoRequested,"Redo routes to the pending camera edit");io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_Z,true);frame();io.AddKeyEvent(ImGuiKey_Z,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);frame();check(cameraUndoCalls==cameraUndoBefore+3&&closedPath.CaptureState()==campathBeforeCameraUndo,"Ctrl+Z undoes the newest camera edit without changing campath history");
 closedPath.Add(123,CamPathValue(1,2,3,0,0,0,90));FinishEdit();const auto cameraCallsBeforePathUndo=cameraUndoCalls;button("Undo");check(cameraUndoCalls==cameraCallsBeforePathUndo&&closedPath.CaptureState()==campathBeforeCameraUndo,"The Cameras tab still undoes a newer campath edit");check(MirvCam_HistoryIndex(true)==0,"A new campath edit invalidates camera redo");
 button("Select all cameras");button("Collision");check(widgets.count("Use per-camera collision override"),"Selected cameras expose an optional collision override");button("Use per-camera collision override");check(testCameras[0].CollisionOverride.has_value(),"Override checkbox uses the shared camera edit action");button("Use per-camera collision override");check(!testCameras[0].CollisionOverride,"Disabling override restores global inheritance");button("Collision");
 button("0: Camera 0 [stationary]");check(testCameras[0].Selected&&std::count_if(testCameras.begin(),testCameras.end(),[](const auto &c){return c.Selected;})==1&&g_OverlayPaths.editorInspectorContext==1,"Selecting a camera switches the shared Inspector to Camera context");button("Camera pose");button("Motion");check(widgets.count("Follow half-life (s)")&&widgets.count("Orbit speed (deg/s)"),"Camera motion settings share a folded section");testCameras[0].Attached=true;frame();
 check(MirvCam_Cameras().front().Attached,"Attached camera state reaches the selected motion inspector");button("Motion preset");auto *motionPopup=findActiveComboPopup();check(motionPopup&&motionPopup->Active,"Motion preset chooser opens");ImVec2 stableHeadPoint(motionPopup->DC.CursorStartPos.x+50,motionPopup->DC.CursorStartPos.y+ImGui::GetTextLineHeightWithSpacing()+ImGui::GetTextLineHeight()/2);frame(stableHeadPoint);frame(stableHeadPoint,true);frame(stableHeadPoint,false);frame();button("Apply motion preset");
 check(testCameras[0].Motion.FollowHalfLife==0&&testCameras[0].Motion.BoneHalfLife==.08&&testCameras[0].Motion.BonePositionInfluence==.25,"Stable head preset damps bones without adding root delay");
 button("Preserve subject framing");button("Apply camera motion");check(!testCameras[0].Motion.PreserveFraming,"Framing ownership edits go through the motion API");button("Preserve subject framing");button("Apply camera motion");
 button("Bone influence and framing limits");check(widgets.count("Bone position influence (0..1)")&&widgets.count("Framing margin (0..0.45)"),"Advanced limits stay in a folded section");button("Bone influence and framing limits");
 auto orbitRect=widgets.at("Orbit speed (deg/s)");ImVec2 orbitPoint(orbitRect.Min.x+25,(orbitRect.Min.y+orbitRect.Max.y)/2);frame(orbitPoint);frame(orbitPoint,true);frame(orbitPoint,false);io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);frame();io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8("30");frame();io.AddKeyEvent(ImGuiKey_Enter,true);frame();io.AddKeyEvent(ImGuiKey_Enter,false);frame();check(testCameras[0].Motion.OrbitSpeed==0,"Motion fields wait for Apply");button("Apply camera motion");check(testCameras[0].Motion.OrbitSpeed==30,"Apply changes only the selected camera motion");button("Reset camera motion");check(testCameras[0].Motion.OrbitSpeed==0,"Camera motion reset restores rigid settings");testCameras[0].Attached=false;button("Motion");button("Attachment");check(widgets.count("Attachment entity")&&widgets.count("Attachment bone")&&widgets.count("Attachment mode"),"Saved cameras expose entity, bone and mode editing");auto editAttachmentField=[&](const char*label,const char*value){auto r=widgets.at(label);ImVec2 point(r.Min.x+25,(r.Min.y+r.Max.y)/2);frame(point);frame(point,true);frame(point,false);io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);frame();io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8(value);frame();io.AddKeyEvent(ImGuiKey_Enter,true);frame();io.AddKeyEvent(ImGuiKey_Enter,false);frame();};editAttachmentField("Attachment entity","42");editAttachmentField("Attachment bone","3");const auto countBeforeAttachment=testCameras.size();button("Apply attachment");check(testCameras.size()==countBeforeAttachment&&testCameras[0].Id==0&&testCameras[0].EntityAddress==42&&testCameras[0].BoneIndex==3,"Attachment Apply retargets the same selected camera");button("Attachment");testCameras[0].Attached=false;button("Transitions");button("Transition");check(commands.back()=="mirv_cam transition campath 1","Explicit transition button uses the root command and active campath destination");button("Transitions");button("Aiming");check(widgets.count("Aim at target")&&widgets.count("Snap to target")&&widgets.count("Aim entity"),"Camera tab exposes the existing aim engine's target controls");button("Aim at target");check(commands.back()=="mirv_aim camera @0 active 1","Aim toggle targets the selected camera rather than legacy/global aim");button("Snap to target");check(commands.back()=="mirv_aim camera @0 snapTo 0","Smooth aim option uses the existing scoped aim command");button("Aiming");
 testRigNavigation=false;const auto hiddenKeys=closedPath.GetSize();io.AddKeyEvent(ImGuiKey_E,true);frame();io.AddKeyEvent(ImGuiKey_E,false);frame();check(closedPath.GetSize()==hiddenKeys,"Camera management cannot capture hidden campath keyframes");SetCameraGuides(true);SetCameraFrustums(false);frame();check(g_ShowCameraGuides&&!g_CameraFrustums&&CameraGuidesEnabled()&&!CameraFrustumsEnabled(),"Console drawing settings immediately update the tab preferences and published snapshot");SetCameraGuides(false);SetCameraFrustums(true);frame();check(!TransitionGuidesEnabled(),"Transition guides cannot bypass hidden cameras");button("Display");button("Show camera guides");check(CameraGuidesEnabled()&&TransitionGuidesEnabled(),"Camera guide toggle also enables transition guides");button("Camera frustums");check(!CameraFrustumsEnabled(),"Frustum toggle retains camera icons");button("Display");check(widgets.count("Camera name")&&!widgets.count("Camera settings"),"Camera settings sit directly beneath the camera list");button("Select all cameras");check(widgets.count("Remove selected cameras"),"Multiple cameras can be selected for batch actions");button("Camera pose");testCameras[1].Pose.Position[0]=123;editAttachmentField("Camera FOV","120");button("Apply camera pose");check(testCameras[0].Pose.Fov==120&&testCameras[1].Pose.Fov==120&&testCameras[1].Pose.Position[0]==123,"Batch FOV editing preserves each camera position while updating both cameras");button("Camera pose");button("Remove selected cameras");check(testCameras.empty()&&!widgets.count("Confirm removal"),"Batch removal is immediate without a confirmation popup");g_ShowCameraGuides=false;g_CameraFrustums=true;testCameras.clear();testRigNavigation=false;resourceButton("Campath");check(g_OverlayPaths.editorWorkspaceTab==0&&g_OverlayPaths.editorInspectorContext==0,"Campath resource returns to the Path Inspector context");
 auto *studioLayoutWindow=ImGui::FindWindowByName("HLAE Studio");check(studioLayoutWindow!=nullptr,"Studio window is available for resource-rail layout checks");
 const ImVec2 originalStudioSize=studioLayoutWindow?studioLayoutWindow->Size:ImVec2(1120,740);
 ImGui::SetWindowSize("HLAE Studio",ImVec2(680,580),ImGuiCond_Always);frame();frame();
 check(widgets.count("New path")&&widgets.count("Duplicate path")&&widgets.count("Remove path")&&widgets.count("Cameras")&&widgets.count("Effects"),"Compact Editor keeps path actions and resource navigation available");
 check(widgetFitsClip("New path")&&widgetFitsClip("Duplicate path")&&widgetFitsClip("Remove path")&&widgetIntersectsClip("Campath")&&widgetIntersectsClip("Cameras")&&widgetIntersectsClip("Effects"),"Compact Editor resource rail keeps its path and navigation controls within bounds");
 check(widgetTextFits("Campath")&&widgetTextFits("Cameras")&&widgetTextFits("Effects"),"Compact Editor resource navigation keeps each full label visible");
 check(widgetTextFits("New path")&&widgetTextFits("Duplicate path")&&widgetTextFits("Remove path"),"Compact Editor resource buttons reserve room for their full captions");
 check(widgetRectsDoNotOverlap("New path","Duplicate path")&&widgetRectsDoNotOverlap("Duplicate path","Remove path"),"Compact Editor stacks path actions without overlap");
 const float originalUiScale=g_UiScale;g_UiScale=2.0f;
 ImGui::SetWindowSize("HLAE Studio",ImVec2(760,900),ImGuiCond_Always);frame();frame();
 check(widgetFitsClip("Undo")&&widgetFitsClip("Redo")&&widgetFitsClip("Project tools")&&widgetFitsClip("Preferences"),"2x UI scale keeps all Studio toolbar actions inside the window bounds");
 check(widgetTextFits("Undo")&&widgetTextFits("Redo")&&widgetTextFits("Project tools")&&widgetTextFits("Preferences"),"2x UI scale preserves complete Studio toolbar captions");
 check(widgetFitsClip("New path")&&widgetFitsClip("Duplicate path")&&widgetFitsClip("Remove path"),"2x UI scale keeps Resources actions inside the stacked rail clip bounds");
 check(widgetTextFits("New path")&&widgetTextFits("Duplicate path")&&widgetTextFits("Remove path"),"2x UI scale preserves full Resources button captions");
 resourceButton("Campath");check(widgetTextFits("Campath"),"2x UI scale preserves the full Campath resource label");
 const char *campathEditorActions[]={"Add point","Clear","Goto Start","Replace selected","Select all keys","Anchor selection here","Manage cameras"};
 for(const char *label:campathEditorActions){check(scrollWidgetIntoView(label),"2x UI scale keeps each Campath editor action reachable through the stacked Editor pane");check(widgetFitsClip(label),"2x UI scale keeps each Campath editor action inside the visible Editor clip");check(widgetTextFits(label),"2x UI scale preserves the full Campath editor action caption");}
 auto *resourcesPane=findWindowByNameSuffix("##editor_resources_pane");
 if(resourcesPane){ImGui::SetScrollY(resourcesPane,resourcesPane->ScrollMax.y);frame();}
 resourceButton("Cameras");check(widgetTextFits(resourceWidgetKey("Cameras").c_str()),"2x UI scale preserves the full Cameras resource label");
 const char *cameraManagerActions[]={"Add camera","Select all cameras","Deselect cameras"};
 for(const char *label:cameraManagerActions){check(scrollWidgetIntoView(label),"2x UI scale keeps each Camera manager action reachable through the stacked Editor pane");check(widgetFitsClip(label),"2x UI scale keeps each Camera manager action inside the visible Editor clip");check(widgetTextFits(label),"2x UI scale preserves the full Camera manager action caption");}
 resourceButton("Effects");check(widgetTextFits(resourceWidgetKey("Effects").c_str()),"2x UI scale preserves the full Effects resource label");
 const char *effectsManagerActions[]={"Create modifier from preset","New modifier","Duplicate modifier"};
 for(const char *label:effectsManagerActions){check(scrollWidgetIntoView(label),"2x UI scale keeps each Effects action reachable through the stacked Editor pane");check(widgetFitsClip(label),"2x UI scale keeps each Effects action inside the visible Editor clip");check(widgetTextFits(label),"2x UI scale preserves the full Effects action caption");}
 if(resourcesPane){ImGui::SetScrollY(resourcesPane,0);frame();}
 resourceButton("Campath");
 const std::string longResourcePathName =
  "A deliberately long campath path name that must remain accessible in the resource list";
 auto &resourcePathFixture=g_Hook_VClient_RenderView.m_CamPaths;
 resourcePathFixture.NewPath(longResourcePathName);
 frame();frame();
 const size_t longResourcePathIndex=resourcePathFixture.GetActive();
 const std::string longResourcePathLabel=resourcePathFixture.GetName(longResourcePathIndex)+
  (resourcePathFixture.IsDirty(longResourcePathIndex)?" *":"");
 auto *pathResourceWindow=findWindowByNameSuffix("##campath_path_manager");
 check(widgets.count(longResourcePathLabel)&&widgetTextFits(longResourcePathLabel.c_str()),
  "Long path resource names retain their full selectable width");
 check(pathResourceWindow&&pathResourceWindow->ScrollMax.x>0,
  "Long path resource names use horizontal scrolling instead of clipping");
 resourcePathFixture.Remove(resourcePathFixture.GetActive());
 frame();
 if(auto *workspaceScroll=findWindowByNameSuffix("##studio_workspace_scroll")){ImGui::SetScrollY(workspaceScroll,0);frame();}
 g_UiScale=originalUiScale;ImGui::SetWindowSize("HLAE Studio",ImVec2(680,580),ImGuiCond_Always);frame();frame();
 check(widgets.count("Campath enabled")&&widgets.count("Add point")&&widgets.count("Clear")&&widgets.count("Goto Start")&&widgets.count("Replace selected")&&widgets.count("Select all keys")&&widgets.count("Anchor selection here"),"Compact Campath editor retains its basic and key actions");
 const char *compactCampathActions[]={"Campath enabled","Add point","Clear","Goto Start","Replace selected","Select all keys","Anchor selection here"};
 for(const char *label:compactCampathActions){check(scrollWidgetIntoView(label),"Compact Campath editor keeps each action reachable in its scrollable pane");check(widgetFitsClip(label),"Compact Campath editor keeps each action fully inside the visible editor clip");}
 check(widgetRowsDoNotOverlap("Campath enabled","Add point")&&widgetRowsDoNotOverlap("Goto Start","Replace selected"),"Compact Campath editor keeps checkbox and action groups on separate rows");
 check(widgetRowsDoNotOverlap("Disable playback","Play only marked paths")&&widgetRowsDoNotOverlap("Play only marked paths","Visible in world"),"Path playback flags stack without overlap");
 if(auto *workspaceScroll=findWindowByNameSuffix("##studio_workspace_scroll")){ImGui::SetScrollY(workspaceScroll,0);frame();}
 ImGui::SetWindowSize("HLAE Studio",originalStudioSize,ImGuiCond_Always);frame();frame();
button("Path display");check(g_OverlayPaths.campathEditorTab==1,"Campath section tabs switch after restoring the saved tab once");
 check(widgetFitsClip("Path names")&&widgetFitsClip("Hold labels")&&widgetFitsClip("Segment durations"),"Path display controls remain inside the compact Editor pane");
 check(widgetRowsDoNotOverlap("Path names","Hold labels")&&widgetRowsDoNotOverlap("Hold labels","Segment durations"),"Path display toggles stack without overlap");
 auto labelsDrawn=g_CampathDrawer;button("Segment durations");check(!g_CampathDrawer.GetDrawDurations()&&g_CampathDrawer.GetDrawNames()==labelsDrawn.GetDrawNames()&&g_CampathDrawer.GetDrawHolds()==labelsDrawn.GetDrawHolds()&&g_CampathDrawer.Draw_get()==labelsDrawn.Draw_get(),"Segment-duration toggle leaves world paths and other labels unchanged");button("Segment durations");{
 using namespace RenderCacheTest;CImGuiRenderCacheManager manager;IDirect3DDevice9 device;
 auto render=[&](auto work){std::thread worker([&]{renderThread=std::this_thread::get_id();work();});worker.join();};
 render([&]{manager.Dx9_Create(&device);});auto*data=ImGui::GetDrawData();check(data->TotalVtxCount>0,"Queue regression uses actual ImGui geometry");
 const float originalX=data->CmdLists[0]->VtxBuffer[0].pos.x;const int beforeUpload=calls;
 manager.CacheRender(data);check(calls==beforeUpload,"UI producer never allocates, locks or releases a D3D resource");
 data->CmdLists[0]->VtxBuffer[0].pos.x=originalX+100;render([&]{manager.Dx9_Render();});check(device.Draws>0&&device.FirstX==originalX,"Render thread uploads an owned CPU snapshot, not live ImGui buffers");data->CmdLists[0]->VtxBuffer[0].pos.x=originalX;

 auto gameState=device.States;D3DMATRIX gameMatrix{};gameMatrix.m[0][0]=17;gameMatrix.m[3][1]=42;
 render([&]{device.States[{99,1}]=123;device.States[{3,0}]=77;device.States[{3,1}]=88;device.States[{6,0}]=99;device.States[{5,D3DSAMP_MINFILTER}]=123;device.States[{2,D3DRS_FOGENABLE}]=1;device.SetTransform(D3DTS_WORLD,&gameMatrix);device.SetTransform(D3DTS_VIEW,&gameMatrix);device.SetTransform(D3DTS_PROJECTION,&gameMatrix);});gameState=device.States;
 render([&]{manager.Dx9_Render();});check(device.States==gameState,"Explicit state capture restores bindings, shaders, textures and render/sampler state");
 check(device.Transforms[D3DTS_WORLD].m[0][0]==17&&device.Transforms[D3DTS_VIEW].m[3][1]==42&&device.Transforms[D3DTS_PROJECTION].m[0][0]==17,"World/view/projection survive a driver whose state blocks omit transforms");
 auto beforeOffscreen=device.Draws;manager.CacheRender(data);render([&]{device.Target=&device.Offscreen;check(!manager.Dx9_Render(),"Offscreen EndScene is not accepted as the overlay frame");});
 check(device.Draws==beforeOffscreen&&device.Offscreen.Writes==0&&device.States==gameState,"Overlay cannot write UI geometry into a game atlas or shadow target");
 render([&]{device.Target=&device.Back;check(manager.Dx9_Render(),"A later backbuffer scene can render the pending overlay");});check(device.Draws>beforeOffscreen,"Offscreen rejection does not discard queued UI data");
 auto beforePreview=device.Draws;render([&]{device.Target=&device.Offscreen;check(manager.Dx9_Render(&device.Offscreen),"Explicit preview target accepts overlay composition");device.Target=&device.Back;});check(device.Draws>beforePreview,"Preview UI draws into explicitly selected surface");
 auto beforeCaptureFail=device.Draws;render([&]{device.FailCapture=true;manager.Dx9_Render();device.FailCapture=false;});check(device.Draws==beforeCaptureFail&&device.States==gameState,"Failed state capture skips drawing without changing game state");
 render([&]{device.FailTransform=true;manager.Dx9_Render();device.FailTransform=false;});check(device.Draws==beforeCaptureFail&&device.States==gameState,"Failed transform backup skips drawing without changing game state");
 render([&]{device.FailTarget=true;manager.Dx9_Render();device.FailTarget=false;});check(device.Draws==beforeCaptureFail,"Unavailable render target skips overlay drawing");
 check(device.Back.References==1&&device.Offscreen.References==1,"Render-target probes release every acquired surface reference");
 auto draws=device.Draws;manager.CacheRender(data);device.FailIndex=true;render([&]{manager.Dx9_Render();});check(device.Draws==draws&&!device.VB->Locked,"Index lock failure unlocks the vertex buffer and skips the frame");
 for(int i=0;i<12;++i){data->CmdLists[0]->VtxBuffer[0].pos.x=originalX+i;manager.CacheRender(data);}data->CmdLists[0]->VtxBuffer[0].pos.x=originalX;auto frames=device.Frames;render([&]{for(int i=0;i<12;++i)manager.Dx9_Render();});check(device.Frames-frames==12,"Renderer retains the newest UI snapshot across render frames without producer updates");check(device.FirstX==originalX+11,"The newest pointer/UI snapshot is the one uploaded");
 frames=device.Frames;manager.CacheRender(nullptr);render([&]{manager.Dx9_Render();manager.Dx9_Render();});check(device.Frames==frames,"An explicit empty UI frame clears the retained geometry without resurrecting old panels");
 manager.CacheRender(data);render([&]{manager.Dx9_Render();});frames=device.Frames;render([&]{manager.Dx9_Destroy();manager.Dx9_Create(&device);manager.Dx9_Render();});check(device.Frames==frames,"Device recreation drops the retained UI snapshot until fresh data arrives");
 render([&]{manager.Dx9_Destroy();manager.Dx9_Create(&device);});manager.CacheRender(data);frames=device.Frames;render([&]{manager.Dx9_Render();manager.Dx9_Destroy();});check(device.Frames==frames+1,"Queued drawing resumes after device recreation");std::atomic<bool> stop{false};std::thread consumer([&]{renderThread=std::this_thread::get_id();manager.Dx9_Create(&device);while(!stop.load()){manager.Dx9_Render();std::this_thread::yield();}manager.Dx9_Render();manager.Dx9_Render();manager.Dx9_Destroy();});for(int i=0;i<200;++i)manager.CacheRender(data);stop=true;consumer.join();
 check(wrongThread==0,"Concurrent production and consumption keep every D3D call on the consumer thread");
 }
 button("Camera collision");check(widgets.count("Free camera collision")&&widgets.count("Campath collision"),"Overlay exposes independent opt-in camera collision switches");button("Free camera collision");check(commands.back()=="mirv_cam collision free 1","Free collision toggle queues the existing camera console command");button("Campath collision");check(commands.back()=="mirv_cam collision campath 1","Campath collision toggle does not enable the free camera");check(!widgets.count("Attached camera follow")&&!widgets.count("Enable attached collision"),"Campath keeps only freecam and path collision controls");button("Ignore local player");check(!MirvCameraCollisionGet().IgnoreLocal,"Local-player exclusion can be disabled through shared settings");button("Collide with other players");check(!MirvCameraCollisionGet().Players,"Player hull filtering uses the shared settings backend");button("Camera collision");frame();frame();
 buttonInWindow("Path","HLAE Studio");check(g_OverlayPaths.campathEditorTab==0,"Returning from Path display restores the Campath Path tab");
 buttonInWindow("Add point","HLAE Studio");check(g_Hook_VClient_RenderView.m_CamPath.GetSize()==1,"Overlay captures a full camera key");
 g_MirvTime.Time=12;g_Hook_VClient_RenderView.LastCameraOrigin[0]=200;g_Hook_VClient_RenderView.LastCameraFov=170;buttonInWindow("Add point","HLAE Studio");auto&path=g_Hook_VClient_RenderView.m_CamPath;check(path.GetSize()==2&&path.CanEval(),"Overlay uses custom interpolation with two keys");path.SelectNone();frame();check(widgets.count("Interpolation"),"Shared Inspector shows Path properties when no key is selected");path.SelectAdd(size_t(0),size_t(0));frame();check(widgets.count("Arrival (path seconds)")&&widgets.count("Hold (seconds)"),"Shared Inspector follows the selected keyframe");path.SelectNone();frame();check(!widgets.count("Arrival (path seconds)"),"Deselecting keys returns the shared Inspector to Path context");
 auto beforeInsertChord=path.CaptureState();MirvCampathPreview_SetTime(11);io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_E,true);frame();io.AddKeyEvent(ImGuiKey_E,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);frame();check(path.GetSize()==3&&path.CaptureState().Keys.count(11),"Open editor Ctrl+E inserts at its preview time");HistoryUndo(false);check(path.CaptureState()==beforeInsertChord,"Open editor insertion is undone without changing endpoints");frame();

 auto captured=path.CaptureState();button("Undo");check(path.GetSize()==1,"Overlay undo reverses capture");button("Redo");check(path.CaptureState()==captured,"Overlay redo restores pose and tangent metadata");
 auto beforeProfile=path.CaptureState();button("Interpolation");auto*popup=findActiveComboPopup();check(popup&&popup->Active,"Interpolation chooser opens native ImGui popup");ImVec2 choice(popup->DC.CursorStartPos.x+50,popup->DC.CursorStartPos.y+ImGui::GetTextLineHeightWithSpacing()+ImGui::GetTextLineHeight()/2);frame(choice);frame(choice,true);frame(choice,false);frame();check(path.GetAutoTangentSettings().Method==AutoTangentMethod::CatmullRom,"UI selects whole-path Catmull-Rom");auto profileState=path.CaptureState();button("Undo");check(path.CaptureState()==beforeProfile,"UI profile change undoes atomically");button("Redo");check(path.CaptureState()==profileState,"UI profile change redoes atomically");button("Tension");check(path.GetAutoTangentSettings().Tension>0&&path.GetAutoTangentSettings().Tension<1,"UI tension slider updates live");auto tensionState=path.CaptureState();button("Undo");check(path.CaptureState()==profileState,"Tension drag is one undo step");button("Redo");check(path.CaptureState()==tensionState,"Tension redoes with all channel settings");button("Undo");
 g_ShowSequencer=true;g_ShowCurveEditor=true;g_CurveShow[0]=true;g_CurveShow[3]=true;g_ShowCameraControl=true;g_ShowGizmo=true;g_LastCampathCtx.active=true;g_LastCampathCtx.time=10;g_LastCampathCtx.value=path.GetBegin().GetValue();frame();frame();check(ImGui::GetDrawData()->TotalVtxCount>1000,"Real sequencer, curve editor and gizmo emit geometry with two keys");
 const std::string pathName=g_Hook_VClient_RenderView.m_CamPaths.GetName(0);int motionSpans=0;
 for(const auto&span:spans)if(span.Caption==pathName){++motionSpans;check(span.Begin>=660&&span.End<=792,"Ordinary playback span stops at the last key");}
 check(motionSpans==1,"Single path has one finite playback span");
 path.SetHold(true);frame();int extensions=0;motionSpans=0;for(const auto&span:spans){if(span.Caption==pathName){++motionSpans;check(span.Begin>=660&&span.End<=792,"Endpoint hold does not lengthen the motion span");}if(span.Caption==pathName+" (endpoint hold)"){++extensions;check((span.Color>>24)==80,"Endpoint extension is drawn dimly");}}
 check(extensions==2&&motionSpans==1,"Before/after endpoint holds are distinct from actual travel");path.SetHold(false);frame();
 check(seqEnd==12000&&viewStart==0&&viewEnd==12000,"Timeline uses full demo length instead of current tick");check(sequencerLabels[792]==1,"Initial sequencer label uses classic index");ImGui::TestSetNeoView(100,700);frame();frame();check(!sequencerLabels.count(660)&&sequencerLabels.count(792)&&sequencerLabels[792]==1,"Panning/zooming past the first key never renumbers a visible key");button("Fit demo");check(!SequencerTrackVisible(4,false)&&SequencerTrackVisible(4,true)&&SequencerTrackVisible(5,true),"Empty tracks hide automatically and demo events are visible by default");g_SequencerTracks[4]=1;check(SequencerTrackVisible(4,false),"Track override can reveal an empty row");g_SequencerTracks[4]=-1;auto beforeNav=path.CaptureState();
 ImVec2 seqMouse(seqRect.Min.x+(seqRect.Max.x-seqRect.Min.x)*0.5f,seqRect.Min.y+35);frame(seqMouse);frame(seqMouse,false,4);check(viewEnd-viewStart<12000,"Wheel zooms timeline");
 auto*sequencerWindow=ImGui::FindWindowByName("HLAE Sequencer");
 const float scrollBeforeWheel=sequencerWindow->Scroll.y;
 frame(seqMouse,false,-1);frame(seqMouse,false,1);check(sequencerWindow->Scroll.y==scrollBeforeWheel,"Both wheel directions zoom without scrolling the parent menu");
int previousStart=viewStart;frame(seqMouse,false,0,true);frame(ImVec2(seqMouse.x-100,seqMouse.y),false,0,true);frame(seqMouse);check(viewStart>previousStart,"Middle drag pans timeline");button("Fit demo");check(viewStart==0&&viewEnd==12000,"Fit restores complete demo view");frame(seqMouse);frame(seqMouse,false,100);check(viewEnd>=viewStart&&viewEnd-viewStart<=1,"Timeline extreme zoom remains a valid single-tick view");frame(seqMouse,false,-200);check(viewStart==0&&viewEnd==12000,"Timeline zoom-out clamps to full demo");demo.TotalTicks=600;frame();check(seqEnd==600&&viewStart==0&&viewEnd==600,"Loading shorter demo resets timeline range and view");demo.TotalTicks=12000;frame();
 button("Frame authored");check(viewEnd-viewStart<12000,"Authored framing ignores the full demo range");button("Fit demo");
 ImVec2 graphMouse((graphRect.Min.x+graphRect.Max.x)/2,(graphRect.Min.y+graphRect.Max.y)/2);frame(graphMouse);frame(graphMouse,false,3);check(g_CurveTimeZoom>1,"Wheel zooms graph time");io.AddKeyEvent(ImGuiMod_Ctrl,true);frame(graphMouse,false,2);io.AddKeyEvent(ImGuiMod_Ctrl,false);check(g_CurveValueScale>1,"Ctrl wheel zooms graph values");frame(graphMouse,false,0,true);frame(ImVec2(graphMouse.x-40,graphMouse.y+20),false,0,true);frame();check(g_CurveTimeCenter>0.5&&g_CurveValueOffset>0,"Middle drag pans graph on both axes");check(path.CaptureState()==beforeNav,"Editor navigation leaves camera data untouched");button("Fit graph");check(g_CurveTimeZoom==1&&g_CurveValueScale==1&&g_CurveValueOffset==0,"Fit graph restores all view transforms");
 g_CurveNormalize=false;frame();auto hr=widgets.at("##h1b_0_ch3");ImVec2 handle((hr.Min.x+hr.Max.x)/2,(hr.Min.y+hr.Max.y)/2);frame(handle);frame(handle,true);frame(ImVec2(handle.x,handle.y-20),true);frame(ImVec2(handle.x,handle.y-20),false);frame();auto movedHandle=widgets.at("##h1b_0_ch3");check(std::abs((movedHandle.Min.y+movedHandle.Max.y)/2-(handle.y-20))<1,"Dragging a channel handle follows the pointer on shared value axes");g_CurveNormalize=true;


 // Capturing or editing externally during a key drag must retain the newer edit.
 {
 const auto initial=path.CaptureState();const double clock=g_MirvTime.Time;g_CurveFocusChannel=3;frame();auto r=widgets.at("##curve_key_0_ch3");ImVec2 point((r.Min.x+r.Max.x)/2,(r.Min.y+r.Max.y)/2);frame(point);frame(point,true);g_MirvTime.Time=path.GetUpperBound()+1;io.AddKeyEvent(ImGuiKey_E,true);frame(ImVec2(point.x+20,point.y-10),true);io.AddKeyEvent(ImGuiKey_E,false);check(path.GetSize()==initial.Keys.size()+1,"Capture during a graph-key drag is retained");
 io.AddKeyEvent(ImGuiKey_Escape,true);frame(point,true);check(path.GetSize()==initial.Keys.size()+1,"Escape cannot restore the old key-drag snapshot over a capture");io.AddKeyEvent(ImGuiKey_Escape,false);frame(point,false);SetOpen(false);path.RestoreState(initial);g_MirvTime.Time=clock;SetOpen(true);frame();frame();
 r=widgets.at("##curve_key_0_ch3");point=ImVec2((r.Min.x+r.Max.x)/2,(r.Min.y+r.Max.y)/2);frame(point);frame(point,true);path.SetFov(88);auto external=path.CaptureState();frame(ImVec2(point.x+20,point.y-10),true);check(path.CaptureState()==external,"Same-size external edits invalidate a key drag");frame(point,false);path.RestoreState(initial);FinishEdit();frame();
 r=widgets.at("##curve_key_0_ch3");point=ImVec2((r.Min.x+r.Max.x)/2,(r.Min.y+r.Max.y)/2);frame(point);frame(point,true);frame(ImVec2(point.x+10,point.y-10),true);FinishEdit();const auto interrupted=path.CaptureState();frame(ImVec2(point.x+30,point.y-30),true);check(path.CaptureState()==interrupted,"Focus/menu handoff ends a key drag before further mouse updates");frame(point,false);path.RestoreState(initial);FinishEdit();frame();
 }
 auto beforeKeyDrag=path.CaptureState();g_CurveFocusChannel=3;frame();auto kr=widgets.at("##curve_key_0_ch3");ImVec2 keyPoint((kr.Min.x+kr.Max.x)/2,(kr.Min.y+kr.Max.y)/2);frame(keyPoint);frame(keyPoint,true);frame(ImVec2(keyPoint.x+25,keyPoint.y-15),true);frame(ImVec2(keyPoint.x+25,keyPoint.y-15),true);auto movedNode=widgets.at("##curve_key_0_ch3");check(std::abs((movedNode.Min.x+movedNode.Max.x)/2-keyPoint.x-25)<1&&std::abs((movedNode.Min.y+movedNode.Max.y)/2-keyPoint.y+15)<1,"Graph key follows the pointer on both axes using a fixed transform");frame(ImVec2(keyPoint.x+25,keyPoint.y-15),false);frame();check(path.GetBegin().GetTime()>beforeKeyDrag.Keys.begin()->first&&path.GetBegin().GetValue().Fov>beforeKeyDrag.Keys.begin()->second.Fov,"Dragging graph key edits time and its focused value");HistoryUndo(false);check(path.CaptureState().Keys.begin()->first==beforeKeyDrag.Keys.begin()->first,"Graph drag undoes as a single edit");path.RestoreState(beforeKeyDrag);FinishEdit();frame();
 MirvCampathPreview_SetTime(11);check(MirvCampathPreview_IsActive()&&std::abs(input.Pose[0]-path.Eval(11).X)<0.001,"GUI uses native preview controller and evaluator");g_CurveFocusChannel=-1;float px,py,pz,pa,pb,pc,pf;applyPreviewView(px,py,pz,pa,pb,pc,pf);check(std::abs(px-path.Eval(11).X)<0.001&&input.MovementClears>0,"Rendering uses the shared preview pose after free-camera movement and smoothing");auto beforeInsert=path.CaptureState();std::vector<CamPathValue> samples;for(int i=0;i<=100;++i)samples.push_back(path.Eval(10+i/50.0));button("Insert keyframe at preview");check(path.GetSize()==3,"Insert button subdivides at shared preview cursor");for(int i=0;i<=100;++i)check(std::abs(path.Eval(10+i/50.0).X-samples[i].X)<1e-6,"UI insertion preserves existing path shape");HistoryUndo(false);check(path.GetSize()==2,"UI insertion uses shared undo");check(MirvCampathPreview_IsActive()&&MirvCampathPreview_GetTime()==11,"Undo leaves preview navigation unchanged");SetOpen(false);check(MirvCampathPreview_IsActive(),"Closing overlay retains native preview");SetOpen(true);check(MirvCampathPreview_IsActive(),"Reopening overlay shows the existing preview");MirvCampathPreview_SetActive(false);path.RestoreState(beforeInsert);FinishEdit();frame();
 path.SelectNone();path.SelectAdd(size_t(0),size_t(0));path.SetTangentMode(CamPath::CH_X,true,true,CamPath::TM_FREE);path.SetTangent(CamPath::CH_X,true,true,7,7);frame();auto edited=path.CaptureState();HistoryUndo(false);check(!(path.CaptureState()==edited),"Curve edit enters shared history");HistoryUndo(true);check(path.CaptureState()==edited,"Curve metadata redoes");


 path.SelectAll();frame();frame();check(timelineSelected==(int)path.GetSize(),"Native / graph select-all is reflected by the sequencer");
  {
   const auto beforeSelectionDrag=path.CaptureState();
   check(beforeSelectionDrag.Keys.size()==2&&sequencerKeyPoints.count(660)&&sequencerKeyPoints.count(792),"Selected-key drag test has both authored keyframe hit points");
   const ImVec2 selectedKeyPoint=sequencerKeyPoints.at(792);
   ImGui::SetWindowFocus("HLAE Sequencer");
   frame(selectedKeyPoint);frame(selectedKeyPoint,true);frame(selectedKeyPoint,true);
   const ImVec2 dragTarget(selectedKeyPoint.x+20,selectedKeyPoint.y);
   frame(dragTarget,true);frame(dragTarget,false);frame();frame();
   const auto afterSelectionDrag=path.CaptureState();
   auto beforeKey=beforeSelectionDrag.Keys.begin(),afterKey=afterSelectionDrag.Keys.begin();
   const double firstDelta=afterKey->first-beforeKey->first;
   ++beforeKey;++afterKey;
   const double secondDelta=afterKey->first-beforeKey->first;
   check(firstDelta>1e-6&&std::abs(firstDelta-secondDelta)<1e-6,"Dragging one already-selected keyframe moves the complete group without changing relative timing");
   check(timelineSelected==(int)path.GetSize(),"Dragging one selected keyframe preserves the full multi-selection");
   path.RestoreState(beforeSelectionDrag);FinishEdit();frame();frame();
  }
path.SelectNone();frame();frame();check(timelineSelected==0,"Clearing native selection clears timeline highlights");
 // Unsupported handles must not pretend to edit Linear/Classic evaluation.
 auto graphBaseline=path.CaptureState();path.PositionInterpMethod_set(CamPath::DI_LINEAR);path.FovInterpMethod_set(CamPath::DI_LINEAR);path.RotationInterpMethod_set(CamPath::QI_SLINEAR);frame();check(!widgets.count("##h1b_0_ch0")&&!widgets.count("##h1b_0_ch3"),"Linear channels expose no inactive custom handles");path.RestoreState(graphBaseline);FinishEdit();frame();
 // Escape restores the whole drag and does not reapply it on release.
 g_CurveFocusChannel=3;ImGui::SetWindowFocus("Campath Graph");frame();auto cancelBaseline=path.CaptureState();auto cancelRect=widgets.at("##curve_key_0_ch3");ImVec2 cancelPoint((cancelRect.Min.x+cancelRect.Max.x)/2,(cancelRect.Min.y+cancelRect.Max.y)/2);frame(cancelPoint);frame(cancelPoint,true);frame(ImVec2(cancelPoint.x+15,cancelPoint.y-10),true);check(!(path.CaptureState()==cancelBaseline),"Graph drag changes a pose before cancellation");io.AddKeyEvent(ImGuiKey_Escape,true);frame(ImVec2(cancelPoint.x+15,cancelPoint.y-10),true);check(path.CaptureState()==cancelBaseline,"Escape cancels the authoring drag exactly");io.AddKeyEvent(ImGuiKey_Escape,false);frame(ImVec2(cancelPoint.x+15,cancelPoint.y-10),false);frame();check(path.CaptureState()==cancelBaseline,"Releasing a cancelled drag does not apply stale edits");g_CurveFocusChannel=-1;

 auto popupState=path.CaptureState();ImGui::SetWindowFocus("Campath Graph");frame();auto popupRect=widgets.at("##curve_key_0_ch3");ImVec2 popupPoint((popupRect.Min.x+popupRect.Max.x)/2,(popupRect.Min.y+popupRect.Max.y)/2);frame(popupPoint);frame(popupPoint,false,0,false,true);frame(popupPoint);check(g_CurveCtxKeyIndex==0,"Graph context menu captures a concrete key");HistoryUndo(false);frame();frame();check(g_CurveCtxKeyIndex<0,"Undo invalidates the old graph key menu");path.RestoreState(popupState);FinishEdit();frame();
 // The seek controller applies its policy after arrival, even without preview.
 const double previousTime=g_MirvTime.Time;check(MirvCampathPreview_SetSeekOptions(0,0),"Default seek mode freezes with timescale zero");int from=int(g_MirvTime.Time*66),target=from+132;check(MirvCampathPreview_SeekTick(target),"Seeking works independently of preview");check(commands.back().find(" 0 1")!=std::string::npos,"Engine seek pauses at arrival before post-seek policy");size_t pendingCommands=commands.size();MirvCampathPreview_Update();check(commands.size()==pendingCommands,"After-seek behavior waits for the target");g_MirvTime.Time=target/66.0;MirvCampathPreview_Update();check(commands.back()=="demo_timescale 0;demo_resume","Timescale is set before resuming at the target");check(MirvCampathPreview_SetSeekOptions(1,0)&&MirvCampathPreview_SeekTick(target-66),"Backward seeks accept pause mode");g_MirvTime.Time=(target-66)/66.0;MirvCampathPreview_Update();check(commands.back()=="demo_timescale 1;demo_pause","Pause behavior is applied after a backward seek");check(MirvCampathPreview_SetSeekOptions(2,0)&&MirvCampathPreview_SeekTick(target),"Continue behavior can be selected");g_MirvTime.Time=target/66.0;MirvCampathPreview_Update();check(commands.back()=="demo_timescale 1;demo_resume","Continue resumes normal playback");check(!MirvCampathPreview_SetSeekOptions(0,std::numeric_limits<double>::quiet_NaN())&&!MirvCampathPreview_SetSeekOptions(3,0),"Invalid seek options preserve the current policy");MirvCampathPreview_SetSeekOptions(0,0);g_MirvTime.Time=previousTime;

 MirvCampathPreview_SetTime(11);size_t beforeCtrl=commands.size();io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_RightCtrl,true);frame();check(commands.size()==beforeCtrl,"Right Ctrl waits for release before seeking");io.AddKeyEvent(ImGuiKey_RightCtrl,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);frame();check(commands.size()==beforeCtrl+1&&commands.back().find("demo_gototick")!=std::string::npos,"Right Ctrl alone seeks despite ImGui's mirrored modifier event");g_MirvTime.Time=11;MirvCampathPreview_Update();g_MirvTime.Time=previousTime;MirvCampathPreview_SetActive(false);
 // Numeric indices and full text share the same layout policy.
 AfxHookSource::CampathLabelLayout::Reset();check(AfxHookSource::CampathLabelLayout::PlaceWorldLabel(100,100,0,0,18)==0,"First world label keeps its anchor");check(std::abs(AfxHookSource::CampathLabelLayout::PlaceWorldLabel(100,100,0,0,18)-1.35f)<1e-6,"Coincident anchors share a fixed world stack");check(std::abs(AfxHookSource::CampathLabelLayout::PlaceWorldLabel(100,100,0,0,18)-2.7f)<1e-6,"Third coincident anchor occupies the next world row");check(AfxHookSource::CampathLabelLayout::PlaceWorldLabel(100,200,0,0,18)==0,"Unrelated world positions cannot displace one another");check(AfxHookSource::CampathLabelLayout::PlaceWorldLabel(100,100,100,0,18)==0,"A different depth does not reserve a stack slot at this anchor");check(AfxHookSource::CampathLabelLayout::PlaceWorldLabel(0,0,0,0,0)==-1,"Invalid world-label scale is rejected");

 auto folder=RecoveryDirectory()/"path-folder";std::filesystem::create_directories(folder);g_ShowSequencer=g_ShowGizmo=g_ShowCameraControl=false;frame();frame();
 button("Project tools");button("Campath files");button("Choose path folder...");check(s_campathFolderDialog.IsOpened(),"Campath exposes an explicit save folder chooser");s_campathFolderDialog.SetDirectory(folder);frame();io.AddKeyEvent(ImGuiKey_Enter,true);frame();io.AddKeyEvent(ImGuiKey_Enter,false);frame();check(s_campathSaveDialog.GetDirectory()==folder&&g_OverlayPaths.campathDir==folder.string(),"Folder selection updates path save directory and persisted preference");
 button("Save path as");check(s_campathSaveDialog.IsOpened()&&s_campathSaveDialog.GetDirectory()==folder,"Save as opens in the chosen directory");s_campathSaveDialog.Close();frame();OverlayPaths_ReadLine(nullptr,nullptr,&g_OverlayPaths,("CampathDir="+folder.string()).c_str());check(s_campathOpenDialog.GetDirectory()==folder&&s_campathSaveDialog.GetDirectory()==folder,"Reloading saved settings applies the path directory to both browsers");resourceButton("Campath");
 {auto before=path.CaptureState();advancedfx::SceneCache::Frame sample;sample.DemoTime=5;sample.ClientTime=123.0;advancedfx::SceneCache::Entity e;e.Identity=42;sample.Entities.push_back(e);g_SceneCache.Clear();check(g_SceneCache.Append(sample),"Scene cache accepts an observed timestamp pair");g_SceneCursor=5;g_ScenePreview=true;check(PreviewCapture(false),"Scene preview capture succeeds with coverage");check(path.CaptureState().Keys.count(123.0-path.GetOffset())==1,"Scene capture uses cached client time rather than paused demo time");g_SceneCursor=6;check(!PreviewCapture(false),"Missing cache coverage cannot silently capture at live time");g_ScenePreview=false;g_SceneCache.Clear();path.RestoreState(before);FinishEdit();}
 auto&document=g_Hook_VClient_RenderView.m_CamPaths;auto oldCount=document.GetCount();g_ShowSequencer=g_ShowGizmo=g_ShowCameraControl=false;frame();frame();button("Duplicate path");check(document.GetCount()==oldCount+1&&document.GetActive()==oldCount&&path.GetSize()==2,"Duplicate button creates a named ordinary native path");check(document.IsMuted(oldCount),"UI duplicates start muted");g_ShowSequencer=true;g_SequencerPathMode=0;frame();frame();check(!timelineInWindow(document.GetName(0).c_str(),"HLAE Sequencer"),"Active-path view hides reference paths by default");g_SequencerPathMode=2;g_ShowSequencer=true;frame();frame();check(timelineInWindow("Playback / cuts","HLAE Sequencer")&&timelineInWindow((document.GetName(oldCount)+" (editing)").c_str(),"HLAE Sequencer")&&timelineInWindow(document.GetName(0).c_str(),"HLAE Sequencer"),"Collection timeline shows named editing/reference tracks and playback cuts");check(widgetInWindow("Paths##collapse","HLAE Sequencer"),"Multiple visible paths share the same collapsible hierarchy");groupDisclosure("Paths##collapse",g_SequencerPathsOpen);check(!g_SequencerPathsOpen&&!timelineInWindow((document.GetName(oldCount)+" (editing)").c_str(),"HLAE Sequencer"),"Collapsing Paths hides its child tracks");groupDisclosure("Paths##collapse",g_SequencerPathsOpen);check(g_SequencerPathsOpen,"Paths expand through the existing group control");g_ShowSequencer=false;button("Undo");check(document.GetCount()==oldCount,"Creating a path undoes across the document");button("Redo");check(document.GetCount()==oldCount+1,"Named path creation redoes");button("Undo");check(document.IsDirty(),"Unsaved camera edits are marked dirty");SetOpen(false);check(std::filesystem::exists(g_RecoveryFile),"Closing overlay writes recoverable work without marking it saved");SetOpen(true);auto save=RecoveryDirectory()/"test-collection.xml";check(SaveDocument(save.wstring().c_str(),true)&&!document.IsDirty(),"Saving all updates the document savepoint");auto saved=path.CaptureState();
 g_Autosave=true;size_t cleanWrites=recoveryWrites,cleanRemoves=recoveryRemoves;
 for(int i=0;i<50;++i){g_RecoveryNextSave=0;UpdateRecovery(false);}
 check(recoveryWrites==cleanWrites&&recoveryRemoves==cleanRemoves,"Clean idle intervals perform no recovery I/O");g_Autosave=false;
 BeginEdit();path.SelectNone();path.SetFov(70);FinishEdit();check(document.IsDirty(),"Editing after save marks the document dirty");
 g_Autosave=true;g_RecoveryNextSave=0;UpdateRecovery(false);const size_t firstRecovery=recoveryWrites;check(firstRecovery==cleanWrites+1&&g_RecoveryWritten,"Dirty work writes one recovery snapshot");
 for(int i=0;i<50;++i){g_RecoveryNextSave=0;UpdateRecovery(false);}
 check(recoveryWrites==firstRecovery,"Unchanged dirty work is not serialized again on idle intervals");
 path.SelectAll();g_RecoveryNextSave=0;UpdateRecovery(false);check(recoveryWrites==firstRecovery,"Selection changes do not rewrite recovery data");
 path.SetFov(71);g_RecoveryNextSave=0;UpdateRecovery(false);check(recoveryWrites==firstRecovery+1,"New camera edits refresh recovery on the next interval");g_Autosave=false;
 check(LoadDocument(save.wstring().c_str(),true)&&path.CaptureState().Keys==saved.Keys,"Document load uses the same named paths");check(!g_RecoveryCandidates.empty(),"Loading another document retains a backup of prior unsaved work");std::filesystem::remove(save);
 {
  const auto compact=CalculateStudioWindowSizing(ImVec2(10,20),ImVec2(640,480));
  const auto normal=CalculateStudioWindowSizing(ImVec2(0,0),ImVec2(1600,1000));
  const auto compactFloating=CalculateOverlayFloatingWindowSizing(
      ImVec2(10,20),ImVec2(640,480),ImVec2(30,40),ImVec2(900,520),
      ImVec2(600,320),ImVec2(20,20));
  check(compactFloating.Position.x>=10&&compactFloating.Position.y>=20&&
        compactFloating.Position.x+compactFloating.InitialSize.x<=650&&
        compactFloating.Position.y+compactFloating.InitialSize.y<=500&&
        compactFloating.Position.x+compactFloating.MaxSize.x<=650&&
        compactFloating.Position.y+compactFloating.MaxSize.y<=500&&
        compactFloating.MinSize.x<=compactFloating.InitialSize.x&&
        compactFloating.MinSize.y<=compactFloating.InitialSize.y,
        "Floating editor windows shrink and keep resize bounds inside compact viewports");
  check(compact.Position.x>=10&&compact.Position.y>=20&&compact.Position.x+compact.InitialSize.x<=650&&compact.Position.y+compact.InitialSize.y<=500&&compact.Position.x+compact.MaxSize.x<=650&&compact.Position.y+compact.MaxSize.y<=500&&compact.MinSize.x<=compact.InitialSize.x&&compact.MinSize.y<=compact.InitialSize.y&&compact.InitialSize.x<=compact.MaxSize.x&&compact.InitialSize.y<=compact.MaxSize.y,"Studio window sizing and constraints fit compact game viewports");
  check(normal.InitialSize.x==1120&&normal.InitialSize.y==740&&normal.MinSize.x==680&&normal.MinSize.y==420,"Studio retains its intended first-use size on normal viewports");
 }
 g_Docking=true;io.ConfigFlags|=ImGuiConfigFlags_DockingEnable;g_OverlayPaths.studioDockLayoutVersion=0;frame();frame();
  auto *studioDock=ImGui::FindWindowByName("HLAE Studio");auto *sequencerDock=ImGui::FindWindowByName("HLAE Sequencer");auto *graphDock=ImGui::FindWindowByName("Campath Graph");auto *inspectorDock=ImGui::FindWindowByName("HLAE Inspector");
  check(studioDock&&sequencerDock&&graphDock&&inspectorDock&&studioDock->DockId&&sequencerDock->DockId&&graphDock->DockId&&inspectorDock->DockId,"Studio, Sequencer, Campath Graph and Inspector dock into the default editor workspace");
  check(StudioDockspaceFlagsForInteraction(false,false)==ImGuiDockNodeFlags_PassthruCentralNode,"Idle dockspace passes gameplay input through its empty center");
  check(StudioDockspaceFlagsForInteraction(true,false)==ImGuiDockNodeFlags_None,"Dockspace accepts a drop into an empty center while a window is dragged");
  check(StudioDockspaceFlagsForInteraction(false,true)==ImGuiDockNodeFlags_None,"Empty-center dock target stays active on the mouse-release frame");
  auto dockRoot=[](ImGuiDockNode*node){while(node&&node->ParentNode)node=node->ParentNode;return node;};
  check(studioDock&&sequencerDock&&graphDock&&inspectorDock&&studioDock->DockNode&&sequencerDock->DockNode&&graphDock->DockNode&&inspectorDock->DockNode&&dockRoot(studioDock->DockNode)==dockRoot(sequencerDock->DockNode)&&dockRoot(studioDock->DockNode)==dockRoot(graphDock->DockNode)&&dockRoot(studioDock->DockNode)==dockRoot(inspectorDock->DockNode),"Docked editor windows share the same viewport dockspace root");
  check(g_OverlayPaths.studioDockLayoutVersion==4,"Default dock layout initializes once using the current layout version");
  check(ImGui::GetDrawData()->TotalVtxCount>0,"Docked workspace renders through the same UI");
  // Exercise changing the selected tab, not merely building the initial dock tree.
  auto focusDockWindow=[&](ImGuiWindow *target,const char *name,const char *message){
   check(target&&target->DockNode,"Dock-tab switch target exists");
   ImGui::SetWindowFocus(name);
   frame();
   check(target->DockNode&&target->DockNode->VisibleWindow==target,message);
  };
  focusDockWindow(graphDock,"Campath Graph","Selecting Campath Graph activates its dock tab");
  focusDockWindow(studioDock,"HLAE Studio","Switching back to HLAE Studio activates its dock tab");
  // Also use the actual tab hit rectangles so this exercises mouse selection,
  // not just the programmatic focus path.
  auto clickDockWindow=[&](ImGuiWindow *target,const char *message){
   check(target&&target->DockNode&&target->DockTabItemRect.GetWidth()>0&&target->DockTabItemRect.GetHeight()>0,
         "Dock-tab hit rectangle is available");
   const ImVec2 point=target->DockTabItemRect.GetCenter();
   frame(point,false);frame(point,true);frame(point,false);frame();
   check(target->DockNode&&target->DockNode->VisibleWindow==target,message);
  };
  clickDockWindow(graphDock,"Clicking the Campath Graph tab selects it");
  clickDockWindow(studioDock,"Clicking the HLAE Studio tab selects it");
  // Recreate the reported Graph/Sequencer tab group and switch both ways.
  ImGui::DockBuilderDockWindow("Campath Graph",sequencerDock->DockId);
  frame();
  check(graphDock->DockId==sequencerDock->DockId,"Campath Graph can join the Sequencer tab group");
  focusDockWindow(graphDock,"Campath Graph","Selecting Campath Graph in the Sequencer group succeeds");
  focusDockWindow(sequencerDock,"HLAE Sequencer","Switching back to the Sequencer tab succeeds");
  focusDockWindow(graphDock,"Campath Graph","Switching to Graph again succeeds");
  clickDockWindow(sequencerDock,"Clicking the Sequencer tab selects it");
  clickDockWindow(graphDock,"Clicking the Graph tab selects it");
  g_Docking=false;g_ShowSequencer=g_ShowCameraControl=g_ShowGizmo=false;frame();frame();

 g_ShowCurveEditor=false;SetOpen(false);g_MirvTime.Time=14;check(MirvCampathPreview_SetActive(true),"Preview enters for shortcut editing");auto keyCount=path.GetSize();check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,'E',0)&&path.GetSize()==keyCount+1,"E captures a full camera key at demo time");MirvCampathPreview_KeyEvent(WM_KEYDOWN,'E',1LL<<30);check(path.GetSize()==keyCount+1,"Holding capture does not repeatedly overwrite keys");MirvCampathPreview_KeyEvent(WM_KEYUP,'E',0);HistoryUndo(false);check(path.GetSize()==keyCount,"Keyboard capture uses the same undo history");controlHeld=true;check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,'A',0),"Ctrl+A belongs to preview selection");MirvCampathPreview_KeyEvent(WM_KEYUP,'A',0);for(auto it=path.GetBegin();it!=path.GetEnd();++it)check(it.GetValue().Selected,"Ctrl+A selects every native key");controlHeld=false;path.SelectNone();path.SelectAdd(size_t(0),size_t(0));g_MirvTime.Time=11.5;check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,'Y',0),"Y captures a hold release");MirvCampathPreview_KeyEvent(WM_KEYUP,'Y',0);check(path.GetBegin().GetValue().HoldDuration==1.5,"Hold release captures current demo time");shiftHeld=true;MirvCampathPreview_KeyEvent(WM_KEYDOWN,'Y',0);MirvCampathPreview_KeyEvent(WM_KEYUP,'Y',0);shiftHeld=false;check(path.GetBegin().GetValue().HoldDuration==0,"Shift+Y clears the selected hold");controlHeld=shiftHeld=true;MirvCampathPreview_KeyEvent(WM_KEYDOWN,'A',0);MirvCampathPreview_KeyEvent(WM_KEYUP,'A',0);controlHeld=shiftHeld=false;check(commands.back().find("mirv_campath edit anchor #0 current")!=std::string::npos,"Anchor shortcut reuses HLAE's existing command");size_t beforeChord=commands.size();controlHeld=true;MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RCONTROL,0);MirvCampathPreview_KeyEvent(WM_KEYDOWN,'Z',0);MirvCampathPreview_KeyEvent(WM_KEYUP,'Z',0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RCONTROL,0);controlHeld=false;check(commands.size()==beforeChord,"Using Right Ctrl for undo does not seek");HistoryUndo(true);MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_CONTROL,1LL<<24);check(commands.size()==beforeChord,"Native Right Ctrl also waits for release");MirvCampathPreview_KeyEvent(WM_KEYUP,VK_CONTROL,1LL<<24);check(commands.size()==beforeChord+1&&commands.back().find("demo_gototick")!=std::string::npos,"Extended Win32 Ctrl events trigger the same seek");g_MirvTime.Time=MirvCampathPreview_GetTime()+path.GetOffset();MirvCampathPreview_Update();MirvCampathPreview_SetActive(false);g_MirvTime.Time=previousTime;SetOpen(true);frame();frame();

 // New editing controls use the actual graph and native evaluator.
 auto editorBefore=path.CaptureState();
 g_ShowCurveEditor=true;g_ShowCameraControl=false;g_ShowGizmo=false;g_CurveFocusChannel=0;g_CurveShow[0]=true;g_CurveShow[3]=false;g_ModifierRangeTool=false;
 io.DisplaySize=ImVec2(1600,1400);ImGui::SetWindowPos("Campath Graph",ImVec2(20,50),ImGuiCond_Always);ImGui::SetWindowSize("Campath Graph",ImVec2(1000,1000),ImGuiCond_Always);ImGui::SetWindowFocus("Campath Graph");
 path.Clear();path.PositionInterpMethod_set(CamPath::DI_CUSTOM);path.RotationInterpMethod_set(CamPath::QI_CUSTOM);path.FovInterpMethod_set(CamPath::DI_CUSTOM);
 path.Add(10,CamPathValue(0,0,0,0,0,0,90));path.Add(11,CamPathValue(50,0,0,0,20,0,90));path.Add(12,CamPathValue(100,0,0,0,40,0,90));FinishEdit();frame();frame();
 check(widgets.count("Frame selected")&&widgets.count("Delete selected keys")&&widgets.count("Rotation"),"Graph exposes framing, deletion and explicit rotation mode");check(widgetOwners.at("Fit graph").find("campath_graph_view_controls")!=std::string::npos&&widgetOwners.at("Normalized").find("campath_graph_view_controls")!=std::string::npos,"Graph view controls live in the dedicated side rail");check(graphRect.Max.x-graphRect.Min.x>300.0f,"Graph canvas retains a broad main editing area beside the controls");
  const float graphWidthBeforeSplitter=graphRect.Max.x-graphRect.Min.x;ImGui::SetWindowFocus("Campath Graph");frame();auto splitterRect=widgets.at("##campath_graph_splitter");ImVec2 splitterPoint((splitterRect.Min.x+splitterRect.Max.x)/2,(splitterRect.Min.y+splitterRect.Max.y)/2);frame(splitterPoint);frame(splitterPoint,true);frame(ImVec2(splitterPoint.x+32,splitterPoint.y),true);frame(ImVec2(splitterPoint.x+32,splitterPoint.y),false);frame();check(graphRect.Max.x-graphRect.Min.x<graphWidthBeforeSplitter-20.0f,"Dragging the graph side-rail splitter reallocates width to the canvas");

 // Box selection retains distinct channels, not just whole-pose selected flags.
 auto crossScene=path.CaptureState();auto crossKeys=crossScene.Keys;crossKeys.at(10).Fov=20;crossKeys.at(11).Fov=80;crossKeys.at(12).Fov=20;for(auto&key:crossKeys)key.second.Selected=false;path.ReplaceKeys(crossKeys);g_GraphChannels.clear();g_GraphSelectionRevision=~0ull;FinishEdit();
 g_CurveFocusChannel=-1;g_CurveNormalize=false;for(auto&show:g_CurveShow)show=false;g_CurveShow[0]=g_CurveShow[3]=true;frame();frame();button("Fit graph");frame();
 auto x1=widgets.at("##curve_key_1_ch0"),x2=widgets.at("##curve_key_2_ch0");ImVec2 boxA(x1.Min.x-10,x2.Min.y-10),boxB(x2.Max.x+10,x1.Max.y+10);
 frame(boxA);frame(boxA,true);frame(boxB,true);frame(boxB,false);frame();if(!(GraphChannelSelected(11,0)&&GraphChannelSelected(11,3)&&GraphChannelSelected(12,0)&&!GraphChannelSelected(12,3)&&!GraphChannelSelected(10,0))){std::cerr<<"box "<<boxA.x<<","<<boxA.y<<" -> "<<boxB.x<<","<<boxB.y<<" graph "<<graphRect.Min.x<<","<<graphRect.Min.y<<" - "<<graphRect.Max.x<<","<<graphRect.Max.y<<"\n";for(auto&e:g_GraphChannels)std::cerr<<e.first<<":"<<e.second<<" ";std::cerr<<"\n";}
 check(GraphChannelSelected(11,0)&&GraphChannelSelected(11,3)&&GraphChannelSelected(12,0)&&!GraphChannelSelected(12,3)&&!GraphChannelSelected(10,0),"One box selects different key/channel pairs without selecting unrelated curves");
 auto crossBefore=path.CaptureState();auto crossHandle=widgets.at("##h2b_0_ch0");ImVec2 crossPoint((crossHandle.Min.x+crossHandle.Max.x)/2,(crossHandle.Min.y+crossHandle.Max.y)/2);
 io.AddKeyEvent(ImGuiMod_Shift,true);frame(crossPoint);frame(crossPoint,true);check(g_TangentDrag.Handles.size()==3,"Shift-drag captures selected handles across multiple channels");frame({crossPoint.x-15,crossPoint.y-12},true);frame({crossPoint.x-15,crossPoint.y-12},false);io.AddKeyEvent(ImGuiMod_Shift,false);frame();
 auto crossAfter=path.CaptureState();check(crossAfter.Keys.at(11).TxWIn>1&&crossAfter.Keys.at(11).TfovWIn>1&&crossAfter.Keys.at(12).TxWIn>1,"All selected channel handles move together");check(crossAfter.Keys.at(12).TfovWIn==crossBefore.Keys.at(12).TfovWIn&&crossAfter.Keys.at(12).TfovModeIn==crossBefore.Keys.at(12).TfovModeIn&&crossAfter.Keys.at(10)==crossBefore.Keys.at(10),"Unselected channels and keys retain their handles");HistoryUndo(false);check(path.CaptureState()==crossBefore,"A multi-channel box-selected handle drag undoes in one step");HistoryUndo(true);check(path.CaptureState()==crossAfter,"Multi-channel handle edits redo atomically");
 path.RestoreState(crossScene);g_GraphChannels.clear();g_GraphSelectionRevision=~0ull;g_CurveFocusChannel=0;g_CurveNormalize=true;g_CurveShow[3]=false;FinishEdit();frame();frame();
 // Group handles use a frozen transform and preserve the selection.
 path.SelectAll();FinishEdit();frame();frame();auto beforeGroup=path.CaptureState();auto groupRect=widgets.at("##h1b_0_ch0");ImVec2 groupPoint((groupRect.Min.x+groupRect.Max.x)/2,(groupRect.Min.y+groupRect.Max.y)/2);
 io.AddKeyEvent(ImGuiMod_Shift,true);frame(groupPoint);frame(groupPoint,true);const auto groupRevision=path.GetRevision();frame({groupPoint.x+15,groupPoint.y-20},true);
 check(path.GetRevision()==groupRevision+1,"A group handle move emits one native notification per frame");
 const auto stationaryRevision=path.GetRevision();frame({groupPoint.x+15,groupPoint.y-20},true);check(path.GetRevision()==stationaryRevision,"A stationary held group handle does not repeat edits");auto groupState=path.CaptureState();auto groupKey=groupState.Keys.begin();check(groupKey->second.Selected&&groupKey->second.TxWOut>1&&groupKey->second.TxModeOut==CamPath::TM_FREE,"Shift-drag moves the first selected outgoing handle");++groupKey;check(groupKey->second.Selected&&groupKey->second.TxWOut>1&&groupKey->second.TxModeOut==CamPath::TM_FREE,"Shift-drag moves matching handles on other selected keys");++groupKey;check(groupKey->second==beforeGroup.Keys.rbegin()->second,"A selected endpoint without that handle stays intact");
 frame({groupPoint.x+15,groupPoint.y-20},false);io.AddKeyEvent(ImGuiMod_Shift,false);frame();auto afterGroup=path.CaptureState();HistoryUndo(false);check(path.CaptureState()==beforeGroup,"Group handle drag is one undo step");HistoryUndo(true);check(path.CaptureState()==afterGroup,"Group handle drag redoes together");HistoryUndo(false);frame();frame();
 double slope0,weight0,slope1,weight1;path.GetTangent(CamPath::CH_X,0,true,slope0,weight0);path.GetTangent(CamPath::CH_X,1,true,slope1,weight1);groupRect=widgets.at("##h1b_0_ch0");groupPoint={(groupRect.Min.x+groupRect.Max.x)/2,(groupRect.Min.y+groupRect.Max.y)/2};
 io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiMod_Shift,true);frame(groupPoint);frame(groupPoint,true);frame({groupPoint.x+20,groupPoint.y+25},true);double newSlope,newWeight;path.GetTangent(CamPath::CH_X,0,true,newSlope,newWeight);check(std::abs(newSlope-slope0)<1e-8&&newWeight>weight0,"Ctrl+Shift adjusts group length while retaining the first slope");path.GetTangent(CamPath::CH_X,1,true,newSlope,newWeight);check(std::abs(newSlope-slope1)<1e-8&&newWeight>weight1,"Length-only control also preserves other selected slopes");
 io.AddKeyEvent(ImGuiKey_Escape,true);frame(groupPoint,true);check(path.CaptureState()==beforeGroup,"Escape restores every handle in a group drag");io.AddKeyEvent(ImGuiKey_Escape,false);frame(groupPoint,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddKeyEvent(ImGuiMod_Shift,false);frame();
 groupRect=widgets.at("##h1b_0_ch0");groupPoint={(groupRect.Min.x+groupRect.Max.x)/2,(groupRect.Min.y+groupRect.Max.y)/2};io.AddKeyEvent(ImGuiMod_Shift,true);frame(groupPoint);frame(groupPoint,true);frame({groupPoint.x+15,groupPoint.y-10},true);SetMouseLook(true);auto handoffState=path.CaptureState();check(g_TangentDrag.Handles.empty(),"Freecam handoff clears pending group handle input");SetMouseLook(false);frame(groupPoint,true);check(path.CaptureState()==handoffState,"Held mouse after handoff cannot replay a stale tangent drag");frame(groupPoint,false);io.AddKeyEvent(ImGuiMod_Shift,false);frame();HistoryUndo(false);frame();

 g_CurveLocked[0]=true;g_LockKeyTimes=true;auto lockedRect=widgets.at("##curve_key_1_ch0");ImVec2 lockedPoint((lockedRect.Min.x+lockedRect.Max.x)/2,(lockedRect.Min.y+lockedRect.Max.y)/2);
 frame(lockedPoint);frame(lockedPoint,true);frame(ImVec2(lockedPoint.x+30,lockedPoint.y-20),true);frame(ImVec2(lockedPoint.x+30,lockedPoint.y-20),false);frame();
 auto lockedKeys=path.CaptureState().Keys;check(lockedKeys.count(11)&&lockedKeys.at(11).X==50,"Channel and time locks protect graph drags");g_CurveLocked[0]=false;g_LockKeyTimes=false;
 path.SelectNone();path.SelectAdd(size_t(1),size_t(1));FinishEdit();frame();button("Frame selected");check(g_CurveTimeZoom>1,"Frame selected zooms to native selection");button("Fit graph");
 const auto beforeDelete=path.CaptureState();button("Delete selected keys");check(path.GetSize()==2,"Graph deletes selected native keys");HistoryUndo(false);check(path.CaptureState()==beforeDelete,"Graph deletion has one exact undo");frame();frame();
 path.SelectNone();SetEditorInspectorContext(0);frame();frame();
 ensureHeaderOpenInWindow("Travel speed / distance timing","##speed_profile","HLAE Inspector");
 check(widgetInWindow("Ease start / end","HLAE Inspector"),"Speed shaping controls are visible in the Path Inspector");buttonInWindow("Ease start / end","HLAE Inspector");check(path.GetDistanceTiming()&&path.GetSpeedProfile().size()==4,"Speed preset performs native whole-path retiming");
 HistoryUndo(false);frame();
 ensureHeaderOpenInWindow("Range modifiers","Draw modifier range","HLAE Inspector");
 g_ModifierBegin=10;g_ModifierEnd=12;
 check(widgetInWindow("Add noise to range","HLAE Inspector"),"Range modifier controls are visible in the Path Inspector");const auto noiseBase=path.CaptureState().Keys;buttonInWindow("Add noise to range","HLAE Inspector");
 check(path.GetModifiers().size()==1&&path.CaptureState().Keys==noiseBase,"Adding graph noise preserves authored keys");check(std::abs(path.Eval(10.8).X-path.EvalUnmodified(10.8).X)>0.001,"Graph modifier affects native playback");
 scrollWidgetIntoView("Range modifiers");buttonInWindow("Range modifiers","HLAE Inspector");frame();frame();
 auto fadeRect=widgets.at("##modifier_edge_0_2");ImVec2 fadePoint((fadeRect.Min.x+fadeRect.Max.x)/2,(fadeRect.Min.y+fadeRect.Max.y)/2);auto beforeFade=path.CaptureState();
 frame(fadePoint);frame(fadePoint,true);frame(ImVec2(fadePoint.x+25,fadePoint.y),true);check(path.GetModifiers()[0].FadeIn>beforeFade.Modifiers[0].FadeIn,"Envelope fade is draggable in the graph");
 io.AddKeyEvent(ImGuiKey_Escape,true);frame(ImVec2(fadePoint.x+25,fadePoint.y),true);check(path.CaptureState()==beforeFade,"Escape restores a modifier envelope drag");io.AddKeyEvent(ImGuiKey_Escape,false);frame(fadePoint,false);frame();
 path.SetModifiers({});path.SelectAll();SetOpen(false);check(MirvCampathPreview_SetActive(true),"Native preview active for Delete");const auto nativeDelete=path.GetSize();check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_DELETE,0),"Native preview owns Delete");MirvCampathPreview_KeyEvent(WM_KEYUP,VK_DELETE,0);check(path.GetSize()==0,"Native Delete shares selection deletion");HistoryUndo(false);check(path.GetSize()==nativeDelete,"Native Delete uses authoring history");MirvCampathPreview_SetActive(false);SetOpen(true);
 path.RestoreState(editorBefore);g_CurveFocusChannel=-1;g_CurveTimeZoom=1;g_CurveTimeCenter=0.5;g_ShowCurveEditor=false;FinishEdit();frame();frame();

 // Speed-editor regressions: clicks, bounds, locks, external edits and interrupted ownership.
 auto documentBeforeSpeed=g_Hook_VClient_RenderView.m_CamPaths.CaptureState();const double clockBeforeSpeed=g_MirvTime.Time;
 CamPath emptySpeed;path.RestoreState(emptySpeed.CaptureState());path.PositionInterpMethod_set(CamPath::DI_CUSTOM);path.RotationInterpMethod_set(CamPath::QI_CUSTOM);path.FovInterpMethod_set(CamPath::DI_CUSTOM);
 path.Add(10,CamPathValue(0,0,0,0,0,0,90));path.Add(11,CamPathValue(10,0,0,0,20,0,90));path.Add(12,CamPathValue(100,0,0,0,40,0,90));FinishEdit();
 g_ShowCurveEditor=true;g_ShowSequencer=false;g_ShowGizmo=false;g_ShowCameraControl=false;g_ModifierRangeTool=false;
 ImGui::SetWindowPos("Campath Graph",ImVec2(20,50),ImGuiCond_Always);ImGui::SetWindowSize("Campath Graph",ImVec2(1000,1200),ImGuiCond_Always);ImGui::SetWindowFocus("Campath Graph");SetEditorInspectorContext(0);frame();frame();
 ensureHeaderOpenInWindow("Travel speed / distance timing","##speed_profile","HLAE Inspector");
 auto speedRect=widgets.at("##speed_profile");check(drawnSpeedKeyProgress==path.GetSpeedKeyProgress()&&drawnSpeedKeyProgress.size()==path.GetSize(),"Speed plot draws one native moving-time marker per keyframe");ImVec2 speedPoint(speedRect.Max.x-8,speedRect.Min.y+102-94/1.15f);auto beforeClick=path.CaptureState();
 frame(speedPoint);frame(speedPoint,true);frame(speedPoint,false);frame();check(path.CaptureState()==beforeClick,"Speed-point click alone does not retime or bake keys");
 g_LockKeyTimes=true;frame(speedPoint);frame(speedPoint,true);frame(ImVec2(speedPoint.x,speedPoint.y-20),true);frame(speedPoint,false);check(widgetDisabled("Ease start / end")&&widgetDisabled("Retime by distance"),"Time lock disables speed presets and duration retiming");check(path.CaptureState()==beforeClick,"Time lock protects speed drags, presets and duration retiming");g_LockKeyTimes=false;
 check(path.ApplySpeedProfile({{0,1},{.5,1},{1,1}},2),"Prepare interactive speed points");FinishEdit();frame();frame();speedRect=widgets.at("##speed_profile");speedPoint=ImVec2((speedRect.Min.x+speedRect.Max.x)/2,speedRect.Min.y+102-94/1.15f);auto beforeSpeedDrag=path.CaptureState();
 frame(speedPoint);frame(speedPoint,true);frame(ImVec2(speedPoint.x,speedRect.Min.y-150),true);check(path.GetSpeedProfile()[1].Speed<=1.150001,"Upward speed drag is bounded to the visible scale");
 bool plotClip=false;auto *drawData=ImGui::GetDrawData();for(int list=0;list<drawData->CmdListsCount;++list)for(const auto &cmd:drawData->CmdLists[list]->CmdBuffer)if(std::abs(cmd.ClipRect.x-speedRect.Min.x)<.1 && std::abs(cmd.ClipRect.y-speedRect.Min.y)<.1 && std::abs(cmd.ClipRect.z-speedRect.Max.x)<.1 && std::abs(cmd.ClipRect.w-speedRect.Max.y)<.1)plotClip=true;
 check(plotClip,"Speed geometry uses a chart-specific clip rectangle");
 io.AddKeyEvent(ImGuiKey_Escape,true);frame(ImVec2(speedPoint.x,speedRect.Min.y-150),true);check(path.CaptureState()==beforeSpeedDrag,"Escape restores a speed drag exactly");io.AddKeyEvent(ImGuiKey_Escape,false);frame(speedPoint,false);frame();
 frame(speedPoint);frame(speedPoint,true);frame(ImVec2(speedPoint.x,speedPoint.y-10),true);SetOpen(false);frame(ImVec2(-100,-100),false);
 auto &speedDocument=g_Hook_VClient_RenderView.m_CamPaths;check(speedDocument.NewPath("Drag target regression"),"Create distinct drag target");path.PositionInterpMethod_set(CamPath::DI_CUSTOM);path.RotationInterpMethod_set(CamPath::QI_CUSTOM);path.FovInterpMethod_set(CamPath::DI_CUSTOM);path.Add(10,CamPathValue(1000,0,0,0,0,0,90));path.Add(12,CamPathValue(2000,0,0,0,0,0,90));FinishEdit();const auto distinctTarget=path.CaptureState();
 SetOpen(true);frame(speedPoint,true);check(path.CaptureState()==distinctTarget,"Reopening with a held mouse cannot overwrite another shot");frame(speedPoint,false);frame();
 path.ApplySpeedProfile({{0,1},{.5,1},{1,1}},2);FinishEdit();frame();frame();speedRect=widgets.at("##speed_profile");speedPoint=ImVec2((speedRect.Min.x+speedRect.Max.x)/2,speedRect.Min.y+102-94/1.15f);frame(speedPoint);frame(speedPoint,true);const auto countBeforeCapture=path.GetSize();g_MirvTime.Time=11.5;
 io.AddKeyEvent(ImGuiKey_E,true);frame(ImVec2(speedPoint.x,speedPoint.y-10),true);io.AddKeyEvent(ImGuiKey_E,false);check(path.GetSize()==countBeforeCapture+1,"Capture during a speed drag survives external-edit invalidation");io.AddKeyEvent(ImGuiKey_Escape,true);frame(speedPoint,true);check(path.GetSize()==countBeforeCapture+1,"Escape does not restore a stale snapshot over the new capture");io.AddKeyEvent(ImGuiKey_Escape,false);frame(speedPoint,false);frame();

 // Cached evaluated graph work is shared across channels and stays idle until data/view changes.
 path.ApplySpeedProfile({{0,1},{.5,2},{1,1}},2);CamPath::NoiseModifier cachedNoise;cachedNoise.Begin=10;cachedNoise.End=12;cachedNoise.Amplitude[0]=4;path.SetModifiers({cachedNoise});FinishEdit();
 ImGui::SetWindowSize("Campath Graph",ImVec2(1000,1500));for(int ch=0;ch<7;++ch)g_CurveShow[ch]=true;frame();frame();
 check(g_CurveRangeSamples.Revision==path.GetGeometryRevision()&&!g_CurveRangeSamples.Values.empty(),"Graph ranges cache the modified evaluator");check(g_CurveViewSamples.Revision==path.GetGeometryRevision()&&!g_CurveViewSamples.Base.empty(),"Graph shares base and modified samples for all channels");
 const auto rangeStorage=g_CurveRangeSamples.Values.data(),viewStorage=g_CurveViewSamples.Values.data();const auto rangeTimes=g_CurveRangeSamples.Times,viewTimes=g_CurveViewSamples.Times;auto graphDataBefore=path.CaptureState();size_t idleCommands=commands.size(),idleBuilds=curveSampleBuilds;frame();frame();check(curveSampleBuilds==idleBuilds,"Idle graph does not reevaluate cached trajectories");
 check(g_CurveRangeSamples.Values.data()==rangeStorage&&g_CurveViewSamples.Values.data()==viewStorage&&g_CurveRangeSamples.Times==rangeTimes&&g_CurveViewSamples.Times==viewTimes,"Idle graph frames reuse evaluated samples");check(path.CaptureState()==graphDataBefore&&commands.size()==idleCommands,"Graph sampling does not change path data, seek, pause or issue audio commands");
 for(size_t i=0;i<g_CurveViewSamples.Times.size();++i)check(std::abs(g_CurveViewSamples.Values[i].X-path.Eval(g_CurveViewSamples.Times[i]).X)<1e-9,"Graph samples agree with playback evaluator");
 cachedNoise.Amplitude[0]=8;path.SetModifiers({cachedNoise});frame();check(g_CurveRangeSamples.Revision==path.GetGeometryRevision()&&g_CurveViewSamples.Revision==path.GetGeometryRevision(),"Modifier changes refresh cached graph output");
 for(int ch=1;ch<7;++ch)g_CurveShow[ch]=false;ImGui::SetWindowSize("Campath Graph",ImVec2(1000,650));

 // Edit the new range-strength graph through real UI input, including cancellation and bounds.
 path.SetModifiers({});CamPath::Modifier envelopeModifier;envelopeModifier.Begin=10;envelopeModifier.End=12;envelopeModifier.Amplitude[0]=3;envelopeModifier.Envelope={{0,1},{.5,.5},{1,1}};path.SetModifiers({envelopeModifier});g_ModifierSelection=0;g_ModifierRangeTool=false;FinishEdit();ImGui::SetWindowPos("Campath Graph",ImVec2(590,20));ImGui::SetWindowSize("Campath Graph",ImVec2(1000,950));SetEditorInspectorContext(0);frame();frame();
 ensureHeaderOpenInWindow("Range modifiers","Draw modifier range","HLAE Inspector");
 ImGuiWindow *modifierChild=nullptr,*inspectorContents=nullptr;
 for(auto *window:ImGui::GetCurrentContext()->Windows){
  if(window->ParentWindow&&std::string(window->Name).find("/Modifier controls_")!=std::string::npos&&
     std::string(window->ParentWindow->Name).find("##inspector_workspace_scroll_")!=std::string::npos){
   modifierChild=window;inspectorContents=window->ParentWindow;break;
  }
 }
 check(modifierChild!=nullptr&&inspectorContents!=nullptr,"Modifier controls use the existing Inspector scroll child");
 ImGuiWindow *modifierInspector=nullptr;for(auto *window:ImGui::GetCurrentContext()->Windows)if(window->ParentWindow==modifierChild&&std::string(window->Name).find("##path_range_modifier_inspector_")!=std::string::npos)modifierInspector=window;
 check(modifierInspector!=nullptr,"Modifier parameters use their dedicated scrollable Inspector child");if(modifierInspector)modifierInspector->StateStorage.SetInt(modifierInspector->GetID("Strength envelope"),1);frame();ImGui::SetScrollY(modifierChild,modifierChild->ScrollMax.y);frame();ImGui::SetScrollY(modifierChild,modifierChild->ScrollMax.y);frame();
 check(widgets.count("##modifier_envelope"),"Modifier strength graph is available in the editor");check(scrollWidgetIntoView("##modifier_envelope"),"Modifier strength graph scrolls fully into view");{const std::string envelopeOwner=widgetOwners.at("##modifier_envelope");ImGui::SetWindowFocus(envelopeOwner.c_str());frame();}auto envelopeRect=widgets.at("##modifier_envelope");ImVec2 envelopePoint((envelopeRect.Min.x+envelopeRect.Max.x)/2,(envelopeRect.Min.y+envelopeRect.Max.y)/2);auto beforeEnvelope=path.CaptureState();frame(envelopePoint);frame(envelopePoint,true);frame(ImVec2(envelopePoint.x,envelopeRect.Min.y-100),true);check(path.GetModifiers()[0].Envelope[1].Value==1,"Envelope dragging is clamped to the visible strength range");io.AddKeyEvent(ImGuiKey_Escape,true);frame(envelopePoint,true);check(path.CaptureState()==beforeEnvelope,"Escape restores a modifier-strength edit exactly");io.AddKeyEvent(ImGuiKey_Escape,false);frame(envelopePoint,false);frame();
 ImGui::SetScrollY(modifierChild,0);frame();button("New modifier type");auto *typePopup=findActiveComboPopup();check(typePopup&&typePopup->Active,"Modifier type chooser opens");ImVec2 typeChoice(typePopup->DC.CursorStartPos.x+50,typePopup->DC.CursorStartPos.y+ImGui::GetTextLineHeightWithSpacing()+ImGui::GetTextLineHeight()/2);frame(typeChoice);frame(typeChoice,true);frame(typeChoice,false);frame();g_ModifierBegin=10;g_ModifierEnd=12;ImGui::SetScrollY(modifierChild,0);frame();check(widgets.count("Add oscillation to range"),"Oscillation is exposed as a normal range modifier");button("Add oscillation to range");check(path.GetModifiers().size()==2&&path.GetModifiers()[1].Type==CamPath::ModifierType::Oscillation,"UI creates oscillation through native modifier validation");
 // The visible list follows actual evaluator order; selected parameter edits are atomic and undoable.
 check(widgets.count("1: noise")&&widgets.count("2: oscillation"),"Modifier stack shows both entries in evaluation order");
 auto revealModifierWidget=[&](const char*name){frame();if(!scrollWidgetIntoView(name))throw std::runtime_error(std::string("Could not scroll modifier control into view: ")+name);};
 revealModifierWidget("X amplitude (units)");auto xr=widgets.at("X amplitude (units)"),yr=widgets.at("Y amplitude (units)");
 ImVec2 xp(xr.Min.x+30,(xr.Min.y+xr.Max.y)/2),yp(yr.Min.x+30,(yr.Min.y+yr.Max.y)/2);
 auto beforeFieldSelection=path.CaptureState();io.AddKeyEvent(ImGuiMod_Shift,true);frame(xp);frame(xp,true);frame(yp,true);frame(yp,false);io.AddKeyEvent(ImGuiMod_Shift,false);frame();
 check(g_ModifierFields.Selected[8]&&g_ModifierFields.Selected[9]&&!g_ModifierFields.Selected[10],"Shift-drag selects numeric fields crossed by the pointer");check(path.CaptureState()==beforeFieldSelection,"Field selection does not change camera data");
 auto typeField=[&](const char*label,const char*text,bool commit){revealModifierWidget(label);auto r=widgets.at(label);ImVec2 p(r.Min.x+30,(r.Min.y+r.Max.y)/2);frame(p);frame(p,true);frame(p,false);io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);frame();io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8(text);frame();if(commit){io.AddKeyEvent(ImGuiKey_Enter,true);frame();io.AddKeyEvent(ImGuiKey_Enter,false);frame();frame();}};
 auto beforeBatch=path.CaptureState();typeField("X amplitude (units)","6.5",false);check(path.CaptureState()==beforeBatch,"Typing does not rebuild modifier playback before Enter");
 io.AddKeyEvent(ImGuiKey_Enter,true);frame();io.AddKeyEvent(ImGuiKey_Enter,false);frame();frame();check(path.GetModifiers()[1].Amplitude[0]==6.5&&path.GetModifiers()[1].Amplitude[1]==6.5&&path.GetModifiers()[1].Amplitude[2]==0,"Enter sets all selected fields to the typed absolute value");
 HistoryUndo(false);check(path.CaptureState()==beforeBatch,"Undo restores a complete typed multi-field edit in one step");HistoryUndo(true);check(path.GetModifiers()[1].Amplitude[1]==6.5,"Redo restores all typed field values");
 auto beforeCancelType=path.CaptureState();typeField("X amplitude (units)","3",false);io.AddKeyEvent(ImGuiKey_Escape,true);frame();io.AddKeyEvent(ImGuiKey_Escape,false);frame();check(path.CaptureState()==beforeCancelType,"Escape cancels uncommitted numeric text");
 g_ModifierFields.Selected[0]=true;auto invalidBatch=path.CaptureState();typeField("X amplitude (units)","2",true);check(path.CaptureState()==invalidBatch,"One invalid selected field rejects the complete typed batch");
 g_ModifierFields.Selected[0]=false;typeField("X amplitude (units)","3",false);auto externalMods=path.GetModifiers();externalMods[1].Amplitude[2]=7;path.SetModifiers(externalMods);frame();io.AddKeyEvent(ImGuiKey_Enter,true);frame();io.AddKeyEvent(ImGuiKey_Enter,false);frame();check(path.GetModifiers()[1].Amplitude[0]==6.5&&path.GetModifiers()[1].Amplitude[2]==7,"An external edit cancels stale numeric input");
 revealModifierWidget("Move up");button("Move up");check(path.GetModifiers()[0].Type==CamPath::ModifierType::Oscillation&&g_ModifierSelection==0,"Moving a stack entry changes native evaluation order and selection together");
 HistoryUndo(false);check(path.GetModifiers()[0].Type==CamPath::ModifierType::Noise,"Stack ordering has ordinary undo");
 // Rejected additions do not leave a ghost entry in the settings draft.
 g_ModifierBegin=g_ModifierEnd=10;ImGui::SetScrollY(modifierChild,0);frame();frame();auto validStack=path.GetModifiers();button("Add oscillation to range");check(path.GetModifiers()==validStack&&!widgets.count("3: oscillation"),"An invalid range cannot create an editable ghost modifier");
 // Presets append ordinary settings, participate in history, and expose editable timing controls.
 g_ModifierBegin=10;g_ModifierEnd=12;revealModifierWidget("Add preset to range");button("Add preset to range");check(path.GetModifiers().size()==3&&path.GetModifiers()[2].Type==CamPath::ModifierType::Noise&&path.GetModifiers()[2].Octaves==3,"Handheld preset appends editable noise settings");
 HistoryUndo(false);check(path.GetModifiers()==validStack,"Preset creation is one native undo step");HistoryUndo(true);check(path.GetModifiers().size()==3,"Preset creation redoes");HistoryUndo(false);
 revealModifierWidget("New modifier type");button("New modifier type");typePopup=findActiveComboPopup();typeChoice=ImVec2(typePopup->DC.CursorStartPos.x+50,typePopup->DC.CursorStartPos.y+4*ImGui::GetTextLineHeightWithSpacing()+ImGui::GetTextLineHeight()/2);frame(typeChoice);frame(typeChoice,true);frame(typeChoice,false);frame();
 revealModifierWidget("Add expo to range");button("Add expo to range");check(path.GetModifiers().size()==3&&path.GetModifiers()[2].Type==CamPath::ModifierType::Expo,"UI adds a range-wide Expo timing modifier");
 revealModifierWidget("Easing direction");button("Easing direction");typePopup=findActiveComboPopup();typeChoice=ImVec2(typePopup->DC.CursorStartPos.x+50,typePopup->DC.CursorStartPos.y+ImGui::GetTextLineHeightWithSpacing()+ImGui::GetTextLineHeight()/2);frame(typeChoice);frame(typeChoice,true);frame(typeChoice,false);frame();check(path.GetModifiers()[2].Direction==CamPath::EaseDirection::Out,"Timing direction is editable in the overlay");
 typeField("Expo power","8",true);check(path.GetModifiers()[2].Power==8,"Expo power commits through validated numeric editing");
 path.SetModifiers(validStack);g_ModifierSelection=0;FinishEdit();frame();frame();
 // Control modifiers use the same validated fields and multi-field editing as existing effects.
 CamPath::Modifier control;control.Type=CamPath::ModifierType::Limits;control.Begin=10;control.End=12;control.Amplitude[3]=1;auto controlStack=validStack;controlStack.push_back(control);path.SetModifiers(controlStack);g_ModifierSelection=2;frame();frame();
 typeField("Lower bound","60",true);typeField("Upper bound","110",true);check(path.GetModifiers()[2].Lower==60&&path.GetModifiers()[2].Upper==110,"Value limit controls commit through native validation");
 controlStack=path.GetModifiers();controlStack[2].Type=CamPath::ModifierType::Remap;path.SetModifiers(controlStack);frame();frame();typeField("Value scale","1.5",true);typeField("Value offset","5",true);check(path.GetModifiers()[2].Scale==1.5&&path.GetModifiers()[2].Offset==5,"Value remap exposes editable scale and offset");
 path.SetModifiers(validStack);g_ModifierSelection=0;FinishEdit();frame();frame();
 // Control presets are discoverable in the chooser and append their advertised channel settings.
 g_ModifierBegin=10;g_ModifierEnd=12;revealModifierWidget("Modifier preset");button("Modifier preset");auto *presetPopup=findActiveComboPopup();check(presetPopup&&presetPopup->Active,"Control preset chooser opens");ImGui::SetScrollY(presetPopup,presetPopup->ScrollMax.y);frame();frame();
 ImVec2 presetChoice(presetPopup->DC.CursorStartPos.x+50,presetPopup->DC.CursorStartPos.y+15*ImGui::GetTextLineHeightWithSpacing()+ImGui::GetTextLineHeight()/2);frame(presetChoice);frame(presetChoice,true);frame(presetChoice,false);frame();revealModifierWidget("Add preset to range");button("Add preset to range");check(path.GetModifiers().size()==3&&path.GetModifiers()[2].Type==CamPath::ModifierType::Remap&&path.GetModifiers()[2].Scale==.5&&path.GetModifiers()[2].Amplitude[6]==1&&path.GetModifiers()[2].Amplitude[0]==0,"Half roll preset selects only roll and remains editable");
 HistoryUndo(false);check(path.GetModifiers()==validStack,"Control preset appends as one undoable edit");g_ModifierSelection=0;frame();frame();
 // Large stacks have a bounded strip, and range drawing takes priority over modifier handles.
 std::vector<CamPath::Modifier> largeStack(64);for(auto&m:largeStack){m.Begin=10;m.End=12;m.Enabled=false;}check(path.SetModifiers(largeStack),"Prepare maximum-size modifier stack");g_ModifierSelection=63;frame();frame();size_t visibleEdges=0;for(const auto&w:widgets)if(w.first.find("##modifier_edge_")==0)++visibleEdges;check(visibleEdges<=16&&widgets.count("##modifier_edge_63_0"),"Graph shows a bounded group containing the selected stack entry");
 g_ModifierRangeTool=true;auto beforeRangeDraw=path.CaptureState();frame();visibleEdges=0;for(const auto&w:widgets)if(w.first.find("##modifier_edge_")==0)++visibleEdges;check(visibleEdges==0,"Range tool does not compete with modifier handle hit targets");
 ImVec2 rangeClick(graphRect.Min.x+g_CurvePadding,graphRect.Min.y+10);frame(rangeClick);frame(rangeClick,true);frame(ImVec2(rangeClick.x+60,rangeClick.y),true);frame(rangeClick,false);check(path.CaptureState()==beforeRangeDraw,"Drawing a new range leaves existing stack entries unchanged");g_ModifierRangeTool=false;path.SetModifiers(validStack);g_ModifierSelection=0;
 // Zoomed views do not submit hit targets for offscreen keys.
 ImGui::SetScrollY(modifierChild,0);frame();scrollWidgetIntoView("Range modifiers");buttonInWindow("Range modifiers","HLAE Inspector");g_CurveFocusChannel=0;g_CurveTimeZoom=10;g_CurveTimeCenter=.5;frame();frame();
 check(!widgets.count("##curve_key_0_ch0")&&!widgets.count(("##curve_key_"+std::to_string(path.GetSize()-1)+"_ch0").c_str()),"Offscreen graph keys do not create interactive widgets");g_CurveTimeZoom=1;frame();
 ImGui::SetWindowPos("Campath Graph",ImVec2(580,50));
 g_Hook_VClient_RenderView.m_CamPaths.RestoreState(documentBeforeSpeed);g_MirvTime.Time=clockBeforeSpeed;g_ShowCurveEditor=false;g_ShowSequencer=true;FinishEdit();frame();frame();button("Playback Tools");button("Observing");check(widgets.count("1: Scout"),"TF2 player list is visible");check(!widgets.count("View")&&!widgets.count("Attach")&&!widgets.count("Bones"),"Player list has no row buttons");
 MirvCampathPreview_SetActive(true);path.Enabled_set(true);size_t commandsBefore=commands.size();button("1: Scout");check(commands.size()>commandsBefore&&commands.back().find("spec_player \"#42\"")!=std::string::npos,"Player clicks immediately spectate the selected STV user");check(!MirvCampathPreview_IsActive()&&!path.Enabled_get()&&commands.back().find("mirv_cam attach clear")==std::string::npos,"Spectating releases overrides without detaching saved camera definitions");engine.Hltv=false;frame();frame();button("1: Scout");check(commands.back()=="mirv_pov 1"&&!widgets.count("Spectate selected (POV)")&&!widgets.count("Spectate selected (STV)"),"POV player clicks immediately use the native controller without an extra action");check(widgets.count("POV view"),"Native POV first/third-person controls are visible");button("POV view");auto *povModePopup=findActiveComboPopup();check(povModePopup&&povModePopup->Active,"POV mode chooser opens");ImVec2 thirdPersonChoice(povModePopup->DC.CursorStartPos.x+50,povModePopup->DC.CursorStartPos.y+ImGui::GetTextLineHeightWithSpacing()+ImGui::GetTextLineHeight()/2);frame(thirdPersonChoice);frame(thirdPersonChoice,true);frame(thirdPersonChoice,false);frame();check(commands.back()=="mirv_pov mode third","Third-person control uses target-aligned native chase");button("Return to recorded POV");check(commands.back()=="mirv_pov off","Return action restores the recorded POV");engine.Hltv=true;frame();frame();check(widgets.count("Bone"),"Selecting player exposes named bones");button("Bone");check(widgets.count("1: bip_head"),"Bone picker lists model bone names");button("1: bip_head");button("Attach orientation");button("world");check(commands.back()=="mirv_cam attachMode world","World orientation selection queues the existing attachment command");button("Attach selected");check(widgets.count("Attach orientation"),"Observing exposes attachment orientation modes");check(commands.back().find("mirv_cam attach 1 1")!=std::string::npos,"Named bone selection drives native attachment");button("Trace entity");check(widgets.count("Attach selected"),"Trace selects entity in observing panel");tracedEntity=-1;button("Trace entity");check(widgets.count("Attach selected"),"No-hit trace preserves existing selection");tracedEntity=7;button("Trace entity");button("Attach selected");check(commands.back().find("mirv_cam attach 7 -1")!=std::string::npos,"Trace can select and attach non-player entities");traceAvailable=false;button("Trace entity");check(widgets.count("Attach selected"),"Missing trace hook preserves selected entity");button("Scene Cache");button("Capture setup");check(widgets.count("Capture tick range")&&widgets.count("Start recording"),"Scene Cache capture controls are grouped in their own view");buttonInWindow("Preview","HLAE Studio");check(widgets.count("Draw cached models")&&widgets.count("Draw cached bounds"),"Cached preview controls are separate from capture");button("Memory");check(widgets.count("Scene budget MiB"),"Scene Cache budget controls have a dedicated view");buttonInWindow("Diagnostics","HLAE Studio");check(widgetInWindow("Animation diagnostics","HLAE Studio"),"Scene Cache diagnostics have a dedicated view");button("Capture");check(widgets.count("Go to Output")&&widgets.count("Go to Recording")&&widgets.count("Go to Passes")&&widgets.count("Go to Audio")&&widgets.count("Go to Profiles")&&widgets.count("Go to Diagnostics"),"Capture keeps quick links to all sections visible on one page");button("Go to Output");check(widgets.count("Open recordings folder"),"Capture output settings expand and scroll into view");button("Go to Audio");check(widgets.count("Record separate WAV audio"),"Capture audio settings expand and scroll into view");button("Go to Diagnostics");check(widgets.count("Recording log / timings")&&widgets.count("Clear log"),"Capture diagnostics is reachable from the unified scrollable settings page");
 advancedfx::RecordingLog::Get().Append("players","encoder test",12);for(int i=0;i<30;++i)advancedfx::RecordingLog::Get().Append("Sampler timing","offscreen\n",10);frame();
 check(widgets.count("Copy log"),"Recording exposes Copy log");button("Copy log");
 {std::string expected="players\nencoder test\nSampler timing\n";for(int i=0;i<30;++i)expected+="offscreen\n";const char *clipboard=ImGui::GetClipboardText();check(clipboard&&expected==clipboard,"Copy log exports every retained entry including offscreen text");}
 button("Clear log");
 {uint64_t revision=0;std::vector<advancedfx::RecordingLog::Entry> entries;advancedfx::RecordingLog::Get().Read(revision,entries);check(entries.empty(),"Overlay Clear empties the same diagnostics buffer used by encoders");}button("Go to Passes");button("Separate recording passes");check(widgets.count("Transparent isolated passes"),"Isolated outputs expose transparent capture");button("Transparent isolated passes");check(Recording::PassAlpha(),"Transparent capture uses shared recording state");button("Transparent isolated passes");check(!Recording::PassAlpha(),"Chroma fallback remains available");check(widgets.count("Isolated pass background")&&Recording::PassBackground()==0xff00ff00u,"Isolated output defaults to configurable chroma green");button("hud");check(Recording::PassEnabled(0)&&Recording::PassEnabled(3),"Recording panel enables separate world and HUD passes through the capture API");check(widgets.count("Record full scene reference"),"Full-scene reference is an optional separate output");button("Record full scene reference");check(Recording::FullReference(),"Reference checkbox uses shared recording API");button("Record full scene reference");button("Base / world");check(!Recording::PassEnabled(0)&&Recording::PassEnabled(3),"Base can be disabled for isolate-only capture");button("Reset separate outputs");button("Separate recording passes");button("Go to Profiles");check(widgets.count("Start Recording"),"TF2 screen recording panel is available");check(widgets.count("Duplicate as editable profile")&&widgets.count("Sampling method")&&widgets.count("Sampler output settings"),"Sampler profile inspector exposes independent output rate, method and downstream settings");check(Recording::DuplicateProfile("afxSampler30","testSampler60"),"A built-in sampler can be duplicated for editing");check(Recording::SetProfile("testSampler60"),"Editable sampler becomes the active screen profile");frame();check(widgets.count("Apply profile changes")&&widgets.count("Sampler output settings"),"Custom sampler exposes editable settings");check(widgets.count("Capture FPS (input)"),"Input capture FPS remains separate from sampler output FPS");check(Recording::DuplicateProfile("afxSampler30","dependentSampler"),"Create a sampler referencing the active custom profile");Recording::registry.at("dependentSampler").OutputSettings="testSampler60";button("Delete custom profile");check(Recording::CurrentProfile()=="testSampler60"&&Recording::registry.count("testSampler60"),"Failed profile deletion preserves both the profile and active encoder");check(Recording::RemoveProfile("dependentSampler"),"Remove the dependent sampler");button("Delete custom profile");check(Recording::CurrentProfile()=="afxDefault"&&!Recording::registry.count("testSampler60"),"Successful profile deletion selects the default and removes the custom profile");button("Go to Recording");check(widgets.count("GPU capture (experimental)"),"Recording settings expose the GPU capture control");check(scrollWidgetIntoView("GPU capture (experimental)"),"GPU capture control scrolls into view");button("GPU capture (experimental)");check(Recording::GpuCaptureEnabled(),"GPU checkbox enables the shared capture setting");button("GPU capture (experimental)");check(!Recording::GpuCaptureEnabled(),"GPU checkbox disables the shared capture setting");testRecording=true;check(!Recording::SetGpuCaptureEnabled(true)&&!Recording::GpuCaptureEnabled(),"Active recording rejects backend changes");testRecording=false;button("Start Recording");check(!IsOpen(),"Recording closes the overlay before capture");check(commands.back().find("mirv_streams record start")!=std::string::npos,"Recording invokes the shared start command");// Real UI interaction with command markers and indexed event details.
 SetOpen(true);g_NativeDemoSeek=g_NativeDemoPlay=NativeDemoAction;g_ShowCurveEditor=false;g_ShowSequencer=true;g_FocusCommandMarkersResources=true;ImGui::SetWindowPos("HLAE Sequencer",{20,20});ImGui::SetWindowSize("HLAE Sequencer",{1250,950});ImGui::SetWindowFocus("HLAE Sequencer");frame();frame();
 // A keyframe context must win over the background's seek popup.
 sequencerKeyPoints.clear();frame();check(!sequencerKeyPoints.empty(),"Sequencer draws an editable camera key marker");
 auto keyContextPoint=sequencerKeyPoints.rbegin()->second;auto beforeKeyContext=path.CaptureState();g_ShowGizmo=false;
 frame(keyContextPoint);frame(keyContextPoint,false,0,false,true);frame(keyContextPoint);
 check(widgets.count("Edit")&&widgets.count("Remove")&&widgets.count("Go to"),"Right-clicking a camera key preserves its editing and seeking actions");
 button("Edit");check(g_LastCampathCtx.active&&g_ShowGizmo,"Edit selects the clicked key for an immediately visible gizmo");
 check(path.CaptureState()==beforeKeyContext,"Opening the key gizmo does not change the camera path");g_ShowGizmo=false;frame();
 auto cameraBeforeCommands=path.CaptureState();size_t commandsBeforeEdit=commands.size();button("Editor");button("Commands");button("Add command at playhead");check(g_CommandSystem.GetTickMarkers().size()==1&&!g_CommandSystem.TickMarkersEnabled(),"Resources creates a command marker without arming execution");check(g_OverlayPaths.editorInspectorContext==2&&widgetInWindow("Command name","HLAE Inspector")&&widgetInWindow("Command text","HLAE Inspector"),"Adding a command opens its details in the shared Inspector");
 auto typeCommandField=[&](const char*label,const char*value,const char*ownerNeedle="HLAE Inspector"){const std::string key=widgetKeyInWindow(label,ownerNeedle);if(key.empty())throw std::runtime_error(std::string("Missing text field '")+label+"' in window '"+ownerNeedle+"'");if(!scrollWidgetIntoView(key.c_str()))throw std::runtime_error(std::string("Text field is not fully visible: ")+label);const std::string owner=widgetOwners.at(key);ImGui::SetWindowFocus(owner.c_str());frame();auto r=widgets.at(key);ImVec2 p(r.Min.x+25,(r.Min.y+r.Max.y)/2);frame(p);frame(p,true);frame(p,false);io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);frame();io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8(value);frame();};
 typeCommandField("Command name","Test cue");typeCommandField("Command text","echo marker test");check(g_CommandSystem.GetTickMarkers()[0].Command.empty()&&commands.size()==commandsBeforeEdit,"Typing drafts neither changes the saved command nor executes it");button("Apply command edits");check(g_CommandSystem.GetTickMarkers()[0].Name=="Test cue"&&g_CommandSystem.GetTickMarkers()[0].Command=="echo marker test","Apply commits a command draft through the native scheduler");check(path.CaptureState()==cameraBeforeCommands,"Command editing does not retime or alter camera keys");
 bool foundCue=false;for(const auto&span:spans)if(span.Caption=="Test cue")foundCue=true;check(foundCue,"Command marker is drawn on the shared sequencer ruler");auto cueId=g_CommandSystem.GetTickMarkers()[0].Id;int cueTick=g_CommandSystem.GetTickMarkers()[0].Tick;ImGui::SetWindowFocus("HLAE Sequencer");frame();auto cuePoint=spanPoints.at("Test cue");auto commandWindow=ImGui::FindWindowByName("HLAE Sequencer");auto commandWindowPos=commandWindow->Pos;sequencerState.SelectedCommand=0;frame(cuePoint);frame(cuePoint,true);check(sequencerState.SelectedCommand==cueId&&g_OverlayPaths.editorInspectorContext==2,"Command marker left-click selects it and switches the shared Inspector to Command");
 check(g_CommandMarkerTrack.IsDragging(cueId),"Pressing command marker retains its drag state");frame({cuePoint.x+30,cuePoint.y},true);frame({cuePoint.x+30,cuePoint.y},false);check(g_CommandSystem.GetTickMarkers()[0].Tick>cueTick,"Dragging a command marker changes its tick");check(ImGui::FindWindowByName("HLAE Sequencer")->Pos.x==commandWindowPos.x,"Command marker drag does not move the sequencer window");check(path.CaptureState()==cameraBeforeCommands,"Dragging a command marker leaves camera keys unchanged");auto resetCue=g_CommandSystem.GetTickMarkers()[0];resetCue.Tick=cueTick;g_CommandSystem.SetTickMarker(resetCue);frame();auto commandContextPoint=spanPoints.at("Test cue");frame(commandContextPoint);frame(commandContextPoint,false,0,false,true);frame(commandContextPoint);check(sequencerState.ContextTick==cueTick&&sequencerState.SelectedCommand==cueId&&ImGui::IsPopupOpen("sequencer_seek_context",ImGuiPopupFlags_AnyPopupId),"Right-clicking a command marker opens its exact-tick context menu");frame({-20,-20},true);frame({-20,-20},false);frame();check(!ImGui::IsPopupOpen("sequencer_seek_context",ImGuiPopupFlags_AnyPopupId),"Clicking outside dismisses the command context menu");
 button("Run command now");g_CommandSystem.OnExecuteCommands();check(commands.back()=="echo marker test","Run now explicitly dispatches the saved command");
 auto *commandInspector=ImGui::FindWindowByName("HLAE Inspector");check(commandInspector!=nullptr,"Command Inspector window is available for narrow-layout testing");const ImVec2 commandInspectorSize=commandInspector->Size;ImGui::SetWindowSize(commandInspector,ImVec2(340.0f,commandInspectorSize.y));frame();frame();
 check(widgetFitsClip("Apply command edits")&&widgetFitsClip("Discard command edits")&&widgetFitsClip("Duplicate command")&&widgetFitsClip("Delete command")&&widgetRectsDoNotOverlap("Apply command edits","Discard command edits")&&widgetRectsDoNotOverlap("Discard command edits","Duplicate command")&&widgetRectsDoNotOverlap("Duplicate command","Delete command"),"Narrow Command Inspector stacks every editing action inside its content clip");
 button("Duplicate command");check(g_CommandSystem.GetTickMarkers().size()==2,"Command marker duplication retains its saved data");check(widgetFitsClip("Delete command"),"Delete command remains completely visible in the narrow Inspector");button("Delete command");check(g_CommandSystem.GetTickMarkers().size()==1,"Command marker deletion updates scheduler storage");ImGui::SetWindowSize(commandInspector,commandInspectorSize);frame();
 g_SequencerTracks[5]=1;auto&events=sequencerState.Index;events.File="indexed.dem";events.Map="cp_gullywash";events.TotalTicks=demo.TotalTicks;events.Events.clear();advancedfx::DemoTimeline::Event e;e.Tick=100;e.Name="player_death";e.Summary="Gunner killed Scout";e.Kind=advancedfx::DemoTimeline::Category::Deaths;e.Fields={{"attacker_name","Gunner"},{"victim_name","Scout"}};events.Events.push_back(e);e.Fields.clear();e.Kind=advancedfx::DemoTimeline::Category::Round;e.Name=e.Summary="teamplay_round_start";events.Events.push_back(e);e.Tick=200;e.Kind=advancedfx::DemoTimeline::Category::Objective;e.Name=e.Summary="teamplay_flag_event";events.Events.push_back(e);sequencerState.FilterDirty=true;sequencerState.EventLeadTicks=0;sequencerState.FocusEvents=true;sequencerState.SelectedTick=0;frame();frame();check(sequencerState.Filtered.size()==3,"Sequencer includes death, round and objective events");button("Objectives");frame();check(sequencerState.Filtered.size()==2,"Category filters update the event track");typeCommandField("Find event / player / weapon","Gunner","HLAE Inspector");frame();check(sequencerState.Filtered.size()==1,"Event search filters the indexed player names");ImGui::ClearActiveID();frame();auto nextEventRect=widgets.at("Next event");auto *nextEventWindow=ImGui::FindWindowByName(widgetOwners.at("Next event").c_str());check(nextEventWindow!=nullptr,"Sequencer window is available for event navigation");if(nextEventRect.Min.y<nextEventWindow->InnerRect.Min.y||nextEventRect.Max.y>nextEventWindow->InnerRect.Max.y){ImGui::SetScrollY(nextEventWindow,nextEventWindow->Scroll.y+nextEventRect.Min.y-nextEventWindow->InnerRect.Min.y-40);frame();frame();}sequencerState.SelectedTick=0;button("Next event");check(sequencerState.SelectedTick==100,"Event navigation selects the next matching tick after the selected tick");int atTick=0;for(const auto&event:events.Events)if(event.Tick==sequencerState.SelectedTick)++atTick;check(atTick==2,"Event details retain all events at the selected tick");button("Seek to event");check(commands.back().find("demo_gototick 100")!=std::string::npos,"Event seeking uses the existing tracked seek policy");
 // New sequencer navigation uses the same tracked seek path.
 check(widgets.count("Open demo...")&&widgets.count("Go to tick"),"Sequencer exposes demo picker and exact tick navigation");
 sequencerState.GoToTick=125;button("Go");check(commands.back().find("demo_gototick 125")!=std::string::npos,"Exact tick button seeks without switching UI");
 sequencerState.EventLeadTicks=66;sequencerState.SelectedTick=100;button("Seek to event");check(commands.back().find("demo_gototick 34")!=std::string::npos,"Event seek applies configurable lead-in");check(EventSeekTick(10)==0,"Lead-in clamps to the beginning of the demo");
 e.Tick=150;e.Kind=advancedfx::DemoTimeline::Category::Deaths;e.Summary="Gunner nearby";events.Events.push_back(e);std::stable_sort(events.Events.begin(),events.Events.end(),[](const auto&a,const auto&b){return a.Tick<b.Tick;});sequencerState.FilterDirty=true;ImGui::SetWindowFocus("HLAE Sequencer");frame();frame();auto markerPoint=spanPoints.at("Gunner killed Scout");
 frame({markerPoint.x+1,markerPoint.y});check(tooltipSpanTick==100,"Overlapping marker hover targets show only the nearest marker tooltip");frame({markerPoint.x+1,markerPoint.y},false,0,false,true);check(sequencerState.ContextTick==100&&sequencerState.ContextEvent,"Right-click accepts the padded marker hit area and captures its exact event tick");frame(markerPoint);check(ImGui::IsPopupOpen("sequencer_seek_context",ImGuiPopupFlags_AnyPopupId),"Right-click marker opens seek context menu");button("Go to");check(commands.back().find("demo_gototick 100")!=std::string::npos,"Marker context menu seeks the marker's exact tick");
 auto emptyPoint=ImVec2(markerPoint.x+150,markerPoint.y);frame(emptyPoint);frame(emptyPoint,false,0,false,true);check(!sequencerState.ContextEvent&&sequencerState.ContextTick>100,"Right-click empty timeline resolves the tick using the current ruler transform");frame(emptyPoint);int contextLead=EventSeekTick(sequencerState.ContextTick);button("Go to with lead-in");check(commands.back().find("demo_gototick "+std::to_string(contextLead))!=std::string::npos,"Timeline context menu applies its lead-in through tracked seeking");
 // A native play command supplies the demo filename even when it was not opened in the overlay.
 SOURCESDK::CCommand_004 observedPlay;observedPlay.File="missing-for-auto-test";nativeDemoAction=[]{};ObserveNativeDemoPlay(&observedPlay);check(sequencerState.RequestedDemo=="missing-for-auto-test","Native playdemo records its filename for automatic indexing");
 sequencerState.AutoIndex=false;AutoIndexRequestedDemo(MakeDemoLibraryOverlayContext());check(sequencerState.RequestedDemo.empty()&&!sequencerState.Worker.valid(),"Automatic indexing can be disabled without starting a worker");sequencerState.AutoIndex=true;
 auto autoFile=RecoveryDirectory()/"automatic-index.dem";std::vector<unsigned char> autoBytes(1072,0);std::memcpy(autoBytes.data(),"HL2DEMO",7);autoBytes[8]=3;autoBytes[12]=24;autoBytes.push_back(7);{std::ofstream out(autoFile,std::ios::binary);out.write((const char*)autoBytes.data(),autoBytes.size());}
 NotifyDemoPlaybackFile(autoFile.string().c_str());AutoIndexRequestedDemo(MakeDemoLibraryOverlayContext());check(sequencerState.Worker.valid(),"Automatic indexing starts an asynchronous file reader");sequencerState.Worker.wait();PollTimelineIndex();check(sequencerState.Index.File==std::filesystem::weakly_canonical(autoFile)&&sequencerState.Index.Error.empty(),"Automatic indexing publishes the selected demo's complete index");NotifyDemoPlaybackFile(autoFile.string().c_str());AutoIndexRequestedDemo(MakeDemoLibraryOverlayContext());check(!sequencerState.Worker.valid(),"Reopening an unchanged demo reuses the completed index");std::filesystem::remove(autoFile);
 auto gameRoot=RecoveryDirectory()/"auto-game";auto tfFolder=gameRoot/"tf";std::filesystem::create_directories(tfFolder);auto tfDemo=tfFolder/"inside.dem";{std::ofstream out(tfDemo,std::ios::binary);out.write((const char*)autoBytes.data(),autoBytes.size());}
 auto oldGameDirectory=engine.GameDirectory;engine.GameDirectory=tfFolder.string()+"/";
 const auto canonicalTfDemo=std::filesystem::weakly_canonical(tfDemo);for(const char*spelling:{"inside","tf/inside.dem","./tf/inside.dem"}){sequencerState.Index={};NotifyDemoPlaybackFile(spelling);AutoIndexRequestedDemo(MakeDemoLibraryOverlayContext());check(sequencerState.Worker.valid()||(sequencerState.Index.File==canonicalTfDemo&&sequencerState.Index.Error.empty()),"A demo inside tf resolves from game-relative and tf-prefixed native names");if(sequencerState.Worker.valid()){sequencerState.Worker.wait();PollTimelineIndex();}check(sequencerState.Index.File==canonicalTfDemo&&sequencerState.Index.Error.empty(),"Game directory demo is indexed or loaded from cache without duplicating tf/tf");}
 engine.GameDirectory=oldGameDirectory;std::filesystem::remove_all(gameRoot);
 button("Open demo...");check(g_DemoOpenDialog.IsOpened(),"Sequencer opens the shared demo picker");g_DemoOpenDialog.Close();frame();
 // Exercise the actual main.cpp lifecycle collector with the overlay closed.
 SetOpen(false);g_CampathSeekState.TargetTick=-1;g_CommandSystem.CancelTickMarkerSeek();g_CommandSystem.ClearTickMarkers();g_MirvTime.Time=1;g_CommandSystem.AddTickMarker(70,"closed overlay","closed overlay");g_CommandSystem.EnableTickMarkers(true);MarkerEngineFrame();g_MirvTime.Time=72.0/66;MarkerEngineFrame();check(commands.back()=="closed overlay","Command execution continues through the engine lifecycle while the overlay is closed");
 g_CommandSystem.ClearTickMarkers();auto setting=g_CommandSystem.AddTickMarker(10,"setting","seek setting");auto m=g_CommandSystem.GetTickMarkers()[0];m.RunOnSeek=true;g_CommandSystem.SetTickMarker(m);g_CommandSystem.AddTickMarker(40,"ordinary","ordinary seek command");g_CommandSystem.EnableTickMarkers(true);g_MirvTime.Time=1;MarkerEngineFrame();size_t beforeNative=commands.size();int nativeArgs=2;nativeDemoAction=[&]{engine.Skipping=true;};ObserveNativeDemoSeek(&nativeArgs);g_MirvTime.Time=50.0/66;engine.Skipping=false;MarkerEngineFrame();check(commands.size()==beforeNative+1&&commands.back()=="seek setting","Native seeks observed between render updates skip ordinary commands and restore flagged settings once");
 nativeDemoAction=[&]{g_MirvTime.Time=30.0/66;};beforeNative=commands.size();ObserveNativeDemoSeek(&nativeArgs);MarkerEngineFrame();check(commands.size()==beforeNative+1,"A synchronous native seek cannot execute its flagged prefix twice");nativeDemoAction=[]{};SOURCESDK::CCommand_004 playArgs;playArgs.Count=1;g_CommandSystem.BeginTickMarkerSeek();ObserveNativeDemoPlay(&playArgs);MarkerEngineFrame();check(!g_CommandSystem.TickMarkersEnabled(),"Starting another demo disarms command execution even during an earlier seek");nativeDemoAction={};
 // Blocked exclusions are distinguishable before replay, without evaluating on every idle frame.
 {using Repair=advancedfx::PlayerRepair;auto &model=MirvFix_PlayerRepairModel();model.Reset();for(int tick:{10,15,20}){Repair::Sample sample;sample.Mask=Repair::All;sample.Epoch=tick==20?1:0;model.Observe(tick,sample);}Repair::Range r;r.First=r.Last=15;r.Mask=Repair::Position;model.Exclude(r);UpdatePlayerRepairReports();check(g_RepairEditor.TimelineTrack.RangeReady().size()==1&&g_RepairEditor.TimelineTrack.RangeReady()[0]==0&&g_RepairEditor.TimelineTrack.RangeReports()[0].find("boundary at sample tick 20")!=std::string::npos,"Blocked repair spans expose the exact life boundary before replay");auto changed=model.Samples().at(20);changed.Epoch=0;model.Observe(20,changed);UpdatePlayerRepairReports();check(g_RepairEditor.TimelineTrack.RangeReady()[0]==Repair::Position,"Changed sample history invalidates blocked-span readiness");model.MaxBridgeTicks=5;UpdatePlayerRepairReports();check(!g_RepairEditor.TimelineTrack.RangeReady()[0]&&g_RepairEditor.TimelineTrack.RangeReports()[0].find("maximum 5")!=std::string::npos,"Changing the bridge limit refreshes span diagnostics");model.Reset();}
 // Failed setup must remain visible after Stop, and never pretend to collect.
 {g_PlayerRepair.Reset();g_RepairDemo="setup-test";g_RepairHooks=false;
 check(!MirvFix_PlayerRepairBegin(8)&&std::string(MirvFix_PlayerRepairStatus()).find("Entity 8")!=std::string::npos,"Unavailable player slots produce a specific start error");auto failure=std::string(MirvFix_PlayerRepairStatus());MirvFix_PlayerRepairEnd();check(MirvFix_PlayerRepairStatus()==failure&&!g_RepairCollect&&g_PlayerRepair.UserId==0,"Stop preserves the failed start reason and empty collection state");
 repairTestUser=0;check(!MirvFix_PlayerRepairBegin(1)&&std::string(MirvFix_PlayerRepairStatus()).find("invalid user ID 0")!=std::string::npos,"TV/invalid user identities cannot silently fail");repairTestUser=42;auto client=g_Tf2FixClient;g_Tf2FixClient=nullptr;check(!MirvFix_PlayerRepairBegin(1)&&std::string(MirvFix_PlayerRepairStatus()).find("VClient017")!=std::string::npos,"Missing client metadata reports its prerequisite");failure=MirvFix_PlayerRepairStatus();MirvFix_PlayerRepairEnd();check(MirvFix_PlayerRepairStatus()==failure,"Stopping after an interface failure preserves the diagnostic");g_Tf2FixClient=client;
 g_RepairDemo.clear();check(!MirvFix_PlayerRepairBegin(1)&&std::string(MirvFix_PlayerRepairStatus()).find("No demo file bound")!=std::string::npos,"Unbound demos explain how to start");
 }
 // Actual receive interception: original network payloads remain immutable and unmarked entities pass through.
 {using Repair=advancedfx::PlayerRepair;auto &repair=MirvFix_PlayerRepairModel();repair.Reset();repair.Demo=g_RepairDemo="runtime-demo";repair.UserId=42;repair.Player="Scout";g_RepairEntity=1;g_RepairEnabled=true;g_RepairCollect=false;g_MirvTime.Time=15.0/66;
 for(int t:{10,15,20}){Repair::Sample sample;sample.Mask=Repair::All;sample.Value={double(t),0,0,t==15?90.0:0.0,t==15?90.0:0.0};repair.Observe(t,sample);}Repair::Range range;range.First=range.Last=15;range.Mask=Repair::Angles;repair.Exclude(range);
 Tf2FixRecvProp prop{};prop.Name="m_angEyeAngles[0]";prop.Type=1;g_RepairProperties[&prop]={3,1,false};g_RepairProxySlots[0].Original=RepairOriginal;Tf2FixProxyData data{};data.Prop=&prop;data.ObjectId=1;data.Value.Float=90;float output=0;
 g_RepairWrites=g_RepairChanged=0;RepairReceive(0,&data,nullptr,&output);check(output==0&&data.Value.Float==90,"Marked eye-angle samples are corrected before the original receive proxy without altering packet data");check(MirvFix_PlayerRepairWrites()==1&&MirvFix_PlayerRepairChanged()==1,"Numeric repair differences are counted separately from replacement callbacks");data.Value.Float=0;RepairReceive(0,&data,nullptr,&output);check(MirvFix_PlayerRepairWrites()==2&&MirvFix_PlayerRepairChanged()==1,"An identical replacement does not claim another changed update");data.Value.Float=90;g_RepairEnabled=false;RepairReceive(0,&data,nullptr,&output);check(output==90,"Original comparison forwards the unmodified network value");g_RepairEnabled=true;data.ObjectId=2;RepairReceive(0,&data,nullptr,&output);check(output==90,"A different entity is never repaired by slot alone");data.ObjectId=1;g_RepairDemo="different-demo";RepairReceive(0,&data,nullptr,&output);check(output==90,"Repairs cannot apply to another bound demo");g_RepairDemo="runtime-demo";g_MirvTime.Time=16.0/66;RepairReceive(0,&data,nullptr,&output);check(output==90,"Unmarked receive ticks are unchanged");
 g_RepairHooks=true;repair.MaxBridgeTicks=5;check(!MirvFix_PlayerRepairEnable(true)&&!g_RepairEnabled&&std::string(MirvFix_PlayerRepairStatus()).find("every marked range is blocked")!=std::string::npos,"Fully blocked repairs cannot misleadingly enable");repair.MaxBridgeTicks=330;check(MirvFix_PlayerRepairEnable(true),"A valid bridge can enable repair");g_CampathSeekState.TargetTick=5;engine.Playing=false;MirvFix_PlayerRepairFrameEnd();check(g_RepairEnabled,"A comparison repair survives the transient no-demo state during a controlled seek");g_CampathSeekState.TargetTick=-1;MirvFix_PlayerRepairFrameEnd();check(!g_RepairEnabled,"Leaving demo playback outside a controlled seek disarms repair");engine.Playing=true;


 // The same callback route repairs position components as well as eye angles.
 repair.ClearSamples();for(int t:{10,15,20}){Repair::Sample v;v.Mask=Repair::All;v.Value={double(t),double(t*2),double(t*3),0,0};repair.Observe(t,v);}repair.RemoveRange(0);Repair::Range position;position.First=position.Last=15;position.Mask=Repair::Position;position.Smooth=false;repair.Exclude(position);g_MirvTime.Time=15.0/66;g_RepairProperties[&prop]={0,1,false};g_RepairEnabled=true;g_RepairEvaluationTick=-1;data.Value.Float=999;RepairReceive(0,&data,nullptr,&output);check(output==15&&data.Value.Float==999,"Player origin components are substituted through the original proxy without rewriting packet data");g_RepairProperties[&prop]={3,1,false};data.Value.Float=90;repair.RemoveRange(0);Repair::Range angles;angles.First=angles.Last=15;angles.Mask=Repair::Angles;repair.Exclude(angles);
 g_RepairEnabled=false;g_RepairCollect=true;g_RepairRaw={};g_RepairTick=g_RepairLastTick=-1;repair.ClearSamples();RepairReceive(0,&data,nullptr,&output);MirvFix_PlayerRepairFrameEnd();check(repair.Samples().size()==1&&repair.Samples().begin()->second.Value[3]==90,"Collection stores original network angles, not previously corrected output");MirvFix_PlayerRepairEnd();g_RepairProperties.clear();g_RepairEnabled=false;
 callFix({"mirv_fix","playerRepair","exclude","16","17","position","linear"});check(repair.GetEdits().Ranges.size()==2,"Console and sequencer share manual exclusion storage");callFix({"mirv_fix","playerRepair","undo"});check(repair.GetEdits().Ranges.size()==1,"Console exposes manual repair undo");repair.RemoveRange(0);check(!MirvFix_PlayerRepairEnable(true)&&std::string(MirvFix_PlayerRepairStatus()).find("Nothing marked")!=std::string::npos,"No marks cannot produce a misleading enabled repair");SetOpen(true);g_ShowSequencer=true;sequencerState.FocusCommands=false;frame();frame();button("Playback Tools");button("Player repair");button("Collect");check(widgets.count("Start new player collection"),"Player Repair collection has its own guided step");button("Mark & inspect");check(widgets.count("Exclude marked player samples")&&widgets.count("Inspect sample tick"),"Player Repair marking and sample inspection have their own step");button("Compare");check(widgets.count("Apply marked player repairs")&&widgets.count("Compare repaired from before range"),"Player Repair comparison has its own step");

 repair.Reset();repair.Player="Scout";repair.UserId=42;repair.Demo=g_RepairDemo="runtime-demo";for(int tick:{10,15,20}){Repair::Sample x;x.Mask=Repair::All;x.Value={double(tick),0,0,tick==15?90.0:0.0,0};repair.Observe(tick,x);}g_RepairHooks=true;g_RepairEditor.Follow=false;g_RepairEditor.Tick=15;ImGui::TestSetNeoView(100,0);frame();frame();for(auto*w:ImGui::GetCurrentContext()->Windows)if(std::string(w->Name).find("seq_child")!=std::string::npos)ImGui::SetScrollY(w,w->ScrollMax.y);ImGui::SetWindowFocus("HLAE Sequencer");frame();frame();
 check(playerSamplePoints.count(10)&&playerSamplePoints.count(20),"Repair track draws original samples using the shared ruler");auto pa=playerSamplePoints.at(10),pb=playerSamplePoints.at(20);frame(pa);frame(pa,true);frame(pb,true);frame(pb,false);check(g_RepairEditor.First==10&&g_RepairEditor.Last==20,"Dragging across the repair row selects an exact tick range without camera retiming");
 auto repairButton=[&](const char*label){frame();auto r=widgets.at(label);auto*w=ImGui::FindWindowByName("HLAE Sequencer");if(r.Min.y<w->InnerRect.Min.y||r.Max.y>w->InnerRect.Max.y){ImGui::SetScrollY(w,w->Scroll.y+r.Min.y-w->InnerRect.Min.y-40);frame();frame();}button(label);};
 button("Mark & inspect");g_RepairEditor.First=g_RepairEditor.Last=15;g_RepairEditor.Channels=1;repairButton("Exclude marked player samples");check(repair.GetEdits().Ranges.size()==1&&repair.GetEdits().Ranges[0].Mask==Repair::Angles,"Manual exclusion UI writes the selected channel mask");repairButton("Undo player repair");check(repair.GetEdits().Ranges.empty(),"Repair UI undo removes only the manual exclusion");repairButton("Redo player repair");check(repair.GetEdits().Ranges.size()==1,"Repair UI redo restores the exclusion");button("Compare");repairButton("Compare repaired from before range");check(g_RepairEnabled&&commands.back().find("demo_gototick 0")!=std::string::npos,"Repaired comparison enables interception then seeks before the range");check(g_CampathSeekState.AfterSeekMode==2&&MirvCampathPreview_GetSeekMode()==0,"Repair comparison plays after seeking without changing the user's normal seek policy");repairButton("Compare original from before range");check(!g_RepairEnabled&&std::string(MirvFix_PlayerRepairStatus()).find("repairs are OFF")!=std::string::npos,"Original comparison disables receive substitution and clears stale enabled status");g_RepairEditor.First=99;g_RepairEditor.Last=101;ComparePlayerRepair(false);check(g_RepairEditor.First==15&&g_RepairEditor.Last==15,"Comparison falls back to a saved marked range instead of an unmarked stale selection");g_MirvTime.Time=0;CampathPreview_FinishSeek();check(commands.back()=="demo_timescale 1;demo_resume"&&!MirvCampathPreview_IsSeeking(),"A repair comparison resumes normal playback after its seek completes");g_RepairEditor.Tick=15;repair.ToggleCut(15);frame();frame();button("Mark & inspect");repairButton("Advanced repair boundaries");check(widgets.count("Remove boundary"),"Protected cuts are explicitly listed under Advanced");repairButton("Remove boundary");check(repair.GetEdits().Cuts.empty(),"Accidental discontinuities can be removed directly without retoggling typed ticks");repair.MaxBridgeTicks=5;frame();frame();check(!g_RepairEditor.TimelineTrack.RangeReady()[0]&&g_RepairEditor.TimelineTrack.RangeReports()[0].find("maximum 5")!=std::string::npos,"An unrepairable interval is visibly blocked in the editor");repairButton("Remove exclusion");check(repair.GetEdits().Ranges.empty(),"Blocked exclusions remain removable despite their detailed warning");repair.MaxBridgeTicks=330;g_RepairHooks=true;
 check(g_RepairEditor.Entity==-1,"Repair does not silently default to entity slot one");button("Collect");check(widgetDisabled("Start new player collection")&&!g_RepairCollect,"Starting collection is disabled until a real player is selected");
 repairButton("Repair player");button("1: Scout");check(g_RepairEditor.Entity==1,"Repair player selection identifies a valid user");
 auto bindFile=RecoveryDirectory()/"bind-player-demo.dem";std::vector<unsigned char> bindBytes(1072,0);std::memcpy(bindBytes.data(),"HL2DEMO",7);bindBytes[8]=3;bindBytes[12]=24;std::memcpy(bindBytes.data()+536,"cp_gullywash",12);for(int byte=0;byte<4;++byte)bindBytes[1060+byte]=(demo.TotalTicks>>(8*byte))&255;bindBytes.push_back(7);{std::ofstream out(bindFile,std::ios::binary);out.write((const char*)bindBytes.data(),bindBytes.size());}
 sequencerState.Index.File=bindFile;sequencerState.PlaybackFile=bindFile;sequencerState.Index.Map="cp_gullywash";sequencerState.Index.TotalTicks=demo.TotalTicks;sequencerState.Index.Error.clear();g_RepairDemo.clear();repairButton("Start new player collection");check(MirvFix_PlayerRepairHasDemo()&&g_RepairCollect&&repair.UserId==42,"A matching indexed demo binds automatically and starts collection for the chosen user");repairButton("Stop player collection");check(!g_RepairCollect&&std::string(MirvFix_PlayerRepairStatus()).find("zero samples")!=std::string::npos,"An empty successful collection explicitly reports no receive updates");auto stopFailure=std::string(MirvFix_PlayerRepairStatus());MirvFix_PlayerRepairEnd();check(MirvFix_PlayerRepairStatus()==stopFailure,"Repeated Stop cannot hide a zero-sample result");// Wrong files cannot replace the current binding or collected originals.
 auto boundKey=g_RepairDemo;g_RepairEnabled=true;g_CampathSeekState.TargetTick=1;MirvFix_PlayerRepairNewDemo(bindFile.string().c_str());check(g_RepairEnabled&&g_RepairDemo==boundKey,"Same-file restart during a comparison seek preserves the requested repair");g_CampathSeekState.TargetTick=-1;MirvFix_PlayerRepairNewDemo(bindFile.string().c_str());check(!g_RepairEnabled,"Explicit playdemo outside a comparison still disables repair");Repair::Sample kept;kept.Mask=Repair::All;repair.Observe(2,kept);auto keptCount=repair.Samples().size();auto wrongBytes=bindBytes;std::memset(wrongBytes.data()+536,0,260);std::memcpy(wrongBytes.data()+536,"cp_wrong",8);auto wrongFile=RecoveryDirectory()/"wrong-player-demo.dem";{std::ofstream out(wrongFile,std::ios::binary);out.write((const char*)wrongBytes.data(),wrongBytes.size());}check(!MirvFix_PlayerRepairBindPlayingDemo(wrongFile.string().c_str())&&g_RepairDemo==boundKey&&repair.Samples().size()==keptCount,"A mismatched map is rejected without losing the current binding or samples");wrongBytes=bindBytes;wrongBytes[1060]^=1;{std::ofstream out(wrongFile,std::ios::binary);out.write((const char*)wrongBytes.data(),wrongBytes.size());}check(!MirvFix_PlayerRepairBindPlayingDemo(wrongFile.string().c_str()),"A mismatched demo tick count is rejected");
 g_RepairDemo.clear();sequencerState.Index.File.clear();size_t commandsBeforeBinding=commands.size();repairButton("Start new player collection");check(g_RepairDemoDialog.IsOpened()&&g_RepairEditor.PendingEntity==1&&!g_RepairCollect&&repair.Samples().size()==keptCount,"Start without a known filename opens the file picker and preserves existing samples");g_RepairDemoDialog.Close();frame();frame();check(g_RepairEditor.PendingEntity<0&&!g_RepairCollect,"Cancelling the filename picker leaves collection stopped");
 repairButton("Start new player collection");CompleteRepairDemoSelection(bindFile);g_RepairDemoDialog.Close();frame();check(g_RepairCollect&&repair.UserId==42&&commands.size()==commandsBeforeBinding,"Choosing the playing file continues collection without reopening or seeking the demo");MirvFix_PlayerRepairEnd();repair.Observe(2,kept);OpenRepairDemoPicker();CompleteRepairDemoSelection(bindFile);g_RepairDemoDialog.Close();frame();check(!g_RepairCollect&&repair.Samples().size()==1,"Choosing a binding without Start preserves loaded repairs and does not collect");
g_RepairHooks=true;repairButton("Investigate angle snapping");repairButton("Use current tick +/- 66");repairButton("Record original angle diagnostic");check(MirvFix_PlayerAngleTraceActive()&&!g_RepairEnabled&&g_CampathSeekState.TargetTick==0&&g_CampathSeekState.AfterSeekMode==2,"The repair UI records original playback from demo start without deleting marks");MirvFix_PlayerAngleTraceEnd();g_CampathSeekState.TargetTick=-1;
 std::filesystem::remove(wrongFile);std::filesystem::remove(bindFile);g_RepairHooks=false; // Diagnostic capture is independent of sample collection and never substitutes its own values.
 {g_RepairHooks=true;g_RepairCollect=false;g_RepairDemo="trace-test";g_RepairEnabled=true;g_RepairEntity=1;
 struct Fields{float Pitch=-12,Yaw=20,Pose=.4f;} fields;diagnosticObject=&fields;Tf2FixRecvProp poseSlot{};poseSlot.Type=1;poseSlot.Offset=0;Tf2FixRecvTable poseMetadata{};poseMetadata.Name="pose slots";poseMetadata.Count=1;poseMetadata.Props=&poseSlot;Tf2FixRecvProp poseParent{};poseParent.Name="m_flPoseParameter";poseParent.Type=6;poseParent.Table=&poseMetadata;poseParent.Offset=int(reinterpret_cast<uintptr_t>(&fields.Pose)-reinterpret_cast<uintptr_t>(&fields));Tf2FixRecvTable rootMetadata{};rootMetadata.Name="DT_BaseAnimating";rootMetadata.Count=1;rootMetadata.Props=&poseParent;g_RepairPlayerTable=&rootMetadata;

 check(!MirvFix_PlayerAngleTraceBegin(1,20,10)&&!MirvFix_PlayerAngleTraceActive(),"Diagnostic refuses reversed ranges");check(!MirvFix_PlayerAngleTraceBegin(1,0,2001),"Diagnostic windows are bounded to 2000 ticks");check(MirvFix_PlayerAngleTraceBegin(1,10,20)&&!g_RepairEnabled,"Diagnostic starts original playback without enabling repair");
 diagnosticBoneCount=2;MirvTf2DiagnosticBones natural{};natural.Count=2;natural.Generation=1;natural.Frame=123;natural.ClientTime=99;natural.Time=.5f;natural.Call=42;natural.Success=natural.Output=true;natural.Mask=0x7ff00;for(int i=0;i<2;++i){natural.Matrix[i][0]=natural.Matrix[i][5]=natural.Matrix[i][10]=1;natural.Matrix[i][3]=10;natural.Matrix[i][7]=20;natural.Matrix[i][11]=30;}diagnosticBones.push_back(natural);
 g_MirvTime.Time=10.0/66;MirvFix_PlayerAngleTraceFrame(0);bool boneRow=false;for(const auto&r:g_PlayerAngleTrace.Rows)if(r.Stage==7&&r.Count==12)boneRow|=r.Frame==123&&r.Time==99&&r.Event==42&&r.Extra[2]==10&&r.Extra[6]==20&&r.Extra[10]==30;check(boneRow&&g_PlayerAngleTrace.BoneRows==2,"Natural matrices retain callback frame/time, call ID and all translation columns");check(g_PlayerAngleTrace.Metadata.size()==1&&g_PlayerAngleTrace.Offsets[2]==-1&&g_PlayerAngleTrace.Valid[2]>0,"Live pose capture works without a pose receive callback");Tf2FixRecvProp pitch{},pose{};g_RepairProperties.clear();g_RepairProperties[&pitch]={3,1,false};g_RepairProperties[&pose]={0,1,false,0};g_RepairProxySlots[0].Original=RepairOriginal;
 Tf2FixProxyData d{};d.Prop=&pitch;d.ObjectId=1;d.Value.Float=-12;g_MirvTime.Time=10.0/66;RepairReceive(0,&d,&fields,&fields.Pitch);check(fields.Pitch==-12&&d.Value.Float==-12,"Diagnostic preserves the incoming angle and original proxy output");d.Prop=&pose;d.Value.Float=.4f;RepairReceive(0,&d,&fields,&fields.Pose);MirvFix_PlayerAngleTraceFrame(0);fields.Pitch=80;fields.Pose=.9f;natural.Generation=999;natural.Count=0;natural.Call=43;natural.Frame=124;natural.Success=natural.Output=false;diagnosticBones.push_back(natural);MirvFix_PlayerAngleTraceFrame(1);MirvFix_PlayerAngleTraceFrame(2);bool failedCall=false;for(const auto&r:g_PlayerAngleTrace.Rows)failedCall|=r.Stage==7&&r.Event==43&&r.Frame==124&&r.Field==g_PlayerAngleTrace.NameIds.at("setup_bones.success")&&r.Value==0;check(failedCall,"Failed natural calls remain visible even without skeleton metadata");
 auto row=[&](int stage,int field,float value){for(auto &r:g_PlayerAngleTrace.Rows)if(r.Stage==stage&&r.Field==field&&std::abs(r.Value-value)<1e-5)return true;return false;};check(row(0,0,-12)&&row(2,0,-12)&&row(4,0,80),"Diagnostic distinguishes normal receive input/output from a later stored-angle spike");check(row(3,2,.4f)&&row(4,2,.9f),"Pose slots are sampled separately before and after render processing");check(row(5,26,0)&&row(5,27,0)&&row(5,28,0),"Entity render-angle fields are recorded when available");
 auto n=g_PlayerAngleTrace.Rows.size();d.ObjectId=2;RepairReceive(0,&d,&fields,&fields.Pose);check(g_PlayerAngleTrace.Rows.size()==n,"Other players cannot contaminate a diagnostic");repairTestUser=43;MirvFix_PlayerAngleTraceFrame(1);check(g_PlayerAngleTrace.Rows.size()==n,"A reused entity slot with another user is not sampled");repairTestUser=42;d.ObjectId=1;
 diagnosticObject=nullptr;MirvFix_PlayerAngleTraceFrame(1);check(std::isnan(g_PlayerAngleTrace.Rows[n+0].Value),"Unavailable live storage is recorded as unavailable rather than zero");diagnosticObject=&fields;
 auto csv=RecoveryDirectory()/"player-angle-diagnostic.csv";check(!MirvFix_PlayerAngleTraceSave(csv.wstring().c_str()),"An active capture cannot export an incomplete changing buffer");g_MirvTime.Time=21.0/66;MirvFix_PlayerAngleTraceFrame(1);check(!MirvFix_PlayerAngleTraceActive()&&MirvFix_PlayerAngleTraceSave(csv.wstring().c_str()),"Capture completes at the end tick and exports CSV");std::ifstream in(csv);std::string contents((std::istreambuf_iterator<char>(in)),{});check(contents.find("coverage.render_start")!=std::string::npos&&contents.find("bone_output")!=std::string::npos&&contents.find("status,event")!=std::string::npos,"CSV includes per-stage coverage, matrix events and explicit availability statuses");check(contents.find("receive_raw")!=std::string::npos&&contents.find("render_start")!=std::string::npos&&contents.find("eye_pitch,80")!=std::string::npos,"Saved diagnostic contains distinct receive/render evidence");check(!MirvFix_PlayerAngleTraceSave(csv.wstring().c_str()),"Diagnostic export refuses existing filenames");std::filesystem::remove(csv);
 check(MirvFix_PlayerAngleTraceBegin(1,10,20),"Another bounded diagnostic can start");g_MirvTime.Time=15.0/66;d.Prop=&pitch;d.Value.Float=-12;RepairReceive(0,&d,&fields,&fields.Pitch);g_MirvTime.Time=0;MirvFix_PlayerAngleTraceFrame(1);check(g_PlayerAngleTrace.Rows.empty()&&g_PlayerAngleTrace.Offsets[0]==-1,"Backward seeks clear diagnostic rows and stale field bindings before a new pass");g_PlayerAngleTrace.Rows.resize(250000);AngleTraceAppend(10,0,0,0);check(!MirvFix_PlayerAngleTraceActive()&&g_PlayerAngleTrace.Rows.size()==250000,"Diagnostic storage stops at its row cap");g_PlayerAngleTrace=PlayerAngleTrace{};
 // Metadata discovery includes pose slots, which never become repairable position channels.
 Tf2FixRecvProp slots[2]{};for(int i=0;i<2;++i){slots[i].Type=1;slots[i].Proxy=RepairOriginal;slots[i].Offset=i*4;}Tf2FixRecvTable poseTable{};poseTable.Name="pose slots";poseTable.Count=2;poseTable.Props=slots;Tf2FixRecvProp poseArray{};poseArray.Name="m_flPoseParameter";poseArray.Type=6;poseArray.Table=&poseTable;Tf2FixRecvTable anim{};anim.Name="DT_BaseAnimating";anim.Count=1;anim.Props=&poseArray;std::set<Tf2FixRecvTable*> visited;g_RepairProperties.clear();FindRepairProperties(&anim,visited);check(g_RepairProperties.at(&slots[0]).Pose==0&&g_RepairProperties.at(&slots[1]).Pose==1,"Pose slots are discovered from receive metadata");

 // Resolve UtlVector locations from their proxy metadata, rather than guessing player offsets.
 struct Extra{void*Functions[4]{};int Stride=12,Offset=128,Maximum=2;} extra;Tf2FixRecvProp layerFields[3]{};layerFields[0].Name="m_nSequence";layerFields[0].Type=0;layerFields[1].Name="m_flCycle";layerFields[1].Type=1;layerFields[1].Offset=4;layerFields[2].Name="m_flWeight";layerFields[2].Type=1;layerFields[2].Offset=8;Tf2FixRecvTable layerTable{};layerTable.Name="DT_AnimationLayer";layerTable.Count=3;layerTable.Props=layerFields;Tf2FixRecvProp elements[3]{};elements[0].Name="lengthproxy";elements[0].Extra=&extra;for(int i=1;i<3;++i){elements[i].Extra=&extra;elements[i].Stride=i-1;elements[i].Table=&layerTable;}Tf2FixRecvTable vectorTable{};vectorTable.Name="overlay vector";vectorTable.Count=3;vectorTable.Props=elements;Tf2FixRecvProp overlay{};overlay.Name="m_AnimOverlay";overlay.Type=6;overlay.Table=&vectorTable;Tf2FixRecvTable overlayRoot{};overlayRoot.Name="DT_OverlayVars";overlayRoot.Count=1;overlayRoot.Props=&overlay;Tf2FixRecvProp wrapper{};wrapper.Name="overlay_vars";wrapper.Type=6;wrapper.Table=&overlayRoot;Tf2FixRecvTable playerOverlay{};playerOverlay.Name="DT_BaseAnimatingOverlay";playerOverlay.Count=1;playerOverlay.Props=&wrapper;std::vector<AngleTraceField> descriptors;std::set<Tf2FixRecvTable*> path;AngleTraceDiscover(&playerOverlay,0,descriptors,path);check(descriptors.size()==6&&descriptors[3].Access.Element==1&&descriptors[3].Access.VectorOffset==128&&descriptors[3].Access.Stride==12,"Valve's overlay_vars wrapper resolves layer vector location, element and stride");g_RepairPlayerTable=&playerOverlay;check(MirvFix_PlayerAngleTraceBegin(1,10,20)&&std::string(MirvFix_PlayerAngleTraceStatus()).find("6 layer fields")!=std::string::npos,"Diagnostic preflight reports actual resolved layer coverage");g_MirvTime.Time=10.0/66;AngleTraceAppend(10,3,0,0);MirvFix_PlayerAngleTraceEnd();auto layerCsv=RecoveryDirectory()/"layer-coverage.csv";check(MirvFix_PlayerAngleTraceSave(layerCsv.wstring().c_str()),"Layer coverage can be exported after stopping");std::ifstream layerInput(layerCsv);std::string layerContents((std::istreambuf_iterator<char>(layerInput)),{});check(layerContents.find("layer_fields_resolved,6")!=std::string::npos,"Saved summary exposes the resolved layer-field count");std::filesystem::remove(layerCsv);extra.Maximum=99;descriptors.clear();AngleTraceDiscover(&playerOverlay,0,descriptors,path);check(descriptors.empty(),"An incompatible UtlVector proxy layout is rejected");
g_RepairProperties.clear();g_RepairHooks=false;diagnosticObject=nullptr;g_RepairPlayerTable=nullptr;diagnosticBoneCount=0;
 }



 }

 engine.Playing=true;engine.HaveInfo=true;engine.Loading=false;demo.TotalTicks=1000;g_MirvTime.Time=900.0/66;const int actualCacheTick=demo.GetDemoPlaybackTick();g_ShowSequencer=true;g_ShowCurveEditor=false;SetOpen(true);MirvCampathPreview_SetActive(false);ImGui::SetWindowPos("HLAE Sequencer",{20,20});ImGui::SetWindowSize("HLAE Sequencer",{1250,950});ImGui::SetWindowFocus("HLAE Sequencer");if(auto*w=ImGui::FindWindowByName("HLAE Sequencer")){w->Scroll.y=0;w->ScrollTarget.y=FLT_MAX;}
 g_SceneCache.Clear();advancedfx::SceneCache::Frame cachedFrame;cachedFrame.DemoTime=300*SceneTickInterval();cachedFrame.ClientTime=10;g_SceneCache.Append(cachedFrame);cachedFrame.DemoTime=301*SceneTickInterval();cachedFrame.ClientTime=10+SceneTickInterval();g_SceneCache.Append(cachedFrame);
 frame();frame();check(widgets.count("Cached preview")&&widgets.count("Seek actual demo here"),"Cached mode and explicit live seek belong to the sequencer");
 // Work-range handles share the main ruler, clamp against each other, and respect edit locks.
 g_WorkTransport=WorkTransport::Idle;g_WorkLoop=false;g_LockKeyTimes=false;g_WorkIn=100;g_WorkOut=108;ImGui::TestSetNeoView(100,100);
 for(auto*w:ImGui::GetCurrentContext()->Windows)if(std::string(w->Name).find("seq_child")!=std::string::npos)ImGui::SetScrollY(w,0);
 frame();frame();check(viewStart<=100&&viewEnd>=108,"Work range test view includes both endpoint ticks");
 check(spanPoints.count("In (drag to edit)")&&spanPoints.count("Out (drag to edit)"),"Work range renders independently draggable In/Out points");
 {auto inPoint=spanPoints.at("In (drag to edit)"),outPoint=spanPoints.at("Out (drag to edit)");frame(inPoint);frame(inPoint,true);frame(outPoint,true);frame(outPoint,false);check(g_WorkIn==107&&g_WorkOut==108,"Dragging Work range In clamps before Out");}
 g_WorkIn=100;g_WorkOut=108;frame();{auto inPoint=spanPoints.at("In (drag to edit)"),outPoint=spanPoints.at("Out (drag to edit)");frame(outPoint);frame(outPoint,true);frame(inPoint,true);frame(inPoint,false);check(g_WorkIn==100&&g_WorkOut==101,"Dragging Work range Out clamps after In");}
 g_WorkIn=100;g_WorkOut=108;g_LockKeyTimes=true;frame();{auto inPoint=spanPoints.at("In (drag to edit)"),outPoint=spanPoints.at("Out (drag to edit)");frame(inPoint);frame(inPoint,true);frame(outPoint,true);frame(outPoint,false);check(g_WorkIn==100&&g_WorkOut==108,"Work range handles cannot be edited while key times are locked");}
 g_LockKeyTimes=false;g_WorkIn=g_WorkOut=-1;frame();
 // Restore the full-demo viewport before testing cached keyframes and camera clips.
 ImGui::TestSetNeoView(1,0);frame();frame();check(viewStart<=300&&viewEnd>=300,"Work range interaction test restores the full Sequencer view");
 button("Cached preview");frame();check(SceneCacheView()!=nullptr,"Enabling sequencer cached mode selects covered time");
 bool cacheTrack=false,actualMarker=false;for(auto &span:spans){cacheTrack|=span.Caption=="Recorded scene coverage";actualMarker|=span.Caption=="Actual demo position";}check(cacheTrack&&actualMarker,"Sequencer draws cached coverage and a distinct actual-demo marker");
 advancedfx::SceneCache::Frame bakeSample;const double cursorBeforeBake=g_SceneCursor;check(SampleCameraScene(10+.5*SceneTickInterval(),bakeSample)&&std::abs(bakeSample.ClientTime-(10+.5*SceneTickInterval()))<1e-9&&g_SceneCursor==cursorBeforeBake,"Bake target sampling interpolates historical poses without moving preview time");check(!SampleCameraScene(999,bakeSample)&&g_SceneCursor==cursorBeforeBake,"Bake target sampling rejects missing coverage without live fallback");
 // Saved-camera and sequence preview must exclusively own the camera while the cache owns time.
 testRigPreview=true;const double oldPathPreviewTime=MirvCampathPreview_GetTime();ScenePreviewTick(301);check(!g_CampathPreviewActive&&g_SequencerFrame==301,"Cached rig scrubbing does not enter native campath preview");SceneCacheFollowCameraTime(10);check(g_SequencerFrame==301,"Inactive path callbacks cannot move the sequence cursor");check(!MirvCampathPreview_SetTime(0)&&MirvCampathPreview_GetTime()==oldPathPreviewTime,"Path endpoint edits cannot take over a rig sequence");testRigPreview=false;ScenePreviewTick(300);
 auto gapFrame=cachedFrame;gapFrame.DemoTime=320*SceneTickInterval();gapFrame.ClientTime=12+20*SceneTickInterval();g_SceneCache.Append(gapFrame);ScenePreviewTick(310);double mappedClient=0,mappedDemo=0;check(CinematicClock(320*SceneTickInterval(),false,mappedClient)&&std::abs(mappedClient-gapFrame.ClientTime)<1e-9&&CinematicClock(mappedClient,true,mappedDemo)&&std::abs(mappedDemo-gapFrame.DemoTime)<1e-9,"Cinematic export maps recorded tick/client endpoints without assuming a constant offset");check(!SceneCacheView()&&std::abs(EditingClientTime(999)-(10+10*SceneTickInterval()+18.0/19))<1e-6,"Missing cached coverage keeps the historical clock instead of jumping to live time");g_SceneCache.Clear();cachedFrame.DemoTime=300*SceneTickInterval();cachedFrame.ClientTime=10;g_SceneCache.Append(cachedFrame);cachedFrame.DemoTime=301*SceneTickInterval();cachedFrame.ClientTime=10+SceneTickInterval();g_SceneCache.Append(cachedFrame);ScenePreviewTick(300);
 size_t beforeCachedSeek=commands.size();sequencerState.GoToTick=300;button("Go");check(commands.size()==beforeCachedSeek&&demo.GetDemoPlaybackTick()==actualCacheTick,"Cached tick navigation does not issue a demo seek");check(SceneCacheView()&&std::abs(SceneCacheView()->ClientTime-10)<1e-6,"Sequencer playhead resolves cached client time");path.Clear();path.PositionInterpMethod_set(CamPath::DI_CUSTOM);path.RotationInterpMethod_set(CamPath::QI_CUSTOM);path.FovInterpMethod_set(CamPath::DI_CUSTOM);path.Add(10-path.GetOffset(),CamPathValue(0,0,0,0,0,0,90));path.Add(11-path.GetOffset(),CamPathValue(100,0,0,0,0,0,90));check(MirvCampathPreview_SetActive(true),"Camera path preview can be enabled with cached navigation");ScenePreviewTick(300);check(std::abs(MirvCampathPreview_GetTime()-(10-path.GetOffset()))<1e-6,"Camera and cached entities share the sequencer playhead time");
 button("Seek actual demo here");check(commands.back().find("demo_gototick 300")!=std::string::npos,"Explicit actual-demo seek uses the cached playhead tick");check(sequencerLabels.count(300)&&sequencerLabels.at(300)==0,"Cached keyframes are drawn at historical ticks rather than the live clock offset");

 // Author a camera-source clip from the cached playhead through the actual panel.
 g_FocusCameraClipsResources=true;ImGui::SetWindowFocus("HLAE Inspector");frame();frame();frame();check(widgetInWindow("Start tick","HLAE Inspector")&&widgetInWindow("Add camera clip","HLAE Inspector")&&widgetInWindow("New camera clip at playhead","HLAE Studio"),"Clip creation supports explicit tick and playhead shortcut");typeCommandField("Start tick","300");frame();buttonInWindow("Camera clip source","HLAE Inspector");auto *cameraSourcePopup=findActiveComboPopup();check(cameraSourcePopup!=nullptr,"Camera source chooser opens its popup");buttonInWindow(document.GetName(document.GetActive()).c_str(),cameraSourcePopup->Name);buttonInWindow("Add camera clip","HLAE Inspector");check(testCameraClips.size()==1&&std::abs(testCameraClips.front().Time-10)<1e-6&&testCameraClips.front().Campath,"Camera clip creation maps the cached tick to its historical client time");ImGui::SetWindowFocus("HLAE Sequencer");frame();bool cameraSourceSpan=false;for(const auto&s:spans)cameraSourceSpan|=s.Caption==document.GetName(document.GetActive());check(cameraSourceSpan,"Camera source clips are drawn on their own timeline track");auto clipPoint=spanPoints.at(document.GetName(document.GetActive()));const double beforeClipDrag=testCameraClips.front().Time;
  const auto clipBounds=spanBounds.at(document.GetName(document.GetActive()));
  // The source block extends beyond the synthetic 1600px display at this zoom.
  // Click its visible portion rather than the geometrical center, which can be
  // outside the ImGui window and therefore cannot receive hover/click events.
  const float visibleRight=ImGui::GetIO().DisplaySize.x-60.0f;
  const float visibleLeft=clipBounds.Min.x+8.0f;
  const float visibleEnd=(std::min)(clipBounds.Max.x-8.0f,visibleRight-25.0f);
  check(visibleLeft<=visibleEnd,"Camera source span has a visible hit area for dragging");
  clipPoint.x=std::clamp(clipPoint.x,visibleLeft,visibleEnd);
  check(clipPoint.x>=clipBounds.Min.x && clipPoint.x+25.0f<=ImGui::GetIO().DisplaySize.x,
        "Camera source drag test chooses a visible point within the span");
  frame(clipPoint);frame(clipPoint,true);frame(ImVec2(clipPoint.x+25,clipPoint.y),true);frame(ImVec2(clipPoint.x+25,clipPoint.y),false);frame();
  check(testCameraClips.front().Time>beforeClipDrag,"Dragging a camera source block moves its start time");check(widgets.count("Position easing")&&widgets.count("Rotation easing")&&widgets.count("FOV easing"),"Camera clip editor exposes independent transition easing");
  auto secondCameraClip=testCameraClips.front();secondCameraClip.Id=1;secondCameraClip.Time=testCameraClips.front().Time+0.5;secondCameraClip.Blend=0;secondCameraClip.TransitionOffset=0;testCameraClips.push_back(secondCameraClip);g_SelectedCameraClip=~std::uint64_t(0);frame();frame();
  const std::uint64_t cameraA=std::uint64_t(0)^(std::uint64_t(1)<<63),cameraB=std::uint64_t(1)^(std::uint64_t(1)<<63);
  clickSpanSelection(cameraA);check(ImGui::TestIsNeoTimelineSpanSelected(cameraA),"Plain-click selects a camera source clip");
  clickSpanSelection(cameraB,true);check(ImGui::TestIsNeoTimelineSpanSelected(cameraA)&&ImGui::TestIsNeoTimelineSpanSelected(cameraB),"Ctrl-click adds a camera source clip to the group");
  clickSpanSelection(cameraA);check(ImGui::TestIsNeoTimelineSpanSelected(cameraA)&&ImGui::TestIsNeoTimelineSpanSelected(cameraB),"Plain-clicking a selected camera source preserves the group");
  const double cameraTime0=testCameraClips[0].Time,cameraTime1=testCameraClips[1].Time;
  auto cameraBounds=spanSelectionBounds.at(cameraA);const ImVec2 cameraGroupDragPoint((cameraBounds.Min.x+cameraBounds.Max.x)*.5f,(cameraBounds.Min.y+cameraBounds.Max.y)*.5f);
  frame(cameraGroupDragPoint,false);frame(cameraGroupDragPoint,true);frame({cameraGroupDragPoint.x+25,cameraGroupDragPoint.y},true);frame({cameraGroupDragPoint.x+25,cameraGroupDragPoint.y},false);frame();
  const auto movedCamera0=std::find_if(testCameraClips.begin(),testCameraClips.end(),[](const auto &clip){return clip.Id==0;});
  const auto movedCamera1=std::find_if(testCameraClips.begin(),testCameraClips.end(),[](const auto &clip){return clip.Id==1;});
  check(movedCamera0!=testCameraClips.end()&&movedCamera1!=testCameraClips.end()&&movedCamera0->Time>cameraTime0&&movedCamera1->Time>cameraTime1,
        "Dragging one selected camera source moves the entire camera-clip group");
  check(movedCamera0!=testCameraClips.end()&&movedCamera1!=testCameraClips.end()&&
        std::abs((movedCamera0->Time-cameraTime0)-(movedCamera1->Time-cameraTime1))<1e-6,
        "Group-moving camera sources preserves their relative timing offsets");
  clickSpanSelection(cameraA,false,false,true);check(ImGui::IsPopupOpen("Clip options",ImGuiPopupFlags_AnyPopupId),"Right-clicking a selected camera source opens group actions");
  button("Delete selected camera clips (2)");
  check(testCameraClips.empty(),"Delete selected camera clips removes the complete selected group in one operation");
  button("Enable camera sequence");check(testSequence,"Sequence preview checkbox controls the camera mixer");button("Enable camera sequence");button("Clear camera clips");check(testCameraClips.empty(),"The Resources clip manager clears authored clips");frame();

 auto sceneCommand=[&](std::initializer_list<const char*> words){struct Args:advancedfx::ICommandArgs{std::vector<const char*> V;int ArgC()override{return int(V.size());}const char*ArgV(int i)override{return V.at(i);}}a;a.V=words;TestNativeCacheCommand(&a);};
 SetOpen(false);size_t cacheCommandsBefore=commands.size();sceneCommand({"mirv_cache","goto","300"});check(g_SequencerFrame==300,"Cache console goto shares sequencer cursor");sceneCommand({"mirv_cache","preview","1"});check(g_SequencerFrame==300,"Repeated preview enable preserves cached playhead");sceneCommand({"mirv_cache","step","1"});check(g_SequencerFrame==301,"Cache console step advances the same playhead");sceneCommand({"mirv_cache","step","2147483647"});check(g_SequencerFrame==301,"Stepping clamps safely at retained bounds");sceneCommand({"mirv_cache","goto","9999"});sceneCommand({"mirv_cache","goto","nan"});check(g_SequencerFrame==301,"Invalid absolute cached ticks preserve the cursor");
 sceneCommand({"mirv_cache","goto","300"});sceneCommand({"mirv_cache","rate","66"});g_SceneScrubLast=std::chrono::steady_clock::now()-std::chrono::seconds(1);SceneCacheFrame();check(g_SequencerFrame==301,"Held scrub rate advances and clamps without demo seeking");sceneCommand({"mirv_cache","rate","0"});check(g_SceneScrubRate==0,"Key-release command stops continuous scrubbing");check(commands.size()==cacheCommandsBefore,"All cached console navigation leaves actual demo playback untouched");
 sceneCommand({"mirv_cache","goto","300"});sceneCommand({"mirv_cache","rate","1"});g_SceneScrubLast=std::chrono::steady_clock::now()-std::chrono::milliseconds(100);SceneCacheFrame();sceneCommand({"mirv_cache","rate","0"});double fractionalCursor=g_SceneCursor;check(fractionalCursor>300*SceneTickInterval()&&fractionalCursor<301*SceneTickInterval()&&g_SequencerFrame==300&&SceneCacheView(),"Continuous cached rate advances between ticks for smooth interpolation");
 sceneCommand({"mirv_cache","rate","-1"});g_SceneScrubLast=std::chrono::steady_clock::now()-std::chrono::milliseconds(50);SceneCacheFrame();sceneCommand({"mirv_cache","rate","0"});check(g_SceneCursor<fractionalCursor&&g_SceneCursor>=300*SceneTickInterval(),"Reverse rate retains sub-tick precision");ScenePreviewTick(301);MirvCampathPreview_SetActive(false);
 check(!MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_LEFT,0)&&g_SequencerFrame==301,"Unmodified arrows do not scrub cached scenes");
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_CONTROL,1LL<<24);
 check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_LEFT,0)&&g_SequencerFrame==300,"Right Ctrl+Left scrubs without classic preview");
 MirvCampathPreview_KeyEvent(WM_KEYUP,VK_CONTROL,1LL<<24);
 check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_LEFT,1LL<<30)&&g_SequencerFrame==300,"Releasing modifier first does not turn held cache key into camera travel");
 check(MirvCampathPreview_KeyEvent(WM_KEYUP,VK_LEFT,0),"Cache key release remains consumed after modifier release");
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RCONTROL,0);check(MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_END,0)&&g_SequencerFrame==301,"Right Ctrl+End selects retained end");MirvCampathPreview_KeyEvent(WM_KEYUP,VK_END,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RCONTROL,0);check(commands.size()==cacheCommandsBefore,"Cached chords never issue a demo seek on release");
 g_Hook_VClient_RenderView.Menu=true;check(!MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_LEFT,0)&&g_SequencerFrame==301,"Source menus retain cached navigation key priority");g_Hook_VClient_RenderView.Menu=false;sceneCommand({"mirv_cache","rate","66"});MirvCampathPreview_ReleaseKeys();check(g_SceneScrubRate==0,"Focus/input handoff releases held cached scrubbing");
 // Camera-key jumps must select the key and update the cached clock, including a
 // sub-tick key and a nonzero path offset. Drawing the overlay must not undo it.
 path.SelectAll();path.Clear();path.SetOffset(2);const double middleTime=10+.4*SceneTickInterval();
 path.Add(8,CamPathValue(0,0,0,0,0,0,90));path.Add(middleTime-2,CamPathValue(1,0,0,0,0,0,90));path.Add(8+SceneTickInterval(),CamPathValue(2,0,0,0,0,0,90));
 check(MirvCampathPreview_SetActive(true),"Native path preview can run beside cached preview");ScenePreviewTick(300);
 auto selectedOnly=[&](size_t want){size_t index=0;for(auto it=path.GetBegin();it!=path.GetEnd();++it,++index)if(it.GetValue().Selected!=(index==want))return false;return true;};
 sceneCommand({"mirv_cache","rate","66"});MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_UP,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_UP,0);
 check(selectedOnly(1)&&std::abs(MirvCampathPreview_GetTime()-(middleTime-2))<1e-9,"Unmodified Up jumps to and selects the next campath key");
 check(SceneCacheView()&&std::abs(SceneCacheView()->ClientTime-middleTime)<1e-9,"Camera-key jump also moves the cached scene to the exact historical time");check(g_SceneScrubRate==0,"A native key jump stops an existing cache scrub rate");
 SetOpen(true);frame();frame();check(selectedOnly(1)&&std::abs(MirvCampathPreview_GetTime()-(middleTime-2))<1e-9,"Overlay redraw preserves selected sub-tick camera key");SetOpen(false);
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_UP,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_UP,0);check(selectedOnly(2)&&g_SequencerFrame==301,"Subsequent native key jump selects next key and moves scene playhead");
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_HOME,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_HOME,0);check(selectedOnly(0)&&g_SequencerFrame==300,"Unmodified Home selects first camera key rather than cache bounds");
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RCONTROL,0);MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RIGHT,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RIGHT,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RCONTROL,0);check(g_SequencerFrame==301&&selectedOnly(0),"Cache chord moves scene cursor without changing camera key selection");check(commands.size()==cacheCommandsBefore,"Mixed cached and camera-key navigation never seeks actual demo");
 path.Add(9,CamPathValue(3,0,0,0,0,0,90));MirvCampathPreview_SetTime(9);check(!SceneCacheView(),"Camera key outside retained history cannot display stale cached entities");
 ScenePreviewTick(300);SetOpen(true);io.AddKeyEvent(ImGuiKey_RightCtrl,true);frame();io.AddKeyEvent(ImGuiKey_RightArrow,true);frame();check(g_SequencerFrame==301,"Overlay supports the same Right Ctrl cache chord");io.AddKeyEvent(ImGuiKey_RightArrow,false);io.AddKeyEvent(ImGuiKey_RightCtrl,false);frame();check(commands.size()==cacheCommandsBefore,"Releasing overlay cache chord cannot seek real demo");SetOpen(false);
 cachedFrame.DemoTime=302*SceneTickInterval();cachedFrame.ClientTime=10+2*SceneTickInterval();check(g_SceneCache.Append(cachedFrame),"Extend scene coverage past camera path endpoint");
 path.SelectAll();path.Clear();path.SetOffset(2);path.Add(8,CamPathValue(0,0,0,0,0,0,90));path.Add(8+SceneTickInterval(),CamPathValue(1,0,0,0,0,0,90));ScenePreviewTick(302);MirvCampathPreview_Update();check(g_SequencerFrame==302&&SceneCacheView()&&std::abs(SceneCacheView()->ClientTime-cachedFrame.ClientTime)<1e-9,"Idle camera clamping cannot pull cached cursor back inside path bounds");
 path.PositionInterpMethod_set(CamPath::DI_CUBIC);MirvCampathPreview_SetTime(8);MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_UP,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_UP,0);check(selectedOnly(1)&&g_SequencerFrame==301,"Cubic path key jump also selects and synchronizes the cached scene");
 path.SelectAll();path.Clear();path.SetOffset(2);path.Add(8,CamPathValue(0,0,0,0,0,0,90));check(!path.CanEval(),"Single-key path has no evaluable interpolation");MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_END,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_END,0);check(selectedOnly(0)&&g_SequencerFrame==300,"Native jump selects and synchronizes a key even without evaluable interpolation");
 sceneCommand({"mirv_cache","preview","0"});check(!SceneCachePreviewActive()&&!SceneCacheView(),"Console can leave cached preview with overlay closed");

 // Closed-overlay cache scrubbing must keep repeating with no further Windows
 // key-down messages, even while demo time/framecount is frozen.
 MirvCampathPreview_SetActive(false);MirvCampathPreview_ReleaseKeys();SetOpen(false);g_SceneCache.Clear();
 for(int i=0;i<=1000;++i){advancedfx::SceneCache::Frame f;f.DemoTime=i*SceneTickInterval();f.ClientTime=20+f.DemoTime;g_SceneCache.Append(f);}
 g_ScenePreview=true;ScenePreviewTick(500);const size_t beforeHeldCommands=commands.size();
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RCONTROL,0);MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_LEFT,0);check(g_SequencerFrame==499,"Cache chord still steps immediately on press");
 MirvCampathPreview_Update();check(g_SequencerFrame==499,"Held cache navigation waits for its repeat delay");
 testTick+=300;MirvCampathPreview_Update();check(g_SequencerFrame<499,"Cache hold repeats from frame updates without another key-down message");
 int beforeRepeat=g_SequencerFrame;MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_LEFT,1LL<<30);check(g_SequencerFrame==beforeRepeat,"OS repeat messages cannot double-step or restart the held-key clock");
 for(int i=0;i<120;++i){testTick+=33;MirvCampathPreview_Update();}check(g_SequencerFrame<beforeRepeat-100&&g_SequencerFrame>0,"Holding cache navigation continues for several seconds inside retained coverage");
 int beforeStall=g_SequencerFrame;testTick+=3000;MirvCampathPreview_Update();check(g_SequencerFrame>=beforeStall-3,"A render stall cannot create an unbounded held-key jump");
 MirvCampathPreview_KeyEvent(WM_KEYUP,VK_LEFT,0);int releasedTick=g_SequencerFrame;testTick+=1000;MirvCampathPreview_Update();check(g_SequencerFrame==releasedTick,"Arrow release stops frame-driven cache repeats");
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RIGHT,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RCONTROL,0);releasedTick=g_SequencerFrame;testTick+=1000;MirvCampathPreview_Update();check(g_SequencerFrame==releasedTick,"Releasing Right Ctrl first also stops held navigation");MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RIGHT,0);
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RCONTROL,0);MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_DOWN,0);g_Hook_VClient_RenderView.Menu=true;releasedTick=g_SequencerFrame;testTick+=1000;MirvCampathPreview_Update();check(g_SequencerFrame==releasedTick,"Source menus suspend frame-driven cache scrubbing");g_Hook_VClient_RenderView.Menu=false;MirvCampathPreview_ReleaseKeys();testTick+=1000;MirvCampathPreview_Update();check(g_SequencerFrame==releasedTick,"Focus/input handoff clears held repeat state");check(commands.size()==beforeHeldCommands,"Held cache navigation never issues an actual demo seek");
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RCONTROL,0);MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_LEFT,0);MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RIGHT,0);int opposingTick=g_SequencerFrame;testTick+=1000;MirvCampathPreview_Update();check(g_SequencerFrame==opposingTick,"Opposing held cache arrows cancel without oscillating scene poses");MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RIGHT,0);testTick+=100;MirvCampathPreview_Update();check(g_SequencerFrame<opposingTick,"Releasing one opposite arrow resumes the remaining held direction");MirvCampathPreview_KeyEvent(WM_KEYUP,VK_LEFT,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RCONTROL,0);
 path.SelectAll();path.Clear();path.SetOffset(0);path.PositionInterpMethod_set(CamPath::DI_CUSTOM);path.RotationInterpMethod_set(CamPath::QI_CUSTOM);path.FovInterpMethod_set(CamPath::DI_CUSTOM);path.Add(20,CamPathValue(0,0,0,0,0,0,90));path.Add(20+1000*SceneTickInterval(),CamPathValue(100,0,0,0,0,0,90));MirvCampathPreview_SetActive(true);ScenePreviewTick(500);
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RCONTROL,0);MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RIGHT,0);for(int i=0;i<60;++i){testTick+=33;MirvCampathPreview_Update();}check(g_SequencerFrame>550&&std::abs(MirvCampathPreview_GetTime()-SceneCacheView()->ClientTime)<1e-8,"Held cached scrubbing survives repeated camera evaluations with path preview active");MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RIGHT,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RCONTROL,0);

 // Held cache keys advance fractionally, with overlay both closed and open.
 MirvCampathPreview_SetActive(false);MirvCampathPreview_ReleaseKeys();ScenePreviewTick(500);
 MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RCONTROL,0);MirvCampathPreview_KeyEvent(WM_KEYDOWN,VK_RIGHT,0);check(g_SequencerFrame==501,"A cache arrow tap remains one exact tick");testTick+=307;MirvCampathPreview_Update();double heldFraction=g_SceneCursor/SceneTickInterval();check(heldFraction>501&&std::abs(heldFraction-std::round(heldFraction))>1e-5,"Holding a cache arrow publishes sub-tick poses with overlay closed");MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RIGHT,0);MirvCampathPreview_KeyEvent(WM_KEYUP,VK_RCONTROL,0);
 ScenePreviewTick(500);SetOpen(true);g_ShowSequencer=true;g_ShowCurveEditor=false;frame();frame();io.AddKeyEvent(ImGuiKey_RightCtrl,true);io.AddKeyEvent(ImGuiKey_RightArrow,true);frame();for(int i=0;i<25;++i)frame();heldFraction=g_SceneCursor/SceneTickInterval();check(heldFraction>501&&std::abs(heldFraction-std::round(heldFraction))>1e-5,"Overlay arrow holds use the same fractional scrub behavior");io.AddKeyEvent(ImGuiKey_RightArrow,false);io.AddKeyEvent(ImGuiKey_RightCtrl,false);frame();double stoppedCursor=g_SceneCursor;for(int i=0;i<4;++i)frame();check(g_SceneCursor==stoppedCursor,"Releasing overlay arrow chord stops continuous movement");
 ScenePreviewTick(550);ImGui::TestSetNeoView(10,500);frame();frame();auto pointer=ImGui::TestNeoPlayheadPoint(550);auto fractionalPoint=ImGui::TestNeoPlayheadPoint(550.35);size_t beforePointer=commands.size();ImGui::FocusWindow(ImGui::FindWindowByName("HLAE Sequencer"));frame(pointer);frame(pointer,true);frame(fractionalPoint,true);double draggedTick=g_SceneCursor/SceneTickInterval();if(std::abs(draggedTick-550.35)>=.1)std::cerr<<"fractional pointer got="<<g_SceneCursor/SceneTickInterval()<<" display="<<ImGui::TestNeoDisplayFrame()<<" point="<<pointer.x<<","<<pointer.y<<" target="<<fractionalPoint.x<<","<<fractionalPoint.y<<" view="<<viewStart<<".."<<viewEnd<<" end="<<seqEnd<<"\n";check(std::abs(draggedTick-550.35)<.1&&std::abs(draggedTick-std::round(draggedTick))>.01,"Cached playhead mouse dragging evaluates fractional demo ticks");check(std::abs(ImGui::TestNeoDisplayFrame()-draggedTick)<1e-6,"Rendered playhead follows its fractional preview position");frame(fractionalPoint,false);frame();check(std::abs(g_SceneCursor/SceneTickInterval()-draggedTick)<1e-6&&commands.size()==beforePointer,"Releasing playhead preserves fractional time without seeking the live demo");auto releasedPointer=ImGui::TestNeoPlayheadPoint(draggedTick);frame(releasedPointer);frame(releasedPointer,true);frame({seqRect.Max.x+200,releasedPointer.y},true);check(g_SceneCursor/SceneTickInterval()<=viewEnd+.001&&g_SceneCursor/SceneTickInterval()>=viewStart,"Dragging past the ruler clamps cached time to the visible range");frame({seqRect.Max.x+200,releasedPointer.y},false);
 // Camera-key navigation rounds its integer label, but the fractional pointer
 // must remain clickable at high zoom without snapping to that label.
 SceneCacheFollowCameraTime(20+550.8*SceneTickInterval());ImGui::TestSetNeoView(500,550);frame();frame();check(g_SequencerFrame==551&&std::abs(ImGui::TestNeoDisplayFrame()-550.8)<.001,"Fractional camera-key time retains its exact playhead display beside the rounded tick label");auto finePointer=ImGui::TestNeoPlayheadPoint(550.8),fineTarget=ImGui::TestNeoPlayheadPoint(550.85);frame(finePointer);frame(finePointer,true);frame(fineTarget,true);check(std::abs(g_SceneCursor/SceneTickInterval()-550.85)<.01,"Fractional playhead remains draggable after camera-key navigation at high zoom");frame(fineTarget,false);SetOpen(false);
 // The same fractional playhead can preview a sequence before any scene has been cached.
 sceneCommand({"mirv_cache","preview","0"});MirvCampathPreview_SetActive(false);testSequence=true;testCameraClips.push_back({});check(MirvCampathPreview_SetActive(true)&&testSequencePreview,"Sequence preview starts through the shared toggle");MirvCam_SetSequencePreviewTime(550.8*SceneTickInterval());SetOpen(true);frame();ImGui::FocusWindow(ImGui::FindWindowByName("HLAE Sequencer"));ImGui::TestSetNeoView(500,550);frame();frame();const auto sequencePointer=ImGui::TestNeoPlayheadPoint(550.8),sequenceTarget=ImGui::TestNeoPlayheadPoint(550.85);const auto commandsBeforeSequencePointer=commands.size();const double demoBeforeSequencePointer=g_MirvTime.Time;frame(sequencePointer);frame(sequencePointer,true);frame(sequenceTarget,true);const double sequenceTick=testSequenceTime/SceneTickInterval();check(std::abs(sequenceTick-550.85)<.01,"Sequence playhead drag retains fractional time without cached preview");frame(sequenceTarget,false);frame();check(std::abs(testSequenceTime/SceneTickInterval()-sequenceTick)<1e-7&&commands.size()==commandsBeforeSequencePointer&&g_MirvTime.Time==demoBeforeSequencePointer,"Releasing sequence playhead neither seeks the demo nor snaps to its live clock");MirvCampathPreview_SetActive(false);testSequence=false;testCameraClips.clear();SetOpen(false);

 sceneCommand({"mirv_cache","animation","nearest"});check(!g_SceneSmoothAnimation,"Console selects nearest animation for comparison");sceneCommand({"mirv_cache","animation","invalid"});check(!g_SceneSmoothAnimation,"Invalid animation mode preserves preference");sceneCommand({"mirv_cache","animation","smooth"});check(g_SceneSmoothAnimation,"Console restores smooth animation");
 SceneCacheDevicePresent(true);SceneCacheFrame();SceneCacheFrame();
 // Selected pose capture shares the ordinary recording path and stable user identity.
 auto poseModel=std::make_shared<advancedfx::SceneCache::Model>();poseModel->Name="models/player/scout.mdl";poseModel->Checksum=1;poseModel->Parents={-1};poseModel->Flags={0x400};
 auto poseData=std::make_shared<advancedfx::SceneCache::Pose>();poseData->ModelInfo=poseModel;poseData->Root[0]=poseData->Root[5]=poseData->Root[10]=1;poseData->Bones={poseData->Root};sceneTestPose=poseData;
 MirvCampathPreview_SetActive(false);sceneCommand({"mirv_cache","clear"});sceneCommand({"mirv_cache","players","1"});check(g_ScenePlayerModels&&g_ScenePlayerFilter&&g_ScenePlayers.size()==1&&g_ScenePlayers.at(repairTestUser).Index==1,"Console pose selection pins player user id, not just entity index");
 sceneCommand({"mirv_cache","players","999"});check(g_ScenePlayerFilter&&g_ScenePlayers.size()==1&&g_ScenePlayers.at(repairTestUser).Index==1,"Invalid pose target preserves the existing selection");
 sceneCommand({"mirv_cache","record","1"});sceneEntityAvailable=true;SceneCacheFrame();check(scenePoseCaptures==1&&g_SceneCache.Count()==1&&g_SceneCache.Frames().back().Entities[0].ModelPose==poseData,"Background recording captures only the selected player's immutable pose");
 SceneCacheFrame();check(scenePoseCaptures==1,"Duplicate native frames at the same demo tick do not evaluate bones again");
 ++repairTestUser;g_MirvTime.Time+=SceneTickInterval();SceneCacheFrame();check(scenePoseCaptures==1&&g_SceneCache.Frames().back().Entities.empty(),"A reused entity slot cannot capture a different user's pose");--repairTestUser;
 scenePoseCaptureSuccess=false;g_MirvTime.Time+=SceneTickInterval();SceneCacheFrame();check(scenePoseCaptures==2&&!g_SceneCache.Frames().back().Entities[0].ModelPose,"A failed pose capture retains box history without reusing old bones");scenePoseCaptureSuccess=true;
 sceneCommand({"mirv_cache","players","0"});g_MirvTime.Time+=SceneTickInterval();SceneCacheFrame();check(scenePoseCaptures==2,"Disabling pose capture leaves ordinary history recording active");sceneCommand({"mirv_cache","record","0"});sceneEntityAvailable=false;
 sceneCommand({"mirv_cache","clear"});sceneCommand({"mirv_cache","players","all"});check(g_ScenePlayerModels&&!g_ScenePlayerFilter,"All player capture selectable");
 MirvTf2SceneEntity other;other.Index=2;other.Snapshot.Identity=99;sceneExtraEntities={other};other.Index=40;other.Snapshot.Identity=(1ull<<63)|40;other.Snapshot.Category=1;sceneExtraEntities.push_back(other);sceneEntityAvailable=true;
 sceneCommand({"mirv_cache","projectiles","1"});sceneCommand({"mirv_cache","record","1"});scenePoseCaptureSuccess=true;g_MirvTime.Time+=SceneTickInterval();int beforeCaptures=scenePoseCaptures;SceneCacheFrame();check(scenePoseCaptures==beforeCaptures+3&&g_SceneCache.Frames().back().Entities.size()==3,"All players and enabled projectiles capture in one observed frame");
 sceneCommand({"mirv_cache","projectiles","0"});g_MirvTime.Time+=SceneTickInterval();SceneCacheFrame();check(scenePoseCaptures==beforeCaptures+5&&g_SceneCache.Frames().back().Entities.size()==2,"Disabling projectiles removes them from subsequent snapshots");

 MirvTf2SceneEntity gear;gear.Index=50;gear.Snapshot.Identity=(1ull<<63)|50;gear.Snapshot.Category=2;gear.Snapshot.OwnerIdentity=repairTestUser;sceneExtraEntities.push_back(gear);gear.Index=51;gear.Snapshot.Identity=(1ull<<63)|51;gear.Snapshot.Category=3;gear.Snapshot.OwnerIdentity=99;sceneExtraEntities.push_back(gear);
 sceneCommand({"mirv_cache","weapons","1"});sceneCommand({"mirv_cache","cosmetics","1"});g_MirvTime.Time+=SceneTickInterval();int beforeGear=scenePoseCaptures;SceneCacheFrame();check(scenePoseCaptures==beforeGear+4&&g_SceneCache.Frames().back().Entities.size()==4,"All-player capture includes enabled weapons and cosmetics");
 sceneCommand({"mirv_cache","players","1"});g_MirvTime.Time+=SceneTickInterval();beforeGear=scenePoseCaptures;SceneCacheFrame();check(scenePoseCaptures==beforeGear+2&&g_SceneCache.Frames().back().Entities.size()==2,"Selected-player capture includes only that user's attached gear");
 sceneCommand({"mirv_cache","weapons","0"});g_MirvTime.Time+=SceneTickInterval();SceneCacheFrame();check(g_SceneCache.Frames().back().Entities.size()==1,"Disabling weapons removes them from future frames");
 sceneCommand({"mirv_cache","players","none"});check(!g_ScenePlayerModels&&!g_ScenePlayerFilter,"None alias disables player poses");g_MirvTime.Time+=SceneTickInterval();beforeGear=scenePoseCaptures;SceneCacheFrame();check(scenePoseCaptures==beforeGear+1&&g_SceneCache.Frames().back().Entities.size()==3,"Disabling player bodies keeps cosmetic capture unfiltered");sceneCommand({"mirv_cache","record","0"});sceneExtraEntities.clear();sceneEntityAvailable=false;

 auto renderFrame=std::make_shared<advancedfx::SceneCache::Frame>();advancedfx::SceneCache::Entity rendered;rendered.Identity=42;rendered.ModelPose=sceneTestPose;renderFrame->Entities.push_back(rendered);std::atomic_store(&g_SceneView,std::shared_ptr<const advancedfx::SceneCache::Frame>(renderFrame));
 sceneQueueDeferred=true;SceneCacheDrawModels();check(scenePoseDraws==1&&sceneQueued.empty()&&sceneLastDrawn==sceneTestPose,"Studio front-end submission runs on the engine caller, not a render-worker functor");
 sceneCommand({"mirv_cache","clear"});SceneCacheDrawModels();check(scenePoseDraws==1,"Clearing history prevents further model submissions");
 std::atomic_store(&g_SceneView,std::shared_ptr<const advancedfx::SceneCache::Frame>(renderFrame));sceneCommand({"mirv_cache","models","0"});SceneCacheDrawModels();check(scenePoseDraws==1&&sceneQueued.empty(),"Disabled models create no rendering or resource work");
 sceneCommand({"mirv_cache","models","1"});sceneQueueAvailable=false;SceneCacheDrawModels();check(scenePoseDraws==1&&std::atomic_load(&g_SceneModelStatus)->find("queue unavailable")!=std::string::npos,"Unavailable render queue fails safely before studio submission");sceneQueueAvailable=true;
 NotifyDemoPlaybackFile("pose-restart.dem");SceneCacheDrawModels();check(scenePoseDraws==1&&!g_ScenePlayerModels&&!g_ScenePlayerFilter&&!SceneCacheView(),"Demo restart clears the old player and prevents further old-scene submissions");
 sceneCommand({"mirv_cache","players","all"});sceneCommand({"mirv_cache","projectiles","1"});NotifyDemoPlaybackFile("all-restart.dem");check(g_ScenePlayerModels&&!g_ScenePlayerFilter&&g_SceneProjectiles&&g_SceneCosmetics,"Category capture preferences survive a new demo while history is cleared");
 // Debris capture is opt-in, independent of selected player, and shares history/memory controls.
 sceneCommand({"mirv_cache","clear"});sceneCommand({"mirv_cache","players","none"});sceneExtraEntities.clear();sceneEntityAvailable=false;
 MirvTf2SceneEntity debris;debris.Index=60;debris.Snapshot.Identity=(1ull<<63)|60;debris.Snapshot.Category=5;sceneExtraEntities.push_back(debris);debris.Index=-1;debris.Snapshot.Identity=(1ull<<63)|2050;debris.Snapshot.Category=6;sceneExtraEntities.push_back(debris);
 sceneCommand({"mirv_cache","ragdolls","1"});sceneCommand({"mirv_cache","gibs","1"});sceneCommand({"mirv_cache","record","1"});g_MirvTime.Time+=SceneTickInterval();int debrisBefore=scenePoseCaptures;SceneCacheFrame();check(scenePoseCaptures==debrisBefore+2&&g_SceneCache.Frames().back().Entities.size()==2,"Ragdolls and gibs capture without a selected player");check(g_ScenePoseStatus.find("1 ragdoll poses, 1 gib poses")!=std::string::npos,"Debris diagnostics count their own categories");
 sceneCommand({"mirv_cache","gibs","0"});g_MirvTime.Time+=SceneTickInterval();SceneCacheFrame();check(g_SceneCache.Frames().back().Entities.size()==1&&g_SceneCache.Frames().back().Entities[0].Category==5,"Gib capture toggle leaves ragdolls enabled");sceneCommand({"mirv_cache","ragdolls","2"});check(g_SceneRagdolls,"Invalid debris toggle is rejected");sceneCommand({"mirv_cache","ragdolls","0"});sceneCommand({"mirv_cache","record","0"});sceneExtraEntities.clear();
 // World gear does not need a selected player or a live former owner.
 sceneCommand({"mirv_cache","clear"});sceneCommand({"mirv_cache","players","none"});sceneCommand({"mirv_cache","weapons","1"});sceneCommand({"mirv_cache","cosmetics","1"});sceneExtraEntities.clear();sceneEntityAvailable=false;
 MirvTf2SceneEntity worldGear;worldGear.Index=70;worldGear.Snapshot.Identity=(1ull<<63)|70;worldGear.Snapshot.Category=2;sceneExtraEntities.push_back(worldGear);worldGear.Index=71;worldGear.Snapshot.Identity=(1ull<<63)|71;worldGear.Snapshot.Category=3;sceneExtraEntities.push_back(worldGear);sceneCommand({"mirv_cache","record","1"});g_MirvTime.Time+=SceneTickInterval();int worldBefore=scenePoseCaptures;SceneCacheFrame();check(scenePoseCaptures==worldBefore+2&&g_SceneCache.Frames().back().Entities.size()==2,"Loose weapons and cosmetics capture with no selected player");sceneCommand({"mirv_cache","record","0"});sceneExtraEntities.clear();
 // Buildings and objectives capture with player poses disabled.
 sceneCommand({"mirv_cache","clear"});sceneCommand({"mirv_cache","players","none"});sceneCommand({"mirv_cache","buildings","1"});sceneCommand({"mirv_cache","props","1"});sceneExtraEntities.clear();sceneEntityAvailable=false;MirvTf2SceneEntity object;object.Index=80;object.Snapshot.Identity=(1ull<<63)|80;object.Snapshot.Category=7;sceneExtraEntities.push_back(object);object.Index=81;object.Snapshot.Identity=(1ull<<63)|81;object.Snapshot.Category=8;sceneExtraEntities.push_back(object);sceneCommand({"mirv_cache","record","1"});g_MirvTime.Time+=SceneTickInterval();int objectsBefore=scenePoseCaptures;SceneCacheFrame();check(scenePoseCaptures==objectsBefore+2&&g_SceneCache.Frames().back().Entities.size()==2,"Buildings and props capture independently of player selection");sceneCommand({"mirv_cache","props","0"});g_MirvTime.Time+=SceneTickInterval();SceneCacheFrame();check(g_SceneCache.Frames().back().Entities.size()==1&&g_SceneCache.Frames().back().Entities[0].Category==7,"Prop toggle does not disable buildings");sceneCommand({"mirv_cache","buildings","0"});sceneCommand({"mirv_cache","record","0"});sceneExtraEntities.clear();
 // Multiple stable player identities and empty selection are independent of model category toggles.
 sceneCommand({"mirv_cache","clear"});repairTestMaxPlayers=2;sceneCommand({"mirv_cache","players","1","2"});check(g_ScenePlayers.size()==2&&g_ScenePlayerModels&&g_ScenePlayerFilter,"Console accepts multiple player indices atomically");auto filterBefore=g_ScenePlayers;sceneCommand({"mirv_cache","players","1","999"});check(g_ScenePlayers.size()==2&&g_ScenePlayers.count(99),"One invalid player rejects the entire replacement");sceneCommand({"mirv_cache","filter","remove","1"});check(g_ScenePlayers.size()==1&&g_ScenePlayers.count(99),"Console can remove one selected player");sceneCommand({"mirv_cache","filter","add","1"});check(g_ScenePlayers.size()==2,"Console can extend an existing selection");sceneCommand({"mirv_cache","filter","none"});check(g_ScenePlayerModels&&g_ScenePlayerFilter&&g_ScenePlayers.empty()&&!ScenePlayerMatches(repairTestUser),"Empty selection never silently captures all players");sceneCommand({"mirv_cache","filter","all"});check(ScenePlayerMatches(repairTestUser)&&!g_ScenePlayerFilter,"All mode includes players outside a selected set");sceneCommand({"mirv_cache","filter","remove","1"});check(g_ScenePlayers.size()==1&&g_ScenePlayers.count(99),"Removing from All snapshots current players before subtracting");sceneCommand({"mirv_cache","filter","set","1","2"});check(g_ScenePlayers.size()==2&&ScenePlayerMatches(99,2),"Filter scope can be set independently of body category");sceneCommand({"mirv_cache","weapons","1"});sceneCommand({"mirv_cache","cosmetics","1"});sceneEntityAvailable=true;sceneExtraEntities.clear();MirvTf2SceneEntity secondPlayer;secondPlayer.Index=2;secondPlayer.Snapshot.Identity=99;sceneExtraEntities.push_back(secondPlayer);secondPlayer.Index=3;secondPlayer.Snapshot.Identity=100;sceneExtraEntities.push_back(secondPlayer);MirvTf2SceneEntity multiHeld;multiHeld.Index=30;multiHeld.Snapshot.Category=2;multiHeld.Snapshot.Identity=(1ull<<63)|30;multiHeld.Snapshot.OwnerIdentity=99;sceneExtraEntities.push_back(multiHeld);multiHeld.Index=31;multiHeld.Snapshot.Identity=(1ull<<63)|31;multiHeld.Snapshot.OwnerIdentity=100;sceneExtraEntities.push_back(multiHeld);sceneCommand({"mirv_cache","record","1"});g_MirvTime.Time+=SceneTickInterval();SceneCacheFrame();check(g_SceneCache.Frames().back().Entities.size()==3,"Multiple selected bodies and their held gear capture while unselected bodies/gear are excluded");g_ScenePlayerModels=false;g_MirvTime.Time+=SceneTickInterval();SceneCacheFrame();check(g_SceneCache.Frames().back().Entities.size()==3&&std::count_if(g_SceneCache.Frames().back().Entities.begin(),g_SceneCache.Frames().back().Entities.end(),[](const auto&e){return bool(e.ModelPose);})==1&&g_SceneCache.Frames().back().Entities.back().OwnerIdentity==99,"Held-gear filtering remains active when body capture is disabled");sceneCommand({"mirv_cache","record","0"});sceneExtraEntities.clear();g_ScenePlayerModels=true;++repairTestUser;check(!ScenePlayerMatches(repairTestUser,1),"A reused entity slot cannot match a selected old user");--repairTestUser;NotifyDemoPlaybackFile("multi-other.dem");check(g_ScenePlayers.empty()&&!g_ScenePlayerFilter&&!g_ScenePlayerModels,"New demos discard old identities and filtered body capture");repairTestMaxPlayers=1;
 // The standalone command's real callback rejects mutations without hooks and handles no-argument help.
 sceneCommand({"mirv_cache","record","0"});g_Hook_VClient_RenderView.Installed=false;sceneCommand({"mirv_cache","record","1"});check(!g_SceneRecord,"Native mirv_cache callback rejects mutation without the render hook");sceneCommand({"mirv_cache"});sceneCommand({"mirv_cache","help"});check(!g_SceneRecord,"Default/help commands do not change cache state");g_Hook_VClient_RenderView.Installed=true;
 // Weapon capture remains useful when player bodies are disabled.
 sceneCommand({"mirv_cache","clear"});sceneCommand({"mirv_cache","players","none"});sceneCommand({"mirv_cache","weapons","1"});sceneEntityAvailable=true;sceneExtraEntities.clear();MirvTf2SceneEntity held;held.Index=72;held.Snapshot.Identity=(1ull<<63)|72;held.Snapshot.Category=2;held.Snapshot.OwnerIdentity=repairTestUser;sceneExtraEntities.push_back(held);sceneCommand({"mirv_cache","record","1"});g_MirvTime.Time+=SceneTickInterval();int heldBefore=scenePoseCaptures;SceneCacheFrame();check(scenePoseCaptures==heldBefore+1&&g_SceneCache.Frames().back().Entities.size()==2&&!g_SceneCache.Frames().back().Entities[0].ModelPose,"Held weapon capture works independently of player-body capture");sceneCommand({"mirv_cache","record","0"});sceneExtraEntities.clear();sceneEntityAvailable=false;
 // Bounded capture waits, includes endpoints, stops on a skipped end, and validates atomically.
 SceneCacheDevicePresent(true);sceneEntityAvailable=false;sceneExtraEntities.clear();sceneCommand({"mirv_cache","clear"});sceneCommand({"mirv_cache","range","100","102"});sceneCommand({"mirv_cache","record","1"});
 auto cacheCaptureAtTick=[&](int tick){g_MirvTime.Time=(tick+.1)/66;SceneCacheFrame();};cacheCaptureAtTick(99);check(g_SceneRecord&&!g_SceneCache.Count(),"Range capture waits for its start");cacheCaptureAtTick(100);check(g_SceneCache.Count()==1&&g_SceneRecord,"Range includes first observed start tick");cacheCaptureAtTick(101);cacheCaptureAtTick(102);check(g_SceneCache.Count()==3&&!g_SceneRecord&&g_SceneCaptureFrames==3,"Range includes its end and stops automatically");cacheCaptureAtTick(103);check(g_SceneCache.Count()==3,"Completed range cannot keep accumulating frames");
 sceneCommand({"mirv_cache","range","105","104"});check(g_SceneRangeFirst==100&&g_SceneRangeLast==102,"Invalid range leaves previous configuration intact");sceneCommand({"mirv_cache","range","-1","104"});check(g_SceneRangeFirst==100,"Negative range is rejected");
 sceneCommand({"mirv_cache","clear"});sceneCommand({"mirv_cache","range","110","112"});sceneCommand({"mirv_cache","record","1"});cacheCaptureAtTick(110);cacheCaptureAtTick(114);check(!g_SceneRecord&&g_SceneCache.Count()==1,"Skipping past end stops capture without fabricating missing samples");
 sceneCommand({"mirv_cache","range","off"});sceneCommand({"mirv_cache","record","1"});cacheCaptureAtTick(115);check(g_SceneRecord&&g_SceneCache.Count()==2,"Unbounded recording remains available");sceneCommand({"mirv_cache","range","120","122"});NotifyDemoPlaybackFile("range-other.dem");check(!g_SceneRangeEnabled&&!g_SceneRecord&&!g_SceneCaptureFrames,"New demo clears its old capture range and profile");
 // Work range is session-local, starts video at the observed In boundary, and stops at Out.
 check(g_WorkIn==-1&&g_WorkOut==-1&&!g_WorkLoop,"New demo clears work range");
 {const auto oldTime=g_MirvTime.Time;const bool oldAutoClose=g_RecordAutoClose;
 g_RecordAutoClose=false;g_WorkIn=100;g_WorkOut=104;g_ScenePreview=false;testRecording=false;
 g_CampathSeekState.TargetTick=-1;engine.Paused=false;engine.Skipping=false;engine.Loading=false;
 g_MirvTime.Time=99.1/66;check(StartWorkTransport(true)&&g_WorkTransport==WorkTransport::Armed,"Range recording arms before In");
 auto beforeStart=commands.size();WorkTransportFrame();check(commands.size()==beforeStart,"Range recording waits before In");
 g_MirvTime.Time=100.1/66;WorkTransportFrame();check(g_WorkTransport==WorkTransport::Starting&&commands.back().find("mirv_streams record start")!=std::string::npos,"Range starts recorder at In");
 testRecording=true;WorkTransportFrame();check(g_WorkTransport==WorkTransport::Recording,"Range observes active recorder");
 g_MirvTime.Time=104.1/66;WorkTransportFrame();check(g_WorkTransport==WorkTransport::Idle&&commands.back().find("mirv_streams record end")!=std::string::npos,"Range stops recorder at Out");
 testRecording=false;g_MirvTime.Time=99.1/66;check(StartWorkTransport(false),"Range playback arms");g_MirvTime.Time=104.1/66;WorkTransportFrame();check(g_WorkTransport==WorkTransport::Idle&&commands.back()=="demo_pause","Range playback pauses at Out");
 check(!StartWorkTransport(true),"Range cannot start after In without explicit seek");
 g_SceneCache.Clear();for(int t=100;t<=104;++t){advancedfx::SceneCache::Frame f;f.DemoTime=t*SceneTickInterval();f.ClientTime=f.DemoTime+10;g_SceneCache.Append(f);}
 check(WorkCacheBounds(g_WorkLoopFirst,g_WorkLoopLast),"Cached loop requires both endpoints");
 check(std::abs(WorkWrapTime(g_WorkLoopLast+.01,g_WorkLoopFirst,g_WorkLoopLast)-(g_WorkLoopFirst+.01))<1e-9,"Cached loop wraps overflow to In");
 g_ScenePreview=true;g_WorkLoop=true;g_WorkLoopRevision=g_SceneCache.Revision();g_SceneCursor=g_WorkLoopLast-.01;g_SceneScrubLast=std::chrono::steady_clock::now()-std::chrono::milliseconds(50);
 auto beforeLoop=commands.size();SceneCacheFrame();check(g_WorkLoop&&g_SceneCursor>=g_WorkLoopFirst&&g_SceneCursor<g_WorkLoopLast&&commands.size()==beforeLoop,"Cached loop wraps without native commands");
 SceneCacheStopScrub();check(!g_WorkLoop,"Manual scrub pauses cached loop");
 g_ScenePreview=false;g_SceneCache.Clear();g_WorkIn=g_WorkOut=-1;g_WorkStatus.clear();g_MirvTime.Time=oldTime;g_RecordAutoClose=oldAutoClose;}
 // Idle sampling preserves the immutable published frame instead of reallocating every frame.
 g_SceneCache.Clear();advancedfx::SceneCache::Frame idle;idle.DemoTime=1;idle.ClientTime=1;g_SceneCache.Append(idle);g_ScenePreview=true;g_SceneCursor=1;SceneCacheFrame(false);auto published=SceneCacheView();SceneCacheFrame(false);check(published&&SceneCacheView()==published,"Idle cached preview reuses its published sample");
 g_SceneCache.Clear();idle.ClientTime=2;g_SceneCache.Append(idle);SceneCacheFrame(false);check(SceneCacheView()!=published&&SceneCacheView()->ClientTime==2,"Cache revision invalidates a sample at the same cursor");published=SceneCacheView();g_SceneSmoothAnimation=!g_SceneSmoothAnimation;SceneCacheFrame(false);check(SceneCacheView()!=published,"Animation mode invalidates idle sample");g_ScenePreview=false;SceneCacheFrame(false);check(!SceneCacheView(),"Disabling preview clears the memoized sample");
 // Focus and device transitions gate native drawing without clearing CPU history.
 SceneCacheDevicePresent(true);SceneCacheFocus(true);SceneCacheFrame();SceneCacheFrame();check(SceneCanDrawModels(),"Stable focused device permits cached draws");
 auto retained=g_SceneCache.Count();SceneCacheFocus(false);check(!SceneCanDrawModels(),"Focus loss immediately suspends cached model submission");SceneCacheFrame();SceneCacheFocus(true);check(!SceneCanDrawModels(),"Focus return waits for engine warmup");SceneCacheFrame();check(!SceneCanDrawModels(),"First resumed frame cannot draw stale device state");SceneCacheFrame();check(SceneCanDrawModels(),"Second stable resumed frame permits models");
 SceneCacheDevicePresent(false);check(!SceneCanDrawModels(),"Failed present/reset blocks cached submissions");SceneCacheFrame();SceneCacheDevicePresent(true);SceneCacheFrame();check(!SceneCanDrawModels(),"Successful present still waits for engine warmup");SceneCacheFrame();check(SceneCanDrawModels()&&g_SceneCache.Count()==retained,"Device recovery retains CPU cache and resumes safely");
 // The cleaned panel's actual controls: optional filter, unified transport and collapsed diagnostics.
 SceneClearHistory();SceneSelectPosePlayer(0);g_SceneRecord=false;g_SceneRangeEnabled=false;
 auto menuFrame=[&](ImVec2 mouse=ImVec2(-100,-100),bool down=false){auto&io=ImGui::GetIO();io.DeltaTime=1.f/60;io.MousePos=mouse;io.MouseDown[0]=down;io.MouseDown[1]=io.MouseDown[2]=false;io.KeyCtrl=io.KeyShift=io.KeyAlt=io.KeySuper=false;widgets.clear();ImGui::NewFrame();ImGui::SetNextWindowPos({10,10});ImGui::SetNextWindowSize({1000,900});ImGui::Begin("Scene cache settings test",nullptr,ImGuiWindowFlags_NoSavedSettings);DrawSceneCacheMenu(100);ImGui::End();ImGui::Render();};
 auto menuClick=[&](const char*label){check(widgets.count(label),(std::string("Scene cache menu control exists: ")+label).c_str());auto box=widgets.at(label);ImVec2 center=(box.Min+box.Max)*.5f;menuFrame(center);menuFrame(center,true);menuFrame(center);menuFrame();};
 menuFrame();menuFrame();check(widgets.count("Capture setup")&&widgets.count("Preview")&&widgets.count("Memory")&&widgets.count("Diagnostics"),"Scene cache settings are organized into four sections");check(!widgets.count("Scene budget MiB")&&!widgets.count("Player scope")&&!widgets.count("Record range"),"Memory/filter details start collapsed and duplicate record action is removed");
 menuClick("Player models");check(g_ScenePlayerModels&&!g_ScenePlayerFilter,"Enabling Players defaults to all players");menuClick("Player filter (optional)");menuClick("Only selected players");menuClick("Scout (1)");check(g_ScenePlayerModels&&g_ScenePlayerFilter&&g_ScenePlayers.size()==1&&g_ScenePlayers.at(repairTestUser).Index==1,"Optional filter selects a stable player identity");repairTestMaxPlayers=2;menuFrame();menuClick("Medic (2)");check(g_ScenePlayers.size()==2,"Multi-select UI retains the previously checked player");menuClick("Clear selection");check(g_ScenePlayers.empty()&&g_ScenePlayerFilter,"Clearing the UI selection keeps an empty restrictive filter");menuClick("Select shown");check(g_ScenePlayers.size()==2,"Select shown selects all visible rows");menuClick("Invert shown");check(g_ScenePlayers.empty(),"Invert shown toggles every displayed row");menuClick("Scout (1)");repairTestMaxPlayers=1;
 menuClick("Player models");check(!g_ScenePlayerModels&&g_ScenePlayers.size()==1,"Player capture can be disabled while preserving a held-gear filter");
 menuClick("Start recording");check(g_SceneRecord&&widgets.count("Stop recording"),"Unified capture action starts recording");menuClick("Stop recording");check(!g_SceneRecord,"Unified capture action stops recording");menuClick("Capture tick range");g_SceneRangeFirst=100;g_SceneRangeLast=99;menuFrame();menuClick("Start recording");check(!g_SceneRecord,"Invalid range disables the start action");g_SceneRangeLast=102;menuFrame();menuClick("Start recording");check(g_SceneRecord,"Same start action arms a valid range");menuClick("Stop recording");menuClick("Memory");check(widgets.count("Scene budget MiB"),"Memory controls remain available on demand");menuClick("Preview");
 bool wasSmooth=g_SceneSmoothAnimation;menuClick("Smooth cached animation");check(g_SceneSmoothAnimation!=wasSmooth,"Preview smoothing control retains its behavior");


 // Optional bounds/trails neither enable path drawing nor require re-recording.
 check(!g_SceneDrawing.Bounds&&!g_SceneDrawing.Trails,"Bounds and movement trails start disabled");menuClick("Preview");menuFrame();menuClick("Draw cached bounds");check(g_SceneDrawing.Bounds,"Bounds have their own preview toggle");menuClick("Movement trails");check(g_SceneDrawing.Trails&&widgets.count("Trail duration (seconds)"),"Enabling trails exposes history duration");menuClick("Trail categories");check(widgets.count("All")&&widgets.count("None"),"Movement trail categories expose bulk controls");menuClick("None");check(std::none_of(g_SceneDrawing.TrailCategories.begin(),g_SceneDrawing.TrailCategories.end(),[](bool v){return v;}),"Trail category controls are independent from capture categories");menuClick("All");
 sceneCommand({"mirv_cache","bounds","0"});check(!g_SceneDrawing.Bounds,"Console disables bounds independently");sceneCommand({"mirv_cache","trails","seconds","1.25"});sceneCommand({"mirv_cache","trails","projectiles","0"});sceneCommand({"mirv_cache","trails","seconds","nan"});check(g_SceneDrawing.TrailSeconds==1.25&&!g_SceneDrawing.TrailCategories[1]&&g_SceneDrawing.TrailCategories[0],"Trail timing/categories validate and reject NaN atomically");

 // Category and single-entity bound scopes compose without changing capture options.
 sceneCommand({"mirv_cache","bounds","all","0"});sceneCommand({"mirv_cache","bounds","props","1"});sceneCommand({"mirv_cache","bounds","missing","1"});check(g_SceneDrawing.BoundCategories[8]&&!g_SceneDrawing.BoundCategories[0]&&g_SceneDrawing.BoundsMissingOnly,"Console scopes bounds to unmeshed props");sceneCommand({"mirv_cache","bounds","entities","1"});check(g_SceneDrawing.BoundsSelectedOnly&&g_SceneDrawing.BoundEntities.count(1),"Individual bound selection accepts identity one");sceneCommand({"mirv_cache","bounds","entities","18446744073709551615","23"});check(g_SceneDrawing.BoundEntities.size()==2,"Bound selection accepts full stable native handles");sceneCommand({"mirv_cache","bounds","entities","-1"});check(g_SceneDrawing.BoundEntities.size()==2,"Invalid bound selection preserves previous identities");sceneCommand({"mirv_cache","bounds","entities","none"});check(g_SceneDrawing.BoundsSelectedOnly&&g_SceneDrawing.BoundEntities.empty(),"Empty bound selection does not mean all entities");sceneCommand({"mirv_cache","bounds","entities","all"});check(!g_SceneDrawing.BoundsSelectedOnly,"All entity scope clears the individual restriction");
 // Drive the real UI with a cached door, then serialize a safe session-only selection.
 g_SceneDrawing.Bounds=true;g_SceneDrawing.BoundsMissingOnly=false;menuFrame();menuClick("Bounding box filters");menuClick("Only selected cached entities");auto boundView=std::make_shared<advancedfx::SceneCache::Frame>();advancedfx::SceneCache::Entity boundDoor;boundDoor.Identity=(1ull<<63)|19;boundDoor.Category=8;boundView->Entities={boundDoor};std::atomic_store(&g_SceneView,std::shared_ptr<const advancedfx::SceneCache::Frame>(boundView));menuFrame();menuClick("Props / objectives | entity 19");check(g_SceneDrawing.BoundEntities.count(boundDoor.Identity),"UI can choose one cached door without selecting other props");ImGuiTextBuffer scopedIni;ImGuiSettingsHandler scopedHandler;scopedHandler.TypeName="HLAEOverlayPaths";OverlayPaths_WriteAll(ImGui::GetCurrentContext(),&scopedHandler,&scopedIni);check(std::string(scopedIni.c_str()).find("CacheBounds=0")!=std::string::npos,"An individual bound selection cannot restore as bounds on all entities next session");SceneClearHistory();check(g_SceneDrawing.BoundEntities.empty()&&g_SceneDrawing.BoundsSelectedOnly,"Clearing history drops identities while keeping the empty scope restrictive");g_SceneDrawing.BoundsSelectedOnly=false;g_SceneDrawing.Bounds=false;
 // Round-trip the actual INI handler, excluding operations and demo-local identities.
 ImGuiSettingsHandler preferences;preferences.TypeName="HLAEOverlayPaths";preferences.TypeHash=ImHashStr(preferences.TypeName);preferences.ReadOpenFn=OverlayPaths_ReadOpen;preferences.ReadLineFn=OverlayPaths_ReadLine;preferences.WriteAllFn=OverlayPaths_WriteAll;ImGui::AddSettingsHandler(&preferences);
 g_ScenePlayerModels=true;g_SceneProjectiles=true;g_SceneWeapons=false;g_SceneCosmetics=true;g_SceneRagdolls=true;g_SceneGibs=false;g_SceneBuildings=true;g_SceneProps=false;g_SceneSmoothAnimation=false;g_SceneDrawModels=false;g_SceneCache.SetLimit(96*1048576);g_ShowCameraGuides=true;g_CameraFrustums=false;g_ShowSequencer=true;g_ShowCameraControl=false;g_ShowCurveEditor=true;g_ShowGizmo=false;
 RememberDemoFixPreference(DemoFixPreference::RecorderMute,1);RememberDemoFixPreference(DemoFixPreference::Deathcam,1);RememberDemoFixPreference(DemoFixPreference::PlayerInterpolation,.075);g_OverlayPaths.recordBrowseDir="E:/LastBrowser";SetRecordingOutputDirectory("D:/Captures");
 g_OverlayPaths.recordFolderTemplate="{demo}_{map}";
 g_OverlayPaths.recordVideoFileTemplate="{index}{stream}";
 g_OverlayPaths.recordMergeAudioVideo=true;g_OverlayPaths.recordWavAudio=false;g_OverlayPaths.recordWavAudioKnown=true;
 g_OverlayPaths.recordResolutionPreset=5;g_OverlayPaths.recordResolutionWidth=5120;g_OverlayPaths.recordResolutionHeight=2880;g_OverlayPaths.recordResolutionFit=false;g_OverlayPaths.recordResolutionConfigured=true;
 g_OverlayPaths.recordHideHud=true;g_OverlayPaths.recordHideHudKnown=true;g_OverlayPaths.recordGpuCapture=true;g_OverlayPaths.recordGpuCaptureKnown=true;
 g_OverlayPaths.recordScreenEnabled=false;g_OverlayPaths.recordScreenEnabledKnown=true;g_OverlayPaths.recordCinematicTime=true;g_OverlayPaths.recordCinematicTimeKnown=true;
 g_OverlayPaths.recordPassPreferencesStored=true;g_OverlayPaths.recordSeparatePassesConfigured=true;g_OverlayPaths.recordPassMask=(1u<<1)|(1u<<4);
 g_OverlayPaths.recordFullReference=true;g_OverlayPaths.recordPassAlpha=true;g_OverlayPaths.recordPassBackground=0x000000ffu;
 g_OverlayPaths.recordLogOpen=false;g_OverlayPaths.recordBehaviorOpen=false;g_OverlayPaths.recordResolutionOpen=false;
 g_OverlayPaths.recordPassesOpen=true;g_OverlayPaths.recordNamingOpen=true;g_OverlayPaths.recordProfileOpen=false;
 g_ShowProjectWindow=g_ShowSettingsWindow=true;g_ShowEditorInspector=false;g_OverlayPaths.cameraInspectorTab=5;g_OverlayPaths.campathEditorTab=2;g_OverlayPaths.editorWorkspaceTab=2;g_OverlayPaths.editorInspectorContext=2;
 g_OverlayPaths.graphSideRailWidth=234.0f;
 std::string savedPreferences=ImGui::SaveIniSettingsToMemory();check(savedPreferences.find("CacheBounds=0")!=std::string::npos&&savedPreferences.find("CacheTrails=1")!=std::string::npos&&savedPreferences.find("CacheTrailSeconds=1.250")!=std::string::npos&&savedPreferences.find("CacheTrailCategory1=0")!=std::string::npos,"Drawing settings serialize in the existing INI");g_SceneDrawing.Bounds=true;g_SceneDrawing.Trails=false;g_SceneDrawing.TrailSeconds=3;g_SceneDrawing.TrailCategories.fill(true);g_SceneDrawing.BoundCategories.fill(true);g_SceneDrawing.BoundsMissingOnly=true;check(savedPreferences.find("CameraInspectorTab=5\n")!=std::string::npos&&savedPreferences.find("CampathEditorTab=2\n")!=std::string::npos&&savedPreferences.find("EditorWorkspaceTab=2\n")!=std::string::npos&&savedPreferences.find("EditorInspectorContext=2\n")!=std::string::npos&&savedPreferences.find("GraphSideRailWidth=234.0\n")!=std::string::npos&&savedPreferences.find("ShowEditorInspector=0\n")!=std::string::npos&&savedPreferences.find("ShowProjectWindow=1\n")!=std::string::npos&&savedPreferences.find("ShowSettingsWindow=1\n")!=std::string::npos,"Inspector visibility/context, Editor resources, Campath/camera selections and Project/Settings visibility serialize with workspace preferences");
 check(savedPreferences.find("FixRecorderMute=1")!=std::string::npos&&savedPreferences.find("CacheBudgetMiB=96")!=std::string::npos,"Actual INI serialization includes demo fixes and cache preferences");check(savedPreferences.find("RecordBrowseDir=E:/LastBrowser")!=std::string::npos&&savedPreferences.find("RecordOutputDir=D:/Captures")!=std::string::npos,"INI stores the active recording destination separately from the browser's last location");
 check(savedPreferences.find("RecordFolderTemplate={demo}_{map}\n")!=std::string::npos&&savedPreferences.find("RecordVideoFileTemplate={index}{stream}\n")!=std::string::npos&&savedPreferences.find("RecordMergeAudioVideo=1\n")!=std::string::npos&&savedPreferences.find("RecordWavAudio=0\n")!=std::string::npos,"Folder/video templates, merge toggle and WAV settings serialize");
 check(savedPreferences.find("RecordOrganizationMode=")==std::string::npos&&savedPreferences.find("RecordNamingMode=")==std::string::npos&&savedPreferences.find("RecordLabel=")==std::string::npos,"Removed modes and labels are no longer persisted");
 check(savedPreferences.find("RecordResolutionPreset=5\n")!=std::string::npos&&savedPreferences.find("RecordResolutionWidth=5120\n")!=std::string::npos&&savedPreferences.find("RecordResolutionHeight=2880\n")!=std::string::npos&&savedPreferences.find("RecordResolutionFit=0\n")!=std::string::npos,"Recording resolution choices serialize");
 check(savedPreferences.find("RecordPassMask=18\n")!=std::string::npos&&savedPreferences.find("RecordPassAlpha=1\n")!=std::string::npos&&savedPreferences.find("RecordPassBackground=255\n")!=std::string::npos,"Separate-pass settings serialize");
 check(savedPreferences.find("RecordPanelLogOpen=0\n")!=std::string::npos&&savedPreferences.find("RecordPanelBehaviorOpen=0\n")!=std::string::npos&&savedPreferences.find("RecordPanelNamingOpen=1\n")!=std::string::npos&&savedPreferences.find("RecordPanelProfileOpen=0\n")!=std::string::npos,"Recording panel expansion states serialize");check(savedPreferences.find("CacheRecord=")==std::string::npos&&savedPreferences.find("CachePreview=")==std::string::npos&&savedPreferences.find("CacheSelectedPlayers=")==std::string::npos,"INI excludes active operations and demo-local player identities");
 g_ShowProjectWindow=g_ShowSettingsWindow=false;
 g_ShowCameraGuides=false;g_CameraFrustums=true;g_ScenePlayerModels=g_SceneProjectiles=g_SceneCosmetics=g_SceneRagdolls=g_SceneBuildings=false;g_SceneWeapons=g_SceneGibs=g_SceneProps=g_SceneSmoothAnimation=true;g_SceneDrawModels=true;g_SceneCache.SetLimit(32*1048576);g_ShowSequencer=g_ShowCurveEditor=false;g_ShowCameraControl=g_ShowGizmo=true;g_DemoMute=g_DemoDeathcam=g_DemoSmooth=false;g_DemoInterpolation=.2;
 const bool recordBeforeLoad=g_SceneRecord,previewBeforeLoad=g_ScenePreview,rangeBeforeLoad=g_SceneRangeEnabled;const auto selectedBeforeLoad=g_ScenePlayers.size();g_OverlayPaths.recordBrowseDir.clear();g_OverlayPaths.recordOutputDir.clear();
 g_OverlayPaths.recordFolderTemplate.clear();g_OverlayPaths.recordVideoFileTemplate.clear();g_OverlayPaths.recordMergeAudioVideo=false;g_OverlayPaths.recordWavAudio=true;g_OverlayPaths.recordWavAudioKnown=false;
 g_OverlayPaths.recordResolutionPreset=3;g_OverlayPaths.recordResolutionWidth=3840;g_OverlayPaths.recordResolutionHeight=2160;g_OverlayPaths.recordResolutionFit=true;g_OverlayPaths.recordResolutionConfigured=false;
 g_OverlayPaths.recordHideHud=false;g_OverlayPaths.recordHideHudKnown=false;g_OverlayPaths.recordGpuCapture=false;g_OverlayPaths.recordGpuCaptureKnown=false;
 g_OverlayPaths.recordScreenEnabled=true;g_OverlayPaths.recordScreenEnabledKnown=false;g_OverlayPaths.recordCinematicTime=false;g_OverlayPaths.recordCinematicTimeKnown=false;
 g_OverlayPaths.recordPassPreferencesStored=false;g_OverlayPaths.recordSeparatePassesConfigured=false;g_OverlayPaths.recordPassMask=0;g_OverlayPaths.recordFullReference=false;g_OverlayPaths.recordPassAlpha=false;g_OverlayPaths.recordPassBackground=0x00ff00u;
 g_OverlayPaths.recordLogOpen=true;g_OverlayPaths.recordBehaviorOpen=true;g_OverlayPaths.recordResolutionOpen=true;g_OverlayPaths.recordPassesOpen=false;g_OverlayPaths.recordNamingOpen=false;g_OverlayPaths.recordProfileOpen=true;
 g_OverlayPaths.cameraInspectorTab=0;g_OverlayPaths.campathEditorTab=0;g_OverlayPaths.editorWorkspaceTab=0;g_OverlayPaths.editorInspectorContext=0;g_OverlayPaths.graphSideRailWidth=190.0f;g_ShowEditorInspector=true;Recording::SetName("untitled_rec");ImGui::LoadIniSettingsFromMemory(savedPreferences.c_str());check(g_OverlayPaths.cameraInspectorTab==5&&g_OverlayPaths.campathEditorTab==2&&g_OverlayPaths.editorWorkspaceTab==2&&g_OverlayPaths.editorInspectorContext==2&&g_OverlayPaths.graphSideRailWidth==234.0f&&!g_ShowEditorInspector,"Inspector visibility/context, Editor resource page and Campath/camera sections restore from the overlay INI");
  check(g_OverlayPaths.recordBrowseDir=="E:/LastBrowser"&&g_OverlayPaths.recordOutputDir=="D:/Captures","INI reload keeps browser and active recording directories distinct");
 check(g_OverlayPaths.recordFolderTemplate=="{demo}_{map}"&&g_OverlayPaths.recordVideoFileTemplate=="{index}{stream}"&&g_OverlayPaths.recordMergeAudioVideo&&!g_OverlayPaths.recordWavAudio&&g_OverlayPaths.recordWavAudioKnown,"Folder/video naming, selected merge format and WAV settings restore");
 check(g_OverlayPaths.recordResolutionPreset==5&&g_OverlayPaths.recordResolutionWidth==5120&&g_OverlayPaths.recordResolutionHeight==2880&&!g_OverlayPaths.recordResolutionFit&&g_OverlayPaths.recordResolutionConfigured,"Resolution preferences restore");
 check(g_OverlayPaths.recordHideHud&&g_OverlayPaths.recordHideHudKnown&&g_OverlayPaths.recordGpuCapture&&g_OverlayPaths.recordGpuCaptureKnown&&!g_OverlayPaths.recordScreenEnabled&&g_OverlayPaths.recordScreenEnabledKnown&&g_OverlayPaths.recordCinematicTime&&g_OverlayPaths.recordCinematicTimeKnown,"HUD, GPU, screen and cinematic-time choices restore");
 check(g_OverlayPaths.recordPassPreferencesStored&&g_OverlayPaths.recordSeparatePassesConfigured&&g_OverlayPaths.recordPassMask==18&&g_OverlayPaths.recordFullReference&&g_OverlayPaths.recordPassAlpha&&g_OverlayPaths.recordPassBackground==255,"TF2 pass choices restore");
 check(!g_OverlayPaths.recordLogOpen&&!g_OverlayPaths.recordBehaviorOpen&&!g_OverlayPaths.recordResolutionOpen&&g_OverlayPaths.recordPassesOpen&&g_OverlayPaths.recordNamingOpen&&!g_OverlayPaths.recordProfileOpen,"Recording panel expansion states restore");
 RestoreRecordingPreferences();
 check(Recording::testFolderTemplate=="{demo}_{map}"&&Recording::testVideoFileTemplate=="{index}{stream}"&&Recording::testMergeAudioVideo&&!Recording::testWavAudio,"Loaded folder/video naming and merge-format preferences are applied to the live recording backend");
 check(Recording::testGpuCapture&&Recording::testPasses[1]&&Recording::testPasses[4]&&Recording::testReference&&Recording::testPassAlpha&&Recording::testPassBackground==0xff0000ffu,"Loaded GPU and TF2 output preferences are applied to the backend");RestoreRecordingOutputDirectory();check(std::string(Recording::GetName())=="D:/Captures","Restoring overlay preferences applies the saved active recording destination");
 check(g_ScenePlayerModels&&g_SceneProjectiles&&!g_SceneWeapons&&g_SceneCosmetics&&g_SceneRagdolls&&!g_SceneGibs&&g_SceneBuildings&&!g_SceneProps&&!g_SceneSmoothAnimation&&!g_SceneDrawModels&&g_SceneCache.Limit()==96*1048576,"Cache capture, preview and memory preferences restore");check(g_SceneDrawing.BoundCategories[8]&&!g_SceneDrawing.BoundCategories[0]&&!g_SceneDrawing.BoundsMissingOnly,"Bound category and missing-mesh preferences restore");check(!g_SceneDrawing.Bounds&&g_SceneDrawing.Trails&&g_SceneDrawing.TrailSeconds==1.25&&!g_SceneDrawing.TrailCategories[1],"Drawing options restore across sessions");check(g_ShowProjectWindow&&g_ShowSettingsWindow&&g_ShowSequencer&&!g_ShowCameraControl&&g_ShowCurveEditor&&!g_ShowGizmo,"Project/settings window visibility restores alongside layout");check(g_ShowCameraGuides&&!g_CameraFrustums,"Camera guide preferences restore without starting preview");check(g_DemoMute&&g_DemoDeathcam&&g_DemoSmooth&&std::abs(g_DemoInterpolation-.075)<1e-6,"Demo fixes and interpolation delay restore as requested preferences");check(g_SceneRecord==recordBeforeLoad&&g_ScenePreview==previewBeforeLoad&&g_SceneRangeEnabled==rangeBeforeLoad&&g_ScenePlayers.size()==selectedBeforeLoad,"Loading preferences cannot start recording, enable preview, or change session selections/range");
 for(const char*line:{"CachePlayers=garbage","CacheModels=2","CacheBudgetMiB=-1","CacheBudgetMiB=9999999999999999999999","FixInterpolationSeconds=nan","FixInterpolationSeconds=20","FixRecorderMute=2"})OverlayPaths_ReadLine(ImGui::GetCurrentContext(),&preferences,&g_OverlayPaths,line);
 check(g_ScenePlayerModels&&!g_SceneDrawModels&&g_SceneCache.Limit()==96*1048576&&g_DemoMute&&std::abs(g_DemoInterpolation-.075)<1e-6,"Malformed or out-of-bounds saved values leave existing preferences intact");
 OverlayPathsSettings legacySettings;
  OverlayPaths_ReadLine(ImGui::GetCurrentContext(),&preferences,&legacySettings,"CampathEditorTab=3");
  check(legacySettings.campathEditorTab==0,"Removed interpolation settings tab migrates old preferences to the Path inspector page");
 OverlayPaths_ReadLine(ImGui::GetCurrentContext(),&preferences,&legacySettings,"RecordOrganizationMode=1");
 OverlayPaths_ReadLine(ImGui::GetCurrentContext(),&preferences,&legacySettings,"RecordDemoFolderTemplate={demo}_{map}");
 OverlayPaths_ReadLine(ImGui::GetCurrentContext(),&preferences,&legacySettings,"RecordVideoFileTemplate={index}_{name}{stream}");
 check(legacySettings.recordFolderTemplate=="{demo}_{map}"&&legacySettings.recordVideoFileTemplate=="{index}{stream}","Legacy grouped recording preferences migrate to the two-template model");
 g_OverlayPreferencesReady=true;g_SavedTrailSeconds=g_SceneDrawing.TrailSeconds;g_OverlayPreferenceStamp=OverlayPreferenceStamp();ImGui::GetCurrentContext()->SettingsDirtyTimer=0;CheckOverlayPreferences();check(ImGui::GetCurrentContext()->SettingsDirtyTimer==0,"Idle preferences do not request repeated writes");g_SceneGibs=true;CheckOverlayPreferences();check(ImGui::GetCurrentContext()->SettingsDirtyTimer>0,"Preferences detect changes even with overlay closed");const auto oldMergePreference=g_OverlayPaths.recordMergeAudioVideo;g_OverlayPaths.recordMergeAudioVideo=!oldMergePreference;CheckOverlayPreferences();check(ImGui::GetCurrentContext()->SettingsDirtyTimer>0,"Recording-tab merge preference participates in the closed-overlay dirty check");g_OverlayPaths.recordMergeAudioVideo=oldMergePreference;g_OverlayPreferenceStamp=OverlayPreferenceStamp();
 // Save-on-close uses the configured INI immediately instead of waiting for the timer.
 const auto preferenceFile=std::filesystem::temp_directory_path()/"hlae-overlay-preferences-test.ini";std::string preferencePath=preferenceFile.string();ImGui::GetIO().IniFilename=preferencePath.c_str();SetOpen(true);SetOpen(false);std::ifstream preferenceInput(preferenceFile);std::string preferenceContents((std::istreambuf_iterator<char>(preferenceInput)),{});preferenceInput.close();check(preferenceContents.find("CacheGibs=1")!=std::string::npos&&preferenceContents.find("FixRecorderMute=1")!=std::string::npos,"Closing the overlay saves cache and demo fixes immediately");ImGui::GetIO().IniFilename=nullptr;std::filesystem::remove(preferenceFile);g_OverlayPreferencesReady=false;
 {
 // Exercise the recording panels through their extracted production module.
 testRecording=false;
 // Keep the extracted panels expanded while their controls are inspected.
 const bool savedRecordLogOpen = g_OverlayPaths.recordLogOpen;
 const bool savedRecordProfileOpen = g_OverlayPaths.recordProfileOpen;
 g_OverlayPaths.recordLogOpen = true;
 g_OverlayPaths.recordProfileOpen = true;
 advancedfx::RecordingLog::Get().Clear();
 const char logText[] = "sample encoder diagnostic";
 advancedfx::RecordingLog::Get().Append("test encoder", logText, sizeof(logText)-1);
 extraUi=[] {
  ImGui::SetNextWindowPos({900,20},ImGuiCond_Always);
  ImGui::SetNextWindowSize({700,700},ImGuiCond_Always);
  ImGui::Begin("Recording module regression");
  DrawRecordingLog();
  DrawRecordingProfileEditor("afxSampler30","120");
  ImGui::End();
 };
 SetOpen(false);frame();frame();
 check(widgets.count("Recording log / timings")&&widgets.count("Copy log")&&widgets.count("Clear log"),
       "Extracted recording log panel displays its snapshot and actions");
 check(widgets.count("Recording profile details / editor")&&widgets.count("Sampler output FPS")&&
       widgets.count("Sampling method")&&widgets.count("Exposure (shutter fraction)")&&
       widgets.count("Cross-frame strength"),
       "Extracted sampler profile editor displays its existing settings");
 check(Recording::DuplicateProfile("afxSampler30","overlayTestSampler"),
       "Recording test registry creates an editable profile for the extracted editor");
 extraUi=[] {
  ImGui::SetNextWindowPos({900,20},ImGuiCond_Always);
  ImGui::SetNextWindowSize({700,700},ImGuiCond_Always);
  ImGui::Begin("Recording module regression");
  DrawRecordingProfileEditor("overlayTestSampler","120");
  ImGui::End();
 };
 frame();frame();
 check(widgets.count("Apply profile changes")&&widgets.count("Revert unsaved edits")&&
       widgets.count("Duplicate as editable profile")&&widgets.count("Delete custom profile"),
       "Extracted recording profile editor exposes custom-profile actions");
 button("Apply profile changes");
 advancedfx::RecordingProfileInfo editedProfile;
 check(Recording::GetProfileInfo("overlayTestSampler",editedProfile)&&!editedProfile.Protected,
       "Extracted profile editor applies drafts through the live recording registry");
 extraUi=[] {
  ImGui::SetNextWindowPos({900,20},ImGuiCond_Always);
  ImGui::SetNextWindowSize({700,700},ImGuiCond_Always);
  ImGui::Begin("Recording module regression");
  DrawRecordingLog();
  DrawRecordingProfileEditor("overlayTestSampler","120");
  ImGui::End();
 };
 frame();frame();
 button("Clear log");
 uint64_t readRevision=0;std::vector<advancedfx::RecordingLog::Entry> logEntries;
 advancedfx::RecordingLog::Get().Read(readRevision,logEntries);
 check(logEntries.empty(),"Recording log clear action refreshes the extracted panel without stale entries");
 extraUi={};
 g_OverlayPaths.recordLogOpen = savedRecordLogOpen;
 g_OverlayPaths.recordProfileOpen = savedRecordProfileOpen;
 }
ImGui::DestroyContext();std::cout<<checks<<" headless Paper overlay checks passed\n";
 }catch(const std::exception&e){std::cerr<<"After "<<checks<<" UI checks: "<<e.what()<<"\n";return 1;}}
'''
# Compile the actual identity-checked field reader against a tiny public-tools fixture.
reader=(root/'AfxHookSource/MirvCalcs.cpp').read_text()
reader_diagnostic_fields=braced_region(reader,'void Mirv_Tf2_ReadDiagnosticFields(','TF2 diagnostic field helper')
reader_fixture=r"""
namespace AngleFieldReaderTest {
struct Renderable { float Angles[3]={4,5,6}; const float*GetRenderAngles(){return Angles;} } renderable;
struct CMirvTf2ClientUnknown { Renderable *GetClientRenderable(){return &renderable;} };
struct Entity: CMirvTf2ClientUnknown { float Pitch=30; } entity;
struct Tools { void*FirstEntity(){return &entity;}void*NextEntity(void*){return nullptr;}int GetEntIndex(void*){return 1;} } tools;
struct CClientToolsTf2 {static CClientToolsTf2 *Instance(){static CClientToolsTf2 t;return &t;}Tools*GetClientTools(){return &tools;}};
READER_IMPLEMENTATION
void Tests(){
 int offset=int(reinterpret_cast<uintptr_t>(&entity.Pitch)-reinterpret_cast<uintptr_t>(&entity));float value=-999,angles[3]={};Mirv_Tf2_ReadDiagnosticFields(1,&entity,&offset,&value,1,angles);check(value==30&&angles[0]==4,"The actual diagnostic accessor reads observed live-entity fields and render angles");value=-999;Entity stale;Mirv_Tf2_ReadDiagnosticFields(1,&stale,&offset,&value,1,angles);check(value==-999,"The actual accessor rejects an object that is no longer the current entity");Mirv_Tf2_ReadDiagnosticFields(2,&entity,&offset,&value,1,angles);check(value==-999,"The actual accessor rejects another entity index");offset=-1;Mirv_Tf2_ReadDiagnosticFields(1,&entity,&offset,&value,1,angles);check(value==-999,"Unobserved field offsets are never read");offset=65536;Mirv_Tf2_ReadDiagnosticFields(1,&entity,&offset,&value,1,angles);check(value==-999,"Out-of-bound field offsets are never read");
}
}
""".replace('READER_IMPLEMENTATION',reader_diagnostic_fields)
test=test.replace('int main(){try{',reader_fixture+'int main(){try{AngleFieldReaderTest::Tests();')

def cpp_function(text, signature):
 return braced_region(text, signature, 'extracted diagnostic function')
deep_fixture=r"""
namespace DeepAnimationDiagnosticTest {
using SIZE_T=size_t;
void *GetCurrentProcess(){return nullptr;}
struct Layer {int Sequence=2;float Cycle=.3f,Weight=.5f;} layers[2];
int memoryReads=0;
bool ReadProcessMemory(void*,const void*src,void*dst,size_t n,size_t*read){++memoryReads;if(src!=layers||n>sizeof(layers))return false;std::memcpy(dst,src,n);*read=n;return true;}
struct Renderable {
 void **Vtable;float Origin[3]={1,2,3};float Angles[3]={4,5,6};const void*Model=reinterpret_cast<void*>(1);
 const void*GetModel(){return Model;}const float*GetRenderOrigin(){return Origin;}const float*GetRenderAngles(){return Angles;}
} renderable;
using CMirvTf2ClientRenderable=Renderable;
struct CMirvTf2ClientUnknown {Renderable*GetClientRenderable(){return &renderable;}};
struct Vector {void*Data=layers;int Allocation=2,Grow=0,Size=2;};
struct Entity:CMirvTf2ClientUnknown {float Pose=.8f;int Sequence=5;unsigned char Life=1;short Model=7;Vector Overlay;} entity;
void *Mirv_Tf2_DiagnosticEntity(int id){return id==1?&entity:nullptr;}
void Mirv_Tf2_DiagnosticBoneStop();
ANIMATION_READER
BONE_OBSERVER
std::atomic<int> originalCalls{0};
bool Original(void*,void*,SOURCESDK::matrix3x4_t*out,int maximum,int,float time){++originalCalls;for(int i=0;out&&i<maximum&&i<2;++i){std::memset(out+i,0,sizeof(*out));for(int c=0;c<3;++c)out[i].m_flMatVal[c][c]=1;out[i].m_flMatVal[0][3]=time;}return true;}
void Tests(){
 int savedCommits=povHookCommits;
 auto off=[](const void*p){return int(reinterpret_cast<uintptr_t>(p)-reinterpret_cast<uintptr_t>(&entity));};
 MirvTf2DiagnosticField f[6];f[0].Offset=off(&entity.Pose);f[1].Offset=off(&entity.Sequence);f[1].Kind=1;f[2].Offset=off(&entity.Life);f[2].Kind=2;f[3].Offset=off(&entity.Model);f[3].Kind=3;
 for(int i=4;i<6;++i){f[i].Offset=4;f[i].VectorOffset=off(&entity.Overlay);f[i].Element=i-4;f[i].Stride=sizeof(Layer);f[i].Maximum=2;}
 double values[6]={};int status[6]={1,1,1,1,1,1};float origin[3]={};DeepAnimationDiagnosticTest::Mirv_Tf2_ReadAnimationDiagnostic(1,&entity,f,6,values,status,origin);
 check(std::abs(values[0]-.8)<1e-6&&values[1]==5&&values[2]==1&&values[3]==7,"Direct metadata reads float/int/byte/short state without a receive event");check(!status[4]&&!status[5]&&memoryReads==1,"Layer memory is copied once for multiple fields in the same vector");
 entity.Overlay.Size=1;DeepAnimationDiagnosticTest::Mirv_Tf2_ReadAnimationDiagnostic(1,&entity,f,6,values,status,origin);check(status[5]==4,"Nonexistent layer slots are explicitly inactive");entity.Overlay.Size=3;DeepAnimationDiagnosticTest::Mirv_Tf2_ReadAnimationDiagnostic(1,&entity,f,6,values,status,origin);check(status[4]==3,"A malformed layer length is rejected");entity.Overlay.Size=2;entity.Overlay.Data=reinterpret_cast<void*>(1);DeepAnimationDiagnosticTest::Mirv_Tf2_ReadAnimationDiagnostic(1,&entity,f,6,values,status,origin);check(status[4]==3,"Unreadable layer memory is rejected without dereferencing it");entity.Overlay.Data=layers;
 void*vt[17]={};vt[16]=reinterpret_cast<void*>(Original);renderable.Vtable=vt;int generation=0;diagnosticNameCount=0;check(Mirv_Tf2_DiagnosticBoneConfigure(1,generation)==0,"An unloaded skeleton is reported as unavailable");diagnosticNameCount=2;check(Mirv_Tf2_DiagnosticBoneConfigure(1,generation)==2,"Natural bone observation configures from the existing renderable");SOURCESDK::matrix3x4_t matrix[2];check(DiagnosticObserveSetupBones(&renderable,nullptr,matrix,2,0x7ff00,.5f)&&originalCalls==1,"The observer calls the original SetupBones exactly once");MirvTf2DiagnosticBones row;check(DeepAnimationDiagnosticTest::Mirv_Tf2_DiagnosticBonePop(row)&&row.Count==2&&row.Matrix[0][3]==.5f&&row.Success,"Natural bone output is queued without additional evaluation");
 auto dropped=Mirv_Tf2_DiagnosticBoneDropped();std::vector<std::thread> workers;for(int w=0;w<4;++w)workers.emplace_back([&]{SOURCESDK::matrix3x4_t m[2];for(int i=0;i<100;++i)DiagnosticObserveSetupBones(&renderable,nullptr,m,2,0x7ff00,1);});for(auto &t:workers)t.join();int count=0;while(DeepAnimationDiagnosticTest::Mirv_Tf2_DiagnosticBonePop(row))++count;check(count==16&&Mirv_Tf2_DiagnosticBoneDropped()-dropped==384,"Worker bone jobs respect the queue bound and count every overflow");
 renderable.Model=reinterpret_cast<void*>(2);auto old=g_DiagnosticBones.Generation;DiagnosticObserveSetupBones(&renderable,nullptr,matrix,2,0x7ff00,.5f);check(!DeepAnimationDiagnosticTest::Mirv_Tf2_DiagnosticBonePop(row),"A changed model cannot be read with the previous skeleton's bone count");check(Mirv_Tf2_DiagnosticBoneConfigure(1,generation)==2&&generation>old,"Model changes bind a new skeleton generation");Mirv_Tf2_DiagnosticBoneStop();DiagnosticObserveSetupBones(&renderable,nullptr,matrix,2,0x7ff00,.5f);check(!DeepAnimationDiagnosticTest::Mirv_Tf2_DiagnosticBonePop(row),"Stopping capture prevents later bone records");povHookCommits=savedCommits;
}
}
"""
bone_start=marker_at(reader,'namespace\n{\nstruct DiagnosticBoneObserver','diagnostic bone observer namespace')
bone_end=marker_at(reader,'static bool Mirv_IsUsableBound','diagnostic bone observer end',bone_start)
deep_fixture=deep_fixture.replace('ANIMATION_READER',cpp_function(reader,'void Mirv_Tf2_ReadAnimationDiagnostic(')).replace('BONE_OBSERVER',reader[bone_start:bone_end])
test=test.replace('int main(){try{',deep_fixture+'int main(){try{DeepAnimationDiagnosticTest::Tests();')
collision_tests=r"""
void CollisionTests(){
 auto cfg=MirvCameraCollisionGet();check(!cfg.Free&&!cfg.Campath,"Camera collisions default off independently");
 const double seed[3]={0,0,0};int pathId=1;float x=20,y=0,z=0;int before=collisionTrace.Queries;
 check(!MirvCameraCollisionApply(true,nullptr,0,1,1,seed,x,y,z)&&collisionTrace.Queries==before&&x==20,"Disabled free collision never traces or alters the view");
 check(!MirvCameraCollisionApply(false,&pathId,0,1,1,seed,x,y,z)&&collisionTrace.Queries==before,"Disabled campath collision never traces");
 cfg.Free=true;cfg.Radius=1;cfg.Slide=false;collisionFactoryAvailable=false;check(!MirvCameraCollisionSet(cfg),"Missing TF2 trace interface rejects enable");collisionFactoryAvailable=true;
 check(MirvCameraCollisionSet(cfg),"TF2 collision settings enable");collisionTrace.Boxes={{{10,-100,-100},{11,100,100},nullptr}};
 check(MirvCameraCollisionApply(true,nullptr,0,1,1,seed,x,y,z)&&x>8.9&&x<9,"First free-camera frame sweeps a hull through a thin wall");
 check(collisionTrace.Mask==0x200400B&&!collisionTrace.IsRay&&collisionTrace.Radius==1,"Collision reuses the solid hull-trace ABI and clearance");
 x=20;MirvCameraCollisionApply(true,nullptr,0,1.01,1.01,seed,x,y,z);check(x<9,"Repeated input cannot accumulate movement behind a wall");
 cfg.Slide=true;MirvCameraCollisionSet(cfg);x=20;y=5;z=0;MirvCameraCollisionApply(true,nullptr,0,2,2,seed,x,y,z);check(x<9&&std::abs(y-5)<1e-4,"Slide retains motion along a wall");
 cfg.Slide=false;MirvCameraCollisionSet(cfg);MirvCameraCollisionReset();x=20;y=5;z=0;MirvCameraCollisionApply(true,nullptr,0,2,2,seed,x,y,z);check(x<9&&y<3,"Stop response stops the complete movement");
 const float stoppedX=x,stoppedY=y;for(int i=0;i<50;++i){x=20;y=5;z=0;MirvCameraCollisionApply(true,nullptr,0,2,2,seed,x,y,z);}check(std::abs(x-stoppedX)<.001&&std::abs(y-stoppedY)<.001,"A fixed paused target cannot creep along a wall in stop mode");
 cfg.Slide=true;MirvCameraCollisionSet(cfg);collisionTrace.Boxes.push_back({{-100,10,-100},{100,11,100},nullptr});x=20;y=20;z=0;MirvCameraCollisionApply(true,nullptr,0,2,2,seed,x,y,z);if(!(x<9&&y<9))std::cerr<<"Corner pose "<<x<<","<<y<<","<<z<<"\n";check(x<9&&y<9,"Multiple clipping planes keep the camera outside a corner");
 cfg.Free=false;cfg.Campath=true;MirvCameraCollisionSet(cfg);collisionTrace.Boxes.resize(1);x=20;y=z=0;before=collisionTrace.Queries;
 check(!MirvCameraCollisionApply(true,nullptr,0,3,3,seed,x,y,z)&&x==20&&collisionTrace.Queries==before,"Campath switch does not enable free-camera collision");
 MirvCameraCollisionApply(false,&pathId,0,3,3,seed,x,y,z);check(x==20,"A new shot may start at a clear pose without sweeping from the game camera");
 x=0;MirvCameraCollisionApply(false,&pathId,0,3.01,3.01,seed,x,y,z);check(x>12&&x<12.1,"Continuous campath playback sweeps from the previous corrected position");
 cfg.Slide=false;MirvCameraCollisionSet(cfg);x=0;MirvCameraCollisionApply(false,&pathId,0,3.02,3.02,seed,x,y,z);check(x>12,"Changing collision response cannot teleport a blocked path through a wall");
 x=0;MirvCameraCollisionApply(false,&pathId,0,2,2,seed,x,y,z);check(x==0,"Backward seeking discards the old camera collision anchor");
 x=20;MirvCameraCollisionApply(false,&pathId,1,2.01,2.01,seed,x,y,z);check(x==20,"Editing geometry discards stale collision history");
 x=0;MirvCameraCollisionApply(false,&pathId,1,2.02,7,seed,x,y,z);check(x==0,"Preview jumps do not sweep between unrelated cursor positions");
 cfg.Free=true;cfg.Campath=false;cfg.Players=true;MirvCameraCollisionSet(cfg);collisionTrace.Boxes={{{10,-10,-10},{11,10,10},(void*)2}};x=20;y=z=0;MirvCameraCollisionApply(true,nullptr,0,4,4,seed,x,y,z);check(x<9,"Other players use their solid collision hulls");
 cfg.Players=false;MirvCameraCollisionSet(cfg);x=20;MirvCameraCollisionApply(true,nullptr,0,4,4,seed,x,y,z);check(x==20,"Player collision can be disabled while retaining solid geometry");
 collisionTrace.Boxes[0].Entity=(void*)3;MirvCameraCollisionReset();x=20;MirvCameraCollisionApply(true,nullptr,0,4,4,seed,x,y,z);check(x<9,"Disabling players does not exclude solid props");
 collisionTrace.Boxes[0].Entity=(void*)1;cfg.Players=true;MirvCameraCollisionSet(cfg);x=20;MirvCameraCollisionApply(true,nullptr,0,4,4,seed,x,y,z);check(x==20,"The local recorder is ignored so a POV camera can leave its player hull");
 collisionTrace.Boxes.clear();MirvCameraCollisionReset();x=y=z=0;MirvCameraCollisionApply(true,nullptr,0,5,5,seed,x,y,z);collisionTrace.Boxes={{{-.5,-.5,-.5},{.5,.5,.5},(void*)2}};
 MirvCameraCollisionApply(true,nullptr,0,5.01,5.01,seed,x,y,z);check(std::abs(x)>1.5||std::abs(y)>1.5||std::abs(z)>1.5,"A moving player engulfing the camera triggers bounded overlap recovery");
 collisionTrace.Boxes={{{-1000,-1000,-1000},{1000,1000,1000},nullptr}};MirvCameraCollisionReset();x=y=z=0;before=collisionTrace.Queries;MirvCameraCollisionApply(true,nullptr,0,6,6,seed,x,y,z);check(x==0&&y==0&&z==0&&collisionTrace.Queries-before<=26,"Deeply embedded starts have a bounded recovery budget");
 const auto valid=MirvCameraCollisionGet();for(double bad:{0.0,65.0,std::numeric_limits<double>::infinity()}){auto invalid=valid;invalid.Radius=bad;check(!MirvCameraCollisionSet(invalid)&&MirvCameraCollisionGet().Radius==valid.Radius,"Invalid radius rejects atomically");}
 g_SourceSdkVer=0;check(!MirvCameraCollisionSet(valid),"Unsupported Source games reject enabling TF2 collision");g_SourceSdkVer=SourceSdkVer_TF2Classified;check(MirvCameraCollisionSet(valid),"TF2C uses the same verified trace adapter");g_SourceSdkVer=SourceSdkVer_TF2;
 collisionTrace.Boxes.clear();x=1;y=2;z=3;collisionToolsAvailable=false;check(!MirvCameraCollisionApply(true,nullptr,0,7,7,seed,x,y,z)&&x==1,"Missing client tools leaves the view unchanged");collisionToolsAvailable=true;
 collisionCommand({"mirv_cam","collision","free","0"});check(!MirvCameraCollisionGet().Free,"Console independently disables free collision");collisionCommand({"mirv_cam","collision","campath","1"});check(MirvCameraCollisionGet().Campath,"Console independently enables campath collision");collisionCommand({"mirv_cam","collision","radius","nan"});check(MirvCameraCollisionGet().Radius==valid.Radius,"Console rejects non-finite clearance");collisionCommand({"mirv_cam","collision","response","stop"});check(!MirvCameraCollisionGet().Slide,"Console selects stop response");
 cfg.Free=true;cfg.Campath=false;cfg.Slide=true;MirvCameraCollisionSet(cfg);collisionTrace.Boxes.clear();x=3;y=z=0;int adopted=input.CollisionAdoptions;CollisionView(true,nullptr,8,8,seed,x,y,z);check(input.CollisionAdoptions==adopted,"Unobstructed collision does not reset free-camera smoothing or input state");
 collisionTrace.Boxes={{{10,-100,-100},{11,100,100},nullptr}};MirvCameraCollisionReset();x=20;y=z=0;CollisionView(true,nullptr,8,8,seed,x,y,z);check(input.CollisionAdoptions==adopted+1&&input.Pose[0]==x&&x<9,"The final collision stage feeds back only a corrected free-camera position");
 const double beforeOffset[3]={5,0,0};MirvCameraCollisionReset();x=15;y=z=0;CollisionView(true,nullptr,8,8,seed,x,y,z,beforeOffset);check(std::abs(input.Pose[0]+10-x)<.0001,"Collision feedback preserves the pre-offset free-camera origin instead of accumulating camera offsets");
 engine.InGame=false;x=20;before=collisionTrace.Queries;check(!MirvCameraCollisionApply(true,nullptr,0,9,9,seed,x,y,z)&&x==20&&collisionTrace.Queries==before,"Disconnected views do not trace or alter the camera");engine.InGame=true;engine.Loading=true;check(!MirvCameraCollisionApply(true,nullptr,0,9,9,seed,x,y,z)&&x==20,"Loading views suspend collision");engine.Loading=false;
 MirvCameraCollisionReset();x=1000000;y=z=0;check(MirvCameraCollisionApply(true,nullptr,0,10,10,seed,x,y,z)&&x<9,"Large free-camera requests are bounded before the engine trace and cannot tunnel through a thin wall");
 before=collisionTrace.Queries;x=std::numeric_limits<float>::quiet_NaN();check(!MirvCameraCollisionApply(true,nullptr,0,10,10,seed,x,y,z)&&collisionTrace.Queries==before,"Non-finite camera targets are rejected before reaching native tracing");
 collisionCommand({"mirv_cam","collision","free","2"});check(MirvCameraCollisionGet().Free,"Invalid boolean commands retain accepted settings");
 MirvCameraCollisionSettings off;MirvCameraCollisionSet(off);collisionTrace.Boxes.clear();MirvCameraCollisionReset();
}
"""
collision_tests+=r"""
void AttachedFollowTests(){
 const double seed[3]={0,0,0};int path=1,attachment=2;float x=0,y=0,z=0;
 auto cfg=MirvCameraCollisionGet();cfg.Radius=1;cfg.Free=true;cfg.Players=false;cfg.IgnoreLocal=false;cfg.Slide=false;
 check(MirvCameraCollisionSet(cfg),"Local-player collision can be enabled separately from other players");
 collisionTrace.Boxes={{{10,-100,-100},{11,100,100},(void*)1}};MirvCameraCollisionReset();x=20;
 MirvCameraCollisionApply(true,nullptr,0,1,1,seed,x,y,z);check(x<9,"Disabling local exclusion includes the recorder even with other players disabled");
 cfg.IgnoreLocal=true;MirvCameraCollisionSet(cfg);x=20;MirvCameraCollisionApply(true,nullptr,0,1.01,1.01,seed,x,y,z);check(x==20,"Local exclusion remains an independent opt-out");
 cfg.Free=false;cfg.Campath=true;cfg.ReturnHalfLife=.2;cfg.ReturnSpeed=10;MirvCameraCollisionSet(cfg);MirvCameraCollisionReset();collisionTrace.Boxes={{{10,-100,-100},{11,100,100},nullptr}};
 x=0;MirvCameraCollisionApply(false,&path,0,1,1,seed,x,y,z);x=20;MirvCameraCollisionApply(false,&path,0,1.01,1.01,seed,x,y,z);const double blocked=x;check(blocked<9,"Set up a blocked campath for controlled return");
 collisionTrace.Boxes.clear();x=20;MirvCameraCollisionApply(false,&path,0,2,2,seed,x,y,z);check(x>blocked&&x<=blocked+1.001,"A blocked path cannot teleport to its goal after a forward stall");
 const double paused=x;x=20;MirvCameraCollisionApply(false,&path,0,2,2,seed,x,y,z);check(std::abs(x-paused)<1e-6,"Paused campath recovery does not advance");
 collisionTrace.Boxes={{{14,-100,-100},{15,100,100},nullptr}};
 double previous=x;
 for(int i=1;i<=200;++i){if(i==100)collisionTrace.Boxes.clear();x=20;MirvCameraCollisionApply(false,&path,0,2+i*.05,2+i*.05,seed,x,y,z);check(x-previous<=.501&&x>=previous-1e-5,"Return movement obeys its speed cap");if(i<100)check(x<13.001,"Return movement is still collision checked against a second obstacle");previous=x;}
 check(std::abs(x-20)<.001,"Controlled return eventually rejoins the authored path");
 MirvCameraCollisionReset();x=20;MirvCameraCollisionApply(false,&path,0,0,0,seed,x,y,z);check(x==20,"An explicit seek resets old catch-up state");
 cfg.Campath=false;cfg.Attached=true;cfg.IgnoreLocal=false;cfg.Players=false;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();
 collisionTrace.Boxes={{{-1,-1,-1},{1,1,1},(void*)2},{{10,-100,-100},{11,100,100},nullptr}};x=20;y=z=0;
 check(MirvCameraAttachedApply(&attachment,(void*)2,seed,1,x,y,z)&&x>8&&x<9,"An attached camera retracts its boom toward the pivot, ignoring its subject");
 collisionTrace.Boxes[1].Min[0]=5;x=20;MirvCameraAttachedApply(&attachment,(void*)2,seed,1.01,x,y,z);check(x<4,"Attachment contraction is immediate even when the return speed is low");
 const double contracted=x;collisionTrace.Boxes.resize(1);x=20;MirvCameraAttachedApply(&attachment,(void*)2,seed,1.02,x,y,z);check(x>contracted&&x<=contracted+.101,"Attachment extension is gradual after the wall clears");
 const double movingPivot[3]={5,0,0};const double previousOffset=x;x=25;MirvCameraAttachedApply(&attachment,(void*)2,movingPivot,1.03,x,y,z);check(x>5&&x-5<=previousOffset+.101,"Boom extension follows a moving pivot instead of imposing the return cap on subject movement");
 // A small subject near a floor gives the anchor an embedded camera hull.
 // Return damping must not disappear merely because that pivot sweep starts solid.
 cfg.Attached=true;cfg.Radius=1;cfg.ReturnHalfLife=.2;cfg.ReturnSpeed=10;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();
 collisionTrace.Boxes={{{10,-100,-10},{11,100,100},nullptr}};x=20;y=0;z=10;
 check(MirvCameraAttachedApply(&attachment,(void*)2,seed,1,x,y,z),"Floor-overlapping anchor initializes a clear camera");
 collisionTrace.Boxes.push_back({{-100,-100,-10},{100,100,-.5},nullptr});x=20;z=10;MirvCameraAttachedApply(&attachment,(void*)2,seed,1.01,x,y,z);const double floorBlockedX=x,floorBlockedZ=z;
 collisionTrace.Boxes.erase(collisionTrace.Boxes.begin());x=20;z=10;MirvCameraAttachedApply(&attachment,(void*)2,seed,1.02,x,y,z);
 check(std::hypot(double(x)-floorBlockedX,double(z)-floorBlockedZ)<=.101,"Floor-overlapping pivot retains collision return speed instead of snapping to the full boom");
 // An embedded pivot can still initialize on the near side of an obstruction.
 collisionTrace.Boxes={{{-100,-100,-10},{100,100,-.5},nullptr},{{10,-100,-10},{11,100,100},nullptr}};MirvCameraAttachedReset();x=20;y=0;z=10;
 check(MirvCameraAttachedApply(&attachment,(void*)2,seed,2,x,y,z)&&x<9.001&&z>.5,"First-frame floor overlap uses a clear boom origin without crossing a wall");
 check(g_AttachedCameraHistory.AnchorEmbedded&&g_AttachedCameraHistory.CollisionActive,"Diagnostics retain the original embedded-anchor condition");
 collisionTrace.Boxes.clear();cfg.SubjectClearance=8;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();x=4;y=z=0;
 check(MirvCameraAttachedApply(&attachment,(void*)2,seed,2,x,y,z)&&x>=7.999,"Optional subject distance also protects non-solid gibs");
 collisionTrace.Boxes={{{6,-100,-100},{7,100,100},nullptr}};MirvCameraAttachedReset();x=4;y=z=0;
 check(MirvCameraAttachedApply(&attachment,(void*)2,seed,2,x,y,z)&&x<5.001&&g_AttachedCameraHistory.SubjectBlocked,"An impossible subject gap holds world safety and reports blocked clearance");
 cfg.SubjectClearance=0;cfg.NearPlane=8;cfg.FrameFov=90;cfg.FrameAspect=16.0/9;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();collisionTrace.Boxes={{{20,-100,-100},{21,100,100},nullptr}};x=30;y=z=0;
 check(MirvCameraAttachedApply(&attachment,(void*)2,seed,2,x,y,z)&&x<12.001&&g_AttachedCameraHistory.CollisionRadius>=7.999,"Near-plane protection expands the existing sweep at wide FOV");
 cfg.NearPlane=0;MirvCameraCollisionSet(cfg);collisionTrace.Boxes={{{-100,-100,-1},{100,100,0},nullptr}};
 double embeddedGround[3]={0,0,-.5},groundExit[3];check(CameraCollisionMove(embeddedGround,embeddedGround,cfg,groundExit)&&groundExit[2]>=1,"Embedded recovery prefers above ground to below a thin floor");
 double aboveGroundGoal[3]={0,0,10};check(CameraCollisionMove(embeddedGround,aboveGroundGoal,cfg,groundExit)&&groundExit[2]>=1,"A recovery goal above the floor cannot send the camera under it first");
 collisionTrace.Boxes={{{-1000,-1000,-1000},{1000,1000,1000},nullptr}};MirvCameraAttachedReset();x=y=z=0;
 check(!MirvCameraAttachedApply(&attachment,(void*)2,seed,2,x,y,z)&&!g_AttachedCameraHistory.Valid,"Deep embedding without a clear recovery is explicitly unavailable");
 // A gib-like anchor rotates the requested camera through the floor. Every
 // accepted output must remain clear, even while exclusion distance cannot fit.
 cfg.SubjectClearance=3;cfg.AttachedSoftDistance=4;cfg.ReturnSpeed=50;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();collisionTrace.Boxes={{{-1000,-1000,-1000},{1000,1000,0},nullptr}};
 const double floorGib[3]={0,0,1};
 for(int i=0;i<=240;++i){const double angle=i*6.283185307179586/240;x=float(30*std::sin(angle));y=0;z=float(1+30*std::cos(angle));const int before=collisionTrace.Queries;
 check(MirvCameraAttachedApply(&attachment,(void*)2,floorGib,10+i/120.0,x,y,z),"Rotating gib camera has a valid floor-safe result");double final[3]={x,y,z};check(CameraCollisionClear(final,cfg,(void*)2)&&z>=.9999,"Rotating gib attachment never passes below the floor");check(collisionTrace.Queries-before<256,"Collision recovery has bounded trace work per frame");}
 cfg.SubjectClearance=0;cfg.AttachedSoftDistance=24;cfg.ReturnSpeed=10;MirvCameraCollisionSet(cfg);
 collisionTrace.Boxes={{{10,-100,-100},{11,100,100},(void*)1}};MirvCameraAttachedReset();x=20;MirvCameraAttachedApply(&attachment,(void*)2,seed,2,x,y,z);check(x<9,"Attached collision includes a different local player when requested");
 collisionTrace.Boxes={{{-1,-1,-1},{1,1,1},(void*)1}};MirvCameraAttachedReset();x=20;MirvCameraAttachedApply(&attachment,(void*)1,seed,2,x,y,z);check(x==20,"The local subject does not block its own pivot sweep when the endpoint is clear");
 collisionTrace.Boxes.clear();MirvCameraAttachedReset();x=20;MirvCameraAttachedApply(&attachment,(void*)2,seed,3,x,y,z);const double movedPivot[3]={1,0,0};x=21;MirvCameraAttachedApply(&attachment,(void*)2,movedPivot,3.01,x,y,z);check(x==21,"Collision alone does not add lag to an unobstructed rigid attachment");
 cfg.Attached=false;cfg.FollowHalfLife=.2;cfg.FollowMaxDistance=128;MirvCameraCollisionSet(cfg);const int queries=collisionTrace.Queries;
 auto simulate=[&](int fps){MirvCameraAttachedReset();x=y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,1,x,y,z);for(int i=1;i<=fps;++i){const double p[3]={10.0*i/fps,0,0};x=float(p[0]);MirvCameraAttachedApply(&attachment,(void*)2,p,1+double(i)/fps,x,y,z);}return double(x);};
 const double low=simulate(30),high=simulate(120);check(low>0&&low<10&&std::abs(low-high)<.13,"Smooth follow remains consistent across 30 and 120 FPS target sampling");
 check(collisionTrace.Queries==queries,"Positional follow can run without collision traces");
 const double endPivot[3]={10,0,0};const double frozen=x;for(int i=0;i<10;++i){x=10;MirvCameraAttachedApply(&attachment,(void*)2,endPivot,2,x,y,z);}check(std::abs(x-frozen)<1e-5,"Demo-time positional follow freezes while paused");
 cfg.FollowMaxDistance=2;MirvCameraCollisionSet(cfg);const double farPivot[3]={100,0,0};x=100;MirvCameraAttachedApply(&attachment,(void*)2,farPivot,2.01,x,y,z);check(x>=98,"Maximum positional lag is bounded");
 x=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,1,x,y,z);check(x==0,"Backward seeking resets positional follow");
 int other=3;x=50;MirvCameraAttachedApply(&other,(void*)3,seed,1.01,x,y,z);check(x==50,"Changing the attachment resets positional follow");
 // Rotation is never filtered, whether follow is on or the boom is recovering.
 cfg.FollowHalfLife=.2;cfg.FollowMaxDistance=128;cfg.Attached=false;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();
 x=20;y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,4,x,y,z);
 x=0;y=20;MirvCameraAttachedApply(&attachment,(void*)2,seed,4.01,x,y,z);check(x>19&&y>0&&y<2,"Follow turns its orbit gradually at a stationary pivot");
 const double pivot2[3]={10,0,0};x=10;y=20;MirvCameraAttachedApply(&attachment,(void*)2,pivot2,4.02,x,y,z);check(x>0&&x<21&&y>0&&y<5,"Root follow and orbit response advance together without an instantaneous orbit jump");
 cfg.FollowHalfLife=0;cfg.Attached=true;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();
 collisionTrace.Boxes={{{10,-100,-100},{11,100,100},nullptr}};x=20;y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,5,x,y,z);const double arm=x;
 collisionTrace.Boxes.clear();x=0;y=20;MirvCameraAttachedApply(&attachment,(void*)2,seed,5.01,x,y,z);check(std::abs(x)<1e-6&&y>arm&&y<=arm+.101,"Collision recovery caps boom length but turns immediately with the entity");
 // Include the attached subject at the endpoint even when all player exclusions are active.
 cfg.IgnoreLocal=true;cfg.Players=false;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();
 collisionTrace.Boxes={{{-2,-2,-2},{2,2,2},(void*)1}};x=1;y=z=0;MirvCameraAttachedApply(&attachment,(void*)1,seed,6,x,y,z);
 MirvTf2Trace_t subject;
 const double endpoint[3]={x,y,z};CameraCollisionTrace(endpoint,endpoint,cfg,subject,nullptr,(void*)1);check(!subject.startSolid&&!subject.allSolid&&x>3,"A close local-subject camera is pushed outside its hull");
 collisionTrace.Boxes={{{-2,-100,-100},{2,100,100},(void*)2},{{4,-100,-100},{5,100,100},nullptr}};MirvCameraAttachedReset();x=20;y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,7,x,y,z);
 check(x<3.001,"A trapped camera cannot be pushed through a wall to escape the subject");
 // Open physical doors and invisible player-only barriers have different rules.
 collisionClasses={{(void*)3,"class C_FuncRespawnRoomVisualizer"},{(void*)4,"func_door"}};
 collisionTrace.Boxes={{{8,-100,-100},{9,100,100},(void*)3},{{10,-100,-100},{11,100,100},(void*)4}};MirvCameraAttachedReset();x=20;y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,8,x,y,z);check(x>8&&x<9,"Camera ignores the spawn team barrier but collides with the closed physical door");
 collisionTrace.Boxes[1].Min[2]=100;collisionTrace.Boxes[1].Max[2]=200;MirvCameraAttachedReset();x=20;MirvCameraAttachedApply(&attachment,(void*)2,seed,8.01,x,y,z);check(x==20,"An open spawn door no longer leaves its invisible team barrier blocking the camera");
 collisionClasses[0].second="func_respawnroomvisualizer";MirvCameraAttachedReset();x=20;MirvCameraAttachedApply(&attachment,(void*)2,seed,8.02,x,y,z);check(x==20,"Spawn barrier filtering also accepts the mapped classname");
 collisionClasses.clear();collisionTrace.Boxes.clear();
 // A missing snapshot is a step in the target, not a request to jump the camera.
 cfg.Attached=false;cfg.FollowHalfLife=.2;cfg.BoneHalfLife=0;cfg.FollowMaxDistance=1000;MirvCameraCollisionSet(cfg);
 auto snapshot=[&](int fps){MirvCameraAttachedReset();x=y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,10,x,y,z);double old=0;const double goal[3]={20,0,0};for(int i=1;i<=fps;++i){x=20;MirvCameraAttachedApply(&attachment,(void*)2,goal,10+double(i)/fps,x,y,z);check(x>=old&&x<20,"A snapshot correction settles smoothly without oscillation or snapping");old=x;}return double(x);};
 const double step30=snapshot(30),step120=snapshot(120);check(std::abs(step30-step120)<1e-5,"A stationary-target correction has the same response at 30 and 120 FPS");
 // Bone animation has its own filter and can be damped without delaying the entity root.
 cfg.FollowHalfLife=0;cfg.BoneHalfLife=.1;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();
 const double head[3]={0,0,72};x=0;y=0;z=72;MirvCameraAttachedApply(&attachment,(void*)2,head,20,x,y,z,seed);
 const double movedRoot[3]={10,0,0},bobbed[3]={10,0,82};x=10;y=0;z=82;MirvCameraAttachedApply(&attachment,(void*)2,bobbed,20.01,x,y,z,movedRoot);check(x==10&&z>72&&z<73,"Bone damping softens head bob while rigid root translation remains immediate");
 const double bonePaused=z;x=10;z=82;MirvCameraAttachedApply(&attachment,(void*)2,bobbed,20.01,x,y,z,movedRoot);check(std::abs(z-bonePaused)<1e-5,"Bone damping freezes with demo time");
 cfg.FollowHalfLife=.15;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();x=0;z=72;MirvCameraAttachedApply(&attachment,(void*)2,head,21,x,y,z,seed);x=10;z=82;MirvCameraAttachedApply(&attachment,(void*)2,bobbed,21.01,x,y,z,movedRoot);check(x>0&&x<1&&z>72&&z<73,"Root follow and bone damping work independently in combination");
 cfg.FollowTeleportDistance=50;MirvCameraCollisionSet(cfg);const double teleRoot[3]={100,0,0},teleHead[3]={100,0,72};x=100;z=72;MirvCameraAttachedApply(&attachment,(void*)2,teleHead,21.02,x,y,z,teleRoot);check(x==100&&z==72,"A large entity teleport resets both filters");
 cfg.FollowTeleportDistance=0;MirvCameraCollisionSet(cfg);x=0;z=72;MirvCameraAttachedApply(&attachment,(void*)2,head,21.03,x,y,z,seed);check(x>90,"Teleport distance reset can be disabled deliberately");
 MirvCameraAttachedReset();x=0;z=72;MirvCameraAttachedApply(&attachment,(void*)2,head,22,x,y,z,seed);cfg.Attached=true;MirvCameraCollisionSet(cfg);collisionTrace.Boxes={{{8,-100,-100},{9,100,100},nullptr}};x=10;z=82;MirvCameraAttachedApply(&attachment,(void*)2,bobbed,22.01,x,y,z,movedRoot);check(x<=7&&std::isfinite(x),"Actual camera movement cannot teleport through a wall with a moving target");
 collisionTrace.Boxes.clear();cfg.Attached=false;cfg.FollowHalfLife=1e-300;cfg.BoneHalfLife=1e-300;MirvCameraCollisionSet(cfg);x=10;z=82;MirvCameraAttachedApply(&attachment,(void*)2,bobbed,22.02,x,y,z,movedRoot);check(std::isfinite(x)&&std::isfinite(z)&&x==10&&z==82,"Tiny positive smoothing values stay finite and behave as rigid attachment");
 cfg.FollowHalfLife=.2;cfg.BoneHalfLife=0;cfg.FollowTeleportDistance=1024;MirvCameraCollisionSet(cfg);
 // Backstepping/strafe/turn sequences must retain the captured side and composition.
 cfg.Attached=false;cfg.FollowHalfLife=.2;cfg.BoneHalfLife=.15;cfg.FollowMaxDistance=128;cfg.FollowTeleportDistance=1024;MirvCameraCollisionSet(cfg);collisionTrace.Boxes.clear();
 for(int fps:{30,120}){MirvCameraAttachedReset();for(int i=0;i<=2*fps;++i){double t=double(i)/fps;const double r[3]={-300*t,80*std::sin(t*2),0},h[3]={r[0],r[1],72};x=float(r[0]-60);y=float(r[1]);z=72;float a[3]={0,0,0};MirvCameraAttachedApply(&attachment,(void*)2,h,30+t,x,y,z,r,a);const double dx=r[0]-x,dy=r[1]-y;check(dx>=29.99&&std::hypot(dx,dy)<=100.01,"Follow cannot carry a backstepping subject through the captured camera");check(std::abs(std::remainder(a[1]-std::atan2(dy,dx)*57.29577951308232,360.0))<40&&std::abs(a[2])<.001,"Strafing follow keeps the subject in frame without turning root noise into horizon roll");}}
 MirvCameraAttachedReset();for(int i=0;i<=360;++i){double t=i/120.0,yaw=179+i/3.0,angle=yaw/57.29577951308232;const double r[3]={80*t,0,0},h[3]={r[0],0,72};x=float(r[0]-60*std::cos(angle));y=float(-60*std::sin(angle));z=72;float a[3]={0,float(std::remainder(yaw,360.0)),0};MirvCameraAttachedApply(&attachment,(void*)2,h,40+t,x,y,z,r,a);const double dx=r[0]-x,dy=-y;check(dx*std::cos(angle)+dy*std::sin(angle)>29.99,"Turning follow retains its captured side across yaw wrapping");check(std::abs(std::remainder(a[1]-std::atan2(dy,dx)*57.29577951308232,360.0))<30&&std::abs(a[2])<.001,"Turning follow retains framing across yaw wrapping");}
 // A real soft approach must stay continuous, without relying on sudden overlap recovery.
 cfg.FollowHalfLife=0;cfg.BoneHalfLife=0;cfg.Attached=true;cfg.Radius=6;cfg.AttachedSoftDistance=24;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();collisionTrace.Boxes={{{-101,-1000,-1000},{-100,1000,1000},nullptr}};
 double oldCamera=-60,oldStep=-1;bool anticipated=false;
 for(int i=0;i<=70;++i){const double r[3]={-double(i),0,0},h[3]={r[0],0,72};x=float(r[0]-60);y=0;z=72;MirvCameraAttachedApply(&attachment,(void*)2,h,50+i*.01,x,y,z,r);if(i){double step=x-oldCamera;check(std::abs(step)<=1.01&&x>=-93.97,"A steady wall approach stays clear and does not hard-cut inward");if(i>2)check(std::abs(step-oldStep)<.1,"Soft collision contraction changes speed progressively");oldStep=step;}if(i==20)anticipated=x>-79.9;oldCamera=x;}
 check(anticipated,"The soft zone starts contracting before the desired camera reaches the wall");
 // Damping must survive the entire collision pipeline, not only an isolated spring.
 cfg.BoneHalfLife=.15;cfg.Radius=1;MirvCameraCollisionSet(cfg);
 auto bob=[&](bool collide){cfg.Attached=collide;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();collisionTrace.Boxes.clear();if(collide)collisionTrace.Boxes.push_back({{-25,-1000,-1000},{-24,1000,1000},nullptr});double lo=1e9,hi=-1e9;for(int i=0;i<=480;++i){double t=i/120.0;const double h[3]={0,0,72+2*std::sin(6.283185307179586*8*t)};x=-60;y=0;z=float(h[2]);MirvCameraAttachedApply(&attachment,(void*)2,h,60+t,x,y,z,seed);if(i>=240){lo=(std::min)(lo,double(z));hi=(std::max)(hi,double(z));}}return hi-lo;};
 const double unblockedBob=bob(false),blockedBob=bob(true);check(unblockedBob<.25&&blockedBob<=unblockedBob*1.05+.001,"Wall retraction does not reintroduce raw bone bob into a damped camera");
 // No arbitrary sideways search when the boom is trapped against its subject.
 cfg.BoneHalfLife=0;cfg.Attached=true;cfg.Radius=1;cfg.AttachedSoftDistance=0;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();collisionTrace.Boxes={{{-2,-100,-100},{2,100,100},(void*)2},{{4,-100,-100},{5,100,100},nullptr}};x=20;y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,70,x,y,z);check(y==0&&z==0&&x<=3,"A trapped attachment cannot teleport along another axis to find framing");
 collisionTrace.Boxes.clear();cfg.Attached=false;cfg.FollowHalfLife=.2;MirvCameraCollisionSet(cfg);
 // Moving snapshot noise must remain attenuated even while the lag limiter is active.
 cfg=MirvCameraCollisionSettings{};cfg.FollowHalfLife=.2;cfg.FollowTeleportDistance=0;MirvCameraCollisionSet(cfg);
 for(double speed:{-300.0,0.0,300.0}){
  auto run=[&](bool noise){MirvCameraAttachedReset();std::vector<double>out;for(int i=0;i<=600;++i){double t=i/120.0;const double r[3]={speed*t+(noise?2*std::sin(50.26548245743669*t):0),0,0},h[3]={r[0],0,72};x=float(r[0]-60);y=0;z=72;MirvCameraAttachedApply(&attachment,(void*)2,h,100+t,x,y,z,r);if(i>=360)out.push_back(x);}return out;};
  auto clean=run(false),noisy=run(true);double lo=1e9,hi=-1e9;for(size_t i=0;i<clean.size();++i){lo=(std::min)(lo,noisy[i]-clean[i]);hi=(std::max)(hi,noisy[i]-clean[i]);}check(hi-lo<1.5,"Moving root noise remains filtered with saturated lag constraints");
 }
 // A long rendered frame is not necessarily a seek.
 MirvCameraAttachedReset();x=-60;y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,110,x,y,z,seed);const double slow[3]={1,0,0};x=-59;MirvCameraAttachedApply(&attachment,(void*)2,slow,110.26,x,y,z,slow);check(x<-59.1&&x>-60,"A continuous frame above .25 demo seconds retains follow smoothing");
 cfg=MirvCameraCollisionSettings{};cfg.Attached=true;cfg.Radius=6;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();collisionTrace.Boxes={{{20,6.1,-100},{22,10.1,100},(void*)3}};x=60;y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,120,x,y,z);collisionTrace.Boxes[0].Min[1]-=.2;collisionTrace.Boxes[0].Max[1]-=.2;x=60;MirvCameraAttachedApply(&attachment,(void*)2,seed,120+1.0/120,x,y,z);check(x>57&&x<60,"A side-entering occluder retracts gradually while the camera hull is clear");
 collisionTrace.Boxes={{{70,-100,-100},{71,100,100},nullptr}};MirvCameraAttachedReset();x=60;y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,121,x,y,z);double displayed=x,capture[3]={x,y,z},captureAngles[3]={0,0,0};MirvCameraAttachedCapturePose(&attachment,capture,captureAngles);check(capture[0]==60,"Recapture recovers the authored pose from the displayed correction");MirvCameraAttachedReset();x=float(capture[0]);MirvCameraAttachedApply(&attachment,(void*)2,seed,121,x,y,z);check(std::abs(x-displayed)<1e-5,"Recapture cannot compress an already corrected boom a second time");
 cfg.Radius=1;cfg.AttachedSoftDistance=0;cfg.Slide=false;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();collisionTrace.Boxes={{{-11.3,-5,-100},{-10.2,-1.2,100},nullptr},{{-2,-2,-2},{2,2,2},(void*)2}};x=-10;y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,122,x,y,z);const double overlapRoot[3]={-8,2,0};collisionTrace.Boxes[1]={{-10,0,-2},{-6,4,2},(void*)2};x=-18;y=-3;MirvCameraAttachedApply(&attachment,(void*)2,overlapRoot,122.01,x,y,z,overlapRoot);double recovered[3]={x,y,z};MirvTf2Trace_t bodyHit;CameraCollisionTrace(recovered,recovered,cfg,bodyHit,nullptr,(void*)2);check(!bodyHit.startSolid&&CameraCollisionClear(recovered,cfg,(void*)2),"A subject overlapping the previous camera cannot trap stop-mode recovery inside its hull");
 collisionTrace.Boxes={{{-2,-2,-2},{2,2,2},(void*)2}};MirvCameraAttachedReset();x=y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,123,x,y,z);double zeroRecovered[3]={x,y,z};CameraCollisionTrace(zeroRecovered,zeroRecovered,cfg,bodyHit,nullptr,(void*)2);check(!bodyHit.startSolid,"Zero-offset attachments leave their subject hull when room is available");
 collisionTrace.Boxes.clear();cfg.Attached=false;cfg.FollowHalfLife=.2;MirvCameraCollisionSet(cfg);
 cfg.Attached=true;cfg.FollowHalfLife=0;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();x=y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,124,x,y,z);check(x==0&&y==0&&z==0,"Zero offset stays unchanged when the endpoint is already clear");
 cfg.Attached=false;cfg.FollowHalfLife=.2;MirvCameraCollisionSet(cfg);
 // Abrupt entity turns must move the orbit and view as one shot, with a bounded turn rate.
 cfg=MirvCameraCollisionSettings{};cfg.FollowHalfLife=.2;cfg.OrbitHalfLife=.15;cfg.OrbitSpeed=180;MirvCameraCollisionSet(cfg);collisionTrace.Boxes.clear();
 for(int fps:{30,120}){
  MirvCameraAttachedReset();double previousYaw=0;float a[3]={0,0,0};
  for(int i=0;i<=fps*3;++i){double rawYaw=i==0?0:(i<fps?170:(i<fps*2?(i%2?179:-179):0)),radians=rawYaw/57.29577951308232;x=float(-60*std::cos(radians));y=float(-60*std::sin(radians));z=0;a[0]=0;a[1]=float(rawYaw);a[2]=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,130+double(i)/fps,x,y,z,seed,a);if(i)check(std::abs(std::remainder(a[1]-previousYaw,360.0))<=180.0/fps+.01,"Sharp turns and yaw wrapping obey the configured orbit speed without a view snap");check(std::abs(std::hypot(x,y)-60)<.001&&std::abs(a[0])<.001&&std::abs(a[2])<.001,"A turning shot retains boom length and horizon instead of cutting through the subject");check(std::abs(std::remainder(a[1]-std::atan2(-y,-x)*57.29577951308232,360.0))<.001,"The view follows the smoothed orbit throughout a sharp turn");previousYaw=a[1];}
 }
 // A coincident first-person attachment has no look-at direction, but its authored view must remain stable.
 MirvCameraAttachedReset();x=y=z=0;float firstPerson[3]={0,0,0};MirvCameraAttachedApply(&attachment,(void*)2,seed,133,x,y,z,seed,firstPerson);firstPerson[1]=179;MirvCameraAttachedApply(&attachment,(void*)2,seed,133+1.0/120,x,y,z,seed,firstPerson);check(firstPerson[1]>0&&firstPerson[1]<=1.501&&std::abs(firstPerson[2])<.001,"Zero-offset follow smooths a sharp view turn without solving a singular look-at");
 // Near-vertical booms and transient invalid inputs must not produce an upside-down branch or poison the shot.
 MirvCameraAttachedReset();double oldPoleYaw=0;for(int i=0;i<=120;++i){double yaw=i==0?0:(i%2?179:-179),radians=yaw/57.29577951308232;x=float(-std::cos(radians));y=float(-std::sin(radians));z=-60;float a[3]={float(-std::atan2(60.0,1.0)*57.29577951308232),float(yaw),0};MirvCameraAttachedApply(&attachment,(void*)2,seed,133.1+i/120.0,x,y,z,seed,a);if(i)check(std::abs(std::remainder(a[1]-oldPoleYaw,360.0))<1.51,"Near-vertical orbit avoids yaw branch flips during wrapping");check(std::abs(a[0])<=90&&std::abs(a[2])<.001,"Near-vertical framing remains upright");oldPoleYaw=a[1];}
 float invalidView[3]={0,std::numeric_limits<float>::quiet_NaN(),0};x=-60;y=z=0;check(!MirvCameraAttachedApply(&attachment,(void*)2,seed,134,x,y,z,seed,invalidView),"Invalid source angles cannot poison persistent follow state");float recoveredView[3]={0,0,0};check(MirvCameraAttachedApply(&attachment,(void*)2,seed,134.01,x,y,z,seed,recoveredView)&&std::isfinite(recoveredView[1]),"The next valid source pose initializes a clean shot");
 // A sharp orbit and the collision solver must stay coherent when used together.
 cfg.Attached=true;cfg.Radius=1;cfg.FollowRecoveryDelay=0;MirvCameraCollisionSet(cfg);collisionTrace.Boxes={{{10,-30,-100},{11,30,100},nullptr},{{-2,-2,-2},{2,2,2},(void*)2}};
 for(int fps:{30,120}){MirvCameraAttachedReset();Afx::Math::Quaternion previous;for(int i=0;i<=2*fps;++i){double yaw=i?170:0,radians=yaw/57.29577951308232;x=float(-60*std::cos(radians));y=float(-60*std::sin(radians));z=0;float a[3]={0,float(yaw),0};MirvCameraAttachedApply(&attachment,(void*)2,seed,134+double(i)/fps,x,y,z,seed,a);double position[3]={x,y,z};MirvTf2Trace_t body;CameraCollisionTrace(position,position,cfg,body,nullptr,(void*)2);check(CameraCollisionClear(position,cfg,(void*)2)&&!body.startSolid&&!body.allSolid,"Sharp orbit collision keeps clearance from geometry and its own subject");auto view=Afx::Math::Quaternion::FromQREulerAngles(Afx::Math::QREulerAngles::FromQEulerAngles({a[0],a[1],a[2]}));if(i){if(Afx::Math::DotProduct(previous,view)<0)view=-1.0*view;Afx::Math::Vector3 axis;check(std::abs(previous.GetAng(view,axis))*57.29577951308232<45,"Collision during a sharp orbit cannot choose a briefly reversed view branch");}previous=view;}}
 collisionTrace.Boxes.clear();
 // A soft-deactivating mirv_aim still owns the view; source follow must not fight it.
 cfg.Attached=false;cfg.FollowRecoveryDelay=1;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();x=-60;y=z=0;float softView[3]={0,45,0};double softFrom[3]={x,y,z};AttachedView(&attachment,(void*)2,seed,seed,137,1,false,softFrom,seed,x,y,z,softView,nullptr,true);x=60;softView[0]=0;softView[1]=45;softView[2]=0;softFrom[0]=60;AttachedView(&attachment,(void*)2,seed,seed,137+1.0/120,1,false,softFrom,seed,x,y,z,softView,nullptr,true);check(std::abs(softView[1]-45)<.001,"Coordinated source framing respects mirv_aim soft-deactivation ownership");
 // Smoothing can be disabled without leaving an angular delay behind.
 cfg.FollowHalfLife=0;cfg.Attached=true;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();x=-60;y=z=0;float rigidAngles[3]={0,0,0};MirvCameraAttachedApply(&attachment,(void*)2,seed,134,x,y,z,seed,rigidAngles);x=0;y=-60;rigidAngles[1]=90;MirvCameraAttachedApply(&attachment,(void*)2,seed,134.01,x,y,z,seed,rigidAngles);check(std::abs(x)<.001&&y==-60&&std::abs(rigidAngles[1]-90)<.001,"Follow zero restores rigid offset and view rotation even with collision enabled");
 // A closed door strands a camera with no physical route; recovery is a bounded, optional cut.
 cfg=MirvCameraCollisionSettings{};cfg.Attached=true;cfg.FollowHalfLife=.2;cfg.Radius=1;cfg.AttachedSoftDistance=0;cfg.Slide=false;cfg.FollowTeleportDistance=10;
 auto closedDoor=[&](double delay,double endRoot=120){cfg.FollowRecoveryDelay=delay;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();collisionTrace.Boxes.clear();x=-60;y=z=0;MirvCameraAttachedApply(&attachment,(void*)2,seed,140,x,y,z,seed);bool recovered=false;double firstCut=0,lastCamera=-60;for(int i=1;i<=360;++i){double t=i/120.0;const double r[3]={(std::min)(endRoot,240*t),0,0};collisionTrace.Boxes.clear();if(t>=.3)collisionTrace.Boxes.push_back({{30,-100,-100},{31,100,100},nullptr});collisionTrace.Boxes.push_back({{r[0]-2,-2,-2},{r[0]+2,2,2},(void*)2});x=float(r[0]-60);y=z=0;float a[3]={0,0,0};MirvCameraAttachedApply(&attachment,(void*)2,r,140+t,x,y,z,r,a);double camera[3]={x,y,z};MirvTf2Trace_t ownBody;CameraCollisionTrace(camera,camera,cfg,ownBody,nullptr,(void*)2);check(!ownBody.startSolid&&!ownBody.allSolid,"Door recovery retains clearance from the attached subject");check(CameraCollisionClear(camera,cfg,(void*)2),"Door recovery never places the camera hull inside map geometry");if(recovered)check(std::abs(x-lastCamera)<4,"Recovery rebases the entire shot without a second camera jump");if(t>=.3&&x>32){if(!recovered)firstCut=t;recovered=true;}lastCamera=x;if(i==72){double paused=x;for(int j=0;j<240;++j){x=float(r[0]-60);MirvCameraAttachedApply(&attachment,(void*)2,r,140+t,x,y,z,r,a);}check(std::abs(x-paused)<.001,"Paused rendering cannot advance the blocked recovery timer");}}
  if(delay>0)check(recovered&&firstCut>=delay+.3-1.0/120-.0001&&firstCut<delay+1,"A camera stranded by a closing door recovers after bounded demo time");else check(!recovered&&x<29,"Recovery zero keeps strict collision instead of cutting through a closed door");return double(x);};
 check(closedDoor(1)>32,"Default blocked recovery rejoins the subject despite a small teleport-reset threshold");closedDoor(.05);closedDoor(1,70);closedDoor(0,70);closedDoor(0);
 collisionTrace.Boxes.clear();cfg=MirvCameraCollisionSettings{};cfg.FollowHalfLife=.2;MirvCameraCollisionSet(cfg);
 collisionCommand({"mirv_cam","attach","follow","orbitHalfLife","0.25"});collisionCommand({"mirv_cam","attach","follow","orbitSpeed","240"});collisionCommand({"mirv_cam","attach","follow","recoveryDelay","2"});auto shotSettings=MirvCameraCollisionGet();check(shotSettings.OrbitHalfLife==.25&&shotSettings.OrbitSpeed==240&&shotSettings.FollowRecoveryDelay==2,"Console controls coordinated orbit and blocked recovery independently");shotSettings.OrbitHalfLife=-1;check(!MirvCameraCollisionSet(shotSettings),"Negative orbit half-life rejects atomically");shotSettings=MirvCameraCollisionGet();shotSettings.OrbitSpeed=std::numeric_limits<double>::infinity();check(!MirvCameraCollisionSet(shotSettings),"Non-finite orbit speed rejects");shotSettings=MirvCameraCollisionGet();shotSettings.FollowRecoveryDelay=61;check(!MirvCameraCollisionSet(shotSettings),"Recovery delay has a finite bounded range");
 cfg=MirvCameraCollisionSettings{};cfg.FollowHalfLife=.2;MirvCameraCollisionSet(cfg);
 // Preserve off-centre composition too, not just a camera aimed exactly at the bone.
 const double from[3]={-60,-10,64},to[3]={-40,15,55},target[3]={0,0,72};float original[3]={10,20,15},corrected[3]={10,20,15};
 auto localDirection=[&](const double*p,const float*a){double f[3],r[3],u[3];Afx::Math::MakeVectors(a[2],a[0],a[1],f,r,u);double d[3],l=0;for(int j=0;j<3;++j){d[j]=target[j]-p[j];l+=d[j]*d[j];}std::array<double,3>out{};for(int j=0;j<3;++j){out[0]+=f[j]*d[j]/std::sqrt(l);out[1]+=r[j]*d[j]/std::sqrt(l);out[2]+=u[j]*d[j]/std::sqrt(l);}return out;};
 check(MirvCameraAttachedReframe(from,to,target,corrected),"Final-position framing correction succeeds");check(corrected[2]==original[2],"Off-centre framing retains the authored horizon roll");auto beforeDirection=localDirection(from,original),afterDirection=localDirection(to,corrected);for(int j=0;j<3;++j)check(std::abs(beforeDirection[j]-afterDirection[j])<1e-6,"Framing correction preserves a deliberately off-centre target");
 check(!MirvCameraAttachedReframe(target,to,target,corrected),"A coincident aiming target cannot create invalid angles");
 // Exercise the actual RenderView stage: world mode stays fixed; entity mode and mirv_aim retain framing.
 const double r0[3]={0,0,0},h0[3]={0,0,72},r1[3]={0,10,0},h1[3]={0,10,72},aimFrom0[3]={-60,0,72},aimFrom1[3]={-60,10,72};
 auto viewTest=[&](int mode,bool useAim){MirvCameraAttachedReset();x=-60;y=0;z=72;float a[3]={0,0,0};AttachedView(&attachment,(void*)2,h0,r0,80,mode,useAim,aimFrom0,h0,x,y,z,a);x=-60;y=10;z=72;a[0]=a[1]=a[2]=0;AttachedView(&attachment,(void*)2,h1,r1,80.01,mode,useAim,aimFrom1,h1,x,y,z,a);return double(a[1]);};
 check(viewTest(3,false)==0,"World mode keeps its fixed heading even with positional follow");check(std::abs(viewTest(1,false))<.001,"Entity mode shares a filtered focus with its orbit instead of turning root jumps into view jitter");check(viewTest(3,true)>1,"An existing mirv_aim override uses the corrected camera position even in world mode");
 MirvCameraAttachedReset();x=-60;y=0;z=72;float offsetAim[3]={0,15,0},cachedAim[3]={0,0,0};AttachedView(&attachment,(void*)2,h0,r0,81,1,true,h0,h0,x,y,z,offsetAim,cachedAim);check(std::abs(offsetAim[1]-15)<.001,"Coincident aim-source fallback preserves deliberate post-aim rotation offsets");
 cfg.Attached=false;cfg.FollowHalfLife=.2;cfg.BoneHalfLife=0;cfg.AttachedSoftDistance=24;MirvCameraCollisionSet(cfg);collisionTrace.Boxes.clear();
 collisionCommand({"mirv_cam","collision","attached","1"});check(MirvCameraCollisionGet().Attached,"Console exposes attached-camera collision independently");
 collisionCommand({"mirv_cam","collision","ignoreLocal","0"});check(!MirvCameraCollisionGet().IgnoreLocal,"Console exposes local-player inclusion");
 collisionCommand({"mirv_cam","collision","returnHalfLife","0.4"});collisionCommand({"mirv_cam","collision","returnSpeed","50"});check(MirvCameraCollisionGet().ReturnHalfLife==.4&&MirvCameraCollisionGet().ReturnSpeed==50,"Console configures collision return damping and speed");
 collisionCommand({"mirv_cam","attach","follow","0.3"});collisionCommand({"mirv_cam","attach","follow","maxDistance","256"});check(MirvCameraCollisionGet().FollowHalfLife==.3&&MirvCameraCollisionGet().FollowMaxDistance==256,"Console configures positional follow and lag limit");
 collisionCommand({"mirv_cam","attach","follow","boneHalfLife","0.12"});collisionCommand({"mirv_cam","attach","follow","teleportDistance","512"});check(MirvCameraCollisionGet().BoneHalfLife==.12&&MirvCameraCollisionGet().FollowTeleportDistance==512,"Console configures bone damping and teleport resets independently");
 collisionCommand({"mirv_cam","collision","subjectClearance","4"});collisionCommand({"mirv_cam","collision","nearPlane","2"});collisionCommand({"mirv_cam","collision","debug","1"});check(MirvCameraCollisionGet().SubjectClearance==4&&MirvCameraCollisionGet().NearPlane==2&&MirvCameraCollisionGet().Debug,"Collision controls share the console settings API");collisionCommand({"mirv_cam","collision","subjectClearance","-1"});check(MirvCameraCollisionGet().SubjectClearance==4,"Invalid subject clearance retains the previous value");auto badPlane=MirvCameraCollisionGet();badPlane.NearPlane=std::numeric_limits<double>::quiet_NaN();check(!MirvCameraCollisionSet(badPlane),"Nonfinite near-plane depths reject atomically");collisionCommand({"mirv_cam","collision","subjectClearance","0"});collisionCommand({"mirv_cam","collision","nearPlane","0"});collisionCommand({"mirv_cam","collision","debug","0"});
 collisionCommand({"mirv_cam","collision","attachedSoftDistance","32"});check(MirvCameraCollisionGet().AttachedSoftDistance==32,"Console exposes the attached collision soft zone");auto invalidSoft=MirvCameraCollisionGet();invalidSoft.AttachedSoftDistance=-1;check(!MirvCameraCollisionSet(invalidSoft),"Invalid collision soft zone is rejected");
 auto invalid=MirvCameraCollisionGet();invalid.BoneHalfLife=std::numeric_limits<double>::quiet_NaN();check(!MirvCameraCollisionSet(invalid),"Non-finite bone smoothing is rejected");invalid=MirvCameraCollisionGet();invalid.FollowTeleportDistance=-1;check(!MirvCameraCollisionSet(invalid),"Negative teleport reset is rejected");
 const auto good=MirvCameraCollisionGet();auto bad=good;bad.FollowHalfLife=-1;check(!MirvCameraCollisionSet(bad)&&MirvCameraCollisionGet().FollowHalfLife==good.FollowHalfLife,"Invalid follow preferences reject atomically");bad=good;bad.ReturnSpeed=std::numeric_limits<double>::infinity();check(!MirvCameraCollisionSet(bad),"Invalid return speed rejects");
 MirvCameraCollisionSettings off;MirvCameraCollisionSet(off);MirvCameraCollisionReset();collisionTrace.Boxes.clear();
}
"""

# Exercise the actual attachment orientation/capture code with deterministic entity poses.
mode_source=(root/'AfxHookSource/MirvCalcs.cpp').read_text()
mode_class=source_region(mode_source,'class CMirvVecAngTf2EntityIndexCalc','#ifndef _WIN64\nclass CMirvVecAngHandleAttachmentCalc','TF2 entity attachment calculator')
mode_class=mode_class.replace('private:', 'public:')
mode_class=mode_class.replace('Mirv_Tf2_GetBoneNames(m_EntityIndex, names)', 'TestBoneNames(m_EntityIndex, names)')
mode_class=mode_class[:marker_at(mode_class,'\tSOURCESDK::TF2::IClientTools * GetTools(','TF2 entity attachment tools accessor')]+r"""
 SOURCESDK::TF2::IClientTools*GetTools(){return &tools;}
 bool GetBase(SOURCESDK::TF2::IClientTools*,SOURCESDK::Vector&pos,float base[3][3],SOURCESDK::QAngle&raw,SOURCESDK::QAngle&facing,bool&ok){
  if((m_EntityIndex>=2048&&!Matches(&tools,(void*)1))||!poseValid||!BindModel((void*)2,poseModel))return false;pos=modelBonePositions.empty()||m_BoneIndex<0?pose:modelBonePositions.at(m_BoneIndex);raw=m_BoneIndex<0?entityAngles:boneAngles;facing=entityAngles;ok=true;
  Mirv_AngleMatrix3(raw.x,raw.y,raw.z,base);m_AnchorEntity=(void*)2;
  m_AnchorRoot[0]=m_AnchorRoot[1]=m_AnchorRoot[2]=0;return true;
 }
};
"""
angle_info=braced_region(mode_class,'bool GetAnglesInfo(','attachment angle info method')
angle_info_start=marker_at(mode_class,'bool GetAnglesInfo(','attachment angle info replacement')
angle_info_body=marker_at(mode_class,'{','attachment angle info replacement body',angle_info_start)
angle_info_prefix=mode_class[angle_info_start:angle_info_body]
mode_class=mode_class[:angle_info_start]+angle_info_prefix+'{ return false; }'+mode_class[angle_info_start+len(angle_info):]
mode_math=source_region(mode_source,'static void Mirv_AngleMatrix3(','class CMirvVecAngTf2EntityIndexCalc','attachment angle math helpers')
mode_preamble=r"""
namespace AttachmentModeTest {
namespace SOURCESDK {struct Vector{float x=0,y=0,z=0;};using QAngle=Vector;namespace TF2{using IClientTools=::SOURCESDK::TF2::IClientTools;using EntitySearchResult=void*;}}
struct CMirvVecAngCalc{CMirvVecAngCalc(const char*){}virtual void Console_PrintBegin(){}};using IMirvVecAngCalc=CMirvVecAngCalc;
struct View{double LastCameraAngles[3]={12,37,-8};}g_Hook_VClient_RenderView;
SOURCESDK::TF2::IClientTools tools;
int g_LevelInitCount=0;const void*poseModel=(void*)1;
unsigned int currentClientHandle=0xffffffffu;unsigned int Mirv_Tf2_EntityHandle(const void*){return currentClientHandle;}unsigned int Mirv_Tf2_HandleForAddress(int){return currentClientHandle;}
std::vector<std::string> boneNames={"root","bip_head"};
std::vector<SOURCESDK::Vector> modelBonePositions;
int TestBoneNames(int,MirvTf2BoneName_t*out){for(size_t i=0;i<boneNames.size();++i)snprintf(out[i].name,64,"%s",boneNames[i].c_str());return int(boneNames.size());}
SOURCESDK::Vector pose{0,0,72};SOURCESDK::QAngle boneAngles{80,170,20},entityAngles{0,90,0};bool poseValid=true;
"""
mode_constants=(root/'AfxHookSource/MirvCalcs.h').read_text();mode_constants=source_region(mode_constants,'#define MIRV_TF2_BONEMODE_BONE','struct MirvTf2Bone_t','TF2 attachment mode constants')
offset_source=(root/'AfxHookSource/MirvCam.cpp').read_text()
offset_function=braced_region(offset_source,'bool CMirvCam::ApplyOffset(','camera offset application method')
mode_offset='struct Offset {float m_OffsetForwad=-60,m_OffsetLeft=0,m_OffsetUp=8,m_OffsetForwardRot=0,m_OffseLeftRot=0,m_OffsetUpRot=0;'+offset_function.replace('CMirvCam::ApplyOffset','ApplyOffset')+'};\n'
mode_tests=r"""
void Run(){
 for(int mode=0;mode<4;++mode)for(int selectedBone:{-1,1}){
  CMirvVecAngTf2EntityIndexCalc c(nullptr,2,selectedBone,mode);SOURCESDK::Vector live,cachedPos;SOURCESDK::QAngle angle,cachedAngle;
  auto compare=[&]{
   check(c.CalcVecAng(live,angle),"Live reference attachment evaluates");
   advancedfx::SceneCache::Entity e;e.Origin[0]=pose.x;e.Origin[1]=pose.y;e.Origin[2]=pose.z;e.Angles[0]=entityAngles.x;e.Angles[1]=entityAngles.y;e.Angles[2]=entityAngles.z;
   float matrix[3][4],rot[3][3];Mirv_AngleMatrix3(boneAngles.x,boneAngles.y,boneAngles.z,rot);for(int r=0;r<3;++r){for(int k=0;k<3;++k)matrix[r][k]=rot[r][k];matrix[r][3]=r==0?pose.x:r==1?pose.y:pose.z;}
   check(c.CalcCachedFrame(e,selectedBone<0?nullptr:matrix,cachedPos,cachedAngle),"Cached attachment evaluates every mode");
   check(std::abs(live.x-cachedPos.x)<.002&&std::abs(live.y-cachedPos.y)<.002&&std::abs(live.z-cachedPos.z)<.002,"Cached translation matches native attachment including captures");
   check(std::abs(std::remainder(double(angle.x-cachedAngle.x),360.0))<.002&&std::abs(std::remainder(double(angle.y-cachedAngle.y),360.0))<.002&&std::abs(std::remainder(double(angle.z-cachedAngle.z),360.0))<.002,"Cached rotation matches native attachment in every mode");
   poseValid=false;check(c.CalcCachedFrame(e,selectedBone<0?nullptr:matrix,cachedPos,cachedAngle),"Cached attachment never queries the live entity");poseValid=true;
   std::ostringstream serialized;serialized<<std::setprecision(17);c.SaveCamera(serialized);std::istringstream serializedInput(serialized.str());auto restored=static_cast<CMirvVecAngTf2EntityIndexCalc*>(CMirvVecAngTf2EntityIndexCalc::LoadCamera(serializedInput));check(restored!=nullptr,"Attachment framing deserializes without a live target");SOURCESDK::Vector loadedPos;SOURCESDK::QAngle loadedAngle;check(restored->CalcCachedFrame(e,selectedBone<0?nullptr:matrix,loadedPos,loadedAngle)&&std::abs(loadedPos.x-live.x)<.002&&std::abs(loadedPos.y-live.y)<.002&&std::abs(loadedPos.z-live.z)<.002&&std::abs(std::remainder(double(loadedAngle.y-angle.y),360.0))<.002,"Serialized attachment framing preserves position and orientation across every mode");delete restored;
   auto rebound=static_cast<CMirvVecAngTf2EntityIndexCalc*>(c.RebindCamera(2));SOURCESDK::Vector reboundPos;SOURCESDK::QAngle reboundAngle;check(rebound->CalcVecAng(reboundPos,reboundAngle),"Rebound attachment evaluates");check(std::abs(reboundPos.x-live.x)<.002&&std::abs(reboundPos.y-live.y)<.002&&std::abs(reboundPos.z-live.z)<.002&&std::abs(std::remainder(double(reboundAngle.y-angle.y),360.0))<.002,"Rebinding preserves native captured offsets and orientation calibration");delete rebound;
   auto retargeted=static_cast<CMirvVecAngTf2EntityIndexCalc*>(c.RetargetCamera(2,selectedBone,mode));SOURCESDK::Vector retargetPos;SOURCESDK::QAngle retargetAngle;
   pose.x+=300;check(retargeted->CalcVecAng(retargetPos,retargetAngle)&&std::abs(retargetPos.x-live.x-300)<.002&&std::abs(retargetPos.y-live.y)<.002&&std::abs(retargetPos.z-live.z)<.002,"Retargeting moves the captured framing with the new subject rather than retaining its world location");check(std::abs(std::remainder(double(retargetAngle.y-angle.y),360.0))<.002,"Retargeting preserves captured orientation and aligned/world calibration in every native mode");pose.x-=300;delete retargeted;


  };
  compare();double origin[3]={12,24,90},angles[3]={-12,45,7};float offset[3];check(c.CaptureCamera(origin,angles,offset),"Capture reference camera");compare();
  pose.x+=40;boneAngles.y-=30;entityAngles.y+=15;compare();pose.x-=40;boneAngles.y+=30;entityAngles.y-=15;compare();
 }
 currentClientHandle=(3u<<12)|2050;CMirvVecAngTf2EntityIndexCalc gib(nullptr,2050,-1,MIRV_TF2_BONEMODE_ENTITY);check(gib.Matches(&tools,(void*)1),"Client attachment pins the complete handle at construction");currentClientHandle+=(1u<<12);check(!gib.Matches(&tools,(void*)1),"Recycled client slots cannot redirect an existing attachment");CMirvVecAngTf2EntityIndexCalc replacement(nullptr,2050,-1,MIRV_TF2_BONEMODE_ENTITY);check(replacement.Matches(&tools,(void*)1),"Explicit reattachment accepts the replacement serial");++g_LevelInitCount;check(!replacement.Matches(&tools,(void*)1),"Demo level changes invalidate client attachments even if a handle repeats");currentClientHandle=0xffffffffu;CMirvVecAngTf2EntityIndexCalc missing(nullptr,2050,-1,MIRV_TF2_BONEMODE_ENTITY);currentClientHandle=(9u<<12)|2050;check(!missing.Matches(&tools,(void*)1),"Initially absent client targets never latch onto later spawns");

 for(int mode:{MIRV_TF2_BONEMODE_BONE,MIRV_TF2_BONEMODE_ENTITY,MIRV_TF2_BONEMODE_ALIGNED,MIRV_TF2_BONEMODE_WORLD}){
 currentClientHandle=(3u<<12)|2050;CMirvVecAngTf2EntityIndexCalc movingGib(nullptr,2050,1,mode);SOURCESDK::Vector gp;SOURCESDK::QAngle ga;check(movingGib.CalcVecAng(gp,ga)&&std::isfinite(ga.x)&&std::abs(gp.z-pose.z)<.001,"Client attachment evaluates bone poses in every attach mode");double co[3]={gp.x+10,gp.y+5,gp.z+7},ca[3]={0,45,0};float captured[3];check(movingGib.CaptureCamera(co,ca,captured),"Client attachment supports existing capture framing");pose.x+=10;check(movingGib.CalcVecAng(gp,ga)&&std::abs(gp.x-(co[0]+10))<.001,"Captured gib camera translates with its target");pose.x-=10;currentClientHandle+=(1u<<12);check(!movingGib.CalcVecAng(gp,ga),"Gib camera stops evaluating a reused client slot");}
 SOURCESDK::Vector position;SOURCESDK::QAngle angles;float offset[3];
 CMirvVecAngTf2EntityIndexCalc camera(nullptr,2,1,MIRV_TF2_BONEMODE_WORLD);
 check(camera.CalcVecAng(position,angles)&&std::abs(angles.x-12)<.001&&std::abs(angles.y-37)<.001&&std::abs(angles.z+8)<.001,"World mode starts with the current camera heading instead of entity or bone angles");
 for(int i=0;i<80;++i){pose={float(i),float(i*.5),float(72+4*sin(i))};entityAngles={float(i%30),float(i*5),0};boneAngles={float(i*3),float(i*7),float(i*4)};camera.CalcVecAng(position,angles);check(position.x==pose.x&&position.y==pose.y&&position.z==pose.z&&std::abs(angles.y-37)<.001&&std::abs(angles.x-12)<.001&&std::abs(angles.z+8)<.001,"World mode retains head bob and translation without inheriting either rotation");}
 const double origin[3]={pose.x-50,pose.y+20,pose.z+10},heading[3]={-10,99,12};check(camera.CaptureCamera(origin,heading,offset),"World mode captures a relative camera composition");
 for(int i=0;i<80;++i){pose={float(i),float(i*2),float(72+8*cos(i))};boneAngles={float(i*2),float(i*8),float(i*5)};entityAngles.y=float(i*9);camera.CalcVecAng(position,angles);check(std::abs(position.x-pose.x+50)<.001&&std::abs(position.y-pose.y-20)<.001&&std::abs(position.z-pose.z-10)<.001&&std::abs(angles.x+10)<.001&&std::abs(angles.y-99)<.001&&std::abs(angles.z-12)<.001,"Captured world-mode offset does not orbit when the player or bone turns");}
 CMirvVecAngTf2EntityIndexCalc root(nullptr,2,-1,MIRV_TF2_BONEMODE_WORLD);root.CalcVecAng(position,angles);check(std::abs(angles.y-37)<.001,"World orientation also works without a bone");
 CMirvVecAngTf2EntityIndexCalc bone(nullptr,2,1,MIRV_TF2_BONEMODE_BONE);bone.CalcVecAng(position,angles);check(angles.x==boneAngles.x&&angles.y==boneAngles.y,"Existing bone mode retains bone rotation");
 CMirvVecAngTf2EntityIndexCalc entity(nullptr,2,1,MIRV_TF2_BONEMODE_ENTITY);entity.CalcVecAng(position,angles);check(angles.y==entityAngles.y,"Existing entity mode retains entity facing");
 pose={0,0,72};entityAngles={0,0,0};boneAngles={70,120,25};const double entityOrigin[3]={-60,0,80},entityHeading[3]={5,0,0};
 CMirvVecAngTf2EntityIndexCalc capturedEntity(nullptr,2,1,MIRV_TF2_BONEMODE_ENTITY);check(capturedEntity.CaptureCamera(entityOrigin,entityHeading,offset),"Entity mode can capture a camera composition");
 for(int i=0;i<120;++i){pose.z=float(72+2*std::sin(i));boneAngles={float(i*3),float(i*5),float(i*7)};capturedEntity.CalcVecAng(position,angles);check(std::abs(position.x+60)<.001&&std::abs(position.y)<.001&&std::abs(position.z-pose.z-8)<.001&&std::abs(angles.x-5)<.001&&std::abs(angles.y)<.001&&std::abs(angles.z)<.001,"Captured entity mode keeps bone translation but excludes bone pitch, yaw and roll");}
 entityAngles.y=45;capturedEntity.CalcVecAng(position,angles);check(std::abs(position.x+60/std::sqrt(2.0))<.001&&std::abs(position.y+60/std::sqrt(2.0))<.001&&std::abs(angles.y-45)<.001&&std::abs(angles.z)<.001,"Captured entity mode rotates with entity facing after bone changes");
 // Video-like integration: actual captured entity calculation -> final view controller.
 auto cfg=MirvCameraCollisionGet();cfg.Attached=true;cfg.FollowHalfLife=.2;cfg.BoneHalfLife=.15;cfg.Radius=6;cfg.IgnoreLocal=false;cfg.Players=true;cfg.AttachedSoftDistance=24;cfg.FollowMaxDistance=128;MirvCameraCollisionSet(cfg);MirvCameraAttachedReset();
 collisionTrace.Boxes={{{-171,-1000,-1000},{-170,1000,1000},nullptr}};pose={0,0,72};entityAngles={0,0,0};boneAngles={0,0,0};CMirvVecAngTf2EntityIndexCalc videoCamera(nullptr,2,1,MIRV_TF2_BONEMODE_ENTITY);videoCamera.CaptureCamera(entityOrigin,entityHeading,offset);
 for(int i=0;i<=360;++i){double t=i/120.0;const double root[3]={-40*t,12*std::sin(t),8*std::floor(t*8)};pose={float(root[0]),float(root[1]),float(root[2]+72+2*std::sin(t*50))};entityAngles={0,float(60*std::sin(t*1.3)),0};boneAngles={float(70*std::sin(t*10)),float(t*200),float(90*std::sin(t*12))};videoCamera.CalcVecAng(position,angles);float x=position.x,y=position.y,z=position.z,a[3]={angles.x,angles.y,angles.z};const double pivot[3]={pose.x,pose.y,pose.z},from[3]={x,y,z};AttachedView(&videoCamera,(void*)2,pivot,root,100+t,1,false,from,pivot,x,y,z,a);double f[3],r[3],u[3];Afx::Math::MakeVectors(a[2],a[0],a[1],f,r,u);double d[3]={pivot[0]-x,pivot[1]-y,pivot[2]-z},dot=0,length=0;for(int j=0;j<3;++j){dot+=f[j]*d[j];length+=d[j]*d[j];}check(dot/std::sqrt(length)>.9&&std::abs(a[2])<1.5,"Captured entity follow retains framing and a stable horizon during backsteps, stairs, turns, head bob and wall approaches");check(x>=-163.97,"The integrated entity camera stays outside map geometry");}
 // Repeat the full pipeline for every attach mode and both attach styles, with/without bones and aiming.
 for(int mode=0;mode<=3;++mode)for(int boneIndex:{-1,1})for(bool captured:{false,true})for(bool useAim:{false,true})for(int fps:{30,120}){
  MirvCameraAttachedReset();pose={0,0,boneIndex<0?0.0f:72.0f};entityAngles={0,0,0};boneAngles={0,0,0};
  CMirvVecAngTf2EntityIndexCalc controller(nullptr,2,boneIndex,mode);Offset manual;
  const double origin[3]={-60,0,pose.z+8};if(captured)check(controller.CaptureCamera(origin,entityHeading,offset),"Each attach mode accepts captured framing");
  for(int i=0;i<=2*fps;++i){double t=double(i)/fps;const double body[3]={-55*t,12*std::sin(t),8*std::floor(t*8)};pose={float(body[0]),float(body[1]),float(body[2]+(boneIndex<0?0:72+2*std::sin(50*t)))};entityAngles={0,float(50*std::sin(t*1.3)),0};boneAngles={float(12*std::sin(5*t)),float(55*std::sin(t*1.7)),float(10*std::sin(6*t))};
   collisionTrace.Boxes={{{-171,-1000,-1000},{-170,1000,1000},nullptr},{{-85-40*t,-45,0},{-65-40*t,-25,300},(void*)1}};
   controller.CalcVecAng(position,angles);float x=position.x,y=position.y,z=position.z,a[3]={angles.x,angles.y,angles.z};const double aimFrom[3]={x,y,z},pivot[3]={pose.x,pose.y,pose.z};if(useAim){double dx=pivot[0]-x,dy=pivot[1]-y,dz=pivot[2]-z;a[0]=float(std::atan2(-dz,std::hypot(dx,dy))*57.29577951308232);a[1]=float(std::atan2(dy,dx)*57.29577951308232);a[2]=0;}const float cachedAim[3]={a[0],a[1],a[2]};if(!captured)manual.ApplyOffset(x,y,z,a[2],a[0],a[1]);
   const double from[3]={x,y,z};float rawAngles[3]={a[0],a[1],a[2]};
   double wantedF[3],wantedR[3],wantedU[3];Afx::Math::MakeVectors(a[2],a[0],a[1],wantedF,wantedR,wantedU);
   double expectedLocal[3]={},rawDirection[3],rawLength=0;for(int j=0;j<3;++j){rawDirection[j]=pivot[j]-from[j];rawLength+=rawDirection[j]*rawDirection[j];}for(int j=0;j<3;++j){expectedLocal[0]+=wantedF[j]*rawDirection[j]/std::sqrt(rawLength);expectedLocal[1]+=wantedR[j]*rawDirection[j]/std::sqrt(rawLength);expectedLocal[2]+=wantedU[j]*rawDirection[j]/std::sqrt(rawLength);}
   AttachedView(&controller,(void*)2,pivot,body,200+mode*10+t,mode,useAim,aimFrom,pivot,x,y,z,a,cachedAim);
   const double finalCamera[3]={x,y,z};check(CameraCollisionClear(finalCamera,cfg,(void*)2),"Every attach mode stays clear of walls and moving entities during combined follow");
   double f[3],r[3],u[3];Afx::Math::MakeVectors(a[2],a[0],a[1],f,r,u);double d[3],length=0,actualLocal[3]={};for(int j=0;j<3;++j){d[j]=pivot[j]-finalCamera[j];length+=d[j]*d[j];}for(int j=0;j<3;++j){actualLocal[0]+=f[j]*d[j]/std::sqrt(length);actualLocal[1]+=r[j]*d[j]/std::sqrt(length);actualLocal[2]+=u[j]*d[j]/std::sqrt(length);}
   if(useAim)check(actualLocal[0]>.99999,"Existing aiming retains its target after final collision correction in every attach mode");
   else if(mode==MIRV_TF2_BONEMODE_WORLD)check(a[0]==rawAngles[0]&&a[1]==rawAngles[1]&&a[2]==rawAngles[2],"World mode retains fixed orientation with captured or manual offsets, with or without a bone");
   else {double error=0;for(int j=0;j<3;++j)error+=(expectedLocal[j]-actualLocal[j])*(expectedLocal[j]-actualLocal[j]);check(error<.4&&actualLocal[0]>.8,"Bone, entity and aligned modes keep the subject within the shot during combined follow and collision");}
  }
 }
 collisionTrace.Boxes.clear();MirvCameraCollisionSettings off;MirvCameraCollisionSet(off);MirvCameraCollisionReset();
 boneAngles={0,0,0};entityAngles={0,45,0};CMirvVecAngTf2EntityIndexCalc aligned(nullptr,2,1,MIRV_TF2_BONEMODE_ALIGNED);aligned.CalcVecAng(position,angles);check(std::abs(angles.y-45)<.001,"Aligned mode still initializes from entity facing");boneAngles.y=30;aligned.CalcVecAng(position,angles);check(std::abs(angles.y-75)<.001,"Aligned mode still inherits subsequent bone turns");
 // Fast turns stress all native attachment modes and both offset workflows.
 cfg.Attached=false;cfg.FollowHalfLife=.2;cfg.BoneHalfLife=.1;cfg.OrbitHalfLife=.15;cfg.OrbitSpeed=360;MirvCameraCollisionSet(cfg);collisionTrace.Boxes.clear();
 for(int mode=0;mode<=3;++mode)for(bool captured:{false,true})for(bool useAim:{false,true})for(int fps:{30,120}){
  MirvCameraAttachedReset();pose={0,0,72};boneAngles=entityAngles={0,0,0};CMirvVecAngTf2EntityIndexCalc shot(nullptr,2,1,mode);Offset manual;const double origin[3]={-60,0,80},heading[3]={0,0,0};if(captured)shot.CaptureCamera(origin,heading,offset);
  double previousPosition[3]={};Afx::Math::Quaternion previousView;bool previous=false;
  for(int i=0;i<=fps*3;++i){double t=double(i)/fps,yaw=i<fps/2?0:(i<fps*2?(i%2?179:-179):0);const double r[3]={40*t,0,0};pose={float(r[0]),0,float(72+2*std::sin(t*40))};entityAngles={0,float(yaw),0};boneAngles={float(15*std::sin(t*18)),float(yaw),float(10*std::sin(t*20))};shot.CalcVecAng(position,angles);float x=position.x,y=position.y,z=position.z,a[3]={angles.x,angles.y,angles.z};const double aimFrom[3]={x,y,z},pivot[3]={pose.x,pose.y,pose.z};if(useAim){a[0]=float(std::atan2(-(pivot[2]-z),std::hypot(pivot[0]-x,pivot[1]-y))*57.29577951308232);a[1]=float(std::atan2(pivot[1]-y,pivot[0]-x)*57.29577951308232);a[2]=0;}const float aimAngles[3]={a[0],a[1],a[2]};if(!captured)manual.ApplyOffset(x,y,z,a[2],a[0],a[1]);float rawAngles[3]={a[0],a[1],a[2]};AttachedView(&shot,(void*)2,pivot,r,350+t,mode,useAim,aimFrom,pivot,x,y,z,a,aimAngles);
   auto view=Afx::Math::Quaternion::FromQREulerAngles(Afx::Math::QREulerAngles::FromQEulerAngles({a[0],a[1],a[2]}));if(previous){if(Afx::Math::DotProduct(previousView,view)<0)view=-1.0*view;Afx::Math::Vector3 axis;check(std::abs(previousView.GetAng(view,axis))*57.29577951308232<900.0/fps+.1,"All attach modes avoid short-lived orientation flips during flicks and yaw wrapping");double distance=std::sqrt(std::pow(x-previousPosition[0],2)+std::pow(y-previousPosition[1],2)+std::pow(z-previousPosition[2],2));check(distance<900.0/fps+.1,"Captured and manual attachments avoid instant positional orbit jumps on sharp turns");}if(mode==3&&!useAim)check(a[0]==rawAngles[0]&&a[1]==rawAngles[1]&&a[2]==rawAngles[2],"World mode preserves its fixed view during the coordinated-follow stress test");previousView=view;previousPosition[0]=x;previousPosition[1]=y;previousPosition[2]=z;previous=true;
  }
 }
 // Recapturing a displayed pose must preserve both the controller and its full calc pipeline.
 cfg.Attached=true;cfg.FollowHalfLife=.2;cfg.BoneHalfLife=.1;cfg.Radius=6;MirvCameraCollisionSet(cfg);
 collisionTrace.Boxes={{{-81,-100,-100},{-80,100,200},nullptr}};
 for(int mode=0;mode<=3;++mode){
  MirvCameraAttachedReset();pose={0,0,72};boneAngles=entityAngles={0,0,0};CMirvVecAngTf2EntityIndexCalc recapture(nullptr,2,1,mode);const double captureOrigin[3]={-60,15,80},captureHeading[3]={5,0,0};recapture.CaptureCamera(captureOrigin,captureHeading,offset);
  float x=0,y=0,z=0,a[3]={};double pivot[3],body[3]={};
  for(int i=0;i<=30;++i){body[0]=i*.1;pose={float(body[0]),0,float(72+std::sin(i*.1))};pivot[0]=pose.x;pivot[1]=pose.y;pivot[2]=pose.z;recapture.CalcVecAng(position,angles);x=position.x;y=position.y;z=position.z;a[0]=angles.x;a[1]=angles.y;a[2]=angles.z;double raw[3]={x,y,z};AttachedView(&recapture,(void*)2,pivot,body,300+i/120.0,mode,false,raw,pivot,x,y,z,a);}
  const double displayed[3]={x,y,z};const float displayedAngles[3]={a[0],a[1],a[2]};double recovered[3]={x,y,z},heading[3]={a[0],a[1],a[2]};check(MirvCameraAttachedCapturePose(&recapture,recovered,heading),"Every mode can recover its displayed attachment pose for recapture");check(recapture.CaptureCamera(recovered,heading,offset),"Every mode accepts a recovered capture pose");recapture.CalcVecAng(position,angles);x=position.x;y=position.y;z=position.z;a[0]=angles.x;a[1]=angles.y;a[2]=angles.z;double raw[3]={x,y,z};AttachedView(&recapture,(void*)2,pivot,body,300+30/120.0,mode,false,raw,pivot,x,y,z,a);
  check(std::abs(x-displayed[0])+std::abs(y-displayed[1])+std::abs(z-displayed[2])<.001,"Recapture retains collision clearance and current follow lag in all modes");check(std::abs(a[0]-displayedAngles[0])+std::abs(a[1]-displayedAngles[1])+std::abs(a[2]-displayedAngles[2])<.01,"Recapture retains the displayed framing in all modes");
 }
 collisionTrace.Boxes.clear();MirvCameraCollisionSettings disabled;MirvCameraCollisionSet(disabled);MirvCameraCollisionReset();
 // Class changes can reorder bones. Bind by identity and fail closed if it disappears.
 poseModel=(void*)10;boneNames={"root","bip_head"};modelBonePositions={{222,0,0},{111,0,0}};CMirvVecAngTf2EntityIndexCalc rebind(nullptr,2,1,MIRV_TF2_BONEMODE_ENTITY);check(rebind.CalcVecAng(position,angles),"Initial model binds its selected bone");
 poseModel=(void*)11;boneNames={"bip_head","root"};modelBonePositions={{111,0,0},{222,0,0}};check(rebind.CalcVecAng(position,angles)&&position.x==111,"Model changes retain a selected bone after reordering");
 poseModel=(void*)12;boneNames={"root","other"};check(!rebind.CalcVecAng(position,angles),"A missing named bone fails rather than following a different limb");
 poseModel=(void*)13;boneNames={"root","bip_head"};modelBonePositions={{222,0,0},{111,0,0}};check(rebind.CalcVecAng(position,angles)&&position.x==111,"A later compatible model can restore the binding");
 modelBonePositions.clear();boneAngles={0,0,0};entityAngles={0,45,0};CMirvVecAngTf2EntityIndexCalc realigned(nullptr,2,1,MIRV_TF2_BONEMODE_ALIGNED);realigned.CalcVecAng(position,angles);boneAngles.y=30;realigned.CalcVecAng(position,angles);check(std::abs(angles.y-75)<.001,"Aligned attachment follows its original calibrated bone");poseModel=(void*)14;realigned.CalcVecAng(position,angles);check(std::abs(angles.y-45)<.001,"Model changes reset uncaptured aligned calibration");
 poseValid=false;double anchor[3],rootOrigin[3];void*subject=nullptr;check(!camera.CalcVecAng(position,angles)&&!camera.GetAttachAnchor(anchor,subject,rootOrigin),"Missing attachment poses invalidate the anchor rather than reusing stale data");poseValid=true;
}
}
"""
test=test.replace('void frame(',mode_preamble+mode_constants+mode_math+mode_class+mode_offset+mode_tests+'\nvoid frame(',1)

test=test.replace('int main(){try{',collision_tests+'\nint main(){try{CollisionTests();AttachedFollowTests();AttachmentModeTest::Run();',1)

neo=(root/'shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_sequencer.cpp').read_text()
neo='#include <cstdint>\nstruct ImVec2; extern void TestRecordNeoLabel(int,int,ImVec2); extern void TestRecordSpanTooltip(int); extern void TestRecordNeoSpanBounds(std::uint64_t,ImVec2,ImVec2); extern void TestRecordNeoSpanHover(std::uint64_t,bool); extern void TestRecordNeoMarqueeSpan(std::uint64_t,ImVec2,ImVec2,ImVec2,ImVec2,bool,bool,bool,bool,int);\n'+neo.replace('TextUnformatted(context.SpanCaption.c_str());','TestRecordSpanTooltip(context.SpanBegin); TextUnformatted(context.SpanCaption.c_str());').replace('snprintf(lbl, sizeof(lbl), "%d", labelIndex);','snprintf(lbl, sizeof(lbl), "%d", labelIndex); TestRecordNeoLabel(*frame,labelIndex,center);')
span_bounds_marker = '''        // Timeline selection owns an active ID while a button is held. Span markers'''
span_bounds_trace = '''        if (selectionId) TestRecordNeoSpanBounds(selectionId, bounds.Min, bounds.Max);\n        // Timeline selection owns an active ID while a button is held. Span markers'''
if span_bounds_marker not in neo:
    raise RuntimeError("NeoTimelineSpan bounds marker not found during test generation")
neo = neo.replace(span_bounds_marker, span_bounds_trace)
hover_result_marker = '        if (hovered) *hovered = hover;'
marquee_update_marker = '''                    else if (!overlaps && !ctrl && !shift && found != context.SpanSelection.end())
                        context.SpanSelection.erase(found);'''
marquee_update_trace = marquee_update_marker + '''
                    if (selectionId) TestRecordNeoMarqueeSpan(selectionId, bounds.Min, bounds.Max, marquee.Min, marquee.Max, overlaps, ctrl, shift, std::find(context.SpanSelection.begin(), context.SpanSelection.end(), selectionId) != context.SpanSelection.end(), int(context.SpanSelection.size()));'''
if neo.count(marquee_update_marker) != 1:
    raise RuntimeError("Neo span selection update marker not found uniquely")
neo = neo.replace(marquee_update_marker, marquee_update_trace)
if neo.count(hover_result_marker) != 1:
    raise RuntimeError("NeoTimelineSpan hover result marker not found uniquely")
neo = neo.replace(hover_result_marker, hover_result_marker + '\n        if (selectionId) TestRecordNeoSpanHover(selectionId, hover);')
neo+='\nnamespace ImGui{void TestSetNeoView(float zoom,int offset){for(auto &entry:sequencerData){entry.second.Zoom=zoom;entry.second.OffsetFrame=offset;}}}\n'
neo += '\nnamespace ImGui{ImVec2 TestNeoPlayheadPoint(double tick){auto&c=sequencerData.at(currentSequencer);return getCurrentFrameBB(tick,c).GetCenter();}double TestNeoDisplayFrame(){return sequencerData.at(currentSequencer).DisplayFrame;}}\n'
neo += '\nnamespace ImGui{bool TestIsNeoTimelineSpanSelected(std::uint64_t id){auto found=sequencerData.find(currentSequencer);if(found==sequencerData.end())return false;const auto &selection=found->second.SpanSelection;return id&&std::find(selection.begin(),selection.end(),id)!=selection.end();}bool TestNeoIsSelecting(){auto found=sequencerData.find(currentSequencer);return found!=sequencerData.end()&&found->second.StateOfSelection==SelectionState::Selecting;}}\n'
neo_file=out/'neo_labels_test.cpp';neo_file.write_text(neo)
module_test_source=out/'CameraOverlayDemoLibrary_test.cpp';module_test_source.write_text(module_source)
recording_module_test_source=out/'CameraOverlayRecording_test.cpp';recording_module_test_source.write_text(recording_module_source)
player_repair_track_test_source=out/'CameraOverlayPlayerRepairTrack_test.cpp'
# The extracted production module is compiled separately. Route its timeline-span
# calls through the same test observer used by the generated overlay fixture so
# sample positions and clicks remain observable without changing production code.
track_span_observer = '#include <cstdint>\nbool trackSpan(int begin,int end,ImU32 color,const char*caption=nullptr,bool*hovered=nullptr,bool block=false,bool selected=false,int blendEnd=-1,bool groupHeader=false,bool interactive=true,std::uint64_t selectionId=0);\n'
instrumented_player_repair_track = player_repair_track_source.replace('ImGui::NeoTimelineSpan(', 'trackSpan(')
player_repair_track_test_source.write_text('#include <imgui.h>\n' + track_span_observer + instrumented_player_repair_track)
work_range_track_test_source=out/'CameraOverlayWorkRangeTrack_test.cpp'
instrumented_work_range_track = work_range_track_source.replace('ImGui::NeoTimelineSpan(', 'trackSpan(')
work_range_track_test_source.write_text('#include <imgui.h>\n' + track_span_observer + instrumented_work_range_track)
command_marker_track_test_source=out/'CameraOverlayCommandMarkerTrack_test.cpp'
instrumented_command_marker_track = command_marker_track_source.replace('ImGui::NeoTimelineSpan(', 'trackSpan(')
command_marker_track_test_source.write_text('#include <imgui.h>\n' + track_span_observer + instrumented_command_marker_track)
demo_event_track_test_source=out/'CameraOverlayDemoEventTrack_test.cpp'
instrumented_demo_event_track = demo_event_track_source.replace('ImGui::NeoTimelineSpan(', 'trackSpan(')
demo_event_track_test_source.write_text('#include <imgui.h>\n' + track_span_observer + instrumented_demo_event_track)

dock_persistence_fixture = r"""
namespace DockingPersistenceTest {
static ImGuiContext *setupContext() {
    ImGuiContext *context = ImGui::CreateContext();
    ImGui::SetCurrentContext(context);
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1600.0f, 1000.0f);
    unsigned char *pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->AddFontDefault();
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    return context;
}
void Run() {
    ImGuiContext *previous = ImGui::GetCurrentContext();
    std::string savedIni;
    using namespace AfxHookSource::CameraOverlay;
    ImGuiContext *context = setupContext();
    g_Docking = true;
    g_OverlayPaths.studioDockLayoutVersion = 0;
    g_ShowCurveEditor = false;
    g_ShowSequencer = false;
    SetOpen(true);
    frame();
    frame();
    ImGuiWindow *studio = ImGui::FindWindowByName("HLAE Studio");
    ImGuiWindow *graph = ImGui::FindWindowByName("Campath Graph");
    check(studio && graph && studio->DockNode && studio->DockNode == graph->DockNode,
        "Fresh Studio layout docks Studio and Graph in the same editor node");
    check(studio && studio->DockNode && studio->DockNode->SelectedTabId == studio->TabId,
        "Fresh Studio layout explicitly selects HLAE Studio");
    check(graph && graph->DockNode, "Campath Graph is attached to the fresh dock layout");

    ImGui::FocusWindow(graph);
    frame();
    frame();
    check(graph->DockNode && graph->DockNode->SelectedTabId == graph->TabId,
        "Selecting Campath Graph updates the active dock tab");
    SetOpen(false);
    frame(); // KeepAliveOnly frame while the overlay is hidden.
    SetOpen(true);
    frame();
    frame();
    check(graph->DockNode && graph->DockNode->SelectedTabId == graph->TabId,
        "Closing and reopening the overlay preserves the selected Graph tab");

    size_t iniSize = 0;
    const char *ini = ImGui::SaveIniSettingsToMemory(&iniSize);
    if (ini && iniSize)
        savedIni.assign(ini, iniSize);
    char selectedLine[64];
    ImFormatString(selectedLine, IM_ARRAYSIZE(selectedLine), "Selected=0x%08X", graph->TabId);
    check(!savedIni.empty() && savedIni.find(selectedLine) != std::string::npos,
        "ImGui .ini serialization records the selected dock tab");

    SetOpen(false);
    ImGui::SetCurrentContext(context);
    ImGui::DestroyContext(context);
    context = setupContext();
    ImGui::LoadIniSettingsFromMemory(savedIni.c_str());
    g_OverlayPaths.studioDockLayoutVersion = 3; // Existing layouts from before the tab-selection fix.
    g_Docking = true;
    SetOpen(true);
    frame();
    frame();
    frame();
    studio = ImGui::FindWindowByName("HLAE Studio");
    graph = ImGui::FindWindowByName("Campath Graph");
    check(studio && graph && studio->DockNode && studio->DockNode == graph->DockNode,
        "Existing v3 layout keeps Studio and Graph in the same node");
    check(studio && studio->DockNode && studio->DockNode->SelectedTabId == studio->TabId,
        "Existing v3 layout migrates the old default Graph selection to Studio");

    ImGui::FocusWindow(graph);
    frame();
    frame();
    check(graph && graph->DockNode && graph->DockNode->SelectedTabId == graph->TabId,
        "User can reselect Campath Graph after the one-time migration");
    ini = ImGui::SaveIniSettingsToMemory(&iniSize);
    savedIni.assign(ini ? ini : "", ini ? iniSize : 0);
    SetOpen(false);
    ImGui::SetCurrentContext(context);
    ImGui::DestroyContext(context);

    context = setupContext();
    ImGui::LoadIniSettingsFromMemory(savedIni.c_str());
    g_OverlayPaths.studioDockLayoutVersion = 4; // The migration has already been applied.
    g_Docking = true;
    SetOpen(true);
    frame();
    frame();
    frame();
    studio = ImGui::FindWindowByName("HLAE Studio");
    graph = ImGui::FindWindowByName("Campath Graph");
    check(studio && graph && studio->DockNode && studio->DockNode == graph->DockNode,
        "Migrated layout still restores Studio and Graph in the same node");
    check(graph && graph->DockNode && graph->DockNode->SelectedTabId == graph->TabId,
        "A user-selected Graph tab persists across a subsequent application session");

    SetOpen(false);
    ImGui::SetCurrentContext(context);
    ImGui::DestroyContext(context);
    ImGui::SetCurrentContext(previous);
    g_Docking = false;
}
}
"""
test = test.replace("int main(){try{", dock_persistence_fixture + "\nint main(){try{", 1)
test = test.replace(
    'ImGui::DestroyContext();std::cout<<checks<<" headless Paper overlay checks passed\\n";',
    'DockingPersistenceTest::Run();ImGui::DestroyContext();std::cout<<checks<<" headless Paper overlay checks passed\\n";',
    1
)

source=out/'overlay_test.cpp';source.write_text(preamble+render_code+cursor_code+preview_api+marker_observer+marker_clock+demo_time+fix_api+pov_api+repair_api+fix_command+collision_code+s+cache_native_command+native+view+test)
cmd=['g++','-std=c++17','-O0','-Dabstract=','-include',str(root/'tests/fork_features/support/msvc_crt_compat.h'),'-I'+str(root),'-I'+str(root/'AfxHookSource'),'-I'+str(imgui),'-I'+str(root/'shared/overlay/third_party/imgui_neo_sequencer'),str(source),str(module_test_source),str(recording_module_test_source),str(player_repair_track_test_source),str(work_range_track_test_source),str(command_marker_track_test_source),str(demo_event_track_test_source),str(root/'AfxHookSource/CameraOverlaySequencer.cpp'),str(root/'AfxHookSource/CampathLabelLayout.cpp'),str(root/'shared/CamPath.cpp'),str(root/'shared/AfxMath.cpp'),str(root/'shared/DemoPlaybackClock.cpp'),str(root/'shared/DemoSeekState.cpp'),str(root/'shared/CommandSystem.cpp'),str(root/'shared/DemoTimeline.cpp'),str(root/'shared/DemoTimelineAnalysis.cpp'),str(root/'shared/DemoLibrary.cpp'),str(root/'shared/DemoLibrarySearch.cpp'),str(root/'shared/DemoLibraryCatalog.cpp'),str(root/'shared/DemoLibrarySettings.cpp'),str(root/'shared/DemoLibraryCache.cpp'),str(root/'shared/DemoBookmarks.cpp'),str(root/'shared/DemoCollections.cpp'),str(root/'shared/PlayerRepair.cpp'),str(root/'shared/AfxConsole.cpp')]+[str(imgui/f) for f in ['imgui.cpp','imgui_draw.cpp','imgui_widgets.cpp','imgui_tables.cpp']]+[(str(neo_file) if f=='imgui_neo_sequencer.cpp' else str(root/'shared/overlay/third_party/imgui_neo_sequencer'/f)) for f in ['imgui_neo_sequencer.cpp','imgui_neo_internal.cpp']]+[str(root/'shared/overlay/third_party/imguizmo/ImGuizmo.cpp'),'-o',str(out/'overlay_test')]
if args.sanitize:cmd[1:1]=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
p=subprocess.run(cmd,capture_output=True,text=True);(out/'build.log').write_text(p.stdout+p.stderr)
if p.returncode:print(p.stderr[-6500:]);raise SystemExit(p.returncode)
with tempfile.TemporaryDirectory(prefix='hlae-recovery-test-') as recovery:
 p=subprocess.run([str(out/'overlay_test')],cwd=out,capture_output=True,text=True,env=dict(os.environ,LOCALAPPDATA=recovery))
 print(p.stdout+p.stderr);raise SystemExit(p.returncode)
