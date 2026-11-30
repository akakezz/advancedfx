#include "stdafx.h"

// Hint: for now commands are registered upon the first client.dll CreateInterface() call

#include <shared/StringTools.h>

#include <SourceInterfaces.h>
#include <l4d2/sdk_src/public/tier0/memalloc.h>
extern SOURCESDK::CreateInterfaceFn g_AppSystemFactory;

#include "RenderView.h"
#include "MirvTime.h"
#include "../shared/CinematicTimescale.h"

#include "WrpVEngineClient.h"
#include "WrpConsole.h"
#include <css/sdk_src/public/tier1/convar.h>

#ifndef _WIN64
#include "csgo_CHudDeathNotice.h"
#include "csgo_SndMixTimeScalePatch.h"
#endif //#ifndef _WIN64

#include "AfxStreams.h"
#include "CameraOverlay.h"
#include "MaterialSystemHooks.h"
#include "MirvCam.h"
#include "CampathDrawer.h"
#include "Gui.h"
#include "addresses.h"
#include <shared/hooks/gameOverlayRenderer.h>

#ifndef _WIN64
#include "csgo_S_StartSound.h"
#endif //#ifndef _WIN64

#include "../shared/CommandSystem.h"
#include "EntityIndexDrawer.h"
#include "aiming.h"
#include "d3d9Hooks.h"
#include "tf2/ClientToolsTf2.h"
#include <cerrno>
#include <climits>
#include <cstdarg>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <locale>
#include <shared/DemoTimeline.h>
#include <shared/PlayerRepair.h>
#include <stdexcept>
extern CommandSystem g_CommandSystem;
#include <shared/binutils.h>

#ifndef _WIN64
#include "csgo/ClientToolsCSgo.h"
#include "csgo_CBasePlayer.h"
#include "csgo_CCSGameMovement.h"
#include "csgo_vphysics.h"
#include "csgo_c_baseentity.h"
#include "csgo_c_baseanimatingoverlay.h"
#endif //#ifndef _WIN64

#include "../shared/FovScaling.h"

#ifndef _WIN64
//#include "csgo_CDemoFile.h"
#include "csgo_Stdshader_dx9_Hooks.h"
#include "csgo_models_replace.h"
//#include <csgo/sdk_src/public/tier0/memalloc.h>
#endif //#ifndef _WIN64

#include <shared/MirvCampath.h>
#include <shared/AfxDetours.h>
#include "../shared/MirvSkip.h"

#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <cctype>
#include <sstream>
#include <iomanip>
#include <vector>
#include <string>
#include <algorithm>
#include <cmath>
#include <set>
#include <atomic>
#include <memory>
#include <cstddef>

extern WrpVEngineClient * g_VEngineClient;

HMODULE g_H_EngineDll = 0;

namespace {
enum class OwnedReason : unsigned char {None,Definition,Renderer,Material,Initializer,Sheet,Buffer,Before,NotDrawn,After,Shape,LiveOwner,LiveLayout,Constant,DrawGuard,Count};
        static constexpr const char *ownedReasonNames[]={"none","definition/layout","renderer family","material/branch","initializer",
            "sheet lookup","owned buffer","pre-draw mismatch","native not submitted","post-draw mismatch","shape changed",
            "live owner/sheet","live capacity/stride","constant mismatch","native draw guard"};
        static_assert(sizeof(ownedReasonNames)/sizeof(*ownedReasonNames)==static_cast<unsigned>(OwnedReason::Count),"owned reason labels");
}

#ifdef _WIN64
namespace {bool SceneParticleMaterialIdentity(std::uint64_t material,std::string &name,std::uint64_t &format);}
#endif

advancedfx::NativeParticles::Frame Mirv_Tf2_CaptureNativeParticles(int tick, bool appearance)
{
    using namespace advancedfx::NativeParticles;
    Frame failure; failure.Tick=tick;
    failure.Status="Unsupported TF2 particle layout (exact x64 build required)";
#ifdef _WIN64
    if(g_SourceSdkVer!=SourceSdkVer_TF2) return failure;
    HMODULE client=GetModuleHandleA("client.dll");
    if(!client) return failure;
    const Address base=reinterpret_cast<std::uintptr_t>(client);
    auto read=[](Address a,void *out,std::size_t size) {
        SIZE_T n=0;
        return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(static_cast<std::uintptr_t>(a)),out,size,&n)&&n==size;
    };
    // Read the loaded PE headers without dereferencing arbitrary memory.
    IMAGE_DOS_HEADER dos{}; IMAGE_NT_HEADERS64 nt{};
    if(!read(base,&dos,sizeof(dos))||dos.e_magic!=IMAGE_DOS_SIGNATURE||
       dos.e_lfanew<=0||dos.e_lfanew>0x1000||
       !read(base+dos.e_lfanew,&nt,sizeof(nt))||nt.Signature!=IMAGE_NT_SIGNATURE||
       nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||
       nt.FileHeader.TimeDateStamp!=0x6ad26f17||nt.OptionalHeader.SizeOfImage!=0x133a000) return failure;
    // Independent machine-code anchors: manager getter, list insertion,
    // traversal, recursive count, and the sorting code's XYZ/stride loads.
    auto match=[&](Address rva,std::initializer_list<unsigned char> expected) {
        unsigned char data[32]{};
        return expected.size()<=sizeof(data)&&read(base+rva,data,expected.size())&&
            std::equal(expected.begin(),expected.end(),data);
    };
    if(!match(0x2d6e2d,{0x48,0x8d,0x05,0xec,0xe1,0xe1,0x00})||
       !match(0x2d422a,{0x48,0x8b,0x41,0x60,0x48,0x8b,0xda,0x48,0x89,0x82,0xb8,0x27,0x00,0x00})||
       !match(0x2d8b27,{0x49,0x8b,0x5f,0x60})||
       !match(0x2d8b9b,{0x48,0x8b,0x9b,0xb8,0x27,0x00,0x00})||
       !match(0x2d492a,{0x48,0x8b,0x99,0xb8,0x22,0x00,0x00,0x8b,0x79,0x38})||
       !match(0x9143a1,{0x4d,0x8b,0xba,0x10,0x23,0x00,0x00})||
       !match(0x914405,{0x49,0xf7,0xa2,0x10,0x25,0x00,0x00})) return failure;
    // Extra anchors corroborate the generic indexed attribute copy and the
    // definition/name indirection in the exact supplied client binary.
    if(appearance&&(!match(0x8e35ed,{0x4c,0x8d,0x91,0x10,0x23,0x00,0x00})||
       !match(0x8e3600,{0x49,0x8b,0x82,0x00,0x02,0x00,0x00,0x48,0x83,0xf8,0x04})||
       !match(0x8e1530,{0x48,0x8b,0x49,0x58,0x48,0x85,0xc9,0x74,0x0c})||
       !match(0x8e1539,{0x48,0x81,0xc1,0x40,0x02,0x00,0x00})||
       !match(0x8e2646,{0x8b,0x41,0x34,0x89,0x04,0x93})||
       !match(0x8e2b70,{0xf7,0xc2,0x55,0x80,0x06,0x00}))) {
        auto f=Capture(base,tick,read,false);
        f.Appearance=true;f.AppearanceRejected=1;
        f.Status+="; appearance layout guard failed";
        return f;
    }
    // Renderer metadata is supplementary; failure never discards particle attributes.
    // Separate exact anchors for recorded sprite contracts, including sheet
    // selector, its allocation size and animation constant. If these fail,
    // retain the original attribute capture without authorizing queued sprites.
    const bool spriteContract=appearance&&match(0x8f5b23,{0xe8,0x98,0x4f,0,0})&&
        match(0x914cc4,{0x48,0x8b,0x41,0x58,0x0f,0xb6,0xb0,0xf8,0x03,0,0})&&
        match(0x914d04,{0x0f,0x2f,0x83,0xc4,0x22,0,0})&&
        match(0x8fb1ba,{0x80,0x78,0x70,0})&&match(0x8fb236,{0x41,0x83,0xbc,0x96,0x88,0x02,0,0,1})&&
        match(0x8fb288,{0x48,0x6b,0xf0,0x44,0x49,0x03,0x74,0xd6,0x08})&&
        match(0x8e6597,{0xb8,0,0x04,0,0,0x0f,0x44,0xc1,0x8b,0xc8,0xb8,0x44,0,0,0})&&
        match(0xb00e30,{0,0,0x80,0x44});
    if(spriteContract)return Capture(base,tick,read,appearance,SceneParticleMaterialIdentity);
    return Capture(base,tick,read,appearance);
#else
    return failure;
#endif
}

// Read-only legacy emitter audit. The modern collection forest is separate
// from the legacy indexed list, even though both share CParticleMgr.
#ifdef _WIN64
// Native CParticleMgr material-name RB tree; do not insert during replay.
template<class Read>
static bool SceneLegacyMaterialNames(std::uint64_t base,Read read,std::map<std::uint64_t,std::string> &out)
{
    using A=std::uint64_t;
    using namespace advancedfx::LegacyParticles;
    auto get=[&](A a,auto &v){return a>=0x10000&&read(a,&v,sizeof(v));};
    const A manager=base+0x10f5020;
    unsigned char anchor[15]{};
    const unsigned char expected[]={0x48,0x89,0x44,0xe9,0x08,0x48,0x8b,0x44,0x24,0x38,0x48,0x89,0x44,0xe9,0x10};
    const unsigned char lookup[]={0x48,0x8b,0x54,0xda,0x10};
    unsigned char lookupActual[5]{};
    if(!read(base+0x2d6877,anchor,sizeof(anchor))||!std::equal(std::begin(expected),std::end(expected),anchor)||
       !read(base+0x2d66cc,lookupActual,sizeof(lookupActual))||!std::equal(lookupActual,lookupActual+sizeof(lookupActual),lookup))return false;
    A nodes=0;int capacity=0;std::uint16_t root=0xffff,count=0;
    if(!get(manager+0xf8,nodes)||!get(manager+0x100,capacity)||!get(manager+0x108,root)||!get(manager+0x10a,count)||
       capacity<0||capacity>65536||count>4096||count>capacity||
       (count&&(nodes<0x10000||nodes>(std::numeric_limits<A>::max)()-24*A(capacity))))return false;
    std::vector<std::pair<std::uint16_t,std::uint16_t>> pending;
    if(root!=0xffff)pending.push_back({root,0xffff});
    std::set<std::uint16_t> visited;
    std::map<A,std::string> result;
    while(!pending.empty()){
        const auto [i,parent]=pending.back();pending.pop_back();
        if(i>=capacity||visited.size()>=count||!visited.insert(i).second)return false;
        MaterialNameNode node;
        if(!ReadMaterialNameNode(nodes+24*A(i),read,node)||node.Parent!=parent)return false;
        if(node.Left!=0xffff)pending.push_back({node.Left,i});if(node.Right!=0xffff)pending.push_back({node.Right,i});
        if(!node.Name||!node.Subtexture)continue;
        std::string text;
        if(ReadPrintableName(node.Name,260,read,text))result.emplace(node.Subtexture,std::move(text));
    }
    A nodesNow=0;int capacityNow=0;std::uint16_t rootNow=0xffff,countNow=0;
    if(visited.size()!=count||!get(manager+0xf8,nodesNow)||nodesNow!=nodes||!get(manager+0x100,capacityNow)||capacityNow!=capacity||
       !get(manager+0x108,rootNow)||rootNow!=root||!get(manager+0x10a,countNow)||countNow!=count)return false;
    out=std::move(result);return true;
}
#endif
std::string Mirv_Tf2_InspectLegacyParticles(advancedfx::LegacyParticles::Frame *snapshot,bool allSimple)
{
#ifdef _WIN64
    using advancedfx::NativeParticles::Address;
    if(g_SourceSdkVer!=SourceSdkVer_TF2||!g_VEngineClient||!g_VEngineClient->IsPlayingDemo()||
       g_VEngineClient->IsSkippingDemo()||g_VEngineClient->IsDrawingLoadingImage()||
       MirvCampathPreview_IsSeeking())return "Legacy particle audit requires a loaded, non-seeking TF2 x64 demo.";
    const auto client=GetModuleHandleA("client.dll");
    if(!client)return "Legacy particle audit: client unavailable.";
    const Address base=reinterpret_cast<std::uintptr_t>(client);
    auto read=[](Address a,void *out,std::size_t n) {
        SIZE_T got=0;return a>=0x10000&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(static_cast<std::uintptr_t>(a)),out,n,&got)&&got==n;
    };
    auto get=[&](Address a,auto &v){return read(a,&v,sizeof(v));};
    auto match=[&](Address rva,std::initializer_list<unsigned char> expected) {
        unsigned char actual[32]{};
        return expected.size()<=sizeof(actual)&&read(base+rva,actual,expected.size())&&std::equal(expected.begin(),expected.end(),actual);
    };
    IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS64 nt{};
    if(!get(base,dos)||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<=0||dos.e_lfanew>0x1000||
       !get(base+dos.e_lfanew,nt)||nt.Signature!=IMAGE_NT_SIGNATURE||nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||
       nt.FileHeader.TimeDateStamp!=0x6ad26f17||nt.OptionalHeader.SizeOfImage!=0x133a000||
       !match(0x2d6e2d,{0x48,0x8d,0x05,0xec,0xe1,0xe1,0x00})||
       !match(0x2d42ee,{0x4c,0x89,0x82,0x98,0x00,0x00,0x00})||
       !match(0x2d42f8,{0x48,0x89,0x8a,0xa0,0x00,0x00,0x00})||
       !match(0x2d4347,{0x48,0x8b,0x46,0x38,0x8b,0xd5,0x48,0x03,0xd2,0x66,0x44,0x89,0x7c,0xd0,0x0a})||
       !match(0x2d4383,{0x66,0xff,0x46,0x4e,0x4c,0x89,0x2c,0xd0})||
       !match(0x2d65f0,{0x0f,0xb7,0x81,0x90,0x00,0x00,0x00})||
       !match(0x2dc02a,{0x48,0x89,0x5e,0x08})||
       !match(0x2dc075,{0x48,0x8d,0x05,0xc4,0x4f,0x88,0x00,0x48,0x89,0x06}))
        return "Legacy particle audit: unsupported client ABI.";
    Address spark=0,glow=0;
    if(snapshot&&(!match(0x2d4489,{0x49,0x8b,0x9e,0xb0,0x00,0x00,0x00})||
       !match(0x2d4517,{0x48,0x89,0x6f,0x10,0x66,0xff,0x86,0x90,0x00,0x00,0x00})||
       !match(0x1fa674,{0x48,0x89,0x05,0x35,0x7a,0xf2,0x00})||
       !match(0x1fa699,{0x48,0x89,0x05,0xe8,0x72,0xe7,0x00})||
       !match(0x2dcb10,{0x0f,0xb6,0x42,0x45,0xf3,0x0f,0x10,0x42,0x3c,0xf3,0x0f,0x5e,0x42,0x38})||
       !get(base+0x11220b0,spark)||!get(base+0x1071988,glow)))
        return "Legacy particle snapshot: material/particle ABI guard failed.";
    constexpr std::uint16_t invalid=0xffff;
    const Address manager=base+0x10f5020;
    std::uint32_t ready=0;
    Address vt=0,nodes=0;
    int capacity=0;
    std::uint16_t head=invalid,tail=invalid,count=0;
    if(!get(base+0x10f51a0,ready)||!(ready&1)||!get(manager,vt)||vt!=base+0xb607b8||
       !get(manager+0x38,nodes)||!get(manager+0x40,capacity)||!get(manager+0x48,head)||
       !get(manager+0x4a,tail)||!get(manager+0x4e,count)||capacity<0||capacity>65536||
       count>4096||count>capacity||(count&&nodes<0x10000))
        return "Legacy particle audit: invalid or unavailable manager list.";
    std::map<Address,std::string> materialNames;
    const bool named=snapshot&&allSimple&&SceneLegacyMaterialNames(base,read,materialNames);
    std::set<std::uint16_t> visited;
    std::set<Address> bindings;
    std::ostringstream out;
    struct SimpleBinding {Address Binding;unsigned Count,Kind;};
    std::vector<SimpleBinding> otherSimple;
    std::size_t simple=0,derived=0,unknown=0,active=0,simpleActive=0,unnamed=0;
    std::uint16_t previous=invalid,index=head;
    bool complete=true;
    while(index!=invalid) {
        if(index>=capacity||visited.size()>=count||!visited.insert(index).second){complete=false;break;}
        const Address node=nodes+16*Address(index);
        Address binding=0,sim=0,owner=0,simVt=0;
        std::uint16_t prev=invalid,next=invalid,storedIndex=invalid,particles=0;
        if(!get(node,binding)||!get(node+8,prev)||!get(node+10,next)||prev!=previous||
           binding<0x10000||!bindings.insert(binding).second||!get(binding+0x94,storedIndex)||storedIndex!=index||
           !get(binding+0xa0,owner)||owner!=manager||!get(binding+0x98,sim)||!get(binding+0x90,particles)||
           !get(sim,simVt)){complete=false;break;}
        active+=particles;
        unsigned kind=0;
        if(binding==sim+0x10&&advancedfx::LegacyParticles::ResolveSimpleEmitterContract(base,simVt,get,kind)&&(!kind||allSimple)) {
            ++simple;derived+=kind!=0;simpleActive+=particles;
            Address namePtr=0;
            std::string name;
            const bool validName=get(sim+8,namePtr)&&advancedfx::LegacyParticles::ReadPrintableName(namePtr,128,read,name);
            if(!validName){++unnamed;name="[unavailable]";}
            if(snapshot&&!kind&&name=="C_EntityDissolve") {
                ++snapshot->Emitters;snapshot->Expected+=particles;
                if(!advancedfx::LegacyParticles::CaptureBinding(binding,particles,spark,glow,read,*snapshot,named?&materialNames:nullptr))
                    ++snapshot->Rejected;
            }
            else if(snapshot&&allSimple&&validName&&name.find("[sky]")==std::string::npos&&particles)otherSimple.push_back({binding,particles,kind});
            // Prioritize the dissolve emitter even if many other emitters exist.
            if(simple<=64||name=="C_EntityDissolve")out<<"  ["<<index<<"] "<<name<<"; active "<<particles<<"\n";
        } else {
            ++unknown; // Never assume a derived/unknown emitter has the simple ABI.
        }
        previous=index;index=next;
    }
    Address endNodes=0;std::uint16_t endHead=invalid,endTail=invalid,endCount=0;
    complete=complete&&visited.size()==count&&previous==tail&&
        get(manager+0x38,endNodes)&&endNodes==nodes&&get(manager+0x48,endHead)&&endHead==head&&
        get(manager+0x4a,endTail)&&endTail==tail&&get(manager+0x4e,endCount)&&endCount==count;
    if(snapshot){
        snapshot->ObservedActiveKnown=complete;snapshot->ObservedActive=active;
        snapshot->Complete=complete&&!unnamed&&!snapshot->Rejected&&snapshot->Particles.size()==snapshot->Expected;
        if(snapshot->Complete)for(const auto &[binding,particles,kind]:otherSimple){
            if(advancedfx::LegacyParticles::CaptureBinding(binding,particles,spark,glow,read,*snapshot,named?&materialNames:nullptr,kind)){++snapshot->OtherEmitters;++snapshot->Emitters;snapshot->Expected+=particles;}
            else ++snapshot->OtherRejected;
        }
    }
    std::ostringstream report;
    report<<"Legacy particle audit: "<<visited.size()<<"/"<<count<<" list entries, "<<active
          <<" active particles; verified simple-renderer emitters "<<simple<<" ("<<derived<<" derived; "<<simpleActive<<" active), other emitter types "
          <<unknown<<", unavailable simple names "<<unnamed<<"; complete "<<int(complete)<<".\n";
    if(simple>64)report<<"Showing first 64 simple emitters plus any additional C_EntityDissolve emitters.\n";
    if(snapshot)report<<"Dissolve sample: "<<snapshot->Emitters<<" emitters, "<<snapshot->Expected<<" expected, "
        <<snapshot->Particles.size()<<" copied, "<<snapshot->UnknownMaterials<<" unknown material, "
        <<snapshot->Rejected<<" rejected bindings; complete "<<int(snapshot->Complete)
        <<"; manager active "<<snapshot->ObservedActive<<" (known "<<int(snapshot->ObservedActiveKnown)<<"), uncaptured "<<snapshot->UncapturedActive()<<".\n";
    report<<out.str();
    return report.str();
#else
    return "Legacy particle audit requires TF2 x64.";
#endif
}

// The same exact-build view anchors used by native particle replay.
// Do not infer view identity from callback order or engine frame count.
int Mirv_Tf2_SceneRenderViewId()
{
#ifdef _WIN64
    if(g_SourceSdkVer!=SourceSdkVer_TF2)return -1;
    const auto module=GetModuleHandleA("client.dll");
    if(!module)return -1;
    const auto base=reinterpret_cast<std::uintptr_t>(module);
    auto read=[](std::uintptr_t a,void *out,std::size_t n){
        SIZE_T got=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(a),out,n,&got)&&got==n;
    };
    IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS64 nt{};
    if(!read(base,&dos,sizeof(dos))||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<=0||dos.e_lfanew>0x1000||
       !read(base+dos.e_lfanew,&nt,sizeof(nt))||nt.Signature!=IMAGE_NT_SIGNATURE||
       nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||nt.FileHeader.TimeDateStamp!=0x6ad26f17||
       nt.OptionalHeader.SizeOfImage!=0x133a000)return -1;
    const unsigned char anchor[]={0x89,0x2d,0x94,0xae,0xc9,0x00};
    unsigned char actual[sizeof(anchor)]{};
    if(!read(base+0x34c926,actual,sizeof(actual))||!std::equal(std::begin(anchor),std::end(anchor),actual))return -1;
    const unsigned char skyAnchor[]={0x83,0xfd,0x01,0xba,0x0a,0x00,0x00,0x00};
    unsigned char skyActual[sizeof(skyAnchor)]{};
    if(!read(base+0x34c97e,skyActual,sizeof(skyActual))||!std::equal(std::begin(skyAnchor),std::end(skyAnchor),skyActual))return -1;
    int view=-1;
    return read(base+0xfe77c0,&view,sizeof(view))&&view>=0&&view<=16?view:-1;
#else
    return -1;
#endif
}
bool Mirv_Tf2_SceneMainProjection(float (&matrix)[4][4])
{
    if(!g_VEngineClient||Mirv_Tf2_SceneRenderViewId()!=0)return false;
    const auto &current=g_VEngineClient->WorldToScreenMatrix();
    std::memcpy(matrix,current.m,sizeof(matrix));
    return true;
}
// Isolation is an opt-in ordinary-view experiment. Do not change the cvar
// unless the existing native replay path is eligible on the verified build.
bool Mirv_Tf2_SceneStationaryReady()
{
#ifdef _WIN64
    if(g_SourceSdkVer!=SourceSdkVer_TF2||!g_VEngineClient||!g_VEngineClient->IsPlayingDemo()||
       g_VEngineClient->IsSkippingDemo()||MirvCampathPreview_IsSeeking()||
       g_VEngineClient->IsDrawingLoadingImage())return false;
    if(!g_VEngineClient->IsPaused()) {
        auto *demo=g_VEngineClient->GetDemoInfoEx();
        if(!demo||demo->GetDemoPlaybackTimeScale()!=0.0f)return false;
    }
    using advancedfx::NativeParticles::Address;
    const auto client=GetModuleHandleA("client.dll");
    if(!client)return false;
    const Address base=reinterpret_cast<std::uintptr_t>(client);
    auto read=[](Address a,void *out,std::size_t n) {
        SIZE_T got=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(static_cast<std::uintptr_t>(a)),out,n,&got)&&got==n;
    };
    IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS64 nt{};
    if(!read(base,&dos,sizeof(dos))||dos.e_magic!=IMAGE_DOS_SIGNATURE||
       dos.e_lfanew<=0||dos.e_lfanew>0x1000||
       !read(base+dos.e_lfanew,&nt,sizeof(nt))||nt.Signature!=IMAGE_NT_SIGNATURE||
       nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||nt.FileHeader.TimeDateStamp!=0x6ad26f17||
       nt.OptionalHeader.SizeOfImage!=0x133a000)return false;
    const unsigned char factory[]={0x48,0x89,0x5c,0x24,0x10,0x56,0x48,0x83,0xec,0x30};
    const unsigned char renderer[]={0x48,0x89,0x6c,0x24,0x18,0x57,0x41,0x56,0x41,0x57};
    unsigned char actual[10]{};
    return read(base+0x8e0490,actual,sizeof(actual))&&std::equal(std::begin(factory),std::end(factory),actual)&&
           read(base+0x8e4840,actual,sizeof(actual))&&std::equal(std::begin(renderer),std::end(renderer),actual);
#else
    return false;
#endif
}
bool Mirv_Tf2_ParticleIsolationReady(){return MaterialSystem_IsImmediate()&&Mirv_Tf2_SceneStationaryReady();}
bool Mirv_Tf2_LiveParticleVisibility(float &value,bool write)
{
    return Mirv_Tf2_SceneDrawVisibility("r_drawparticles",value,write);
}
bool Mirv_Tf2_SceneDrawVisibility(const char *name,float &value,bool write)
{
#ifdef _WIN64
    if(g_SourceSdkVer!=SourceSdkVer_TF2)return false;
    auto access=[&](auto *iface) {
        if(!iface)return false;
        auto *var=iface->FindVar(name);
        if(!var)return false;
        if(write) {
            if(!std::isfinite(value))return false;
            var->SetValue(value);
            return var->GetFloat()==value;
        }
        value=var->GetFloat();return std::isfinite(value);
    };
    // TF2 uses the registered native cvar interface, not WrpConVarRef.
    if(SOURCESDK::L4D2::g_pCVar)return access(SOURCESDK::L4D2::g_pCVar);
    return access(SOURCESDK::CSS::g_pCVar);
#else
    return false;
#endif
}

#include "Tf2SceneSurfaces.inl"
#include "../shared/NativeParticleBillboard.h"
#include "../shared/NativeParticleMesh.h"
#ifdef _WIN64
#include <xmmintrin.h>
#endif

// The material dictionary stores ordinary 24-byte RB-tree nodes. Use the
// verified name and format of an already loaded material, never a factory
// or FindMaterial call that may load assets. All native addresses are local.
#ifdef _WIN64
namespace {
bool SceneParticleMaterialIdentity(std::uint64_t material,std::string &name,std::uint64_t &format){
    SurfaceAddress ms=0,vt=0,real=material,fn=0;
    if(!SurfaceExactModule("materialsystem.dll",0x6ac56a08,0x141000,ms)||!SurfaceGet(material,vt))return false;
    if(vt==ms+0xb4ba0){
        if(!SurfaceGet(vt,fn)||fn!=ms+0xad70||!SurfaceGet(material+8,real)||!SurfaceGet(real,vt))return false;
    }
    if(vt!=ms+0xb4ec0||!SurfaceGet(vt,fn)||fn!=ms+0x6fe0||
       !SurfaceMatch(ms,0x6fe0,{0x48,0x83,0xc1,0x20,0xe9,0x87,0xfa,0x06,0})||
       !SurfaceGet(vt+0xa0,fn)||fn!=ms+0x78f0||
       !SurfaceMatch(ms,0x78f0,{0x48,0x8b,0x41,0x68,0xc3})||
       !SurfaceGet(real+0x68,format)||!format)return false;
    return SurfaceMaterialName(real,name)&&!name.empty()&&name.size()<=259;
}
// Full-body FNV-1a verification of the exact position/radius/alpha kernels,
// native heap-sort and its comparator, plus every referenced SIMD constant.
// None of the four kernels has a call instruction or writable global access.
static bool SceneNativeListFunctions(SurfaceAddress client,advancedfx::NativeParticles::Billboard::NativeListFunctions &out){
    using F=advancedfx::NativeParticles::Billboard::NativeListFunctions;
    struct Region{std::uint32_t Rva,Bytes;std::uint64_t Hash;};
    constexpr Region regions[]={
        {0x914350,0x295,0x38475bf95328b40dULL},{0x9145f0,0x219,0xbc451b0d40d881c7ULL},
        {0x914810,0x275,0x38f95ce1f6f31c29ULL},{0x914a90,0x207,0x15c5414b6c4d1e5eULL},
        {0x9141c0,0x190,0x61e578581bccda08ULL},{0x1940a0,0x8,0xcb563ff3d8ec84d4ULL},
        {0xdfc110,0x10,0x88201fb960ff6465ULL},{0xdfc120,0x10,0xba01ef54a0fea6c5ULL},
        {0xdfc150,0x10,0x25eaf1e5024d2c65ULL},{0xdfc180,0x10,0x61608f765810f945ULL},
        {0xdfc1a0,0x10,0x62552b9ea71e5908ULL},{0xdfc230,0x10,0x88df29ad6c6b243dULL},
        {0xe0fb10,0x10,0x9a3a3fcd4dc12b7dULL}
    };
    out={};
    std::array<unsigned char,0x300> bytes{};
    for(const auto &r:regions){
        if(r.Bytes>bytes.size()||!SurfaceRead(client+r.Rva,bytes.data(),r.Bytes))return false;
        std::uint64_t hash=14695981039346656037ULL;
        for(unsigned i=0;i<r.Bytes;++i)hash=(hash^bytes[i])*1099511628211ULL;
        if(hash!=r.Hash)return false;
    }
    for(unsigned i=0;i<4;++i)out.Kernels[i]=reinterpret_cast<F::Kernel>(client+regions[i].Rva);
    out.SortRows=reinterpret_cast<F::Sort>(client+regions[4].Rva);
    out.Less=reinterpret_cast<F::Compare>(client+regions[5].Rva);
    return out.Ready();
}
// Native sprite rotation: the scalar wrapper dispatches by CRT CPU mode.
 // Invoke the verified baseline SSE2 polynomial directly instead, with
 // explicitly initialized lanes and a hard angle bound far below its
 // 10000-radian slow-path threshold. No global CPU mode or math callback.
static bool SceneNativeRotationEvaluate(SurfaceAddress routine,float angle,float &s,float &c){
    if(!std::isfinite(angle)||std::abs(angle)>advancedfx::NativeParticles::Billboard::NativeRotationLimit)return false;
    if(std::abs(angle)<0.0001220703125f){
        // Exact small-angle branch of 0x9dfa80.
        s=angle;c=1.f-(angle*angle)*.5f;return true;
    }
    using Kernel=__m128 (__vectorcall *)(__m128);
    const auto lanes=_mm_setr_ps(angle,std::abs(angle)+1.5707963705062866f,0.f,0.f);
    alignas(16) float values[4]{};
    _mm_store_ps(values,reinterpret_cast<Kernel>(routine)(lanes));
    s=values[0];c=values[1];
    return std::isfinite(s)&&std::isfinite(c);
}
static bool SceneNativeRotationFunctions(SurfaceAddress client,advancedfx::NativeParticles::Billboard::NativeRotationFunctions &out){
    // Verify the reachable fast path, its polynomial constants, and the
    // native wrapper whose packing and small-angle branch we reproduce.
    struct Region{std::uint32_t Rva,Bytes;std::uint64_t Hash;};
    constexpr Region regions[]={
        {0x9e12b0,0x3bd,0xd9bf8f720aebddf2ULL},
        {0x1272000,0x4d0,0x47d92d6f2be086e5ULL},
        {0x9dfa80,0x43,0x425d562a7a67d1cfULL},
        {0xe40740,0x50,0x115e97ef6aed3d04ULL}
    };
    out={};
    std::array<unsigned char,0x500> bytes{};
    for(const auto &r:regions){
        if(r.Bytes>bytes.size()||!SurfaceRead(client+r.Rva,bytes.data(),r.Bytes))return false;
        std::uint64_t hash=14695981039346656037ULL;
        for(unsigned i=0;i<r.Bytes;++i)hash=(hash^bytes[i])*1099511628211ULL;
        if(hash!=r.Hash)return false;
    }
    out.Routine=client+regions[0].Rva;out.SinCos=SceneNativeRotationEvaluate;
    return out.Ready();
}
bool SceneParticleLoadedMaterials(SurfaceAddress ms,SurfaceAddress system,const std::set<std::string> &wanted,
    std::map<std::string,SurfaceAddress> &out){
    out.clear();if(wanted.empty())return true;
    if(!SurfaceMatch(ms,0x15e60,{0x0f,0xb7,0x81,0x60,0x03,0,0})||
       !SurfaceMatch(ms,0x15e7d,{0x49,0x8b,0x91,0x50,0x03,0,0})||
       !SurfaceMatch(ms,0x169d0,{0x0f,0xb7,0xc2,0x48,0x8d,0x14,0x40,0x48,0x8b,0x81,0x50,0x03,0,0,0x48,0x8b,0x44,0xd0,0x08,0xc3})||
       !SurfaceMatch(ms,0x16b50,{0x0f,0xb7,0x81,0x62,0x03,0,0,0xc3}))return false;
    SurfaceAddress nodes=0;int capacity=0;std::uint16_t root=0xffff,count=0;
    if(!SurfaceGet(system+0x350,nodes)||!SurfaceGet(system+0x358,capacity)||!SurfaceGet(system+0x360,root)||
       !SurfaceGet(system+0x362,count)||capacity<0||capacity>65536||count>capacity||
       (count&&(!nodes||nodes>UINT64_MAX-24*std::uint64_t(capacity))))return false;
    constexpr std::uint16_t invalid=0xffff;
    std::vector<std::pair<std::uint16_t,std::uint16_t>> pending;
    if(root!=invalid)pending.emplace_back(root,invalid);
    std::set<std::uint16_t> visited;
    std::set<std::string> ambiguous;
    while(!pending.empty()){
        const auto item=pending.back();pending.pop_back();
        const auto i=item.first;if(i>=capacity||!visited.insert(i).second||visited.size()>count)return false;
        std::array<unsigned char,24> node{};
        if(!SurfaceRead(nodes+24*std::uint64_t(i),node.data(),node.size()))return false;
        std::uint16_t left=invalid,right=invalid,parent=invalid;
        SurfaceAddress material=0;
        std::memcpy(&left,node.data(),2);std::memcpy(&right,node.data()+2,2);std::memcpy(&parent,node.data()+4,2);
        std::memcpy(&material,node.data()+8,8);
        if(parent!=item.second||left==i||right==i)return false;
        if(left!=invalid)pending.emplace_back(left,i);
        if(right!=invalid)pending.emplace_back(right,i);
        std::string name;std::uint64_t format=0;
        if(SceneParticleMaterialIdentity(material,name,format)&&wanted.count(name)){
            auto added=out.emplace(name,material);
            if(!added.second&&added.first->second!=material)ambiguous.insert(name);
        }
    }
    SurfaceAddress afterNodes=0;int afterCapacity=0;std::uint16_t afterRoot=invalid,afterCount=0;
    if(visited.size()!=count||!SurfaceGet(system+0x350,afterNodes)||afterNodes!=nodes||
       !SurfaceGet(system+0x358,afterCapacity)||afterCapacity!=capacity||!SurfaceGet(system+0x360,afterRoot)||afterRoot!=root||
       !SurfaceGet(system+0x362,afterCount)||afterCount!=count)return false;
    for(const auto &name:ambiguous)out.erase(name);
    return true;
}
}
#endif

#ifdef _WIN64
namespace {
// The exact C_SimpleEmitter::RenderParticles calls the global particle
// manager getter, then reads its world-to-view matrix. Never replace the
// actual manager or mutate its matrix during the queued experiment.
using SceneLegacyManagerGetter=void*(*)();
static SceneLegacyManagerGetter g_SceneLegacyOriginalManager=nullptr;
static std::uintptr_t g_SceneLegacyManagerBase=0;
static DWORD g_SceneLegacyManagerThread=0;
static thread_local void *g_SceneLegacyPrivateManager=nullptr;
static thread_local std::size_t g_SceneLegacyMatrixReads=0;
struct alignas(16) SceneLegacyMatrixScratch {
    std::array<unsigned char,0x90> Prefix{};
    std::array<float,16> Matrix{};
};
static_assert(offsetof(SceneLegacyMatrixScratch,Matrix)==0x90,"legacy modelview field");
static void *SceneLegacyManagerHook(){
    if(g_SceneLegacyPrivateManager&&GetCurrentThreadId()==g_SceneLegacyManagerThread&&
       reinterpret_cast<std::uintptr_t>(_ReturnAddress())==g_SceneLegacyManagerBase+0x2dc755){
        ++g_SceneLegacyMatrixReads;return g_SceneLegacyPrivateManager;
    }
    return g_SceneLegacyOriginalManager();
}
static bool SceneLegacyInstallManagerGetter(std::uintptr_t base,bool startup=false){
    if(g_SceneLegacyOriginalManager)return base==g_SceneLegacyManagerBase&&GetCurrentThreadId()==g_SceneLegacyManagerThread;
    // Install at client Init, before normal rendering begins. Retain the
    // immediate-only late fallback; do not patch during a queued view.
    if((!startup&&!MaterialSystem_IsImmediate())||
       !SurfaceMatch(base,0x2d6df0,{0x40,0x53,0x48,0x83,0xec,0x20,0x8b,0x05,0xa4,0xe3,0xe1,0,0xa8,0x01,0x75,0x2d})||
       !SurfaceMatch(base,0x2d6e2d,{0x48,0x8d,0x05,0xec,0xe1,0xe1,0,0x48,0x83,0xc4,0x20,0x5b,0xc3})||
       !SurfaceMatch(base,0x2dc750,{0xe8,0x9b,0xa6,0xff,0xff,0xf3,0x0f,0x10,0x76,0x18,0x48,0x05,0x90,0,0,0})||
       !SurfaceMatch(base,0x2dc776,{0xf3,0x0f,0x59,0x48,0x08,0x45,0x0f,0x57,0xd2,0xf3,0x0f,0x59,0x70,0x20}))return false;
    g_SceneLegacyOriginalManager=reinterpret_cast<SceneLegacyManagerGetter>(base+0x2d6df0);
    if(DetourTransactionBegin()!=NO_ERROR){g_SceneLegacyOriginalManager=nullptr;return false;}
    LONG err=DetourUpdateThread(GetCurrentThread());
    if(err==NO_ERROR)err=DetourAttach(reinterpret_cast<PVOID*>(&g_SceneLegacyOriginalManager),reinterpret_cast<PVOID>(SceneLegacyManagerHook));
    if(err!=NO_ERROR){DetourTransactionAbort();g_SceneLegacyOriginalManager=nullptr;return false;}
    if(DetourTransactionCommit()!=NO_ERROR){g_SceneLegacyOriginalManager=nullptr;return false;}
    g_SceneLegacyManagerBase=base;g_SceneLegacyManagerThread=GetCurrentThreadId();return true;
}
struct SceneLegacyPrivateMatrixScope {
    void *Previous=nullptr;
    explicit SceneLegacyPrivateMatrixScope(SceneLegacyMatrixScratch *matrix):Previous(g_SceneLegacyPrivateManager){
        g_SceneLegacyPrivateManager=matrix;
    }
    ~SceneLegacyPrivateMatrixScope(){g_SceneLegacyPrivateManager=Previous;}
    SceneLegacyPrivateMatrixScope(const SceneLegacyPrivateMatrixScope&)=delete;
    SceneLegacyPrivateMatrixScope& operator=(const SceneLegacyPrivateMatrixScope&)=delete;
};
}
#endif

// Early client Init hook, before original Init. No live manager required.
void Mirv_Tf2_InitializeSceneHooks(){
#ifdef _WIN64
    if(g_SourceSdkVer!=SourceSdkVer_TF2)return;
    SurfaceAddress base=0;
    if(SurfaceExactModule("client.dll",0x6ad26f17,0x133a000,base))
        SceneLegacyInstallManagerGetter(static_cast<std::uintptr_t>(base),true);
    if(const auto engine=SurfaceEngineModule())
        if(SurfaceWorldDecalHooks(engine)){SurfaceQueuedGatherHooks(engine);SurfaceInstallCreationHooks(engine);SurfaceInstallDisplacementHook(engine);}
#endif
}
// Synchronous legacy draw: construct only the scratch fields read by the
// verified DrawMaterialParticles path. No manager registration, factory,
// allocator, simulation, live list substitution or native destructor.
advancedfx::NativeParticles::ReplayResult Mirv_Tf2_RenderLegacyParticles(const advancedfx::LegacyParticles::Frame &frame,bool allowQueued)
{
    advancedfx::NativeParticles::ReplayResult result;
#ifdef _WIN64
    using namespace advancedfx::LegacyParticles;
    auto fail=[&](const char *message){result.Status=message;return result;};
    const bool queued=!MaterialSystem_IsImmediate();
    if(!frame.Complete||frame.Particles.size()>2048||!Mirv_Tf2_SceneStationaryReady()||
       (queued&&(!allowQueued||!MaterialSystem_CanExecuteOnRenderThread())))
        return fail("Legacy replay requires complete history, stationary TF2 x64 and immediate rendering or the explicit queued experiment.");
    const auto client=GetModuleHandleA("client.dll");
    if(!client)return fail("Legacy client unavailable.");
    const Address base=reinterpret_cast<Address>(client),manager=base+0x10f5020;
    auto read=[](Address a,void *out,std::size_t n){
        SIZE_T got=0;return a>=0x10000&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(a),out,n,&got)&&got==n;
    };
    auto get=[&](Address a,auto &v){return read(a,&v,sizeof(v));};
    auto match=[&](Address r,std::initializer_list<unsigned char> bytes){
        unsigned char actual[32]{};return bytes.size()<=sizeof(actual)&&read(base+r,actual,bytes.size())&&std::equal(bytes.begin(),bytes.end(),actual);
    };
    int view=-1;
    if(!get(base+0xfe77c0,view)||view!=0)return result;
    result.MainView=true;
    if(frame.Particles.empty())return fail("Complete empty legacy particle sample.");
    // The queued path is deliberately restricted to the exact ordinary simple
    // emitter renderer and native engine-owned dynamic mesh staging buffers.
    // No pointer to a historical emitter/particle/mesh descriptor is queued.
    if(queued&&(!match(0x2d7fb0,{0xff,0x50,0x48})||
       !match(0x2d7fc6,{0xff,0x90,0xc0,0x01,0,0})||
       !match(0x2d8011,{0x41,0xff,0x92,0x90,0,0,0})||
       !match(0x2d5555,{0xff,0x90,0xa8,0,0,0})||
       !match(0x2d558f,{0xff,0x50,0x68})||
       !match(0x2dc889,{0xe8,0xc2,0xaa,0xf2,0xff})||
       !match(0x2dc895,{0xe8,0x56,0xf0,0xf1,0xff})))
        return fail("Queued legacy CPU mesh submission guard failed.");
    if(!match(0x2d5250,{0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x55,0x57})||
       !match(0x2d5344,{0x48,0x8b,0x8f,0x98,0x00,0x00,0x00})||
       !match(0x2d53bd,{0x48,0x8b,0x01,0xff,0x50,0x30})||
       !match(0x2d7f00,{0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10})||
       !match(0x2dc6c0,{0x4c,0x8b,0xdc,0x49,0x89,0x6b,0x18,0x57})||
       !match(0x2dc7d5,{0xf3,0x0f,0x10,0x8f,0x54,0x01,0x00,0x00})||
       !match(0x1fa674,{0x48,0x89,0x05,0x35,0x7a,0xf2,0x00})||
       !match(0x1fa699,{0x48,0x89,0x05,0xe8,0x72,0xe7,0x00})||
       !match(0x2d57c8,{0xff,0x90,0xf0,0x00,0x00,0x00}))
        return fail("Legacy native draw ABI guard failed.");
    Address vt=0,materials=0,globalMaterials=0,renderSlot=0;
    std::uint32_t ready=0;
    if(!get(base+0x10f51a0,ready)||!(ready&1)||!get(manager,vt)||vt!=base+0xb607b8||
       !get(manager+0x88,materials)||!materials||!get(base+0x1199678,globalMaterials)||materials!=globalMaterials||
       !get(base+0xb61040+0x30,renderSlot)||renderSlot!=base+0x2dc6c0)
        return fail("Legacy manager or renderer unavailable.");
    const bool privateMatrix=allowQueued&&SceneLegacyInstallManagerGetter(static_cast<std::uintptr_t>(base));
    if(queued&&!privateMatrix)return fail("Queued legacy initialization hook unavailable; immediate-mode late installation is the fallback.");
    Address materialBase=0,queuedMesh=0;
    auto queuedMatch=[&](Address r,std::initializer_list<unsigned char> bytes){
        unsigned char actual[32]{};
        return bytes.size()<=sizeof(actual)&&read(materialBase+r,actual,bytes.size())&&std::equal(bytes.begin(),bytes.end(),actual);
    };
    if(queued){
        materialBase=reinterpret_cast<Address>(GetModuleHandleA("materialsystem.dll"));
        IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS64 nt{};Address table=0,getter=0;
        if(!materialBase||!get(materialBase,dos)||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<=0||dos.e_lfanew>0x1000||
           !get(materialBase+dos.e_lfanew,nt)||nt.Signature!=IMAGE_NT_SIGNATURE||nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||
           nt.FileHeader.TimeDateStamp!=0x6ac56a08||nt.OptionalHeader.SizeOfImage!=0x141000||
           !get(materials,table)||table!=materialBase+0xb7470||!get(table+0x310,getter)||getter!=materialBase+0x16c20||
           !queuedMatch(0x2c53a,{0x48,0x8b,0x8e,0x10,0x03,0,0})||
           !queuedMatch(0x2c557,{0xe8,0x44,0x11,0,0})||
           !queuedMatch(0x2cd6c,{0x44,0x0f,0xb7,0x41,0x68,0x48,0x8b,0x49,0x28,0xe8,0x56,0xd8,0xff,0xff})||
           !queuedMatch(0x2cdb7,{0x48,0x8b,0x4f,0x28,0x8b,0xd6,0xe8,0x5e,0xd6,0xff,0xff,0x48,0x89,0x47,0x58})||
           !queuedMatch(0x2a5eb,{0x48,0x8d,0xb9,0x48,0x03,0,0})||
           !queuedMatch(0x2a437,{0x48,0x8d,0xb9,0x78,0x03,0,0})||
           !queuedMatch(0x2df5a,{0x48,0x89,0x5f,0x30,0x48,0x8b,0x43,0x50,0x48,0x89,0x47,0x38,0x8b,0x43,0x60,0x89,0x47,0x40,0x44,0x89,0x77,0x44,0x48,0x8b,0x43,0x58})||
           !queuedMatch(0x2df78,{0x8b,0x43,0x64,0x89,0x47,0x50,0xe8,0x3d,0xba,0xfd,0xff})||
           !queuedMatch(0x2df88,{0x48,0xc7,0x43,0x50,0,0,0,0,0x48,0xc7,0x43,0x58,0,0,0,0})||
           !queuedMatch(0x2b61c,{0x48,0x89,0x5f,0x30,0x44,0x89,0x77,0x38,0x89,0x77,0x3c})||
           !queuedMatch(0x2b648,{0xe9,0x73,0xe3,0xfd,0xff})||
           !queuedMatch(0x32b40,{0x4c,0x63,0xca,0x49,0xc1,0xe1,0x05,0x4c,0x03,0xc9,0x41,0x8b,0x81,0xb8,0,0,0}))
            return fail("Queued legacy material-system ownership guard failed.");
    }
    struct Batch { Address Sub=0,Group=0,Page=0;float Near=16,Far=64;unsigned Kind=0;std::vector<const Particle*> Items; };
    std::vector<Batch> batches;
    std::map<Address,std::string> names;
    if(!frame.Materials.empty())SceneLegacyMaterialNames(base,read,names);
    const auto uniqueNames=UniqueMaterialNames(names);
    std::size_t namedEligible=0,namedRejected=0,derivedSubmitted=0;
    std::map<unsigned,bool> verifiedKinds;
    auto verifyKind=[&](unsigned kind){
        auto entry=verifiedKinds.try_emplace(kind,false);
        if(entry.second&&kind<SimpleEmitterContractCount){
            unsigned actual=0;
            entry.first->second=ResolveSimpleEmitterContract(base,base+SimpleEmitterContracts[kind].Table,get,actual)&&actual==kind;
        }
        return entry.first->second;
    };
    // Resolve and validate each material once per synchronous callback.
    // Keep the historical UV and clip checks per particle; no pointer survives.
    struct Resolved {Address Sub=0,Group=0,Page=0;std::array<float,4> UV{};bool Valid=false;};
    std::map<std::pair<unsigned,unsigned>,Resolved> resolved;
    for(const auto &p:frame.Particles){
        if(p.Texture!=Material::Spark&&p.Texture!=Material::CombineMuzzle&&p.Texture!=Material::Named){++result.Rejected;continue;}
        auto rejectParticle=[&](){++result.Rejected;if(p.Texture==Material::Named)++namedRejected;};
        const auto key=std::make_pair(unsigned(p.Texture),p.Texture==Material::Named?unsigned(p.MaterialIndex):0u);
        auto entry=resolved.try_emplace(key);
        auto &r=entry.first->second;
        if(entry.second){
            if(p.Texture==Material::Named){
                if(p.MaterialIndex<frame.Materials.size()){
                    auto found=uniqueNames.find(frame.Materials[p.MaterialIndex]);
                    if(found!=uniqueNames.end())r.Sub=found->second;
                }
            } else {const Address field=base+(p.Texture==Material::Spark?0x11220b0:0x1071988);get(field,r.Sub);}
            Address pageVt=0,wrapper=0;
            r.Valid=r.Sub&&get(r.Sub,r.UV)&&get(r.Sub+0x10,r.Group)&&get(r.Group,r.Page)&&get(r.Page,pageVt)&&pageVt&&
                (!queued||SurfaceQueuedMaterialWrapper(r.Page,wrapper));
        }
        const auto sub=r.Sub,group=r.Group;
        if(!r.Valid||r.UV!=p.UV||!verifyKind(p.EmitterKind)||
           !std::isfinite(p.NearClip)||!std::isfinite(p.FarClip)||p.NearClip<0||p.FarClip<=p.NearClip){rejectParticle();continue;}
        auto it=std::find_if(batches.begin(),batches.end(),[&](const Batch &b){return b.Sub==sub&&b.Near==p.NearClip&&b.Far==p.FarClip&&b.Kind==p.EmitterKind;});
        if(it==batches.end()){if(batches.size()>=64){rejectParticle();continue;}batches.push_back({sub,group,r.Page,p.NearClip,p.FarClip,p.EmitterKind,{}});it=std::prev(batches.end());}
        it->Items.push_back(&p);
        if(p.Texture==Material::Named)++namedEligible;
    }
    if(batches.empty()){
        result.Status=queued?"No supported native-pinnable legacy material batches for queued replay.":"No known valid legacy material batches at this tick.";
        result.Status+=" Named eligible "+std::to_string(namedEligible)+", rejected "+std::to_string(namedRejected)+".";
        return result;
    }
    auto slot=[&](Address object,unsigned off)->Address{Address table=0,fn=0;return get(object,table)&&get(table+off,fn)?fn:0;};
    using Getter=void*(*)(void*);using NoArg=void(*)(void*);using Mode=void(*)(void*,int);
    using MatrixGet=void(*)(void*,int,float*);
    const auto getter=slot(materials,0x310);
    if(!getter)return fail("Legacy context getter unavailable.");
    void *context=reinterpret_cast<Getter>(getter)(reinterpret_cast<void*>(materials));
    if(!context)return fail("Legacy context unavailable.");
    const Address ctx=reinterpret_cast<Address>(context);
    struct Scope {
        void *Ctx;NoArg Release=nullptr,End=nullptr,Pop=nullptr;Mode Select=nullptr;
        bool Begun=false,Model=false,View=false;float *ManagerMatrix=nullptr;
        std::array<float,16> Saved{};
        ~Scope(){
            if(ManagerMatrix)std::memcpy(ManagerMatrix,Saved.data(),sizeof(Saved));
            if(View){Select(Ctx,0);Pop(Ctx);}
            if(Model){Select(Ctx,10);Pop(Ctx);}
            if(Begun)End(Ctx);
            if(Release)Release(Ctx);
        }
    } scope{context};
    scope.Release=reinterpret_cast<NoArg>(slot(ctx,8));
    const auto begin=reinterpret_cast<NoArg>(slot(ctx,0x10));
    scope.End=reinterpret_cast<NoArg>(slot(ctx,0x18));scope.Select=reinterpret_cast<Mode>(slot(ctx,0xa0));
    const auto push=reinterpret_cast<NoArg>(slot(ctx,0xa8));scope.Pop=reinterpret_cast<NoArg>(slot(ctx,0xb0));
    const auto identity=reinterpret_cast<NoArg>(slot(ctx,0xf8));
    const auto getMatrix=reinterpret_cast<MatrixGet>(slot(ctx,0xf0));
    if(!scope.Release||!begin||!scope.End||!scope.Select||!push||!scope.Pop||!identity||!getMatrix)
        return fail("Legacy context methods unavailable.");
    if(queued){
        Address table=0,meshTable=0,meshOwner=0;
        if(!get(ctx,table)||table!=materialBase+0xb6c28||!get(ctx+0x310,queuedMesh)||!queuedMesh||
           !get(queuedMesh,meshTable)||meshTable!=materialBase+0xbb7d0||
           !get(queuedMesh+0x28,meshOwner)||meshOwner!=ctx)
            return fail("Queued legacy context/mesh identity unavailable.");
        const std::pair<unsigned,Address> methods[]={{8,0x1ac20},{0x10,0x2a940},{0x18,0x2ba90},{0x48,0x2a9d0},
            {0xa0,0x2cf00},{0xa8,0x2de80},{0xb0,0x2de50},{0xf0,0x32b40},{0xf8,0x2cb70},{0x1c0,0x2c4c0},{0x498,0x2c4a0}};
        for(const auto &m:methods)if(slot(ctx,m.first)!=materialBase+m.second)return fail("Queued legacy context method changed.");
        const std::pair<unsigned,Address> meshMethods[]={{0x58,0x2eac0},{0x68,0x2b510},{0x90,0x2cd30},{0xa8,0x2edf0},{0xc8,0x2ce20}};
        for(const auto &m:meshMethods)if(slot(queuedMesh,m.first)!=materialBase+m.second)return fail("Queued legacy mesh method changed.");
    }
    auto meshIdle=[&](){
        if(!queued)return true;
        Address vt=0,vertices=0,indices=0,vertexOverride=0,indexOverride=0,currentMesh=0;
        return get(ctx+0x310,currentMesh)&&currentMesh==queuedMesh&&get(queuedMesh,vt)&&vt==materialBase+0xbb7d0&&
            get(queuedMesh+0x50,vertices)&&!vertices&&get(queuedMesh+0x58,indices)&&!indices&&
            get(queuedMesh+0x70,vertexOverride)&&!vertexOverride&&get(queuedMesh+0x78,indexOverride)&&!indexOverride;
    };
    if(!meshIdle())return fail("Queued legacy mesh is already in use; left native state unchanged.");
    if(!privateMatrix&&!get(manager+0x90,scope.Saved))return fail("Legacy modelview unavailable.");
    begin(context);scope.Begun=true;
    std::array<float,16> matrix{};getMatrix(context,0,matrix.data());
    for(float v:matrix)if(!std::isfinite(v))return fail("Legacy view matrix invalid.");
    // World-space particles: native simple renderer transforms them to view
    // space itself. Queued replay must use a callsite-scoped private matrix.
    // Preserve the established immediate-only fallback if installation fails.
    SceneLegacyMatrixScratch matrixScratch;matrixScratch.Matrix=matrix;
    if(!privateMatrix){
        scope.ManagerMatrix=reinterpret_cast<float*>(manager+0x90);
        std::memcpy(scope.ManagerMatrix,matrix.data(),sizeof(matrix));
    }
    scope.Select(context,10);push(context);scope.Model=true;identity(context);
    scope.Select(context,0);push(context);scope.View=true;identity(context);
    using Draw=int(*)(void*,bool,void*,float,bool);
    const auto draw=reinterpret_cast<Draw>(base+0x2d5250);
    auto put=[](unsigned char *bytes,std::size_t offset,const auto &v){std::memcpy(bytes+offset,&v,sizeof(v));};
    struct alignas(16) ScratchParticle {unsigned char Data[0x60]{};};
    for(const auto &batch:batches){
        if(!meshIdle()){++result.Rejected;result.Status="Queued legacy mesh ownership changed; stopped further submissions.";break;}
        Address page=0;
        if(!get(batch.Group,page)||page!=batch.Page){result.Rejected+=batch.Items.size();continue;}
        auto pin=queued?SurfaceQueuedPin(page):std::shared_ptr<void>{};
        if(queued&&!pin){result.Rejected+=batch.Items.size();continue;}
        ++result.Attempts;
        alignas(16) unsigned char emitter[0x158]{},material[0x38]{};
        auto *binding=emitter+0x10;
        std::vector<ScratchParticle> scratch(batch.Items.size());
        const Address emitterAddress=reinterpret_cast<Address>(emitter),sentinel=reinterpret_cast<Address>(material+8);
        put(emitter,0,base+SimpleEmitterContracts[batch.Kind].Table);put(emitter,0x150,batch.Near);put(emitter,0x154,batch.Far);
        put(binding,0x98,emitterAddress);put(binding,0xa0,manager);
        put(binding,0x90,static_cast<std::uint16_t>(scratch.size()));
        put(material,0,batch.Group);put(material,8,reinterpret_cast<Address>(scratch.back().Data));
        put(material,16,reinterpret_cast<Address>(scratch.front().Data));
        for(std::size_t i=0;i<scratch.size();++i){
            auto *dst=scratch[i].Data;const auto &p=*batch.Items[i];
            put(dst,0,i?reinterpret_cast<Address>(scratch[i-1].Data):sentinel);
            put(dst,8,i+1<scratch.size()?reinterpret_cast<Address>(scratch[i+1].Data):sentinel);
            put(dst,0x10,batch.Sub);put(dst,0x18,p.Position);put(dst,0x28,p.Velocity);
            put(dst,0x34,p.Roll);put(dst,0x38,p.DieTime);put(dst,0x3c,p.Lifetime);put(dst,0x40,p.Color);
            put(dst,0x43,p.StartAlpha);put(dst,0x44,p.EndAlpha);put(dst,0x45,p.StartSize);
            put(dst,0x46,p.EndSize);put(dst,0x47,p.Flags);put(dst,0x48,p.RollDelta);
        }
        const auto matrixReadsBefore=g_SceneLegacyMatrixReads;
        int submitted=0;
        {
            SceneLegacyPrivateMatrixScope matrixScope(privateMatrix?&matrixScratch:nullptr);
            submitted=draw(binding,false,material,0.0f,false);
        }
        if(privateMatrix&&g_SceneLegacyMatrixReads-matrixReadsBefore!=scratch.size()){
            ++result.Rejected;result.Status="Legacy private matrix coverage mismatch; stopped further submissions.";break;
        }
        if(submitted==int(scratch.size())){++result.Trees;++result.Nodes;result.Particles+=scratch.size();if(batch.Kind)derivedSubmitted+=scratch.size();}
        else ++result.Rejected;
    }
    if(result.Status.empty())result.Status=queued?
        "Experimental queued legacy registered-page mesh submissions with native ordered material release (not pixel coverage).":
        "Experimental legacy native material submissions (not pixel coverage).";
    result.Status+=" Named eligible "+std::to_string(namedEligible)+", rejected "+std::to_string(namedRejected)+" (material selection, not draw coverage); derived simple-renderer particles submitted "+std::to_string(derivedSubmitted)+".";
#else
    result.Status="Legacy replay requires TF2 x64.";
#endif
    return result;
}

// Explicit one-shot, engine thread at FRAME_RENDER_END, while demo paused.
#if defined(_WIN64) && defined(_MSC_VER)
// Guarded local transfers only during verified, freshly allocated detached replay.
// No C++ objects with destructors in this SEH function.
static bool SceneCopyDetachedMemory(void *to,const void *from,std::size_t size)
{
    __try {std::memcpy(to,from,size);return true;}
    __except(GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION||GetExceptionCode()==EXCEPTION_IN_PAGE_ERROR?
             EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH){return false;}
}
struct SceneDetachedRegion {
    std::uintptr_t Begin=0,End=0;
    bool Allows(std::uintptr_t address,std::size_t size,bool writable){
        if(!size||address<0x10000||size>UINTPTR_MAX-address)return false;
        if(address>=Begin&&address+size<=End)return true;
        MEMORY_BASIC_INFORMATION info{};
        if(!VirtualQuery(reinterpret_cast<void*>(address),&info,sizeof(info))||info.State!=MEM_COMMIT||
           (info.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
        const auto protection=info.Protect&0xff;
        if(writable){
            if(protection!=PAGE_READWRITE&&protection!=PAGE_EXECUTE_READWRITE)return false;
        }else if(protection!=PAGE_READONLY&&protection!=PAGE_READWRITE&&protection!=PAGE_WRITECOPY&&
                 protection!=PAGE_EXECUTE_READ&&protection!=PAGE_EXECUTE_READWRITE&&protection!=PAGE_EXECUTE_WRITECOPY)return false;
        const auto begin=reinterpret_cast<std::uintptr_t>(info.BaseAddress);
        if(info.RegionSize>UINTPTR_MAX-begin)return false;
        Begin=begin;End=begin+info.RegionSize;
        return address>=Begin&&address+size<=End;
    }
};
// Several distinct committed regions commonly contain the collection,
// definition, constants and varying allocations. Retain permission only
// within one fresh tree, never across factory/destructor boundaries.
struct SceneDetachedRegions {
    std::array<SceneDetachedRegion,8> Entries{};
    std::size_t Next=0;
    bool Allows(std::uintptr_t address,std::size_t size,bool writable){
        if(!size||address<0x10000||size>UINTPTR_MAX-address)return false;
        for(auto &entry:Entries)if(address>=entry.Begin&&address+size<=entry.End)return true;
        return Entries[Next++%Entries.size()].Allows(address,size,writable);
    }
};
#endif
// Factory-created collections link to their definition temporarily, but never
// enter CParticleMgr's registered CNewParticleEffect list. Destroy immediately;
// no draw calls or pointers are queued.
// Native particle replay uses the same verified factory and allocations as
// the successful dry run. No engine pointers are retained between callbacks.
// The queued experiment reuses the existing factory/restore/activation path.
// Only the audited producer-side operator is dispatched; its queued material
// resources are pinned by the native wrapper, never by the detached tree.
// Experimental owned nodes are deliberately opt-in until real TF2 parity is
// verified. 1 = compare only, 2 = compare and reuse proven leaf shapes.
struct SceneQueuedNativeReplay {
    std::function<bool(std::size_t)> HasOwnedLeaf;
    std::function<advancedfx::NativeParticles::QueuedNativeOutcome(std::size_t,advancedfx::NativeParticles::Address,advancedfx::NativeParticles::Address,std::string &)> TryOwnedLeaf;
    std::function<void(std::size_t,const advancedfx::NativeParticles::RestoreBinding &,advancedfx::NativeParticles::Address)> BeforeOwnedLeaf;
    std::function<void(std::size_t,const advancedfx::NativeParticles::RestoreBinding &,bool)> ObserveOwnedLeaf;
    std::function<double()> OwnedDrawMs;
    void *Context=nullptr;
    // Negative-only, exact live definition witness. No native factory
    // object is created for an independently rejected leaf.
    std::function<const char *(advancedfx::NativeParticles::Address)> RejectLeaf;
    std::function<const char *(std::size_t)> PriorLeafRejection;
    std::function<void(std::size_t,const std::string &)> ObserveLeafRejection;
    std::function<void()> FinishTree;
    std::function<advancedfx::NativeParticles::QueuedNativeOutcome(const advancedfx::NativeParticles::Collection &,
        const advancedfx::NativeParticles::RestoreBinding &,std::string &)> Draw;
};
static advancedfx::NativeParticles::ReplayResult SceneNativeParticleOperation(
    const advancedfx::NativeParticles::Frame &frame,std::size_t probeIndex,bool draw,bool fastMemory=false,bool fastReads=false,bool auditRenderers=false,const advancedfx::NativeParticles::ReplayPreparation *prepared=nullptr,const SceneQueuedNativeReplay *queued=nullptr)
{
    using namespace advancedfx::NativeParticles;
    ReplayResult result;
    auto fail=[&](const char *why){result.Status=why;return result;};
#ifdef _WIN64
    if(g_SourceSdkVer!=SourceSdkVer_TF2||!g_VEngineClient||!g_VEngineClient->IsPlayingDemo()||
       g_VEngineClient->IsSkippingDemo()||MirvCampathPreview_IsSeeking()||g_VEngineClient->IsDrawingLoadingImage())
        return fail("Native particles require a loaded TF2 x64 demo (not seeking)");
    if(!g_VEngineClient->IsPaused()) {
        // Overlay Freeze uses demo_timescale 0;demo_resume. Only allow this
        // exact stationary playback state for preview; keep the probe paused.
        auto *demo=g_VEngineClient->GetDemoInfoEx();
        if(!draw||!demo||demo->GetDemoPlaybackTimeScale()!=0.0f)
            return fail(draw?"Native particle preview requires paused or frozen underlying demo":"Detached probe requires paused TF2 x64 demo");
    }
    if(!frame.Complete||!frame.Appearance)return fail("Native particles require a complete position and appearance snapshot");
    if(!draw&&(probeIndex>=frame.Collections.size()||!frame.Collections[probeIndex].Name[0]||!frame.Collections[probeIndex].Active))
        return fail("Detached probe requires a named nonempty collection");
    HMODULE client=GetModuleHandleA("client.dll");
    if(!client) return fail("Detached probe client unavailable");
    const Address base=reinterpret_cast<std::uintptr_t>(client);
    auto read=[](Address a,void *out,std::size_t n) {
        SIZE_T got=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(static_cast<std::uintptr_t>(a)),out,n,&got)&&got==n;
    };
    auto match=[&](Address rva,std::initializer_list<unsigned char> bytes) {
        unsigned char actual[32]{};
        return bytes.size()<=sizeof(actual)&&read(base+rva,actual,bytes.size())&&std::equal(bytes.begin(),bytes.end(),actual);
    };
    IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS64 nt{};
    if(!read(base,&dos,sizeof(dos))||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<=0||dos.e_lfanew>0x1000||
       !read(base+dos.e_lfanew,&nt,sizeof(nt))||nt.Signature!=IMAGE_NT_SIGNATURE||
       nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||nt.FileHeader.TimeDateStamp!=0x6ad26f17||
       nt.OptionalHeader.SizeOfImage!=0x133a000||
       !match(0x8e0490,{0x48,0x89,0x5c,0x24,0x10,0x56,0x48,0x83,0xec,0x30})||
       !match(0x8e04bf,{0x48,0x8b,0x89,0xe0,0x00,0x00,0x00})||
       !match(0x8e052c,{0xe8,0x8f,0x11,0x00,0x00})||
       !match(0x8de590,{0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10})||
       !match(0x8decd0,{0x48,0x8b,0xd1,0x48,0x85,0xc9,0x74,0x19})||
       !match(0x8e2b70,{0xf7,0xc2,0x55,0x80,0x06,0x00})||
       !match(0x8e2aea,{0x89,0x41,0x60})||
       !match(0x8e2c4f,{0x4c,0x89,0x80,0x00,0xff,0xff,0xff}))
        return fail("Detached factory ABI guard failed");
    Address manager=0,dict=0,headBefore=0;
    if(!read(base+0x10067e0,&manager,sizeof(manager))||manager<0x10000||
       !read(manager+0xe0,&dict,sizeof(dict))||dict<0x10000||
       !read(base+Layout::Manager+Layout::RootHead,&headBefore,sizeof(headBefore)))
        return fail("Detached particle manager unavailable");
    using Factory=void *(*)(void *,const char *,float,int);
    using Destroy=void (*)(void *);
    const auto make=reinterpret_cast<Factory>(base+0x8e0490);
    const auto destruct=reinterpret_cast<Destroy>(base+0x8de590);
    const auto freeMemory=reinterpret_cast<Destroy>(base+0x8decd0);

    using Render=void(*)(void *,void *,bool,void *);
    auto render=reinterpret_cast<Render>(base+0x8e4840);
#ifdef _MSC_VER
    SceneDetachedRegions region,readRegion;
#endif
    auto write=[&](Address a,const void *data,std::size_t n) {
#ifdef _MSC_VER
        if(draw&&fastMemory&&region.Allows(static_cast<std::uintptr_t>(a),n,true)){
            if(SceneCopyDetachedMemory(reinterpret_cast<void*>(a),data,n)){++result.FastWrites;return true;}
            ++result.WriteFaults;region={}; // revalidate, then use original system write fallback
        }
#endif
        ++result.SystemWrites;
        SIZE_T wrote=0;return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(a),data,n,&wrote)&&wrote==n;
    };
    // Use only after exact factory/renderer ABI guards have passed, inside the
    // lifetime of a fresh detached tree. Never accelerate module guards,
    // manager-list checks or render-context/vtable discovery.
    auto readDetached=[&](Address a,void *out,std::size_t n){
#ifdef _MSC_VER
        if(draw&&fastReads&&readRegion.Allows(static_cast<std::uintptr_t>(a),n,false)){
            if(SceneCopyDetachedMemory(out,reinterpret_cast<const void*>(a),n)){++result.FastReads;return true;}
            ++result.ReadFaults;readRegion={};
        }
#endif
        ++result.SystemReads;
        return read(a,out,n);
    };
    void *context=nullptr;
    // Vtable calls match the engine's own DrawModel path at 0x2dadaa,
    // 0x2daf75..0x2dafda and 0x2db04b..0x2db05a.
    using NoArg=void(*)(void *);
    NoArg identity=nullptr;
    using IntArg=void(*)(void *,int);
    using GetContext=void*(*)(void *);
    auto slot=[&](void *obj,std::size_t offset)->Address{
        Address vt=0,fn=0;
        if(!obj||!read(reinterpret_cast<Address>(obj),&vt,sizeof(vt))||!vt||!read(vt+offset,&fn,sizeof(fn))||!fn)return 0;
        MEMORY_BASIC_INFORMATION info{};
        if(!VirtualQuery(reinterpret_cast<void*>(fn),&info,sizeof(info))||info.State!=MEM_COMMIT||
           !(info.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY))||
           (info.Protect&PAGE_GUARD))return 0;
        return fn;
    };
    struct ContextOwner {
        void *Object=nullptr;NoArg End=nullptr,Release=nullptr,Pop=nullptr;IntArg Mode=nullptr;
        bool Begun=false,Pushed=false;
        ~ContextOwner(){if(Pushed){Mode(Object,10);Pop(Object);}if(Begun)End(Object);if(Object&&Release)Release(Object);}
    } ctx;
    if(draw) {
        // SetupCurrentView stores the view ID at 0xfe77c0. Only VIEW_MAIN=0.
        if(!match(0x34c926,{0x89,0x2d,0x94,0xae,0xc9,0x00})||
           !match(0x34c97e,{0x83,0xfd,0x01,0xba,0x0a,0x00,0x00,0x00})||
           !match(0x8e4840,{0x48,0x89,0x6c,0x24,0x18,0x57,0x41,0x56,0x41,0x57})||
           !match(0x8e48a9,{0x83,0x7f,0x38,0x00})||
           !match(0x8e4938,{0x41,0xff,0x52,0x48})||
           !match(0x8df741,{0x41,0x89,0x5f,0x38})||
           !match(0x8df75a,{0xc1,0xf8,0x02,0x41,0x89,0x47,0x30})||
           !match(0x8e1bd7,{0x0f,0x11,0x43,0x20,0xf3,0x0f,0x11,0x73,0x34})||
           !match(0x2dadaa,{0x48,0x8b,0x0d,0xc7,0xe8,0xeb,0x00})||
           !match(0x2dadbc,{0xff,0x90,0x10,0x03,0x00,0x00})||
           !match(0x2daf80,{0xff,0x90,0xa0,0x00,0x00,0x00})||
           !match(0x2daf98,{0xff,0x90,0xf8,0x00,0x00,0x00})||
           !match(0x2dafd4,{0xff,0x90,0xb0,0x00,0x00,0x00})||
           // Historical rendering must not feed the live manager's budget.
           !match(0x8e5d30,{0x44,0x01,0x81,0xe0,0x01,0,0,0x01,0x91,0xe4,0x01,0,0})||
           !match(0x8e5d3d,{0x81,0xb9,0xe4,0x01,0,0,0x50,0xc3,0,0,0x7e,0x07,0xc6,0x81,0xe8,0x01,0,0,0x01})||
           !match(0x8e0823,{0x41,0x01,0x90,0xe4,0x01,0,0,0x8d,0x0c,0x40,0x41,0x01,0x88,0xe0,0x01,0,0})||
           !match(0x8e0841,{0x41,0xc6,0x80,0xe8,0x01,0,0,0x01})||
           !match(0x8e4c02,{0x4d,0x89,0x88,0xe0,0x01,0,0,0xc3}))
            return fail("Native renderer/accounting ABI guard failed");
        int view=-1;
        if(!read(base+0xfe77c0,&view,sizeof(view))||view!=0)return result; // not the main view
        result.MainView=true;
        if(queued){
            if(MaterialSystem_IsImmediate()||!queued->Context||!queued->Draw)return fail("Native queued producer context changed.");
            context=queued->Context; // borrowed; outer verified queue scope owns it
        }else{
        if(!MaterialSystem_IsImmediate())return fail("Native particles need immediate rendering (mat_queue_mode 0)");
        Address materials=0;
        if(!read(base+0x1199678,&materials,sizeof(materials))||!materials)return fail("Native material system unavailable");
        const auto getter=slot(reinterpret_cast<void*>(materials),0x310);
        if(!getter)return fail("Native render context getter unavailable");
        context=reinterpret_cast<GetContext>(getter)(reinterpret_cast<void*>(materials));
        if(!context)return fail("Native render context unavailable");
        ctx.Object=context;
        ctx.Release=reinterpret_cast<NoArg>(slot(context,0x08));
        const auto begin=reinterpret_cast<NoArg>(slot(context,0x10));
        ctx.End=reinterpret_cast<NoArg>(slot(context,0x18));
        ctx.Mode=reinterpret_cast<IntArg>(slot(context,0xa0));
        const auto push=reinterpret_cast<NoArg>(slot(context,0xa8));
        ctx.Pop=reinterpret_cast<NoArg>(slot(context,0xb0));
        identity=reinterpret_cast<NoArg>(slot(context,0xf8));
        if(!ctx.Release||!begin||!ctx.End||!ctx.Mode||!push||!ctx.Pop||!identity)
            return fail("Native render context methods unavailable");
        begin(context);ctx.Begun=true;
        ctx.Mode(context,10);push(context);ctx.Pushed=true;identity(context);
        }
    }
    ChildIndex localChildren;
    std::vector<ReplayPrerequisite> localPrerequisites;
    if(prepared&&(!draw||!prepared->Matches(frame)))prepared=nullptr;
    if(prepared){
        if(!prepared->Valid())return fail("Recorded particle replay prerequisites invalid");
    }else{
        if(!BuildChildIndex(frame,localChildren))return fail("Recorded particle hierarchy invalid");
        if(draw&&!BuildReplayPrerequisites(frame,localPrerequisites))return fail("Recorded particle replay prerequisites invalid");
    }
    const auto &children=prepared?prepared->Children():localChildren;
    const auto &prerequisites=prepared?prepared->Prerequisites():localPrerequisites;
    // Scratch is shared across attempts. A generation marker distinguishes
    // bindings belonging to this tree from earlier successful/fallback trees.
    std::vector<unsigned char> gate(draw?frame.Collections.size():0);
    std::vector<std::size_t> bound(draw?frame.Collections.size():0);
    std::string firstFailure;
    std::set<Address> auditedDefinitions;
    std::set<std::uint32_t> rendererTargets,postTargets;
    // Only the existing warm-up audit reads material shape. This performs
    // no new native calls, retains no addresses and cannot authorize drawing.
    SurfaceAddress auditMaterialBase=0;
    const bool auditMaterialReady=auditRenderers&&SurfaceExactModule("materialsystem.dll",0x6ac56a08,0x141000,auditMaterialBase);
    const bool auditSpriteAbi=auditRenderers&&
        match(0x8f5a23,{0x49,0x8b,0x48,0x58})&&
        match(0x8f5a32,{0x41,0x80,0x7e,0x14,0})&&
        match(0x8f5a72,{0x41,0x8b,0x57,0x74})&&
        match(0x8e4920,{0x48,0x8b,0x82,0x48,0x03,0,0})&&
        match(0x8e4931,{0x4c,0x03,0x8f,0x78,0x22,0,0})&&
        match(0x8e497e,{0x48,0x8b,0x8f,0x88,0x27,0,0});
    if(auditSpriteAbi){
        const auto shapes=AuditRegisteredSpriteFactories(base,read,result.SpriteAudit.FactoryWitnessComplete);
        if(result.SpriteAudit.FactoryWitnessComplete){
            result.SpriteAudit.ObserveFactory(frame,shapes);
            // Run only in the existing immediate warm-up. Exact native
            // camera queries copy into owned buffers; no mesh or material calls.
            Address contextTable=0;
            if(auditMaterialReady&&read(reinterpret_cast<Address>(context),&contextTable,sizeof(contextTable))&&
               contextTable==auditMaterialBase+0xbcab0&&
               slot(context,0xf0)==auditMaterialBase+0x32aa0&&
               slot(context,0x4a0)==auditMaterialBase+0x33020&&
               slot(context,0x4a8)==auditMaterialBase+0x33060){
                Billboard::Camera camera;
                using MatrixGet=void(*)(void*,int,float*);
                using CameraGet=void(*)(void*,float*);
                using BasisGet=void(*)(void*,float*,float*,float*);
                Point right{},up{};
                reinterpret_cast<MatrixGet>(auditMaterialBase+0x32aa0)(context,0,camera.View.data());
                reinterpret_cast<CameraGet>(auditMaterialBase+0x33020)(context,camera.Origin.data());
                reinterpret_cast<BasisGet>(auditMaterialBase+0x33060)(context,camera.Forward.data(),right.data(),up.data());
                if(Billboard::CameraValid(camera)){
                    const auto begin=std::chrono::steady_clock::now();
                    std::vector<Billboard::Particle> particles;Billboard::Mesh mesh;
                    for(std::size_t i=0;i<frame.Collections.size();++i){
                        const auto &c=frame.Collections[i];if(!c.Active)continue;
                        const auto end=std::find(c.Name.begin(),c.Name.end(),'\0');
                        if(end==c.Name.end())continue;
                        const auto found=shapes.find(std::string(c.Name.begin(),end));
                        if(found==shapes.end()||!found->second.Narrow())continue;
                        if(!Billboard::Prepare(frame,i,particles)||!Billboard::Build(particles,camera,true,mesh)){
                            ++result.SpriteAudit.BillboardRejected;continue;
                        }
                        ++result.SpriteAudit.BillboardPrepared;
                        result.SpriteAudit.BillboardParticles+=mesh.Visible;
                        result.SpriteAudit.BillboardVertices+=mesh.Vertices.size();
                        result.SpriteAudit.BillboardIndices+=mesh.Indices.size();
                    }
                    result.SpriteAudit.BillboardMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
                }
            }
        }
    }
    bool listChanged=false;
    std::size_t queuedSkipped=0,queuedBudget=0,leafFactoriesAvoided=0,ownedLeaves=0,ownedParticles=0,ownedFallbacks=0;
    // Full factory lookup and comparator bodies verified against TF2 x64.
    // If any guard fails the original factory path is used unchanged.
    auto hashMatches=[&](Address rva,std::size_t bytes,std::uint64_t expected){
        std::array<unsigned char,0x200> data{};
        if(bytes>data.size()||!read(base+rva,data.data(),bytes))return false;
        std::uint64_t hash=14695981039346656037ULL;
        for(std::size_t i=0;i<bytes;++i)hash=(hash^data[i])*1099511628211ULL;
        return hash==expected;
    };
    const bool leafPreflight=queued&&fastReads&&queued->RejectLeaf&&
        hashMatches(0x8e0490,0xb9,0x4a9b3ebf66654523ULL)&&
        hashMatches(0x8e0e30,0xba,0x32b04de0d4629bc6ULL)&&
        hashMatches(0x92aa30,0x1a0,0x48c4b295de451a8bULL)&&
        hashMatches(0x919090,0xba,0x060dca4d1a373cd0ULL);
    // No definition address is retained across factory calls. Look up only
    // a leaf already rejected by the native path for this immutable sample.
    std::map<std::string,std::size_t> queuedReasons;
    // Only allocation capacity is reused between attempts in this callback.
    // Every native address and validation result is recomputed for the
    // freshly created object, never used after its owner is destroyed.
    RestorePlan scratchPlan;
    auto attempt=[&](std::size_t index,std::size_t)->bool {
        if(listChanged)return false;
        if(queued&&(result.Attempts>=256||result.Nodes>=128||result.Particles>=8192)){++queuedBudget;return false;}
        ++result.Attempts;
        const auto &old=frame.Collections[index];
        const auto nameEnd=std::find(old.Name.begin(),old.Name.end(),'\0');
        auto reject=[&](const std::string &why){++result.Rejected;if(firstFailure.empty())firstFailure=std::string(old.Name.begin(),nameEnd)+": "+why;return false;};
        if(draw&&prerequisites[index]!=ReplayPrerequisite::Ready){
            ++result.PreflightRejected;return reject(ReplayPrerequisiteReason(prerequisites[index]));
        }
        if(!old.Name[0]||nameEnd==old.Name.end())return reject("unnamed or unterminated definition");
#ifdef _MSC_VER
        region={};readRegion={}; // never reuse page permissions across native allocations
#endif
        if(leafPreflight&&queued->PriorLeafRejection&&old.Active&&children[index].empty()){
            const char *prior=queued->PriorLeafRejection(index);
            if(prior){
                const auto start=std::chrono::steady_clock::now();
                Address currentManager=0,currentDict=0;
                const auto def=read(base+0x10067e0,&currentManager,sizeof(currentManager))&&currentManager==manager&&
                    read(manager+0xe0,&currentDict,sizeof(currentDict))&&currentDict==dict?
                    FindQueuedDefinition(dict,old.Name,readDetached):0;
                const char *why=def?queued->RejectLeaf(def):nullptr;
                result.GateMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                if(why&&!std::strcmp(why,prior)){
                    ++leafFactoriesAvoided;++result.Rejected;
                    ++queuedSkipped;++queuedReasons[why];
                    return true; // an independently rejected leaf has no fallback descendants
                }
            }
        }
#ifdef _MSC_VER
        region={};readRegion={}; // the preceding lookup is not a detached allocation
#endif
        if(leafPreflight&&queued->HasOwnedLeaf&&queued->TryOwnedLeaf&&old.Active&&children[index].empty()&&
           result.Particles+old.Active<=8192&&queued->HasOwnedLeaf(index)){
            const auto start=std::chrono::steady_clock::now();
            Address currentManager=0,currentDict=0,head=0;
            const auto def=read(base+0x10067e0,&currentManager,sizeof(currentManager))&&currentManager==manager&&
                read(manager+0xe0,&currentDict,sizeof(currentDict))&&currentDict==dict&&
                read(base+Layout::Manager+Layout::RootHead,&head,sizeof(head))&&head==headBefore?
                FindQueuedDefinition(dict,old.Name,readDetached):0;
            std::string reason;
            const double drawBefore=queued->OwnedDrawMs?queued->OwnedDrawMs():0;
            const auto outcome=def?queued->TryOwnedLeaf(index,manager,def,reason):QueuedNativeOutcome::Skipped;
            const double drawAfter=queued->OwnedDrawMs?queued->OwnedDrawMs():0;
            const double total=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            const double preparation=(std::max)(0.0,total-(drawAfter-drawBefore));
            result.OwnedPreparationMs+=preparation;
            result.GateMs+=preparation;
            result.RenderMs+=drawAfter-drawBefore;
            const auto finishStart=std::chrono::steady_clock::now();
            if(queued->FinishTree)queued->FinishTree();
            result.RenderMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-finishStart).count();
            if(!read(base+Layout::Manager+Layout::RootHead,&head,sizeof(head))||head!=headBefore||
               outcome==QueuedNativeOutcome::Stop){
                ++result.CleanupFailures;listChanged=true;return reject("owned leaf producer lifecycle changed");
            }
            if(outcome==QueuedNativeOutcome::Invoked){
                ++ownedLeaves;ownedParticles+=old.Active;++result.Trees;++result.Nodes;result.Particles+=old.Active;
                return true;
            }
            ++ownedFallbacks;
        }
#ifdef _MSC_VER
        region={};readRegion={};
#endif
        const auto factoryStart=std::chrono::steady_clock::now();
        void *object=make(reinterpret_cast<void*>(manager),old.Name.data(),0.0f,1);
        result.FactoryMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-factoryStart).count();
        if(!object)return reject("factory returned null");
        bool ok=false;
        {
            struct Owner {void *Object;Destroy Destructor,Free;double &Ms;~Owner(){
                const auto start=std::chrono::steady_clock::now();Destructor(Object);Free(Object);
                Ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            }} owner{object,destruct,freeMemory,result.DestroyMs};
            const auto planStart=std::chrono::steady_clock::now();
            Address headDuring=0;
            auto &plan=scratchPlan;
            struct ClearPlan {RestorePlan &Plan;~ClearPlan(){Plan.Reset();}} clearPlan{plan};
            plan.Reset();
            if(!read(base+Layout::Manager+Layout::RootHead,&headDuring,sizeof(headDuring))||headDuring!=headBefore) {
                listChanged=true;plan.Error="registered effect list changed during factory call";
            } else plan=PlanDetached(frame,index,reinterpret_cast<Address>(object),readDetached,&children,std::move(plan));
            result.PlanMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-planStart).count();
            if(!plan.Error.empty())reject(plan.Error);
            else if(draw&&(plan.Missing||plan.ConstantDifferences))reject("missing attributes or differing shared constants");
            else {
                const auto copyStart=std::chrono::steady_clock::now();
                std::size_t copied=0;std::vector<std::uint32_t> verify;bool copyOk=true;
                for(const auto &op:plan.Copies) {
                    const auto n=std::size_t(op.Count)*sizeof(std::uint32_t);
                    if(!write(op.Destination,frame.Words.data()+op.Start,n)){copyOk=false;break;}
                    if(!draw) {
                        verify.resize(op.Count);
                        if(!read(op.Destination,verify.data(),n)||!std::equal(verify.begin(),verify.end(),frame.Words.begin()+op.Start)){copyOk=false;break;}
                    }
                    ++copied;
                }
                result.CopyMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-copyStart).count();
                if(!copyOk)reject("attribute copy failed");
                else if(!draw) {
                    result.Status=std::string(copied?"Detached attribute copy verified":"Detached probe inconclusive (no varying blocks copied)")+
                        "; nodes "+std::to_string(plan.Nodes)+", historical particles "+std::to_string(plan.Particles)+
                        ", varying blocks copied "+std::to_string(copied)+"/"+std::to_string(plan.Copies.size())+
                        ", constants compared "+std::to_string(plan.Constants)+", differing "+std::to_string(plan.ConstantDifferences)+
                        ", missing slots "+std::to_string(plan.Missing)+". No active counts changed; no native draw.";
                    ok=true;
                } else {
                    // Validate all render gates before activating anything. A
                    // parent with no material short-circuits recursive Render;
                    // submit renderable descendants below those gates separately.
                    const auto gateStart=std::chrono::steady_clock::now();
                    const auto generation=result.Attempts;
                    bool valid=true;
                    for(const auto &binding:plan.Bindings) {
                        const auto &c=frame.Collections[binding.Recorded];
                        const Address definition=binding.Definition;
                        Address material=0;unsigned char flag=0;
                        if(!c.HasTime||!std::isfinite(c.Time)||!definition||
                           !readDetached(definition+0x3fa,&flag,1)||!readDetached(definition+0x148,&material,sizeof(material))) {valid=false;break;}
                        gate[binding.Recorded]=(flag&1)&&material;
                        bound[binding.Recorded]=generation;
                        // Optional warm-up audit, never call unknown functions.
                        // Verified collection Render dispatch: def+0x268 array,
                        // def+0x278 count, renderer vtable+0x48; post at +0x2788.
                        if(auditRenderers&&auditedDefinitions.size()<512&&auditedDefinitions.insert(definition).second){
                            int count=0;Address array=0;
                            if(readDetached(definition+0x278,&count,sizeof(count))&&count>=0&&count<=128&&
                               readDetached(definition+0x268,&array,sizeof(array))&&(!count||array)){
                                for(int j=0;j<count;++j){
                                    Address object=0,table=0,target=0;
                                    if(readDetached(array+j*sizeof(Address),&object,sizeof(object))&&object&&
                                       readDetached(object,&table,sizeof(table))&&table&&readDetached(table+0x48,&target,sizeof(target))&&
                                       target>=base&&target-base<nt.OptionalHeader.SizeOfImage&&rendererTargets.size()<256)
                                        rendererTargets.insert(static_cast<std::uint32_t>(target-base));
                                }
                            }
                        }
                        if(auditRenderers){
                            Address post=0,table=0,target=0;
                            const bool knownPost=readDetached(binding.Native+0x2788,&post,sizeof(post));
                            if(knownPost&&post&&
                               readDetached(post,&table,sizeof(table))&&table&&readDetached(table+0x40,&target,sizeof(target))&&
                               target>=base&&target-base<nt.OptionalHeader.SizeOfImage&&postTargets.size()<256)
                                postTargets.insert(static_cast<std::uint32_t>(target-base));
                            if(c.Active){
                                int count=0,orientation=-1;Address array=0,object=0,vt=0,fn=0;
                                const bool sprite=auditSpriteAbi&&
                                    readDetached(definition+0x278,&count,sizeof(count))&&count==1&&
                                    readDetached(definition+0x268,&array,sizeof(array))&&array&&
                                    readDetached(array,&object,sizeof(object))&&object&&
                                    readDetached(object,&vt,sizeof(vt))&&vt==base+0xe0a2b8&&
                                    readDetached(vt+0x48,&fn,sizeof(fn))&&fn==base+0x8f5a00;
                                bool noAuxiliary=false;
                                if(sprite){
                                    int value=-1;
                                    if(readDetached(object+0x74,&value,sizeof(value)))orientation=value;
                                    Address offsets=0,offset=0,scratch=0;unsigned char flag=1;
                                    // Bound the private scratch offset for this diagnostic,
                                    // not as a claim of native allocation ownership.
                                    noAuxiliary=readDetached(definition+0x348,&offsets,sizeof(offsets))&&offsets&&
                                        readDetached(offsets,&offset,sizeof(offset))&&offset<=0x100000&&
                                        readDetached(binding.Native+0x2278,&scratch,sizeof(scratch))&&scratch>=0x10000&&
                                        scratch<=UINTPTR_MAX-offset-0x15&&
                                        readDetached(scratch+offset+0x14,&flag,1)&&flag==0;
                                }
                                result.SpriteAudit.Observe(c.Active,sprite,orientation,noAuxiliary,knownPost&&!post,
                                    sprite&&auditMaterialReady&&material&&SurfaceQueuedMaterialReady(material));
                            }
                        }
                    }
                    result.GateMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-gateStart).count();
                    // Always return active counters to their factory state before destruction.
                    // The restricted queued sprite operator consumes collection data on the
                    // producer; queue-owned mesh storage and pinned materials survive it.
                    struct ResetActive {
                        const RestorePlan &Plan;decltype(write) &Write;std::size_t &Failures;double &Ms;
                        std::size_t Touched=0;
                        ~ResetActive(){const auto start=std::chrono::steady_clock::now();const int zero=0;for(std::size_t i=0;i<Touched;++i){const auto &b=Plan.Bindings[i];
                            if(!Write(b.Native+Layout::Active,&zero,sizeof(zero)))++Failures;
                            if(!Write(b.Native+0x30,&zero,sizeof(zero)))++Failures;
                        }Ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();}
                    } reset{plan,write,result.CleanupFailures,result.ResetMs};
                    const auto activationStart=std::chrono::steady_clock::now();
                    if(valid)for(const auto &binding:plan.Bindings) {
                        const auto &c=frame.Collections[binding.Recorded];
                        const int active=static_cast<int>(c.Active),padded=(active+3)/4;
                        ++reset.Touched; // include a partially written binding
                        bool prefixOk=false;
                        if(fastMemory){
                            const auto prefix=ActivationPrefix(c.Time,active);
                            prefixOk=write(binding.Native+0x20,prefix.data(),sizeof(prefix));
                        }
                        if(!prefixOk){
                            const std::array<float,4> clock{c.Time,c.Time,c.Time,c.Time};
                            prefixOk=write(binding.Native+0x20,clock.data(),sizeof(clock))&&
                                write(binding.Native+Layout::Clock,&c.Time,sizeof(c.Time))&&
                                write(binding.Native+0x30,&padded,sizeof(padded));
                        }
                        if(!prefixOk||(c.HasStep&&(!std::isfinite(c.Step)||c.Step<0||c.Step>10000.f||
                            !write(binding.Native+0x3c,&c.Step,sizeof(c.Step))))||!write(binding.Native+Layout::Active,&active,sizeof(active))) {valid=false;break;}
                    }
                    result.ActivationMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-activationStart).count();
                    if(!valid)reject("native activation validation/write failed");
                    else if(queued){
                        // Do not invoke recursive Render: an unsupported child or
                        // post-render callback must not escape the audited path.
                        // Each active binding is considered exactly once. If the
                        // tree was restored, don't retry children after a partial draw.
                        const auto oldNodes=result.Nodes;
                        for(const auto &binding:plan.Bindings){
                            const auto &c=frame.Collections[binding.Recorded];
                            if(!c.Active)continue;
                            if(result.Nodes>=128||result.Particles+c.Active>8192){++queuedBudget;++result.Rejected;continue;}
                            if(!gate[binding.Recorded]){++queuedSkipped;++result.Rejected;++queuedReasons["no native material"];continue;}
                            const bool independentLeaf=binding.Recorded==index&&children[index].empty();
                            if(independentLeaf&&queued->BeforeOwnedLeaf){
                                const auto witnessStart=std::chrono::steady_clock::now();
                                queued->BeforeOwnedLeaf(index,binding,manager);
                                const double witnessMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-witnessStart).count();
                                result.OwnedWitnessMs+=witnessMs;result.GateMs+=witnessMs;
                            }
                            std::string reason;
                            const auto drawStart=std::chrono::steady_clock::now();
                            const auto outcome=queued->Draw(c,binding,reason);
                            result.RenderMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-drawStart).count();
                            if(outcome==QueuedNativeOutcome::Invoked){
                                ++result.Nodes;result.Particles+=c.Active;
                                if(binding.Recorded==index&&children[index].empty()){
                                    if(queued->ObserveLeafRejection)queued->ObserveLeafRejection(index,{});
                                    // Owned proof is finalized after the outcome below.
                                }
                            }
                            else{
                                ++queuedSkipped;++result.Rejected;++queuedReasons[reason.empty()?"unknown operator rejection":reason];
                                if(outcome==QueuedNativeOutcome::Skipped&&binding.Recorded==index&&children[index].empty()&&queued->ObserveLeafRejection)
                                    queued->ObserveLeafRejection(index,reason);
                            }
                            if(independentLeaf&&queued->ObserveOwnedLeaf){
                                const auto witnessStart=std::chrono::steady_clock::now();
                                queued->ObserveOwnedLeaf(index,binding,outcome==QueuedNativeOutcome::Invoked);
                                const double witnessMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-witnessStart).count();
                                result.OwnedWitnessMs+=witnessMs;result.GateMs+=witnessMs;
                            }
                            if(outcome==QueuedNativeOutcome::Stop){++result.CleanupFailures;listChanged=true;break;}
                        }
                        // Restore producer binding before reset/destruction
                        // or any subsequent native factory call, including
                        // an early Stop or partially submitted tree.
                        if(queued->FinishTree){
                            const auto finishStart=std::chrono::steady_clock::now();
                            queued->FinishTree();
                            result.RenderMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-finishStart).count();
                        }
                        if(result.Nodes!=oldNodes)++result.Trees;
                        ok=true;
                    }else {
                        std::size_t nodes=0,particles=0;
                        for(const auto &binding:plan.Bindings) {
                            const auto i=binding.Recorded;
                            if(!gate[i])continue;
                            const auto &c=frame.Collections[i];
                            if(c.Parent<0||bound[c.Parent]!=generation||!gate[c.Parent]) {
                                ctx.Mode(context,10);identity(context);
                                const auto drawStart=std::chrono::steady_clock::now();
                                render(reinterpret_cast<void*>(binding.Native),context,false,nullptr);
                                result.RenderMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-drawStart).count();
                            }
                            if(c.Active){++nodes;particles+=c.Active;}
                        }
                        ++result.Trees;result.Nodes+=nodes;result.Particles+=particles;ok=true;
                    }
                }
            }
        }
        if(result.CleanupFailures){listChanged=true;reject("native active count cleanup failed");ok=false;}
        Address headAfter=0;
        if(!read(base+Layout::Manager+Layout::RootHead,&headAfter,sizeof(headAfter))||headAfter!=headBefore) {
            listChanged=true;reject("registered effect list head changed");ok=false;
        }
        if(!draw)result.Status+=(listChanged?" Destroyed; WARNING: registered effect list head changed.":" Destroyed; registered effect list head unchanged.");
        return ok;
    };
    if(draw) {
        // Both the common counter helper and an inline native mesh path
        // write these nine bytes. Preserve the original live totals across
        // this synchronous immediate-only detached replay. No historical
        // manager pointer or accounting state survives the callback.
        GeometryAccounting before{},after{},verified{};
        if(!read(manager+0x1e0,before.data(),before.size())||!GeometryAccountingValid(before))
            return fail("Live particle geometry accounting unavailable");
        if(prepared)prepared->Walk(frame,attempt);else ReplayForest(frame,attempt,&children);
        Address currentManager=0;
        const bool accountingReadable=read(base+0x10067e0,&currentManager,sizeof(currentManager))&&currentManager==manager&&
            (MaterialSystem_IsImmediate()!=bool(queued))&&read(manager+0x1e0,after.data(),after.size());
        const auto action=accountingReadable?CompareGeometryAccounting(before,after):GeometryAccountingAction::Uncertain;
        if(action==GeometryAccountingAction::Restore){
            SIZE_T wrote=0;
            // Restore only the verified fields, not neighboring manager
            // state, and never use the detached fast-write shortcut here.
            if(WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(manager+0x1e0),before.data(),before.size(),&wrote)&&
               wrote==before.size()&&read(manager+0x1e0,verified.data(),verified.size())&&verified==before)
                result.GeometryAccountingRestored=true;
            else ++result.CleanupFailures;
        }else if(action==GeometryAccountingAction::Uncertain)++result.CleanupFailures;
        result.Status=queued?"Queued native particle operator replay: "+std::to_string(result.Nodes)+" collections / "+
            std::to_string(result.Particles)+" historical particles passed to native renderer (not pixel coverage); "+
            std::to_string(queuedSkipped)+" operator rejections, "+std::to_string(queuedBudget)+" budget exclusions; live isolation reported separately":
            "Native particle submissions (not pixel coverage)";
        result.Status+="; factories avoided by recorded preflight "+std::to_string(result.PreflightRejected);
        result.LeafFactoriesAvoided=leafFactoriesAvoided;
        result.OwnedLeaves=ownedLeaves;result.OwnedParticles=ownedParticles;result.OwnedFallbacks=ownedFallbacks;
        if(queued)result.Status+="; read-only factory dictionary ABI "+std::string(leafPreflight?"verified":"off or unavailable")+
            "; rejected leaf factories avoided "+std::to_string(leafFactoriesAvoided)+
            "; owned leaf factories avoided/particles/fallbacks "+std::to_string(ownedLeaves)+"/"+
            std::to_string(ownedParticles)+"/"+std::to_string(ownedFallbacks);
        if(queued)for(const auto &reason:queuedReasons)result.Status+="; "+reason.first+" "+std::to_string(reason.second);
        if(action==GeometryAccountingAction::Uncertain)result.Status+="; WARNING: live geometry accounting changed unexpectedly; not overwritten";
        else if(action==GeometryAccountingAction::Restore)result.Status+=result.GeometryAccountingRestored?"; live geometry accounting restored":"; WARNING: live geometry accounting restoration failed";
        if(listChanged)result.Status+="; WARNING: native lifecycle guard stopped replay";
        if(!firstFailure.empty())result.Status+="; first rejected tree: "+firstFailure;
        if(auditRenderers){
            result.RendererTargets.assign(rendererTargets.begin(),rendererTargets.end());
            result.PostRenderTargets.assign(postTargets.begin(),postTargets.end());
        }
    } else {
        if(!attempt(probeIndex,frame.Collections[probeIndex].Active)&&!firstFailure.empty())
            result.Status=firstFailure+result.Status;
    }
    return result;
#else
    return fail("Native particles require exact TF2 x64 build");
#endif
}
std::string Mirv_Tf2_ProbeDetachedParticles(const advancedfx::NativeParticles::Frame &frame,std::size_t index)
{
    return SceneNativeParticleOperation(frame,index,false).Status;
}
// Shared exact queue/material ABI preflight. The old independent billboard
// renderer remains a separate comparison path; nativeDetached uses the
// original factory and the actual client sprite operator instead.
advancedfx::NativeParticles::ReplayResult Mirv_Tf2_RenderQueuedBillboards(const std::shared_ptr<const advancedfx::NativeParticles::Frame> &sample,bool nativeDetached,bool fastMemory,bool fastReads,const advancedfx::NativeParticles::ReplayPreparation *prepared)
{
    using namespace advancedfx::NativeParticles;
    ReplayResult result;
    if(!sample){result.Status="No retained appearance sample for queued billboard overlay.";return result;}
    const auto &frame=*sample;
    auto fail=[&](const char *why){result.Status=why;return result;};
#ifdef _WIN64
    if(!frame.Complete||!frame.Appearance||!Mirv_Tf2_SceneStationaryReady()||
       MaterialSystem_IsImmediate()||!MaterialSystem_CanExecuteOnRenderThread())
        return fail("Queued billboard overlay requires complete appearance, stationary TF2 x64 and actual queued rendering.");
    if(Mirv_Tf2_SceneRenderViewId()!=0)return result;
    result.MainView=true;
    SurfaceAddress client=0,ms=0,shader=0,shaderVk=0,materials=0,globalMaterials=0,vt=0,fn=0,api=0;
    SurfaceAddress vertexStrideFn=0;
    const char *shaderBackend=nullptr;
    std::string instructionFailure;
    auto guardedMatch=[&](SurfaceAddress base,SurfaceAddress rva,std::initializer_list<unsigned char> bytes){
        if(SurfaceMatch(base,rva,bytes))return true;
        char message[96]{};
        const char *module=base==client?"client.dll":base==ms?"materialsystem.dll":base==shaderVk?"shaderapivk.dll":"shaderapidx9.dll";
        std::snprintf(message,sizeof(message)," [%s+0x%llx]",module,static_cast<unsigned long long>(rva));
        instructionFailure=message;return false;
    };
    auto guardFail=[&](const char *why){result.Status=std::string(why)+instructionFailure;return result;};
    auto exactModule=[&](const char *name,DWORD stamp,DWORD size,SurfaceAddress &base){
        if(SurfaceExactModule(name,stamp,size,base))return true;
        instructionFailure=std::string(" [module identity: ")+name+"]";return false;
    };
    // Never relax pointer identity. Report precisely which live read or
    // comparison failed and the observed module-relative identity (not ASLR).
    auto pointerLabel=[&](SurfaceAddress ptr){
        if(!ptr)return std::string("null");
        const std::pair<SurfaceAddress,const char *> modules[]={{client,"client.dll"},{ms,"materialsystem.dll"},{shader,"shaderapidx9.dll"},{shaderVk,"shaderapivk.dll"}};
        const SurfaceAddress sizes[]={0x133a000,0x141000,0xdb000,0xd7000};
        for(unsigned i=0;i<4;++i)if(modules[i].first&&ptr>=modules[i].first&&ptr-modules[i].first<sizes[i]){
            char buf[96]{};std::snprintf(buf,sizeof(buf),"%s+0x%llx",modules[i].second,static_cast<unsigned long long>(ptr-modules[i].first));
            return std::string(buf);
        }
        HMODULE other=nullptr;
        if(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCSTR>(ptr),&other)){
            char path[MAX_PATH]{};
            const DWORD n=GetModuleFileNameA(other,path,MAX_PATH);
            if(n&&n<MAX_PATH){
                const char *name=path;for(const char *p=path;*p;++p)if(*p=='\\'||*p=='/')name=p+1;
                char label[128]{};std::snprintf(label,sizeof(label),"%s+0x%llx (unaudited)",name,
                    static_cast<unsigned long long>(ptr-reinterpret_cast<SurfaceAddress>(other)));
                return std::string(label);
            }
        }
        return std::string("outside loaded image modules");
    };
    auto readPointer=[&](SurfaceAddress address,SurfaceAddress &out,const char *label){
        if(SurfaceGet(address,out)&&out)return true;
        instructionFailure=std::string(" [")+label+": unreadable or null]";return false;
    };
    auto identity=[&](SurfaceAddress address,SurfaceAddress &out,SurfaceAddress expected,const char *label){
        if(!readPointer(address,out,label))return false;
        if(out==expected)return true;
        instructionFailure=std::string(" [")+label+": expected "+pointerLabel(expected)+", observed "+pointerLabel(out)+"]";return false;
    };
    if(!exactModule("client.dll",0x6ad26f17,0x133a000,client)||
       !exactModule("materialsystem.dll",0x6ac56a08,0x141000,ms)||
       !guardedMatch(client,0x8e1510,{0xf6,0x81,0xfa,0x03,0,0,0x01,0x75,0x03,0x33,0xc0,0xc3,0x48,0x8b,0x81,0x48,0x01,0,0,0xc3})||
       !guardedMatch(client,0x8f5950,{0x33,0xc0,0x49,0x89,0,0x8b,0x41,0x60,0xc1,0xe8,0x1f,0x34,1,0x41,0x88,0x40,0x14})||
       !guardedMatch(client,0x8fab1e,{0xf3,0x44,0x0f,0x10,0x4b,0x10})||
       !guardedMatch(client,0x8e4938,{0x41,0xff,0x52,0x48})||
       !guardedMatch(client,0x8f5b23,{0xe8,0x98,0x4f,0,0})||
       !readPointer(client+0x1199678,materials,"client material system global +0x1199678")||
       !identity(ms+0x112068,globalMaterials,materials,"material system global +0x112068 vs client interface")||
       !identity(materials,vt,ms+0xb7470,"material system vtable")||
       !identity(vt+0x310,fn,ms+0x16c20,"material system GetRenderContext slot +0x310")||
       !guardedMatch(ms,0x16c20,{0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x20})||
       !readPointer(ms+0x107248,api,"shader API global +0x107248"))
        return guardFail("Queued billboard module/material lifetime ABI guard failed.");
    // Identify the live ShaderApi030 instance using the audited device
    // factory's active object global, not the storage address of its vtable.
    // A copied vtable is permitted only if every required slot still points
    // to the exact verified implementation for the same backend.
    if(!SurfaceExactModule("shaderapidx9.dll",0x6ac412f6,0xdb000,shader))shader=0;
    if(!SurfaceExactModule("shaderapivk.dll",0x6ac412f6,0xd7000,shaderVk))shaderVk=0;
    if(!readPointer(api,vt,"ShaderApi030 vtable"))
        return guardFail("Queued billboard shader ABI guard failed.");
    // materialsystem's factory call for the literal ShaderApi030 interface.
    if(!guardedMatch(ms,0x127f5,{0x33,0xd2,0x48,0x8d,0x0d,0xea,0x57,0x0a,0,0xff,0x93,0x28,0x2f,0,0,0x48,0x89,0x05,0x3d,0x4a,0x0f,0}))
        return guardFail("Queued billboard shader factory call identity failed.");
    Address dx9Active=0,vkActive=0;
    const bool dx9Factory=shader&&guardedMatch(shader,0x2801d,{0x48,0x8d,0x15,0x2c,0x4b,0x05,0,0x48,0x8b,0xcf,0xe8,0xb4,0x7c,0x01,0,0x85,0xc0,0x75,0x12,0x48,0x8b,0x05,0x31,0xe5,0x07,0})&&SurfaceGet(shader+0xa6568,dx9Active);
    const bool vkFactory=shaderVk&&guardedMatch(shaderVk,0x27f1d,{0x48,0x8d,0x15,0xac,0x1b,0x05,0,0x48,0x8b,0xcf,0xe8,0x74,0x77,0x01,0,0x85,0xc0,0x75,0x12,0x48,0x8b,0x05,0xf1,0xa5,0x07,0})&&SurfaceGet(shaderVk+0xa2528,vkActive);
    const int backendOwner=Billboard::ShaderFactoryOwner(api,dx9Factory?dx9Active:0,vkFactory?vkActive:0);
    const bool dx9Owner=backendOwner==1,vkOwner=backendOwner==2;
    if(!backendOwner){
        instructionFailure=" [ShaderApi030 factory owner ambiguous or mismatched"+std::string("")+"; live table "+pointerLabel(vt)+"; DX9 active "+pointerLabel(dx9Active)+"; Vulkan active "+pointerLabel(vkActive)+"]";
        return guardFail("Queued billboard shader ABI guard failed.");
    }
    instructionFailure.clear();
    const bool copiedShaderTable=dx9Owner?vt!=shader+0x7cce8:vt!=shaderVk+0x79c68;
    if(dx9Owner){
        shaderBackend="shaderapidx9.dll";
        if(!identity(vt+0x6d8,fn,shader+0x17250,"shader vertex description slot +0x6d8")||
           !identity(vt+0x820,fn,shader+0x25dd0,"shader vertex stride slot +0x820")||
           !identity(vt+0x590,fn,shader+0x1b940,"shader vertex capacity slot +0x590")||
           !guardedMatch(shader,0x1b940,{0x8b,0x81,0xe8,0x2d,0,0,0xc3})||
           !guardedMatch(shader,0x25dd0,{0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0xda,0xe8,0x42,0x94,0xfe,0xff})||
           !guardedMatch(shader,0xf220,{0x48,0x8d,0x05,0x59,0x27,0x09,0,0xc3})||
           !guardedMatch(shader,0x25dec,{0x49,0xff,0xa0,0,0x01,0,0})||
           !guardedMatch(shader,0xa5a0,{0x48,0x89,0x53,0x58})||
           !guardedMatch(shader,0xa6c0,{0x48,0x89,0x43,0x78})||
           !guardedMatch(shader,0xa74e,{0x48,0x89,0x06})||
           !guardedMatch(shader,0xa922,{0x44,0x89,0x4b,0x48}))
            return guardFail("Queued billboard DX9 shader ABI guard failed.");
        vertexStrideFn=shader+0x25dd0;
    }else if(vkOwner){
        shaderBackend="shaderapivk.dll";
        if(!identity(vt+0x6d8,fn,shaderVk+0x17200,"Vulkan vertex description slot +0x6d8")||
           !identity(vt+0x820,fn,shaderVk+0x25d60,"Vulkan vertex stride slot +0x820")||
           !identity(vt+0x590,fn,shaderVk+0x1b8f0,"Vulkan vertex capacity slot +0x590")||
           !guardedMatch(shaderVk,0x1b8f0,{0x8b,0x81,0xe8,0x2d,0,0,0xc3})||
           !guardedMatch(shaderVk,0x25d60,{0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0xda,0xe8,0x62,0x94,0xfe,0xff})||
           !guardedMatch(shaderVk,0xf1d0,{0x48,0x8d,0x05,0x69,0xe7,0x08,0,0xc3})||
           !guardedMatch(shaderVk,0x25d7c,{0x49,0xff,0xa0,0,0x01,0,0})||
           !guardedMatch(shaderVk,0xa550,{0x48,0x89,0x53,0x58})||
           !guardedMatch(shaderVk,0xa670,{0x48,0x89,0x43,0x78})||
           !guardedMatch(shaderVk,0xa6fe,{0x48,0x89,0x06})||
           !guardedMatch(shaderVk,0xa8d2,{0x44,0x89,0x4b,0x48}))
            return guardFail("Queued billboard Vulkan shader ABI guard failed.");
        vertexStrideFn=shaderVk+0x25d60;
    }
    // Both verified shader helpers dispatch through the mesh manager singleton.
    // Check its live description and stride targets before entering any mesh code.
    const Address meshManager=dx9Owner?shader+0xa1980:shaderVk+0x9d940;
    Address managerTable=0;
    if(!readPointer(meshManager,managerTable,"shader mesh manager vtable")||
       !identity(managerTable+0xf0,fn,dx9Owner?shader+0xa530:shaderVk+0xa4e0,"mesh manager vertex description")||
       !identity(managerTable+0x100,fn,dx9Owner?shader+0x11e20:shaderVk+0x11dd0,"mesh manager vertex stride"))
        return guardFail("Queued billboard shader mesh manager ABI guard failed.");
    if(
       !guardedMatch(ms,0x7a30,{0xf0,0xff,0x41,0x24,0xc3})||
       !guardedMatch(ms,0x6550,{0xf0,0xff,0x49,0x24,0xc3})||
       !guardedMatch(ms,0x7710,{0x48,0x8d,0x81,0xd0,0,0,0,0xc3})||
       !guardedMatch(ms,0x7720,{0x48,0x8b,0xc1,0xc3})||
       !guardedMatch(ms,0x78f0,{0x48,0x8b,0x41,0x68,0xc3})||
       !guardedMatch(ms,0x2c4b0,{0x8b,0x81,0x2c,0x03,0,0,0xc3})||
       !guardedMatch(ms,0xae60,{0xff,0x41,0x20,0x48,0x8b,0x49,0x08,0x48,0x8b,0x01,0x48,0xff,0x60,0x60})||
       !guardedMatch(ms,0xaada,{0xff,0x49,0x20})||
       !guardedMatch(ms,0xaaf6,{0xff,0x92,0x98,0x04,0,0})||
       !guardedMatch(ms,0xab3f,{0x48,0x89,0x5a,0x28})||
       !guardedMatch(ms,0xab69,{0x48,0xff,0x20}))
        return guardFail("Queued billboard module/material lifetime ABI guard failed.");
    const auto start=std::chrono::steady_clock::now();
    Billboard::NativeListFunctions nativeList;
    const bool nativeListVerified=!nativeDetached&&SceneNativeListFunctions(client,nativeList);
    Billboard::NativeRotationFunctions nativeRotation;
    const bool nativeRotationVerified=!nativeDetached&&SceneNativeRotationFunctions(client,nativeRotation);
    std::set<std::string> wanted;
    std::size_t recordedCandidates=0,recordedParticles=0;
    std::map<std::string,Address> loadedMaterials;
    if(!nativeDetached){
        for(const auto &c:frame.Collections)if(c.Active&&c.Sprite.Ready()){
            wanted.insert(c.Sprite.Material);++recordedCandidates;recordedParticles+=c.Active;
        }
        if(wanted.empty())return fail("No historical ordinary CPU sprite render contracts; live effects retained.");
        if(!SceneParticleLoadedMaterials(ms,materials,wanted,loadedMaterials))
            return fail("Queued historical material dictionary unavailable.");
        if(loadedMaterials.empty())return fail("No captured sprite materials are currently loaded; live effects retained.");
    }
    result.GateMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();

    using NoArg=void(*)(void*);using Getter=void*(*)(void*);
    using MatrixGet=void(*)(void*,int,float*);
    using OriginGet=void(*)(void*,float*);
    using BasisGet=void(*)(void*,float*,float*,float*);
    using Bind=void(*)(void*,void*,void*);
    using Dynamic=void*(*)(void*,bool,void*,void*,void*);
    using Mode=void(*)(void*,int);
    using Lock=void(*)(void*,int,int,void*);
    using Draw=void(*)(void*,int,int);
    using VertexSize=int(*)(void*,std::uint64_t);
    auto *context=reinterpret_cast<Getter>(ms+0x16c20)(reinterpret_cast<void*>(materials));
    if(!context)return fail("Queued billboard context unavailable.");
    const Address ctx=reinterpret_cast<Address>(context);
    struct ContextOwner {
        void *Object;NoArg Release=nullptr,End=nullptr;bool Begun=false;
        ~ContextOwner(){if(Begun)End(Object);if(Release)Release(Object);}
    } owner{context};
    // Release is independently validated even if a later context guard fails.
    if(SurfaceGet(ctx,vt)&&(vt==ms+0xb6c28||vt==ms+0xbcab0)&&SurfaceGet(vt+8,fn)&&fn==ms+0x1ac20)
        owner.Release=reinterpret_cast<NoArg>(fn);
    if(!owner.Release||!SurfaceQueuedContext(context)||!SurfaceQueuedMeshIdle(ms,context))
        return fail("Queued billboard context/idle mesh guard failed.");
    const std::pair<unsigned,Address> contextSlots[]={{0x10,0x2a940},{0x18,0x2ba90},{0x48,0x2a9d0},
        {0xf0,0x32b40},{0x1c0,0x2c4c0},{0x410,0x2c750},{0x418,0x16a60},{0x4a0,0x33020},{0x4a8,0x33060},{0x548,0x2c4b0},{0x660,0x77c0}};
    for(const auto &s:contextSlots)if(!SurfaceGet(ms+0xb6c28+s.first,fn)||fn!=ms+s.second)
        return fail("Queued billboard context slot changed.");
    const std::pair<unsigned,Address> meshSlots[]={{0x58,0x2eac0},{0x68,0x2b510},{0x90,0x2cd30},{0xa8,0x2edf0},{0xc8,0x2ce20}};
    for(const auto &s:meshSlots)if(!SurfaceGet(ms+0xbb7d0+s.first,fn)||fn!=ms+s.second)
        return fail("Queued billboard mesh slot changed.");
    if(!guardedMatch(ms,0x2c53a,{0x48,0x8b,0x8e,0x10,0x03,0,0})||
       !guardedMatch(ms,0x2c557,{0xe8,0x44,0x11,0,0})||
       !guardedMatch(ms,0x2d7aa,{0x48,0x0f,0xba,0xf1,0x0a,0x48,0x89,0x0b})||
       !guardedMatch(ms,0x2c778,{0x48,0x0f,0xba,0xf2,0x0a})||
       !guardedMatch(ms,0x2cd6c,{0x44,0x0f,0xb7,0x41,0x68,0x48,0x8b,0x49,0x28,0xe8,0x56,0xd8,0xff,0xff})||
       !guardedMatch(ms,0x2cdb7,{0x48,0x8b,0x4f,0x28,0x8b,0xd6,0xe8,0x5e,0xd6,0xff,0xff,0x48,0x89,0x47,0x58})||
       !guardedMatch(ms,0x2cde2,{0x4d,0x89,0x1a})||
       !guardedMatch(ms,0x2df5a,{0x48,0x89,0x5f,0x30,0x48,0x8b,0x43,0x50,0x48,0x89,0x47,0x38,0x8b,0x43,0x60,0x89,0x47,0x40,0x44,0x89,0x77,0x44,0x48,0x8b,0x43,0x58})||
       !guardedMatch(ms,0x2df78,{0x8b,0x43,0x64,0x89,0x47,0x50,0xe8,0x3d,0xba,0xfd,0xff})||
       !guardedMatch(ms,0x2df88,{0x48,0xc7,0x43,0x50,0,0,0,0,0x48,0xc7,0x43,0x58,0,0,0,0})||
       !guardedMatch(ms,0x2b648,{0xe9,0x73,0xe3,0xfd,0xff})||
       !guardedMatch(ms,0x2ce4f,{0x48,0x89,0x79,0x58})||
       !guardedMatch(ms,0x2ce59,{0x48,0x89,0x79,0x50})||
       !guardedMatch(ms,0x2aaae,{0x48,0x89,0x7b,0x30,0x48,0x89,0x43,0x20,0x4c,0x89,0x73,0x38,0xe8,0x01,0xef,0xfd,0xff}))
        return guardFail("Queued billboard mesh ownership instruction guard failed.");

    int boneWeights=-1;
    if(!SurfaceGet(ctx+0x32c,boneWeights)||boneWeights!=0)
        return fail("Queued billboard requires zero active bone weights.");
    const auto getMatrix=reinterpret_cast<MatrixGet>(ms+0x32b40);
    Billboard::Camera camera;Point right{},up{};std::array<float,16> model{};
    getMatrix(context,0,camera.View.data());getMatrix(context,10,model.data());
    reinterpret_cast<OriginGet>(ms+0x33020)(context,camera.Origin.data());
    reinterpret_cast<BasisGet>(ms+0x33060)(context,camera.Forward.data(),right.data(),up.data());
    if(!Billboard::CameraValid(camera))return fail("Queued billboard camera transform unavailable.");
    for(unsigned i=0;i<16;++i)if(model[i]!=(i%5==0?1.f:0.f))
        return fail("Queued billboard requires an existing identity model matrix.");

    // The wrapper embedded at real+0xd0 keeps a producer-side reference
    // count and increments the real material atomically. Its own decrement
    // queues an ordered native real-material decrement after our mesh draw.
    struct Material {Address Real=0,Wrapper=0;std::uint64_t Format=0;};
    const char *materialReason="unknown";
    // Re-read live values for each operator, but avoid thousands of tiny
    // process-memory syscalls on the already verified producer path.
    // Permissions are scoped to one operator (including its final idle check);
    // no pointer, material result or permission survives into the next one.
    std::size_t operatorFastReads=0,operatorSystemReads=0,operatorReadFaults=0;
#if defined(_MSC_VER)
    std::array<SceneDetachedRegion,8> operatorRegions{};
    std::size_t operatorRegionNext=0;
#endif
    auto resetOperatorRegions=[&](){
#if defined(_MSC_VER)
        operatorRegions={};operatorRegionNext=0;
#endif
    };
    auto readOperator=[&](Address address,void *out,std::size_t size){
        if(!nativeDetached)return SurfaceRead(address,out,size);
#if defined(_MSC_VER)
        if(fastReads&&size&&address>=0x10000&&size<=UINTPTR_MAX-address){
            SceneDetachedRegion *region=nullptr;
            for(auto &entry:operatorRegions)if(address>=entry.Begin&&address+size<=entry.End){region=&entry;break;}
            if(!region)region=&operatorRegions[operatorRegionNext++%operatorRegions.size()];
            if(region->Allows(static_cast<std::uintptr_t>(address),size,false)){
                if(SceneCopyDetachedMemory(out,reinterpret_cast<const void*>(address),size)){++operatorFastReads;return true;}
                ++operatorReadFaults;resetOperatorRegions();
            }
        }
#endif
        ++operatorSystemReads;
        return SurfaceRead(address,out,size);
    };
    auto getOperator=[&](Address address,auto &value){return readOperator(address,&value,sizeof(value));};
    // Separate immutable module ABI from mutable material state. Re-reading
    // code bytes with ReadProcessMemory on every one of dozens of operators
    // adds kernel transitions with no new object validation. Only hoist
    // exact slots/signatures in committed read-only image pages, and only
    // for this producer view; otherwise retain every original narrow check.
    auto readOnlyImage=[&](Address address,std::size_t bytes){
        if(!bytes||address<ms||address>UINT64_MAX-bytes)return false;
        MEMORY_BASIC_INFORMATION info{};
        if(!VirtualQuery(reinterpret_cast<const void*>(address),&info,sizeof(info))||info.State!=MEM_COMMIT||
           info.Type!=MEM_IMAGE||reinterpret_cast<Address>(info.AllocationBase)!=ms||
           (info.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
        const auto protection=info.Protect&0xff;
        if(protection!=PAGE_READONLY&&protection!=PAGE_EXECUTE_READ)return false;
        const auto begin=reinterpret_cast<Address>(info.BaseAddress);
        return info.RegionSize<=UINT64_MAX-begin&&address>=begin&&address+bytes<=begin+info.RegionSize;
    };
    auto materialAbi=[&](){
        if(!nativeDetached||!fastReads)return false;
        const std::pair<Address,Address> slots[]={
            {0xb4ba0+0xa8,0xae40},{0xb4ec0+0xa8,0x79f0},{0xb4ec0+0x1c0,0x82d0},
            {0xb4ec0+0x2e8,0x7720},{0xb4ec0+0x2f0,0x7710},{0xb4ec0+0xa0,0x78f0},
            {0xb4ec0+0x60,0x7a30},{0xb4ec0+0x68,0x6550},{0xb4ba0+0x60,0xae60},{0xb4ba0+0x68,0xaad0},
            {0xb4ec0+0x178,0x6ca0},{0xb4ec0+0x198,0x8340},
            {0xb4ba0+0x178,0xac90},{0xb4ba0+0x198,0xae90}
        };
        for(const auto &slot:slots){
            Address target=0;
            if(!readOnlyImage(ms+slot.first,sizeof(target))||!SurfaceGet(ms+slot.first,target)||target!=ms+slot.second)return false;
        }
        return readOnlyImage(ms+0xae40,14)&&readOnlyImage(ms+0x7a12,7)&&readOnlyImage(ms+0x82d0,9)&&
            SurfaceMatch(ms,0xae40,{0x48,0x8b,0x49,0x08,0x48,0x8b,0x01,0x48,0xff,0xa0,0xa8,0,0,0})&&
            SurfaceMatch(ms,0x7a12,{0x83,0x7b,0x40,0,0x0f,0x9f,0xc0})&&
            SurfaceMatch(ms,0x82d0,{0x0f,0xb6,0x41,0x28,0xd0,0xe8,0x24,0x01,0xc3});
    };
    const bool staticMaterialAbi=materialAbi();
    std::size_t materialAbiHits=0;
    auto resolve=[&](Address ptr,Material &out,bool sprite){
        materialReason="ordinary precached proxy-free material";
        Address table=0,real=ptr,wrapper=0,back=0,func=0;
        if(!SurfaceQueuedMaterialReadyWithReader(ptr,getOperator,staticMaterialAbi?ms:0)||!getOperator(ptr,table))return false;
        if(staticMaterialAbi)++materialAbiHits;
        materialReason="real material identity";
        if(table==ms+0xb4ba0){if(!getOperator(ptr+8,real))return false;}
        if(real<0x10000||!getOperator(real,table)||table!=ms+0xb4ec0||
           (!staticMaterialAbi&&(!getOperator(table+0x2e8,func)||func!=ms+0x7720||
           !getOperator(table+0x2f0,func)||func!=ms+0x7710||
           !getOperator(table+0xa0,func)||func!=ms+0x78f0||
           !getOperator(table+0x60,func)||func!=ms+0x7a30||
           !getOperator(table+0x68,func)||func!=ms+0x6550)))return false;
        materialReason="native reference wrapper or precache state";
        wrapper=real+0xd0;
        // Zero wrapper references is valid if the real material is already
        // positively referenced. Increment is native and the embedded
        // wrapper cannot disappear independently of the real object.
        int realRefs=0,wrapperRefs=0;unsigned char flags=0;
        if(!getOperator(wrapper,table)||table!=ms+0xb4ba0||!getOperator(wrapper+8,back)||back!=real||
           (!staticMaterialAbi&&(!getOperator(table+0x60,func)||func!=ms+0xae60||
             !getOperator(table+0x68,func)||func!=ms+0xaad0))||
           !getOperator(real+0x24,realRefs)||realRefs<=0||realRefs>1000000||
           !getOperator(wrapper+0x20,wrapperRefs)||wrapperRefs<0||wrapperRefs>=1000000||
           !getOperator(real+0x28,flags)||!(flags&8))return false;
        materialReason="vertex format";
        std::uint64_t format=0;if(!getOperator(real+0x68,format))return false;
        if(sprite){
            // The native ordinary CPU branch tests shader flags2 bit 16.
            // Also exclude materials with orientation parameters entirely;
            // this experiment never invokes a shared material-variable setter.
            if(!Billboard::PackedStride(Billboard::DynamicFormat(format))){materialReason="unsupported recorded vertex format";return false;}
            materialReason="shader flags / variable layout";
            Address vars=0,flagVar=0;unsigned char count=0;std::uint32_t flags2=0;
            if(!getOperator(real+0x2a,count)||count<3||!getOperator(real+0x50,vars)||!vars||
               !getOperator(vars+0x10,flagVar)||!getOperator(flagVar,table)||table!=ms+0xba4b8||
               !getOperator(flagVar+0x10,flags2)||(flags2&0x10000u))return false;
            materialReason="orientation variable or unknown variable name";
            using Name=const char*(*)(void*);
            for(unsigned i=0;i<count;++i){
                Address var=0;std::uint16_t symbol=0;
                if(!getOperator(vars+8*i,var)||!getOperator(var,table)||table!=ms+0xba4b8||
                   !getOperator(table+8,func)||func!=ms+0x21020||!getOperator(var+0x26,symbol)||symbol==0xffff)return false;
                const auto name=reinterpret_cast<Name>(func)(reinterpret_cast<void*>(var));
                if(!name)return false;
                std::array<char,128> value{};
                const auto address=reinterpret_cast<Address>(name);
                if(address>UINT64_MAX-value.size())return false;
                if(!SurfaceRead(address,value.data(),value.size())){
                    for(unsigned j=0;j<value.size();++j){
                        if(!getOperator(address+j,value[j]))return false;
                        if(!value[j])break;
                    }
                }
                if(std::find(value.begin(),value.end(),'\0')==value.end()||
                    !_stricmp(value.data(),"$orientation")||!_stricmp(value.data(),"$orientationMatrix"))return false;
            }
        }
        out={real,wrapper,format};return true;
    };
    Address previous=0;
    Material original;
    resetOperatorRegions();
    if(!SurfaceGet(ctx+0x18,previous)||!resolve(previous,original,false))
        return fail((std::string("Queued billboard prior material is not safe to restore: ")+materialReason+".").c_str());
    auto inc=reinterpret_cast<NoArg>(ms+0xae60),dec=reinterpret_cast<NoArg>(ms+0xaad0);
    auto bind=reinterpret_cast<Bind>(ms+0x2a9d0);
    auto dynamic=reinterpret_cast<Dynamic>(ms+0x2c4c0);
    auto lockMesh=reinterpret_cast<Lock>(ms+0x2cd30),unlockMesh=reinterpret_cast<Lock>(ms+0x2edf0);
    auto discard=reinterpret_cast<NoArg>(ms+0x2ce20);
    auto drawMesh=reinterpret_cast<Draw>(ms+0x2b510);
    auto primitive=reinterpret_cast<Mode>(ms+0x2eac0);
    // Prepare only owned data before binding or locking. No native pointer
    // survives beyond this producer callback except via native queue calls.
    std::map<Address,Material> validated;
    // Vertex-size query depends on format, not individual sprite material.
    // Check against native shader layout before invoking mesh allocation.
    std::map<std::uint64_t,int> nativeVertexSizes;
    int vertexBufferBytes=0;
    if(!SurfaceGet(api+0x2de8,vertexBufferBytes)||vertexBufferBytes<=0||
       vertexBufferBytes>1024*1024*1024)
        return fail("Queued billboard dynamic vertex buffer capacity unavailable.");
    std::map<Address,std::string> rejectedMaterials;
    std::map<std::string,std::size_t> materialReasons;
    // The producer callback is engine-thread confined; use thread-local
    // owned memory rather than retaining any native resource between frames.
    static thread_local Billboard::MeshCache geometryCache;
    static thread_local QueuedInputMemo inputMemo;
    if(nativeDetached)inputMemo.Begin(sample);
    else geometryCache.Begin(sample);
    std::size_t decodeHits=0,meshHits=0,nativeLists=0,independentLists=0,nativeRotations=0;
    const auto begin=reinterpret_cast<NoArg>(ms+0x2a940);
    owner.End=reinterpret_cast<NoArg>(ms+0x2ba90);
    begin(context);owner.Begun=true;
    inc(reinterpret_cast<void*>(original.Wrapper));
    struct MaterialPin {
        Address Wrapper;NoArg Release;
        ~MaterialPin(){if(Wrapper)Release(reinterpret_cast<void*>(Wrapper));}
    } originalPin{original.Wrapper,dec};
    if(nativeDetached){
        // Native CPU and shader-expanded sprite branches both consume
        // collection arrays in their producer-side mesh builder. The verified
        // queued Lock/Unlock/Draw owns the staged bytes, not the collection.
        // Check the complete operator/CPU body and the native draw-list
        // wrapper, as well as the queued material-variable/matrix copy sites.
        auto hashMatches=[&](Address module,Address rva,std::size_t bytes,std::uint64_t expected){
            std::vector<unsigned char> data(bytes);
            if(!SurfaceRead(module+rva,data.data(),bytes))return false;
            std::uint64_t hash=14695981039346656037ULL;
            for(auto b:data)hash=(hash^b)*1099511628211ULL;
            return hash==expected;
        };
        const std::pair<unsigned,Address> extraSlots[]={{0xa0,0x2cf00},{0xa8,0x2de80},{0xb0,0x2de50},
            {0xf8,0x2cb70},{0x2b8,0x14af0},{0x2c0,0x2eeb0}};
        for(const auto &s:extraSlots)if(!SurfaceGet(ms+0xb6c28+s.first,fn)||fn!=ms+s.second)
            return fail("Queued native sprite context/matrix slot changed.");
        if(!hashMatches(client,0x8f5a00,0x822,0xf2f95bbf9cfb6ae0ULL)||
           !hashMatches(client,0x8faac0,0xc35,0x903e4be86bae55c7ULL)||
           !hashMatches(client,0x914ca0,0x3a0,0x89f234d83f24cac1ULL)||
           !hashMatches(client,0x8f5950,0x19,0x5c9dd72b6a6796dfULL)||
           !hashMatches(client,0x8fd510,0x65c,0x30425baa6e7e1bbbULL)||
           !hashMatches(client,0x8fe2c0,0xa39,0x1e26ca122c5866f7ULL)||
           !hashMatches(client,0x8faa30,0x90,0x6a49d2c7d712a9d1ULL)||
           !hashMatches(client,0x8dfef0,0xe4,0xcf8074ed3cd57942ULL)||
           !hashMatches(ms,0x21ce0,0x128,0xd0a87f2e79a8baa5ULL)||
           !hashMatches(ms,0x20c80,0x7a,0xfe364ba8f706b335ULL)||
           !hashMatches(ms,0x14af0,0x93,0xb3ead6497b314117ULL)||
           !hashMatches(ms,0x2eeb0,0xee,0x40500d09a311b60ULL))
            return fail("Queued native sprite producer ABI changed.");
        Billboard::NativeListFunctions verifiedList;
        if(!SceneNativeListFunctions(client,verifiedList))return fail("Queued native sprite draw-list ABI changed.");
        int previousMode=-1;
        if(!SurfaceGet(ctx+0x98,previousMode)||previousMode<0||previousMode>10)
            return fail("Queued native sprite prior matrix mode unavailable.");
        using Operator=void(*)(void*,void*,void*,void*);
        using FindVar=void*(*)(void*,const char*,unsigned*);
        using GetInt=int(*)(void*);
        using SetInt=void(*)(void*,int);
        using Gate=bool(*)(void*,void*,float*);
        const auto shouldRender=reinterpret_cast<Gate>(client+0x8dfef0);
        const auto renderSprite=reinterpret_cast<Operator>(client+0x8f5a00);
        const auto matrixMode=reinterpret_cast<Mode>(ms+0x2cf00);
        const auto getInt=reinterpret_cast<GetInt>(ms+0x20c80);
        const auto setInt=reinterpret_cast<SetInt>(ms+0x21ce0);
        // MatrixMode always updates the producer stack pointer and enqueues
        // a command, even for the current mode. Verify both bodies and the
        // original stack top before eliding identical state restores.
        Address previousStack=0;
        const bool stateBatch=fastReads&&
            hashMatches(ms,0x2cf00,0xb1,0x1af51a93ad5c868cULL)&&
            hashMatches(ms,0x33b60,0x2b,0x9a9f6d3bca2bf838ULL)&&
            hashMatches(ms,0x2a9d0,0x10c,0x70bcf3584017aa2bULL)&&
            SurfaceGet(ctx+0xa0,previousStack)&&previousStack>=0x10000;
        std::size_t matrixNoops=0,orientationNoops=0,deferredBinds=0,treeBinds=0;
        bool treeNeedsRestore=false;
        auto matrixUnchanged=[&](){
            int mode=-1;Address stack=0;
            return stateBatch&&!MaterialSystem_IsImmediate()&&
                getOperator(ctx+0x98,mode)&&mode==previousMode&&
                getOperator(ctx+0xa0,stack)&&stack==previousStack;
        };
        auto restoreMatrix=[&](){
            if(matrixUnchanged()){++matrixNoops;return;}
            matrixMode(context,previousMode);
        };
        auto restoreState=[&](bool defer){
            // All three verified operator bodies bind their own material
            // before geometry submission. Only defer a restore within the
            // same already activated tree and with a view-owned material pin.
            // On unexpected matrix changes, keep the original immediate
            // bind-then-matrix restore ordering rather than batching.
            if(defer&&matrixUnchanged()){
                treeNeedsRestore=true;++deferredBinds;++matrixNoops;return;
            }
            bind(context,reinterpret_cast<void*>(original.Real),nullptr);treeNeedsRestore=false;
            restoreMatrix();
        };
        auto finishTree=[&](){
            if(!treeNeedsRestore)return;
            bind(context,reinterpret_cast<void*>(original.Real),nullptr);
            treeNeedsRestore=false;++treeBinds;
            restoreMatrix();
        };
        const bool trailVerified=hashMatches(client,0x8f67f0,0x700,0x79de169a69cc118fULL)&&
            hashMatches(client,0x8fdb70,0x742,0x35b374644954f6eeULL);
        const bool ropeVerified=hashMatches(client,0x8f7370,0x590,0xb5e4930f96bb43c1ULL)&&
            hashMatches(client,0x8f72c0,0xb0,0x6b17351d6b456108ULL)&&
            hashMatches(client,0x8f8f00,0x9b0,0xb1dc5a141a6c2c36ULL);
        std::size_t cpuInvoked=0,shaderInvoked=0,orientationRestores=0,trailInvoked=0,trailParticles=0,ropeInvoked=0,ropeParticles=0;
        // Native FindVarFast validates the token's cached index and symbol
        // against the current material. Reuse this scalar only in the view.
        unsigned orientationToken=0;
        std::size_t recordedInputHits=0,recordedInputMisses=0;
        // A prior rejection only selects candidates for live negative
        // preflight. It is never sufficient to suppress a factory itself.
        struct LeafRejectionMemo {
            std::weak_ptr<const advancedfx::NativeParticles::Frame> Source;
            std::vector<unsigned char> Reasons;
            void Begin(const std::shared_ptr<const advancedfx::NativeParticles::Frame> &s){
                if(Source.lock()!=s){Source=s;Reasons.assign(s->Collections.size()<=Layout::MaxCollections?s->Collections.size():0,0);}
            }
            static const char *Name(unsigned reason){
                switch(reason){case 1:return "unsupported orientation";case 2:return "rope tessellation contract";
                    case 3:return "unsupported renderer or post callback";default:return nullptr;}
            }
            void Observe(std::size_t i,const std::string &reason){
                if(i>=Reasons.size())return;
                Reasons[i]=0;for(unsigned n=1;n<=3;++n)if(reason==Name(n)){Reasons[i]=static_cast<unsigned char>(n);break;}
            }
            const char *Get(std::size_t i)const{return i<Reasons.size()?Name(Reasons[i]):nullptr;}
        };
        static thread_local LeafRejectionMemo leafMemo;
        leafMemo.Begin(sample);
        double cpuSpriteMs=0,shaderSpriteMs=0,trailMs=0,ropeMs=0;
        // Pin each unique material once for this producer view, instead of
        // incrementing/decrementing for every collection. Native decrements
        // are enqueued after all draws and orientation restores, before the
        // completion marker. Never keep a material or collection across views.
        struct ViewMaterialPins {
            std::array<Address,128> Wrappers{};
            std::size_t Count=0,Hits=0,Added=0;
            NoArg Inc,Dec;
            bool Pin(Address wrapper){
                if(std::find(Wrappers.begin(),Wrappers.begin()+Count,wrapper)!=Wrappers.begin()+Count){++Hits;return true;}
                if(Count==Wrappers.size())return false;
                Inc(reinterpret_cast<void*>(wrapper));Wrappers[Count++]=wrapper;++Added;return true;
            }
            void Finish(){while(Count)Dec(reinterpret_cast<void*>(Wrappers[--Count]));}
            ~ViewMaterialPins(){Finish();}
        } pins{{},0,0,0,inc,dec};
        SceneQueuedNativeReplay experiment;
        experiment.Context=context;
        experiment.FinishTree=finishTree;
        experiment.PriorLeafRejection=[&](std::size_t i){return leafMemo.Get(i);};
        experiment.ObserveLeafRejection=[&](std::size_t i,const std::string &reason){leafMemo.Observe(i,reason);};
        experiment.RejectLeaf=[&](Address def)->const char *{
            resetOperatorRegions();
            int childCount=-1,count=-1;Address array=0,op=0,table=0,target=0;
            // Definition must itself be a leaf: never prune a hierarchy or
            // assume a missing child was irrelevant to a native factory.
            if(!getOperator(def+0x318,childCount)||childCount!=0||
               !getOperator(def+0x278,count)||count<0||count>128)return nullptr;
            unsigned char flags=0;Address materialPtr=0;
            if(!getOperator(def+0x3fa,flags)||!(flags&1)||
               !getOperator(def+0x148,materialPtr)||!materialPtr)return nullptr;
            if(count!=1)return "unsupported renderer or post callback";
            if(!getOperator(def+0x268,array)||!array||!getOperator(array,op)||!op||
               !getOperator(op,table)||!getOperator(table+0x48,target))return nullptr;
            if(table==client+0xe0a2b8&&target==client+0x8f5a00){
                int orientation=-1;
                if(!getOperator(op+0x74,orientation))return nullptr;
                if(!QueuedNativeSpriteOrientation(true,orientation))return "unsupported orientation";
                // Only a verified, already precached proxy-free material
                // can witness the CPU-vs-shader branch before construction.
                if(orientation!=0){
                    Material material;Address vars=0,flagVar=0;
                    unsigned char varsCount=0;std::uint32_t flags2=0;
                    if(resolve(materialPtr,material,false)&&getOperator(material.Real+0x2a,varsCount)&&varsCount>=3&&
                       getOperator(material.Real+0x50,vars)&&vars&&getOperator(vars+0x10,flagVar)&&
                       getOperator(flagVar,table)&&table==ms+0xba4b8&&getOperator(flagVar+0x10,flags2)&&
                       !QueuedNativeSpriteOrientation((flags2&0x10000u)!=0,orientation))return "unsupported orientation";
                }
                return nullptr;
            }
            if(trailVerified&&table==client+0xe0a408&&target==client+0x8f67f0)return nullptr;
            if(ropeVerified&&table==client+0xe0a558&&target==client+0x8f7370){
                int subdivisions=0;
                if(getOperator(op+0x38,subdivisions)&&(subdivisions<1||subdivisions>8))return "rope tessellation contract";
                return nullptr;
            }
            return "unsupported renderer or post callback";
        };
        experiment.Draw=[&](const Collection &historical,const RestoreBinding &binding,std::string &why){
            resetOperatorRegions();
            auto skip=[&](const char *s){why=s;return QueuedNativeOutcome::Skipped;};
            const auto node=binding.Native,def=binding.Definition;
            if(MaterialSystem_IsImmediate()||!SurfaceQueuedMeshIdleWithReader(ms,context,getOperator)){
                why="producer context or mesh changed";return QueuedNativeOutcome::Stop;
            }
            if(!historical.Active||historical.Active>Layout::MaxDetachedActive)return skip("active count");
            // One exact sprite renderer; no post callback or recursive call.
            int count=-1,orientation=-1;Address array=0,op=0,table=0,target=0,offsets=0,offset=0,scratch=0,scratchBytes=0,post=1,materialPtr=0,sheet=0;
            unsigned char aux=1,definitionFlags=0;
            if(!getOperator(def+0x278,count)||count!=1||!getOperator(def+0x268,array)||!array||
               !getOperator(array,op)||!op||!getOperator(op,table)||
               !getOperator(table+0x48,target)||!getOperator(node+0x2788,post)||post)
                return skip("unsupported renderer or post callback");
            const bool sprite=table==client+0xe0a2b8&&target==client+0x8f5a00;
            const bool trail=trailVerified&&table==client+0xe0a408&&target==client+0x8f67f0;
            const bool rope=ropeVerified&&table==client+0xe0a558&&target==client+0x8f7370;
            if(!sprite&&!trail&&!rope)return skip("unsupported renderer or post callback");
            int subdivisions=0;
            if(rope){
                if(!getOperator(table+0x58,target)||target!=client+0x8f8f00||
                   !getOperator(table+0x60,target)||target!=client+0x8f72c0||
                   !getOperator(op+0x38,subdivisions)||subdivisions<1||subdivisions>8)
                    return skip("rope tessellation contract");
                for(unsigned field:{0x3cu,0x40u,0x44u}){
                    float v=0;if(!getOperator(op+field,v)||!std::isfinite(v)||std::abs(v)>1e6f)return skip("invalid rope parameters");
                }
            }
            if(sprite&&!getOperator(op+0x74,orientation))return skip("missing sprite orientation");
            if(trail){
                for(unsigned field:{0x68u,0x6cu,0x70u,0x74u}){
                    float v=0;if(!getOperator(op+field,v)||!std::isfinite(v)||std::abs(v)>1e6f)return skip("invalid trail parameters");
                }
                float step=0;if(!historical.HasStep||!getOperator(node+0x3c,step)||step!=historical.Step)return skip("missing or invalid historical trail timestep");
            }
            if(!getOperator(def+0x218,scratchBytes)||scratchBytes>0x100000||
               !getOperator(def+0x348,offsets)||!offsets||!getOperator(offsets,offset)||
               offset>scratchBytes||scratch>UINT64_MAX-offset-0x40||!getOperator(node+0x2278,scratch)||!scratch||
               scratch>UINT64_MAX-offset-0x40)
                return skip("native renderer scratch");
            scratch+=offset;
            if(rope){
                if(scratchBytes-offset<std::size_t(subdivisions+1)*4)return skip("rope scratch size");
                for(int i=0;i<=subdivisions;++i){float v=0;if(!getOperator(scratch+4*i,v)||!std::isfinite(v)||v<0||v>1)return skip("rope scratch coefficients");}
            }else if(scratchBytes-offset<(trail?0x20u:0x15u)||!getOperator(scratch+(trail?0xc:0x14),aux)||aux)
                return skip("auxiliary control-point state");
            if(!getOperator(def+0x3fa,definitionFlags)||!(definitionFlags&1)||
               !getOperator(def+0x148,materialPtr)||!materialPtr||!getOperator(node+0x10,sheet))
                return skip("native material or sheet unavailable");
            Material material;
            if(!resolve(materialPtr,material,false)){why=materialReason;return QueuedNativeOutcome::Skipped;}
            // Use the native shader branch and format, not our PackedStride
            // allowlist. MaxVertices divides the audited native stride.
            Address vars=0,flagVar=0;unsigned char varsCount=0;std::uint32_t flags2=0;
            if(!getOperator(material.Real+0x2a,varsCount)||varsCount<3||
               !getOperator(material.Real+0x50,vars)||!vars||!getOperator(vars+0x10,flagVar)||
               !getOperator(flagVar,table)||table!=ms+0xba4b8||!getOperator(flagVar+0x10,flags2))
                return skip("shader flags");
            const bool shaderSprite=(flags2&0x10000u)!=0;
            if(trail&&shaderSprite)return skip("shader trail branch");
            if(rope&&(shaderSprite||sheet))return skip("shader or sheet rope branch");
            if(sprite&&!QueuedNativeSpriteOrientation(shaderSprite,orientation))return skip("unsupported orientation");
            if(!getOperator(materialPtr,table)||(table!=ms+0xb4ec0&&table!=ms+0xb4ba0)||
               (!staticMaterialAbi&&(!getOperator(table+0x178,target)||target!=ms+(table==ms+0xb4ec0?0x6ca0:0xac90)||
               !getOperator(table+0x198,target)||target!=ms+(table==ms+0xb4ec0?0x8340:0xae90))))
                return skip("native material operator slots");
            const auto meshFormat=Billboard::DynamicFormat(material.Format);
            if(!meshFormat)return skip("empty native vertex format");
            // Same verified format-dependent size query as the independent
            // mesh path; cache scalar sizes within this view only.
            int stride=0;
            const auto cachedSize=nativeVertexSizes.find(meshFormat);
            if(fastReads&&cachedSize!=nativeVertexSizes.end())stride=cachedSize->second;
            else{
                stride=reinterpret_cast<VertexSize>(vertexStrideFn)(reinterpret_cast<void*>(api),meshFormat);
                if(fastReads&&stride>0&&stride<=4096)nativeVertexSizes.emplace(meshFormat,stride);
            }
            if(stride<=0||stride>4096||vertexBufferBytes/stride<4)return skip("native mesh capacity");
            // PlanDetached has already validated all varying/constant buffers.
            // Check the subset the actual renderer reads, including finite
            // sequence and clock values before it indexes a native sheet.
            const auto inputKind=rope?QueuedInputKind::Rope:trail?(sheet?QueuedInputKind::TrailSheet:QueuedInputKind::Trail):
                shaderSprite?(sheet?QueuedInputKind::ShaderSpriteSheet:QueuedInputKind::ShaderSprite):
                (sheet?QueuedInputKind::CpuSpriteSheet:QueuedInputKind::CpuSprite);
            const auto inputs=inputMemo.Get(frame,binding.Recorded,inputKind);
            if(inputs.Hit)++recordedInputHits;else ++recordedInputMisses;
            if(!inputs.Valid)return skip(rope?"missing or invalid historical rope inputs":trail?"missing or invalid historical trail inputs":"missing or invalid historical sprite inputs");
            if(rope){
                using MaxVertices=int(*)(void*,void*);using MaxIndices=int(*)(void*);
                const int vertices=reinterpret_cast<MaxVertices>(ms+0x2c750)(context,reinterpret_cast<void*>(materialPtr));
                const int indices=reinterpret_cast<MaxIndices>(ms+0x16a60)(context);
                // The native count helper must be able to advance by at
                // least two points. Never invoke on a zero-sized chunk.
                if(vertices<subdivisions*4+2||indices<subdivisions*12)return skip("rope mesh capacity");
            }
            if(sheet){
                // Native sheets have at most 64 sequences. Validate the
                // selected sequence arrays against the actual detached sheet.
                // Their allocation is owned by the native particle manager.
                for(unsigned sequence=0;sequence<64;++sequence){
                    if(!(inputs.Sequences&(std::uint64_t(1)<<sequence)))continue;
                    Address samples=0;int sampleCount=0;unsigned char clamp=0;
                    if(!getOperator(sheet+8+8*sequence,samples)||!samples||
                       !getOperator(sheet+0x288+4*sequence,sampleCount)||sampleCount<=0||sampleCount>1024||
                       !getOperator(sheet+0x208+sequence,clamp)||clamp>1)return skip("native sheet sample layout");
                    std::array<unsigned char,0x44> last{};
                    if(!readOperator(samples+0x44*(sampleCount==1?0:1023),last.data(),last.size()))
                        return skip("native sheet sample allocation");
                }
            }
            // Match the ordinary collection Render operator-enable check.
            if(!shouldRender(reinterpret_cast<void*>(node),reinterpret_cast<void*>(op),nullptr))
                return skip("native operator disabled at historical time");
            // Pin real material through its queue-friendly native wrapper.
            // The queued decrement is ordered after all draws and variable
            // restores, including early exits below. Detached collections
            // themselves remain producer-owned and never enter the queue.
            const bool viewPinned=fastReads&&pins.Pin(material.Wrapper);
            if(!viewPinned)inc(reinterpret_cast<void*>(material.Wrapper));
            MaterialPin pin{viewPinned?Address(0):material.Wrapper,dec};
            struct RestoreBinding {
                decltype(restoreState) &Restore;bool Deferred;
                ~RestoreBinding(){Restore(Deferred);}
            } restore{restoreState,stateBatch&&viewPinned};
            if(rope){
                const auto nativeStart=std::chrono::steady_clock::now();
                reinterpret_cast<Operator>(client+0x8f7370)(reinterpret_cast<void*>(op),context,reinterpret_cast<void*>(node),reinterpret_cast<void*>(scratch));
                ropeMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-nativeStart).count();
                ++ropeInvoked;ropeParticles+=historical.Active;
                if(MaterialSystem_IsImmediate()||!SurfaceQueuedMeshIdleWithReader(ms,context,getOperator)){why="native rope left queue mesh busy";return QueuedNativeOutcome::Stop;}
                return QueuedNativeOutcome::Invoked;
            }
            if(trail){
                const auto nativeStart=std::chrono::steady_clock::now();
                reinterpret_cast<Operator>(client+0x8f67f0)(reinterpret_cast<void*>(op),context,reinterpret_cast<void*>(node),reinterpret_cast<void*>(scratch));
                trailMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-nativeStart).count();
                ++trailInvoked;trailParticles+=historical.Active;
                if(MaterialSystem_IsImmediate()||!SurfaceQueuedMeshIdleWithReader(ms,context,getOperator)){why="native trail left queue mesh busy";return QueuedNativeOutcome::Stop;}
                return QueuedNativeOutcome::Invoked;
            }
            unsigned token=0;
            auto *variable=reinterpret_cast<FindVar>(ms+0x6ca0)(reinterpret_cast<void*>(material.Real),"$orientation",fastReads?&orientationToken:&token);
            int oldOrientation=0;
            if(variable){
                const Address addr=reinterpret_cast<Address>(variable);
                unsigned char type=0;
                if(!getOperator(addr,table)||table!=ms+0xba4b8||!getOperator(addr+0x24,type)||
                   (type&0x8f)!=4||!getOperator(table+0x20,target)||target!=ms+0x21ce0||
                   !getOperator(table+0xd0,target)||target!=ms+0x20c80)
                    return skip("orientation variable not restorable integer");
                oldOrientation=getInt(variable);
            }
            struct RestoreOrientation {
                void *Variable;int Previous;SetInt Restore;bool Changed=false;
                ~RestoreOrientation(){if(Changed&&Variable)Restore(Variable,Previous);}
            } orientationScope{variable,oldOrientation,setInt};
            // Native RenderSprites performs the normal bind, orientation,
            // sorting, sheet evaluation and mesh construction. It may use
            // GPU-expanded vertex streams: we never synthesize those bytes.
            orientationScope.Changed=true;
            const auto nativeStart=std::chrono::steady_clock::now();
            renderSprite(reinterpret_cast<void*>(op),context,reinterpret_cast<void*>(node),reinterpret_cast<void*>(scratch));
            (shaderSprite?shaderSpriteMs:cpuSpriteMs)+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-nativeStart).count();
            if(variable){
                // Exact sprite body writes op+0x74 to $orientation; the
                // alternate matrix branch (orientation 2) is excluded.
                // A getter alone is NOT proof: queued variables can have
                // no producer shadow. Only elide an identical known write.
                if(stateBatch&&oldOrientation==orientation&&getInt(variable)==oldOrientation){
                    orientationScope.Changed=false;++orientationNoops;
                }else ++orientationRestores;
            }
            if(shaderSprite)++shaderInvoked;else ++cpuInvoked;
            if(MaterialSystem_IsImmediate()||!SurfaceQueuedMeshIdleWithReader(ms,context,getOperator)){
                why="native sprite left queue mesh busy";return QueuedNativeOutcome::Stop;
            }
            return QueuedNativeOutcome::Invoked;
        };
        // The factory still provides the first successful observation. The
        // shape memo contains only scalar values for the immutable sample;
        // native definition, sheet, material and attribute pointers are
        // reacquired inside every individual producer callback.
        const int ownedMode=AfxHookSource::CameraOverlay::SceneOwnedParticleMode();
        const char *ownedAbiReason=!ownedMode?"disabled":!fastReads?"guarded reads disabled":"verified";
        auto ownedHash=[&](Address module,Address rva,std::size_t bytes,std::uint64_t expected,const char *label){
            if(hashMatches(module,rva,bytes,expected))return true;
            ownedAbiReason=label;return false;
        };
        const bool ownedAbi=ownedMode&&fastReads&&
            ownedHash(client,0x8dbdf0,0x23ad,0x27b780e95d3d5482ULL,"client base constructor 8dbdf0")&&
            ownedHash(client,0x8e16c0,0xb30,0xd931c3bd3f9429d7ULL,"client definition constructor 8e16c0")&&
            ownedHash(client,0x8e2aa0,0x4fa,0x3d613995cebcd6eaULL,"client attribute allocator 8e2aa0")&&
            ownedHash(client,0x621c0,3,0x69bc481c23de2d4dULL,"client no-op initializer 621c0")&&
            ownedHash(client,0x8f67c0,0x14,0x18fa4a594760c75aULL,"client trail initializer 8f67c0")&&
            ownedHash(client,0x8ded90,0x115,0x6c49a7a4be1ce533ULL,"client sheet dictionary 8ded90")&&
            ownedHash(client,0x92aa30,0x1a0,0x48c4b295de451a8bULL,"client symbol search 92aa30")&&
            ownedHash(client,0x919090,0xba,0x060dca4d1a373cd0ULL,"client name comparator 919090")&&
            ownedHash(ms,0x21020,0x77,0x5e06839669164183ULL,"material variable name 21020")&&
            ownedHash(ms,0xd660,9,0xb4d8c70dc1586c6dULL,"texture name d660")&&
            ownedHash(ms,0x76a70,0x77,0x1acafd2a2739b857ULL,"material symbol name 76a70")&&
            ownedHash(ms,0x3ac60,7,0xbc32d15ef85389cfULL,"texture flags 3ac60");
                struct OwnedWitness {bool Checked=false,Pending=false,Passed=false;OwnedRenderShape Shape;OwnedReason Reason=OwnedReason::None;};
        struct OwnedMemo {
            std::weak_ptr<const advancedfx::NativeParticles::Frame> Sample;
            std::vector<OwnedWitness> Witnesses;
            std::uint64_t Epoch=0;
            OwnedRenderProofCache Proofs;
        };
        static thread_local OwnedMemo ownedMemo;
        const auto proofEpoch=AfxHookSource::CameraOverlay::SceneParticleProofEpoch();
        if(ownedMemo.Epoch!=proofEpoch){
            ownedMemo.Sample.reset();ownedMemo.Witnesses.clear();ownedMemo.Epoch=proofEpoch;
        }
        ownedMemo.Proofs.Begin(proofEpoch);
        if(ownedMemo.Sample.lock()!=sample){
            ownedMemo.Sample=sample;ownedMemo.Witnesses.clear();
            if(ownedAbi&&frame.Collections.size()<=Layout::MaxCollections)ownedMemo.Witnesses.resize(frame.Collections.size());
        }else if(ownedAbi&&ownedMemo.Witnesses.empty()&&frame.Collections.size()<=Layout::MaxCollections)
            ownedMemo.Witnesses.resize(frame.Collections.size());
        std::size_t witnessChecks=0,witnessMatches=0,witnessRejected=0,proofHits=0,proofMisses=0;
        // No buffer allocations or native layout verification in mode 0.
        std::unique_ptr<OwnedRenderNode> ownedStorage;
        if(ownedAbi)ownedStorage=std::make_unique<OwnedRenderNode>();
        double ownedDrawMs=0;
        experiment.OwnedDrawMs=[&](){return ownedDrawMs;};
        auto copyName=[&](Address address,std::array<char,128> &name){
            if(address<0x10000||address>UINT64_MAX-name.size())return false;
            if(!readOperator(address,name.data(),name.size())){
                name.fill(0);
                for(std::size_t i=0;i<name.size();++i){
                    if(!getOperator(address+i,name[i]))return false;
                    if(!name[i])break;
                }
            }
            return name[0]&&std::find(name.begin(),name.end(),'\0')!=name.end();
        };
        // Only use already resolved texture variables. In particular the
        // queued shadow slot or a not-yet-cached sheet must take the factory.
        // The material-var symbol table is global, but retain only this
        // scalar during the current producer view. Still validate the
        // matched var's exact name, texture, ownership and sheet each time.
        std::uint16_t baseTextureSymbol=0xffff;
        auto currentSheet=[&](Address manager,const Material &material,Address &sheet){
            sheet=0;unsigned char enabled=0;
            if(!getOperator(manager+0x1ae,enabled))return false;
            if(!enabled)return true;
            Address vars=0;unsigned char count=0;
            if(!getOperator(material.Real+0x2a,count)||!count||
               !getOperator(material.Real+0x50,vars)||!vars)return false;
            using Name=const char*(*)(void*);
            for(int i=int(count)-1;i>=0;--i){
                Address var=0,table=0,fn=0;std::uint16_t symbol=0;
                if(!getOperator(vars+8*i,var)||!var||!getOperator(var,table)||table!=ms+0xba4b8||
                   !getOperator(table+8,fn)||fn!=ms+0x21020||!getOperator(var+0x26,symbol)||symbol==0xffff)return false;
                if(baseTextureSymbol!=0xffff&&symbol!=baseTextureSymbol)continue;
                std::array<char,128> name{};
                if(!copyName(reinterpret_cast<Address>(reinterpret_cast<Name>(fn)(reinterpret_cast<void*>(var))),name))return false;
                if(_stricmp(name.data(),"$basetexture")){
                    if(baseTextureSymbol==symbol)return false;
                    continue;
                }
                baseTextureSymbol=symbol;
                unsigned char type=0,flags=0;Address owner=0,tag=0,shadowTag=0,texture=0;
                if(!getOperator(var+0x24,type)||(type&0xf)!=3||
                   !getOperator(var+0x28,owner)||owner!=material.Real||
                   !getOperator(var+0x38,tag)||!getOperator(ms+0xe7388,shadowTag)||
                   (!(type&0x80)&&tag==shadowTag)||
                   !getOperator(var+0x30,texture)||texture<0x10000||texture==UINT64_MAX||
                   !getOperator(texture,table)||table!=ms+0xbdef0||
                   !getOperator(table,fn)||fn!=ms+0xd660||
                   !getOperator(table+0x78,fn)||fn!=ms+0x3ac60||
                   !getOperator(texture+0x1c,flags))return false;
                if(flags&1)return true;
                std::array<char,128> textureName{};
                if(!copyName(reinterpret_cast<Address>(reinterpret_cast<Name>(ms+0xd660)(reinterpret_cast<void*>(texture))),textureName))return false;
                return ReadQueuedDictionaryValue(manager+0xe8,textureName,readOperator,sheet);
            }
            return false;
        };
        auto describeOwned=[&](Address def,Address manager,OwnedRenderShape &shape,Address &sheet,OwnedReason &reason){
            resetOperatorRegions();shape={};sheet=0;reason=OwnedReason::Definition;
            int children=-1,count=-1,maxAllowed=0,orientation=-1;
            Address array=0,op=0,table=0,target=0,materialPtr=0,scratchBytes=0,offsets=0,offset=0;
            std::uint32_t writeMask=0,readMask=0,initial=0,opFlags=0;
            unsigned char flags=0;
            if(!getOperator(def+0x318,children)||children!=0||!getOperator(def+0x278,count)||count!=1||
               !getOperator(def+0x268,array)||!array||!getOperator(array,op)||!op||
               !getOperator(op,table)||!getOperator(table+0x48,target)||
               !getOperator(def+0x3fa,flags)||!(flags&1)||!getOperator(def+0x148,materialPtr)||!materialPtr||
               !getOperator(def+0xc,writeMask)||!getOperator(def+0x10,readMask)||!getOperator(def+0x14,initial)||
               !getOperator(def+0x238,maxAllowed)||maxAllowed<=0||
               !getOperator(def+0x218,scratchBytes)||!scratchBytes||scratchBytes>65536||
               !getOperator(def+0x348,offsets)||!offsets||!getOperator(offsets,offset)||offset>scratchBytes||
               !getOperator(op+0x60,opFlags)||!(opFlags&0x80000000u)||
               !getOperator(op+0x38,shape.ZOffset)||!std::isfinite(shape.ZOffset))return false;
            reason=OwnedReason::Renderer;
            const bool sprite=table==client+0xe0a2b8&&target==client+0x8f5a00;
            const bool trail=trailVerified&&table==client+0xe0a408&&target==client+0x8f67f0;
            if(!sprite&&!trail)return false;
            reason=OwnedReason::Material;
            Material material;
            Address vars=0,flagVar=0;unsigned char varsCount=0;std::uint32_t flags2=0;
            if(!resolve(materialPtr,material,false)||!getOperator(material.Real+0x2a,varsCount)||varsCount<3||
               !getOperator(material.Real+0x50,vars)||!vars||!getOperator(vars+0x10,flagVar)||
               !getOperator(flagVar,table)||table!=ms+0xba4b8||!getOperator(flagVar+0x10,flags2))return false;
            if(sprite&&(!(flags2&0x10000u)||!getOperator(op+0x74,orientation)||!QueuedNativeSpriteOrientation(true,orientation)))return false;
            if(trail&&(flags2&0x10000u))return false;
            reason=OwnedReason::Initializer;
            // All six native initializer arrays must be understood, not
            // just the sole renderer. Other initializers must be exact no-ops.
            for(unsigned group=0;group<6;++group){
                Address list=0,slots=0;int size=0;
                if(!getOperator(def+0x248+0x20*group,list)||
                   !getOperator(def+0x258+0x20*group,size)||size<0||size>256)return false;
                shape.Initializers[group]=static_cast<unsigned>(size);
                if(!size)continue;
                if(!list||!getOperator(def+0x328+0x20*group,slots)||!slots)return false;
                for(int i=0;i<size;++i){
                    Address item=0,vt=0,init=0,where=0;
                    if(!getOperator(list+8*i,item)||!item||!getOperator(item,vt)||!getOperator(vt+0x10,init)||
                       !getOperator(slots+8*i,where)||where>scratchBytes)return false;
                    if(group==1&&i==0){
                        if(item!=op||where!=offset||init!=client+(trail?0x8f67c0:0x8f5950))return false;
                    }else if(init!=client+0x621c0)return false;
                }
            }
            shape.Varying=writeMask|readMask;shape.Initial=initial;
            shape.ReadMask=readMask;shape.WriteMask=writeMask;shape.OperatorFlags=opFlags;shape.Orientation=orientation;
            shape.MaxAllowed=(std::min)(maxAllowed,Layout::MaxDetachedActive);
            shape.ScratchBytes=static_cast<std::size_t>(scratchBytes);shape.ScratchOffset=static_cast<std::size_t>(offset);
            shape.Trail=trail;
            reason=OwnedReason::Sheet;
            if(!currentSheet(manager,material,sheet))return false;
            shape.Sheet=bool(sheet);reason=OwnedReason::None;return true;
        };
        std::array<std::size_t,static_cast<unsigned>(OwnedReason::Count)> fallbackReasons{};
        if(ownedAbi){
            // Require a pre-draw comparison as well as a successful native
            // submission and post-draw comparison. A previously unobserved
            // mutation must not be mistaken for constructor equivalence.
            experiment.BeforeOwnedLeaf=[&](std::size_t index,const RestoreBinding &binding,Address manager){
                if(index>=ownedMemo.Witnesses.size())return;
                auto &w=ownedMemo.Witnesses[index];if(w.Checked)return;
                w.Checked=w.Pending=true;++witnessChecks;Address sheet=0;
                if(!describeOwned(binding.Definition,manager,w.Shape,sheet,w.Reason))return;
                w.Reason=OwnedReason::Buffer;
                if(!ownedStorage->Build(frame,index,w.Shape,binding.Definition,sheet))return;
                w.Reason=OwnedReason::Before;
                if(ownedStorage->MatchesFactory(frame,index,w.Shape,binding.Native,readOperator))w.Reason=OwnedReason::None;
            };
            experiment.ObserveOwnedLeaf=[&](std::size_t index,const RestoreBinding &binding,bool invoked){
                if(index>=ownedMemo.Witnesses.size())return;
                auto &w=ownedMemo.Witnesses[index];if(!w.Pending)return;
                w.Pending=false;
                if(w.Reason==OwnedReason::None){
                    if(!invoked)w.Reason=OwnedReason::NotDrawn;
                    else if(!ownedStorage->MatchesFactory(frame,index,w.Shape,binding.Native,readOperator))
                        w.Reason=OwnedReason::After;
                }
                w.Passed=w.Reason==OwnedReason::None;
                ownedStorage->Clear();
                if(w.Passed){
                    ++witnessMatches;ownedMemo.Proofs.Remember(frame.Collections[index].Name,w.Shape);
                }else ++witnessRejected;
            };
            if(ownedMode==2){
                experiment.HasOwnedLeaf=[&](std::size_t index){
                    return index<ownedMemo.Witnesses.size()&&
                        (ownedMemo.Witnesses[index].Passed||(!ownedMemo.Witnesses[index].Checked&&
                          ownedMemo.Proofs.Has(frame.Collections[index].Name)));
                };
                experiment.TryOwnedLeaf=[&](std::size_t index,Address manager,Address def,std::string &reason){
                    auto fallback=[&](OwnedReason why){++fallbackReasons[static_cast<unsigned>(why)];return QueuedNativeOutcome::Skipped;};
                    OwnedRenderShape current;Address sheet=0;OwnedReason failure=OwnedReason::Definition;
                    if(index>=ownedMemo.Witnesses.size()||!describeOwned(def,manager,current,sheet,failure))
                        return fallback(failure);
                    const auto &w=ownedMemo.Witnesses[index];
                    const bool sampleMatch=w.Passed&&current==w.Shape;
                    if(!sampleMatch&&!ownedMemo.Proofs.Matches(frame.Collections[index].Name,current)){
                        ++proofMisses;return fallback(OwnedReason::Shape);
                    }
                    if(!sampleMatch)++proofHits;
                    // Require a fresh living owner of this definition and
                    // sheet. Compare constant lanes against the live owner's
                    // current constants, not historical pointer identity.
                    Address live=0,liveDef=0,liveSheet=0,prev=1;
                    if(!getOperator(def+0x150,live)||live<0x10000||
                       !getOperator(live+0x58,liveDef)||liveDef!=def||
                       !getOperator(live+0x2780,prev)||prev||
                       !getOperator(live+0x10,liveSheet)||liveSheet!=sheet)return fallback(OwnedReason::LiveOwner);
                    const auto &c=frame.Collections[index];
                    int liveCapacity=0,liveMax=0;
                    if(!getOperator(live+0x60,liveCapacity)||!getOperator(live+0x64,liveMax)||
                       liveMax!=current.MaxAllowed||liveCapacity!=((liveMax+3)/4)*4+4)
                        return fallback(OwnedReason::LiveLayout);
                    for(unsigned a=0;a<Layout::AttributeCount;++a){
                        const auto &b=c.Attributes[a];
                        Address ptr=0,stride=0;std::array<std::uint32_t,12> values{};
                        if(!getOperator(live+Layout::Xyz+a*8,ptr)||ptr<0x10000||
                           !getOperator(live+Layout::XyzStride+a*8,stride)||stride!=b.Stride)
                            return fallback(OwnedReason::LiveLayout);
                        if(b.Stride)continue;
                        if(b.Count>values.size()||b.Start>frame.Words.size()||b.Count>frame.Words.size()-b.Start||
                           !readOperator(ptr,values.data(),b.Count*sizeof(std::uint32_t))||
                           !std::equal(values.begin(),values.begin()+b.Count,frame.Words.begin()+b.Start))
                            return fallback(OwnedReason::Constant);
                    }
                    if(!ownedStorage->Build(frame,index,current,def,sheet))return fallback(OwnedReason::Buffer);
                    const auto start=std::chrono::steady_clock::now();
                    const auto outcome=experiment.Draw(c,{ownedStorage->Native(),index,def},reason);
                    ownedDrawMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                    ownedStorage->Clear();
                    if(outcome==QueuedNativeOutcome::Skipped)++fallbackReasons[static_cast<unsigned>(OwnedReason::DrawGuard)];
                    return outcome;
                };
            }
        }
        auto nativeResult=SceneNativeParticleOperation(frame,0,true,fastMemory,fastReads,false,prepared,&experiment);
        nativeResult.OwnedWitnessChecks=witnessChecks;nativeResult.OwnedWitnessMatches=witnessMatches;
        nativeResult.OwnedWitnessRejected=witnessRejected;
        nativeResult.OwnedProofHits=proofHits;nativeResult.OwnedProofMisses=proofMisses;
        const auto proven=ownedAbi?std::count_if(ownedMemo.Witnesses.begin(),ownedMemo.Witnesses.end(),[](const OwnedWitness &w){return w.Passed;}):0;
        nativeResult.Status+="; owned leaf mode/ABI "+std::to_string(ownedMode)+"/"+ownedAbiReason+
            "; owned witness checks/matches/rejections "+std::to_string(witnessChecks)+"/"+std::to_string(witnessMatches)+"/"+
            std::to_string(witnessRejected)+"; sample proven leaves "+std::to_string(proven)+
            "; cross-sample structural proofs "+std::to_string(ownedMemo.Proofs.Size())+
            ", candidate hits/misses "+std::to_string(proofHits)+"/"+std::to_string(proofMisses);
        if(ownedAbi){
            std::array<std::size_t,static_cast<unsigned>(OwnedReason::Count)> rejected{};
            std::size_t independentActive=0,nestedActive=0;
            for(std::size_t i=0;i<frame.Collections.size();++i){
                const auto &collection=frame.Collections[i];
                if(collection.Active){if(collection.Parent<0)++independentActive;else ++nestedActive;}
                if(i<ownedMemo.Witnesses.size()&&ownedMemo.Witnesses[i].Checked&&!ownedMemo.Witnesses[i].Passed)
                    ++rejected[static_cast<unsigned>(ownedMemo.Witnesses[i].Reason)];
            }
            nativeResult.Status+="; active root/nested collections "+std::to_string(independentActive)+"/"+std::to_string(nestedActive);
            for(unsigned i=1;i<rejected.size();++i){
                if(rejected[i])nativeResult.Status+="; owned witness "+std::string(ownedReasonNames[i])+" "+std::to_string(rejected[i]);
                if(fallbackReasons[i])nativeResult.Status+="; owned fallback "+std::string(ownedReasonNames[i])+" "+std::to_string(fallbackReasons[i]);
            }
        }
        const auto releaseStart=std::chrono::steady_clock::now();
        finishTree(); // defensive final restoration before ordered pin releases
        pins.Finish();
        nativeResult.RenderMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-releaseStart).count();
        nativeResult.Status+="; view material pins unique/reused "+std::to_string(pins.Added)+"/"+std::to_string(pins.Hits);
        nativeResult.Status+="; tree binding batching "+std::string(stateBatch?"on":"off")+
            ", deferred/tree restores "+std::to_string(deferredBinds)+"/"+std::to_string(treeBinds)+
            ", redundant matrix/orientation restores avoided "+std::to_string(matrixNoops)+"/"+std::to_string(orientationNoops);
        nativeResult.NativeSpriteCpuMs=cpuSpriteMs;nativeResult.NativeSpriteShaderMs=shaderSpriteMs;
        nativeResult.NativeTrailMs=trailMs;nativeResult.NativeRopeMs=ropeMs;
        nativeResult.NativeSpriteCpuCalls=cpuInvoked;nativeResult.NativeSpriteShaderCalls=shaderInvoked;
        nativeResult.NativeTrailCalls=trailInvoked;nativeResult.NativeRopeCalls=ropeInvoked;
        nativeResult.FastReads+=operatorFastReads;nativeResult.SystemReads+=operatorSystemReads;
        nativeResult.ReadFaults+=operatorReadFaults;
        nativeResult.Status+="; recorded queued input checks hits/misses "+
            std::to_string(recordedInputHits)+"/"+std::to_string(recordedInputMisses);
        nativeResult.Status+="; view material ABI "+std::string(staticMaterialAbi?"verified once":"per operator")+
            ", readiness proof uses "+std::to_string(materialAbiHits);
        nativeResult.Status+="; queued operator validation reads direct/system/faults "+
            std::to_string(operatorFastReads)+"/"+std::to_string(operatorSystemReads)+"/"+std::to_string(operatorReadFaults);
        // This marker is diagnostic, not a claim of GPU visibility. Native
        // material decrement and mesh commands were already enqueued in order.
        struct CompletionCounts {std::atomic<unsigned long long> Issued{0},Executed{0},Discarded{0};};
        static CompletionCounts completion;
        struct Marker final:CMaterialSystemFunctor {
            CompletionCounts &Counts;bool Ran=false;
            explicit Marker(CompletionCounts &c):Counts(c){++Counts.Issued;}
            ~Marker() override {if(!Ran)++Counts.Discarded;}
            void operator()() override {if(!Ran){Ran=true;++Counts.Executed;}}
        };
        if(nativeResult.Nodes&&!MaterialSystem_IsImmediate()){
            if(!MaterialSystem_ExecuteOnRenderThread(new Marker(completion)))++nativeResult.CleanupFailures;
        }
        nativeResult.Status+="; queue markers issued/executed/discarded "+std::to_string(completion.Issued.load())+"/"+
            std::to_string(completion.Executed.load())+"/"+std::to_string(completion.Discarded.load());
        nativeResult.Status+="; native CPU/shader operator calls "+std::to_string(cpuInvoked)+"/"+std::to_string(shaderInvoked)+
            "; native CPU trail calls/particles "+std::to_string(trailInvoked)+"/"+std::to_string(trailParticles)+
            "; trail ABI "+(trailVerified?"verified":"unavailable")+"; native CPU rope calls/particles "+
            std::to_string(ropeInvoked)+"/"+std::to_string(ropeParticles)+"; rope ABI "+(ropeVerified?"verified":"unavailable")+"; orientation restores "+std::to_string(orientationRestores)+"; native queued material releases ordered after draws; no independent billboard fallback";
        return nativeResult;
    }
    auto writable=[](Address address,std::size_t size){
        if(!size||address>UINT64_MAX-size)return false;
        const Address end=address+size;
        while(address<end){
            MEMORY_BASIC_INFORMATION info{};
            if(!VirtualQuery(reinterpret_cast<void*>(address),&info,sizeof(info))||info.State!=MEM_COMMIT||
               (info.Protect&PAGE_GUARD))return false;
            const DWORD protection=info.Protect&0xff;
            if(protection!=PAGE_READWRITE&&protection!=PAGE_WRITECOPY&&
               protection!=PAGE_EXECUTE_READWRITE&&protection!=PAGE_EXECUTE_WRITECOPY)return false;
            const Address base=reinterpret_cast<Address>(info.BaseAddress);
            if(base>UINT64_MAX-info.RegionSize||base+info.RegionSize<=address)return false;
            address=base+info.RegionSize;
        }
        return true;
    };
    bool stopped=false;
    std::size_t unsupported=0,materialRejected=0,geometryRejected=0,meshRejected=0,culled=0,limited=0,afterFailure=0;
    const char *firstMeshFailure=nullptr;
    auto rejectMesh=[&](const char *reason,bool stop){
        if(!firstMeshFailure)firstMeshFailure=reason;
        ++meshRejected;++result.Rejected;stopped|=stop;
    };
    for(std::size_t i=0;i<frame.Collections.size();++i){
        const auto &c=frame.Collections[i];if(!c.Active)continue;
        ++result.Attempts;
        if(stopped){++afterFailure;++result.Rejected;continue;}
        if(result.Trees>=128||result.Particles+c.Active>8192){++limited;++result.Rejected;continue;}
        if(!c.Sprite.Ready()){++unsupported;++result.Rejected;continue;}
        const auto found=loadedMaterials.find(c.Sprite.Material);
        if(found==loadedMaterials.end()){++materialReasons["captured material not loaded"];++materialRejected;++result.Rejected;continue;}
        const auto ptr=found->second;
        auto mat=validated.find(ptr);
        if(mat==validated.end()&&!rejectedMaterials.count(ptr)){
            Material v;
            if(resolve(ptr,v,true))mat=validated.emplace(ptr,v).first;
            else rejectedMaterials.emplace(ptr,materialReason);
        }
        if(mat==validated.end()){++materialReasons[rejectedMaterials.at(ptr)];++materialRejected;++result.Rejected;continue;}
        const auto &material=mat->second;
        if(material.Format!=c.Sprite.Format){++materialReasons["captured/live vertex format differs"];++materialRejected;++result.Rejected;continue;}
        const auto meshFormat=Billboard::DynamicFormat(material.Format);
        const auto geometryStart=std::chrono::steady_clock::now();
        const auto geometry=geometryCache.Get(sample,i,camera,meshFormat,nativeListVerified?&nativeList:nullptr,
            nativeRotationVerified?&nativeRotation:nullptr);
        result.PlanMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-geometryStart).count();
        decodeHits+=geometry.DecodeHit;meshHits+=geometry.MeshHit;
        if(!geometry.Packed){++geometryRejected;++result.Rejected;continue;}
        const auto &packed=*geometry.Packed;
        if(geometry.NativeList)++nativeLists;else ++independentLists;
        nativeRotations+=geometry.NativeRotations;
        culled+=geometry.Culled;
        if(!geometry.Visible)continue;
        const int nv=static_cast<int>(packed.Vertices.size()/packed.Stride),ni=static_cast<int>(packed.Indices.size());
        if(!SurfaceQueuedMeshIdle(ms,context)||MaterialSystem_IsImmediate()){
            rejectMesh("context changed or mesh already busy",true);continue;
        }
        auto size=nativeVertexSizes.find(meshFormat);
        if(size==nativeVertexSizes.end()){
            const int actualSize=reinterpret_cast<VertexSize>(vertexStrideFn)(reinterpret_cast<void*>(api),meshFormat);
            size=nativeVertexSizes.emplace(meshFormat,actualSize).first;
        }
        // Native MaxVertices (0x2c750) divides the same buffer byte count
        // by the shader's stride. Check stride first and perform the bounded
        // division here, avoiding an unchecked native integer divide.
        if(size->second<=0||static_cast<unsigned>(size->second)!=packed.Stride){
            rejectMesh("shader vertex size differs from owned format",false);continue;
        }
        const int maxVertices=(std::min)(65535,vertexBufferBytes/size->second);
        if(nv>maxVertices||ni>32768){rejectMesh("native vertex/index capacity",false);continue;}
        const auto submitStart=std::chrono::steady_clock::now();
        // Keep a native reference through bind, mesh submission and queued
        // decrement. The original material is separately pinned until restore.
        inc(reinterpret_cast<void*>(material.Wrapper));
        MaterialPin pin{material.Wrapper,dec};
        // Destruction order matters on rejected meshes as well as draws:
        // restore the producer's binding before the target pin is released.
        struct RestoreBinding {
            void *Context;Address Original;Bind Restore;
            ~RestoreBinding(){Restore(Context,reinterpret_cast<void*>(Original),nullptr);}
        } restore{context,original.Real,bind};
        bind(context,reinterpret_cast<void*>(material.Real),nullptr);
        Address bound=0,expectedMesh=0;
        if(!SurfaceGet(ctx+0x18,bound)||bound!=material.Real||!SurfaceGet(ctx+0x310,expectedMesh)){
            rejectMesh("material bind or mesh identity",true);continue;
        }
        auto *nativeMesh=dynamic(context,true,nullptr,nullptr,nullptr);
        Address actual=reinterpret_cast<Address>(nativeMesh),fmt=0;std::uint16_t stride=0;
        if(!actual||actual!=expectedMesh||!SurfaceQueuedMeshIdle(ms,context)){
            rejectMesh("dynamic mesh identity or staging state",true);continue;
        }
        if(!SurfaceGet(actual+0x40,fmt)||fmt!=meshFormat||!SurfaceGet(actual+0x68,stride)||stride!=packed.Stride){
            discard(nativeMesh);rejectMesh("dynamic mesh format or stride",true);continue;
        }
        primitive(nativeMesh,2);
        alignas(16) Billboard::LockDescriptor desc{};
        lockMesh(nativeMesh,nv,ni,desc.data());
        Address vertexBase=0,indexBase=0;int lockedVertices=0,lockedIndices=0;
        bool ok=SurfaceGet(actual+0x50,vertexBase)&&SurfaceGet(actual+0x58,indexBase)&&
            SurfaceGet(actual+0x60,lockedVertices)&&lockedVertices==nv&&
            SurfaceGet(actual+0x64,lockedIndices)&&lockedIndices==ni&&
            Billboard::ValidLockDescriptor(desc,vertexBase,indexBase,nv,ni,stride)&&
            writable(vertexBase,packed.Vertices.size())&&writable(indexBase,packed.Indices.size()*sizeof(std::uint16_t));
        const bool descriptorValid=ok;
        if(ok){
            const auto writeStart=std::chrono::steady_clock::now();
            SIZE_T wrote=0;
            ok=WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(vertexBase),packed.Vertices.data(),packed.Vertices.size(),&wrote)&&
                wrote==packed.Vertices.size();
            if(ok){const auto bytes=packed.Indices.size()*sizeof(std::uint16_t);wrote=0;
                ok=WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(indexBase),packed.Indices.data(),bytes,&wrote)&&wrote==bytes;}
            result.CopyMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-writeStart).count();
        }
        if(!ok){
            // Native discard clears staging pointers and queues no draw.
            // Do not call the native renderer on a malformed descriptor.
            unlockMesh(nativeMesh,0,0,desc.data());discard(nativeMesh);
            rejectMesh(descriptorValid?"staging memory copy failed":"lock descriptor or staging allocation invalid",true);continue;
        }
        unlockMesh(nativeMesh,nv,ni,desc.data());drawMesh(nativeMesh,-1,0);
        ++result.Trees;++result.Nodes;result.Particles+=geometry.Visible;
        result.RenderMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-submitStart).count();
        if(!SurfaceQueuedMeshIdle(ms,context)){
            ++result.CleanupFailures;stopped=true;
            if(!firstMeshFailure)firstMeshFailure="post-draw staging not idle";
        }
        // RestoreBinding runs before the per-batch MaterialPin, including
        // every early continue above.
    }
    result.Status=std::string("Experimental queued CPU billboard overlay [")+shaderBackend+(copiedShaderTable?", relocated table; factory and slots verified":", native table")+"]: "+std::to_string(result.Particles)+" submitted / "+
        std::to_string(frame.Active)+" historical particles; "+std::to_string(result.Trees)+" batches, "+
        std::to_string(culled)+" invisible, excluded collections (shape/material/geometry/mesh) "+
        std::to_string(unsupported)+"/"+std::to_string(materialRejected)+"/"+std::to_string(geometryRejected)+"/"+
        std::to_string(meshRejected)+". Live effects retained; native queue submission is not pixel validation.";
    result.Status+=" Recorded contracts "+std::to_string(recordedCandidates)+" collections / "+std::to_string(recordedParticles)+" particles; loaded materials "+std::to_string(loadedMaterials.size())+"/"+std::to_string(wanted.size())+". No live emitter witness. Budget-excluded "+std::to_string(limited)+", skipped after mesh failure "+std::to_string(afterFailure)+".";
    result.Status+=" Native draw-list ABI "+std::string(nativeListVerified?"verified":"unavailable")+"; prepared collections native/independent "+std::to_string(nativeLists)+"/"+std::to_string(independentLists)+".";
    result.Status+=" Native sprite rotation ABI "+std::string(nativeRotationVerified?"verified":"unavailable")+"; native rotations in prepared geometry "+std::to_string(nativeRotations)+".";
    if(firstMeshFailure)result.Status+=" First mesh failure: "+std::string(firstMeshFailure)+".";
    result.Status+=" Owned geometry cache: decode hits "+std::to_string(decodeHits)+
        ", packed mesh hits "+std::to_string(meshHits)+", cached collections "+std::to_string(geometryCache.Count())+
        ", historical particles "+std::to_string(geometryCache.Particles())+".";
    for(const auto &entry:materialReasons)result.Status+=" Material rejection ["+entry.first+"]: "+std::to_string(entry.second)+".";
#else
    (void)frame;result.Status="Queued billboard overlay requires TF2 x64.";
#endif
    return result;
}

advancedfx::NativeParticles::ReplayResult Mirv_Tf2_RenderNativeParticles(const advancedfx::NativeParticles::Frame &frame,bool fastMemory,bool fastReads,bool auditRenderers,const advancedfx::NativeParticles::ReplayPreparation *prepared)
{
    return SceneNativeParticleOperation(frame,0,true,fastMemory,fastReads,auditRenderers,prepared);
}


#if AFXSTREAMS_REFTRACKER

CON_COMMAND(__mirv_streams_ref, "")
{
	Tier0_Msg("Current tracked count: %i\n", AfxStreams_RefTracker_Get());
}

#endif

#ifdef _DEBUG
CON_COMMAND(__mirv_dumpmemoryleaks, "")
{
	_CrtDumpMemoryLeaks();
}

CON_COMMAND(__mirv_memdiff, "")
{
	static int state = 0;
	static _CrtMemState s1;
	static _CrtMemState s2;
	_CrtMemState s3;

	switch (state)
	{
	case 0:
		_CrtMemCheckpoint(&s1);
		state = 1;
		break;
	case 1:
		_CrtMemCheckpoint(&s2);
		if (_CrtMemDifference(&s3, &s1, &s2))
			_CrtMemDumpStatistics(&s3);
		state = 2;
		break;
	case 2:
		_CrtMemCheckpoint(&s1);
		if (_CrtMemDifference(&s3, &s2, &s1))
			_CrtMemDumpStatistics(&s3);
		state = 1;
		break;
	}
}

#endif

void PrintInfo();

CON_COMMAND(__mirv_info, "")
{
	PrintInfo();
}


void mirv_test_msg_parallel_func() {
	for (size_t i = 0; i < 150; i++) {
		Sleep(150);
		Tier0_Warning("Thread: %i @ %i\n", i, GetTickCount());
	}
}

CON_COMMAND(__mirv_test_msg_parallel, "") {
	Tier0_Warning("Main: START @ %i\n", GetTickCount());
	std::thread thread(mirv_test_msg_parallel_func);
	for (size_t i = 0; i < 150; i++) {
		Sleep(100);
		Tier0_Warning("Main: %i @ %i\n", i, GetTickCount());
	}
	Tier0_Warning("Main: JOIN @ %i\n", GetTickCount());
	thread.join();
	Tier0_Warning("Main: FINISH @ %i\n", GetTickCount());
}


#ifndef _WIN64

CON_COMMAND(__mirv_test6, "")
{
	int argc = args->ArgC();

	if (2 > argc)
		return;


	if (!SOURCESDK::g_Entitylist_csgo)
		return;

	int idx = atoi(args->ArgV(1));
	
	SOURCESDK::IClientEntity_csgo * ce = SOURCESDK::g_Entitylist_csgo->GetClientEntity(idx);
	SOURCESDK::C_BaseEntity_csgo * be = ce ? ce->GetBaseEntity() : 0;

	if (be)
	{
		static float old_m_flAnimTime = 0;
		static float old_m_flSimualtionTime = 0;
		static float old_curtime = 0;

		float m_flAnimTime = *(float *)((char *)be +0x25c);
		float m_flSimulationTime = *(float *)((char *)be + 0x264);
		float curtime = g_Hook_VClient_RenderView.GetGlobals()->curtime_get();

		float delta_m_flAnimTime = m_flAnimTime - old_m_flAnimTime;
		float delta_m_flSimualtionTime = m_flSimulationTime - old_m_flSimualtionTime;
		float delta_curtime = curtime - old_curtime;

		bool oneIsNeg = delta_m_flAnimTime < 0 || delta_m_flSimualtionTime < 0 || delta_curtime < 0;

		if (!oneIsNeg)
			Tier0_Msg(
				"%i: animTime=%f (%f), simulationTime=%f (%f) | curTime=%f (%f)\n"
				, idx, m_flAnimTime, delta_m_flAnimTime, m_flSimulationTime, delta_m_flSimualtionTime, curtime, delta_curtime
			);
		else
			Tier0_Warning(
				"%i: animTime=%f (%f), simulationTime=%f (%f) | curTime=%f (%f)\n"
				, idx, m_flAnimTime, delta_m_flAnimTime, m_flSimulationTime, delta_m_flSimualtionTime, curtime, delta_curtime
			);

		old_m_flAnimTime = m_flAnimTime;
		old_m_flSimualtionTime = m_flSimulationTime;
		old_curtime = curtime;
	}
}

CON_COMMAND(__mirv_ct, "")
{
	int argc = args->ArgC();

	if (2 <= argc)
	{
		char const * cmd1 = args->ArgV(1);

		if (!_stricmp("debug", cmd1) && 3 <= argc)
		{
			if(CClientToolsCsgo * instance = CClientToolsCsgo::Instance()) instance->DebugEntIndex(atoi(args->ArgV(2)));
		}

	}
}

#endif //#ifndef _WIN64


CON_COMMAND(__mirv_addr, "")
{
	int argc = args->ArgC();

	if (3 <= argc)
	{
		HMODULE hModule = GetModuleHandleA(args->ArgV(1));

		if (!hModule)
		{
			Tier0_Warning("Invalid module name.\n");
			return;
		}

		char const * cmd1 = args->ArgV(2);

		Afx::BinUtils::ImageSectionsReader sections(hModule);
		if (!sections.Eof())
		{
			Afx::BinUtils::MemRange search = sections.GetMemRange();

			Afx::BinUtils::MemRange result;

			int numResults = 0;

			while (!search.IsEmpty())
			{
				result = FindPatternString(search, cmd1);

				if (result.IsEmpty())
					break;

				Tier0_Msg(
					"%i: [0x%08x,0x%08x)\n",
					numResults,
					result.Start - (size_t)hModule,
					result.End - (size_t)hModule
				);

				search = Afx::BinUtils::MemRange(result.End, search.End);

				++numResults;

				if (100 < numResults)
				{
					Tier0_Msg("RESULT LIMIT REACHED\n");
					break;
				}
			}
		}
	}
	else
		Tier0_Msg("__mirv_addr <moduleName> <hexPatternString>\n");
}

CON_COMMAND(__mirv_test3,"") {
	static int offset = 13;

	if(2 <= args->ArgC()) offset = atoi(args->ArgV(1));

	if(g_Hook_VClient_RenderView.GetGlobals()) {
		void * pGlobals = g_Hook_VClient_RenderView.GetGlobals()->GetRaw();
		advancedfx::Message("g_pGlobals[%i]: int: %i , float: %f\n",offset,(pGlobals ? *(int *)((unsigned char *)pGlobals +offset*sizeof(int)) : 0),(pGlobals ? *(float *)((unsigned char *)pGlobals +offset*sizeof(float)) : 0));
	}
}

CON_COMMAND(__mirv_test2, "")
{
	WrpVEngineClientDemoInfoEx * di = g_VEngineClient->GetDemoInfoEx();

	if(di && g_Hook_VClient_RenderView.GetGlobals())
	{
		Tier0_Msg(
			"GetDemoRecordingTick=%i\n"
			"GetDemoPlaybackTick=%i\n"
			"GetDemoPlaybackStartTick=%i\n"
			"GetDemoPlaybackTimeScale=%f\n"
			"GetDemoPlaybackTotalTicks=%i\n",
			di->GetDemoRecordingTick(),
			di->GetDemoPlaybackTick(),
			di->GetDemoPlaybackStartTick(),
			di->GetDemoPlaybackTimeScale(),
			di->GetDemoPlaybackTotalTicks()
		);

		double curTime = g_Hook_VClient_RenderView.GetGlobals()->curtime_get();
		int client_current_tick = di->GetDemoPlaybackTick();
		double tick_interval = g_Hook_VClient_RenderView.GetGlobals()->interval_per_tick_get();
		double interpolation_amount = g_Hook_VClient_RenderView.GetGlobals()->interpolation_amount_get();

		double result = client_current_tick * tick_interval + interpolation_amount* tick_interval;

		Tier0_Msg(
			"curtime(%f) == client_current_tick(%i) * tick_interval(%f) +interpolation_amount(%f) * tick_interval == %f\n",
			curTime,
			client_current_tick,
			tick_interval,
			interpolation_amount,
			result
		);
	}
}

bool g_bD3D9DebugPrint = false;

CON_COMMAND(__mirv_test, "")
{
	g_bD3D9DebugPrint = true;
}

#ifndef _WIN64
CON_COMMAND(__mirv_skyboxscale, "print skyboxscale in CS:GO")
{
	if(AFXADDR_GET(csgo_C_BasePlayer_OFS_m_skybox3d_scale) != (AfxAddr)-1) {
		if(auto pLocalPlayer = CClientToolsCsgo::GetLocalPlayer())
		{
			int skyBoxScale = *(int *)((unsigned char *)pLocalPlayer +AFXADDR_GET(csgo_C_BasePlayer_OFS_m_skybox3d_scale));

			Tier0_Msg("skyBoxScale: %i\n", skyBoxScale);
			return;
		}
	}
	Tier0_Msg("skyBoxScale: n/a\n");
}
#endif //#ifndef _WIN64

#ifndef _WIN64
CON_COMMAND(__mirv_show_renderview_count, "") {
	int argc = args->ArgC();

	if (2 <= argc) {
		g_AfxStreams.Console_ShowRenderViewCountSet(0 != atoi(args->ArgV(1)));
		return;
	}

	Tier0_Msg(
		"%s 0|1\n"
		"Current value: %i\n",
		args->ArgV(0),
		g_AfxStreams.Console_ShowRenderViewCountGet() ? 1 : 0
	);
}
#endif //#ifndef _WIN64


CON_COMMAND(mirv_streams, "Access to streams system.")
{
#ifndef _WIN64
	bool bIsCsgo = g_SourceSdkVer == SourceSdkVer::SourceSdkVer_CSGO || g_SourceSdkVer == SourceSdkVer_CSCO;
#endif //#ifndef _WIN64
	int argc = args->ArgC();

	if(2 <= argc)
	{
		char const * cmd1 = args->ArgV(1);

#ifndef _WIN64
		if(bIsCsgo && 0 == _stricmp(cmd1, "add"))
		{
			if(3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				if(!_stricmp(cmd2, "normal"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddStream(cmd3);

						return;
					}

					Tier0_Msg(
						"mirv_streams add normal <name> - Add a normal stream with name <name>.\n"
					);
					return;
				}
				else
				if(!_stricmp(cmd2, "baseFx"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddBaseFxStream(cmd3);

						return;
					}

					Tier0_Msg(
						"mirv_streams add baseFx <name> - Add a baseFx stream with name <name>.\n"
					);
					return;
				}
				else if (!_stricmp(cmd2, "hudWhite"))
				{
					if (4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddHudWhiteStream(cmd3);

						return;
					}

					Tier0_Msg(
						"mirv_streams add hudWhite <name> - Add a hud stream on white background with name <name>.\n"
					);
					return;
				}
				else if (!_stricmp(cmd2, "hudBlack"))
				{
					if (4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddHudBlackStream(cmd3);

						return;
					}

					Tier0_Msg(
						"mirv_streams add hudBlack <name> - Add a hud stream on black background with name <name>.\n"
					);
					return;
				}
				else
				if(!_stricmp(cmd2, "depth"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddDepthStream(cmd3, !(5 <= argc && 0 == _stricmp(args->ArgV(4), "draw")));

						return;
					}

					Tier0_Msg(
						"mirv_streams add depth <name> [draw]- Add a depth stream with name <name>. Draw to force the old method.\n"
					);
					return;
				}
				else
				if(!_stricmp(cmd2, "matteWorld"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddMatteWorldStream(cmd3);

						return;
					}

					Tier0_Msg(
						"mirv_streams add matteWorld <name> - Add a matte world stream with name <name>.\n"
					);
					return;
				}
				else
				if(!_stricmp(cmd2, "depthWorld"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddDepthWorldStream(cmd3, !(5 <= argc && 0 == _stricmp(args->ArgV(4), "draw")));

						return;
					}

					Tier0_Msg(
						"mirv_streams add depthWorld <name> [draw] - Add a depth world stream with name <name>. Draw to force the old method.\n"
					);
					return;
				}
				else
				if(!_stricmp(cmd2, "matteEntity"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddMatteEntityStream(cmd3);

						return;
					}

					Tier0_Msg(
						"mirv_streams add matteEnitity <name> - Add a matte entity stream with name <name>.\n"
					);
					return;
				}
				else
				if(!_stricmp(cmd2, "depthEntity"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddDepthEntityStream(cmd3, !(5 <= argc && 0 == _stricmp(args->ArgV(4), "draw")));

						return;
					}

					Tier0_Msg(
						"mirv_streams add depthEntity <name> [draw] - Add a depth entity stream with name <name>. Draw to force the old method.\n"
					);
					return;
				}
				else
				if(!_stricmp(cmd2, "alphaMatteEntity"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddAlphaMatteEntityStream(cmd3);

						return;
					}

					Tier0_Msg(
						"mirv_streams add alphaMatteEntity <name> - DEPRECATED: Add an alpha matte entity stream with name <name>.\n"
					);
					return;
				}				
				else
				if(!_stricmp(cmd2, "alphaMatte"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddAlphaMatteStream(cmd3);

						return;
					}

					Tier0_Msg(
						"mirv_streams add alphaMatte <name> - DEPRECATED: Add an alpha matte stream with name <name>.\n"
					);
					return;
				}				
				else
				if(!_stricmp(cmd2, "alphaEntity"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddAlphaEntityStream(cmd3);

						return;
					}

					Tier0_Msg(
						"mirv_streams add alphaEntity <name> -DEPRECATED:  Add an alpha entity stream with name <name>.\n"
					);
					return;
				}				
				else
				if(!_stricmp(cmd2, "alphaWorld"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddAlphaWorldStream(cmd3);

						return;
					}

					Tier0_Msg(
						"mirv_streams add alphaWorld <name> - DEPRECATED: Add an alpha world stream with name <name>.\n"
					);
					return;
				}	
				else if(!_stricmp(cmd2, "matte"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						g_AfxStreams.Console_AddMatteStream(cmd3);

						return;
					}

					Tier0_Msg(
						"mirv_streams add matte <name> - Add a matte stream with name <name>.\n"
					);
					return;
				}	
			}

			Tier0_Msg(
				"mirv_streams add normal [...] - Add a normal stream.\n"
				"mirv_streams add baseFx [...] - Add a stream that allows effects, but should not look different from normal stream unless you edit its settings.\n"
				//"mirv_streams add hud [...] - Add a HUD stream (this is two streams (hudWhite / hudBlack) combined into one (RGBA)).\n"
				"mirv_streams add hudWhite [...] - Add a HUD stream on white background.\n"
				"mirv_streams add hudBlack [...] - Add a HUD stream on black background.\n"
				"mirv_streams add depth [...] - Add a depth stream.\n"
				"mirv_streams add matteWorld [...] - Add a matte world stream.\n"
				"mirv_streams add depthWorld [...] - Add a depth world stream.\n"
				"mirv_streams add matteEntity [...] - Add a matte entity stream.\n"
				"mirv_streams add depthEntity [...] - Add a depth entity stream.\n"
				"mirv_streams add matte [...] - Add a matte stream (use drawMatte action to set what shall be drawn inside the matte).\n"
			);
			return;
		}
		else
		if(bIsCsgo && 0 == _stricmp(cmd1, "edit"))
		{
			if(3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				CSubWrpCommandArgs subArgs(args, 3);

				g_AfxStreams.Console_EditStream(cmd2, &subArgs);
				return;
			}

			Tier0_Msg(
				"mirv_streams edit <streamName> [...] - Edit the stream with name <streamName>, you can get the value from mirv_streams print. <streamName> can match multiple streams when using wildcards (\\* = wildcard and \\\\ = \\), however this will only do something useful when the streams matched are compatible!\n"
			);
			return;
		}
		else if (bIsCsgo && 0 == _stricmp(cmd1, "move"))
		{
			CSubWrpCommandArgs subArgs(args, 2);

			g_AfxStreams.Console_MoveStream(&subArgs);
			return;
		}
		else
		if(bIsCsgo && 0 == _stricmp(cmd1, "remove"))
		{
			if(3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);
				
				g_AfxStreams.Console_RemoveStream(cmd2);
				return;
			}

			Tier0_Msg(
				"mirv_streams remove <streamName> - Remove a stream with name <streamName>, you can get the name from mirv_streams print.\n"
			);
			return;
		}
		else
		if(bIsCsgo && 0 == _stricmp(cmd1, "preview"))
		{
			if(3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				if (4 <= argc)
				{
					g_AfxStreams.Console_PreviewStream(cmd2, atoi(args->ArgV(3)));
					return;
				}
				
				g_AfxStreams.Console_PreviewStream(cmd2, 0);
				return;
			}

			Tier0_Msg(
				"mirv_streams preview <streamName> [<iSlot>]- Preview the stream with name <streamName>, you can get the name from mirv_streams print. To end previewing enter \"\" (empty string) for <streamName>!\n"
			);
			return;
		}
		else
		if(bIsCsgo && 0 == _stricmp(cmd1, "previewEnd"))
		{
			if (3 <= argc)
			{
				g_AfxStreams.Console_PreviewStream("", atoi(args->ArgV(2)));
				return;
			}

			g_AfxStreams.Console_PreviewStream("", -1);
			return;
		}
		else
		if (bIsCsgo && 0 == _stricmp(cmd1, "previewSuspend"))
		{
			if (3 <= argc)
			{
				g_AfxStreams.Console_PreviewSuspend_set(0 != atoi(args->ArgV(2)));
				return;
			}

			Tier0_Msg(
				"mirv_streams previewSuspend 0|1 - If to suspend preview of all streams.\n"
				"Current value: %i\n",
				g_AfxStreams.Console_PreviewSuspend_get() != 0 ? 1 : 0);
			return;
		}
		else
		if(bIsCsgo && 0 == _stricmp(cmd1, "print"))
		{
			g_AfxStreams.Console_PrintStreams();

			return;
		}
		else
		if(bIsCsgo && 0 == _stricmp(cmd1, "print2"))
		{
			g_AfxStreams.Console_PrintStreams2();

			return;
		}
		else
#endif //#ifndef _WIN64
		if(!_stricmp(cmd1, "record"))
		{
			if(3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				if(!_stricmp(cmd2, "name"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						g_AfxStreams.Console_RecordName_set(cmd3);
						return;
					}

					Tier0_Msg(
						"mirv_streams record name <name> - Set record name to <name>.\n"
						"Current value: %s.\n",
						g_AfxStreams.Console_RecordName_get()
					);
					return;
				}
				else
				if(!_stricmp(cmd2, "start"))
				{
					g_AfxStreams.Console_Record_Start();
					return;
				}
				else
				if(!_stricmp(cmd2, "end"))
				{
					g_AfxStreams.Console_Record_End();
					return;
				}
				else
				if(!_stricmp(cmd2, "format"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						g_AfxStreams.Console_RecordFormat_set(cmd3);
						return;
					}

					Tier0_Msg(
						"mirv_streams record format tga|bmp - Set record format to tga or bmp.\n"
						"Current value: %s.\n",
						g_AfxStreams.Console_RecordFormat_get()
					);
					return;
				}
#ifndef _WIN64				
				else
				if(bIsCsgo && 0 == _stricmp(cmd2, "presentOnScreen"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						g_AfxStreams.Console_PresentRecordOnScreen_set(0 != atoi(cmd3));
						return;
					}

					Tier0_Msg(
						"mirv_streams record presentOnScreen 0|1 - Whether to show recording on screen (where possible) (1) [May cause epileptic seizures!] or not (0).\n"
						"Current value: %s.\n",
						g_AfxStreams.Console_PresentRecordOnScreen_get() ? "1" : "0"
					);
					return;
				}
				else if (bIsCsgo && 0 == _stricmp(cmd2, "matPostprocessEnable"))
				{
					if (4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						g_AfxStreams.Console_MatPostprocessEnable_set(atoi(cmd3));
						return;
					}

					Tier0_Msg(
						"mirv_streams record matPostprocessEnable <iValue> - Positive value: Force integer value <iValue> for mat_postprocess_enable during recording (changing not recommended).\n"
						"Current value: %i.\n",
						g_AfxStreams.Console_MatPostprocessEnable_get()
					);
					return;
				}
				else if (bIsCsgo && 0 == _stricmp(cmd2, "matDynamicTonemapping"))
				{
					if (4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						g_AfxStreams.Console_MatDynamicToneMapping_set(atoi(cmd3));
						return;
					}

					Tier0_Msg(
						"mirv_streams record matDynamicTonemapping <iValue> - Positive value: Force integer value <iValue> for mat_dynamic_tonemapping during recording (changing not recommended).\n"
						"Current value: %i.\n",
						g_AfxStreams.Console_MatDynamicToneMapping_get()
					);
					return;
				}
				else if (bIsCsgo && 0 == _stricmp(cmd2, "matMotionBlurEnabled"))
				{
					if (4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						g_AfxStreams.Console_MatMotionBlurEnabled_set(atoi(cmd3));
						return;
					}

					Tier0_Msg(
						"mirv_streams record matMotionBlurEnabled <iValue> - Positive value: Force integer value <iValue> for mat_motion_blur_enabled during recording (changing not recommended).\n"
						"Current value: %i.\n",
						g_AfxStreams.Console_MatMotionBlurEnabled_get()
					);
					return;
				}
				else if(bIsCsgo && 0 == _stricmp(cmd2, "matForceTonemapScale"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						g_AfxStreams.Console_MatForceTonemapScale_set((float)atof(cmd3));
						return;
					}

					Tier0_Msg(
						"mirv_streams record matForceTonemapScale <fValue> - Positive value: Force floating point value <fValue> for mat_force_tonemap_scale during recording (can fix random bomb plant brightness if enabled, but breaks auto brightness adjustment).\n"
						"Current value: %f.\n",
						g_AfxStreams.Console_MatForceTonemapScale_get()
					);
					return;
				}
#endif //#ifndef _WIN64
				else if (0 == _stricmp(cmd2, "pass"))
    {
     CSubWrpCommandArgs subArgs(args, 3);
     g_AfxStreams.Console_RecordPass(&subArgs);
     return;
    }
    else if (0 == _stricmp(cmd2, "screen"))
				{
					CSubWrpCommandArgs subArgs(args, 3);

					g_AfxStreams.Console_RecordScreen(&subArgs);
					return;
				}
				else
				if (!_stricmp(cmd2, "startMovieWav"))
				{
					if (4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						g_AfxStreams.Console_StartMovieWav_set(0 != atoi(cmd3));
						return;
					}

					Tier0_Msg(
						"mirv_streams record startMovieWav 0|1 - Whether to record WAV audio (1) or not (0).\n"
						"Current value: %s.\n",
						g_AfxStreams.Console_StartMovieWav_get() ? "1" : "0"
					);
					return;
				}
#ifndef _WIN64				
				else if (bIsCsgo && 0 == _stricmp(cmd2, "voices"))
				{
					if (4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						g_AfxStreams.Console_RecordVoices_set(0 != atoi(cmd3));
						return;
					}

					Tier0_Msg(
						"mirv_streams record voices 0|1 - Whether to record voice WAV audio into separate files (1) or not (0).\n"
						"Current value: %s.\n",
						g_AfxStreams.Console_RecordVoices_get() ? "1" : "0"
					);
					return;
				}
#endif //#ifndef _WIN64				
				else
				if (0 == _stricmp(cmd2, "bvh"))
				{
					CSubWrpCommandArgs subArgs(args, 3);

					g_AfxStreams.Console_Bvh(&subArgs);
					return;
				}
				else if(0 == _stricmp(cmd2,"campath")) {
					if (4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						if (!_stricmp("enabled", cmd3))
						{
							if (5 <= argc)
							{
								g_AfxStreams.SetCampathAutoSave(0 != atoi(args->ArgV(4)));
								return;
							}

							Tier0_Msg(
								"mirv_streams record campath enabled 0|1 - Disable (0) or enable (1).\n"
								"Current value: %i\n"
								, g_AfxStreams.GetCampathAutoSave() ? 1 : 0
							);
							return;
						}
					}

					Tier0_Msg(
						"mirv_streams record campath enabled [...]\n"
					);
					return;					
				}
				else
				if (0 == _stricmp(cmd2, "cam"))
				{
					if (4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);

						if (!_stricmp("enabled", cmd3))
						{
							if (5 <= argc)
							{
								g_AfxStreams.CamExport_set(0 != atoi(args->ArgV(4)));
								return;
							}

							Tier0_Msg(
								"mirv_streams record cam enabled 0|1 - Disable (0) or enable (1).\n"
								"Current value: %i\n"
								, g_AfxStreams.CamExport_get() ? 1 : 0
							);
							return;
						}
					}

					Tier0_Msg(
						"mirv_streams record cam enabled [...]\n"
					);
					return;
				}
				else
				if (!_stricmp(cmd2, "agr"))
				{
					CSubWrpCommandArgs subArgs(args, 3);

					g_AfxStreams.Console_GameRecording(&subArgs);
					return;
				}
				else if (!_stricmp(cmd2, "fps")) {
					if (4 <= argc)
					{
						char const* cmd3 = args->ArgV(3);
						if (0 == _stricmp(cmd3, "default")) {
							g_AfxStreams.SetOverrideFps(false);
							return;
						}
						else if (!StringIsAlphas(cmd3)) {
							g_AfxStreams.SetOverrideFpsValue((float)atof(cmd3));
							g_AfxStreams.SetOverrideFps(true);
							return;
						}
					}

					Tier0_Msg(
						"mirv_streams record fps default|<fValue>\n"
					);
					if (g_AfxStreams.GetOverrideFps()) {
						Tier0_Msg(
							"Current value: %f\n", g_AfxStreams.GetOverrideFpsValue()
						);
					}
					else {
						Tier0_Msg(
							"Current value: default\n"
						);
					}
					return;
				}
			}

			Tier0_Msg(
				"mirv_streams record name [...] - Set/get record name.\n"
				"mirv_streams record start - Begin recording.\n"
				"mirv_streams record end - End recording.\n"
				"mirv_streams record format [...] - Set/get file format.\n"
				"mirv_streams record fps [...] - Allows to override input FPS for games where we can not detect it (not needed for CS:GO).\n"
			);
#ifndef _WIN64			
			if (bIsCsgo) Tier0_Msg(
				"mirv_streams record presentOnScreen [...] - Controls screen presentation during recording.\n"
				"mirv_streams record matPostprocessEnable [...] - Control forcing of mat_postprocess_enable.\n"
				"mirv_streams record matDynamicTonemapping [...] - Control forcing of mat_dynamic_tonemapping.\n"
				"mirv_streams record matMotionBlurEnabled [...] - Control forcing of mat_motion_blur_enabled.\n"
				"mirv_streams record matForceTonemapScale [...] - Control forcing of mat_force_tonemap_scale.\n"
			);
#endif //#ifndef _WIN64
			Tier0_Msg(
				"mirv_streams record pass [...] - Enable separate TF2 world/player/viewmodel/HUD/depth outputs.\n"
				"mirv_streams record screen [...] - Controls capturing the game content drawn to screen right before being presented.\n"
				"mirv_streams record startMovieWav [...] - Controls WAV audio recording.\n"
			);
#ifndef _WIN64
			if (bIsCsgo) Tier0_Msg(
				"mirv_streams record voices [...] - Controls voice WAV audio recording.\n"
			);
#endif //#ifndef _WIN64
			Tier0_Msg(
				"mirv_streams record bvh [...] - Controls the HLAE/BVH camera motion data capture output.\n"
				"mirv_streams record cam [...] - Controls the camera motion data capture output (can be imported with mirv_camio).\n"
				"mirv_streams record campath [...] - Save current campath into take folder (if not empty).\n"
			);
			Tier0_Msg(
				"mirv_streams record agr [...] - Controls afxGameRecord (.agr) game state recording.\n"
			);
			return;
		}
#ifndef _WIN64
		else
		if(bIsCsgo && 0 == _stricmp(cmd1, "actions"))
		{
			if(3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				if(!_stricmp(cmd2, "add"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						
						if(!_stricmp(cmd3, "replace"))
						{
							CSubWrpCommandArgs subArgs(args, 4);

							CAfxBaseFxStream::Console_AddReplaceAction(&subArgs);
							return;
						}
						else if (!_stricmp(cmd3, "glowColorMap"))
						{
							CSubWrpCommandArgs subArgs(args, 4);

							CAfxBaseFxStream::Console_AddGlowColorMapAction(&subArgs);
							return;
						}
					}

					Tier0_Msg(
						"mirv_streams actions add replace [...] - Add replace action.\n"
						"mirv_streams actions add glowColorMap [...] - Add glowColorMap action (can be edited after adding it).\n"
					);
					return;
				}
				else
				if(!_stricmp(cmd2, "print"))
				{
					CAfxBaseFxStream::Console_ListActions();
					return;
				}
				else
				if(!_stricmp(cmd2, "remove"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						CAfxBaseFxStream::RemoveAction(CAfxBaseFxStream::CActionKey(cmd3));
						return;
					}
				}
				else if(!_stricmp(cmd2, "edit"))
				{
					if(4 <= argc)
					{
						char const * cmd3 = args->ArgV(3);
						if (CAfxBaseFxStream::CAction* action = CAfxBaseFxStream::GetAction(CAfxBaseFxStream::CActionKey(cmd3)))
						{
							CSubWrpCommandArgs subArgs(args, 4);
							action->Console_Edit(&subArgs);
							return;
						}
						Tier0_Warning("No action with key \"%s\" found.\n", cmd3);
						return;
					}
				}
			}
			Tier0_Msg(
				"mirv_streams actions add [...] - Add an action.\n"
				"mirv_streams actions print - Print available actions.\n"
				"mirv_streams actions remove <actionName> - Remove an action named <actionName>.\n"
				"mirv_streams actions edit <actionName> [...] - Edit action named <actionName>.\n"
			);
			return;
		}
#endif //#ifndef _WIN64		
		else if (0 == _stricmp("settings", cmd1))
		{
			CSubWrpCommandArgs subArgs(args, 2);
			advancedfx::CRecordingSettings::Console(&subArgs);
			return;
		}
#ifndef _WIN64		
		else if (bIsCsgo && 0 == _stricmp("mainStream", cmd1))
		{
			CSubWrpCommandArgs subArgs(args, 2);
			g_AfxStreams.Console_MainStream(&subArgs);
			return;
		}
#endif //#ifndef _WIN64
	}

#ifndef _WIN64
	if (bIsCsgo) Tier0_Msg(
		"mirv_streams add [...]- Add a stream.\n"
		"mirv_streams edit [...]- Edit a stream.\n"
		"mirv_streams move [...] - Move a stream in the list.\n"
		"mirv_streams remove [...] - Remove a stream.\n"
		"mirv_streams preview [...] - Preview a stream.\n"
		"mirv_streams previewEnd [<iSlot>] - End preview.\n"
		"mirv_streams previewSuspend [...] - Suspend all previews.\n"
		"mirv_streams print - Print current streams.\n"
		"mirv_streams print2 - Print current streams.\n"
	);
#endif //#ifndef _WIN64
	Tier0_Msg(
		"mirv_streams record [...] - Recording control.\n"
	);
#ifndef _WIN64	
	if (bIsCsgo) Tier0_Msg(
		"mirv_streams actions [...] - Actions control (for baseFx based streams).\n"
	);
#endif //#ifndef _WIN64	
	Tier0_Msg(
		"mirv_streams settings [...] - Recording settings.\n"
	);
#ifndef _WIN64	
	if (bIsCsgo) Tier0_Msg(
		"mirv_streams mainStream [...] - Controls which stream is the main stream for caching full-scene state (default is first).\n"
	);
#endif //#ifndef _WIN64
	return;
}

void ReplaceAll(std::string & str, const std::string & from, const std::string & to)
{
	if (from.empty())
		return;
	size_t start_pos = 0;
	while ((start_pos = str.find(from, start_pos)) != std::wstring::npos) {
		str.replace(start_pos, from.length(), to);
		start_pos += to.length();
	}
}

#ifndef _WIN64
CON_COMMAND(mirv_exec, "command execution")
{
	SOURCESDK::CSGO::ICvar * pCvar = WrpConCommands::GetVEngineCvar_CSGO();
	if (!pCvar)
	{
		Tier0_Warning("Error: No suitable Cvar interface found.\n");
		return;
	}

	int argC = args->ArgC();
	const char * arg0 = args->ArgV(0);

	if (2 <= argC)
	{
		const char * arg1 = args->ArgV(1);

		if (auto cmd = pCvar->FindCommand(arg1))
		{
			const char **ppargV = (const char **)malloc(sizeof(char *)*(argC - 1));

			std::string * strings = new std::string[argC - 1];

			for (int i = 1; i < argC; ++i)
			{
				std::string & str = strings[i - 1];

				str = args->ArgV(i);

				ReplaceAll(str, "{QUOTE}", "\"");
				ReplaceAll(str, "{QUOTE2}", "{QUOTE}");
				ReplaceAll(str, "{QUOTE3}", "{QUOTE2}");
				ReplaceAll(str, "{QUOTE4}", "{QUOTE3}");
				ReplaceAll(str, "{QUOTE5}", "{QUOTE4}");
				ReplaceAll(str, "{QUOTE6}", "{QUOTE5}");
				ReplaceAll(str, "{QUOTE7}", "{QUOTE6}");
				ReplaceAll(str, "{QUOTE8}", "{QUOTE7}");
				ReplaceAll(str, "{QUOTE9}", "{QUOTE8}");
				ReplaceAll(str, "{QUOTE10}", "{QUOTE9}");
				ReplaceAll(str, "\\{", "{");
				ReplaceAll(str, "\\}", "}");

				ppargV[i-1] = str.c_str();
			}

			SOURCESDK::CSGO::CCommand ccmd(argC - 1, ppargV);

			cmd->Dispatch(ccmd);

			free(ppargV);
			return;
		}
		else
		{
			Tier0_Warning("AFXERROR: Command %s not found.\n", arg1);
			return;
		}
	}

	Tier0_Msg(
		"%s <sCommandName> \"<arg1>\" ... \"<argN>\" - Pass arguments <arg1> to <argN> to command named <sCommandName>,  use {QUOTE} for \", \\{ for {, \\} for }.\n"
		, arg0
	);
}
#endif //#ifndef _WIN64

CON_COMMAND(__mirv_exec, "client command execution: __mirv_exec <as you would have typed here>") {
	unsigned int len=0;
	char *ttt, *ct;

	for(int i=0; i<args->ArgC(); i++)
	{
		len += strlen(args->ArgV(i))+1;
	}

	if(len<1) len=1;

	ct = ttt = (char *)malloc(sizeof(char)*len);

	for(int i=1; i<args->ArgC(); i++) {
		char const * cur = args->ArgV(i);
		unsigned int lcur = strlen(cur);
		
		if(1<i) {
			strcpy(ct, " ");
			ct++;
		}

		strcpy(ct, cur);
		ct += lcur;
	}

	*ct = 0;

	g_VEngineClient->ExecuteClientCmd(ttt);

	free(ttt);
}

bool GetCurrentDemoTick(int &outTick)
{
	WrpVEngineClientDemoInfoEx * di = g_VEngineClient->GetDemoInfoEx();

	if(di)
	{
		outTick = di->GetDemoPlaybackTick();
		return true;
	}

	return false;
}

bool GetDemoTimeFromClientTime(double curTime, double clientTime, double &outDemoTime)
{
	WrpVEngineClientDemoInfoEx * di = g_VEngineClient->GetDemoInfoEx();
	WrpGlobals * gl = g_Hook_VClient_RenderView.GetGlobals();
	if(di && gl)
	{
		int current_tick = di->GetDemoPlaybackTick();
		double tick_interval = gl->interval_per_tick_get();
		outDemoTime = clientTime - (curTime - current_tick * tick_interval);
		return true;
	}
	return false;
}


bool GetDemoTickFromDemoTime(double curTime, double demoTime, int& outTick)
{
	WrpVEngineClientDemoInfoEx* di = g_VEngineClient->GetDemoInfoEx();
	WrpGlobals* gl = g_Hook_VClient_RenderView.GetGlobals();

	if (di && gl)
	{
		double tick_interval = gl->interval_per_tick_get();
		outTick = (int)round(demoTime / tick_interval);

		return true;
	}

	return false;
}

bool GetCurrentDemoTime(double &outDemoTime)
{
	WrpVEngineClientDemoInfoEx * di = g_VEngineClient->GetDemoInfoEx();
	WrpGlobals * gl = g_Hook_VClient_RenderView.GetGlobals();

	if (di && gl)
	{
		int client_current_tick = di->GetDemoPlaybackTick();

		double tick_interval = gl->interval_per_tick_get();

		double interpolation_amount = gl->interpolation_amount_get();

		double demoTime = (client_current_tick +interpolation_amount) * tick_interval;

		outDemoTime = demoTime;

		return true;
	}

	return false;
}

bool GetDemoTickFromClientTime(double curTime, double targetTime, int& outTick)
{
	double demoTime;
	return GetDemoTimeFromClientTime(curTime, targetTime, demoTime) && GetDemoTickFromDemoTime(curTime, demoTime, outTick);
}

extern class CExecuteClientCmdForCommandSystem : public IExecuteClientCmdForCommandSystem {
public:
    virtual void ExecuteClientCmd(const char * value) {
        if(g_VEngineClient) g_VEngineClient->ClientCmd_Unrestricted(value); // // We don't use ExecuteCliendCmd here, because it might be executed at awkward times that make the engine crash (e.g. when using playdemo).
    }
} g_ExecuteClientCmdForCommandSystem;

class CMirvCampath_Time : public IMirvCampath_Time
{
public:
	virtual double GetTime() {
		return g_MirvTime.GetTime();
	}
	virtual double GetCurTime() {
		return g_MirvTime.GetCurTime();
	}
	virtual bool GetCurrentDemoTick(int& outTick) {
		return ::GetCurrentDemoTick(outTick);
	}
	virtual bool GetCurrentDemoTime(double& outDemoTime) {
		return ::GetCurrentDemoTime(outDemoTime);
	}
	virtual bool GetDemoTickFromDemoTime(double curTime, double time, int& outTick) {
		return ::GetDemoTickFromDemoTime(curTime, time, outTick);
	}
	virtual bool GetDemoTimeFromClientTime(double curTime, double time, double& outDemoTime) {
		return ::GetDemoTimeFromClientTime(curTime, time, outDemoTime);
	}
    virtual bool GetDemoTickFromClientTime(double curTime, double targetTime, int& outTick) {
        return ::GetDemoTickFromClientTime(curTime, targetTime, outTick);
    }
} g_MirvCampath_Time;

class CMirvSkip_GotoDemoTick : public IMirvSkip_GotoDemoTick {
	virtual void GotoDemoTick(int tick) {
        std::ostringstream oss;
        oss << "demo_gototick " << tick;
        g_VEngineClient->ExecuteClientCmd(oss.str().c_str());
	}
} g_MirvSkip_GotoDemoTick;

CON_COMMAND(mirv_skip, "for skipping through demos (uses demo_gototick)")
{
    MirvSkip_ConsoleCommand(args, &g_MirvCampath_Time, &g_MirvSkip_GotoDemoTick);
}

class CMirvCampath_Camera : public IMirvCampath_Camera
{
public:
	virtual SMirvCameraValue GetCamera() {
		return SMirvCameraValue(
			g_Hook_VClient_RenderView.LastCameraOrigin[0],
			g_Hook_VClient_RenderView.LastCameraOrigin[1],
			g_Hook_VClient_RenderView.LastCameraOrigin[2],
			g_Hook_VClient_RenderView.LastCameraAngles[0],
			g_Hook_VClient_RenderView.LastCameraAngles[1],
			g_Hook_VClient_RenderView.LastCameraAngles[2],
			g_Hook_VClient_RenderView.LastCameraFov
		);
	}
} g_MirvCampath_Camera;


class CMirvCampath_Drawer : public IMirvCampath_Drawer
{
public:
	virtual bool GetEnabled() {
		return g_CampathDrawer.Draw_get();
	}
	virtual void SetEnabled(bool value) {
		g_CampathDrawer.Draw_set(value);
	}
	virtual bool GetDrawKeyframeAxis() {
		return g_CampathDrawer.GetDrawKeyframeAxis();
	}
	virtual void SetDrawKeyframeAxis(bool value) {
		g_CampathDrawer.SetDrawKeyframeAxis(value);
	}
	virtual bool GetDrawKeyframeCam() {
		return g_CampathDrawer.GetDrawKeyframeCam();
	}
	virtual void SetDrawKeyframeCam(bool value) {
		g_CampathDrawer.SetDrawKeyframeCam(value);
	}

	virtual float GetDrawKeyframeIndex() { return g_CampathDrawer.GetDrawKeyframeIndex(); }
	virtual void SetDrawKeyframeIndex(float value) { g_CampathDrawer.SetDrawKeyframeIndex(value); }

} g_MirvCampath_Drawer;
 
// Observe the native demo_gototick callback as well as asynchronous skipping.
// A short seek can begin and finish between render callbacks.
namespace
{
using DemoSeekCallback = void(__cdecl *)(const void *);
DemoSeekCallback g_NativeDemoSeek = nullptr, g_NativeDemoPlay = nullptr, g_NativeTimedemo = nullptr;
void __cdecl ObserveNativeDemoSeek(const void *args)
{
	int count = 0;
	if (args)
		std::memcpy(&count, args, sizeof(count));
	bool track =
	    count >= 2 && !MirvCampathPreview_IsSeeking() && g_VEngineClient && g_VEngineClient->IsPlayingDemo();
	int before = -1;
	if (track)
	{
		GetCurrentDemoTick(before);
		g_CommandSystem.BeginTickMarkerSeek();
	}
	g_NativeDemoSeek(args);
	if (track && !g_VEngineClient->IsSkippingDemo())
	{
		int after = -1;
		if (GetCurrentDemoTick(after) && after != before)
			g_CommandSystem.EndTickMarkerSeek(after);
		else
			g_CommandSystem.CancelTickMarkerSeek();
	}
}
void RememberNativeDemoFile(const void *args)
{
	// Both TF2 console-interface variants use the public Source CCommand layout.
	if (args)
	{
		const auto &command = *static_cast<const SOURCESDK::CCommand_004 *>(args);
		if (command.ArgC() >= 2)
		{
			MirvFix_PlayerRepairNewDemo(command.Arg(1));
			MirvPovSpectate_SetPlayer(0);
			MirvCam_NotifyDemoFile(command.Arg(1), g_VEngineClient ? g_VEngineClient->GetGameDirectory() : nullptr);
#if AFX_ENABLE_GUI
			AfxHookSource::CameraOverlay::NotifyDemoPlaybackFile(command.Arg(1));
#endif
		}
	}
}
void __cdecl ObserveNativeDemoPlay(const void *args)
{
	RememberNativeDemoFile(args);
	g_CommandSystem.EnableTickMarkers(false);
	g_CommandSystem.CancelTickMarkerSeek();
	g_NativeDemoPlay(args);
}
void __cdecl ObserveNativeTimedemo(const void *args)
{
	RememberNativeDemoFile(args);
	g_CommandSystem.EnableTickMarkers(false);
	g_CommandSystem.CancelTickMarkerSeek();
	g_NativeTimedemo(args);
}
} // namespace

bool MirvCampath_CommandSeekObserverReady()
{
	return g_NativeDemoSeek && g_NativeDemoPlay;
}
void MirvCampath_ObserveDemoSeeks(void *command, void *play, void *timedemo, size_t callbackOffset)
{
	if (g_NativeDemoSeek || !command || !play ||
	    (g_SourceSdkVer != SourceSdkVer_TF2 && g_SourceSdkVer != SourceSdkVer_TF2Classified))
		return;
	auto callbackAt = [&](void *object) -> DemoSeekCallback {
		if (!object)
			return nullptr;
		DemoSeekCallback callback = nullptr;
		std::memcpy(&callback, static_cast<const char *>(object) + callbackOffset, sizeof(callback));
		MEMORY_BASIC_INFORMATION info = {};
		if (!callback || !VirtualQuery(reinterpret_cast<void *>(callback), &info, sizeof(info)) ||
		    (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
		    !(info.Protect &
		      (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
			return nullptr;
		return callback;
	};
	g_NativeDemoSeek = callbackAt(command);
	g_NativeDemoPlay = callbackAt(play);
	g_NativeTimedemo = callbackAt(timedemo);
	if (!g_NativeDemoSeek || !g_NativeDemoPlay)
	{
		g_NativeDemoSeek = g_NativeDemoPlay = g_NativeTimedemo = nullptr;
		return;
	}
	LONG error = DetourTransactionBegin();
	if (error == NO_ERROR)
	{
		error = DetourUpdateThread(GetCurrentThread());
		if (error == NO_ERROR)
			error = DetourAttach(reinterpret_cast<PVOID *>(&g_NativeDemoSeek),
			                     reinterpret_cast<PVOID>(ObserveNativeDemoSeek));
		if (error == NO_ERROR)
			error = DetourAttach(reinterpret_cast<PVOID *>(&g_NativeDemoPlay),
			                     reinterpret_cast<PVOID>(ObserveNativeDemoPlay));
		if (error == NO_ERROR && g_NativeTimedemo)
			error = DetourAttach(reinterpret_cast<PVOID *>(&g_NativeTimedemo),
			                     reinterpret_cast<PVOID>(ObserveNativeTimedemo));
		if (error == NO_ERROR)
			error = DetourTransactionCommit();
		else
			DetourTransactionAbort();
	}
	if (error != NO_ERROR)
	{
		g_NativeDemoSeek = g_NativeDemoPlay = g_NativeTimedemo = nullptr;
		Tier0_Warning("Sequencer command execution unavailable: native seek observer failed (%ld).\n",
		              long(error));
	}
}

// Campath preview uses the existing CamPath evaluator and mirv_input free camera.
static bool g_CampathPreviewActive = false;
static bool g_CampathPreviewForward = false;
static bool g_CampathPreviewBackward = false;
static double g_CampathPreviewTime = 0.0;
static CamPathValue g_CampathPreviewValue;
static int g_CampathPreviewFrame = -1;
static DWORD g_CampathPreviewLastMs = 0;
// 0 disables the dedicated toggle key.
static UINT g_CampathPreviewToggleKey = 0;
static bool g_CampathPreviewToggleHeld = false;
static bool g_CampathPreviewUndoHeld = false;
static bool g_CampathPreviewEditHeld[256] = {};
static bool g_CampathRightCtrlHeld = false, g_CampathRightCtrlChord = false;
// Drive cached scrubbing from frame updates, independently of Windows' repeat
// messages. Keep ownership in the existing edit-held table for key-up handoff.
struct CampathCacheNavigationKey
{
	UINT Key;
	DWORD StartAt, LastUpdate;
	bool Armed;
};
static CampathCacheNavigationKey g_CampathCacheNavigation[] = {
    {VK_LEFT, 0, 0, false}, {VK_RIGHT, 0, 0, false}, {VK_UP, 0, 0, false}, {VK_DOWN, 0, 0, false}};
static void CampathPreview_StopCachedNavigation()
{
	for (auto &key : g_CampathCacheNavigation)
		key.Armed = false;
}
static void CampathPreview_UpdateCachedNavigation()
{
	if (!g_CampathRightCtrlHeld || !AfxHookSource::CameraOverlay::SceneCachePreviewActive() ||
	    g_Hook_VClient_RenderView.IsMenuActive())
	{
		CampathPreview_StopCachedNavigation();
		return;
	}
	const DWORD now = GetTickCount();
	for (size_t index = 0; index < std::size(g_CampathCacheNavigation); ++index)
	{
		auto &key = g_CampathCacheNavigation[index];
		const auto &opposite = g_CampathCacheNavigation[index ^ 1];
		if (!key.Armed || !g_CampathPreviewEditHeld[key.Key])
			continue;
		if (opposite.Armed && g_CampathPreviewEditHeld[opposite.Key])
		{
			key.StartAt = now;
			key.LastUpdate = now;
			continue;
		}
		const int32_t elapsed = static_cast<int32_t>(now - key.StartAt);
		if (elapsed < 0)
			continue;
		const DWORD milliseconds = (std::min)(DWORD(100), now - key.LastUpdate);
		key.LastUpdate = now;
		AfxHookSource::CameraOverlay::SceneCacheScrubKey(key.Key, milliseconds * .001);
	}
}
static int g_CampathSeekMode = 0, g_CampathSeekTarget = -1, g_CampathSeekFrom = 0,
		   g_CampathSeekPendingMode = 0;
static double g_CampathSeekScale = 0, g_CampathSeekPendingScale = 0;
static DWORD g_CampathSeekStarted = 0;
bool MirvCampathPreview_IsSeeking() { return g_CampathSeekTarget >= 0; }
int MirvCampathPreview_GetSeekMode()
{
	return g_CampathSeekMode;
}
double MirvCampathPreview_GetSeekScale()
{
	return g_CampathSeekScale;
}
bool MirvCampathPreview_SetSeekOptions(int mode, double scale)
{
	if (mode < 0 || mode > 2 || !std::isfinite(scale) || scale < 0 || scale > 100)
		return false;
	g_CampathSeekMode = mode;
	g_CampathSeekScale = scale;
	return true;
}
bool MirvCampathPreview_SeekTick(int tick)
{
	if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo() || tick < 0 ||
		!GetCurrentDemoTick(g_CampathSeekFrom))
		return false;
	if (auto *demo = g_VEngineClient->GetDemoInfoEx())
		if (demo->GetDemoPlaybackTotalTicks() > 0)
			tick = (std::min)(tick, demo->GetDemoPlaybackTotalTicks() - 1);
	MirvCameraCollisionReset();
	g_CommandSystem.BeginTickMarkerSeek();
	g_CampathSeekTarget = tick;
	g_CampathSeekPendingMode = g_CampathSeekMode;
	g_CampathSeekPendingScale = g_CampathSeekScale;
	g_CampathSeekStarted = GetTickCount();
	std::ostringstream command;
	command << "demo_timescale 1;demo_resume;demo_gototick " << tick << " 0 1";
	g_VEngineClient->ClientCmd_Unrestricted(command.str().c_str());
	return true;
}
static void CampathPreview_FinishSeek()
{
	if (g_CampathSeekTarget < 0 || !g_VEngineClient)
		return;
	int tick;
	if (!g_VEngineClient->IsPlayingDemo())
	{
		g_CampathSeekTarget = -1;
		g_CommandSystem.CancelTickMarkerSeek();
		Tier0_Warning("Camera seek did not complete; after-seek behavior was not applied.\n");
		return;
	}
	if (!GetCurrentDemoTick(tick))
		return;
	const bool arrived = g_CampathSeekFrom <= g_CampathSeekTarget
							 ? tick >= g_CampathSeekTarget
							 : tick < g_CampathSeekFrom && tick >= g_CampathSeekTarget - 1;
	if (!arrived)
	{
		if (GetTickCount() - g_CampathSeekStarted > 120000)
		{
			g_CampathSeekTarget = -1;
			g_CommandSystem.CancelTickMarkerSeek();
			Tier0_Warning("Camera seek timed out before reaching its target.\n");
		}
		return;
	}
	std::ostringstream command;
	if (g_CampathSeekPendingMode == 1)
		command << "demo_timescale 1;demo_pause";
	else
		command << "demo_timescale " << (g_CampathSeekPendingMode == 2 ? 1 : g_CampathSeekPendingScale)
				<< ";demo_resume";
	g_CampathSeekTarget = -1;
	g_CommandSystem.EndTickMarkerSeek(tick);
	g_VEngineClient->ClientCmd_Unrestricted(command.str().c_str());
}

static void CampathPreview_StopTravel()
{
	g_CampathPreviewForward = false;
	g_CampathPreviewBackward = false;
}

static bool CampathPreview_IsRepeatKey(LPARAM lParam)
{
	return 0 != (lParam & (1LL << 30));
}

static UINT CampathPreview_ParseToggleKey(const char * name)
{
	if (!name || !*name)
		return 0;
	if (0 == _stricmp(name, "none") || 0 == _stricmp(name, "off"))
		return 0;

	if (!name[1])
	{
		const char c = name[0];
		if (c >= 'a' && c <= 'z')
			return (UINT)(c - 'a' + 'A');
		if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
			return (UINT)c;
	}

	if (name[0] == 'f' || name[0] == 'F')
	{
		char * end = nullptr;
		const long f = strtol(name + 1, &end, 10);
		if (end != name + 1 && !*end && f >= 1 && f <= 12)
			return VK_F1 + (UINT)(f - 1);
	}

	if (0 == _stricmp(name, "insert")) return VK_INSERT;
	if (0 == _stricmp(name, "home")) return VK_HOME;
	if (0 == _stricmp(name, "end")) return VK_END;
	if (0 == _stricmp(name, "pageup")) return VK_PRIOR;
	if (0 == _stricmp(name, "pagedown")) return VK_NEXT;
	return 0;
}

// Keyframes can be previewed even when the path cannot be interpolated.
static bool CampathPreview_CanShow(const CamPath & path)
{
	return path.GetSize() != 0;
}

static CamPathIterator CampathPreview_FindNearestKeyframe(CamPath & path, double time)
{
	CamPathIterator nearest = path.GetBegin();
	double nearestDistance = std::fabs(nearest.GetTime() - time);

	for (CamPathIterator it = path.GetBegin(); it != path.GetEnd(); ++it)
	{
		const double distance = std::fabs(it.GetTime() - time);
		if (distance < nearestDistance)
		{
			nearest = it;
			nearestDistance = distance;
		}
	}

	return nearest;
}

static bool CampathPreview_SetCamera()
{
	CamPath & path = g_Hook_VClient_RenderView.m_CamPath;
	MirvInput * input = g_Hook_VClient_RenderView.m_MirvInput;
	if (!input || !CampathPreview_CanShow(path))
		return false;

	if (g_CampathPreviewTime < path.GetLowerBound())
		g_CampathPreviewTime = path.GetLowerBound();
	if (g_CampathPreviewTime > path.GetUpperBound())
		g_CampathPreviewTime = path.GetUpperBound();

	CamPathValue value;
	if (path.CanEval())
	{
		value = path.Eval(g_CampathPreviewTime);
	}
	else
	{
		// Without interpolation, use the nearest actual keyframe and its time.
		CamPathIterator nearest = CampathPreview_FindNearestKeyframe(path, g_CampathPreviewTime);
		g_CampathPreviewTime = nearest.GetTime();
		value = nearest.GetValue();
	}

	const Afx::Math::QEulerAngles angles = value.R.ToQREulerAngles().ToQEulerAngles();
	input->SetCameraControlMode(true);
	input->SetTx((float)value.X);
	input->SetTy((float)value.Y);
	input->SetTz((float)value.Z);
	input->SetRx((float)angles.Pitch);
	input->SetRy((float)angles.Yaw);
	input->SetRz((float)angles.Roll);
	input->SetFov((float)value.Fov);
	g_CampathPreviewValue = value;
	return true;
}

static bool CampathPreview_Enter()
{
	if (MirvCam_SequenceEnabled() ||
		(!g_Hook_VClient_RenderView.m_CamPath.GetSize() && MirvCam_CameraCount()))
		return MirvCam_SetPreviewNavigation(MirvCam_RigNavigation());
	MirvCam_SetRigNavigation(false);
	CamPath & path = g_Hook_VClient_RenderView.m_CamPath;
	if (!g_Hook_VClient_RenderView.IsInstalled() || !CampathPreview_CanShow(path) || !g_Hook_VClient_RenderView.m_MirvInput)
	{
		Tier0_Warning("Campath preview: no usable keyframes or free camera is unavailable.\n");
		return false;
	}

	if (!g_CampathPreviewActive)
	{
		const double t = AfxHookSource::CameraOverlay::EditingClientTime(g_MirvTime.GetTime()) - path.GetOffset();
		g_CampathPreviewTime = t < path.GetLowerBound() ? path.GetLowerBound() : (t > path.GetUpperBound() ? path.GetUpperBound() : t);
	}

	g_CampathPreviewActive = true;
	g_CampathPreviewFrame = -1;
	g_CampathPreviewLastMs = GetTickCount();
	CampathPreview_StopTravel();
	CampathPreview_SetCamera();
	Tier0_Msg("Campath preview active.\n");
	return true;
}

static void CampathPreview_Exit()
{
	const bool wasActive = g_CampathPreviewActive;
	if (wasActive)
		CampathPreview_SetCamera();
	g_CampathPreviewActive = false;
	CampathPreview_StopTravel();
	g_CampathPreviewLastMs = 0;
	if (wasActive && MirvCam_SequenceEnabled() && g_Hook_VClient_RenderView.m_MirvInput)
		g_Hook_VClient_RenderView.m_MirvInput->SetCameraControlMode(false);
	Tier0_Msg("Campath preview exited; free camera retained.\n");
}

bool MirvCampathPreview_IsActive()
{
	return g_CampathPreviewActive || MirvCam_RigPreviewActive();
}
bool MirvCampathPreview_GetCamera(CamPathValue &value)
{
	if (MirvCam_RigPreviewActive() || !g_CampathPreviewActive ||
		!g_Hook_VClient_RenderView.m_CamPath.GetSize())
		return false;
	value = g_CampathPreviewValue;
	return true;
}
bool MirvCampathPreview_SetActive(bool active)
{
	if (active && (MirvCam_SequenceEnabled() || MirvCam_RigNavigation() ||
				   !g_Hook_VClient_RenderView.m_CamPath.GetSize()))
		return MirvCam_SetPreviewNavigation(MirvCam_RigNavigation());
	if (MirvCam_RigPreviewActive()) MirvCam_EndRigPreview();
	if (active)
		return CampathPreview_Enter();
	CampathPreview_Exit();
	return true;
}
double MirvCampathPreview_GetTime()
{
	return MirvCam_SequencePreviewActive()
			   ? MirvCam_SequencePreviewTime() - g_Hook_VClient_RenderView.m_CamPath.GetOffset()
			   : g_CampathPreviewTime;
}
bool MirvCampathPreview_SetTime(double time)
{
	if (MirvCam_SequenceEnabled() && !MirvCam_SequencePreviewActive())
		MirvCam_SetPreviewNavigation(MirvCam_RigNavigation());
	if (MirvCam_SequencePreviewActive())
		return MirvCam_SetSequencePreviewTime(time + g_Hook_VClient_RenderView.m_CamPath.GetOffset());
	if (MirvCam_RigPreviewActive())
		return false;
	if (!std::isfinite(time))
		return false;
	if (!g_CampathPreviewActive && !CampathPreview_Enter())
		return false;
	g_CampathPreviewTime = time;
	CampathPreview_StopTravel();
	const bool result = CampathPreview_SetCamera();
	if (result)
		AfxHookSource::CameraOverlay::SceneCacheFollowCameraTime(
			g_CampathPreviewTime + g_Hook_VClient_RenderView.m_CamPath.GetOffset());
	return result;
}
bool MirvCampathPreview_Seek()
{
	auto &path = g_Hook_VClient_RenderView.m_CamPath;
	int tick = -1;
	if (!g_VEngineClient || (!g_CampathPreviewActive && !MirvCam_SequencePreviewActive()) ||
		!g_MirvCampath_Time.GetDemoTickFromClientTime(g_MirvTime.GetTime(),
													  MirvCam_SequencePreviewActive()
														  ? MirvCam_SequencePreviewTime()
														  : g_CampathPreviewTime + path.GetOffset(),
													  tick) ||
		tick < 0)
		return false;
	return MirvCampathPreview_SeekTick(tick);
}

// Called before the mirv_input view override is evaluated.
void MirvCampathPreview_Update()
{
	CampathPreview_FinishSeek();
	static int historyFrame = -1;
	if (historyFrame != g_MirvTime.GetFrameCount())
	{
		historyFrame = g_MirvTime.GetFrameCount();
		AfxHookSource::CameraOverlay::UpdateHistory();
	}
	CampathPreview_UpdateCachedNavigation();
	static DWORD sequenceLastMs = 0;
	static int sequenceFrame = -1;
	if (MirvCam_SequencePreviewActive())
	{
		const int frame = g_MirvTime.GetFrameCount();
		const DWORD now = GetTickCount();
		if (sequenceFrame != frame)
		{
			sequenceFrame = frame;
			const DWORD elapsed = sequenceLastMs ? (std::min)(DWORD(100), now - sequenceLastMs) : 0;
			sequenceLastMs = now;
			if (g_Hook_VClient_RenderView.IsMenuActive() && !AfxHookSource::CameraOverlay::IsOpen())
			{
				MirvCam_PreviewKey(VK_LEFT, false, false);
				MirvCam_PreviewKey(VK_RIGHT, false, false);
			}
			else
			{
				double scale = 1;
				if (g_VEngineClient)
					if (auto *demo = g_VEngineClient->GetDemoInfoEx())
						scale = demo->GetDemoPlaybackTimeScale();
				MirvCam_UpdateSequencePreview(elapsed * .001 * (scale > 0 ? scale : 1));
			}
		}
		return;
	}
	sequenceLastMs = 0;
	sequenceFrame = -1;
	if (MirvCam_RigPreviewActive() || !g_CampathPreviewActive)
		return;

	// Do not re-enable free camera after it was explicitly exited.
	if (!g_Hook_VClient_RenderView.m_MirvInput ||
		!g_Hook_VClient_RenderView.m_MirvInput->GetCameraControlMode())
	{
		g_CampathPreviewActive = false;
		CampathPreview_StopTravel();
		g_CampathPreviewLastMs = 0;
		return;
	}

	// Ignore held navigation keys while the console or menu owns input.
	if (g_Hook_VClient_RenderView.IsMenuActive())
	{
		CampathPreview_StopTravel();
		g_CampathPreviewLastMs = GetTickCount();
		// Editor ownership suppresses navigation, while keeping the evaluated
		// camera live. Only Source's own menus suspend preview evaluation.
		if (g_Hook_VClient_RenderView.IsSourceUiActive() && !AfxHookSource::CameraOverlay::IsOpen())
			return;
	}

	CamPath & path = g_Hook_VClient_RenderView.m_CamPath;
	if (!CampathPreview_CanShow(path))
	{
		// Prefer existing cameras when the last keyframe disappears.
		if (MirvCam_CameraCount())
		{
			MirvCam_SetPreviewNavigation(true);
			return;
		}
		// Undoing the first capture must leave preview alive so redo still works.
		CampathPreview_StopTravel();
		g_CampathPreviewLastMs = 0;
		return;
	}

	const double previousTime = g_CampathPreviewTime;
	// RenderView can run more than once per game frame.
	const int frame = g_MirvTime.GetFrameCount();
	if (frame != g_CampathPreviewFrame)
	{
		g_CampathPreviewFrame = frame;
		const DWORD nowMs = GetTickCount();
		const DWORD elapsedMs = g_CampathPreviewLastMs ? nowMs - g_CampathPreviewLastMs : 0;
		g_CampathPreviewLastMs = nowMs;
		const int direction = (g_CampathPreviewForward ? 1 : 0) - (g_CampathPreviewBackward ? 1 : 0);
		if (direction && path.CanEval())
		{
			float scale = 1.0f;
			if (g_VEngineClient)
			{
				WrpVEngineClientDemoInfoEx * demo = g_VEngineClient->GetDemoInfoEx();
				if (demo)
					scale = demo->GetDemoPlaybackTimeScale();
			}
			// A paused demo must not prevent preview navigation.
			if (!(scale > 0.0f))
				scale = 1.0f;
			const float dt = (float)(elapsedMs > 100 ? 100 : elapsedMs) / 1000.0f;
			g_CampathPreviewTime += direction * (double)dt * (double)scale;
		}
	}

	CampathPreview_SetCamera();
	if (g_CampathPreviewTime != previousTime)
		AfxHookSource::CameraOverlay::SceneCacheFollowCameraTime(g_CampathPreviewTime + path.GetOffset());
}

static bool CampathPreview_GotoIndex(int index)
{
	CamPath & path = g_Hook_VClient_RenderView.m_CamPath;
	if (index < 0 || (size_t)index >= path.GetSize())
		return false;

	CamPathIterator it = path.GetBegin();
	for (int i = 0; i < index; ++i)
		++it;

	g_CampathPreviewTime = it.GetTime();
	if (!CampathPreview_SetCamera())
		return false;

	AfxHookSource::CameraOverlay::SceneCacheStopScrub();
	// Keep the selected keyframe editable through HLAE's regular campath commands.
	path.SelectNone();
	path.SelectAdd((size_t)index, (size_t)index);
	AfxHookSource::CameraOverlay::SceneCacheFollowCameraTime(g_CampathPreviewTime + path.GetOffset());
	return true;
}

static void CampathPreview_StepKeyframe(int direction)
{
	if (!g_CampathPreviewActive)
		return;

	CamPath & path = g_Hook_VClient_RenderView.m_CamPath;
	int index = 0;
	if (direction > 0)
	{
		for (CamPathIterator it = path.GetBegin(); it != path.GetEnd(); ++it, ++index)
		{
			if (it.GetTime() > g_CampathPreviewTime + 0.00001)
			{
				CampathPreview_GotoIndex(index);
				return;
			}
		}
	}
	else
	{
		int previous = -1;
		for (CamPathIterator it = path.GetBegin(); it != path.GetEnd(); ++it, ++index)
		{
			if (it.GetTime() >= g_CampathPreviewTime - 0.00001)
				break;
			previous = index;
		}
		if (previous >= 0)
			CampathPreview_GotoIndex(previous);
	}
}

// The HLAE window procedure handles preview keys before regular mirv_input controls.
bool MirvCampathPreview_KeyEvent(UINT message, WPARAM key, LPARAM lParam)
{
	const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
	const bool up = message == WM_KEYUP || message == WM_SYSKEYUP;
	if (!down && !up)
		return false;
	const bool rightCtrl = key == VK_RCONTROL || (key == VK_CONTROL && (lParam & (1LL << 24)));
	if (up && rightCtrl && g_CampathRightCtrlHeld)
	{
		g_CampathRightCtrlHeld = false;
		CampathPreview_StopCachedNavigation();
		if (!g_CampathRightCtrlChord && (g_CampathPreviewActive || MirvCam_SequencePreviewActive()) &&
			!g_Hook_VClient_RenderView.IsMenuActive())
			MirvCampathPreview_Seek();
		return true;
	}
	if (down && g_CampathRightCtrlHeld && !rightCtrl)
		g_CampathRightCtrlChord = true;

	// Consume the matching release even if Ctrl or preview was released first.
	if (up && key == 'Z' && g_CampathPreviewUndoHeld)
	{
		g_CampathPreviewUndoHeld = false;
		return true;
	}

	if (up && key < 256 && g_CampathPreviewEditHeld[key])
	{
		g_CampathPreviewEditHeld[key] = false;
		return true;
	}

	if (g_Hook_VClient_RenderView.IsMenuActive())
	{
		CampathPreview_StopTravel();
		g_CampathPreviewToggleHeld = false;
		return false;
	}

	// Handle the toggle even when preview is inactive, before mirv_input sees it.
	if (g_CampathPreviewToggleKey && key == g_CampathPreviewToggleKey)
	{
		if (up)
			g_CampathPreviewToggleHeld = false;
		else if (!g_CampathPreviewToggleHeld && !CampathPreview_IsRepeatKey(lParam))
		{
			g_CampathPreviewToggleHeld = true;
			if (MirvCam_RigPreviewActive())
				MirvCam_EndRigPreview();
			else if (g_CampathPreviewActive)
				CampathPreview_Exit();
			else
				MirvCampathPreview_SetActive(true);
		}
		return true;
	}

	// Tab changes the preview's navigation domain, never while typing in the overlay.
	if (key == VK_TAB && MirvCampathPreview_IsActive() && !AfxHookSource::CameraOverlay::IsOpen() &&
		!(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_SHIFT) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000))
	{
		if (down && !CampathPreview_IsRepeatKey(lParam))
		{
			g_CampathPreviewEditHeld[VK_TAB] = true;
			MirvCam_TogglePreviewNavigation();
		}
		return true;
	}

	if (g_CampathRightCtrlHeld &&
		AfxHookSource::CameraOverlay::SceneCacheNavigationKey(static_cast<unsigned int>(key), false))
	{
		CampathPreview_StopTravel();
		if (down && key < 256 && !g_CampathPreviewEditHeld[key])
		{
			g_CampathPreviewEditHeld[key] = true;
			AfxHookSource::CameraOverlay::SceneCacheNavigationKey(static_cast<unsigned int>(key), true);
			for (auto &held : g_CampathCacheNavigation)
				if (held.Key == key)
				{
					held.StartAt = GetTickCount() + 300;
					held.LastUpdate = held.StartAt;
					held.Armed = true;
				}
		}
		return true;
	}
	if (down && key == 'Z' && g_CampathPreviewUndoHeld)
		return true;
	// Keep repeats owned until key-up, even if Right Ctrl was released first.
	if (down && key < 256 && g_CampathPreviewEditHeld[key])
		return true;
	if (!AfxHookSource::CameraOverlay::IsOpen() && !g_Hook_VClient_RenderView.IsMenuActive() &&
	    MirvCam_PreviewKey(unsigned(key), down, CampathPreview_IsRepeatKey(lParam))) return true;
	if (!g_CampathPreviewActive && !AfxHookSource::CameraOverlay::SceneCachePreviewActive() &&
		!MirvCam_RigPreviewActive())
		return false;
	if (rightCtrl)
	{
		if (down && !CampathPreview_IsRepeatKey(lParam))
		{
			g_CampathRightCtrlHeld = true;
			g_CampathRightCtrlChord = false;
		}
		return true;
	}

	if (!g_CampathPreviewActive && !MirvCam_RigPreviewActive())
		return false;

	if (key == 'Z' && (g_CampathPreviewUndoHeld || (down && (GetKeyState(VK_CONTROL) & 0x8000))))
	{
		if (down && !g_CampathPreviewUndoHeld && !CampathPreview_IsRepeatKey(lParam))
		{
			g_CampathPreviewUndoHeld = true;
			AfxHookSource::CameraOverlay::HistoryUndo((GetKeyState(VK_SHIFT) & 0x8000) != 0);
			// Undo may leave preview and release its held keys; keep this chord owned until key-up.
			g_CampathPreviewUndoHeld = true;
		}
		return true;
	}
	if (!g_CampathPreviewActive)
		return false;
	const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0,
			   shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
	if (key == 'E' || key == 'Y' || key == VK_DELETE || (key == 'A' && control))
	{
		if (down && key < 256 && !g_CampathPreviewEditHeld[key] && !CampathPreview_IsRepeatKey(lParam))
		{
			g_CampathPreviewEditHeld[key] = true;
			if (key == VK_DELETE)
			{
				AfxHookSource::CameraOverlay::BeginEdit();
				g_Hook_VClient_RenderView.m_CamPath.DeleteSelected();
				AfxHookSource::CameraOverlay::FinishEdit();
			}
			else if (key == 'E')
			{
				if (control)
				{
					if (!shift)
						AfxHookSource::CameraOverlay::PreviewInsert();
				}
				else
					AfxHookSource::CameraOverlay::PreviewCapture(shift);
			}
			else if (key == 'Y')
				AfxHookSource::CameraOverlay::PreviewHold(shift);
			else if (shift)
				AfxHookSource::CameraOverlay::PreviewAnchor();
			else
				AfxHookSource::CameraOverlay::PreviewSelectAll();
		}
		return true;
	}

	if (key != VK_LEFT && key != VK_RIGHT && key != VK_UP && key != VK_DOWN
		&& key != VK_HOME && key != VK_END)
		return false;

	if (down)
		AfxHookSource::CameraOverlay::SceneCacheStopScrub();

	if (key == VK_LEFT || key == VK_RIGHT)
	{
		CamPath & path = g_Hook_VClient_RenderView.m_CamPath;
		if (path.CanEval())
		{
			if (key == VK_LEFT)
				g_CampathPreviewBackward = down;
			else
				g_CampathPreviewForward = down;
		}
		else if (down && !CampathPreview_IsRepeatKey(lParam))
		{
			// Without interpolation, move between actual keyframes.
			CampathPreview_StepKeyframe(key == VK_RIGHT ? 1 : -1);
		}
	}
	else if (down && !CampathPreview_IsRepeatKey(lParam))
	{
		if (key == VK_HOME || key == VK_END)
		{
			CampathPreview_StopTravel();
			g_CampathPreviewLastMs = GetTickCount();
			CamPath & path = g_Hook_VClient_RenderView.m_CamPath;
			if (path.GetSize() != 0)
				CampathPreview_GotoIndex(key == VK_HOME ? 0 : (int)path.GetSize() - 1);
		}
		else
		{
			CampathPreview_StepKeyframe(key == VK_UP ? 1 : -1);
		}
	}
	return true;
}

void MirvCampathPreview_ReleaseKeys()
{
	MirvCam_PreviewKey(VK_LEFT, false, false);
	MirvCam_PreviewKey(VK_RIGHT, false, false);
	CampathPreview_StopCachedNavigation();
	AfxHookSource::CameraOverlay::SceneCacheStopScrub();
	CampathPreview_StopTravel();
	g_CampathPreviewToggleHeld = false;
	g_CampathPreviewUndoHeld = false;
	for (auto &held : g_CampathPreviewEditHeld)
		held = false;
	g_CampathRightCtrlHeld = false;
	g_CampathRightCtrlChord = false;
}

static void CampathPreview_PrintHelp()
{
	Tier0_Msg(
		"mirv_campath preview enter - Preview the enabled sequence, otherwise available cameras/keyframes.\n"
		"mirv_campath preview toggle - Toggle Preview Mode on/off.\n"
		"mirv_campath preview toggleKey <key|none> - Set a dedicated key (letters, digits, F1..F12, insert, "
		"home, end, pageup, pagedown).\n"
		"mirv_campath preview <index> - Select a keyframe (0-based).\n"
		"mirv_campath preview interp <0..1> - Position between nearest keyframe and the following one.\n"
		"mirv_campath preview undo|redo - Undo / redo camera path edits.\n"
		"CTRL+Z undoes; CTRL+SHIFT+Z redoes in preview, including edits made with the overlay closed.\n"
		"mirv_campath preview seek - Seek the demo to the current preview time.\n"
		"mirv_campath preview exit - Leave preview, retaining the free camera pose.\n"
		"mirv_campath preview afterSeek timescale <0..100>|pause|continue - Default: timescale 0.\n"
		"E captures; Shift+E replaces; Ctrl+E inserts at preview time; Y captures hold release; Shift+Y "
		"clears it; RCtrl seeks.\n"
		"Ctrl+A selects all; Ctrl+Shift+A anchors the selection using its first key.\n"
		"Preview keys (console closed): UP/DOWN select next/previous; HOME/END select first/last.\n"
		"LEFT/RIGHT scrub interpolated paths, or step through keyframes if interpolation is unavailable.\n"
		"HOME/END jump without seeking the demo (unless assigned as toggleKey); use preview seek to seek.\n");
}

CON_COMMAND(mirv_cache_owned_particles, "Experimental owned native particle leaves: 0 off, 1 compare, 2 compare and reuse")
{
    if(args->ArgC()==2&&(!std::strcmp(args->ArgV(1),"0")||!std::strcmp(args->ArgV(1),"1")||!std::strcmp(args->ArgV(1),"2")))
        if(!AfxHookSource::CameraOverlay::SceneSetOwnedParticleMode(atoi(args->ArgV(1)))){
            Tier0_Msg("Owned particle mode cannot change during an active benchmark.\n");return;
        }
    Tier0_Msg("mirv_cache_owned_particles 0|1|2 (current %d; default 0, experimental)\n",AfxHookSource::CameraOverlay::SceneOwnedParticleMode());
}

CON_COMMAND(mirv_cache, "Record and preview historical scene poses")
{
	if (args->ArgC() > 1 && _stricmp(args->ArgV(1), "help") && !g_Hook_VClient_RenderView.IsInstalled())
	{
		Tier0_Warning("Error: Hook not installed.\n");
		return;
	}
	AfxHookSource::CameraOverlay::SceneCacheConsole(args);
}

CON_COMMAND(mirv_campath, "camera paths")
{
	if (!g_Hook_VClient_RenderView.IsInstalled())
	{
		Tier0_Warning("Error: Hook not installed.\n");
		return;
	}

	if (args->ArgC() == 2 && !_stricmp(args->ArgV(1), "add") &&
		AfxHookSource::CameraOverlay::SceneCachePreviewActive())
	{
		AfxHookSource::CameraOverlay::PreviewCapture(false);
		return;
	}
	// Capture before the first mutation, including console-only editing sessions.
	struct EditScope
	{
		EditScope() { AfxHookSource::CameraOverlay::BeginEdit(); }
		~EditScope() { AfxHookSource::CameraOverlay::FinishEdit(); }
	} editScope;
	auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
	auto &path = g_Hook_VClient_RenderView.m_CamPath;
	if (args->ArgC() >= 2 && !_stricmp(args->ArgV(1), "exportClassic"))
	{
		bool ok = false;
		if (args->ArgC() == 3 || args->ArgC() == 4)
		{
			double fps = 120;
			char *end = nullptr;
			if (args->ArgC() == 4)
				fps = strtod(args->ArgV(3), &end);
			std::wstring file;
			ok = (!end || (end != args->ArgV(3) && !*end)) && std::isfinite(fps) && fps > 0 && fps <= 1000 &&
				 UTF8StringToWideString(args->ArgV(2), file) &&
				 MirvCam_Bake(file.c_str(), "campath", path.GetLowerBound() + path.GetOffset(),
							  path.GetUpperBound() + path.GetOffset(), 1 / fps);
		}
		if (!ok)
			Tier0_Warning("mirv_campath exportClassic <file.xml> [sample fps=120] - Export selected path as "
						  "sampled native linear keys. Editing data is retained.\n");
		return;
	}

	if (args->ArgC() >= 2 && (!_stricmp(args->ArgV(1), "save") || !_stricmp(args->ArgV(1), "load")))
	{
		const bool save = !_stricmp(args->ArgV(1), "save");
		if ((args->ArgC() == 3 || (args->ArgC() == 4 && !_stricmp(args->ArgV(3), "all"))))
		{
			std::wstring file;
			bool success =
				UTF8StringToWideString(args->ArgV(2), file) &&
				(save ? AfxHookSource::CameraOverlay::SaveDocument(file.c_str(), args->ArgC() == 4)
					  : AfxHookSource::CameraOverlay::LoadDocument(file.c_str(), args->ArgC() == 4));
			if (!success)
				Tier0_Warning(
					"Camera path file operation failed; current work / existing file was retained.\n");
		}
		else
			Tier0_Msg("mirv_campath %s <file.xml> [all] - Save / load the selected path, or a collection.\n",
					  args->ArgV(1));
		return;
	}
	if (args->ArgC() >= 2 && !_stricmp(args->ArgV(1), "path"))
	{
		const char *action = args->ArgC() > 2 ? args->ArgV(2) : "list";
		bool ok = false;
		if (!_stricmp(action, "list") && args->ArgC() <= 3)
		{
			for (size_t i = 0; i < paths.GetCount(); ++i)
				Tier0_Msg("%s#%u: %s | %s%s | %s%s\n", i == paths.GetActive() ? "* " : "  ", (unsigned)i,
						  paths.GetName(i).c_str(), paths.IsMuted(i) ? "muted" : "playback",
						  paths.IsSolo(i) ? ", solo" : "", paths.IsVisible(i) ? "visible" : "hidden",
						  paths.IsDirty(i) ? " *" : "");
			return;
		}
		if ((!_stricmp(action, "new") || !_stricmp(action, "duplicate")) && args->ArgC() <= 4)
			ok = paths.NewPath(args->ArgC() == 4 ? args->ArgV(3) : "", !_stricmp(action, "duplicate"));
		else if (!_stricmp(action, "rename") && args->ArgC() == 4)
			ok = paths.Rename(args->ArgV(3));
		else if ((!_stricmp(action, "use") || !_stricmp(action, "remove")) && args->ArgC() == 4)
		{
			char *end = nullptr;
			unsigned long index = strtoul(args->ArgV(3), &end, 10);
			if (end == args->ArgV(3) || *end)
			{
				index = (unsigned long)paths.GetCount();
				for (size_t i = 0; i < paths.GetCount(); ++i)
					if (!_stricmp(paths.GetName(i).c_str(), args->ArgV(3)))
					{
						index = (unsigned long)i;
						break;
					}
			}
			ok = !_stricmp(action, "use") ? paths.Select(index) : paths.Remove(index);
		}
		if ((!_stricmp(action, "mute") || !_stricmp(action, "solo") || !_stricmp(action, "visible")) &&
			args->ArgC() == 4 && (!_stricmp(args->ArgV(3), "0") || !_stricmp(args->ArgV(3), "1")))
		{
			const auto i = paths.GetActive();
			const bool value = atoi(args->ArgV(3)) != 0;
			ok = paths.SetFlags(i, !_stricmp(action, "mute") ? value : paths.IsMuted(i),
								!_stricmp(action, "solo") ? value : paths.IsSolo(i),
								!_stricmp(action, "visible") ? value : paths.IsVisible(i));
		}

		if (!ok)
			Tier0_Msg("mirv_campath path list\nmirv_campath path new|duplicate [name]\nmirv_campath path "
					  "use|remove <0-based index|name>\nmirv_campath path rename <name>\nmirv_campath path "
					  "mute|solo|visible <0|1> - Selected path.\nNames must be "
					  "nonempty and unique. Quote names containing spaces.\n");
		return;
	}
	if (args->ArgC() >= 3 && !_stricmp(args->ArgV(1), "preview") && !_stricmp(args->ArgV(2), "hud"))
	{
		if(args->ArgC()==4) AfxHookSource::CameraOverlay::SetPreviewHud(atoi(args->ArgV(3))!=0);
		Tier0_Msg("mirv_campath preview hud 0|1 - Current: %i\n", AfxHookSource::CameraOverlay::GetPreviewHud());return;
	}
	if (args->ArgC() >= 2 && !_stricmp(args->ArgV(1), "insert"))
	{
		double time = MirvCampathPreview_GetTime();
		char *end = nullptr;
		bool valid = args->ArgC() == 2 ? MirvCampathPreview_IsActive() : args->ArgC() == 3;
		if (args->ArgC() == 3)
		{
			time = strtod(args->ArgV(2), &end);
			valid = end != args->ArgV(2) && !*end;
		}
		if (!valid || !path.Insert(time))
			Tier0_Warning("mirv_campath insert [path seconds] - Split a Custom/Linear curve at the preview "
						  "cursor or supplied interior time.\n");
		return;
	}
	if (args->ArgC() >= 2 && !_stricmp(args->ArgV(1), "keyHold"))
	{
		bool ok = false;
		if (args->ArgC() >= 3)
		{
			char *end = nullptr;
			auto index = strtoul(args->ArgV(2), &end, 10);
			if (end != args->ArgV(2) && !*end && index < path.GetSize())
			{
				auto it = path.GetBegin();
				for (size_t i = 0; i < index; ++i)
					++it;
				double release = g_MirvTime.GetTime() - path.GetOffset();
				bool valid = args->ArgC() == 3;
				if (args->ArgC() == 4)
				{
					if (!_stricmp(args->ArgV(3), "clear"))
					{
						release = it.GetTime();
						valid = true;
					}
					else
					{
						release = strtod(args->ArgV(3), &end);
						valid = end != args->ArgV(3) && !*end;
					}
				}
				ok = valid && path.SetKeyHold(index, release);
			}
		}
		if (!ok)
			Tier0_Warning("mirv_campath keyHold <index> [release path seconds|clear] - Omit release to "
						  "capture current demo time. Release must precede the next different pose.\n");
		return;
	}
	if (args->ArgC() >= 2 && !_stricmp(args->ArgV(1), "retime"))
	{
		char *end = nullptr;
		double duration = args->ArgC() == 3 ? strtod(args->ArgV(2), &end) : 0;
		if (!end || end == args->ArgV(2) || *end || !path.RetimeByDistance(duration))
			Tier0_Warning(
				"mirv_campath retime <total seconds> - Preserve the curve and holds, distributing travel "
				"time by distance. Requires Custom/Linear interpolation and nonzero travel.\n");
		return;
	}
	if (args->ArgC() >= 2 && !_stricmp(args->ArgV(1), "distanceTiming"))
	{
		const bool scope =
			args->ArgC() != 4 || !_stricmp(args->ArgV(3), "position") || !_stricmp(args->ArgV(3), "pose");
		if ((args->ArgC() == 3 || args->ArgC() == 4) && scope &&
			(!_stricmp(args->ArgV(2), "0") || !_stricmp(args->ArgV(2), "1")))
		{
			if (args->ArgC() == 4)
				path.SetDistanceTimingPose(!_stricmp(args->ArgV(3), "pose"));
			path.SetDistanceTiming(atoi(args->ArgV(2)) != 0);
		}
		else
			Tier0_Msg("mirv_campath distanceTiming <0|1> [position|pose] (currently %d, %s) - Retime also "
					  "aligns travel speeds.\n",
					  path.GetDistanceTiming(), path.GetDistanceTimingPose() ? "pose" : "position");
		return;
	}

	if (args->ArgC() == 2 && (! _stricmp("undo", args->ArgV(1)) || ! _stricmp("redo", args->ArgV(1))))
	{
		AfxHookSource::CameraOverlay::HistoryUndo(! _stricmp("redo", args->ArgV(1)));
		return;
	}

	if (2 <= args->ArgC() && 0 == _stricmp("preview", args->ArgV(1)))
	{
		CamPath & path = g_Hook_VClient_RenderView.m_CamPath;
		if (args->ArgC() == 2) { CampathPreview_PrintHelp(); return; }
		const char * cmd = args->ArgV(2);
		if (!_stricmp(cmd, "afterSeek"))
		{
			bool ok = false;
			if (args->ArgC() == 4 && !_stricmp(args->ArgV(3), "pause"))
				ok = MirvCampathPreview_SetSeekOptions(1, g_CampathSeekScale);
			if (args->ArgC() == 4 && !_stricmp(args->ArgV(3), "continue"))
				ok = MirvCampathPreview_SetSeekOptions(2, g_CampathSeekScale);
			if (args->ArgC() == 5 && !_stricmp(args->ArgV(3), "timescale"))
			{
				char *end;
				double scale = strtod(args->ArgV(4), &end);
				ok = end != args->ArgV(4) && !*end && MirvCampathPreview_SetSeekOptions(0, scale);
			}
			if (!ok)
				Tier0_Msg("mirv_campath preview afterSeek timescale <0..100>|pause|continue (mode %d, scale "
						  "%.3f)\n",
						  g_CampathSeekMode, g_CampathSeekScale);
			return;
		}

		if (args->ArgC() == 3 && (! _stricmp(cmd, "undo") || ! _stricmp(cmd, "redo")))
		{
			AfxHookSource::CameraOverlay::HistoryUndo(! _stricmp(cmd, "redo"));
			return;
		}
		if (0 == _stricmp(cmd, "toggleKey")) {
            if (args->ArgC() == 3) {
                Tier0_Msg("Campath preview toggle key: VK %u (0 = disabled).\n", g_CampathPreviewToggleKey);
                return;
            }
            if (args->ArgC() == 4) {
                const char * keyName = args->ArgV(3);
                const UINT key = CampathPreview_ParseToggleKey(keyName);
                if (key == 0 && 0 != _stricmp(keyName, "none") && 0 != _stricmp(keyName, "off")) {
                    Tier0_Warning("Campath preview: unsupported key name. See mirv_campath preview.\n");
                    return;
                }
                g_CampathPreviewToggleKey = key;
                g_CampathPreviewToggleHeld = false;
                Tier0_Msg("Campath preview toggle key set to %s (VK %u).\n", keyName, key);
                return;
            }
            CampathPreview_PrintHelp();
            return;
        }
        if (0 == _stricmp(cmd, "exit") && args->ArgC() == 3) {
			MirvCampathPreview_SetActive(false);
			return;
        }
        if (0 == _stricmp(cmd, "toggle") && args->ArgC() == 3) {
			MirvCampathPreview_SetActive(!MirvCampathPreview_IsActive());
			return;
        }
        if (0 == _stricmp(cmd, "enter") && args->ArgC() == 3) {
			MirvCampathPreview_SetActive(true);
			return;
        }
        if (!CampathPreview_CanShow(path) || !g_Hook_VClient_RenderView.m_MirvInput) {
            Tier0_Warning("Campath preview: no usable keyframes or free camera is unavailable.\n");
            return;
        }
		if (!g_CampathPreviewActive) {
			Tier0_Warning("Campath preview: use mirv_campath preview enter first.\n");
			return;
		}
		if (0 == _stricmp(cmd, "interp") && args->ArgC() == 4) {
            if (!path.CanEval()) {
                Tier0_Warning("Campath preview: this path cannot interpolate yet; select a keyframe instead.\n");
                return;
            }
			char * end = nullptr;
			const double fraction = strtod(args->ArgV(3), &end);
			if (end == args->ArgV(3) || *end || !(fraction >= 0.0 && fraction <= 1.0)) {
				Tier0_Warning("Campath preview: interpolation fraction must be 0..1.\n");
				return;
			}
			CamPathIterator it = path.GetBegin();
			CamPathIterator following = it;
			++following;
			while (following != path.GetEnd() && following.GetTime() <= g_CampathPreviewTime) {
				++it;
				++following;
			}
			if (following == path.GetEnd()) {
				Tier0_Warning("Campath preview: no following keyframe.\n");
				return;
			}
			const double t0 = it.GetTime();
			it = following;
			g_CampathPreviewTime = t0 + fraction * (it.GetTime() - t0);
			CampathPreview_SetCamera();
			return;
		}
		if (0 == _stricmp(cmd, "seek") && args->ArgC() == 3)
		{
			if (!MirvCampathPreview_Seek())
				Tier0_Warning("Campath preview: unable to calculate demo tick.\n");
			return;
		}
		if (args->ArgC() == 3) {
			char * end = nullptr;
			const long value = strtol(cmd, &end, 10);
			if (end != cmd && !*end && value >= 0 && value < (long)path.GetSize()) {
				CampathPreview_GotoIndex((int)value);
				Tier0_Msg("Campath preview: keyframe %i.\n", (int)value);
				return;
			}
		}
		CampathPreview_PrintHelp();
		return;
	}

	MirvCampath_ConCommand(args, Tier0_Msg, Tier0_Warning, &g_Hook_VClient_RenderView.m_CamPath, &g_MirvCampath_Time, &g_MirvCampath_Camera, &g_MirvCampath_Drawer);
	if (args->ArgC() == 1)
		Tier0_Msg(
			"mirv_campath preview [...] - Navigate campath with free camera; use mirv_campath preview "
			"for help.\n"
			"mirv_campath path [...] | insert [seconds] | keyHold <index> [release|clear] | retime "
			"<seconds> | distanceTiming <0|1>\n"
			"mirv_campath save|load <file.xml> [all] - Selected path or collection.\n"
			"mirv_campath exportClassic <file.xml> [sample fps=120] - Bake selected path for older HLAE.\n"
			"mirv_campath undo|redo - Undo / redo camera path edits (also CTRL+Z / CTRL+SHIFT+Z in "
			"preview).\n");
}

CON_COMMAND(mirv_camexport, "controls camera motion data export") {
	if(!g_Hook_VClient_RenderView.IsInstalled())
	{
		Tier0_Warning("Error: Hook not installed.\n");
		return;
	}

	int argc = args->ArgC();

	if(2 <= argc)
	{
		char const * arg1 = args->ArgV(1);
		if(0 == _stricmp("stop", arg1))
		{
			g_Hook_VClient_RenderView.ExportEnd();
			return;
		}
		else
		if(0 == _stricmp("start", arg1) && 4 <= argc) {
			char const * fileName = args->ArgV(2);
			double fps = atof(args->ArgV(3));
			if(fps < 0.1f) fps = 0.1f;

			std::wstring wideFileName;
			if(
				!UTF8StringToWideString(fileName, wideFileName)
				|| !g_Hook_VClient_RenderView.ExportBegin(wideFileName.c_str(), 1.0/fps)
			)
				Tier0_Msg("Error: exporting failed.");

			return;
		}
		if(0 == _stricmp("timeinfo", arg1))
		{			
			Tier0_Msg("Current (interpolated client) time: %f\n", g_MirvTime.GetTime());
			return;
		}

	}

	Tier0_Msg(
		"Usage:\n"
		"mirv_camexport start <filename> <fps>\n"
		"mirv_camexport stop\n"
		"mirv_camexport timeinfo\n"
	);
}

CON_COMMAND(mirv_camimport, "controls camera motion data import") {
	if(!g_Hook_VClient_RenderView.IsInstalled())
	{
		Tier0_Warning("Error: Hook not installed.\n");
		return;
	}

	int argc = args->ArgC();

	if(2 <= argc)
	{
		char const * arg1 = args->ArgV(1);
		if(0 == _stricmp("stop", arg1)) {
			g_Hook_VClient_RenderView.ImportEnd();
			return;
		}
		else
		if(0 == _stricmp("start", arg1) && 3 <= argc) {
			char const * fileName = args->ArgV(2);
			g_Hook_VClient_RenderView.SetImportBaseTime(g_MirvTime.GetTime());

			std::wstring wideFileName;
			if(!UTF8StringToWideString(fileName, wideFileName)
				|| !g_Hook_VClient_RenderView.ImportBegin(wideFileName.c_str())
			)
				Tier0_Msg("Loading failed.");
			return;
		}
		else
		if(0 == _stricmp("basetime", arg1)) {
			if(3 <= argc) {
				char const * newTime = args->ArgV(2);
				if(0 == _stricmp("current", newTime))
					g_Hook_VClient_RenderView.SetImportBaseTime(g_MirvTime.GetTime());
				else
					g_Hook_VClient_RenderView.SetImportBaseTime((float)atof(newTime));
				return;
			}

			Tier0_Msg(
				"Usage:\n"
				"mirv_camimport basetime <newTime> | current\n"
				"Current setting: %f\n",
				g_Hook_VClient_RenderView.GetImportBasteTime()
			);
			return;
		}
		else
		if(0 == _stricmp("toCamPath", arg1) && 4 <= argc)
		{
			char const * arg2 = args->ArgV(2);
			char const * arg3 = args->ArgV(3);

			if(!g_Hook_VClient_RenderView.ImportToCamPath(0 != atoi(arg2), atof(arg3)))
				Tier0_Warning("ERROR: Something went wrong when converting to mirv_campath!\n");
			return;
		}
	}
	Tier0_Msg(
		"Usage:\n"
		"mirv_camimport start <filename>\n"
		"mirv_camimport stop\n"
		"mirv_camimport basetime [...]\n"
		"mirv_camimport toCamPath 0|1 <fov> - Convert to mirv_campath, 0 = no interp adjust | 1 (recommended) = adjust campath interpolation (to linear), <fov> Field Of View value to use (90 recommended).\n"
	);
}

CON_COMMAND(mirv_cvar_unhide_all,"removes hidden and development only flags from all cvars.")
{
	SOURCESDK::CSGO::ICvar * pCvar = WrpConCommands::GetVEngineCvar_CSGO();
	if(!pCvar)
	{
		Tier0_Warning("Error: No suitable Cvar interface found.\n");
		return;
	}

	SOURCESDK::CSGO::ICvar::Iterator iter(pCvar);

	int nUnhidden = 0;

	for(iter.SetFirst(); iter.IsValid(); iter.Next())
	{
		SOURCESDK::CSGO::ConCommandBase * cmd = iter.Get();

		if(cmd->IsFlagSet(FCVAR_DEVELOPMENTONLY | FCVAR_HIDDEN))
			nUnhidden++;

		cmd->RemoveFlags(FCVAR_DEVELOPMENTONLY | FCVAR_HIDDEN);
	}

	Tier0_Msg("Removed FCVAR_DEVELOPMENTONLY or FCVAR_HIDDEN from %i ConVars.\n", nUnhidden);
}

CON_COMMAND(mirv_cvar_hack, "force console variables (including hidden ones)")
{
	int argc = args->ArgC();

	if(3 <= argc)
	{
		char const * cvarName = args->ArgV(1);
		float cvarValue = (float)atof(args->ArgV(2));

		WrpConVarRef * cvar = new WrpConVarRef(cvarName);

		cvar->SetDirectHack(cvarValue);

		delete cvar;

		return;
	}

	Tier0_Msg(
		"mirv_cvar_hack <cvarName> <floatValue> - Force value directly, this will only work for true cvars (not cmds) and only for a subset of those, might have unwanted side effects - use with caution!\n"
	);
}

#ifndef _WIN64
CON_COMMAND(mirv_deathmsg, "controls death notification options")
{
	csgo_CHudDeathNotice_Console(args);
}
#endif //#ifndef _WIN64

CON_COMMAND(mirv_fov,"allows overriding FOV (Field Of View) of the camera")
{
	if(!g_Hook_VClient_RenderView.IsInstalled())
	{
		Tier0_Warning("Error: Hook not installed.\n");
		return;
	}

	int argc = args->ArgC();

	if(2 <= argc)
	{
		char const * arg1 = args->ArgV(1);

		if(!_stricmp(arg1,"default"))
		{
			g_Hook_VClient_RenderView.FovDefault();
			return;
		}
		else
		if(!_stricmp(arg1,"handleZoom"))
		{
			if(3 <= argc)
			{
				const char * arg2 = args->ArgV(2);

				if(!_stricmp(arg2, "enabled"))
				{
					if(4 <= argc)
					{
						const char * arg3 = args->ArgV(3);

						g_Hook_VClient_RenderView.handleZoomEnabled = 0 != atoi(arg3);
						return;
					}

					Tier0_Msg(
						"Usage:\n"
						"mirv_fov handleZoom enabled 0|1 - Enable (1), disable (0).\n"
						"Current value: %s\n",
						g_Hook_VClient_RenderView.handleZoomEnabled ? "1" : "0"
					);
					return;
				}
				else
				if(!_stricmp(arg2, "minUnzoomedFov"))
				{
					if(4 <= argc)
					{
						const char * arg3 = args->ArgV(3);

						if(!_stricmp(arg3, "current"))
						{
							g_Hook_VClient_RenderView.handleZoomMinUnzoomedFov = g_Hook_VClient_RenderView.LastCameraFov;
							return;
						}
						else if (0 == _stricmp("real", arg3) && 5 <= argc)
						{
							char const * arg4 = args->ArgV(4);

							g_Hook_VClient_RenderView.handleZoomMinUnzoomedFov = Auto_InverseFovScaling(g_Hook_VClient_RenderView.LastWidth, g_Hook_VClient_RenderView.LastHeight, atof(arg4));
							return;
						}
						else if(StringIsEmpty(arg3) || !StringIsAlphas(arg3))
						{
							g_Hook_VClient_RenderView.handleZoomMinUnzoomedFov = atof(arg3);
							return;
						}
					}

					Tier0_Msg(
						"Usage:\n"
						"mirv_fov handleZoom minUnzoomedFov current - Set current fov as threshold.\n"
						"mirv_fov handleZoom minUnzoomedFov [real] <f> - Set floating point value <f> as threshold.\n"
						"Current value: %f\n",
						g_Hook_VClient_RenderView.handleZoomMinUnzoomedFov
					);
					return;
				}
			}

			Tier0_Msg(
				"Usage:\n"
				"mirv_fov handleZoom enabled [...] - Whether to enable zoom handling (if enabled mirv_fov is only active if it's not below minUnzoomedFov (not zoomed)).\n"
				"mirv_fov handleZoom minUnzoomedFov [...] - Zoom detection threshold.\n"
			);
			return;
		}
		else if (0 == _stricmp("real", arg1) && 3 <= argc)
		{
			char const * arg2 = args->ArgV(2);


			g_Hook_VClient_RenderView.FovOverride(Auto_InverseFovScaling(g_Hook_VClient_RenderView.LastWidth, g_Hook_VClient_RenderView.LastHeight, atof(arg2)));
			return;
		}
		if(StringIsEmpty(arg1) || !StringIsAlphas(arg1))
		{
			g_Hook_VClient_RenderView.FovOverride(atof(arg1));
			return;
		}
	}

	Tier0_Msg(
		"Usage:\n"
		"mirv_fov [real] <f> - Override fov with given floating point value <f>.\n"
		"mirv_fov default - Revert to the game's default behaviour.\n"
		"mirv_fov handleZoom [...] - Handle zooming (e.g. AWP in CS:GO).\n"
	);
	{
		Tier0_Msg("Current value: ");

		double fovValue;
		if(!g_Hook_VClient_RenderView.GetFovOverride(fovValue))
			Tier0_Msg("default (currently: %f)\n", g_Hook_VClient_RenderView.LastCameraFov);
		else
			Tier0_Msg("%f\n", fovValue);
	}
}

#ifndef _WIN64
CON_COMMAND(mirv_replace_name, "allows replacing player names")
{
	csgo_ReplacePlayerName_Console(args);
}
#endif //#ifndef _WIN64

#ifndef _WIN64
CON_COMMAND(mirv_replace_team_name, "allows replacing player team names")
{
	csgo_ReplaceTeamName_Console(args);
}
#endif //#ifndef _WIN64

CON_COMMAND(mirv_input, "Input mode configuration.")
{
	if (args->ArgC() == 2 && !_stricmp(args->ArgV(1), "camera"))
	{
		MirvCam_BeginFreeCamera();
		return;
	}

	if (args->ArgC() >= 3 && 0 == _stricmp(args->ArgV(1), "camera"))
	{
		if (0 == _stricmp(args->ArgV(2), "uiCursor"))
		{
			if (args->ArgC() >= 4)
            {
                g_Hook_VClient_RenderView.UiCursorSuspend_set(0 != atoi(args->ArgV(3)));
                return;
            }
            Tier0_Msg("mirv_input camera uiCursor 0|1 - Yield to Source's visible UI cursor. Experimental, default 0. Current: %i\n",
                g_Hook_VClient_RenderView.UiCursorSuspend_get() ? 1 : 0);
            return;
		}
		if (0 == _stricmp(args->ArgV(2), "uiCursorStatus"))
        {
            bool available = false, visible = false;
            g_Hook_VClient_RenderView.UiCursorStatus(available, visible);
            Tier0_Msg("VGUI_Surface030: %s, IsCursorVisible: %s, uiCursor: %i\n",
                available ? "available" : "unavailable",
                available ? (visible ? "1" : "0") : "n/a",
                g_Hook_VClient_RenderView.UiCursorSuspend_get() ? 1 : 0);
            Tier0_Msg("Note: opening the console itself may make the UI cursor visible.\n");
			return;
		}
	}
	g_Hook_VClient_RenderView.Console_MirvInput(args);
}

#ifndef _WIN64
CON_COMMAND(mirv_snd_timescale, "(CS:GO only) allows to override host_timescale value for sound system.")
{
	if(!Hook_csgo_SndMixTimeScalePatch())
	{
		Tier0_Warning("Error: Hook not installed.\n");
		return;
	}

	int argc = args->ArgC();

	if(2 <= argc)
	{
		const char * arg1 = args->ArgV(1);

		if(0 == _stricmp("default", arg1))
		{
			csgo_SndMixTimeScalePatch_enable = false;
			return;
		}
		else
		{
			csgo_SndMixTimeScalePatch_enable = true;
			csgo_SndMixTimeScalePatch_value = (float)atof(arg1);
			return;
		}
	}
	Tier0_Msg(
		"Usage:\n"
		"mirv_snd_timescale <fValue> - override sound system host_timescale value with floating point value <fValue>.\n"
		"mirv_snd_timescale default - don't override.\n"
	);
}
#endif //#ifndef _WIN64

CON_COMMAND(mirv_gameoverlay, "GameOverlayRenderer control.")
{
	int argc = args->ArgC();

	if(3 <= argc)
	{
		const char * arg1 = args->ArgV(1);

		if( 0 == _stricmp("enabled", arg1)
			|| 0 == _stricmp("enable", arg1))
		{
			bool value = 0 != atoi(args->ArgV(2));
			Tier0_Msg(
				"%s %s.\n",
				value ? "Enable" : "Disable",
				GameOverlay_Enable(value) ? "OK" : "FAILED"
			);
			return;
		}
	}

	Tier0_Msg(
		"Usage:\n"
		"mirv_gameoverlay enabled 0|1 - Disable/Enable the GameOverlay (will only do s.th. useful when it was enabled initially).\n"
	);
}

#ifndef _WIN64
CON_COMMAND(mirv_snd_filter, "Sound control (e.g. blocking sounds).")
{
	if(!csgo_S_StartSound_Install())
	{
		Tier0_Warning("Error: Hook not installed.\n");
		return;
	}

	int argc = args->ArgC();

	if(2 <= argc)
	{
		char const * arg1 = args->ArgV(1);

		if(0 == _stricmp("block", arg1))
		{
			if(3 <= argc)
			{
				const char * arg2 = args->ArgV(2);

				csgo_S_StartSound_Block_Add(arg2);
				return;
			}
		}
		else
		if(0 == _stricmp("print", arg1))
		{
			csgo_S_StartSound_Block_Print();
			return;
		}
		else
		if(0 == _stricmp("remove", arg1))
		{
			if(3 <= argc)
			{
				const char * arg2 = args->ArgV(2);

				csgo_S_StartSound_Block_Remove(atoi(arg2));
				return;
			}
		}
		else
		if(0 == _stricmp("clear", arg1))
		{
			csgo_S_StartSound_Block_Clear();
			return;
		}
		else
		if(0 == _stricmp("debug", arg1))
		{
			if(3 <= argc)
			{
				const char * arg2 = args->ArgV(2);

				g_csgo_S_StartSound_Debug = 0 != atoi(arg2);
				return;
			}
			
			Tier0_Msg("Current value: %s\n", g_csgo_S_StartSound_Debug ? "1" : "0");
			return;
		}
	}

	Tier0_Msg(
		"Usage:\n"
		"mirv_snd_filter block <mask> - Blocks given <mask> string (for format see below).\n"
		"mirv_snd_filter print - Prints current blocks.\n"
		"mirv_snd_filter remove <index> - Removes the block with index <index> (You can get that from the print sub-command).\n"
		"mirv_snd_filter clear - Clears all blocks.\n"
		"mirv_snd_filter debug 0|1 - Print sounds played into console.\n"
		"<mask> - string to match, where \\* = wildcard and \\\\ = \\\n"
	);
}
#endif //#ifndef _WIN64

#ifndef _WIN64
typedef struct MirvListEntitiesEntry_s {
	int idx;
	double dist;
	SOURCESDK::C_BaseEntity_csgo * be;
	
	MirvListEntitiesEntry_s(int _idx, double _dist, SOURCESDK::C_BaseEntity_csgo * _be)
		: idx(_idx)
		, dist(_dist)
		, be(_be)
	{

	}

} MirvListEntitiesEntry_t;

bool mirv_listentities_dist_compare(const MirvListEntitiesEntry_t & first, const MirvListEntitiesEntry_t & second)
{
	return first.dist < second.dist;
}

void mirv_print_entity(int index, double dist, SOURCESDK::C_BaseEntity_csgo * be)
{
	const char * className = be->GetClassname();
	if (!className) className = "[NULL]";

	const char * entName = be->GetEntityName();
	if (!entName) entName = "[NULL]";

	Tier0_Msg(
		"%i (%f): %s::%s :%i\n"
		, index
		, dist
		, className
		, entName
		, be->GetRefEHandle().ToInt()
	);

	if (be->IsPlayer() && g_VEngineClient)
	{
		if (SOURCESDK::IVEngineClient_014_csgo * pEngineCsgo = g_VEngineClient->GetVEngineClient_csgo())
		{

			SOURCESDK::player_info_t_csgo pInfo;
			if (pEngineCsgo->GetPlayerInfo(index, &pInfo))
			{
				std::ostringstream oss;

				oss << pInfo.xuid;

				Tier0_Msg(
					"\tplayerInfo.xuid: %s\n"
					"\tplayerInfo.name: %s\n"
					"\tplayerInfo.userID: %i\n"
					"\tplayerInfo.guid: %s\n"
					, oss.str().c_str()
					, pInfo.name
					, pInfo.userID
					, pInfo.guid
				);
			}
		}
	}
}


#endif //#ifndef _WIN64

// TF2: List entities through IClientTools. Only what IClientTools exposes is available
// (entity index, class name, model name, player flag and position; no entity names,
// entity handles or player info).
struct MirvListEntitiesTf2Entry_t
{
	int idx;
	double dist;
	bool isPlayer;
	std::string className;
	std::string modelName;
};

static bool mirv_listentities_tf2_dist_compare(const MirvListEntitiesTf2Entry_t & first, const MirvListEntitiesTf2Entry_t & second)
{
	return first.dist < second.dist;
}

static void mirv_listentities_tf2(IWrpCommandArgs * args)
{
	CClientToolsTf2 * tools = CClientToolsTf2::Instance();
	SOURCESDK::TF2::IClientTools * iface = tools ? tools->GetClientTools() : 0;

	if (!iface)
	{
		Tier0_Warning("Client tools are not available!\n");
		return;
	}

	bool onlyPlayer = false;
	bool sortByDistance = false;
	const char * classWildCard = "\\*";

	for (int i = 1; i < args->ArgC(); ++i)
	{
		const char * argI = args->ArgV(i);

		if (0 == _stricmp(argI, "isPlayer=1"))
		{
			onlyPlayer = true;
		}
		else if (0 == _stricmp(argI, "sort=distance"))
		{
			sortByDistance = true;
		}
		else if (StringIBeginsWith(argI, "class="))
		{
			classWildCard = argI + strlen("class=");
		}
	}

	Vector3 cameraOrigin(
		g_Hook_VClient_RenderView.LastCameraOrigin[0],
		g_Hook_VClient_RenderView.LastCameraOrigin[1],
		g_Hook_VClient_RenderView.LastCameraOrigin[2]
	);

	std::vector<MirvListEntitiesTf2Entry_t> result;

	for (auto ent = iface->FirstEntity(); ent; ent = iface->NextEntity(ent))
	{
		const int nativeIndex = iface->GetEntIndex(ent);
		const int idx = nativeIndex >= 0 && nativeIndex < 2048 ? nativeIndex : Mirv_Tf2_EntityAddress(ent);

		// Include client slots for attachment; not every index-based command supports them.
		if (idx < 0)
			continue;

		const bool isPlayer = iface->IsPlayer(ent);

		if (onlyPlayer && !isPlayer)
			continue;

		// Entities only have a tool handle while the client is in recording mode.
		// Otherwise attach temporarily and detach again afterwards, so listing has no lasting effect.
		bool attachedHere = false;
		SOURCESDK::TF2::HTOOLHANDLE hHandle =
		    idx < 2048 ? iface->GetToolHandleForEntityByIndex(idx) : SOURCESDK::TF2::HTOOLHANDLE_INVALID;

		if (SOURCESDK::TF2::HTOOLHANDLE_INVALID == hHandle)
		{
			hHandle = Mirv_Tf2_AttachToolEntity(ent, attachedHere);
		}

		if (SOURCESDK::TF2::HTOOLHANDLE_INVALID != hHandle)
		{
			const char * className = iface->GetClassname(hHandle);
			if (!className) className = "[NULL]";

			if (StringWildCard1Matched(classWildCard, className))
			{
				const char * modelName = iface->GetModelName(hHandle);
				if (!modelName) modelName = "";

				SOURCESDK::Vector vEntOrigin = iface->GetAbsOrigin(hHandle);
				Vector3 entOrigin(vEntOrigin.x, vEntOrigin.y, vEntOrigin.z);

				MirvListEntitiesTf2Entry_t entry;
				entry.idx = idx;
				entry.dist = (entOrigin - cameraOrigin).Length();
				entry.isPlayer = isPlayer;
				entry.className = className;
				entry.modelName = modelName;

				result.push_back(entry);
			}
		}

		if (attachedHere)
			iface->DetachFromEntity(ent);
	}

	if (sortByDistance)
		std::stable_sort(result.begin(), result.end(), mirv_listentities_tf2_dist_compare);

	Tier0_Msg(
		"Results:\n"
		"index (distance): className, model: modelName [player]\n"
	);

	for (std::vector<MirvListEntitiesTf2Entry_t>::const_iterator it = result.begin(); it != result.end(); ++it)
	{
		Tier0_Msg(
			"%i (%f): %s, model: %s%s\n"
			, it->idx
			, it->dist
			, it->className.c_str()
			, it->modelName.c_str()
			, it->isPlayer ? " [player]" : ""
		);
	}

	Tier0_Msg(
		"\n"
		"Usage:\n"
		"mirv_listentities [isPlayer=1] [sort=distance] [class=<wildCardString(\\* = wildcard, \\\\ = \\)>]\n"
	);
}

CON_COMMAND(mirv_listentities, "Print info about currently active entites. (CS:GO and TF2)")
{
	if (SourceSdkVer_TF2 == g_SourceSdkVer || SourceSdkVer_TF2Classified == g_SourceSdkVer)
	{
		mirv_listentities_tf2(args);
		return;
	}

#ifndef _WIN64
	if(!SOURCESDK::g_Entitylist_csgo)
	{
		Tier0_Warning("Not supported for your engine!\n");
		return;
	}

	bool onlyPlayer = false;
	bool sortByDistance = false;
	const char * classWildCard = "\\*";
	
	for (int i = 1; i < args->ArgC(); ++i)
	{
		const char * argI = args->ArgV(i);
		size_t argILen = strlen(argI);

		if (0 == _stricmp(argI, "isPlayer=1"))
		{
			onlyPlayer = true;
		}
		else if (0 == _stricmp(argI, "sort=distance"))
		{
			sortByDistance = true;
		}
		else if (StringIBeginsWith(argI, "class="))
		{
			classWildCard = argI + strlen("class=");
		}
	}

	std::list<MirvListEntitiesEntry_t> result;

	Vector3 cameraOrigin(
		g_Hook_VClient_RenderView.LastCameraOrigin[0],
		g_Hook_VClient_RenderView.LastCameraOrigin[1],
		g_Hook_VClient_RenderView.LastCameraOrigin[2]
	);

	int imax = SOURCESDK::g_Entitylist_csgo->GetHighestEntityIndex();

	for (int i = 0; i <= imax; ++i)
	{
		SOURCESDK::IClientEntity_csgo * ce = SOURCESDK::g_Entitylist_csgo->GetClientEntity(i);
		SOURCESDK::C_BaseEntity_csgo * be = ce ? ce->GetBaseEntity() : 0;

		if (be)
		{
		

			if ((!onlyPlayer || be->IsPlayer()))
			{
				const char * className = be->GetClassname();
				if (!className) className = "[NULL]";

				if (StringWildCard1Matched(classWildCard, className))
				{

					SOURCESDK::Vector vEntOrigin = be->GetAbsOrigin();
					Vector3 entOrigin(vEntOrigin.x, vEntOrigin.y, vEntOrigin.z);

					double dist = (entOrigin - cameraOrigin).Length();

					result.emplace_back(i, dist, be);
				}
			}
		}
	}

	if(sortByDistance)
		result.sort(mirv_listentities_dist_compare);

	Tier0_Msg(
		"Results:\n"
		"index (distance): className::entityName :entityHandle\n"
	);


	for(std::list<MirvListEntitiesEntry_t>::iterator it = result.begin(); it != result.end(); ++it)
	{
		int i = it->idx;
		SOURCESDK::C_BaseEntity_csgo * be = it->be;
		double dist = it->dist;

		mirv_print_entity(i, dist, be);
	}

	Tier0_Msg(
		"\n"
		"Usage:\n"
		"mirv_listentities [isPlayer=1] [sort=distance] [class=<wildCardString(\\* = wildcard, \\\\ = \\)>]\n"
	);
#else
	Tier0_Warning("Not supported for your engine!\n");
#endif //#ifndef _WIN64
}

struct MirvListPlayersEntry_t
{
	int idx;
	int userId;
	double dist;
	std::string name;
};

static bool mirv_listplayers_dist_compare(const MirvListPlayersEntry_t & first, const MirvListPlayersEntry_t & second)
{
	// Players with unknown distance (< 0) go last.
	const double a = first.dist < 0 ? 1e30 : first.dist;
	const double b = second.dist < 0 ? 1e30 : second.dist;
	return a < b;
}

CON_COMMAND(mirv_listplayers, "Print players with their entity index and name. (TF2)")
{
	if (!(SourceSdkVer_TF2 == g_SourceSdkVer || SourceSdkVer_TF2Classified == g_SourceSdkVer))
	{
		Tier0_Warning("Not supported for your engine!\n");
		return;
	}

	bool sortByDistance = false;

	for (int i = 1; i < args->ArgC(); ++i)
	{
		if (0 == _stricmp(args->ArgV(i), "sort=distance"))
			sortByDistance = true;
	}

	Vector3 cameraOrigin(
		g_Hook_VClient_RenderView.LastCameraOrigin[0],
		g_Hook_VClient_RenderView.LastCameraOrigin[1],
		g_Hook_VClient_RenderView.LastCameraOrigin[2]
	);

	std::vector<MirvListPlayersEntry_t> result;
	const int maxPlayers = Mirv_Tf2_GetMaxPlayers();

	for (int i = 1; i <= maxPlayers; ++i)
	{
		char name[64];
		int userId = 0;

		if (!Mirv_Tf2_GetPlayerInfo(i, name, sizeof(name), &userId))
			continue;

		MirvListPlayersEntry_t entry;
		entry.idx = i;
		entry.userId = userId;
		entry.name = name;
		entry.dist = -1.0;

		float o[3], a[3];
		if (Mirv_Tf2_GetEntityOriginAngles(i, o, a))
			entry.dist = (Vector3(o[0], o[1], o[2]) - cameraOrigin).Length();

		result.push_back(entry);
	}

	if (sortByDistance)
		std::stable_sort(result.begin(), result.end(), mirv_listplayers_dist_compare);

	Tier0_Msg("Results:\nentity index (distance): name [userid]\n");

	for (std::vector<MirvListPlayersEntry_t>::const_iterator it = result.begin(); it != result.end(); ++it)
	{
		if (0 <= it->dist)
			Tier0_Msg("%i (%f): %s [userid %i]\n", it->idx, it->dist, it->name.c_str(), it->userId);
		else
			Tier0_Msg("%i (?): %s [userid %i]\n", it->idx, it->name.c_str(), it->userId);
	}

	if (result.empty())
		Tier0_Msg("(no players found, are you in a game or demo?)\n");

	Tier0_Msg(
		"\n"
		"Usage:\n"
		"mirv_listplayers [sort=distance]\n"
		"Use the entity index with mirv_cam attach, mirv_listbones and mirv_aim entityIndex.\n"
	);
}

static bool MirvCommands_ContainsNoCase(const char * hay, const char * needle)
{
	std::string h(hay);
	std::string n(needle);
	std::transform(h.begin(), h.end(), h.begin(), [](unsigned char c) { return (char)tolower(c); });
	std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return (char)tolower(c); });
	return std::string::npos != h.find(n);
}

CON_COMMAND(mirv_listbones, "Print the bones of an entity with their names and positions. (TF2)")
{
	if (!(SourceSdkVer_TF2 == g_SourceSdkVer || SourceSdkVer_TF2Classified == g_SourceSdkVer))
	{
		Tier0_Warning("Not supported for your engine!\n");
		return;
	}

	if (args->ArgC() < 2)
	{
		Tier0_Msg(
			"Usage:\n"
			"mirv_listbones <iEntityIndex> [<sNamePart>] - Print the bones of the entity (index, name, world position, position relative to the entity and parent bone), optionally only those with <sNamePart> in the name.\n"
			"Use mirv_listplayers or mirv_listentities to find the entity index.\n"
		);
		return;
	}

	const int entityIndex = atoi(args->ArgV(1));
	const char * filter = 3 <= args->ArgC() ? args->ArgV(2) : 0;

	MirvTf2Bone_t bones[MIRV_TF2_MAX_BONES];
	int count = 0;

	if (!Mirv_Tf2_GetBones(entityIndex, bones, count))
	{
		Tier0_Warning("Could not get bones of entity %i (no such entity or it has no model).\n", entityIndex);
		return;
	}

	MirvTf2BoneName_t names[MIRV_TF2_MAX_BONES];
	const int numNames = Mirv_Tf2_GetBoneNames(entityIndex, names);
	const bool haveNames = 0 < numNames;

	if (filter && !haveNames)
	{
		Tier0_Warning("Bone names are not available, ignoring the name filter.\n");
		filter = 0;
	}

	float entOrigin[3] = { 0, 0, 0 };
	float entAngles[3] = { 0, 0, 0 };
	const bool haveEntity = Mirv_Tf2_GetEntityOriginAngles(entityIndex, entOrigin, entAngles);

	const double deg2rad = 0.017453292519943295;
	const double yawSin = sin(entAngles[1] * deg2rad);
	const double yawCos = cos(entAngles[1] * deg2rad);

	int numValid = 0;
	int highest = -1;
	int lowest = -1;

	for (int i = 0; i < count; ++i)
	{
		if (!bones[i].valid)
			continue;

		++numValid;

		if (-1 == highest || bones[highest].origin[2] < bones[i].origin[2]) highest = i;
		if (-1 == lowest || bones[i].origin[2] < bones[lowest].origin[2]) lowest = i;
	}

	{
		float absAngles[3], renderAngles[3];

		if (Mirv_Tf2_GetEntityAnglesInfo(entityIndex, absAngles, renderAngles))
		{
			Tier0_Msg(
				"Entity angles (pitch yaw roll): abs %.1f %.1f %.1f, render %.1f %.1f %.1f (the entity's facing is the render angles if they are not all zero)\n"
				, absAngles[0], absAngles[1], absAngles[2]
				, renderAngles[0], renderAngles[1], renderAngles[2]
			);
		}
	}

	Tier0_Msg("Entity %i has %i bones (highest bone index: %i)%s.\n", entityIndex, numValid, count - 1, haveNames ? "" : ", bone names are not available");

	int numShown = 0;

	for (int i = 0; i < count; ++i)
	{
		if (!bones[i].valid)
			continue;

		const bool hasName = i < numNames && names[i].name[0];

		if (filter && !(hasName && MirvCommands_ContainsNoCase(names[i].name, filter)))
			continue;

		++numShown;

		const MirvTf2Bone_t & bone = bones[i];
		const char * mark = i == highest ? "  <- highest" : (i == lowest ? "  <- lowest" : "");

		char nameCol[80];
		if (haveNames)
			snprintf(nameCol, sizeof(nameCol), " %-22s", hasName ? names[i].name : "?");
		else
			nameCol[0] = 0;

		char parentCol[96];
		if (haveNames && i < numNames && 0 <= names[i].parent && names[i].parent < numNames)
			snprintf(parentCol, sizeof(parentCol), " | parent %i (%s)", names[i].parent, names[names[i].parent].name);
		else if (haveNames && i < numNames)
			snprintf(parentCol, sizeof(parentCol), " | root");
		else
			parentCol[0] = 0;

		if (haveEntity)
		{
			const double dx = bone.origin[0] - entOrigin[0];
			const double dy = bone.origin[1] - entOrigin[1];
			const double dz = bone.origin[2] - entOrigin[2];

			Tier0_Msg(
				"%3i:%s pos %9.2f %9.2f %9.2f | forward %8.2f left %8.2f up %8.2f%s%s\n"
				, i
				, nameCol
				, bone.origin[0], bone.origin[1], bone.origin[2]
				, dx * yawCos + dy * yawSin
				, -dx * yawSin + dy * yawCos
				, dz
				, parentCol
				, mark
			);
		}
		else
		{
			Tier0_Msg(
				"%3i:%s pos %9.2f %9.2f %9.2f%s%s\n"
				, i
				, nameCol
				, bone.origin[0], bone.origin[1], bone.origin[2]
				, parentCol
				, mark
			);
		}
	}

	if (filter)
		Tier0_Msg("%i bones match \"%s\".\n", numShown, filter);

	Tier0_Msg("Attach the camera to a bone with: mirv_cam attach %i <iBoneIndex or part of bone name>\n", entityIndex);
}

CON_COMMAND(mirv_drawentities, "Draw the entity index over entities in the view. (TF2)")
{
	if (!(SourceSdkVer_TF2 == g_SourceSdkVer || SourceSdkVer_TF2Classified == g_SourceSdkVer))
	{
		Tier0_Warning("Not supported for your engine!\n");
		return;
	}

	const int argc = args->ArgC();

	if (2 <= argc)
	{
		char const * arg1 = args->ArgV(1);

		if (0 == _stricmp("enabled", arg1))
		{
			if (3 <= argc)
			{
				g_EntityIndexDrawer.Enabled_set(0 != atoi(args->ArgV(2)));
				return;
			}

			Tier0_Msg("mirv_drawentities enabled 0|1 - Current value: %i\n", g_EntityIndexDrawer.Enabled_get() ? 1 : 0);
			return;
		}
        else if (0 == _stricmp("filter", arg1))
        {
            // Categories correspond to MirvTf2EntityLabel_t::category.
			static const char *names[7] = {"players", "projectiles", "weapons", "cosmetics", "other", "gibs", "ragdolls"};
			if (3 <= argc)
            {
                const char * name = args->ArgV(2);
                if (0 == _stricmp("all", name))
                {
                    if (4 <= argc) { g_EntityIndexDrawer.FilterAll_set(0 != atoi(args->ArgV(3))); return; }
                }
                else
                {
					for (int i = 0; i < 7; ++i)
						if (0 == _stricmp(names[i], name))
                        {
                            if (4 <= argc) { g_EntityIndexDrawer.Filter_set(i, 0 != atoi(args->ArgV(3))); return; }
                            Tier0_Msg("mirv_drawentities filter %s 0|1 - Current: %i\n", names[i], g_EntityIndexDrawer.Filter_get(i) ? 1 : 0);
                            return;
                        }
                }
            }
			Tier0_Msg(
			    "mirv_drawentities filter <all|players|projectiles|weapons|cosmetics|other|gibs|ragdolls> 0|1\n");
			for (int i = 0; i < 7; ++i)
				Tier0_Msg("  %s: %i\n", names[i], g_EntityIndexDrawer.Filter_get(i) ? 1 : 0);
			return;
        }
		else if (0 == _stricmp("debugLabel", arg1))
		{
			char *end = nullptr;
			const long address = argc == 3 ? std::strtol(args->ArgV(2), &end, 10) : -1;
			if (argc == 3 && end != args->ArgV(2) && !*end && address > 0 && address <= INT_MAX)
				Mirv_Tf2_DebugEntityLabel(int(address));
			else
				Tier0_Msg("mirv_drawentities debugLabel <entity label address> - Print live TF2 label transforms.\n");
			return;
		}
		else if (0 == _stricmp("gibSize", arg1))
		{
			if (argc == 3)
			{
				char *end = nullptr;
				const double size = std::strtod(args->ArgV(2), &end);
				if (end != args->ArgV(2) && !*end && std::isfinite(size) && size >= 6 && size <= 200)
					g_EntityIndexDrawer.GibSize_set(float(size));
				else
					Tier0_Warning("Gib label size must be 6..200 pixels.\n");
				return;
			}
			Tier0_Msg("mirv_drawentities gibSize <pixels> - Current: %.1f (default 20).\n",
			          g_EntityIndexDrawer.GibSize_get());
			return;
		}
		else if (0 == _stricmp("height", arg1))
		{
			if (3 <= argc)
			{
				g_EntityIndexDrawer.Height_set((float)atof(args->ArgV(2)));
				return;
			}

			Tier0_Msg("mirv_drawentities height <fUnits> - Current value: %f\n", g_EntityIndexDrawer.Height_get());
			return;
		}
		else if (0 == _stricmp("size", arg1))
		{
			if (3 <= argc)
			{
				g_EntityIndexDrawer.Size_set((float)atof(args->ArgV(2)));
				return;
			}

			Tier0_Msg(
			    "mirv_drawentities gibSize <pixels> - Gib digit height (default 20), independent of size.\n"
			    "mirv_drawentities size <fPixels> - Current value: %f\n",
			    g_EntityIndexDrawer.Size_get());
			return;
		}
		else if (0 == _stricmp("maxDistance", arg1))
		{
			if (3 <= argc)
			{
				g_EntityIndexDrawer.MaxDistance_set((float)atof(args->ArgV(2)));
				return;
			}

			Tier0_Msg("mirv_drawentities maxDistance <fUnits> - Current value: %f\n", g_EntityIndexDrawer.MaxDistance_get());
			return;
		}
		else if (0 == _stricmp("maxLabels", arg1))
		{
			if (3 <= argc)
			{
				g_EntityIndexDrawer.MaxLabels_set(atoi(args->ArgV(2)));
				return;
			}

			Tier0_Msg("mirv_drawentities maxLabels <iCount> - Current value: %i\n", g_EntityIndexDrawer.MaxLabels_get());
			return;
		}
        else if (0 == _stricmp("color", arg1))
        {
			static const char *names[7] = {"players", "projectiles", "weapons", "cosmetics", "other", "gibs", "ragdolls"};
			if (3 <= argc)
            {
                const char * name = args->ArgV(2);
				for (int i = 0; i < 7; ++i)
					if (0 == _stricmp(names[i], name))
                    {
                        if (6 <= argc)
                        {
                            g_EntityIndexDrawer.CategoryColor_set(i, atoi(args->ArgV(3)), atoi(args->ArgV(4)), atoi(args->ArgV(5)));
                            return;
                        }
                        int r, g, b;
                        g_EntityIndexDrawer.CategoryColor_get(i, r, g, b);
                        Tier0_Msg("mirv_drawentities color %s <red> <green> <blue> - Current: %i %i %i\n", names[i], r, g, b);
                        return;
                    }
            }
			Tier0_Msg("mirv_drawentities color <players|projectiles|weapons|cosmetics|other|gibs|ragdolls> <red> "
			          "<green> <blue> (0-255)\n");
			for (int i = 0; i < 7; ++i)
			{
                int r, g, b;
                g_EntityIndexDrawer.CategoryColor_get(i, r, g, b);
                Tier0_Msg("  %s: %i %i %i\n", names[i], r, g, b);
            }
            return;
        }
        else if (0 == _stricmp("stackLabels", arg1))
        {
            if (args->ArgC() >= 3)
            {
                g_EntityIndexDrawer.StackLabels_set(0 != atoi(args->ArgV(2)));
                return;
            }
            Tier0_Msg("mirv_drawentities stackLabels 0|1 - 0: exact projected entity anchor; 1: world-aware stacking (default). Current: %i\n", g_EntityIndexDrawer.StackLabels_get() ? 1 : 0);
            return;
        }
        else if (0 == _stricmp("stackWorldDistance", arg1))
        {
            if (args->ArgC() >= 3)
            {
                g_EntityIndexDrawer.StackWorldDistance_set((float)atof(args->ArgV(2)));
                return;
            }
            Tier0_Msg("mirv_drawentities stackWorldDistance <fUnits> - Max 3D anchor distance eligible for stacking (default 32). Current: %g\n", g_EntityIndexDrawer.StackWorldDistance_get());
            return;
        }
		else if (0 == _stricmp("viewCheck", arg1))
		{
			if (3 <= argc)
			{
				g_EntityIndexDrawer.ViewCheck_set(0 != atoi(args->ArgV(2)));
				return;
			}

			Tier0_Msg("mirv_drawentities viewCheck 0|1 - Current value: %i\n", g_EntityIndexDrawer.ViewCheck_get() ? 1 : 0);
			return;
		}
		else if (0 == _stricmp("status", arg1))
		{
			unsigned int calls, mainViewCalls;
			int lastFound, lastPosted;
			double lastEyeDelta;

			g_EntityIndexDrawer.Stats_get(calls, mainViewCalls, lastFound, lastPosted, lastEyeDelta);

			Tier0_Msg(
				"Enabled: %i\n"
				"View updates seen: %u, of which on the main view: %u\n"
				"Last main view: %i entities found, %i labels sent to the renderer\n"
				"Last distance of the matrix's eye to the camera: %f (the main view is below 2)\n"
				"If the main view count stays at 0 while enabled, try mirv_drawentities viewCheck 0.\n"
				, g_EntityIndexDrawer.Enabled_get() ? 1 : 0
				, calls, mainViewCalls
				, lastFound, lastPosted
				, lastEyeDelta
			);
			return;
		}
	}

	Tier0_Msg(
	    "Usage:\n"
	    "mirv_drawentities enabled 0|1 - Draw the entity index above entities (nearest ones are drawn on "
	    "top).\n"
	    "mirv_drawentities filter <all|players|projectiles|weapons|cosmetics|other|gibs|ragdolls> 0|1 - Toggle "
		"categories "
	    "(all on by default).\n"
	    "mirv_drawentities height <fUnits> - Vertical offset from the entity anchor (default 0).\n"
	    "mirv_drawentities gibSize <pixels> - Gib digit height (default 20), independent of size.\n"
	    "mirv_drawentities size <fPixels> - Digit height in pixels (default 32).\n"
	    "mirv_drawentities maxDistance <fUnits> - Only entities up to this distance from the camera, 0: no "
	    "limit (default).\n"
	    "mirv_drawentities maxLabels <iCount> - At most this many labels, the nearest ones (default 64).\n"
	    "mirv_drawentities color <category> <red> <green> <blue> - RGB color for "
	    "players/projectiles/weapons/cosmetics/other/gibs/ragdolls (0-255).\n"
	    "mirv_drawentities stackLabels 0|1 - 0: exact entity anchor, 1: world-aware stacking (default).\n"
	    "mirv_drawentities stackWorldDistance <fUnits> - Maximum 3D distance for stacking (default 32).\n"
	    "mirv_drawentities viewCheck 0|1 - 1 (default): Only draw on the main view (not i.e. the 3D "
	    "skybox).\n"
	    "mirv_drawentities status - Print what the drawer is doing, for troubleshooting.\n"
	    "The displayed number can be used with mirv_cam attach and mirv_listbones. Client-only IDs are "
	    "session-local. The labels are part of the game's picture, so they show up in recordings too: turn "
	    "them off before recording.\n");
}

#ifndef _WIN64
extern SOURCESDK::CSGO::IEngineTrace * g_pClientEngineTrace;

class CMirvTraceFilter : public SOURCESDK::CSGO::CTraceFilter
{
public:
	CMirvTraceFilter(const SOURCESDK::CSGO::IHandleEntity *passentity);
	virtual bool ShouldHitEntity(SOURCESDK::CSGO::IHandleEntity *pHandleEntity, int contentsMask);

private:
	const SOURCESDK::CSGO::IHandleEntity *m_pPassEnt;
};

CMirvTraceFilter::CMirvTraceFilter(const SOURCESDK::CSGO::IHandleEntity *passedict)
{
	m_pPassEnt = passedict;
}

bool CMirvTraceFilter::ShouldHitEntity(SOURCESDK::CSGO::IHandleEntity *pHandleEntity, int contentsMask)
{
	return pHandleEntity && pHandleEntity != m_pPassEnt;
}

CON_COMMAND(mirv_traceentity, "Trace entity from current view position")
{
	if (!(SOURCESDK::g_Entitylist_csgo && CClientToolsCsgo::Instance() && g_pClientEngineTrace))
	{
		Tier0_Warning("Not supported for your engine / missing hooks,!\n");
		return;
	}

	double forward[3], right[3], up[3];

	double Rx = (g_Hook_VClient_RenderView.LastCameraAngles[0]);
	double Ry = (g_Hook_VClient_RenderView.LastCameraAngles[1]);
	double Rz = (g_Hook_VClient_RenderView.LastCameraAngles[2]);
	
	MakeVectors(Rz, Rx, Ry, forward, right, up);

	double Tx = (g_Hook_VClient_RenderView.LastCameraOrigin[0] + SOURCESDK_CSGO_MAX_TRACE_LENGTH * forward[0] - 0 * right[0] + 0 * up[0]);
	double Ty = (g_Hook_VClient_RenderView.LastCameraOrigin[1] + SOURCESDK_CSGO_MAX_TRACE_LENGTH * forward[1] - 0 * right[1] + 0 * up[1]);
	double Tz = (g_Hook_VClient_RenderView.LastCameraOrigin[2] + SOURCESDK_CSGO_MAX_TRACE_LENGTH * forward[2] - 0 * right[2] + 0 * up[2]);

	SOURCESDK::Vector vecAbsStart;
	vecAbsStart.Init((float)g_Hook_VClient_RenderView.LastCameraOrigin[0], (float)g_Hook_VClient_RenderView.LastCameraOrigin[1], (float)g_Hook_VClient_RenderView.LastCameraOrigin[2]);

	SOURCESDK::Vector vecAbsEnd;
	vecAbsEnd.Init((float)Tx, (float)Ty, (float)Tz);

	SOURCESDK::CSGO::Ray_t ray;
	ray.Init(vecAbsStart, vecAbsEnd);
	
	SOURCESDK::C_BaseEntity_csgo * localPlayer = reinterpret_cast<SOURCESDK::C_BaseEntity_csgo *>(CClientToolsCsgo::Instance()->GetClientToolsInterface()->GetLocalPlayer());
	CMirvTraceFilter traceFilter(localPlayer);

	SOURCESDK::CSGO::trace_t tr;

	g_pClientEngineTrace->TraceRay(ray, SOURCESDK_CSGO_MASK_ALL, &traceFilter, &tr);

	Tier0_Msg(
		"Result:\n"
		"index (distance): className::entityName :entityHandle\n"
	);


	if (tr.DidHit() && tr.m_pEnt)
	{
		SOURCESDK::Vector vecSE;

		SOURCESDK::CSGO::VectorSubtract(tr.endpos, vecAbsStart, vecSE);

		mirv_print_entity(tr.GetEntityIndex(), vecSE.LengthSqr(), tr.m_pEnt);
	}
}

#endif //#ifndef _WIN64

static void AimMessage(const char *prefix, const char *format, ...)
{
	char buffer[8192];
	va_list args;
	va_start(args, format);
	const int count = std::vsnprintf(buffer, sizeof(buffer), format, args);
	va_end(args);
	if (count < 0)
		return;
	std::string text(buffer);
	if (std::strcmp(prefix, "mirv_aim"))
		for (size_t at = 0; (at = text.find("mirv_aim ", at)) != std::string::npos;)
		{
			text.replace(at, 8, prefix);
			at += std::strlen(prefix);
		}
	Tier0_Msg("%s", text.c_str());
}
static void MirvAim_Command(advancedfx::ICommandArgs *args, Aiming &aim)
{
	if(!g_Hook_VClient_RenderView.GetGlobals())
	{
		Tier0_Warning("Error: Required hooks missing.\n");
		return;
	}

	int argc = args->ArgC();

	if(2 <= argc)
	{
		char const * arg1 = args->ArgV(1);

		if(0 == _stricmp("active", arg1))
		{
			if(3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				aim.Active = 0 != atoi(arg2);
				return;
			}

			AimMessage(args->ArgV(0),
					   "mirv_aim active 0|1 - Whether aiming is active (1) or not (0).\n"
					   "Current value: %s\n",
					   aim.Active ? "1" : "0");
			return;
		}
		else
		if(0 == _stricmp("softDeactivate", arg1))
		{
			if(3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				aim.SoftDeactivate = 0 != atoi(arg2);
				return;
			}

			AimMessage(args->ArgV(0),
					   "mirv_aim softDeactivate 0|1 - Whether to support soft deactivation (1) or not (0).\n"
					   "Current value: %s\n",
					   aim.SoftDeactivate ? "1" : "0");
			return;
		}
		else if (0 == _stricmp("calcVecAng", arg1))
		{
			if (3 <= argc)
			{
				IMirvVecAngCalc * vecAng = g_MirvVecAngCalcs.GetByName(args->ArgV(2));

				if (!vecAng)
					Tier0_Warning("No vecAng calc \"%s\" exists.\n", args->ArgV(2));

				aim.Source_set(vecAng);

				return;
			}

			IMirvVecAngCalc *vecAng = aim.Source_get();

			AimMessage(args->ArgV(0),
					   "mirv_aim calcVecAng <sClacVecAngName> - Calc to use as source (<sClacVecAngName> is name from "
					   "mirv_calcs vecAng).\n"
					   "Current value: %s\n",
					   vecAng ? "" : "(none)");

			if (vecAng) { vecAng->Console_PrintBegin(); vecAng->Console_PrintEnd(); }
			AimMessage(args->ArgV(0), "\n");

			return;
		}
		else if (0 == _stricmp("calcVecAngClear", arg1))
		{
			aim.Source_set(0);
		}
		else
		if(0 == _stricmp("entityIndex", arg1))
		{
			if(3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				aim.EntityIndex = atoi(arg2);
				aim.RebuildCalc();
				return;
			}

			AimMessage(args->ArgV(0),
					   "mirv_aim entityIndex <n> - Entity index to aim after (use mirv_listentities to get one). Use "
					   "invalid index (i.e. -1) to deactivate re-targeting.\n"
					   "Current value: %i\n",
					   aim.EntityIndex);

			return;
		}
		else
		if(0 == _stricmp("point", arg1))
		{
			if(3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				if(0 == _stricmp("cam", arg2))
				{
					Vector3 offset(0, 0, 0);

					if(6 <= argc)
					{
						char const * arg3 = args->ArgV(3);
						char const * arg4 = args->ArgV(4);
						char const * arg5 = args->ArgV(5);

						offset.X = atof(arg3);
						offset.Y = atof(arg4);
						offset.Z = atof(arg5);
					}

					aim.TargetPoint(Vector3(g_Hook_VClient_RenderView.LastCameraOrigin[0],
											g_Hook_VClient_RenderView.LastCameraOrigin[1],
											g_Hook_VClient_RenderView.LastCameraOrigin[2]) +
									offset);
					return;
				}
				else
				if(0 == _stricmp("last", arg2))
				{
					Vector3 offset(0, 0, 0);

					if(6 <= argc)
					{
						char const * arg3 = args->ArgV(3);
						char const * arg4 = args->ArgV(4);
						char const * arg5 = args->ArgV(5);

						offset.X = atof(arg3);
						offset.Y = atof(arg4);
						offset.Z = atof(arg5);
					}

					aim.TargetPointFromLast(offset);
					return;
				}
				else
				if(0 == _stricmp("abs", arg2) && 6 <= argc)
				{
					Vector3 offset(0, 0, 0);

					{
						char const * arg3 = args->ArgV(3);
						char const * arg4 = args->ArgV(4);
						char const * arg5 = args->ArgV(5);

						offset.X = atof(arg3);
						offset.Y = atof(arg4);
						offset.Z = atof(arg5);
					}

					aim.TargetPoint(offset);
					return;
				}
			}

			AimMessage(args->ArgV(0), "mirv_aim point abs <fX> <fY> <fz> - Absolute point in world coordinates.\n"
									  "mirv_aim point cam [<fOffsetX> <fOffsetY> <fOffsetZ>] - Aim at current camera "
									  "position with optional offset in world coordinates.\n"
									  "mirv_aim point last [<fOffsetX> <fOffsetY> <fOffsetZ>] - Aim at last target "
									  "position with optional offset in world coordinates.\n");
			return;
		}
		else
		if(0 == _stricmp("offset", arg1))
		{
			if(5 <= argc)
			{
				char const * arg2 = args->ArgV(2);
				char const * arg3 = args->ArgV(3);
				char const * arg4 = args->ArgV(4);

				aim.OffSet = Vector3(atof(arg2), atof(arg3), atof(arg4));
				return;
			}

			AimMessage(
				args->ArgV(0),
				"mirv_aim offset <x> <y> <z> - Offset in target local space to aim at (3 floating point values).\n"
				"Current value: %f %f %f\n",
				aim.OffSet.X, aim.OffSet.Y, aim.OffSet.Z);
			return;
		}
		else
		if(0 == _stricmp("snapTo", arg1))
		{
			if(3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				aim.SnapTo = 0 != atoi(arg2);
				return;
			}

			AimMessage(args->ArgV(0),
					   "mirv_aim snapTo 0|1 - Whether to aim non-soft (1) or not (0).\n"
					   "Current value: %s\n",
					   aim.SnapTo ? "1" : "0");
			return;
		}
		else
		if(0 == _stricmp("velLimit", arg1))
		{
			if(3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				aim.LimitVelocity = atof(arg2);
				return;
			}

			AimMessage(args->ArgV(0),
					   "mirv_aim velLimit <fValue> - Max velocity (in angle degrees per second^1) possible (floating "
					   "point value).\n"
					   "Current value: %f\n",
					   aim.LimitVelocity);
			return;
		}
		else
		if(0 == _stricmp("accelLimit", arg1))
		{
			if(3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				aim.LimitAcceleration = atof(arg2);
				return;
			}

			AimMessage(args->ArgV(0),
					   "mirv_aim accelLimit <fValue> - Max acceleration (in angle degrees per second^2) possible "
					   "(floating point value).\n"
					   "Current value: %f\n",
					   aim.LimitAcceleration);
			return;
		}
		/*
				else
				if(0 == _stricmp("jerkLimit", arg1))
				{
					if(3 <= argc)
					{
						char const * arg2 = args->ArgV(2);

						aim.LimitJerk = atof(arg2);
						return;
					}

					AimMessage(args->ArgV(0),
						"mirv_aim jerkLimit <fValue> - Max jerk (in angle degrees per second^3) possible (floating point
		   value).\n" "Current value: %f\n", aim.LimitJerk
					);
					return;
				}
		*/
		else
		if(0 == _stricmp("origin", arg1))
		{
			if(3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				if(0 == _stricmp("net", arg2))
				{
					aim.Origin = Aiming::O_Net;
					aim.RebuildCalc();
					return;
				}
				else
				if(0 == _stricmp("view", arg2))
				{
					aim.Origin = Aiming::O_View;
					aim.RebuildCalc();
					return;
				}
			}

			char const * curValue = "[unknown]";
			switch (aim.Origin)
			{
			case Aiming::O_Net:
				curValue = "net";
				break;
			case Aiming::O_View:
				curValue = "view";
				break;
			}

			AimMessage(args->ArgV(0),
					   "mirv_aim origin net|view - Target origin to use.\n"
					   "Current value: %s\n",
					   curValue);
			return;
		}
		else
		if(0 == _stricmp("angles", arg1))
		{
			if(3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				if(0 == _stricmp("net", arg2))
				{
					aim.Angles = Aiming::A_Net;
					aim.RebuildCalc();
					return;
				}
				else
				if(0 == _stricmp("view", arg2))
				{
					aim.Angles = Aiming::A_View;
					aim.RebuildCalc();
					return;
				}
			}

			char const * curValue = "[unknown]";
			switch (aim.Angles)
			{
			case Aiming::A_Net:
				curValue = "net";
				break;
			case Aiming::A_View:
				curValue = "view";
				break;
			}

			AimMessage(args->ArgV(0),
					   "mirv_aim angles net|view - Target angles to use.\n"
					   "Current value: %s\n",
					   curValue);
			return;
		}
		else
		if(0 == _stricmp("up", arg1))
		{
			if(3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				if(0 == _stricmp("input", arg2))
				{
					aim.Up = Aiming::U_Input;
					return;
				}
				else
				if(0 == _stricmp("world", arg2))
				{
					aim.Up = Aiming::U_World;
					return;
				}
			}

			char const * curValue = "[unknown]";
			switch (aim.Up)
			{
			case Aiming::U_Input:
				curValue = "input";
				break;
			case Aiming::U_World:
				curValue = "world";
				break;
			}

			AimMessage(args->ArgV(0),
					   "mirv_aim up input|world - Camera up direction to use.\n"
					   "Current value: %s\n",
					   curValue);
			return;
		}
	}

	AimMessage(args->ArgV(0),
			   "mirv_aim active [...] - Whether aiming is active.\n"
			   "mirv_aim softDeactivate [...] - Whether to support soft deactivation (for snapTo 0).\n"
			   "mirv_aim calcVecAng [...] - Source for target (overrides entityIndex, point, origin, angles).\n"
			   "mirv_aim calcVecAngClear - Clears source for target (no target) (overrides entityIndex, point, origin, "
			   "angles).\n"
			   "mirv_aim entityIndex [...] - Entity index to aim after (use mirv_listentities to get one).\n"
			   "mirv_aim point [...] - Point to aim after.\n"
			   "mirv_aim origin [...] - Target origin to use.\n"
			   "mirv_aim angles [...] - Target angles to use.\n"
			   "mirv_aim offset [...] - Offset in target space to aim at.\n"
			   "mirv_aim up [...] - How to determine the camera up direction.\n"
			   "mirv_aim snapTo [...] - Whether to aim non-soft or soft.\n"
			   "mirv_aim velLimit [...] - Max velocity possible (for snapTo 0).\n"
			   "mirv_aim accelLimit [...] - Max acceleration possible (for snapTo 0).\n"
			   // does not work atm // "mirv_aim jerkLimit [...] - Max jerk possible (for snapTo 0).\n"
	);
}

CON_COMMAND(mirv_aim, "Aiming system control.")
{
	if (args->ArgC() >= 2 && !_stricmp(args->ArgV(1), "camera"))
	{
		MirvCam_AimCommand(args, MirvAim_Command);
		return;
	}
	if (args->ArgC() < 2)
		Tier0_Msg("mirv_aim camera <ID/name> [...] - Configure aiming for an independent camera.\n");
	MirvAim_Command(args, g_Aiming);
}

extern class CommandSystem g_CommandSystem;

CON_COMMAND(mirv_cmd, "Command system (for scheduling commands).")
{
	g_CommandSystem.Console_Command(args);
}

extern int g_iForcePostDataUpdateChanged;
extern bool g_b_Suppress_csgo_engine_Do_CCLCMsg_FileCRCCheck;
extern bool Install_csgo_engine_Do_CCLCMsg_FileCRCCheck();

extern float g_Mirv_Pov_Interp_OrgFac[2];
extern float g_Mirv_Pov_Interp_PingFac[2];
extern float g_Mirv_Pov_Interp_Offset[2];

extern float g_panorama_fps;


bool g_bBlockHostError = false;

typedef void (*Host_Error_t)(const char * fmt, ...);
Host_Error_t g_Org_HostError = nullptr;
void New_HostError(const char * fmt, ...) {
	va_list args;
	va_start(args, fmt);
	char buff[1024];
	vsnprintf(buff,1023,fmt,args);
	buff[1023] = 0;
	advancedfx::Warning("Suppressing Host_Error: %s\n",buff);
	va_end(args);
}

// TF2 POV recorder sound mute. IEngineSoundClient003 and SndInfo_t from
// Valve's public SDK. No mixer replacement or sound-position changes.
namespace
{
struct Tf2ActiveSound
{
	int Guid;
	void *Filename;
	int Source, Channel, Speaker;
	float Volume, LastSpatializedVolume, Radius;
	int Pitch;
	void *Origin, *Direction;
	bool UpdatePositions, Sentence, DryMix, IsSpeaker, SpecialDsp, FromServer;
};
// CUtlVector<SndInfo_t> ABI. The engine grows this buffer using tier0's
// allocator; release it through that same allocator, never our CRT.
struct Tf2ActiveSoundList
{
	Tf2ActiveSound *Memory = nullptr;
	int Capacity = 0, GrowSize = 0, Size = 0;
	Tf2ActiveSound *Elements = nullptr;
};
static_assert(sizeof(Tf2ActiveSound) == (sizeof(void *) == 8 ? 72 : 52), "SndInfo_t ABI");
static_assert(offsetof(Tf2ActiveSound, Origin) == (sizeof(void *) == 8 ? 48 : 36), "SndInfo_t ABI");
static_assert(offsetof(Tf2ActiveSoundList, Size) == (sizeof(void *) == 8 ? 16 : 12), "CUtlVector ABI");
static_assert(sizeof(Tf2ActiveSoundList) == (sizeof(void *) == 8 ? 32 : 20), "CUtlVector ABI");
struct Tf2MutedSound
{
	void *Filename;
	int Source;
	float Volume;
};
bool g_Tf2RecorderSoundMute = false;
std::atomic_bool g_Tf2RecorderMuteArmed{false};
void *g_Tf2RecorderSound = nullptr;
Tf2ActiveSoundList g_Tf2RecorderSoundList;
std::map<int, Tf2MutedSound> g_Tf2MutedSounds;
const char *g_Tf2RecorderSoundStatus = "Disabled.";

bool Tf2RecorderSoundPov()
{
	return (g_SourceSdkVer == SourceSdkVer_TF2 || g_SourceSdkVer == SourceSdkVer_TF2Classified) &&
	       g_VEngineClient && g_VEngineClient->IsPlayingDemo() && !g_VEngineClient->IsHLTV() &&
	       !g_VEngineClient->IsDrawingLoadingImage() && g_VEngineClient->GetLocalPlayer() > 0;
}
// Stop new sounds before S_StartSound can allocate/queue an audible channel.
// Its prefix is verified through the versioned engine interface's ambient
// emitter below. Source and channel precede pointers on both supported ABIs.
// Native StartSoundParams_t prefix through pitch. In particular, Flags is
// BEFORE Pitch; normal pitch 100 contains the same bits as stop requests.
struct Tf2StartSoundPrefix
{
	bool StaticSound;
	int UserData, Source, Channel;
	void *Sfx;
	float Origin[3], Direction[3];
	bool UpdatePositions;
	float Volume;
	int SoundLevel, Flags, Pitch;
};
static_assert(offsetof(Tf2StartSoundPrefix, Source) == 8, "StartSoundParams_t source ABI");
static_assert(offsetof(Tf2StartSoundPrefix, Channel) == 12, "StartSoundParams_t channel ABI");
static_assert(offsetof(Tf2StartSoundPrefix, Flags) == (sizeof(void *) == 8 ? 60 : 56),
              "StartSoundParams_t flags ABI");
static_assert(offsetof(Tf2StartSoundPrefix, Pitch) == (sizeof(void *) == 8 ? 64 : 60),
              "StartSoundParams_t pitch ABI");
using Tf2StartSound = int(__cdecl *)(void *);
Tf2StartSound g_Tf2StartSound = nullptr;
std::shared_ptr<const std::set<int>> g_Tf2RecorderSoundTargets;
std::atomic<unsigned long long> g_Tf2RecorderSoundsBlocked{0};
std::atomic<DWORD> g_Tf2RecorderSoundThread{0};

bool Tf2RecorderSoundOwned(int source, int recorder)
{
	if (source == -1 || source == recorder)
		return true;
	if (source <= 0 || !CClientToolsTf2::Instance())
		return false;
	auto *tools = CClientToolsTf2::Instance()->GetClientTools();
	if (!tools)
		return false;
	int count = 0;
	for (auto entity = tools->FirstEntity(); entity && count++ < 8192; entity = tools->NextEntity(entity))
	{
		if (tools->GetEntIndex(entity) != source)
			continue;
		for (int depth = 0; depth < 16 && entity; ++depth)
		{
			if (tools->GetEntIndex(entity) == recorder)
				return true;
			entity = tools->GetOwnerEntity(entity);
		}
		break;
	}
	return false;
}
int __cdecl Tf2RecorderStartSound(void *params)
{
	auto targets = std::atomic_load(&g_Tf2RecorderSoundTargets);
	if (params &&
	    (targets || (g_Tf2RecorderMuteArmed.load() && GetCurrentThreadId() == g_Tf2RecorderSoundThread)))
	{
		int source, channel, flags;
		std::memcpy(&source, static_cast<const char *>(params) + offsetof(Tf2StartSoundPrefix, Source),
		            sizeof(source));
		std::memcpy(&channel, static_cast<const char *>(params) + offsetof(Tf2StartSoundPrefix, Channel),
		            sizeof(channel));
		std::memcpy(&flags, static_cast<const char *>(params) + offsetof(Tf2StartSoundPrefix, Flags),
		            sizeof(flags));
		// Always allow stop requests and microphone voice chat. Perform client
		// entity queries only on the thread that enabled this control; sound
		// workers use the immutable ownership snapshot published each frame.
		bool owned = targets && targets->count(source) != 0;
		if (GetCurrentThreadId() == g_Tf2RecorderSoundThread)
			owned = Tf2RecorderSoundPov() && Tf2RecorderSoundOwned(source, g_VEngineClient->GetLocalPlayer());
		// Anonymous static ambient sounds also use source -1; they are not
		// recorder speech/weapon effects and must retain background audio.
		const bool ambient = source == -1 && *static_cast<const unsigned char *>(params) != 0;
		if (!(flags & (4 | 32)) && !(channel >= 8 && channel < 136) && !ambient && owned)
		{
			g_Tf2RecorderSoundsBlocked.fetch_add(1, std::memory_order_relaxed);
			return 0; // Native failure/no channel result, as used by mirv_snd_filter.
		}
	}
	return g_Tf2StartSound(params);
}
// Platform-specific resolver kept separate from the filtering policy for tests.
bool Tf2SoundCodeRead(const void *address, void *buffer, size_t length)
{
	MEMORY_BASIC_INFORMATION info{};
	SIZE_T read = 0;
	return VirtualQuery(address, &info, sizeof(info)) && !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
	       (info.Protect &
	        (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) &&
	       ReadProcessMemory(GetCurrentProcess(), address, buffer, length, &read) && read == length;
}
void *Tf2FindStartSound(const void *ambient, bool is64)
{
	unsigned char code[256];
	if (!Tf2SoundCodeRead(ambient, code, sizeof(code)))
		return nullptr;
	// Verify the ambient emitter builds a static/local-player prefix: its
	// source and channel stores are exactly +8/+12 from the static flag.
	bool prefix = false;
	for (size_t i = 0; i + 25 < sizeof(code); ++i)
	{
		if (is64)
		{
			const unsigned char a[]{0xc6, 0x44, 0x24}, b[]{0xc7, 0x44, 0x24};
			if (!std::memcmp(code + i, a, 3) && code[i + 4] == 1 && !std::memcmp(code + i + 5, b, 3) &&
			    code[i + 8] == code[i + 3] + 8 && !std::memcmp(code + i + 9, "\xff\xff\xff\xff", 4) &&
			    !std::memcmp(code + i + 13, b, 3) && code[i + 16] == code[i + 3] + 12 &&
			    !std::memcmp(code + i + 17, "\x06\x00\x00\x00", 4))
			{
				for (size_t j = 0; j + 4 < sizeof(code); ++j)
					if (!std::memcmp(code + j, "\x89\x44\x24", 3) && code[j + 3] == code[i + 3] + 60)
						prefix = true; // Ambient flags store verifies the flags offset too.
			}
		}
		else if (code[i] == 0xc6 && code[i + 1] == 0x45 && code[i + 3] == 1 && code[i + 4] == 0xc7 &&
		         code[i + 5] == 0x45 && code[i + 6] == static_cast<unsigned char>(code[i + 2] + 8) &&
		         !std::memcmp(code + i + 7, "\xff\xff\xff\xff", 4) && code[i + 11] == 0xc7 &&
		         code[i + 12] == 0x45 && code[i + 13] == static_cast<unsigned char>(code[i + 2] + 12) &&
		         !std::memcmp(code + i + 14, "\x06\x00\x00\x00", 4))
		{
			for (size_t j = 0; j + 3 < sizeof(code); ++j)
				if (code[j] == 0x89 && code[j + 1] == 0x45 &&
				    code[j + 2] == static_cast<unsigned char>(code[i + 2] + 56))
					prefix = true;
		}
	}
	if (!prefix)
		return nullptr;
	void *result = nullptr;
	for (size_t i = 0; i + 5 <= sizeof(code); ++i)
	{
		if (code[i] != 0xe8)
			continue;
		int displacement;
		std::memcpy(&displacement, code + i + 1, sizeof(displacement));
		auto target = reinterpret_cast<const unsigned char *>(ambient) + i + 5 + displacement;
		unsigned char entry[21];
		if (!Tf2SoundCodeRead(target, entry, sizeof(entry)))
			continue;
		const bool match = is64 ? !std::memcmp(entry, "\x40\x57\x48\x81\xec", 5) &&
		                              !std::memcmp(entry + 9, "\x48\x83\x79\x10\x00\x48\x8b\xf9\x75", 9) &&
		                              !std::memcmp(entry + 19, "\x33\xc0", 2)
		                        : !std::memcmp(entry, "\x55\x8b\xec\x81\xec", 5) &&
		                              !std::memcmp(entry + 9, "\x56\x8b\x75\x08\x83\x7e\x10\x00\x75", 9) &&
		                              !std::memcmp(entry + 19, "\x33\xc0", 2);
		if (match)
		{
			if (result && result != target)
				return nullptr;
			result = const_cast<unsigned char *>(target);
		}
	}
	return result;
}
bool Tf2InstallRecorderSoundHook(void *sound)
{
	if (g_Tf2StartSound)
		return true;
	auto address = Tf2FindStartSound((*static_cast<void ***>(sound))[11], sizeof(void *) == 8);
	if (!address)
		return false;
	g_Tf2StartSound = reinterpret_cast<Tf2StartSound>(address);
	LONG error = DetourTransactionBegin();
	if (error == NO_ERROR)
	{
		error = DetourUpdateThread(GetCurrentThread());
		if (error == NO_ERROR)
			error = DetourAttach(reinterpret_cast<PVOID *>(&g_Tf2StartSound),
			                     reinterpret_cast<PVOID>(Tf2RecorderStartSound));
		if (error == NO_ERROR)
			error = DetourTransactionCommit();
		else
			DetourTransactionAbort();
	}
	if (error != NO_ERROR)
		g_Tf2StartSound = nullptr;
	return error == NO_ERROR;
}
// End platform-specific recorder sound resolver.
bool Tf2RecorderSoundQuery()
{
	if (!g_Tf2RecorderSound)
		return false;
	// GetActiveSounds appends; retain capacity but discard the previous snapshot.
	g_Tf2RecorderSoundList.Size = 0;
	using Query = void(__thiscall *)(void *, Tf2ActiveSoundList &);
	reinterpret_cast<Query>((*static_cast<void ***>(g_Tf2RecorderSound))[17])(g_Tf2RecorderSound,
	                                                                          g_Tf2RecorderSoundList);
	return g_Tf2RecorderSoundList.Size >= 0 &&
	       g_Tf2RecorderSoundList.Size <= g_Tf2RecorderSoundList.Capacity &&
	       (!g_Tf2RecorderSoundList.Size || g_Tf2RecorderSoundList.Memory);
}
void Tf2RecorderSoundVolume(int guid, float volume)
{
	using SetVolume = void(__thiscall *)(void *, int, float);
	reinterpret_cast<SetVolume>((*static_cast<void ***>(g_Tf2RecorderSound))[16])(g_Tf2RecorderSound, guid,
	                                                                              volume);
}
void Tf2RecorderSoundRestore(const Tf2ActiveSound &sound)
{
	auto found = g_Tf2MutedSounds.find(sound.Guid);
	if (found != g_Tf2MutedSounds.end() && found->second.Source == sound.Source &&
	    found->second.Filename == sound.Filename && sound.Volume == 0)
		Tf2RecorderSoundVolume(sound.Guid, found->second.Volume);
}
} // namespace
bool MirvFix_ArmRecorderSoundMute(bool enabled)
{
	g_Tf2RecorderMuteArmed.store(enabled);
	if (!enabled)
		return true;
	if (g_SourceSdkVer != SourceSdkVer_TF2 && g_SourceSdkVer != SourceSdkVer_TF2Classified)
		return false;
	void *sound = g_AppSystemFactory ? g_AppSystemFactory("IEngineSoundClient003", nullptr) : nullptr;
	if (!sound || !Tf2InstallRecorderSoundHook(sound))
		return false;
	g_Tf2RecorderSoundThread = GetCurrentThreadId();
	return true;
}
bool MirvFix_GetRecorderSoundMute()
{
	return g_Tf2RecorderSoundMute;
}
const char *MirvFix_RecorderSoundStatus()
{
	return g_Tf2RecorderSoundStatus;
}
bool MirvFix_SetRecorderSoundMute(bool enabled)
{
	if (!enabled)
	{
		std::atomic_store(&g_Tf2RecorderSoundTargets, std::shared_ptr<const std::set<int>>{});
		if (Tf2RecorderSoundQuery())
			for (int i = 0; i < g_Tf2RecorderSoundList.Size; ++i)
				Tf2RecorderSoundRestore(g_Tf2RecorderSoundList.Memory[i]);
		g_Tf2MutedSounds.clear();
		if (g_Tf2RecorderSoundList.Memory && SOURCESDK::L4D2::g_pMemAlloc)
			SOURCESDK::L4D2::g_pMemAlloc->Free(g_Tf2RecorderSoundList.Memory);
		g_Tf2RecorderSoundList = {};
		g_Tf2RecorderSound = nullptr;
		g_Tf2RecorderSoundMute = false;
		g_Tf2RecorderSoundStatus = "Disabled; restored volumes of surviving sounds still owned by the mute.";
		return true;
	}
	if (g_Tf2RecorderSoundMute)
		return true;
	if (!Tf2RecorderSoundPov() || !SOURCESDK::L4D2::g_pMemAlloc || !CClientToolsTf2::Instance() ||
	    !CClientToolsTf2::Instance()->GetClientTools())
	{
		g_Tf2RecorderSoundStatus = "Requires a playing TF2/TF2C POV demo and native client tools/allocator.";
		return false;
	}
	if (!g_AppSystemFactory || !(g_Tf2RecorderSound = g_AppSystemFactory("IEngineSoundClient003", nullptr)))
	{
		g_Tf2RecorderSoundStatus = "IEngineSoundClient003 is unavailable.";
		return false;
	}
	if (!Tf2InstallRecorderSoundHook(g_Tf2RecorderSound))
	{
		g_Tf2RecorderSound = nullptr;
		g_Tf2RecorderSoundStatus =
		    "Pre-playback recorder sound filter unavailable for this engine; mute not enabled.";
		return false;
	}
	g_Tf2RecorderSoundThread = GetCurrentThreadId();
	g_Tf2RecorderSoundsBlocked.store(0);
	g_Tf2RecorderSoundMute = true;
	g_Tf2RecorderSoundStatus = "Enabled. New recorder sounds are blocked before playback.";
	MirvFix_RecorderSoundUpdate();
	return g_Tf2RecorderSoundMute;
}
void MirvFix_RecorderSoundUpdate()
{
	if (!g_Tf2RecorderSoundMute)
		return;
	// A backward seek may temporarily leave playback while the loading image is up.
	if (g_VEngineClient && g_VEngineClient->IsDrawingLoadingImage())
		return;
	if (!Tf2RecorderSoundPov())
	{
		MirvFix_SetRecorderSoundMute(false);
		return;
	}
	if (!Tf2RecorderSoundQuery())
	{
		MirvFix_SetRecorderSoundMute(false);
		g_Tf2RecorderSoundStatus = "Active sound query failed; mute disabled.";
		return;
	}
	auto *tools = CClientToolsTf2::Instance() ? CClientToolsTf2::Instance()->GetClientTools() : nullptr;
	if (!tools)
	{
		MirvFix_SetRecorderSoundMute(false);
		g_Tf2RecorderSoundStatus = "Client tools unavailable; mute disabled.";
		return;
	}
	const int recorder = g_VEngineClient->GetLocalPlayer();
	std::set<int> owned{-1, recorder};
	int count = 0;
	for (auto entity = tools->FirstEntity(); entity && count++ < 8192; entity = tools->NextEntity(entity))
	{
		const int index = tools->GetEntIndex(entity);
		if (index <= 0)
			continue; // Do not alias world/UI audio to a client-only owned entity.
		auto owner = entity;
		for (int depth = 0; depth < 16 && owner; ++depth)
		{
			if (tools->GetEntIndex(owner) == recorder)
			{
				owned.insert(index);
				break;
			}
			owner = tools->GetOwnerEntity(owner);
		}
	}
	std::atomic_store(&g_Tf2RecorderSoundTargets, std::make_shared<const std::set<int>>(owned));
	std::map<int, Tf2MutedSound> active;
	for (int i = 0; i < g_Tf2RecorderSoundList.Size; ++i)
	{
		const auto &sound = g_Tf2RecorderSoundList.Memory[i];
		// SDK CHAN_VOICE_BASE..CHAN_USER_BASE-1 belongs to microphone voice chat,
		// unlike character speech on CHAN_VOICE / CHAN_VOICE2.
		const bool microphone = sound.Channel >= 8 && sound.Channel < 136;
		const bool ambient = sound.Source == -1 && sound.Channel == 6;
		if (microphone || ambient || !owned.count(sound.Source) || !std::isfinite(sound.Volume) ||
		    sound.Volume < 0 || sound.Volume > 1)
		{
			Tf2RecorderSoundRestore(sound);
			continue;
		}
		float original = sound.Volume;
		auto previous = g_Tf2MutedSounds.find(sound.Guid);
		if (sound.Volume == 0 && previous != g_Tf2MutedSounds.end() &&
		    previous->second.Source == sound.Source && previous->second.Filename == sound.Filename)
			original = previous->second.Volume;
		active.emplace(sound.Guid, Tf2MutedSound{sound.Filename, sound.Source, original});
		if (sound.Volume != 0)
			Tf2RecorderSoundVolume(sound.Guid, 0);
	}
	g_Tf2MutedSounds.swap(active); // Drop finished sounds and reused identities.
}
// End TF2 POV recorder sound mute.

// TF2 demo interpolation controls. Reuse the registered engine cvar interfaces;
// WrpConVarRef currently wraps only CS:GO's encoded ConVar representation.
namespace
{
bool Tf2InterpolationValues(float values[3], bool write)
{
	if (g_SourceSdkVer != SourceSdkVer_TF2 && g_SourceSdkVer != SourceSdkVer_TF2Classified)
		return false;
	auto access = [&](auto *iface)
	{
		if (!iface)
			return false;
		const char *names[] = {"cl_interpolate", "cl_interp", "cl_interp_ratio"};
		decltype(iface->FindVar(names[0])) vars[3];
		for (int i = 0; i < 3; ++i)
			if (!(vars[i] = iface->FindVar(names[i])))
				return false;
		for (int i = 0; i < 3; ++i)
		{
			if (write)
				vars[i]->SetValue(values[i]);
			else
				values[i] = vars[i]->GetFloat();
		}
		return true;
	};
	if (SOURCESDK::L4D2::g_pCVar)
		return access(SOURCESDK::L4D2::g_pCVar);
	return access(SOURCESDK::CSS::g_pCVar);
}
bool g_Tf2InterpolationActive = false;
float g_Tf2InterpolationOriginal[3] = {}, g_Tf2InterpolationApplied[3] = {};
bool InterpolationMatches(float a, float b)
{
	return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) < 1e-5f;
}
} // namespace
bool MirvFix_PlayerInterpolationAvailable()
{
	float values[3];
	return g_VEngineClient && g_VEngineClient->IsPlayingDemo() && !g_VEngineClient->IsDrawingLoadingImage()
		&& Tf2InterpolationValues(values, false) &&
		   std::isfinite(values[0]) && std::isfinite(values[1]) && std::isfinite(values[2]);
}
double MirvFix_GetPlayerInterpolation()
{
	return g_Tf2InterpolationActive ? g_Tf2InterpolationApplied[1] : -1;
}
bool MirvFix_SetPlayerInterpolation(double seconds)
{
	if (seconds == -1)
	{
		if (!g_Tf2InterpolationActive)
			return true;
		float current[3];
		if (!Tf2InterpolationValues(current, false))
			return false;
		// Preserve any settings the user explicitly changed while the fix was active.
		for (int i = 0; i < 3; ++i)
			if (InterpolationMatches(current[i], g_Tf2InterpolationApplied[i]))
				current[i] = g_Tf2InterpolationOriginal[i];
		if (!Tf2InterpolationValues(current, true))
			return false;
		float restored[3];
		if (!Tf2InterpolationValues(restored, false)) return false;
		for (int i = 0; i < 3; ++i)
			if (!InterpolationMatches(current[i], restored[i])) return false;
		g_Tf2InterpolationActive = false;
		return true;
	}
	if (!std::isfinite(seconds) || seconds < .001 || seconds > 1 || !MirvFix_PlayerInterpolationAvailable())
		return false;
	float before[3];
	if (!Tf2InterpolationValues(before, false))
		return false;
	float original[3];
	for (int i = 0; i < 3; ++i)
		original[i] = g_Tf2InterpolationActive && InterpolationMatches(before[i], g_Tf2InterpolationApplied[i])
			? g_Tf2InterpolationOriginal[i] : before[i];
	float target[3] = {1, (float)seconds, 2}, applied[3];
	if (!Tf2InterpolationValues(target, true) || !Tf2InterpolationValues(applied, false))
	{
		Tf2InterpolationValues(before, true);
		return false;
	}
	for (int i = 0; i < 3; ++i)
		if (!InterpolationMatches(applied[i], target[i]))
		{
			Tf2InterpolationValues(before, true);
			return false;
		}
	std::copy(original, original + 3, g_Tf2InterpolationOriginal);
	std::copy(applied, applied + 3, g_Tf2InterpolationApplied);
	g_Tf2InterpolationActive = true;
	return true;
}
void MirvFix_Update()
{
	// FRAME_START also runs when there is no rendered world. Release audio
	// ownership here; query/mute after network updates at FRAME_RENDER_START.
	if (g_Tf2RecorderSoundMute && (!g_VEngineClient || !g_VEngineClient->IsDrawingLoadingImage()) &&
		!Tf2RecorderSoundPov())
		MirvFix_SetRecorderSoundMute(false);
	if (!g_Tf2InterpolationActive)
		return;
	// Backward seeking reloads the demo. A temporary !IsPlayingDemo during
	// the loading screen is not the end of playback. Defer ownership checks
	// until loading finishes; explicit default still works during loading.
	if (g_VEngineClient && g_VEngineClient->IsDrawingLoadingImage())
		return;
	float current[3];
	bool changed = !g_VEngineClient || !g_VEngineClient->IsPlayingDemo();
	if (Tf2InterpolationValues(current, false))
		for (int i = 0; i < 3; ++i)
			changed |= !InterpolationMatches(current[i], g_Tf2InterpolationApplied[i]);
	if (changed)
		MirvFix_SetPlayerInterpolation(-1);
}

static void MirvFix_PrintPlayerInterpolationStatus()
{
	float values[3];
	const bool available = Tf2InterpolationValues(values, false);
	const bool loading = g_VEngineClient && g_VEngineClient->IsDrawingLoadingImage();
	const bool playing = g_VEngineClient && g_VEngineClient->IsPlayingDemo();
	bool matches = available;
	if (g_Tf2InterpolationActive && available)
		for (int i = 0; i < 3; ++i)
			matches &= InterpolationMatches(values[i], g_Tf2InterpolationApplied[i]);
	Tier0_Msg("Player interpolation control: %s; playback: %s.\n",
	          g_Tf2InterpolationActive ? (loading ? "waiting for reload" : "enabled") : "default",
	          loading   ? "loading"
	          : playing ? (g_VEngineClient->IsHLTV() ? "STV/HLTV" : "POV/other demo")
	                    : "no demo");
	if (g_Tf2InterpolationActive)
		Tier0_Msg("Requested cl_interp: %.6g seconds; native settings: %s.\n", g_Tf2InterpolationApplied[1],
		          available ? (matches ? "match" : "overridden") : "unavailable");
	if (available)
		Tier0_Msg("Native cl_interpolate=%.6g, cl_interp=%.6g, cl_interp_ratio=%.6g.\n", values[0], values[1],
		          values[2]);
	else
		Tier0_Msg("Native interpolation variables are unavailable.\n");
	Tier0_Msg(
	    "These are engine cvar values, not a measurement of rendered delay. POV prediction and "
	    "per-entity interpolation rules can differ; compare the same movement with default settings.\n");
}
// End TF2 demo interpolation controls.

// TF2 POV deathcam control. Public Source SDK receive-table layouts; resolve
// the existing proxy from VClient017 metadata instead of scanning game code.
namespace
{
struct Tf2FixRecvTable;
struct Tf2FixRecvProp;
struct Tf2FixVariant
{
	union {
		float Float;
		int Int;
		const char *String;
		void *Data;
		float Vector[3];
	};
	int Type;
};
struct Tf2FixProxyData
{
	const Tf2FixRecvProp *Prop;
	Tf2FixVariant Value;
	int Element, ObjectId;
};
using Tf2FixProxy = void (*)(const Tf2FixProxyData *, void *, void *);
struct Tf2FixRecvProp
{
	const char *Name;
	int Type, Flags, StringSize;
	bool InsideArray;
	const void *Extra;
	Tf2FixRecvProp *Array;
	void *ArrayLengthProxy;
	Tf2FixProxy Proxy;
	void *TableProxy;
	Tf2FixRecvTable *Table;
	int Offset, Stride, Elements;
	const char *ParentName;
};
struct Tf2FixRecvTable
{
	Tf2FixRecvProp *Props;
	int Count;
	void *Decoder;
	const char *Name;
	bool Initialized, InMainList;
};
struct Tf2FixClientClass
{
	void *Create, *CreateEvent;
	const char *Name;
	Tf2FixRecvTable *Table;
	Tf2FixClientClass *Next;
	int Id;
};
static_assert(sizeof(Tf2FixRecvProp) == (sizeof(void *) == 8 ? 96 : 60), "TF2 RecvProp ABI");
static_assert(sizeof(Tf2FixProxyData) == (sizeof(void *) == 8 ? 40 : 28), "TF2 proxy data ABI");
static_assert(offsetof(Tf2FixRecvProp, Proxy) == (sizeof(void *) == 8 ? 48 : 32), "TF2 proxy offset");
void *g_Tf2FixClient = nullptr;
bool g_Tf2PovDeathcam = false;
Tf2FixProxy g_Tf2ObserverProxy = nullptr;
unsigned int g_Tf2DeathcamBlocked = 0;

void Tf2FixObserverMode(const Tf2FixProxyData *data, void *object, void *out)
{
	// TF2 shareddefs.h and inspected TF2C x64 client: deathcam=1, freezecam=2, POI=6, roaming=7.
	if (g_Tf2PovDeathcam && data && data->Prop && data->Prop->Name &&
	    !std::strcmp(data->Prop->Name, "m_iObserverMode") &&
	    (g_SourceSdkVer == SourceSdkVer_TF2 || g_SourceSdkVer == SourceSdkVer_TF2Classified) &&
	    g_VEngineClient && g_VEngineClient->IsPlayingDemo() && !g_VEngineClient->IsHLTV() &&
	    data->ObjectId > 0 && data->ObjectId == g_VEngineClient->GetLocalPlayer() &&
	    (data->Value.Int == 1 || data->Value.Int == 2))
	{
		auto replacement = *data;
		replacement.Value.Int = 7;
		++g_Tf2DeathcamBlocked;
		g_Tf2ObserverProxy(&replacement, object, out);
		return;
	}
	g_Tf2ObserverProxy(data, object, out);
}

Tf2FixRecvProp *Tf2FindObserverMode(Tf2FixRecvTable *table, std::set<Tf2FixRecvTable *> &visited,
                                    int depth = 0)
{
	if (!table || depth >= 64 || visited.size() >= 4096 || !visited.insert(table).second || !table->Name ||
	    table->Count < 0 || table->Count > 4096 || (table->Count && !table->Props))
		return nullptr;
	for (int i = 0; i < table->Count; ++i)
	{
		auto &prop = table->Props[i];
		if (!std::strcmp(table->Name, "DT_BasePlayer") && prop.Name &&
		    !std::strcmp(prop.Name, "m_iObserverMode") && prop.Type == 0 && prop.Proxy)
			return &prop;
		if (prop.Type == 6)
			if (auto found = Tf2FindObserverMode(prop.Table, visited, depth + 1))
				return found;
	}
	return nullptr;
}
} // namespace

// Read-only visibility metadata for scene capture. Reuse the verified receive-table
// layout above; this neither installs repair proxies nor changes gameplay state.
namespace
{
struct ScenePlayerFields
{
	int Life = -1, Effects = -1, Team = -1, MoveParent = -1, CollisionGroup = -1, Skin = -1;
	int ModelIndex = -1, NetworkOrigin = -1, NetworkAngles = -1;
};
static std::map<const Tf2FixRecvTable *, ScenePlayerFields> g_ScenePlayerFields;
static ScenePlayerFields SceneFindPlayerFields(const Tf2FixRecvTable *table)
{
	ScenePlayerFields fields;
	int offset = 0;
	std::set<const Tf2FixRecvTable *> visited;
	for (int depth = 0; table && depth < 64 && visited.insert(table).second; ++depth)
	{
		if (table->Count < 0 || table->Count > 4096 || (table->Count && !table->Props))
			return {};
		const Tf2FixRecvProp *base = nullptr;
		for (int i = 0; i < table->Count; ++i)
		{
			const auto &prop = table->Props[i];
			if (!prop.Name || prop.Offset < 0 || prop.Offset > 65532 - offset)
				continue;
			if (prop.Type == 6 && !std::strcmp(prop.Name, "baseclass"))
				base = &prop;
			// Only the direct DT_BaseEntity fields, not arbitrary nested proxies.
			if (table->Name && !std::strcmp(table->Name,"DT_BaseEntity") && prop.Offset > 0) {
				if (prop.Type == 0 && !std::strcmp(prop.Name,"m_nModelIndex")) fields.ModelIndex=offset+prop.Offset;
				if (prop.Type == 2 && !std::strcmp(prop.Name,"m_vecOrigin") && offset+prop.Offset<=65524) fields.NetworkOrigin=offset+prop.Offset;
				if (prop.Type == 2 && !std::strcmp(prop.Name,"m_angRotation") && offset+prop.Offset<=65524) fields.NetworkAngles=offset+prop.Offset;
			}
			if (prop.Type != 0)
				continue;
			if (fields.Life < 0 && !std::strcmp(prop.Name, "m_lifeState"))
				fields.Life = offset + prop.Offset;
			if (fields.Effects < 0 && !std::strcmp(prop.Name, "m_fEffects"))
				fields.Effects = offset + prop.Offset;
			if (fields.Team < 0 && !std::strcmp(prop.Name, "m_iTeamNum"))
				fields.Team = offset + prop.Offset;
			if (fields.Skin < 0 && !std::strcmp(prop.Name, "m_nSkin"))
				fields.Skin = offset + prop.Offset;
			if (fields.CollisionGroup < 0 && !std::strcmp(prop.Name, "m_CollisionGroup"))
				fields.CollisionGroup = offset + prop.Offset;
			if (fields.MoveParent < 0 && !std::strcmp(prop.Name, "moveparent"))
				fields.MoveParent = offset + prop.Offset;
		}
		if (!base)
			break;
		offset += base->Offset;
		table = base->Table;
	}
	return fields;
}
} // namespace
static const ScenePlayerFields &SceneFieldsForTable(const Tf2FixRecvTable *table)
{
	auto found = g_ScenePlayerFields.find(table);
	if (found == g_ScenePlayerFields.end())
	{
		if (g_ScenePlayerFields.size() >= 256)
			g_ScenePlayerFields.clear();
		found = g_ScenePlayerFields.emplace(table, SceneFindPlayerFields(table)).first;
	}
	return found->second;
}
// Read-only decoder-backed diagnostic. Source SDK C_BaseEntity stores the
// model index as a short, and these two receive props as three floats.
// No guessed offsets, proxy replacement, or historical world-transform claims.
unsigned Mirv_Tf2_SceneNetworkFields(const void *object,const void *clientClass,int &model,float origin[3],float angles[3],std::uint32_t &parent)
{
    model=0;parent=0xffffffff;
    if(!object||!clientClass)return 0;
    const auto table=static_cast<const Tf2FixClientClass *>(clientClass)->Table;
    if(!table)return 0;
    const auto &f=SceneFieldsForTable(table);
    const auto bytes=static_cast<const unsigned char *>(object);
    auto read=[&](int off,void *dest,size_t size){
        SIZE_T got=0;
        return off>=0&&ReadProcessMemory(GetCurrentProcess(),bytes+off,dest,size,&got)&&got==size;
    };
    auto vector=[&](int off,float *v){
        return read(off,v,3*sizeof(float))&&std::all_of(v,v+3,[](float x){return std::isfinite(x)&&std::abs(x)<=1.e7f;});
    };
    unsigned mask=0;std::int16_t index=0;
    if(read(f.ModelIndex,&index,sizeof(index))){model=index;mask|=1;}
    if(vector(f.NetworkOrigin,origin))mask|=2;
    if(vector(f.NetworkAngles,angles))mask|=4;
    if(read(f.MoveParent,&parent,sizeof(parent)))mask|=8;
    return mask;
}
void Mirv_Tf2_SceneSkinTeam(const void *object, const void *clientClass, int &skin, int &team)
{
	skin = team = -1;
	if (!object || !clientClass) return;
	const auto table = static_cast<const Tf2FixClientClass *>(clientClass)->Table;
	if (!table) return;
	const auto &fields = SceneFieldsForTable(table);
	const auto bytes = static_cast<const unsigned char *>(object);
	if (fields.Skin >= 0) std::memcpy(&skin, bytes + fields.Skin, sizeof(skin));
	if (fields.Team >= 0) std::memcpy(&team, bytes + fields.Team, sizeof(team));
	if (skin < 0 || skin > 32767) skin = -1;
	if (team != 2 && team != 3) team = -1;
}
bool Mirv_Tf2_SceneEntityVisible(const void *object, const void *clientClass)
{
	if (!object || !clientClass) return true;
	const auto table = static_cast<const Tf2FixClientClass *>(clientClass)->Table;
	if (!table) return true;
	const int offset = SceneFieldsForTable(table).Effects;
	if (offset < 0) return true;
	int effects;
	std::memcpy(&effects, static_cast<const unsigned char *>(object) + offset, sizeof(effects));
	return !(effects & 0x20); // EF_NODRAW applies to loose gear/debris as well as players.
}
bool Mirv_Tf2_SceneDebris(const void *object, const void *clientClass)
{
	if (!object || !clientClass)
		return false;
	const auto table = static_cast<const Tf2FixClientClass *>(clientClass)->Table;
	if (!table)
		return false;
	const int offset = SceneFieldsForTable(table).CollisionGroup;
	if (offset < 0)
		return false;
	int group;
	std::memcpy(&group, static_cast<const unsigned char *>(object) + offset, sizeof(group));
	return group >= 1 && group <= 3; // DEBRIS, DEBRIS_TRIGGER, INTERACTIVE_DEBRIS.
}
bool Mirv_Tf2_SceneMoveParent(const void *object, const void *clientClass, std::uint32_t &parent)
{
	if (!object || !clientClass)
		return false;
	const auto table = static_cast<const Tf2FixClientClass *>(clientClass)->Table;
	if (!table)
		return false;
	const int offset = SceneFieldsForTable(table).MoveParent;
	if (offset < 0)
		return false;
	std::memcpy(&parent, static_cast<const unsigned char *>(object) + offset, sizeof(parent));
	return true;
}
bool Mirv_Tf2_ScenePlayerVisible(const void *object, const void *clientClass)
{
	if (!object || !clientClass)
		return true; // Unknown metadata: retain the normal render checks.
	const auto table = static_cast<const Tf2FixClientClass *>(clientClass)->Table;
	if (!table)
		return true;
	const auto &fields = SceneFieldsForTable(table);
	const auto bytes = static_cast<const unsigned char *>(object);
	if (fields.Life >= 0 && bytes[fields.Life] != 0)
		return false; // LIFE_ALIVE = 0; life state is a byte.
	int value;
	if (fields.Effects >= 0)
	{
		std::memcpy(&value, bytes + fields.Effects, sizeof(value));
		if (value & 0x20)
			return false; // EF_NODRAW
	}
	if (fields.Team >= 0)
	{
		std::memcpy(&value, bytes + fields.Team, sizeof(value));
		if (value <= 1)
			return false; // Unassigned / spectator.
	}
	return true;
}

void MirvFix_InitializeTf2Client(void *client)
{
	g_ScenePlayerFields.clear();
	g_Tf2FixClient = client;
}
bool MirvFix_GetPovDeathcam()
{
	return g_Tf2PovDeathcam;
}
bool MirvFix_SetPovDeathcam(bool enabled)
{
	if (!enabled)
	{
		g_Tf2PovDeathcam = false;
		return true;
	}
	if ((g_SourceSdkVer != SourceSdkVer_TF2 && g_SourceSdkVer != SourceSdkVer_TF2Classified) || !g_Tf2FixClient)
	{
		Tier0_Warning("POV deathcam: the TF2/TF2C VClient017 interface is unavailable.\n");
		return false;
	}
	if (!g_Tf2ObserverProxy)
	{
#ifdef _WIN64
		using ClassesFn = Tf2FixClientClass *(*)(void *);
#else
		using ClassesFn = Tf2FixClientClass *(__thiscall *)(void *);
#endif
		// IBaseClientDLL VClient017::GetAllClasses, from the public TF2 SDK.
		auto classes =
		    reinterpret_cast<ClassesFn>((*static_cast<void ***>(g_Tf2FixClient))[8])(g_Tf2FixClient);
		std::set<Tf2FixClientClass *> seen;
		std::set<Tf2FixRecvTable *> tables;
		Tf2FixRecvProp *property = nullptr;
		for (auto entry = classes; entry && seen.size() < 4096 && seen.insert(entry).second;
		     entry = entry->Next)
			if ((property = Tf2FindObserverMode(entry->Table, tables)))
				break;
		if (!property)
		{
			Tier0_Warning("POV deathcam: DT_BasePlayer.m_iObserverMode was not found in receive tables.\n");
			return false;
		}
		g_Tf2ObserverProxy = property->Proxy;
		LONG error = DetourTransactionBegin();
		if (error == NO_ERROR)
		{
			error = DetourUpdateThread(GetCurrentThread());
			if (error == NO_ERROR)
				error = DetourAttach(reinterpret_cast<PVOID *>(&g_Tf2ObserverProxy),
				                     reinterpret_cast<PVOID>(Tf2FixObserverMode));
			if (error == NO_ERROR)
				error = DetourTransactionCommit();
			else
				DetourTransactionAbort();
		}
		if (error != NO_ERROR)
		{
			g_Tf2ObserverProxy = nullptr;
			Tier0_Warning("POV deathcam: observer proxy hook failed (Detours error %ld).\n",
			              static_cast<long>(error));
			return false;
		}
	}
	if (!g_Tf2PovDeathcam)
		g_Tf2DeathcamBlocked = 0;
	g_Tf2PovDeathcam = true;
	return true;
}
// End TF2 POV deathcam control.

#include "Tf2PovSpectate.inl"

// TF2 manual player repair. Observe original receive values before substituting
// explicitly excluded samples; Source retains ownership of interpolation/bones.
namespace
{
using PlayerRepair = advancedfx::PlayerRepair;
struct RepairProperty
{
	int First = 0, Count = 0;
	bool Life = false;
	int Pose = -1;
	bool PoseArray = false;
};
struct RepairProxySlot
{
	Tf2FixProxy Original = nullptr;
};
RepairProxySlot g_RepairProxySlots[16];
std::map<const Tf2FixRecvProp *, RepairProperty> g_RepairProperties;
PlayerRepair g_PlayerRepair;
Tf2FixRecvTable *g_RepairPlayerTable = nullptr;
bool g_RepairHooks = false, g_RepairCollect = false, g_RepairEnabled = false;
int g_RepairRequestedEntity = -1;
int g_RepairEntity = -1, g_RepairTick = -1, g_RepairLastTick = -1, g_RepairLife = -1;
unsigned g_RepairEpoch = 0;
PlayerRepair::Sample g_RepairRaw;
std::string g_RepairDemo, g_RepairStatus;
unsigned long long g_RepairWrites = 0, g_RepairChanged = 0;
int g_RepairEvaluationTick = -1, g_RepairEvaluationBridge = 0;
uint64_t g_RepairEvaluationRevision = 0;
std::array<double, 5> g_RepairEvaluated{};
unsigned g_RepairEvaluationMask = 0;
// Short, opt-in diagnostic. This observes existing receive/render stages and
// never calls SetupBones or substitutes values of its own.
struct PlayerAngleTrace
{
	struct Row
	{
		int Tick, Frame, Stage, Field;
		double Time, Value;
		bool Repair;
		int Status = 0, Count = 1;
		unsigned long long Event = 0;
		std::array<float, 11> Extra{};
	};
	bool Active = false;
	int Entity = -1, User = 0, First = 0, Last = 0, LastTick = -1;
	const void *Object = nullptr;
	std::array<int, 26> Offsets;
	std::array<const void *, 26> Objects{};
	std::vector<Row> Rows;
	std::vector<std::string> Names;
	std::map<std::string, int> NameIds;
	std::vector<MirvTf2DiagnosticField> Metadata;
	std::vector<int> MetadataIds;
	std::vector<unsigned long long> Valid;
	std::vector<std::array<unsigned long long, 9>> StageValid;
	int BoneGeneration = -1;
	unsigned long long BoneRows = 0, DroppedStart = 0;
	std::map<int, std::vector<int>> BoneFields, BoneMasks;
	std::string Demo, Status = "No angle diagnostic recorded.";
	PlayerAngleTrace()
	{
		Offsets.fill(-1);
	}
} g_PlayerAngleTrace;
struct AngleTraceField
{
	std::string Name;
	MirvTf2DiagnosticField Access;
	int Id = -1;
};
static int AngleTraceNamedField(const std::string &name)
{
	auto &t = g_PlayerAngleTrace;
	auto i = t.NameIds.find(name);
	if (i != t.NameIds.end())
		return i->second;
	if (t.Names.size() >= 8192)
		return -1;
	int id = 32 + int(t.Names.size());
	t.Names.push_back(name);
	t.NameIds.emplace(name, id);
	return id;
}
static void AngleTraceDiscover(Tf2FixRecvTable *table, int offset, std::vector<AngleTraceField> &out,
                               std::set<Tf2FixRecvTable *> &path, int depth = 0)
{
	if (!table || !table->Name || depth > 32 || table->Count < 0 || table->Count > 4096 ||
	    (!table->Props && table->Count) || !path.insert(table).second)
		return;
	auto add = [&](const std::string &name, int off, int kind, int id = -1) {
		if (out.size() >= 512 || off < 0 || off > 65532)
			return;
		AngleTraceField f;
		f.Name = name;
		f.Access.Offset = off;
		f.Access.Kind = kind;
		f.Id = id >= 0 ? id : AngleTraceNamedField(name);
		out.push_back(f);
	};
	for (int i = 0; i < table->Count; ++i)
	{
		auto &p = table->Props[i];
		if (!p.Name || p.Offset < 0 || p.Offset > 65532 - offset)
			continue;
		std::string n = p.Name;
		int at = offset + p.Offset;
		if (n == "m_flPoseParameter" && p.Type == 6 && p.Table && p.Table->Props && p.Table->Count > 0 &&
		    p.Table->Count <= 24)
		{
			for (int k = 0; k < p.Table->Count; ++k)
				if (p.Table->Props[k].Type == 1 && p.Table->Props[k].Offset == k * 4)
					add("pose_" + std::to_string(k), at + k * 4, 0, 2 + k);
		}
		else if (n == "m_flPoseParameter" && p.Type == 5 && p.Elements > 0 && p.Elements <= 24 &&
		         p.Stride == 4 && p.Array && p.Array->Type == 1)
			for (int k = 0; k < p.Elements; ++k)
				add("pose_" + std::to_string(k), at + k * 4, 0, 2 + k);
		else if (n == "m_AnimOverlay" && p.Type == 6 && p.Table && p.Table->Props && p.Table->Count > 1 &&
		         p.Table->Count <= 65)
		{
			// Layout from public dt_utlvector_recv.cpp. Do not sum offsets through
			// a vector proxy: its target is a heap element, not part of the player.
			struct Extra
			{
				void *Functions[4];
				int Stride, Offset, Maximum;
			};
			auto &length = p.Table->Props[0];
			if (!length.Name || std::strcmp(length.Name, "lengthproxy") || !length.Extra)
				continue;
			Extra extra;
			std::memcpy(&extra, length.Extra, sizeof(extra));
			if (extra.Stride < 4 || extra.Stride > 512 || extra.Offset < 0 || extra.Offset > 65504 ||
			    extra.Maximum != p.Table->Count - 1)
				continue;
			for (int k = 1; k < p.Table->Count; ++k)
			{
				auto &element = p.Table->Props[k];
				if (element.Extra != length.Extra || element.Stride != k - 1 || !element.Table ||
				    !element.Table->Props || element.Table->Count < 0 || element.Table->Count > 64)
					continue;
				for (int j = 0; j < element.Table->Count; ++j)
				{
					auto &v = element.Table->Props[j];
					if (!v.Name || v.Offset < 0 || v.Offset > extra.Stride - 4 || out.size() >= 512)
						continue;
					std::string field = v.Name;
					bool integer = field == "m_nSequence" || field == "m_nOrder";
					if (!integer && field != "m_flCycle" && field != "m_flPrevCycle" &&
					    field != "m_flWeight" && field != "m_flPlaybackRate")
						continue;
					if (v.Type != (integer ? 0 : 1))
						continue;
					AngleTraceField f;
					f.Name = "layer_" + std::to_string(k - 1) + "." + field;
					f.Id = AngleTraceNamedField(f.Name);
					f.Access.Offset = v.Offset;
					f.Access.Kind = integer ? 1 : 0;
					f.Access.VectorOffset = offset + extra.Offset;
					f.Access.Element = k - 1;
					f.Access.Stride = extra.Stride;
					f.Access.Maximum = extra.Maximum;
					out.push_back(f);
				}
			}
		}
		else if (p.Type == 6 &&
		         (n == "baseclass" || n == "serveranimdata" || n == "tflocaldata" || n == "tfnonlocaldata" ||
		          n == "localdata" || n == "m_Local" || n == "m_Shared" || n == "overlay_vars"))
			AngleTraceDiscover(p.Table, at, out, path, depth + 1);
		else
		{
			std::string field = std::string(table->Name) + "." + n;
			if ((p.Type == 1 || p.Type == 0) &&
			    (n == "m_flSimulationTime" || n == "m_flAnimTime" || n == "m_flCycle" ||
			     n == "m_flPlaybackRate" || n == "m_flModelScale"))
				add(field, at, 0);
			else if (p.Type == 0 &&
			         (n == "m_nSequence" || n == "m_nSkin" || n == "m_nBody" || n == "m_nHitboxSet" ||
			          n == "m_fFlags" || n == "m_fEffects" || n == "m_iHealth" || n == "m_iTeamNum"))
				add(field, at, 1);
			else if (p.Type == 0 && n == "m_nModelIndex")
				add(field, at, 3);
			else if (p.Type == 0 &&
			         (n == "m_lifeState" || n == "m_bClientSideAnimation" || n == "m_bClientSideFrameReset" ||
			          n == "m_ubInterpolationFrame" || n == "m_nNewSequenceParity" ||
			          n == "m_nResetEventsParity" || n == "m_nMuzzleFlashParity"))
				add(field, at, 2);
			else if ((p.Type == 2 || p.Type == 3) &&
			         (n == "m_vecOrigin" || n == "m_vecVelocity" || n == "m_angRotation"))
				for (int c = 0; c < (p.Type == 3 ? 2 : 3); ++c)
					add(field + "." + std::to_string(c), at + c * 4, 0);
			else if (p.Type == 1 && (n.find("m_vecOrigin[") == 0 || n.find("m_vecVelocity[") == 0))
				add(field, at, 0);
		}
	}
	path.erase(table);
}
static bool AngleTraceTarget(int entity)
{
	auto &t = g_PlayerAngleTrace;
	if (!t.Active || entity != t.Entity || t.Demo != g_RepairDemo)
		return false;
	int user = 0;
	char name[64];
	return Mirv_Tf2_GetPlayerInfo(entity, name, sizeof(name), &user) && user == t.User;
}
static void AngleTraceTick(int tick)
{
	auto &t = g_PlayerAngleTrace;
	// The UI queues a rewind to zero. Do not finish an armed capture on the
	// previous playback tick before that command reaches the engine.
	if (t.LastTick < 0 && MirvCampathPreview_IsSeeking() && tick > t.Last)
		return;
	if (t.LastTick >= 0 && tick < t.LastTick)
	{
		t.Rows.clear();
		t.Object = nullptr;
		t.Offsets.fill(-1);
		t.Objects.fill(nullptr);
		t.Valid.clear();
		t.StageValid.clear();
		t.BoneRows = 0;
		t.BoneGeneration = -1;
		t.BoneFields.clear();
		t.BoneMasks.clear();
		Mirv_Tf2_DiagnosticBoneStop();
		t.DroppedStart = Mirv_Tf2_DiagnosticBoneDropped();
		t.Status = "Angle diagnostic restarted after rewind; waiting for the capture interval.";
	}
	t.LastTick = tick;
	if (tick > t.Last)
	{
		t.Active = false;
		Mirv_Tf2_DiagnosticBoneStop();
		t.Status = "Angle diagnostic complete. Save CSV to inspect the receive and render stages.";
	}
}
static void AngleTraceAppend(int tick, int stage, int field, double value, int status = 0)
{
	auto &t = g_PlayerAngleTrace;
	if (!t.Active || tick < t.First || tick > t.Last)
		return;
	if (t.Rows.size() >= 250000)
	{
		t.Active = false;
		Mirv_Tf2_DiagnosticBoneStop();
		t.Status = "Angle diagnostic stopped at the 250,000-row limit; save CSV.";
		return;
	}
	auto gl = g_Hook_VClient_RenderView.GetGlobals();
	t.Rows.push_back({tick, gl ? gl->framecount_get() : -1, stage, field, gl ? gl->curtime_get() : 0, value,
	                  g_RepairEnabled,
	                  status                 ? status
	                  : std::isfinite(value) ? 0
	                                         : 1});
	if (field >= 0)
	{
		if (t.Valid.size() <= size_t(field))
			t.Valid.resize(field + 1);
		if (t.StageValid.size() <= size_t(field))
			t.StageValid.resize(field + 1);
		if (!t.Rows.back().Status)
		{
			++t.Valid[field];
			if (stage >= 0 && stage < 9)
				++t.StageValid[field][stage];
		}
	}
}
static void AngleTraceReceive(const RepairProperty &spec, const Tf2FixProxyData *raw,
                              const Tf2FixProxyData *forwarded, void *object, void *out, int tick)
{
	auto &t = g_PlayerAngleTrace;
	if (!t.Active || !out)
		return;
	if (spec.Life)
	{
		unsigned char value;
		std::memcpy(&value, out, 1);
		int field = AngleTraceNamedField("received_life_state");
		AngleTraceAppend(tick, 0, field, raw->Value.Int);
		AngleTraceAppend(tick, 1, field, forwarded->Value.Int);
		AngleTraceAppend(tick, 2, field, value);
		return;
	}
	int pose = spec.Pose;
	if (spec.PoseArray)
		pose += raw->Element;
	for (int c = 0; c < spec.Count; ++c)
	{
		int field = pose >= 0 ? 2 + pose : spec.First + c - 3;
		if (pose < 0 && spec.First + c < 3)
			field = AngleTraceNamedField("received_origin_" + std::to_string(spec.First + c));
		if (field < 0 || (pose >= 0 && field >= 26))
			continue;
		float value;
		std::memcpy(&value, static_cast<const char *>(out) + c * sizeof(float), sizeof(value));
		AngleTraceAppend(tick, 0, field, spec.Count == 1 ? raw->Value.Float : raw->Value.Vector[c]);
		AngleTraceAppend(tick, 1, field,
		                 spec.Count == 1 ? forwarded->Value.Float : forwarded->Value.Vector[c]);
		AngleTraceAppend(tick, 2, field, value);
		auto base = reinterpret_cast<uintptr_t>(object), address = reinterpret_cast<uintptr_t>(out);
		if (field < 26 && object && address >= base && address - base <= 65536 - sizeof(float) * spec.Count)
		{
			if (field < 2)
				t.Object = object;
			t.Objects[field] = object;
			t.Offsets[field] = int(address - base) + c * sizeof(float);
		}
	}
}
void RepairFlush()
{
	if (g_RepairCollect && g_RepairTick >= 0 && g_RepairRaw.Mask)
	{
		g_RepairRaw.Epoch = g_RepairEpoch;
		if (!g_PlayerRepair.Observe(g_RepairTick, g_RepairRaw))
		{
			g_RepairCollect = false;
			g_RepairStatus = "Collection stopped: invalid sample or 100,000-sample limit.";
		}
	}
	g_RepairTick = -1;
}
void RepairReceive(unsigned slot, const Tf2FixProxyData *data, void *object, void *out)
{
	auto original = g_RepairProxySlots[slot].Original;
	auto property = data ? g_RepairProperties.find(data->Prop) : g_RepairProperties.end();
	if ((!g_RepairCollect && !g_RepairEnabled && !g_PlayerAngleTrace.Active) ||
	    property == g_RepairProperties.end() || (property->second.Pose >= 0 && !g_PlayerAngleTrace.Active) ||
	    !g_VEngineClient || !g_VEngineClient->IsPlayingDemo() ||
	    (g_SourceSdkVer != SourceSdkVer_TF2 && g_SourceSdkVer != SourceSdkVer_TF2Classified))
	{
		original(data, object, out);
		return;
	}
	int user = 0, tick = -1;
	char name[64];
	bool repairTarget = property->second.Pose < 0 && (g_RepairCollect || g_RepairEnabled) &&
	                    data->ObjectId == g_RepairEntity && g_PlayerRepair.Demo == g_RepairDemo &&
	                    Mirv_Tf2_GetPlayerInfo(g_RepairEntity, name, sizeof(name), &user) &&
	                    user == g_PlayerRepair.UserId;
	bool traceTarget = AngleTraceTarget(data->ObjectId);
	if ((!repairTarget && !traceTarget) || !GetCurrentDemoTick(tick))
	{
		original(data, object, out);
		return;
	}
	const auto spec = property->second;
	if (traceTarget)
		AngleTraceTick(tick);
	auto forward = [&](const Tf2FixProxyData *value) {
		original(value, object, out);
		if (traceTarget)
			AngleTraceReceive(spec, data, value, object, out, tick);
	};
	if (repairTarget && g_RepairCollect && spec.Pose < 0)
	{
		if (tick < g_RepairLastTick)
		{
			g_PlayerRepair.ClearSamples();
			g_RepairRaw = {};
			g_RepairLife = -1;
			g_RepairEpoch = 0;
			g_RepairTick = -1;
			g_RepairStatus = "Collection restarted after a backward seek; replay through both anchors.";
		}
		if (g_RepairTick >= 0 && tick != g_RepairTick)
			RepairFlush();
		g_RepairLastTick = g_RepairTick = tick;
		if (spec.Life)
		{
			if (g_RepairLife >= 0 && g_RepairLife != data->Value.Int)
				++g_RepairEpoch;
			g_RepairLife = data->Value.Int;
		}
		else
			for (int c = 0; c < spec.Count; ++c)
			{
				int channel = spec.First + c;
				g_RepairRaw.Value[channel] = spec.Count == 1 ? data->Value.Float : data->Value.Vector[c];
				g_RepairRaw.Mask |= 1u << channel;
			}
	}
	if (repairTarget && g_RepairEnabled && !spec.Life && spec.Pose < 0)
	{
		if (g_RepairEvaluationTick != tick || g_RepairEvaluationRevision != g_PlayerRepair.Revision() ||
		    g_RepairEvaluationBridge != g_PlayerRepair.MaxBridgeTicks)
		{
			g_RepairEvaluationTick = tick;
			g_RepairEvaluationRevision = g_PlayerRepair.Revision();
			g_RepairEvaluationBridge = g_PlayerRepair.MaxBridgeTicks;
			std::string reason;
			g_RepairEvaluationMask = g_PlayerRepair.Evaluate(tick, g_RepairEvaluated, &reason);
			if (!reason.empty())
				g_RepairStatus = reason;
		}
		unsigned mask = g_RepairEvaluationMask;
		auto replacement = *data;
		bool changed = false, different = false;
		for (int c = 0; c < spec.Count; ++c)
			if (mask & (1u << (spec.First + c)))
			{
				float value = float(g_RepairEvaluated[spec.First + c]);
				float before = spec.Count == 1 ? data->Value.Float : data->Value.Vector[c];
				different |= value != before;
				if (spec.Count == 1)
					replacement.Value.Float = value;
				else
					replacement.Value.Vector[c] = value;
				changed = true;
			}
		if (changed)
		{
			++g_RepairWrites;
			if (different)
				++g_RepairChanged;
			forward(&replacement);
			return;
		}
	}
	forward(data);
}
template <unsigned Slot> void RepairProxy(const Tf2FixProxyData *data, void *object, void *out)
{
	RepairReceive(Slot, data, object, out);
}
Tf2FixProxy g_RepairCallbacks[] = {RepairProxy<0>,  RepairProxy<1>,  RepairProxy<2>,  RepairProxy<3>,
                                   RepairProxy<4>,  RepairProxy<5>,  RepairProxy<6>,  RepairProxy<7>,
                                   RepairProxy<8>,  RepairProxy<9>,  RepairProxy<10>, RepairProxy<11>,
                                   RepairProxy<12>, RepairProxy<13>, RepairProxy<14>, RepairProxy<15>};
void FindRepairProperties(Tf2FixRecvTable *table, std::set<Tf2FixRecvTable *> &seen, int depth = 0)
{
	if (!table || depth >= 64 || !seen.insert(table).second || seen.size() > 4096 || !table->Name ||
	    table->Count < 0 || table->Count > 4096 || (!table->Props && table->Count))
		return;
	std::string name = table->Name;
	bool playerTable = name == "DT_TFPlayer" || name == "DT_TFLocalPlayerExclusive" ||
	                   name == "DT_TFNonLocalPlayerExclusive" || name == "DT_BaseEntity" ||
	                   name == "DT_BasePlayer";
	for (int i = 0; i < table->Count; ++i)
	{
		auto &p = table->Props[i];
		if (p.Type == 6)
			FindRepairProperties(p.Table, seen, depth + 1);
		if (name == "DT_BaseAnimating" && p.Name && !std::strcmp(p.Name, "m_flPoseParameter"))
		{
			if (p.Type == 6 && p.Table && p.Table->Props && p.Table->Count > 0 && p.Table->Count <= 24)
				for (int pose = 0; pose < p.Table->Count; ++pose)
				{
					auto &field = p.Table->Props[pose];
					if (field.Type == 1 && field.Proxy && field.Offset == pose * int(sizeof(float)))
						g_RepairProperties[&field] = {0, 1, false, pose};
				}
			else if (p.Type == 5 && p.Array && p.Array->Type == 1 && p.Array->Proxy && p.Elements > 0 &&
			         p.Elements <= 24 && p.Stride == sizeof(float))
				g_RepairProperties[p.Array] = {0, 1, false, 0, true};
		}
		if (!playerTable || !p.Name || !p.Proxy)
			continue;
		RepairProperty spec;
		if (!std::strcmp(p.Name, "m_lifeState") && p.Type == 0)
			spec.Life = true;
		else if (!std::strcmp(p.Name, "m_vecOrigin") && (p.Type == 2 || p.Type == 3))
			spec.Count = p.Type == 3 ? 2 : 3;
		else if (!std::strcmp(p.Name, "m_vecOrigin[0]") && p.Type == 1)
		{
			spec.First = 0;
			spec.Count = 1;
		}
		else if (!std::strcmp(p.Name, "m_vecOrigin[1]") && p.Type == 1)
		{
			spec.First = 1;
			spec.Count = 1;
		}
		else if (!std::strcmp(p.Name, "m_vecOrigin[2]") && p.Type == 1)
		{
			spec.First = 2;
			spec.Count = 1;
		}
		else if (!std::strcmp(p.Name, "m_angEyeAngles[0]") && p.Type == 1)
		{
			spec.First = 3;
			spec.Count = 1;
		}
		else if (!std::strcmp(p.Name, "m_angEyeAngles[1]") && p.Type == 1)
		{
			spec.First = 4;
			spec.Count = 1;
		}
		else if (!std::strcmp(p.Name, "m_angEyeAngles") && (p.Type == 2 || p.Type == 3))
		{
			spec.First = 3;
			spec.Count = 2;
		}
		else
			continue;
		g_RepairProperties[&p] = spec;
	}
}
bool InstallRepairProxies()
{
	if (g_RepairHooks)
		return true;
	if (!g_Tf2FixClient ||
	    (g_SourceSdkVer != SourceSdkVer_TF2 && g_SourceSdkVer != SourceSdkVer_TF2Classified))
	{
		g_RepairStatus = "Player collection requires the TF2/TF2C VClient017 receive-table interface.";
		return false;
	}
	g_RepairProperties.clear();
	g_RepairPlayerTable = nullptr;
#ifdef _WIN64
	using ClassesFn = Tf2FixClientClass *(*)(void *);
#else
	using ClassesFn = Tf2FixClientClass *(__thiscall *)(void *);
#endif
	auto classes = reinterpret_cast<ClassesFn>((*static_cast<void ***>(g_Tf2FixClient))[8])(g_Tf2FixClient);
	std::set<Tf2FixClientClass *> visited;
	std::set<Tf2FixRecvTable *> tables;
	for (auto c = classes; c && visited.size() < 4096 && visited.insert(c).second; c = c->Next)
		if (c->Table && c->Table->Name && !std::strcmp(c->Table->Name, "DT_TFPlayer"))
		{
			g_RepairPlayerTable = c->Table;
			FindRepairProperties(c->Table, tables);
		}
	unsigned channels = 0;
	bool life = false;
	std::vector<Tf2FixProxy> originals;
	for (const auto &p : g_RepairProperties)
	{
		life |= p.second.Life;
		if (p.second.Pose < 0)
			for (int c = 0; c < p.second.Count; ++c)
				channels |= 1u << (p.second.First + c);
		if (std::find(originals.begin(), originals.end(), p.first->Proxy) == originals.end())
			originals.push_back(p.first->Proxy);
	}
	if (channels != PlayerRepair::All || !life || originals.empty() || originals.size() > 16)
	{
		g_RepairStatus = "Required player receive properties are unavailable: channel mask " +
		                 std::to_string(channels) + "/31, life state " + std::to_string(life) +
		                 ", properties " + std::to_string(g_RepairProperties.size()) + ", proxy functions " +
		                 std::to_string(originals.size()) + ".";
		g_RepairProperties.clear();
		return false;
	}
	for (size_t i = 0; i < originals.size(); ++i)
		g_RepairProxySlots[i].Original = originals[i];
	LONG error = DetourTransactionBegin();
	if (error == NO_ERROR)
	{
		error = DetourUpdateThread(GetCurrentThread());
		for (size_t i = 0; i < originals.size() && error == NO_ERROR; ++i)
			error = DetourAttach(reinterpret_cast<PVOID *>(&g_RepairProxySlots[i].Original),
			                     reinterpret_cast<PVOID>(g_RepairCallbacks[i]));
		if (error == NO_ERROR)
			error = DetourTransactionCommit();
		else
			DetourTransactionAbort();
	}
	if (error != NO_ERROR)
	{
		g_RepairProperties.clear();
		g_RepairStatus = "Could not install player repair receive observers (Detours error " +
		                 std::to_string(error) + ").";
		return false;
	}
	g_RepairHooks = true;
	return true;
}
} // namespace
advancedfx::PlayerRepair &MirvFix_PlayerRepairModel()
{
	return g_PlayerRepair;
}
bool MirvFix_PlayerRepairHasDemo()
{
	return !g_RepairDemo.empty();
}
bool MirvFix_PlayerRepairCollecting()
{
	return g_RepairCollect;
}
bool MirvFix_PlayerRepairEnabled()
{
	return g_RepairEnabled;
}
const char *MirvFix_PlayerRepairStatus()
{
	return g_RepairStatus.c_str();
}
unsigned long long MirvFix_PlayerRepairWrites()
{
	return g_RepairWrites;
}
unsigned long long MirvFix_PlayerRepairChanged()
{
	return g_RepairChanged;
}
namespace
{
struct RepairDemoIdentity
{
	std::string Key, Map;
	int Ticks = 0;
};
RepairDemoIdentity ReadRepairDemoIdentity(const char *name)
{
	if (!name || !*name)
		throw std::runtime_error("Choose the .dem file currently playing.");
	std::filesystem::path file(name);
	if (!file.has_extension())
		file += ".dem";
	if (file.is_relative())
	{
		auto directory = g_VEngineClient ? g_VEngineClient->GetGameDirectory() : nullptr;
		if (!directory || !*directory)
			throw std::runtime_error("The game directory is unavailable; choose an absolute demo filename.");
		file = std::filesystem::path(directory) / file;
	}
	file = std::filesystem::weakly_canonical(file);
	std::ifstream input(file, std::ios::binary);
	unsigned char header[1072];
	if (!input.read(reinterpret_cast<char *>(header), sizeof(header)) || std::memcmp(header, "HL2DEMO\0", 8))
		throw std::runtime_error("Cannot read the selected Source demo header.");
	auto integer = [&](int at) {
		return uint32_t(header[at]) | uint32_t(header[at + 1]) << 8 | uint32_t(header[at + 2]) << 16 |
		       uint32_t(header[at + 3]) << 24;
	};
	if (integer(8) != 3 || integer(1060) > INT_MAX)
		throw std::runtime_error("The selected file is not a supported Source demo.");
	unsigned long long hash = 14695981039346656037ull;
	for (auto byte : header)
	{
		hash ^= byte;
		hash *= 1099511628211ull;
	}
	RepairDemoIdentity result;
	result.Key =
	    file.u8string() + "|" + std::to_string(std::filesystem::file_size(file)) + "|" + std::to_string(hash);
	result.Map.assign(reinterpret_cast<char *>(header + 536), 260);
	auto end = result.Map.find('\0');
	if (end != std::string::npos)
		result.Map.resize(end);
	result.Ticks = int(integer(1060));
	return result;
}
void BindRepairDemoIdentity(const RepairDemoIdentity &file)
{
	RepairFlush();
	g_RepairCollect = false;
	g_RepairEnabled = false;
	g_RepairEntity = -1;
	g_RepairDemo = file.Key;
	if (g_PlayerAngleTrace.Active)
		MirvFix_PlayerAngleTraceEnd();
	g_RepairStatus = "Playing demo file identified. Choose a player and start collection, or enable a "
	                 "matching saved repair.";
}
} // namespace
void MirvFix_PlayerRepairNewDemo(const char *name)
{
	// A backward comparison seek may restart this same demo through playdemo.
	// Keep the requested repair active while the engine rebuilds its history.
	if (name && *name && MirvCampathPreview_IsSeeking())
	{
		try
		{
			if (ReadRepairDemoIdentity(name).Key == g_RepairDemo)
				return;
		}
		catch (const std::exception &)
		{
			// Unknown or different files must disarm repairs below.
		}
	}
	RepairFlush();
	g_RepairCollect = false;
	g_RepairEnabled = false;
	g_RepairDemo.clear();
	g_RepairEntity = -1;
	if (g_PlayerAngleTrace.Active)
		MirvFix_PlayerAngleTraceEnd();
	if (!name || !*name)
		return;
	try
	{
		BindRepairDemoIdentity(ReadRepairDemoIdentity(name));
	}
	catch (const std::exception &e)
	{
		g_RepairStatus = e.what();
	}
}
bool MirvFix_PlayerRepairBindPlayingDemo(const char *name)
{
	if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo())
	{
		g_RepairStatus = "Load the demo before choosing its file for player repair.";
		return false;
	}
	try
	{
		auto file = ReadRepairDemoIdentity(name);
		auto demo = g_VEngineClient->GetDemoInfoEx();
		auto level = g_VEngineClient->GetLevelName();
		if (!demo || !level || !*level)
			throw std::runtime_error(
			    "Wait for the playing demo's map to finish loading before choosing its file.");
		if (!advancedfx::DemoTimeline::SameMap(level, file.Map) ||
		    (file.Ticks > 0 && demo->GetDemoPlaybackTotalTicks() > 0 &&
		     file.Ticks != demo->GetDemoPlaybackTotalTicks()))
			throw std::runtime_error("The selected demo's map or tick count differs from the playing demo. "
			                         "Choose the currently playing file.");
		BindRepairDemoIdentity(file);
		return true;
	}
	catch (const std::exception &e)
	{
		g_RepairStatus = e.what();
		return false;
	}
}
bool MirvFix_PlayerRepairBegin(int entity)
{
	g_RepairRequestedEntity = entity;
	if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo())
	{
		g_RepairStatus = "Start player collection while a TF2 demo is playing.";
		return false;
	}
	if (g_RepairDemo.empty())
	{
		g_RepairStatus =
		    "No demo file bound. Open it through the sequencer, or index the playing file and start again.";
		return false;
	}
	int user = 0;
	char name[64];
	if (!Mirv_Tf2_GetPlayerInfo(entity, name, sizeof(name), &user))
	{
		g_RepairStatus = "Entity " + std::to_string(entity) +
		                 " has no available player information. Choose a player from Repair player.";
		return false;
	}
	if (user <= 0)
	{
		g_RepairStatus = "Player " + std::string(name) + " at entity " + std::to_string(entity) +
		                 " has invalid user ID " + std::to_string(user) +
		                 "; choose a recorded player instead.";
		return false;
	}
	if (!InstallRepairProxies())
		return false;
	g_PlayerRepair.Reset();
	g_PlayerRepair.Demo = g_RepairDemo;
	g_PlayerRepair.UserId = user;
	g_PlayerRepair.Player = name;
	g_RepairEntity = entity;
	g_RepairTick = g_RepairLastTick = -1;
	g_RepairLife = -1;
	g_RepairEpoch = 0;
	g_RepairRaw = {};
	g_RepairWrites = g_RepairChanged = 0;
	g_RepairEnabled = false;
	g_RepairCollect = true;
	g_RepairStatus =
	    "Collecting original network values. Seek backward before the section, then play through its end.";
	return true;
}
void MirvFix_PlayerRepairEnd()
{
	bool wasCollecting = g_RepairCollect;
	RepairFlush();
	bool completed = wasCollecting && g_RepairCollect;
	g_RepairCollect = false;
	// Stop is idempotent. Preserve the actual start/flush failure instead of
	// replacing it with a success message when collection never began.
	if (completed)
	{
		if (g_PlayerRepair.Samples().empty())
			g_RepairStatus = "Collection stopped with zero samples. No matching player receive updates were "
			                 "observed; status shows the target and observer state.";
		else
			g_RepairStatus = "Collection stopped. " + std::to_string(g_PlayerRepair.Samples().size()) +
			                 " original samples retained; mark a range, then rewind to compare.";
	}
	else if (g_RepairStatus.empty())
		g_RepairStatus = "No player collection has been started.";
}
bool MirvFix_PlayerRepairEnable(bool enabled)
{
	g_RepairEnabled = false;
	if (!enabled)
	{
		g_RepairStatus = "Original playback: repairs are OFF. Replay from before the marked interval "
		                 "to rebuild the original movement history.";
		return true;
	}
	if (g_RepairCollect || g_PlayerRepair.Demo != g_RepairDemo || g_PlayerRepair.Samples().empty() ||
	    !g_VEngineClient || !g_VEngineClient->IsPlayingDemo())
	{
		g_RepairStatus = "Stop collection and load the exact demo associated with these samples.";
		return false;
	}
	if (g_PlayerRepair.GetEdits().Ranges.empty())
	{
		g_RepairStatus = "Nothing marked for repair. Select bad samples and add a repair first.";
		return false;
	}
	bool ready = false;
	std::string blocked;
	for (const auto &range : g_PlayerRepair.GetEdits().Ranges)
	{
		std::array<double, 5> value{};
		std::string reason;
		ready |= (g_PlayerRepair.Evaluate(range.First, value, &reason) & range.Mask) != 0;
		if (blocked.empty() && !reason.empty())
			blocked = reason;
	}
	if (!ready)
	{
		g_RepairStatus = "Repair not enabled: every marked range is blocked. " + blocked;
		return false;
	}
	g_RepairEntity = -1;
	for (int entity = 1; entity <= Mirv_Tf2_GetMaxPlayers(); ++entity)
	{
		int user = 0;
		char name[64];
		if (Mirv_Tf2_GetPlayerInfo(entity, name, sizeof(name), &user) && user == g_PlayerRepair.UserId)
		{
			g_RepairEntity = entity;
			break;
		}
	}
	if (g_RepairEntity < 0 || !InstallRepairProxies())
	{
		g_RepairStatus = "The sampled player or required receive hooks are unavailable.";
		return false;
	}
	g_RepairEnabled = true;
	g_RepairWrites = g_RepairChanged = 0;
	g_RepairEvaluationTick = -1;
	g_RepairStatus = "Repair enabled. Replay from before the marked interval. Changed updates count numeric "
	                 "differences, not visual quality.";
	if (!blocked.empty())
		g_RepairStatus += " Some marked channels are blocked: " + blocked;
	return true;
}
void MirvFix_PlayerRepairFrameEnd()
{
	RepairFlush();
	if (!g_VEngineClient || (!g_VEngineClient->IsPlayingDemo() && !MirvCampathPreview_IsSeeking()))
	{
		if (g_RepairCollect || g_RepairEnabled)
			g_RepairStatus = "Repair stopped because demo playback ended or was interrupted. "
			                 "Recorded samples and marks are retained; compare again in the matching demo.";
		g_RepairCollect = false;
		g_RepairEnabled = false;
	}
}
bool MirvFix_PlayerAngleTraceBegin(int entity, int first, int last)
{
	auto &t = g_PlayerAngleTrace;
	if (g_RepairCollect || !g_VEngineClient || !g_VEngineClient->IsPlayingDemo() || g_RepairDemo.empty() ||
	    first < 0 || last < first || last - first > 2000)
	{
		t.Status = "Stop collection, identify the playing demo, and choose a range of at most 2,000 ticks.";
		return false;
	}
	int user = 0;
	char name[64];
	if (!Mirv_Tf2_GetPlayerInfo(entity, name, sizeof(name), &user) || user <= 0 || !InstallRepairProxies())
	{
		t.Status = "Choose a recorded TF2 player; receive observers must be available.";
		return false;
	}
	t = PlayerAngleTrace{};
	t.Entity = entity;
	t.User = user;
	t.First = first;
	t.Last = last;
	t.Demo = g_RepairDemo;
	t.Rows.reserve(250000);
	Mirv_Tf2_DiagnosticBoneStop();
	t.DroppedStart = Mirv_Tf2_DiagnosticBoneDropped();
	AngleTraceNamedField("private_animation_state"); // Explicitly unsupported; no verified public layout.
	std::vector<AngleTraceField> metadata;
	std::set<Tf2FixRecvTable *> path;
	AngleTraceDiscover(g_RepairPlayerTable, 0, metadata, path);
	for (const auto &f : metadata)
	{
		t.Metadata.push_back(f.Access);
		t.MetadataIds.push_back(f.Id);
	}
	MirvFix_PlayerRepairEnable(false);
	t.Active = true;
	int generation = 0;
	bool bones = Mirv_Tf2_DiagnosticBoneConfigure(entity, generation) > 0;
	Mirv_Tf2_DiagnosticBoneStop();
	t.DroppedStart = Mirv_Tf2_DiagnosticBoneDropped();
	int poses = 0, layers = 0;
	for (int id : t.MetadataIds)
		poses += id >= 2 && id < 26;
	for (const auto &field : t.Metadata)
		layers += field.VectorOffset >= 0;
	t.Status = "Recording ORIGINAL playback; repair is OFF. Preflight: " + std::to_string(poses) +
	           " live pose slots; " + std::to_string(layers) + " layer fields; bone observer " +
	           (bones ? "available" : "unavailable") +
	           ". Waiting for the capture interval.";
	return true;
}
void MirvFix_PlayerAngleTraceEnd()
{
	g_PlayerAngleTrace.Active = false;
	Mirv_Tf2_DiagnosticBoneStop();
	g_PlayerAngleTrace.Status = "Angle diagnostic stopped. Recorded rows are retained; save CSV.";
}
bool MirvFix_PlayerAngleTraceActive()
{
	return g_PlayerAngleTrace.Active;
}
const char *MirvFix_PlayerAngleTraceStatus()
{
	auto &t = g_PlayerAngleTrace;
	static std::string result;
	int poses = 0;
	for (int i = 2; i < 26 && i < int(t.StageValid.size()); ++i)
		poses += t.StageValid[i][3] || t.StageValid[i][4] || t.StageValid[i][5] || t.StageValid[i][6];
	result = t.Status;
	if (!t.Rows.empty())
		result += " Coverage: " + std::to_string(poses) + "/24 pose slots; " + std::to_string(t.BoneRows) +
		          " bone-matrix rows.";
	return result.c_str();
}
size_t MirvFix_PlayerAngleTraceRows()
{
	return g_PlayerAngleTrace.Rows.size();
}
static void AngleTraceDrainBones(int tick)
{
	auto &t = g_PlayerAngleTrace;
	MirvTf2DiagnosticBones bones;
	while (Mirv_Tf2_DiagnosticBonePop(bones))
	{
		if (!t.Active)
			continue;
		auto scalar = [&](const char *name, double value) {
			AngleTraceAppend(tick, 7, AngleTraceNamedField(name), value);
			if (!t.Active)
				return;
			t.Rows.back().Event = bones.Call;
			t.Rows.back().Frame = bones.Frame;
			t.Rows.back().Time = bones.ClientTime;
		};
		scalar("setup_bones.success", bones.Success);
		scalar("setup_bones.output_buffer", bones.Output);
		scalar("setup_bones.mask", bones.Mask);
		scalar("setup_bones.sample_time", bones.Time);
		if (!t.Active)
			return;
		if (!t.BoneFields.count(bones.Generation)) continue;
		const auto &fields = t.BoneFields.at(bones.Generation);
		for (int i = 0; i < bones.Count && i < int(fields.size()); ++i)
		{
			bool finite = true;
			for (float v : bones.Matrix[i])
				finite &= std::isfinite(v);
			const auto &masks = t.BoneMasks[bones.Generation];
			bool masked = i < int(masks.size()) && masks[i] >= 0 && !(masks[i] & bones.Mask);
			AngleTraceAppend(tick, 7, fields[i], bones.Matrix[i][0], !finite ? 5 : masked ? 6 : 0);
			if (!t.Active)
				return;
			auto &row = t.Rows.back();
			row.Count = 12;
			row.Frame = bones.Frame;
			row.Event = bones.Call;
			row.Time = bones.ClientTime;
			std::copy(bones.Matrix[i] + 1, bones.Matrix[i] + 12, row.Extra.begin());
			++t.BoneRows;
		}
	}
}
void MirvFix_PlayerAngleTraceFrame(int stage)
{
	auto &t = g_PlayerAngleTrace;
	if (!t.Active)
		return;
	if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo())
	{
		if (!MirvCampathPreview_IsSeeking())
			MirvFix_PlayerAngleTraceEnd();
		return;
	}
	int tick;
	if (!GetCurrentDemoTick(tick))
		return;
	AngleTraceTick(tick);
	if (!t.Active || tick < t.First || tick > t.Last || !AngleTraceTarget(t.Entity) || stage < 0 || stage > 3)
		return;
	int generation = 0;
	int boneCount = Mirv_Tf2_DiagnosticBoneConfigure(t.Entity, generation);
	if (boneCount > 0 && !t.BoneFields.count(generation) && t.BoneFields.size() >= 8)
	{
		MirvFix_PlayerAngleTraceEnd();
		t.Status = "Capture stopped at the eight-model limit; save CSV.";
		return;
	}
	if (boneCount > 0 && t.BoneGeneration != generation && t.BoneFields.size() < 8)
	{
		MirvTf2BoneName_t names[MIRV_TF2_MAX_BONES];
		int count = (std::min)(boneCount, Mirv_Tf2_GetBoneNames(t.Entity, names));
		auto &fields = t.BoneFields[generation];
		t.BoneMasks[generation].assign(count, -1);
		for (int i = 0; i < count; ++i)
		{
			std::string name = "model_" + std::to_string(generation) + ".bone_" + std::to_string(i);
			if (names[i].name[0])
				name += "." + std::string(names[i].name);
			fields.push_back(AngleTraceNamedField(name));
			AngleTraceAppend(tick, 8, AngleTraceNamedField(name + ".parent"), names[i].parent);
		}
		MirvTf2DiagnosticModel model;
		if (Mirv_Tf2_DiagnosticModel(t.Entity, model))
		{
			std::string prefix = "model_" + std::to_string(generation);
			AngleTraceAppend(tick, 8, AngleTraceNamedField(prefix + ".name=" + model.Name), 1);
			for (int i = 0; i < count && i < model.Bones; ++i)
			{
				t.BoneMasks[generation][i] = model.BoneFlags[i];
				AngleTraceAppend(tick, 8,
				                 AngleTraceNamedField(prefix + ".bone_" + std::to_string(i) + ".flags"),
				                 model.BoneFlags[i]);
			}
			for (int i = 0; i < model.Poses; ++i)
			{
				std::string pose = prefix + ".pose_" + std::to_string(i) + "." + model.PoseNames[i];
				AngleTraceAppend(tick, 8, AngleTraceNamedField(pose + ".start"), model.PoseStart[i]);
				AngleTraceAppend(tick, 8, AngleTraceNamedField(pose + ".end"), model.PoseEnd[i]);
				AngleTraceAppend(tick, 8, AngleTraceNamedField(pose + ".loop"), model.PoseLoop[i]);
			}
		}
		t.BoneGeneration = generation;
	}
	AngleTraceDrainBones(tick);
	if (!t.Active)
		return;
	int phase = stage == 3 ? 6 : 3 + stage;
	std::array<float, 26> values;
	values.fill(std::numeric_limits<float>::quiet_NaN());
	float render[3], origin[3];
	std::fill(render, render + 3, std::numeric_limits<float>::quiet_NaN());
	std::fill(origin, origin + 3, std::numeric_limits<float>::quiet_NaN());
	void *live = Mirv_Tf2_DiagnosticEntity(t.Entity);
	auto offsets = t.Offsets;
	for (int i = 0; i < 26; ++i)
		if (t.Objects[i] != live)
			offsets[i] = -1;
	Mirv_Tf2_ReadDiagnosticFields(t.Entity, live, offsets.data(), values.data(), 26, render);
	std::vector<double> metadata(t.Metadata.size(), std::numeric_limits<double>::quiet_NaN());
	std::vector<int> status(t.Metadata.size(), 1);
	Mirv_Tf2_ReadAnimationDiagnostic(t.Entity, live, t.Metadata.data(), int(t.Metadata.size()),
	                                 metadata.data(), status.data(), origin);
	for (size_t i = 0; i < metadata.size(); ++i)
		if (t.MetadataIds[i] >= 2 && t.MetadataIds[i] < 26 && !status[i])
			values[t.MetadataIds[i]] = float(metadata[i]);
	for (int i = 0; i < 26; ++i)
		AngleTraceAppend(tick, phase, i, values[i]);
	for (int i = 0; i < 3; ++i)
		AngleTraceAppend(tick, phase, 26 + i, render[i]);
	float interpolation[3];
	if (Tf2InterpolationValues(interpolation, false))
		for (int i = 0; i < 3; ++i)
			AngleTraceAppend(tick, phase, 29 + i, interpolation[i]);
	for (size_t i = 0; i < metadata.size(); ++i)
		if (t.MetadataIds[i] >= 32)
			AngleTraceAppend(tick, phase, t.MetadataIds[i], metadata[i], status[i]);
	for (int i = 0; i < 3; ++i)
		AngleTraceAppend(tick, phase, AngleTraceNamedField("render_origin_" + std::to_string(i)), origin[i]);
	auto gl = g_Hook_VClient_RenderView.GetGlobals();
	if (gl)
	{
		AngleTraceAppend(tick, phase, AngleTraceNamedField("tick_interval"), gl->interval_per_tick_get());
		AngleTraceAppend(tick, phase, AngleTraceNamedField("absolute_frame_time"),
		                 gl->absoluteframetime_get());
		AngleTraceAppend(tick, phase, AngleTraceNamedField("interpolation_amount"),
		                 gl->interpolation_amount_get());
	}
	if (auto demo = g_VEngineClient->GetDemoInfoEx())
		AngleTraceAppend(tick, phase, AngleTraceNamedField("demo_timescale"),
		                 demo->GetDemoPlaybackTimeScale());
	AngleTraceAppend(tick, phase, AngleTraceNamedField("demo_paused"), g_VEngineClient->IsPaused());
	AngleTraceAppend(tick, phase, AngleTraceNamedField("demo_skipping"), g_VEngineClient->IsSkippingDemo());
	AngleTraceAppend(tick, phase, AngleTraceNamedField("demo_hltv"), g_VEngineClient->IsHLTV());
	AngleTraceAppend(tick, phase, AngleTraceNamedField("bone_hook_available"), boneCount > 0);
	AngleTraceAppend(tick, phase, AngleTraceNamedField("bone_queue_dropped"),
	                 double(Mirv_Tf2_DiagnosticBoneDropped() - t.DroppedStart));
}
bool MirvFix_PlayerAngleTraceSave(const wchar_t *file)
{
	auto &t = g_PlayerAngleTrace;
	if (!file || t.Active || t.Rows.empty())
		return false;
	try
	{
		std::filesystem::path path(file);
		if (std::filesystem::exists(path))
			return false;
		std::ofstream out(path, std::ios::binary);
		out.imbue(std::locale::classic());
		out.precision(9);
		out << "tick,frame,client_time,stage,entity,user,repair_enabled,field,value";
		for (int i = 1; i < 12; ++i)
			out << ",v" << i;
		out << ",status,event\n";
		const char *stages[] = {"receive_raw",         "receive_forwarded", "receive_output",
		                        "net_update_end",      "render_start",      "render_end",
		                        "render_start_before", "bone_output",       "metadata"};
		const char *statuses[] = {
		    "ok", "unavailable", "unobserved", "invalid_layout", "inactive_layer", "nonfinite", "masked_out"};
		auto fieldName = [&](int f) -> std::string {
			if (f < 2)
				return f == 0 ? "eye_pitch" : "eye_yaw";
			if (f < 26)
				return "pose_" + std::to_string(f - 2);
			if (f < 29)
				return f == 26 ? "render_pitch" : f == 27 ? "render_yaw" : "render_roll";
			if (f < 32)
				return f == 29 ? "cl_interpolate" : f == 30 ? "cl_interp" : "cl_interp_ratio";
			return t.Names.at(f - 32);
		};
		auto quoted = [&](const std::string &name) {
			if (name.find_first_of(",\"\r\n") == std::string::npos)
			{
				out << name;
				return;
			}
			out << '"';
			for (char c : name)
			{
				if (c == '"')
					out << '"';
				out << c;
			}
			out << '"';
		};
		for (const auto &r : t.Rows)
		{
			out << r.Tick << ',' << r.Frame << ',' << r.Time << ',' << stages[r.Stage] << ',' << t.Entity
			    << ',' << t.User << ',' << r.Repair << ',';
			quoted(fieldName(r.Field));
			out << ',';
			if (std::isfinite(r.Value))
				out << r.Value;
			for (int i = 1; i < 12; ++i)
			{
				out << ',';
				if (i < r.Count && std::isfinite(r.Extra[i - 1]))
					out << r.Extra[i - 1];
			}
			out << ',' << statuses[r.Status] << ',' << r.Event << '\n';
		}
		// Explicit coverage counts make a missing stage/field visible in this same file.
		for (int i = 0; i < 32 + int(t.Names.size()); ++i)
		{
			unsigned long long n = i < int(t.Valid.size()) ? t.Valid[i] : 0;
			out << "-1,-1,0,coverage," << t.Entity << ',' << t.User << ",0,";
			quoted(fieldName(i));
			out << ',' << n;
			for (int j = 1; j < 12; ++j)
				out << ',';
			out << ',' << (n ? "ok" : "unobserved") << ",0\n";
			bool live =
			    i < 32 || std::find(t.MetadataIds.begin(), t.MetadataIds.end(), i) != t.MetadataIds.end();
			for (int stage = 0; stage < 9; ++stage)
			{
				unsigned long long count = i < int(t.StageValid.size()) ? t.StageValid[i][stage] : 0;
				if (!count && !(live && stage >= 3 && stage <= 6))
					continue;
				out << "-1,-1,0,coverage." << stages[stage] << ',' << t.Entity << ',' << t.User << ",0,";
				quoted(fieldName(i));
				out << ',' << count;
				for (int j = 1; j < 12; ++j)
					out << ',';
				out << ',' << (count ? "ok" : "unobserved") << ",0\n";
			}
		}
		auto summary = [&](const std::string &name, unsigned long long value) {
			out << "-1,-1,0,summary," << t.Entity << ',' << t.User << ",0,";
			quoted(name);
			out << ',' << value;
			for (int j = 1; j < 12; ++j)
				out << ',';
			out << ",ok,0\n";
		};
		summary("capture_first_tick", t.First);
		summary("capture_last_tick", t.Last);
		unsigned layerFields = 0;
		for (const auto &field : t.Metadata) layerFields += field.VectorOffset >= 0;
		summary("layer_fields_resolved", layerFields);
		summary("bone_matrix_rows", t.BoneRows);
		summary("bone_queue_dropped_total", Mirv_Tf2_DiagnosticBoneDropped() - t.DroppedStart);
		summary("capture_status=" + t.Status, 1);
		out.close();
		return !out.fail();
	}
	catch (const std::exception &)
	{
		return false;
	}
}
// End TF2 manual player repair.


namespace {
using Tf2ComputePropOpacity = void (__thiscall *)(void *, const float *, float);
Tf2ComputePropOpacity g_Tf2ComputePropOpacity = nullptr;
std::atomic<bool> g_Tf2NoPropFade{false};
std::atomic<unsigned> g_Tf2NoPropFadeViews{0};

void __fastcall Tf2DemoComputePropOpacity(void *manager,
#ifndef _WIN64
                                         void *,
#endif
                                         const float *origin, float factor)
{
	if (g_Tf2NoPropFade.load() && g_VEngineClient && g_VEngineClient->IsPlayingDemo())
	{
		// Source uses this sentinel for overview views to disable native prop fading.
		factor = -1.0f;
		++g_Tf2NoPropFadeViews;
	}
	g_Tf2ComputePropOpacity(manager, origin, factor);
}

void *StaticPropOpacityManager()
{
	return g_AppSystemFactory ? g_AppSystemFactory("StaticPropMgrClient004", nullptr) : nullptr;
}

bool Tf2InstallPropOpacityHook()
{
	if (g_Tf2ComputePropOpacity)
		return true;
	auto manager = StaticPropOpacityManager();
	if (!manager)
		return false;
	// IStaticPropMgr has five methods. ComputePropOpacity is the first client extension.
	g_Tf2ComputePropOpacity = reinterpret_cast<Tf2ComputePropOpacity>((*static_cast<void ***>(manager))[5]);
	if (!g_Tf2ComputePropOpacity)
		return false;
	LONG error = DetourTransactionBegin();
	if (error == NO_ERROR)
	{
		error = DetourUpdateThread(GetCurrentThread());
		if (error == NO_ERROR)
			error = DetourAttach(reinterpret_cast<PVOID *>(&g_Tf2ComputePropOpacity),
			                     reinterpret_cast<PVOID>(Tf2DemoComputePropOpacity));
		if (error == NO_ERROR)
			error = DetourTransactionCommit();
		else
			DetourTransactionAbort();
	}
	if (error != NO_ERROR)
		g_Tf2ComputePropOpacity = nullptr;
	return error == NO_ERROR;
}
} // namespace

bool MirvFix_StaticPropFadeSupported()
{
	return g_Tf2ComputePropOpacity || StaticPropOpacityManager();
}

bool MirvFix_GetNoStaticPropFade()
{
	return g_Tf2NoPropFade.load();
}

bool MirvFix_SetNoStaticPropFade(bool enabled)
{
	if (enabled && !Tf2InstallPropOpacityHook())
		return false;
	g_Tf2NoPropFade.store(enabled);
	return true;
}

CON_COMMAND(mirv_fix, "Various fixes")
{
	int argc = args->ArgC();

	if (2 <= argc)
	{
		char const * cmd1 = args->ArgV(1);
		if (!_stricmp(cmd1, "noStaticPropFade"))
		{
			if (!MirvFix_StaticPropFadeSupported())
			{
				Tier0_Warning("Static prop fade override requires StaticPropMgrClient004.\n");
				return;
			}
			if (argc == 3 && (!std::strcmp(args->ArgV(2), "1") || !std::strcmp(args->ArgV(2), "0")))
			{
				const bool enabled = args->ArgV(2)[0] == '1';
				if (!MirvFix_SetNoStaticPropFade(enabled))
				{
					Tier0_Warning("StaticPropMgrClient004 opacity hook unavailable.\n");
					return;
				}
				AfxHookSource::CameraOverlay::RememberDemoFixPreference(
				    AfxHookSource::CameraOverlay::DemoFixPreference::NoStaticPropFade, enabled);
			}
			else if (argc != 2 && !(argc == 3 && !_stricmp(args->ArgV(2), "status")))
			{
				Tier0_Msg("Usage: mirv_fix noStaticPropFade 0|1|status\n");
				return;
			}
			Tier0_Msg("Static prop fade override: %s; demo views overridden: %u.\n",
			          g_Tf2NoPropFade.load() ? "enabled" : "disabled", g_Tf2NoPropFadeViews.load());
			return;
		}
		// TF2 recorder sound command.
		if (!_stricmp(cmd1, "recorderSounds"))
		{
			if (argc == 3 && (!std::strcmp(args->ArgV(2), "0") || !std::strcmp(args->ArgV(2), "1")))
			{
				if (!MirvFix_SetRecorderSoundMute(!std::strcmp(args->ArgV(2), "0")))
					Tier0_Warning("Recorder sound mute could not be enabled.\n");
				else
					AfxHookSource::CameraOverlay::RememberDemoFixPreference(
					    AfxHookSource::CameraOverlay::DemoFixPreference::RecorderMute,
					    !std::strcmp(args->ArgV(2), "0"));
			}
			else if (argc != 2 && !(argc == 3 && !_stricmp(args->ArgV(2), "status")))
				Tier0_Warning("Usage: mirv_fix recorderSounds 0|1|status (0 mutes, 1 restores)\n");
			Tier0_Msg("Recorder sounds: %s; active muted sounds %zu; blocked starts %llu. %s\n",
				MirvFix_GetRecorderSoundMute() ? "muted" : "normal", g_Tf2MutedSounds.size(),
				static_cast<unsigned long long>(g_Tf2RecorderSoundsBlocked.load()),
				MirvFix_RecorderSoundStatus());
			Tier0_Msg("POV demos only. New recorder sounds are blocked before playback; existing sounds are muted/restored by GUID.\n");
			return;
		}
		// End TF2 recorder sound command.
		// TF2 POV deathcam command.
		if (!_stricmp(cmd1, "povDeathcam"))
		{
			if (argc == 3 && (!std::strcmp(args->ArgV(2), "0") || !std::strcmp(args->ArgV(2), "1")))
			{
				if (!MirvFix_SetPovDeathcam(!std::strcmp(args->ArgV(2), "1")))
					Tier0_Warning("POV deathcam fix unavailable: requires TF2/TF2C VClient017 observer receive tables and a successful proxy hook.\n");
				else
					AfxHookSource::CameraOverlay::RememberDemoFixPreference(
					    AfxHookSource::CameraOverlay::DemoFixPreference::Deathcam,
					    !std::strcmp(args->ArgV(2), "1"));
			}
			else if (argc != 2 && !(argc == 3 && !_stricmp(args->ArgV(2), "status")))
				Tier0_Warning("Usage: mirv_fix povDeathcam 0|1|status\n");
			Tier0_Msg("POV deathcam suppression: %s; proxy %s; blocked updates %u.\n",
				g_Tf2PovDeathcam ? "enabled" : "disabled", g_Tf2ObserverProxy ? "installed" : "not installed", g_Tf2DeathcamBlocked);
			Tier0_Msg("Enable before death. Local TF2/TF2C POV death/freeze modes use roaming instead, allowing HLAE camera control "
				"without freeze-frame/mixer entry. Live play and STV pass through. If already frozen, seek before death after enabling.\n");
			return;
		}
		// End TF2 POV deathcam command.

		// TF2 player repair command.
		if (!_stricmp(cmd1, "playerRepair"))
		{
			const char *op = argc > 2 ? args->ArgV(2) : "status";
			auto integer = [&](int index, int &out) {
				if (index >= argc)
					return false;
				char *end = nullptr;
				errno = 0;
				long value = std::strtol(args->ArgV(index), &end, 10);
				if (errno || end == args->ArgV(index) || *end || value < 0 || value > INT_MAX)
					return false;
				out = int(value);
				return true;
			};
			auto &model = MirvFix_PlayerRepairModel();
			int tick = 0, last = 0;
			if (!_stricmp(op, "diagnostic"))
			{
				int entity = 0;
				if (argc == 7 && !_stricmp(args->ArgV(3), "begin") && integer(4, entity) &&
				    integer(5, tick) && integer(6, last))
					MirvFix_PlayerAngleTraceBegin(entity, tick, last);
				else if (argc == 4 && !_stricmp(args->ArgV(3), "end"))
					MirvFix_PlayerAngleTraceEnd();
				else if (argc == 5 && !_stricmp(args->ArgV(3), "save"))
				{
					std::wstring file;
					bool ok = UTF8StringToWideString(args->ArgV(4), file) &&
					          MirvFix_PlayerAngleTraceSave(file.c_str());
					Tier0_Msg("Angle diagnostic CSV: %s. Use a new writable filename after capture stops.\n",
					          ok ? "OK" : "ERROR");
				}
				else if (!(argc == 3 || (argc == 4 && !_stricmp(args->ArgV(3), "status"))))
					Tier0_Msg("mirv_fix playerRepair diagnostic begin <entity> <first tick> <last tick> | end | save <file.csv> | status\n");
				Tier0_Msg("Angle diagnostic: %s; %zu rows. %s\n",
				          MirvFix_PlayerAngleTraceActive() ? "recording" : "stopped",
				          MirvFix_PlayerAngleTraceRows(), MirvFix_PlayerAngleTraceStatus());
				return;
			}
			if (!_stricmp(op, "demo") && argc == 4)
				MirvFix_PlayerRepairBindPlayingDemo(args->ArgV(3));
			else if (!_stricmp(op, "begin") && argc == 4 && integer(3, tick))
				MirvFix_PlayerRepairBegin(tick);
			else if (!_stricmp(op, "end") && argc == 3)
				MirvFix_PlayerRepairEnd();
			else if (!_stricmp(op, "enabled") && argc == 4 &&
			         (!std::strcmp(args->ArgV(3), "0") || !std::strcmp(args->ArgV(3), "1")))
				MirvFix_PlayerRepairEnable(args->ArgV(3)[0] == '1');
			else if (!_stricmp(op, "exclude") && argc == 7 && integer(3, tick) && integer(4, last))
			{
				advancedfx::PlayerRepair::Range range;
				range.First = tick;
				range.Last = last;
				const char *channel = args->ArgV(5), *mode = args->ArgV(6);
				range.Mask = !_stricmp(channel, "position") ? 7
				             : !_stricmp(channel, "angles") ? 24
				             : !_stricmp(channel, "all")    ? 31
				                                            : 0;
				range.Smooth = !_stricmp(mode, "smooth");
				if (MirvFix_PlayerRepairCollecting() || (!range.Smooth && _stricmp(mode, "linear")) ||
				    !model.Exclude(range))
					Tier0_Warning("Player repair exclusion rejected.\n");
			}
			else if (!_stricmp(op, "cut") && argc == 4 && integer(3, tick))
				model.ToggleCut(tick);
			else if (!_stricmp(op, "undo") && argc == 3)
				model.Undo(false);
			else if (!_stricmp(op, "redo") && argc == 3)
				model.Undo(true);
			else if ((!_stricmp(op, "save") || !_stricmp(op, "load")) && argc == 4)
			{
				std::wstring file;
				bool load = !_stricmp(op, "load");
				if (load)
				{
					MirvFix_PlayerRepairEnable(false);
					MirvFix_PlayerRepairEnd();
				}
				bool ok = UTF8StringToWideString(args->ArgV(3), file) &&
				          (load ? model.Load(file.c_str()) : model.Save(file.c_str()));
				Tier0_Msg("Player repair file: %s.\n", ok ? "OK" : "ERROR");
			}
			else if (_stricmp(op, "status"))
			{
				Tier0_Msg(
				    "mirv_fix playerRepair demo <file.dem> | begin <entity> | end | enabled 0|1 | status\n"
				    "mirv_fix playerRepair exclude <first tick> <last tick> position|angles|all linear|smooth\n"
				    "mirv_fix playerRepair cut <tick> | undo | redo | save|load <file.xml>\n"
				    "mirv_fix playerRepair diagnostic - Capture original angles at receive/render stages.\n");
				return;
			}
			Tier0_Msg(
			    "Player repair: collect %d, apply %d; user %d; samples %zu, exclusions %zu, writes %llu, "
			    "changed updates %llu.\n%s\n",
			    MirvFix_PlayerRepairCollecting(), MirvFix_PlayerRepairEnabled(), model.UserId,
			    model.Samples().size(), model.GetEdits().Ranges.size(), MirvFix_PlayerRepairWrites(),
			    MirvFix_PlayerRepairChanged(), MirvFix_PlayerRepairStatus());
			Tier0_Msg("Player repair setup: bound demo %d; TF2 client %d; hooks %d; properties %zu; requested "
			          "entity %d; active entity %d.\n",
			          !g_RepairDemo.empty(), g_Tf2FixClient != nullptr, g_RepairHooks, g_RepairProperties.size(),
			          g_RepairRequestedEntity, g_RepairEntity);
			return;
		}
		// End TF2 player repair command.
		// TF2 interpolation command.
		if (!_stricmp(cmd1, "playerInterpolation"))
		{
			if (argc == 3 && !_stricmp(args->ArgV(2), "status"))
			{
				MirvFix_PrintPlayerInterpolationStatus();
				return;
			}
			if (argc == 3 && !_stricmp(args->ArgV(2), "default"))
			{
				if (!MirvFix_SetPlayerInterpolation(-1))
					Tier0_Warning("Could not restore interpolation settings.\n");
				else
					AfxHookSource::CameraOverlay::RememberDemoFixPreference(
					    AfxHookSource::CameraOverlay::DemoFixPreference::PlayerInterpolation, -1);
				MirvFix_PrintPlayerInterpolationStatus();
				return;
			}
			if (argc == 3)
			{
				char *end = nullptr;
				double seconds = std::strtod(args->ArgV(2), &end);
				if (end == args->ArgV(2) || *end || !MirvFix_SetPlayerInterpolation(seconds))
					Tier0_Warning("Interpolation edit rejected. Requires a TF2 demo, writable interpolation "
					              "cvars and 0.001..1 seconds. Existing settings retained.\n");
				else
					AfxHookSource::CameraOverlay::RememberDemoFixPreference(
					    AfxHookSource::CameraOverlay::DemoFixPreference::PlayerInterpolation, seconds);
				MirvFix_PrintPlayerInterpolationStatus();
				return;
			}
			Tier0_Msg("mirv_fix playerInterpolation <0.001..1 seconds>|default|status\nUses TF2 interpolation for "
					  "uneven player movement; 0.1 seconds is a starting point. Adds presentation delay; "
					  "cannot reconstruct missing snapshots.\nCurrent: %s, requested cl_interp %.3f seconds. "
					  "Automatically restores settings when the demo ends.\n",
					  MirvFix_GetPlayerInterpolation() < 0 ? "default" : "enabled",
					  MirvFix_GetPlayerInterpolation() < 0 ? 0 : MirvFix_GetPlayerInterpolation());
			return;
		}

		// End TF2 interpolation command.

#ifndef _WIN64
		if (!_stricmp("physicsMaxFps", cmd1))
		{
			if (!Hook_csgo_vphsyics_frametime_lowerlimit())
			{
				Tier0_Warning("Error: Required hooks not installed.\n");
				return;
			}

			if (3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				csgo_vphysics_SetMaxFps(atof(cmd2));
				return;
			}

			Tier0_Msg(
				"mirv_fix physicsMaxFps <floatFPSval> - Set the FPS limit for physics.\n"
				"Current value: %f\n",
				csgo_vphysics_GetMaxFps()
			);
			return;
		}
		else
			if (!_stricmp("blockObserverTarget", cmd1))
		{
			if (!Hook_csgo_C_BasePlayer_RecvProxy_ObserverTarget())
			{
				Tier0_Warning("Error: Required hooks not installed.\n");
				return;
			}

			if (3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				g_csgo_Block_C_BasePlayer_RecvProxy_ObserverTarget = 0 != atoi(cmd2);
				return;
			}

			Tier0_Msg(
				"mirv_fix blockObserverTarget 0|1 - Fixes unwanted player switching e.g. upon bomb plant (blocks C_BasePlayer::RecvProxy_ObserverTarget).\n"
				"Current value: %i\n",
				g_csgo_Block_C_BasePlayer_RecvProxy_ObserverTarget ? 1 : 0
			);
			return;
		}
		else
		if (!_stricmp("oldDuckFix", cmd1))
		{
			if (!Hook_csgo_CCSGameMovement_DuckFix())
			{
				Tier0_Warning("Error: Required hooks not installed.\n");
				return;
			}

			if (3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				g_Enable_csgo_CCSGameMovement_DuckFix = 0 != atoi(cmd2);
				return;
			}

			Tier0_Msg(
				"mirv_fix oldDuckFix 0|1 - Can fix player stuck in duck for old demos.\n"
				"Current value: %i\n",
				g_Enable_csgo_CCSGameMovement_DuckFix ? 1 : 0
			);
			return;
		}
		else
		if (!_stricmp("playerAnimState", cmd1))
		{
			if (!Hook_csgo_PlayerAnimStateFix())
			{
				Tier0_Warning("Error: Required hooks not installed.\n");
				return;
			}

			if (3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				Enable_csgo_PlayerAnimStateFix_set(atoi(cmd2));

				if(args->ArgC() >= 4)
					g_csgo_mystique_annimation_factor = (float)atof(args->ArgV(3));

				return;
			}

			Tier0_Msg(
				"mirv_fix playerAnimState 0|1|2|3- Fixes twitching of player arms, see https://github.com/advancedfx/advancedfx/wiki/Source%%3ASmoother-Demos , 0 - disabled, 1 - enabled, 2/3 - debug.\n"
				"Current value: %i\n",
				Enable_csgo_PlayerAnimStateFix_get()
			);
			return;
		}
		/*
		else if (0 == _stricmp("demoIndexTicks", cmd1))
		{
			if (!Hook_csgo_DemoFile())
			{
				Tier0_Warning("Error: Required hooks not installed.\n");
				return;
			}

			if (3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				g_bFixCDemoFileTicks = atoi(cmd2);
				return;
			}

			Tier0_Msg(
				"mirv_fix demoIndexTicks <iValue> - Set to 1 or greater to enable indexing (sane values are 1920 ticks or greater), set 0 or less to disable.\n"
				"Current value: %i\n",
				g_bFixCDemoFileTicks
			);
			return;
		}
		*/
		else if (0 == _stricmp("selectedPlayerGlow", cmd1) && 3 == argc)
		{
			if (!AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS))
			{
				Tier0_Warning("Error: Required hooks not installed.\n");
				return;
			}

			MdtMemBlockInfos mdtInfos;

			MdtMemAccessBegin((LPVOID)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS), 7 * sizeof(unsigned char), &mdtInfos);

			int iArg2 = atoi(args->ArgV(2));

			if (2 == iArg2)
			{
				// Always glow selected.
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 0) = 0x90;
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 1) = 0x90;
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 5) = 0x90;
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 6) = 0x90;
			}
			else if (0 != iArg2)
			{
				// Normal mode.
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 0) = 0x75;
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 1) = 0x05;
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 5) = 0x74;
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 6) = 0x16;
			}
			else
			{
				// Never glow slected.
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 0) = 0x90;
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 1) = 0x90;
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 5) = 0xEB;
				*((unsigned char*)AFXADDR_GET(csgo_GlowCurrentPlayer_JMPS) + 6) = 0x16;
			}

			MdtMemAccessEnd(&mdtInfos);

			return;
		}
		else if (0 == _stricmp("forcePostDataUpdateChanged", cmd1))
		{
			if (3 <= argc)
			{
				g_iForcePostDataUpdateChanged = atoi(args->ArgV(2));
				return;
			}

			Tier0_Msg(
				"mirv_fix forcePostDataUpdateChanged -1|<iEntityIndex>\n"
				"Current value: %i\n"
				, g_iForcePostDataUpdateChanged);

			return;
		}
		else if (0 == _stricmp("forceDoAnimationEvents", cmd1))
		{
			if (3 <= argc)
			{
				if (AFXADDR_GET(csgo_client_C_TEPlayerAnimEvent_PostDataUpdate_NewModelAnims_JNZ)) {

					bool bEnable = 0 != atoi(args->ArgV(2));

					MdtMemBlockInfos mdtInfos;

					MdtMemAccessBegin((LPVOID)AFXADDR_GET(csgo_client_C_TEPlayerAnimEvent_PostDataUpdate_NewModelAnims_JNZ), 2 * sizeof(unsigned char), &mdtInfos);

					if (bEnable)
					{
						*((unsigned char*)AFXADDR_GET(csgo_client_C_TEPlayerAnimEvent_PostDataUpdate_NewModelAnims_JNZ) + 0) = 0x90;
						*((unsigned char*)AFXADDR_GET(csgo_client_C_TEPlayerAnimEvent_PostDataUpdate_NewModelAnims_JNZ) + 1) = 0x90;
					}
					else
					{
						*((unsigned char*)AFXADDR_GET(csgo_client_C_TEPlayerAnimEvent_PostDataUpdate_NewModelAnims_JNZ) + 0) = 0x75;
						*((unsigned char*)AFXADDR_GET(csgo_client_C_TEPlayerAnimEvent_PostDataUpdate_NewModelAnims_JNZ) + 1) = 0x14;
					}

					MdtMemAccessEnd(&mdtInfos);

					return;
				}
				else {
					Tier0_Warning("Error: Required hooks not installed.\n");
					return;
				}
			}
		}
		else if (0 == _stricmp("suppressFileCRCCheck", cmd1))
		{
			if(!Install_csgo_engine_Do_CCLCMsg_FileCRCCheck()) {
				Tier0_Warning("Error: Missing hooks.\n");
			} else if(argc < 3) {
				Tier0_Msg("mirv_fix suppressFileCRCCheck 0|1\nCurrent Value: %i\n", g_b_Suppress_csgo_engine_Do_CCLCMsg_FileCRCCheck?1:0);
			} else {
				g_b_Suppress_csgo_engine_Do_CCLCMsg_FileCRCCheck = 0 != atoi(args->ArgV(2));
			}

			return;
		}
		else
#endif //#ifndef _WIN64		
		if (!_stricmp("panoramaTiming", cmd1))
		{
			if (3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);
				if(0 == _stricmp("factor", cmd2) && 4 <= argc) {
					float value = (float)atof(args->ArgV(3));
					if(0 < value)
						g_panorama_fps = -value;
					else
						Tier0_Warning("Error: <fFactor> must be greater than 0.\n");
					return;
				}
				else if(0 == _stricmp("framerate", cmd2) && 4 <= argc) {
					float value = (float)atof(args->ArgV(3));
					if(0 < value)
						g_panorama_fps = value;
					else
						Tier0_Warning("Error: <fFrameRateOrFps> must be greater than 0.\n");
					return;
				}
				else if(0 == _stricmp("disable", cmd2)) {
					g_panorama_fps = 0;
					return;
				}
				else if(0 == _stricmp("1", cmd2)) {
					g_panorama_fps = -1;
					return;
				}
				else if(0 == _stricmp("0", cmd2)) {
					g_panorama_fps = 0;
					return;
				}
			}

			Tier0_Msg(
				"mirv_fix panoramaTiming 0 - Shortcut for mirv_fix panoramaTiming disable.\n"
				"mirv_fix panoramaTiming 1 - Shortcut for mirv_fix panoramaTiming factor 1.\n"
				"mirv_fix panoramaTiming factor <fFactor> - Use realtime multiplied with <fFactor>.\n"
				"mirv_fix panoramaTiming framerate <fFrameRateOrFps> - Fix Panorama UI timing (default: 1).\n"
				"mirv_fix panoramaTiming disable - Restore original broken behavior.\n"
				"Default: factor 1\n"
				"Current value: "
			);
			if(0 == g_panorama_fps)
				Tier0_Msg("disable");
			else if(g_panorama_fps < 0) {
				Tier0_Msg("factor %f", -g_panorama_fps);
			}
			else {
				Tier0_Msg("framerate %f", g_panorama_fps);
			}
			Tier0_Msg("\n");
			return;
		}
		else if (0 == _stricmp("suppressHostError", cmd1) && 3 <= argc)
		{
			if (!AFXADDR_GET(engine_HostError))
			{
				Tier0_Warning("Error: Required hooks not installed.\n");
				return;
			}
			
			bool isOn = 0 != atoi(args->ArgV(2));
			bool wasOn = nullptr != g_Org_HostError;

			if(wasOn != isOn) {
				if(isOn) {
					g_Org_HostError = (Host_Error_t)AFXADDR_GET(engine_HostError);
					DetourTransactionBegin();
					DetourUpdateThread(GetCurrentThread());
					DetourAttach(&(PVOID&)g_Org_HostError, New_HostError);
					if(NO_ERROR != DetourTransactionCommit()) {
						advancedfx::Warning("DetourAttach failed\n");
						g_Org_HostError = nullptr;
					}
				} else if(g_Org_HostError) {
					DetourTransactionBegin();
					DetourUpdateThread(GetCurrentThread());
					DetourDetach(&(PVOID&)g_Org_HostError, New_HostError);
					if(NO_ERROR != DetourTransactionCommit()) {
						advancedfx::Warning("DetourDetach failed\n");
					}
					g_Org_HostError = nullptr;
				}
			}

			return;
		}
	}

#ifndef _WIN64
	Tier0_Msg(		
		"mirv_fix physicsMaxFps [...] - Can raise the FPS limit for physics (e.g. rag dolls, so they don't freeze upon high host_framerate).\n"
		"mirv_fix blockObserverTarget [...] - Fixes unwanted player switching, e.g. upon bomb plant (blocks C_BasePlayer::RecvProxy_ObserverTarget).\n"
		"mirv_fix oldDuckFix [...] - Can fix player stuck in duck for old demos.\n"
		"mirv_fix playerAnimState [...] - Fixes twitching of player arms/legs, see https://github.com/advancedfx/advancedfx/wiki/Source%3ASmoother-Demos\n"
		//"mirv_fix demoIndexTicks [...] - Tries to make backward skipping faster in demos.\n"
		"mirv_fix selectedPlayerGlow 0|1|2 - 1: Game default, 2: Always glow, 0 : never glow.\n"
		"mirv_fix forcePostDataUpdateChanged [...].\n"
		"mirv_fix forceDoAnimationEvents 0|1 - Only useful in combination with replacing old models with new ones for forcing animation events to be played, defaut is 0 (off).\n"
		"mirv_fix suppressFileCRCCheck 0|1 - This is only useful with HLAE special builds and it's on by default.\n"
	);
#endif // #ifndef _WIN64
	Tier0_Msg("mirv_fix playerRepair [...] - Manual TF2 player sample reconstruction.\n"
        "mirv_fix noStaticPropFade [...] - Disable static prop fading during demo playback (StaticPropMgrClient004).\n"
        "mirv_fix playerInterpolation [...] - TF2 demo player movement interpolation.\n"
			  "mirv_fix recorderSounds [...] - Mute/restore recorder sounds in TF2 POV demos.\n"
			  "mirv_fix povDeathcam [...] - Suppress recorder death/freeze camera in TF2 POV demos.\n"
			  "mirv_fix panoramaTiming [...]\n");
	if(AFXADDR_GET(engine_HostError)) Tier0_Msg(
		"mirv_fix suppressHostError 0|1"
	);
}


#ifndef _WIN64

extern SOURCESDK::CSGO::vgui::IPanel * g_pVGuiPanel_csgo;
extern SOURCESDK::CSGO::vgui::ISurface *g_pVGuiSurface_csgo;

bool MirvFindVPanel(SOURCESDK::CSGO::vgui::VPANEL panel, char const * panelName, SOURCESDK::CSGO::vgui::VPANEL * outPanel)
{
	if (!outPanel)
		return false;

	if (!strcmp(panelName, g_pVGuiPanel_csgo->GetName(panel)))
	{
		*outPanel = panel;
		return true;
	}			

	for (int i = 0; i < g_pVGuiPanel_csgo->GetChildCount(panel); ++i)
	{
		if (MirvFindVPanel(g_pVGuiPanel_csgo->GetChild(panel, i), panelName, outPanel))
			return true;
	}

	return false;
}

bool MirvVPanelSetVisible(char const * panelName, bool visible)
{
	SOURCESDK::CSGO::vgui::VPANEL panel;

	if (MirvFindVPanel(g_pVGuiSurface_csgo->GetEmbeddedPanel(), panelName, &panel))
	{
		g_pVGuiPanel_csgo->SetVisible(panel, visible);
		return true;
	}

	return false;
}

void MirvVPanelOnCommand(SOURCESDK::CSGO::vgui::Panel * panel, char const * command)
{
	void ** vtable = *(void***)panel;

	void * onCommand = (void *)vtable[96];

	__asm push command
	__asm mov ecx, panel
	__asm call onCommand
}

void MirvDoVPanelOnCommand(char const * panelName, char const * destinationModule, char const * panelCommand)
{
	if (!(g_pVGuiSurface_csgo && g_pVGuiPanel_csgo))
	{
		Tier0_Warning("Error: Missing dependencies.\n");
		return;
	}

	SOURCESDK::CSGO::vgui::VPANEL vpanel;

	if (MirvFindVPanel(g_pVGuiSurface_csgo->GetEmbeddedPanel(), panelName, &vpanel))
	{
		SOURCESDK::CSGO::vgui::Panel * panel = g_pVGuiPanel_csgo->GetPanel(vpanel, destinationModule);
		if (panel)
			MirvVPanelOnCommand(panel, panelCommand);
		else
			Tier0_Warning("Error: GetPanel failed for %s\n", panelName);
	}
	else
		Tier0_Warning("Error: Invalid panel name %s\n", panelName);
}

CON_COMMAND(mirv_vpanel, "VGUI Panel access")
{
	if (!(g_pVGuiSurface_csgo && g_pVGuiPanel_csgo))
	{
		Tier0_Warning("Error: Missing dependencies.\n");
		return;
	}

	int argc = args->ArgC();

	if (2 <= argc)
	{
		char const * cmd1 = args->ArgV(1);


		if (!_stricmp("hide", cmd1))
		{
			if (3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				if (!MirvVPanelSetVisible(cmd2, false))
				{
					Tier0_Warning("Error: Invalid panel name %s\n", cmd2);
				}		
				return;
			}

			Tier0_Msg(
				"mirv_vpanel hide <panelName>\n"
			);
			return;
		}
		else
		if (!_stricmp("show", cmd1))
		{
			if (3 <= argc)
			{
				char const * cmd2 = args->ArgV(2);

				if (!MirvVPanelSetVisible(cmd2, true))
				{
					Tier0_Warning("Error: Invalid panel name %s\n", cmd2);
				}
				return;
			}

			Tier0_Msg(
				"mirv_vpanel show <panelName>\n"
			);
			return;
		}
		else if (!_stricmp("command", cmd1))
		{
			if (5 <= argc)
			{
				char const * panelName = args->ArgV(2);
				char const * panelModule = args->ArgV(3);
				char const * panelCommand = args->ArgV(4);

				MirvDoVPanelOnCommand(panelName, panelModule, panelCommand);
				return;
			}

			Tier0_Msg(
				"mirv_vpanel command <panelName> <sModule> <comand> - Execute <command> on panel with name <panelName> in module <sModule> (options are case-sensitive, <sModule> can e.g. be BaseUI or ClientDLL).\n"
				"Example: mirv_vpanel command DemoUIPanel BaseUI pause\n"
			);
			return;
		}
	}

	Tier0_Msg(
		"mirv_vpanel hide [...]\n"
		"mirv_vpanel show [...]\n"
		"mirv_vpanel command [...]\n"
		"Hint: To find panel names use vgui_drawtree 1.\n"
	);
}

#endif //#ifndef _WIN64


CON_COMMAND(mirv_camio, "New camera motion data import / export.")
{
	g_Hook_VClient_RenderView.Console_CamIO(args);
}

CON_COMMAND(mirv_loadlibrary, "Load a DLL.")
{
	int argc = args->ArgC();

	if (2 <= argc)
	{
		char const * cmd1 = args->ArgV(1);

		std::wstring wCmd1;
		if (UTF8StringToWideString(cmd1, wCmd1))
		{

			if (0 != LoadLibraryW(wCmd1.c_str()))
			{
				Tier0_Msg("LoadLibraryA OK.\n");
			}
			else
			{
				Tier0_Warning("LoadLibraryA failed.\n");
			}
		}
		else
		{
			Tier0_Warning("Failed to convert \"%s\" from UFT8 to UTF-16.\n", cmd1);
		}

		return;
	}

	Tier0_Msg(
		"mirv_loadlibrary <sDllFilePath> - Load DLL at given path.\n"
	);
}

// Actual demo clock, not cached scene navigation. Enable before a take;
 // numeric speed changes remain available during a take.
CON_COMMAND(mirv_timescale, "Global TF2 cinematic demo timescale and Replay pitch")
{
    const char *op=args->ArgC()==2?args->ArgV(1):"status";
    if(args->ArgC()==2&&(!_stricmp(op,"enable")||!_stricmp(op,"off"))){
        const bool enable=!_stricmp(op,"enable");
        if(!MirvTime_SetTf2CinematicEnabled(enable))Tier0_Warning("Cinematic timescale transition declined.\n");
        else if(!enable&&g_VEngineClient&&g_VEngineClient->IsPlayingDemo())g_VEngineClient->ClientCmd_Unrestricted("demo_timescale 1");
    }else if(args->ArgC()==2&&_stricmp(op,"status")){
        char *end=nullptr;errno=0;const double speed=std::strtod(op,&end);
        if(end==op||*end||errno==ERANGE||!advancedfx::CinematicTimescale::ValidSpeed(speed)){
            Tier0_Warning("mirv_timescale <0 or 0.05..8>|enable|off|status\n");return;
        }
        if(!g_VEngineClient||!g_VEngineClient->IsPlayingDemo()||g_VEngineClient->IsSkippingDemo()||
           (!MirvTime_Tf2CinematicEnabled()&&!MirvTime_SetTf2CinematicEnabled(true))){
            Tier0_Warning("Cinematic timescale unavailable: %s\n",MirvTime_Tf2CinematicStatus());return;
        }
        char command[80];std::snprintf(command,sizeof(command),"demo_timescale %.7g",speed);
        g_VEngineClient->ClientCmd_Unrestricted(command);
    }
    auto *demo=g_VEngineClient&&g_VEngineClient->IsPlayingDemo()?g_VEngineClient->GetDemoInfoEx():nullptr;
    Tier0_Msg("mirv_timescale <0 or 0.05..8>|enable|off|status. %s\n",MirvTime_Tf2CinematicStatus());
    if(demo)Tier0_Msg("Actual demo scale: %.6g; capture FPS remains independent.\n",demo->GetDemoPlaybackTimeScale());
}
#ifndef _WIN64
CON_COMMAND(mirv_time, "time control")
{
	int argc = args->ArgC();

	if (2 <= argc)
	{
		const char * cmd1 = args->ArgV(1);

		if (0 == _stricmp("mode", cmd1))
		{
			if(3 <= argc)
			{
				const char * cmd2 = args->ArgV(2);

				g_MirvTime.SetMode(0 == _stricmp("resumePaused", cmd2) ? CMirvTime::TimeMode_ResumePaused : CMirvTime::TimeMode_CurTime);
				return;
			}

			Tier0_Msg(
				"mirv_time mode curTime|resumePaused - Time mode, curTime pauses when the demo pauses, resumePaused resumes even then. Default is curTime.\n"
				"Current value: %s\n"
				, CMirvTime::TimeMode_ResumePaused == g_MirvTime.GetMode() ? "resumePaused" : "curTime"
			);
			return;
		}
		else if (0 == _stricmp("pausedTime", cmd1))
		{
			if (3 <= argc)
			{
				const char * cmd2 = args->ArgV(2);

				g_MirvTime.SetPausedTime((float)atof(cmd2));
				return;
			}

			Tier0_Msg(
				"mirv_time pausedTime <fSeconds> - Set currently added paused time.\n"
				"Current value: %f\n"
				, g_MirvTime.GetPausedTime()
			);
			return;
		}
		else if (0 == _stricmp("drive", cmd1))
		{
			if (3 <= argc)
			{
				const char* cmd2 = args->ArgV(2);

				if (0 == _stricmp("default", cmd2))
				{
					g_MirvTime.SetDriveTimeEnabled(false);
				}
				else
				{

					float value = (float)atof(cmd2);
					float minValue = AFX_MATH_EPS;
					float maxValue = 1.0f / AFX_MATH_EPS;

					if (value < minValue)
					{
						value = minValue;
						Tier0_Warning("AFXWARNING: Limiting to minimum: %f\n.", minValue);
					}
					else if (maxValue < value)
					{
						value = maxValue;
						Tier0_Warning("AFXWARNING: Limiting to maximum: %f\n.", maxValue);
					}

					g_MirvTime.SetDriveTimeFactor(value);
					g_MirvTime.SetDriveTimeEnabled(true);
				}
				return;
			}

			Tier0_Msg(
				"mirv_time drive <fFactor> - Set the time drive factor.\n"
				"mirv_time drive default - Disable time drive.\n"
				"Current value: "
			);
			if (g_MirvTime.GetDriveTimeEnabled()) Tier0_Msg("%f\n", g_MirvTime.GetDriveTimeFactor());
			else Tier0_Msg("default\n");
			return;
		}
	}

	Tier0_Msg(
		"mirv_time mode [...]\n"
		"mirv_time pausedTime [...]\n"
		"mirv_time drive [...]\n"
	);
}
#endif //#ifndef _WIN64

#ifndef _WIN64
void Mirv_Pov_Interp_CompensateLatencyOn();
void Mirv_Pov_Interp_CompensateLatencyOff();
void Mirv_Pov_Interp_Default();

extern bool g_csgo_spectatortools_extend_overviewmap;
#endif //#ifndef _WIN64

CON_COMMAND(mirv_cfg, "general HLAE configuration")
{
	int argC = args->ArgC();
	const char * arg0 = args->ArgV(0);

	if (2 <= argC)
	{
		const char * arg1 = args->ArgV(1);

#ifndef _WIN64
		if(0 == _stricmp("mirvForceSpectatorToolsMapOverviewShowAll", arg1))
		{
			if (3 <= argC)
			{
				g_csgo_spectatortools_extend_overviewmap = 0 != atoi(args->ArgV(2));
				return;
			}

			Tier0_Msg(
				"%s mirvForceSpectatorToolsMapOverviewShowAll 0|1\n"
				"Current value: %i\n"
				, arg0
				, g_csgo_spectatortools_extend_overviewmap ? 1 : 0
			);
			return;
		}
		else
#endif //#ifndef _WIN64		
		if (0 == _stricmp("fovScaling", arg1))
		{
			CSubWrpCommandArgs subArgs(args, 2);
			Console_MirvFovScaling(&subArgs);
			return;
		}
#ifndef _WIN64		
		else if (0 == _stricmp("forceViewOverride", arg1))
		{
			if (3 <= argC)
			{
				g_Hook_VClient_RenderView.ForceViewOverride = 0 != atoi(args->ArgV(2));
				return;
			}

			Tier0_Msg(
				"%s forceViewOverride 0|1\n"
				"Current value: %i\n"
				, arg0
				, g_Hook_VClient_RenderView.ForceViewOverride ? 1 : 0
			);
			return;
		}
		else if (0 == _stricmp("forceViewOverrideHltv", arg1))
		{
			if (3 <= argC)
			{
				g_Hook_VClient_RenderView.ForceViewOverrideHltv = 0 != atoi(args->ArgV(2));
				return;
			}

			Tier0_Msg(
				"%s forceViewOverrideHltv 0|1\n"
				"Current value: %i\n"
				, arg0
				, g_Hook_VClient_RenderView.ForceViewOverrideHltv ? 1 : 0
			);
			return;
		}
		else if (0 == _stricmp("viewOverrideReset", arg1))
		{
			if (3 <= argC)
			{
				g_Hook_VClient_RenderView.ViewOverrideReset = 0 != atoi(args->ArgV(2));
				return;
			}

			Tier0_Msg(
				"%s viewOverrideReset 0|1\n"
				"Current value: %i\n"
				, arg0
				, g_Hook_VClient_RenderView.ViewOverrideReset ? 1 : 0
			);
			return;
		}
		else if(0 == _stricmp("mirvPov", arg1)) {
			if(3 <= argC) {
				const char * cmd2 = args->ArgV(2);
				
				if(0 == _stricmp("interpDefault", cmd2)) {
					Mirv_Pov_Interp_Default();
					return;
				}
				else if(0 == _stricmp("interpCompensateLatencyOn", cmd2)) {
					Mirv_Pov_Interp_CompensateLatencyOn();
					return;
				}
				else if(0 == _stricmp("interpCompensateLatencyOff", cmd2)) {
					Mirv_Pov_Interp_CompensateLatencyOff();
					return;
				}
				else if(4 <= argC) {
					const char * cmd3 = args->ArgV(3);

					int iDim = 0 == _stricmp("local", cmd3) ? 1 : 0;
					if(iDim ||0 == _stricmp("other", cmd3))  {
						if(0 == _stricmp("interpPingFac", cmd2)) {
							if(5 <= argC)
							{
								g_Mirv_Pov_Interp_PingFac[iDim] = (float)atof(args->ArgV(4));
								return;
							}

							Tier0_Msg(
								"%s interpPingFac pingFac %s <fValue>\n"
								"Current value: %f\n"
								, arg0
								, cmd3
								, g_Mirv_Pov_Interp_PingFac[iDim]
							);
							return;
						}
						else if(0 == _stricmp("interpOffset", cmd2)) {
							if(5 <= argC)
							{
								g_Mirv_Pov_Interp_Offset[iDim] = (float)atof(args->ArgV(4));
								return;
							}

							Tier0_Msg(
								"%s mirvPovInterp interpOffset %s <fValue>\n"
								"Current value: %f\n"
								, arg0
								, cmd3
								, g_Mirv_Pov_Interp_Offset[iDim]
							);
							return;
						}
						else if(0 == _stricmp("interpFacOrg", cmd2)) {
							if(5 <= argC)
							{
								g_Mirv_Pov_Interp_OrgFac[iDim] = (float)atof(args->ArgV(4));
								return;
							}

							Tier0_Msg(
								"%s mirvPovInterp interpFacOrg %s <fValue>\n"
								"Current value: %f\n"
								, arg0
								, cmd3
								, g_Mirv_Pov_Interp_OrgFac[iDim]
							);
							return;
						}
					}
				}
			}
			
			Tier0_Msg(
				"%s mirvPov interpDefault - Restore default interp settings.\n"
				"%s mirvPov interpCompensateLatencyOn - Enable (approximate) latency compensation interp settings.\n"
				"%s mirvPov interpCompensateLatencyOff - Disable (approximate) latency compensation interp settings.\n"
				"%s mirvPov interpPingFac local|other [...] - Default: local=1 and other=0. Factor multiplied with ping / 1000.0 to delay interp for non-POV player-local entities.\n"
				"%s mirvPov interpOffset local|other [...] - Default: local=0 and other=0. Constant factor to add to interp.\n"
				"%s mirvPov interpFacOrg local|other [...] - Default: local=1 and other=1. Factor multiplied with original value by engine (depends on your cl_interp value!).\n"
				, arg0
				, arg0
				, arg0
				, arg0
				, arg0
				, arg0
			);
			return;
		}
#endif //#ifndef _WIN64
	}

	Tier0_Msg(
		"%s fovScaling [...] - Set default fov scaling.\n"
#ifndef _WIN64		
		"%s forceViewOverride [...] - If to force the view override onto the local player, can fix a few bugs (CS:GO only).\n"
		"%s forceViewOverrideHltv [...] - If to force the view override onto the HLTVCamera (e.g. for GOTV). (CS:GO only).\n"
		"%s viewOverrideReset [...] - If to reset roll to 0 and fov to 90 (unscaled) after ending a view override (CS:GO only).\n"
		"%s mirvForceSpectatorToolsMapOverviewShowAll [...] - If to extend map overivew in mirv_force_spectatortools.\n"
#endif //#ifndef _WIN64
		, arg0
#ifndef _WIN64
		, arg0
		, arg0
		, arg0
		, arg0
#endif //#ifndef _WIN64
	);
#ifndef _WIN64
	Tier0_Msg(
		"%s mirvPov [...] - Tampers with the interp to get more accurate POV view on average.\n"
		, arg0
	);
#endif //#ifndef _WIN64
}

#ifndef _WIN64
CON_COMMAND(mirv_guides, "Draw guides on screen (CS:GO).")
{
	int argC = args->ArgC();
	const char * arg0 = args->ArgV(0);

	if (3 <= argC)
	{
		const char * arg1 = args->ArgV(1);
		const char * arg2 = args->ArgV(2);

		if (0 == _stricmp("enabled", arg2))
		{
			if (0 == _stricmp("phiGrid", arg1))
			{
				if (4 <= argC)
				{
					g_AfxStreams.DrawPhiGrid = 0 != atoi(args->ArgV(3));
					return;
				}

				Tier0_Msg(
					"%s phiGrid enabled 0|1\n"
					"Current value: %i\n"
					, arg0
					, g_AfxStreams.DrawPhiGrid ? 1 : 0
				);
				return;
			}
			else if (0 == _stricmp("ruleOfThirds", arg1))
			{
				if (4 <= argC)
				{
					g_AfxStreams.DrawRuleOfThirds = 0 != atoi(args->ArgV(3));
					return;
				}

				Tier0_Msg(
					"%s ruleOfThirds enabled 0|1\n"
					"Current value: %i\n"
					, arg0
					, g_AfxStreams.DrawRuleOfThirds ? 1 : 0
				);
				return;
			}
		}
	}

	Tier0_Msg(
		"%s phiGrid enabled [...]\n"
		"%s ruleOfThirds enabled [...]\n"
		, arg0
		, arg0
	);
}

extern bool csgo_CNetChan_ProcessMessages_Install(void);

CON_COMMAND(mirv_models, "model tools") {
	if (!g_CCsgoModelsReplace.InstallHooks()) {
		Tier0_Warning("AFXERROR: Missing hooks.\n");
		return;
	}

	int argC = args->ArgC();
	const char* arg0 = args->ArgV(0);

	if (2 <= argC) {
		const char* arg1 = args->ArgV(1);

		if (0 == _stricmp("replace", arg1)) {

			if (3 <= argC) {
				const char* arg2 = args->ArgV(2);

				if (0 == _stricmp("byWcName", arg2)) {

					if (4 <= argC) {
						const char* arg3 = args->ArgV(3);

						if (0 == _stricmp(arg3, "add") && 6 <= argC) {
							g_CCsgoModelsReplace.Add(args->ArgV(4), args->ArgV(5), 7 <= argC ? (0 != atoi(args->ArgV(6))) : true);
							return;
						}
						else if (0 == _stricmp(arg3, "remove") && 5 <= argC) {
							g_CCsgoModelsReplace.Remove(atoi(args->ArgV(4)));
							return;
						}
						else if (0 == _stricmp(arg3, "move") && 6 <= argC) {
							g_CCsgoModelsReplace.MoveIndex(atoi(args->ArgV(4)), atoi(args->ArgV(5)));
							return;
						}
						else if (0 == _stricmp(arg3, "print")) {
							g_CCsgoModelsReplace.Print();
							return;
						}
						else if (0 == _stricmp(arg3, "clear")) {
							g_CCsgoModelsReplace.Clear();
							return;
						}
						else if (0 == _stricmp(arg3, "debug")) {
							if (5 <= argC) {
								g_CCsgoModelsReplace.SetDebug(atoi(args->ArgV(4)));
								return;
							}

							Tier0_Msg(
								"%s replace byWcName debug 0|1\n"
								"Current value: %i\n",
								arg0, g_CCsgoModelsReplace.GetDebug() ? 1 : 0
							);
							return;
						}
					}

					Tier0_Msg(
						"%s replace byWcName add <sWildCardNameSource> <sNameTarget> [<iTransparent=0|1>] - Add a replacement, <iTransparent> defaults to 1 if omitted and tries to hide the replacement a bit more from the engine.\n"
						"%s replace byWcName remove <iIndex>\n"
						"%s replace byWcName move <iSourceIndex> <iTargetIndex>\n"
						"%s replace byWcName print\n"
						"%s replace byWcName clear\n"
						"%s replace byWcName debug [...]\n"
						"Wildcard strings: \\* = wildcard and \\\\ = \\\n"
						, arg0
						, arg0
						, arg0
						, arg0
						, arg0
						, arg0
					);

					return;
				}
			}

			Tier0_Msg(
				"%s replace byWcName [...] - Replace by wildcard string name.\n"
				, arg0
			);

			return;
		}
	}

	Tier0_Msg(
		"%s replace [...] - Replaces models (be aware of model caching, might need restart of game is already loaded!)\n"
		, arg0
	);
}

extern SOURCESDK::C_BaseEntity_csgo * GetSpectatorPlayerForKey(int key);

CON_COMMAND(mirv_spec_player_key, "Spectate player by spectatorslot index") {

	int argC = args->ArgC();
	const char* arg0 = args->ArgV(0);

	if (2 <= argC) {
		if(SOURCESDK::C_BaseEntity_csgo * be = GetSpectatorPlayerForKey(atoi(args->ArgV(1)))) {
			std::string str("spec_player ");
			str.append(std::to_string(be->entindex()));
			g_VEngineClient->ExecuteClientCmd(str.c_str());
		}
		return;
	}
	Tier0_Msg(
		"%s <iKeyNumber> - Spectate player for given spectator slot key number.\n"
		, arg0
	);	
}

#endif //#ifndef _WIN64

void MirvSpectate_ReleaseView()
{
	MirvCam_EnableSequence(false);
	MirvCam_EndRigPreview();
	g_MirvCam.Source_set(nullptr);
	for (size_t i = 0; i < g_Hook_VClient_RenderView.m_CamPaths.GetCount(); ++i)
		g_Hook_VClient_RenderView.m_CamPaths.GetPath(i)->Enabled_set(false);
	if (auto input = g_Hook_VClient_RenderView.m_MirvInput) input->SetCameraControlMode(false);
	g_Aiming.Active = false;
}

CON_COMMAND(mirv_pov, "Native player spectating in TF2 POV demos.")
{
 if (args->ArgC() == 2 && !_stricmp(args->ArgV(1), "debug")) { Tier0_Msg("%s\n", MirvPovSpectate_Debug()); return; }
 if (args->ArgC() == 3 && !_stricmp(args->ArgV(1), "mode")) {
  const char *mode = args->ArgV(2);
  if (!_stricmp(mode, "first") || !_stricmp(mode, "third")) {
   MirvPovSpectate_SetMode(!_stricmp(mode, "third"));
   if (g_VEngineClient) g_VEngineClient->ExecuteClientCmd(MirvPovSpectate_ThirdPerson() && !MirvPovSpectate_Player() ? "thirdperson" : "firstperson");
   return;
  }
 }
 if (args->ArgC() == 2) {
  const char *value = args->ArgV(1);
  char *end = nullptr;
  const long index = std::strtol(value, &end, 10);
  const bool off = !_stricmp(value, "off");
  if ((off || (end && !*end && end != value && index > 0 && index <= 128)) &&
      MirvPovSpectate_SetPlayer(off ? 0 : int(index))) {
   MirvSpectate_ReleaseView();
   g_VEngineClient->ExecuteClientCmd(MirvPovSpectate_ThirdPerson() && !MirvPovSpectate_Player() ? "thirdperson" : "firstperson");
   return;
  }
 }
 Tier0_Msg("mirv_pov <entityIndex> - Spectate a recorded player using the selected native observer mode.\n"
           "mirv_pov off - Return to the recorded player's view.\n"
           "mirv_pov mode first|third - Native in-eye or target-aligned chase view.\n%s\n", MirvPovSpectate_Status());
}

CON_COMMAND(mirv_overlay, "Cinematic workspace (supported games only).")
{
	if (args->ArgC() == 2 && (!_stricmp(args->ArgV(1), "0") || !_stricmp(args->ArgV(1), "1")))
	{
		if (!AfxHookSource::Gui::SetOverlayOpen(atoi(args->ArgV(1)) != 0))
			Tier0_Warning("Cinematic overlay unavailable (unsupported game or GUI not initialized).\n");
		return;
	}
	if (args->ArgC() == 1)
	{
		if (!AfxHookSource::Gui::SetOverlayOpen(!AfxHookSource::CameraOverlay::IsOpen()))
			Tier0_Warning("Cinematic overlay unavailable (unsupported game or GUI not initialized).\n");
		return;
	}
	Tier0_Msg("mirv_overlay [0|1] - Toggle or set the cinematic workspace.\n");
}

#include "RecordingResolution.inl"
