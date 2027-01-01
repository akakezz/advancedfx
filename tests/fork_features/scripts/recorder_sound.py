"""Exercise the actual recorder mute against a fake IEngineSoundClient003 ABI."""
from pathlib import Path
import argparse
import json
import struct
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument('--build-dir', type=Path)
parser.add_argument('--engine-dir', type=Path, help='Also validate against installed TF2 Windows engine binaries')
parser.add_argument('--engine-dll', type=Path, action='append', default=[], help='Validate against this engine.dll (may be repeated)')
args = parser.parse_args()
root = Path(__file__).resolve().parents[3]
native = (root / 'AfxHookSource/MirvCommands.cpp').read_text()
code = native[native.index('// TF2 POV recorder sound mute.'):native.index('// End TF2 POV recorder sound mute.')]
platform_a=code.index('// Platform-specific resolver')
platform_b=code.index('// End platform-specific recorder sound resolver.')
resolver=code[code.index('void *Tf2FindStartSound('):code.index('bool Tf2InstallRecorderSoundHook(')]
code=code[:platform_a]+'bool Tf2InstallRecorderSoundHook(void *);\nbool Tf2ResolveRecorderVoiceChannels(){return true;}\n'+code[platform_b:]
command = native[native.index('// TF2 recorder sound command.'):native.index('// End TF2 recorder sound command.')]
preamble = r'''
RECORDER_SOUND_MODE_ENUM
DEMO_FIX_PREFERENCE_ENUM
namespace AfxHookSource{namespace CameraOverlay{
static RecorderSoundMode g_TestRecorderSoundMode = RecorderSoundMode::Default;
RecorderSoundMode GetRecorderSoundMode(){return g_TestRecorderSoundMode;}
void RememberDemoFixPreference(DemoFixPreference,double);
}}
namespace advancedfx{namespace Tf2PovFixes{inline bool IsFreezeCamSoundName(const char*){return false;}}}
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <filesystem>
#include <iomanip>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <fstream>
#include <cstdint>
#include <stdexcept>
#include <strings.h>
#define __cdecl
#define __thiscall
#define __fastcall
using DWORD=unsigned long;DWORD soundThread=1;DWORD GetCurrentThreadId(){return soundThread;}
using LONG=long;using PVOID=void*;constexpr LONG NO_ERROR=0;
LONG DetourTransactionBegin(){return NO_ERROR;}LONG DetourUpdateThread(void*){return NO_ERROR;}
LONG DetourAttach(PVOID*,PVOID){return NO_ERROR;}LONG DetourTransactionCommit(){return NO_ERROR;}
void DetourTransactionAbort(){}void*GetCurrentThread(){return nullptr;}
unsigned long long fakeClock=1000;unsigned long long GetTickCount64(){return fakeClock++;}
#define __thiscall
#define _stricmp strcasecmp
#define Tier0_Msg printf
#define Tier0_Warning printf
struct Alloc { int Frees=0; void Free(void*p){++Frees;free(p);} } alloc;
namespace SOURCESDK { namespace L4D2 { Alloc *g_pMemAlloc=&alloc; } }
enum {SourceSdkVer_TF2=1,SourceSdkVer_TF2Classified=2};
int g_SourceSdkVer=SourceSdkVer_TF2;
struct DemoInfo {int Tick=128;int GetDemoPlaybackTick(){return Tick;}} demoInfo;
struct Engine {
 bool Playing=true,Hltv=false,Loading=false;int Local=1;
 bool IsPlayingDemo(){return Playing;}bool IsHLTV(){return Hltv;}
 bool IsDrawingLoadingImage(){return Loading;}int GetLocalPlayer(){return Local;}
 DemoInfo*GetDemoInfoEx(){return &demoInfo;}
} engine, *g_VEngineClient=&engine;
struct Vec3 {float x=0,y=0,z=0;};
struct Entity {
 int Index;Entity*Owner=nullptr;Vec3 Origin{};const char*Classname="entity";
 bool Player=false,ViewModel=false,ViewModelOrAttachment=false,Weapon=false;
 Entity(int index,Entity*owner=nullptr):Index(index),Owner(owner){}
};
Entity player(1),other(2),weapon(3,&player),viewmodel(4,&weapon),nonNetwork(0,&player);
std::vector<Entity*> entities{&player,&other,&weapon,&viewmodel,&nonNetwork};
struct Tools {
 Entity*FirstEntity(){return entities.empty()?nullptr:entities.front();}
 Entity*NextEntity(Entity*e){auto i=std::find(entities.begin(),entities.end(),e);return i!=entities.end()&&++i!=entities.end()?*i:nullptr;}
 int GetEntIndex(Entity*e){return e->Index;}Entity*GetOwnerEntity(Entity*e){return e->Owner;}
 size_t GetToolHandleForEntityByIndex(int index){for(auto*e:entities)if(e->Index==index)return reinterpret_cast<size_t>(e);return 0;}
 bool IsValidHandle(size_t handle){return handle!=0;}
 const char*GetClassname(size_t handle){return reinterpret_cast<Entity*>(handle)->Classname;}
 Vec3 GetAbsOrigin(size_t handle){return reinterpret_cast<Entity*>(handle)->Origin;}
 bool IsPlayer(Entity*e){return e&&e->Player;}
 bool IsViewModel(Entity*e){return e&&e->ViewModel;}
 bool IsViewModelOrAttachment(Entity*e){return e&&e->ViewModelOrAttachment;}
 bool IsWeapon(Entity*e){return e&&e->Weapon;}
} tools;
struct EntitySetup {
 EntitySetup(){
  player.Player=true;player.Classname="class C_TFPlayer";player.Origin={10,20,30};
  other.Player=true;other.Classname="class C_TFPlayer";other.Origin={100,200,300};
  weapon.Classname="tf_weapon_test";weapon.Weapon=true;weapon.Origin={11,21,31};
  viewmodel.Classname="viewmodel";viewmodel.ViewModel=true;viewmodel.ViewModelOrAttachment=true;
  viewmodel.Origin={12,22,32};
 }
} entitySetup;
bool Mirv_Tf2_GetEntityOriginAngles(int index,float outOrigin[3],float outAngles[3]){
 for(auto*e:entities)if(e&&e->Index==index){
  outOrigin[0]=e->Origin.x;outOrigin[1]=e->Origin.y;outOrigin[2]=e->Origin.z;
  outAngles[0]=outAngles[1]=outAngles[2]=0;return true;
 }
 return false;
}
bool toolsAvailable=true;
struct CClientToolsTf2 {
 static CClientToolsTf2*Instance(){static CClientToolsTf2 t;return toolsAvailable?&t:nullptr;}
 Tools*GetClientTools(){return &tools;}
};
void*SoundFactory(const char*,int*);
void*(*g_AppSystemFactory)(const char*,int*)=SoundFactory;
void MirvFix_RecorderSoundUpdate();
bool MirvFix_SetRecorderSoundPosition(bool);
bool MirvFix_GetRecorderSoundPosition();
bool MirvFix_SetRecorderSoundMute(bool);
bool MirvFix_GetRecorderSoundMute();
bool MirvFix_ArmRecorderSoundMute(bool);
namespace AfxHookSource{namespace CameraOverlay{
void RememberDemoFixPreference(DemoFixPreference setting,double value){
 if(setting!=DemoFixPreference::RecorderSoundMode)return;
 if(!std::isfinite(value)||value<0||value>2||std::floor(value)!=value)return;
 g_TestRecorderSoundMode=static_cast<RecorderSoundMode>(static_cast<int>(value));
 if(g_TestRecorderSoundMode==RecorderSoundMode::Default){
  MirvFix_SetRecorderSoundPosition(false);
  MirvFix_ArmRecorderSoundMute(false);
  if(MirvFix_GetRecorderSoundMute())MirvFix_SetRecorderSoundMute(false);
 }else if(g_TestRecorderSoundMode==RecorderSoundMode::WorldSpace){
  MirvFix_ArmRecorderSoundMute(false);
  if(MirvFix_GetRecorderSoundMute())MirvFix_SetRecorderSoundMute(false);
  if(engine.Playing&&!engine.Hltv&&!engine.Loading&&!MirvFix_GetRecorderSoundPosition())
   MirvFix_SetRecorderSoundPosition(true);
 }else{
  MirvFix_SetRecorderSoundPosition(false);
  MirvFix_ArmRecorderSoundMute(true);
  if(engine.Playing&&!engine.Hltv&&!engine.Loading&&!MirvFix_GetRecorderSoundMute())
   MirvFix_SetRecorderSoundMute(true);
 }
}
}}
'''
resolver_test = r"""
std::map<uintptr_t,std::vector<unsigned char>> soundCode;
bool Tf2SoundCodeRead(const void*address,void*buffer,size_t length){
 auto a=reinterpret_cast<uintptr_t>(address);
 for(auto&segment:soundCode)if(a>=segment.first&&a-segment.first<=segment.second.size()&&length<=segment.second.size()-(a-segment.first)){
  memcpy(buffer,segment.second.data()+a-segment.first,length);return true;
 }
 return false;
}
"""+resolver+r"""
void ResolverCheck(bool ok,const char*why){if(!ok)throw std::runtime_error(why);}
void RunEngineCase(const char*file,uintptr_t base,uintptr_t ambient,bool is64){
 std::ifstream input(file,std::ios::binary);std::vector<unsigned char> data((std::istreambuf_iterator<char>(input)),{});
 ResolverCheck(!data.empty(),"engine test image exists");soundCode.clear();soundCode.emplace(base,std::move(data));
 auto result=Tf2FindStartSound(reinterpret_cast<void*>(ambient),is64);
 ResolverCheck(result!=nullptr,"versioned ambient emitter resolves one verified native sound start in the installed engine");
}
void ResolverTests(){
 for(bool is64:{false,true}){
  soundCode.clear();auto&code=soundCode[0x1000];code.assign(256,0x90);
  std::vector<unsigned char> prefix=is64?std::vector<unsigned char>{0xc6,0x44,0x24,0x20,1,0xc7,0x44,0x24,0x28,255,255,255,255,0xc7,0x44,0x24,0x2c,6,0,0,0}:std::vector<unsigned char>{0xc6,0x45,0xa4,1,0xc7,0x45,0xac,255,255,255,255,0xc7,0x45,0xb0,6,0,0,0};
  std::copy(prefix.begin(),prefix.end(),code.begin()+16);
  std::vector<unsigned char> flag=is64?std::vector<unsigned char>{0x89,0x44,0x24,0x5c}:std::vector<unsigned char>{0x89,0x45,0xdc};std::copy(flag.begin(),flag.end(),code.begin()+48);
  code[64]=0xe8;int relative=0x2000-(0x1000+69);memcpy(code.data()+65,&relative,4);
  auto&entry=soundCode[0x2000];
  if(is64){
   // TF2C 3.1.0: RBX-preserving function with a short stack adjustment.
   entry={0x40,0x53,0x48,0x83,0xec,0x70,0x48,0x83,0x79,0x10,0x00,0x48,0x8b,0xd9,0x75,0x08,0x33,0xc0,0x48,0x83,0xc4,0x70,0x5b,0xc3};
   entry.resize(32,0xcc);
  }else{
   entry={0x55,0x8b,0xec,0x81,0xec,0xc4,1,0,0,0x56,0x8b,0x75,8,0x83,0x7e,0x10,0,0x75,7,0x33,0xc0};
   entry.resize(32,0xcc);
  }
  ResolverCheck(Tf2FindStartSound((void*)0x1000,is64)==(void*)0x2000,
                is64?"TF2C 3.1.0 native sound start resolves":"x86 native sound start resolves");
  if(is64){
   // TF2C 3.2.8: RDI-preserving function with a 32-bit stack adjustment.
   entry={0x40,0x57,0x48,0x81,0xec,0x60,0x02,0x00,0x00,0x48,0x83,0x79,0x10,0x00,0x48,0x8b,0xf9,0x75,0x0b,0x33,0xc0,0x48,0x81,0xc4,0x60,0x02,0x00,0x00,0x5f,0xc3};
   entry.resize(32,0xcc);
   ResolverCheck(Tf2FindStartSound((void*)0x1000,is64)==(void*)0x2000,"TF2C 3.2.8 native sound start resolves");
   entry[27]^=1;
   ResolverCheck(!Tf2FindStartSound((void*)0x1000,is64),"mismatched stack cleanup is rejected");
   entry[27]^=1;
  }
  auto saved=code[48];code[48]=0x90;ResolverCheck(!Tf2FindStartSound((void*)0x1000,is64),"unknown flags layout is rejected");code[48]=saved;
  entry[0]=0x90;ResolverCheck(!Tf2FindStartSound((void*)0x1000,is64),"unknown start entry is rejected");entry[0]=is64?0x40:0x55;
  soundCode[0x3000]=entry;code[80]=0xe8;relative=0x3000-(0x1000+85);memcpy(code.data()+81,&relative,4);
  ResolverCheck(!Tf2FindStartSound((void*)0x1000,is64),"ambiguous sound start discovery is rejected");
 }
 soundCode.clear();
}
"""

test = r'''
std::vector<Tf2ActiveSound> sounds;
unsigned char lastStartParams[96]{};
std::vector<int> nativeStartSources, apiStopSources;
void*table[18]={};
struct SoundInterface{void**Vtable=table;}soundInterface;
void*toolTable[39]={};
struct ToolFrameworkInterface{void**Vtable=toolTable;}toolFramework;
bool nativeToolMode=false,toolFrameworkAvailable=true;
bool NativeToolInToolMode(void*){return nativeToolMode;}
struct ToolFrameworkSetup{ToolFrameworkSetup(){toolTable[38]=reinterpret_cast<void*>(NativeToolInToolMode);}}toolFrameworkSetup;
bool interfaceAvailable=true,badQuery=false,hookAvailable=true;int queries=0,writes=0,starts=0;
int Start(void*params){
 ++starts;
 if(params){
  memcpy(lastStartParams,params,sizeof(lastStartParams));
  int source=0;memcpy(&source,static_cast<unsigned char*>(params)+8,sizeof(source));
  nativeStartSources.push_back(source);
 }
 return 77;
}
namespace { bool Tf2InstallRecorderSoundHook(void*){if(!hookAvailable)return false;g_Tf2StartSound=Start;return true;} }
// Native emitter layout: flags precede pitch. Populate both, including normal pitch 100.
int Emit(int source,int channel=2,int flags=0,bool ambient=false,int pitch=100){
 char p[96]{};p[0]=ambient;memcpy(p+8,&source,4);memcpy(p+12,&channel,4);
 void*sfx=(void*)0x100;float volume=.8f;int level=75;
 float origin[3]={7,8,9},direction[3]={0,1,0};
 memcpy(p+(sizeof(void*)==8?24:20),origin,sizeof(origin));
 memcpy(p+(sizeof(void*)==8?36:32),direction,sizeof(direction));
 memcpy(p+16,&sfx,sizeof(sfx));p[sizeof(void*)==8?48:44]=1;
 memcpy(p+(sizeof(void*)==8?52:48),&volume,4);memcpy(p+(sizeof(void*)==8?56:52),&level,4);
 memcpy(p+(sizeof(void*)==8?60:56),&flags,4);memcpy(p+(sizeof(void*)==8?64:60),&pitch,4);
 return Tf2RecorderStartSound(p);
}
// Mirrors CEngineSoundClient::StopSound: it emits a regular StartSoundParams_t
// request with the stop flag, which the lower-level hook can remap.
void StopSoundThroughEngine(int source,int channel){
 apiStopSources.push_back(source);
 Emit(source,channel,4,false,100);
}
void Query(void*,Tf2ActiveSoundList&list){
 ++queries;
 if(badQuery){list.Size=-1;return;}
 int n=list.Size+(int)sounds.size();
 if(n>list.Capacity){list.Memory=(Tf2ActiveSound*)realloc(list.Memory,n*sizeof(Tf2ActiveSound));list.Capacity=n;list.Elements=list.Memory;}
 for(auto s:sounds)list.Memory[list.Size++]=s;
}
void Volume(void*,int guid,float v){++writes;for(auto&s:sounds)if(s.Guid==guid)s.Volume=v;}
void*SoundFactory(const char*name,int*){
 if(interfaceAvailable&&!strcmp(name,"IEngineSoundClient003"))return &soundInterface;
 if(toolFrameworkAvailable&&!strcmp(name,"VTOOLFRAMEWORKVERSION002"))return &toolFramework;
 return nullptr;
}
Tf2ActiveSound Make(int guid,int source,float volume=.8f){Tf2ActiveSound s{};s.Guid=guid;s.Source=source;s.Volume=volume;s.Filename=(void*)size_t(guid);return s;}
void Check(bool ok,const char*why){if(!ok)throw std::runtime_error(why);}
void Call(std::initializer_list<const char*> words){struct Args{std::vector<const char*>V;int ArgC(){return V.size();}const char*ArgV(int i){return V.at(i);}}data;data.V=words;auto*args=&data;int argc=args->ArgC();const char*cmd1=args->ArgV(1);
'''+command+r'''
}
int main(){try{ResolverTests();ENGINE_CASES
 // Native network voice channels are reattached to the corresponding speaker entity.
 std::vector<unsigned char> fakeVoiceChannels(g_Tf2VoiceChannelCount*g_Tf2VoiceChannelStride,0);
 auto voiceBase=reinterpret_cast<std::uintptr_t>(fakeVoiceChannels.data());
 int speakerA=2,speakerB=3,speakerC=4,unused=-1;
 memcpy(fakeVoiceChannels.data(),&speakerA,sizeof(speakerA));
 memcpy(fakeVoiceChannels.data()+4*g_Tf2VoiceChannelStride,&speakerB,sizeof(speakerB));
 memcpy(fakeVoiceChannels.data()+g_Tf2VoiceChannelStride,&speakerC,sizeof(speakerC));
 memcpy(fakeVoiceChannels.data()+2*g_Tf2VoiceChannelStride,&unused,sizeof(unused));
 g_Tf2RecorderSoundPositionEnabled.store(true);
 g_Tf2RecorderSoundPositionPlayer.store(1);
 Tf2StartSoundPrefix microphone{};microphone.Source=1;microphone.Channel=g_Tf2ChanVoiceBase;
 microphone.SoundLevel=60;microphone.UpdatePositions=false;microphone.Volume=.7f;microphone.Pitch=100;
 Check(Tf2RecorderSoundPositionSpecialChannels(&microphone,voiceBase),"network microphone channel is intercepted");
 Check(microphone.Source==speakerA&&microphone.SoundLevel==g_Tf2SoundLevelTalking&&microphone.UpdatePositions,
       "microphone audio uses the actual speaking player's entity and native talking attenuation");
 Check(fakeVoiceChannels[g_Tf2VoiceChannelProximityOffset]==1,
       "voice-channel proximity state is synchronized for native channel cleanup");
 Tf2StartSoundPrefix fourthChannel{};fourthChannel.Source=1;fourthChannel.Channel=g_Tf2ChanVoiceBase+4;
 Check(Tf2RecorderSoundPositionSpecialChannels(&fourthChannel,voiceBase)&&fourthChannel.Source==speakerB,
       "last native voice channel maps to its fifth speaker slot");
 Tf2StartSoundPrefix alreadyProximity{};alreadyProximity.Source=speakerC;
 alreadyProximity.Channel=g_Tf2ChanVoiceBase+1;
 Check(Tf2RecorderSoundPositionSpecialChannels(&alreadyProximity,voiceBase)&&alreadyProximity.Source==speakerC,
       "already speaker-relative voice remains on the same speaker");
 Tf2StartSoundPrefix unusedChannel{};unusedChannel.Source=1;
 unusedChannel.Channel=g_Tf2ChanVoiceBase+2;unusedChannel.SoundLevel=60;
 Check(!Tf2RecorderSoundPositionSpecialChannels(&unusedChannel,voiceBase)&&
       unusedChannel.Source==1&&unusedChannel.SoundLevel==60,
       "inactive voice channel slots are left unchanged");
 Tf2StartSoundPrefix unrelatedChannel{};unrelatedChannel.Source=1;unrelatedChannel.Channel=13;
 Check(!Tf2RecorderSoundPositionSpecialChannels(&unrelatedChannel,voiceBase)&&unrelatedChannel.Source==1,
       "ordinary game sound channels are not treated as microphone voice");
 Tf2StartSoundPrefix announcer{};announcer.Source=1;announcer.Channel=g_Tf2ChanVoice2;
 announcer.SoundLevel=g_Tf2SoundLevelTalking;announcer.UpdatePositions=true;
 announcer.Origin[0]=10;announcer.Origin[1]=20;announcer.Origin[2]=30;
 announcer.Volume=.65f;announcer.Pitch=112;
 Check(Tf2RecorderSoundPositionSpecialChannels(&announcer,voiceBase),"announcer voice channel is intercepted");
 Check(announcer.Source==0&&announcer.SoundLevel==g_Tf2SoundLevelNone&&!announcer.UpdatePositions&&
       announcer.Origin[0]==0&&announcer.Origin[1]==0&&announcer.Origin[2]==0&&
       announcer.Volume==.65f&&announcer.Pitch==112,
       "announcer dialogue remains global without changing its volume or pitch");
 engine.Playing=false;
 Tf2StartSoundPrefix liveVoice{};liveVoice.Source=1;liveVoice.Channel=g_Tf2ChanVoiceBase;
 Check(!Tf2RecorderSoundPositionSpecialChannels(&liveVoice,voiceBase)&&liveVoice.Source==1,
       "live gameplay voice is never rewritten");
 engine.Playing=true;engine.Hltv=true;
 Tf2StartSoundPrefix stvVoice{};stvVoice.Source=1;stvVoice.Channel=g_Tf2ChanVoiceBase;
 Check(!Tf2RecorderSoundPositionSpecialChannels(&stvVoice,voiceBase)&&stvVoice.Source==1,
       "STV voice is never rewritten");
 engine.Hltv=false;
 g_Tf2RecorderSoundPositionEnabled.store(false);
 g_Tf2RecorderSoundPositionPlayer.store(0);
 table[16]=(void*)Volume;table[17]=(void*)Query;
 Check(!MirvFix_GetRecorderSoundMute(),"default off");
 Check(MirvFix_ArmRecorderSoundMute(true),"saved preference prepares the verified hook before activation");Check(!MirvFix_GetRecorderSoundMute()&&Emit(1)==0&&Emit(3)==0,"armed preference suppresses first POV recorder/owned-weapon onsets before per-frame activation");Check(Emit(1,8)==77&&Emit(-1,6,0,true)==77&&Emit(1,2,32)==77,"arming preserves microphone voice, ambient and stop requests");engine.Hltv=true;Check(Emit(1)==77,"armed preference never mutes STV");engine.Hltv=false;engine.Playing=false;Check(Emit(1)==77,"armed preference never mutes live play");engine.Playing=true;MirvFix_ArmRecorderSoundMute(false);Check(Emit(1)==77,"disarming immediately restores starts");starts=0;

 MirvFix_RecorderSoundUpdate();Check(queries==0,"disabled has no queries");
 engine.Hltv=true;Check(!MirvFix_SetRecorderSoundMute(true),"STV rejected");engine.Hltv=false;
 engine.Playing=false;Check(!MirvFix_SetRecorderSoundMute(true),"live play rejected");engine.Playing=true;
 g_SourceSdkVer=0;Check(!MirvFix_SetRecorderSoundMute(true),"other games rejected");g_SourceSdkVer=SourceSdkVer_TF2;
 toolsAvailable=false;Check(!MirvFix_SetRecorderSoundMute(true),"missing tools rejected");toolsAvailable=true;
 interfaceAvailable=false;Check(!MirvFix_SetRecorderSoundMute(true),"missing native sound interface rejected");interfaceAvailable=true;
 hookAvailable=false;Check(!MirvFix_SetRecorderSoundMute(true),"no leaky fallback when pre-playback hook is unavailable");hookAvailable=true;
 sounds={Make(10,1),Make(11,-1),Make(12,3),Make(13,4),Make(14,2),Make(15,0),Make(16,-2)};
 sounds.push_back(Make(17,1));sounds.back().Channel=8;
 sounds.push_back(Make(18,1));sounds.back().Channel=2;
 sounds.push_back(Make(19,1));sounds.back().Channel=7;
 sounds.push_back(Make(20,-1));sounds.back().Channel=6;
 Call({"mirv_fix","recorderSounds","0"});
 Check(MirvFix_GetRecorderSoundMute()&&g_Tf2MutedSounds.size()==6,"command enables recorder and owned emitters");
 for(int i=0;i<7;++i)Check(sounds[i].Volume==(i<4?0:.8f),"other player, world and UI untouched");
 Check(sounds[7].Volume==.8f&&sounds[8].Volume==0&&sounds[9].Volume==0&&sounds[10].Volume==.8f,"microphone and anonymous ambient audio retained; character speech muted");
 Check(Emit(1)==0&&Emit(-1)==0&&Emit(3)==0&&Emit(4)==0&&starts==0,"recorder speech, local sounds, weapons and viewmodels never reach native playback");
 for(int pitch=1;pitch<=255;++pitch)Check(Emit(1,2,0,false,pitch)==0,"recorder starts are blocked regardless of pitch bits");
 for(int flags:{1,2,8,16,64,128,256,512,1024})Check(Emit(1,2,flags)==0,"non-stop sound flags cannot bypass recorder mute");
 for(int pitch:{1,64,100,128,255})Check(Emit(1,2,4,false,pitch)==77&&Emit(1,2,32,false,pitch)==77,"stop requests reach native playback regardless of pitch");

 Check(Emit(2)==77&&Emit(0)==77&&Emit(-2)==77&&Emit(-1,6,0,true)==77&&Emit(1,8)==77&&Emit(1,2,4)==77&&Emit(1,2,32)==77,"other emitters, anonymous ambient, microphone voice and sound stops pass through");
 soundThread=2;Check(Emit(3)==0&&Emit(0)==77,"worker uses immutable weapon ownership snapshot");soundThread=1;
 Entity newWeapon{5,&player};entities.push_back(&newWeapon);Check(Emit(5)==0,"new weapon is filtered before the next frame publishes ownership");entities.pop_back();
 engine.Hltv=true;Check(Emit(1)==77,"STV sound starts bypass cached recorder state");engine.Hltv=false;
 int firstWrites=writes;MirvFix_RecorderSoundUpdate();
 Check(writes==firstWrites&&g_Tf2RecorderSoundList.Size==11,"repeated query does not append stale snapshots or rewrite zero volumes");
 Call({"mirv_fix","recorderSounds","nan"});Check(MirvFix_GetRecorderSoundMute(),"invalid command preserves state");
 sounds[0].Volume=.6f;MirvFix_RecorderSoundUpdate();Check(sounds[0].Volume==0,"engine volume update re-muted");
 // Changing weapon ownership restores its live sound and any child emitters.
 weapon.Owner=&other;MirvFix_RecorderSoundUpdate();Check(sounds[2].Volume==.8f&&sounds[3].Volume==.8f,"ownership change restores survivors");weapon.Owner=&player;
 engine.Loading=true;engine.Playing=false;int before=queries;MirvFix_RecorderSoundUpdate();
 Check(MirvFix_GetRecorderSoundMute()&&queries==before,"backward reload suspends queries");engine.Loading=false;engine.Playing=true;
 Call({"mirv_fix","recorderSounds","1"});
 Check(!MirvFix_GetRecorderSoundMute()&&sounds[0].Volume==.6f&&sounds[1].Volume==.8f,"disable restores latest native volume");
 Check(Emit(1)==77,"disabled hook forwards sounds immediately");
 Check(!g_Tf2RecorderSoundList.Memory&&alloc.Frees>0,"engine allocation released");
 Check(MirvFix_SetRecorderSoundMute(true),"re-enable");
 sounds[0].Filename=(void*)999;sounds[0].Source=2;sounds[0].Volume=.3f;
 sounds.erase(sounds.begin()+1);MirvFix_RecorderSoundUpdate();
 Check(sounds[0].Volume==.3f&&!g_Tf2MutedSounds.count(10)&&!g_Tf2MutedSounds.count(11),"finished sounds and reused GUID identity do not receive stale restore volumes");
 // A later, nonzero external volume edit must survive an explicit disable.
 sounds[1].Volume=.4f;MirvFix_SetRecorderSoundMute(false);Check(sounds[1].Volume==.4f,"disable respects an external volume edit");
 g_SourceSdkVer=SourceSdkVer_TF2Classified;Check(MirvFix_SetRecorderSoundMute(true),"TF2C uses the same versioned interface");
 engine.Hltv=true;MirvFix_RecorderSoundUpdate();Check(!MirvFix_GetRecorderSoundMute(),"STV transition disables mute");engine.Hltv=false;
 Check(MirvFix_SetRecorderSoundMute(true),"enable before playback end");engine.Playing=false;MirvFix_RecorderSoundUpdate();
 Check(!MirvFix_GetRecorderSoundMute()&&g_Tf2MutedSounds.empty(),"playback end restores and clears state");
 engine.Playing=true;badQuery=true;Check(!MirvFix_SetRecorderSoundMute(true)&&!MirvFix_GetRecorderSoundMute(),"failed query cannot report an enabled mute");
 // Focused DEMO-005 trace: compare native per-sound origin with the known POV player's world origin.
 badQuery=false;MirvFix_SetRecorderSoundMute(false);MirvFix_ArmRecorderSoundMute(false);
 const int traceStarts=starts,traceWrites=writes;
 Check(MirvFix_SetRecorderSoundTrace(true),"trace starts on TF2 POV playback and resolves the recorded player");
 Check(!MirvFix_GetRecorderSoundMute()&&writes==traceWrites,"trace does not enable recorder mute or adjust volume");
 Check(Emit(1)==77&&Emit(3)==77&&Emit(1,6,0,true)==77&&Emit(2)==77&&Emit(-1)==77&&Emit(-1,6,0,true)==77&&Emit(0)==77,
       "trace leaves dynamic, static, child, other-player, sentinel, ambient and world starts unchanged");
 Check(starts==traceStarts+7,"all local, static-local, child, other-player, sentinel, ambient and world starts reach native playback");
 Check(g_Tf2RecorderSoundTraceCount.load()==2,"trace captures dynamic and static sounds from the POV player");
 const auto &record=g_Tf2RecorderSoundTraceRecords[0];
 Check(record.Source==1&&record.Player==1&&record.DemoTick==demoInfo.Tick,
       "trace records the POV player index and current demo tick");
 Check(g_Tf2RecorderSoundTraceRecords[1].Source==1&&g_Tf2RecorderSoundTraceRecords[1].StaticSound,
       "trace retains the static-channel flag for the second player sound");
 Check(record.SoundOrigin[0]==7&&record.SoundOrigin[1]==8&&record.SoundOrigin[2]==9,
       "trace preserves the sound's native explicit origin");
 Check(record.PlayerOrigin[0]==10&&record.PlayerOrigin[1]==20&&record.PlayerOrigin[2]==30,
       "trace samples the POV player's current world origin separately");
 Check(record.UpdatePositions&&record.Sfx==0x100,"trace retains SFX identity and position-update flag");
 Check(MirvFix_SetRecorderSoundTrace(false),"trace can stop without clearing samples");
 const auto stoppedCount=g_Tf2RecorderSoundTraceCount.load();
 Check(Emit(1)==77&&g_Tf2RecorderSoundTraceCount.load()==stoppedCount,"stopped trace captures nothing");
 std::string tracePath;
 Check(Tf2RecorderSoundTraceDump(tracePath),"trace exports CSV");
 std::ifstream traceFile(tracePath);std::string header;std::getline(traceFile,header);
 Check(header.find("sound_origin_x")!=std::string::npos&&header.find("player_origin_x")!=std::string::npos,
       "CSV contains both positions for direct comparison");
 traceFile.close();std::remove(tracePath.c_str());
 Check(MirvFix_SetRecorderSoundTrace(true),"trace can restart");
 for(size_t i=0;i<g_Tf2RecorderSoundTraceCapacity+8;++i)
  Check(Emit(1)==77,"trace does not alter playback at buffer capacity");
 Check(g_Tf2RecorderSoundTraceCount.load()==g_Tf2RecorderSoundTraceCapacity&&
       g_Tf2RecorderSoundTraceDropped.load()>=8,"trace buffer is bounded and counts dropped samples");
 Check(Tf2RecorderSoundTraceDump(tracePath),"bounded capture exports");
 std::remove(tracePath.c_str());
 Check(!MirvFix_GetRecorderSoundMute()&&writes==traceWrites,"diagnostic capture does not alter mute state or volume");
 // Keep the original entity source and all native start parameters. Tool
 // Framework's sound path then asks the real player entity for spatialization.
 toolFrameworkAvailable=false;
 Check(!MirvFix_SetRecorderSoundPosition(true),"missing Tool Framework interface rejects positioning");
 toolFrameworkAvailable=true;
 Check(MirvFix_SetRecorderSoundPosition(true),"native entity spatialization starts on TF2/TF2C POV playback");
 g_Tf2RecorderVoiceChannels.store(voiceBase,std::memory_order_release);
 Check(g_Tf2RecorderSoundPositionPlayer.load()==1,"position mode tracks the exact POV player entity index");
 const size_t voiceStartCount=nativeStartSources.size();
 Check(Emit(1,g_Tf2ChanVoiceBase)==77&&nativeStartSources.size()==voiceStartCount+1&&
       nativeStartSources.back()==speakerA,
       "the installed S_StartSound hook forwards POV microphone playback from its actual speaker");
 int voiceSource=0;memcpy(&voiceSource,lastStartParams+8,sizeof(voiceSource));
 int appliedVoiceLevel=0;memcpy(&appliedVoiceLevel,lastStartParams+56,sizeof(appliedVoiceLevel));
 bool appliedVoiceUpdate=false;memcpy(&appliedVoiceUpdate,lastStartParams+48,sizeof(appliedVoiceUpdate));
 Check(voiceSource==speakerA&&appliedVoiceLevel==g_Tf2SoundLevelTalking&&appliedVoiceUpdate,
       "native microphone StartSound parameters use speaker entity and talking attenuation");
 Check(fakeVoiceChannels[g_Tf2VoiceChannelProximityOffset]==1,
       "the native voice channel is marked proximity for matching cleanup");
 Check(Emit(1,g_Tf2ChanVoice2)==77&&nativeStartSources.back()==0,
       "the installed S_StartSound hook emits announcer dialogue from the global world source");
 int announcerSource=0;memcpy(&announcerSource,lastStartParams+8,sizeof(announcerSource));
 int appliedAnnouncerLevel=-1;memcpy(&appliedAnnouncerLevel,lastStartParams+56,sizeof(appliedAnnouncerLevel));
 Check(announcerSource==0&&appliedAnnouncerLevel==g_Tf2SoundLevelNone,
       "announcer StartSound parameters are non-attenuated world voiceovers");
 Check(Tf2RecorderToolFrameworkInToolMode(&toolFramework,nullptr),
       "Tool Framework reports tool mode while POV player spatialization is enabled");
 Check(g_Tf2RecorderSoundPositioned.load()==1,"spatialization override query is counted");
 Check(Emit(1)==77,"POV-player sound reaches native playback");
 float appliedOrigin[3]{};memcpy(appliedOrigin,lastStartParams+(sizeof(void*)==8?24:20),sizeof(appliedOrigin));
 bool appliedUpdatePositions=false;memcpy(&appliedUpdatePositions,lastStartParams+(sizeof(void*)==8?48:44),sizeof(appliedUpdatePositions));
 int appliedSource=0;memcpy(&appliedSource,lastStartParams+8,sizeof(appliedSource));
 Check(appliedSource==1&&appliedOrigin[0]==7&&appliedOrigin[1]==8&&appliedOrigin[2]==9&&appliedUpdatePositions,
       "player sound source, explicit origin and update flag remain native");
 // The player's live origin is sampled for diagnostics, but HLAE does not
 // substitute it for the sound origin. Engine GetSoundSpatialization owns it.
 player.Origin={40,50,60};
 Check(Tf2RecorderSoundTraceUpdate(),"player entity position snapshot refreshes during playback");
 auto updatedSnapshot=std::atomic_load(&g_Tf2RecorderSoundTraceSnapshot);
 Check(updatedSnapshot&&updatedSnapshot->PlayerOrigin[0]==40&&updatedSnapshot->PlayerOrigin[1]==50&&
       updatedSnapshot->PlayerOrigin[2]==60,"diagnostic snapshot tracks the moving player independently");
 Check(Emit(1)==77,"subsequent player sound reaches native playback");
 memcpy(appliedOrigin,lastStartParams+(sizeof(void*)==8?24:20),sizeof(appliedOrigin));
 Check(appliedOrigin[0]==7&&appliedOrigin[1]==8&&appliedOrigin[2]==9,
       "native sound origin is not replaced with the player's entity origin");
 Check(Tf2RecorderToolFrameworkInToolMode(&toolFramework,nullptr)&&
       g_Tf2RecorderSoundPositioned.load()==2,"native sound spatialization remains enabled on later frames");
 // Static-channel sounds retain their own sound parameters as well.
 Check(Emit(1,6,0,true)==77,"static-channel POV-player sound reaches native playback");
 memcpy(appliedOrigin,lastStartParams+(sizeof(void*)==8?24:20),sizeof(appliedOrigin));
 memcpy(&appliedUpdatePositions,lastStartParams+(sizeof(void*)==8?48:44),sizeof(appliedUpdatePositions));
 memcpy(&appliedSource,lastStartParams+8,sizeof(appliedSource));
 Check(appliedSource==1&&appliedOrigin[0]==7&&appliedOrigin[1]==8&&appliedOrigin[2]==9&&appliedUpdatePositions,
       "static-channel POV sound keeps its original entity and update behavior");
 Check(Emit(3)==77,"POV-owned weapon sound remains native");
 memcpy(appliedOrigin,lastStartParams+(sizeof(void*)==8?24:20),sizeof(appliedOrigin));
 memcpy(&appliedUpdatePositions,lastStartParams+(sizeof(void*)==8?48:44),sizeof(appliedUpdatePositions));
 memcpy(&appliedSource,lastStartParams+8,sizeof(appliedSource));
 Check(appliedSource==3&&appliedOrigin[0]==7&&appliedOrigin[1]==8&&appliedOrigin[2]==9&&appliedUpdatePositions,
       "weapon sound source and position are not modified");
 Check(Emit(4)==77,"POV-owned viewmodel sound remains native");
 memcpy(&appliedSource,lastStartParams+8,sizeof(appliedSource));
 Check(appliedSource==4,"viewmodel sound source remains unchanged");
 Check(Emit(2)==77,"another player's sound still reaches native engine");
 memcpy(&appliedSource,lastStartParams+8,sizeof(appliedSource));
 Check(appliedSource==2,"other player's source remains unchanged");
 Check(Emit(1,2,4)==77&&Emit(1,2,32)==77,"native stop/change requests reach playback");
 Check(nativeStartSources[nativeStartSources.size()-2]==1&&nativeStartSources.back()==1,
       "stop/change requests keep the original POV player identity");
 const size_t beforeApiStop=nativeStartSources.size();
 StopSoundThroughEngine(1,2);
 Check(apiStopSources.size()==1&&nativeStartSources.size()==beforeApiStop+1&&nativeStartSources.back()==1,
       "IEngineSound StopSound clears the native player source without mirrored synthetic requests");
 Check(MirvFix_SetRecorderSoundPosition(false),"native position override can be disabled");
 Check(!Tf2RecorderToolFrameworkInToolMode(&toolFramework,nullptr),
       "disabled position override restores the engine's original Tool Framework state");
 Check(g_Tf2RecorderSoundPositionPlayer.load()==0,"disabling clears the tracked POV entity");
 Check(Emit(1)==77,"disabled position override preserves native player start behavior");
 memcpy(appliedOrigin,lastStartParams+(sizeof(void*)==8?24:20),sizeof(appliedOrigin));
 memcpy(&appliedUpdatePositions,lastStartParams+(sizeof(void*)==8?48:44),sizeof(appliedUpdatePositions));
 memcpy(&appliedSource,lastStartParams+8,sizeof(appliedSource));
 Check(appliedSource==1&&appliedOrigin[0]==7&&appliedOrigin[1]==8&&appliedOrigin[2]==9&&appliedUpdatePositions,
       "disabled mode also leaves original player parameters unchanged");
 nativeToolMode=true;Check(Tf2RecorderToolFrameworkInToolMode(&toolFramework,nullptr),
       "the native Tool Framework result is preserved when its mode is already enabled");
 nativeToolMode=false;
 const size_t beforeDisabledStops=nativeStartSources.size();
 Check(Emit(1,2,4)==77,"disabled stop request still reaches native playback");
 Check(nativeStartSources.size()==beforeDisabledStops+1&&nativeStartSources[beforeDisabledStops]==1,
       "disabled stop request uses only its original source identity");
 Call({"mirv_fix","recorderSounds","0"});
 Check(AfxHookSource::CameraOverlay::GetRecorderSoundMode()==AfxHookSource::CameraOverlay::RecorderSoundMode::Muted&&
       !MirvFix_GetRecorderSoundPosition()&&MirvFix_GetRecorderSoundMute(),
       "legacy mute command selects Muted mode");
 Call({"mirv_fix","recorderSounds","position","0"});
 Check(AfxHookSource::CameraOverlay::GetRecorderSoundMode()==AfxHookSource::CameraOverlay::RecorderSoundMode::Muted&&
       !MirvFix_GetRecorderSoundPosition()&&MirvFix_GetRecorderSoundMute(),
       "legacy position-off command does not cancel Muted mode");
 Call({"mirv_fix","recorderSounds","position","1"});
 Check(AfxHookSource::CameraOverlay::GetRecorderSoundMode()==AfxHookSource::CameraOverlay::RecorderSoundMode::WorldSpace&&
       MirvFix_GetRecorderSoundPosition()&&!MirvFix_GetRecorderSoundMute(),
       "legacy position-on command selects World-space and disables mute");
 Call({"mirv_fix","recorderSounds","1"});
 Check(AfxHookSource::CameraOverlay::GetRecorderSoundMode()==AfxHookSource::CameraOverlay::RecorderSoundMode::WorldSpace&&
       MirvFix_GetRecorderSoundPosition()&&!MirvFix_GetRecorderSoundMute(),
       "legacy mute-off command does not cancel World-space mode");
 Call({"mirv_fix","recorderSounds","mode","muted"});
 Check(AfxHookSource::CameraOverlay::GetRecorderSoundMode()==AfxHookSource::CameraOverlay::RecorderSoundMode::Muted&&
       !MirvFix_GetRecorderSoundPosition()&&MirvFix_GetRecorderSoundMute(),
       "Muted selection disables positioning before enabling the recorder mute");
 Call({"mirv_fix","recorderSounds","mode","default"});
 Check(AfxHookSource::CameraOverlay::GetRecorderSoundMode()==AfxHookSource::CameraOverlay::RecorderSoundMode::Default&&
       !MirvFix_GetRecorderSoundPosition()&&!MirvFix_GetRecorderSoundMute(),
       "Default selection disables both POV audio behaviors");
 puts("Recorder sound mute, POV trace, position override and exclusive mode tests passed");return 0;
}catch(const std::exception&e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
'''
with tempfile.TemporaryDirectory(prefix='hlae-recorder-sound-') as temp:
    out = args.build_dir or Path(temp)
    out.mkdir(parents=True, exist_ok=True)
    source = out / 'recorder_sound.cpp'
    engine_cases = []
    engine_inputs = []
    if args.engine_dir:
        engine_inputs.extend([
            (64, args.engine_dir / 'bin/x64/engine.dll'),
            (32, args.engine_dir / 'bin/engine.dll'),
        ])
    for engine_file in args.engine_dll:
        raw = engine_file.read_bytes()
        pe = struct.unpack_from('<I', raw, 60)[0]
        machine = struct.unpack_from('<H', raw, pe + 4)[0]
        if machine == 0x8664:
            arch = 64
        elif machine == 0x14c:
            arch = 32
        else:
            raise ValueError(f'Unsupported engine PE machine 0x{machine:04x}: {engine_file}')
        engine_inputs.append((arch, engine_file))

    for index, (arch, engine_file) in enumerate(engine_inputs):
        raw = engine_file.read_bytes()
        pe = struct.unpack_from('<I', raw, 60)[0]
        machine = struct.unpack_from('<H', raw, pe + 4)[0]
        assert machine == (0x8664 if arch == 64 else 0x14c), f'Engine architecture mismatch: {engine_file}'
        count = struct.unpack_from('<H', raw, pe + 6)[0]
        opt = struct.unpack_from('<H', raw, pe + 20)[0]
        base = struct.unpack_from('<Q' if arch == 64 else '<I', raw, pe + (48 if arch == 64 else 52))[0]
        image = bytearray(struct.unpack_from('<I', raw, pe + 80)[0])
        for i in range(count):
            header = pe + 24 + opt + i * 40
            virtual_size, rva, size, offset = struct.unpack_from('<IIII', raw, header + 8)
            image[rva:rva + size] = raw[offset:offset + size]
        voice_channels = []
        for offset in range(len(image) - 41):
            code = image[offset:offset + 42]
            if (code[:5] == bytes.fromhex('33 D2 48 8D 05') and
                code[9:12] == bytes.fromhex('4C 8D 05') and
                code[16:19] == bytes.fromhex('39 08 74') and
                code[20:32] == bytes.fromhex('FF C2 48 05 C0 AC 00 00 49 3B C0 7C') and
                code[33:42] == bytes.fromhex('B8 FF FF FF FF C3 8B C2 C3')):
                start_rva = offset + 9 + struct.unpack_from('<i', image, offset + 5)[0]
                end_rva = offset + 16 + struct.unpack_from('<i', image, offset + 12)[0]
                if 0 <= start_rva < end_rva <= len(image) and end_rva - start_rva == 5 * 0xACC0:
                    voice_channels.append((start_rva, end_rva))
        assert len(voice_channels) == 1, f'Unique verified five-channel voice array in {engine_file}'
        name = base + image.index(b'IEngineSoundClient003\\0')
        factories = []
        if arch == 64:
            for i in range(len(image) - 14):
                if image[i:i+3] == bytes([0x4c, 0x8d, 0x05]) and image[i+7:i+10] == bytes([0x48, 0x8d, 0x15]):
                    if base+i+7+struct.unpack_from('<i',image,i+3)[0] == name:
                        factories.append(base+i+14+struct.unpack_from('<i',image,i+10)[0])
        else:
            pattern = bytes([0x68]) + struct.pack('<I', name) + bytes([0x68])
            at = image.find(pattern)
            if at >= 0:
                factories.append(struct.unpack_from('<I',image,at+6)[0])
        assert len(factories) == 1, f'Unambiguous versioned sound-interface registration: {engine_file}'
        at = factories[0]-base
        if arch == 64:
            assert image[at:at+3] == bytes([0x48,0x8d,0x05]) and image[at+7] == 0xc3
            obj = factories[0]+7+struct.unpack_from('<i',image,at+3)[0]
        else:
            assert image[at] == 0xb8 and image[at+5] == 0xc3
            obj = struct.unpack_from('<I',image,at+1)[0]
        fmt = '<Q' if arch == 64 else '<I'
        vtable = struct.unpack_from(fmt,image,obj-base)[0]
        ambient = struct.unpack_from(fmt,image,vtable-base+11*(arch//8))[0]
        image_file = out/f'engine{arch}_{index}.image'
        image_file.write_bytes(image)
        engine_cases.append(f'RunEngineCase({json.dumps(str(image_file))}, {base}ull, {ambient}ull, {str(arch==64).lower()});')
    preference_header = (root / 'AfxHookSource/CameraOverlay.h').read_text()
    mode_enum = preference_header[preference_header.index('enum class RecorderSoundMode'):].split(';', 1)[0] + ';'
    preference_enum = preference_header[preference_header.index('enum class DemoFixPreference'):].split(';', 1)[0] + ';'
    preamble = preamble.replace('RECORDER_SOUND_MODE_ENUM', 'namespace AfxHookSource{namespace CameraOverlay{' + mode_enum + '}}')
    preamble = preamble.replace('DEMO_FIX_PREFERENCE_ENUM', 'namespace AfxHookSource{namespace CameraOverlay{' + preference_enum + '}}')
    source.write_text(preamble + code + resolver_test + test.replace('ENGINE_CASES', ''.join(engine_cases)))
    subprocess.run(['g++', '-std=c++17', '-pthread', '-g', '-I', str(root), '-fsanitize=address,undefined', '-fno-omit-frame-pointer', str(source), '-o', str(out/'recorder_sound')], check=True)
    subprocess.run([str(out/'recorder_sound')], check=True)
