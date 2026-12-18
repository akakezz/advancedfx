#include "MirvTime.h"
#include "../shared/CinematicTimescale.h"
#include "../shared/CinematicTimeBuilds.h"
#include "addresses.h"
#include <shared/AfxDetours.h>
#include <intrin.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "RenderView.h"
#include "AfxStreams.h"
#include "csgo_SndMixTimeScalePatch.h"
#include "WrpVEngineClient.h"


extern WrpVEngineClient* g_VEngineClient;


CMirvTime g_MirvTime;

// Global TF2 / TF2C demo time: native fixed-frame timescale and per-channel pitch.
// Independent of scene-cache history, native demo transport and WAV capture.
// The stock Replay player already uses both the fixed-frame timescale and
// per-channel pitch paths. Extend their exact demo-only guards, not the
// audio channel allocator or an external resampler.
// Supported engine builds, their exact bytes and addresses live in
// shared/CinematicTimeBuilds.h; anything else is refused without touching memory.
namespace {
using Address=std::uintptr_t;
using TimeBuild=advancedfx::CinematicTimeBuilds::Build;
#ifdef _WIN64
using AudioClockFn=void(*)(void*,float,float);
#else
// The engine's setter is a thiscall with two floats on the stack that pops them
// itself ("ret 8"). __fastcall has the same layout: ecx=this, edx unused, callee pops.
using AudioClockFn=void(__fastcall*)(void*,void*,float,float);
#endif
AudioClockFn g_CinematicAudioClock=nullptr;
Address g_CinematicEngine=0;
const TimeBuild *g_CinematicBuild=nullptr;
std::atomic<DWORD> g_CinematicFrameThread{0};
std::atomic<bool> g_CinematicEnabled{false};
std::atomic<const char*> g_CinematicStatus{"Disabled (opt-in global demo timescale)."};
char g_CinematicStatusText[256]="";
struct TimeReader{
    bool operator()(Address a,void *out,std::size_t n)const{
        SIZE_T got=0;return a>=0x10000&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(a),out,n,&got)&&got==n;
    }
};
template<class T> bool ReadTimeValue(Address a,T &v){return TimeReader()(a,&v,sizeof(v));}
// engine.dll of this process: TF2 / TF2C only, right machine type; reports PE timestamp and image size.
bool EngineIdentity(Address &base,std::uint32_t &stamp,std::uint32_t &size){
    base=reinterpret_cast<Address>(GetModuleHandleA("engine.dll"));
    IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS nt{};
#ifdef _WIN64
    const WORD machine=IMAGE_FILE_MACHINE_AMD64;
#else
    const WORD machine=IMAGE_FILE_MACHINE_I386;
#endif
    if(!((g_SourceSdkVer==SourceSdkVer_TF2||g_SourceSdkVer==SourceSdkVer_TF2Classified)&&base&&ReadTimeValue(base,dos)&&dos.e_magic==IMAGE_DOS_SIGNATURE&&
         dos.e_lfanew>0&&dos.e_lfanew<=0x1000&&ReadTimeValue(base+dos.e_lfanew,nt)&&nt.Signature==IMAGE_NT_SIGNATURE&&
         nt.FileHeader.Machine==machine))return false;
    stamp=nt.FileHeader.TimeDateStamp;size=nt.OptionalHeader.SizeOfImage;
    return true;
}
#ifdef _WIN64
void CinematicAudioClock(void *self,float realStep,float simStep){
#else
void __fastcall CinematicAudioClock(void *self,void *edx,float realStep,float simStep){
#endif
    const TimeBuild *build=g_CinematicBuild;const Address base=g_CinematicEngine;
    if(build&&g_CinematicEnabled.load(std::memory_order_relaxed)&&
       GetCurrentThreadId()==g_CinematicFrameThread.load()&&
       reinterpret_cast<Address>(_ReturnAddress())==base+build->audioCallReturn){
        TimeReader reader;float rate=0;
        if(advancedfx::CinematicTimeBuilds::ReadMovieFrameRate(reader,*build,base,rate)&&
           advancedfx::CinematicTimeBuilds::OrdinaryDemo(reader,*build,base))
            simStep=advancedfx::CinematicTimescale::MovieAudioStep(true,true,true,rate,simStep);
    }
#ifdef _WIN64
    g_CinematicAudioClock(self,realStep,simStep);
#else
    g_CinematicAudioClock(self,edx,realStep,simStep);
#endif
}
bool InstallAudioClock(Address base,const TimeBuild &build){
    if(g_CinematicAudioClock)return g_CinematicEngine==base&&g_CinematicBuild==&build;
    TimeReader reader;
    // Audio system object, vtable, getter and the exact setter bytes.
    if(!advancedfx::CinematicTimeBuilds::VerifyAudioClock(reader,build,base))return false;
    g_CinematicEngine=base;g_CinematicBuild=&build;
    g_CinematicAudioClock=reinterpret_cast<AudioClockFn>(base+build.audioSetter);
    if(DetourTransactionBegin()!=NO_ERROR){g_CinematicAudioClock=nullptr;return false;}
    LONG err=DetourUpdateThread(GetCurrentThread());
    if(err==NO_ERROR)err=DetourAttach(reinterpret_cast<PVOID*>(&g_CinematicAudioClock),reinterpret_cast<PVOID>(CinematicAudioClock));
    if(err!=NO_ERROR){DetourTransactionAbort();g_CinematicAudioClock=nullptr;return false;}
    if(DetourTransactionCommit()!=NO_ERROR){g_CinematicAudioClock=nullptr;return false;}
    return true;
}
}
bool MirvTime_Tf2CinematicEnabled(){
    return g_CinematicEnabled.load();
}
const char *MirvTime_Tf2CinematicStatus(){
    return g_CinematicStatus.load();
}
bool MirvTime_SetTf2CinematicEnabled(bool enabled){
    namespace B=advancedfx::CinematicTimeBuilds;
    auto fail=[](const char *why){g_CinematicStatus=why;return false;};
    const bool previous=g_CinematicEnabled.load();
    if(previous==enabled)return true;
    // Timing instructions run on this engine frame thread. Only transition
    // while not recording; subsequent numerical speed changes are ordinary
    // demo commands and don't alter code. The mixer branch is a one-byte
    // displacement update: either old or new instruction is valid.
    if(!g_CinematicFrameThread.load()||GetCurrentThreadId()!=g_CinematicFrameThread.load()||g_AfxStreams.IsRecording())
        return fail("Stop recording and invoke on the engine frame thread.");
    Address base=0;std::uint32_t stamp=0,size=0;
    if(!EngineIdentity(base,stamp,size))return fail("Unavailable: this experiment requires TF2 or TF2C and its engine.dll.");
    const TimeBuild *build=B::Find(sizeof(void*)==8,stamp,size);
    // The PE timestamp may differ between games built from the same engine
    // layout. A matching image size is only a candidate selector: every code
    // window, patched branch, and runtime object/vtable is still verified below.
    const bool imageSizeCandidate = !build;
    if(!build) build=B::FindByImageSize(sizeof(void*)==8,size);
    if(!build){
        std::snprintf(g_CinematicStatusText,sizeof(g_CinematicStatusText),
            "Unsupported engine.dll build (%s, PE timestamp 0x%08x, image size 0x%x); no code was patched. See doc/CINEMATIC_TIMESCALE.md.",
            sizeof(void*)==8?"x64":"x86",static_cast<unsigned>(stamp),static_cast<unsigned>(size));
        return fail(g_CinematicStatusText);
    }
    TimeReader reader;
    if(!B::VerifyTimePaths(reader,*build,base,previous))return fail(imageSizeCandidate
        ? "Matching image-size candidate failed timing/mixer byte verification; no timing branches were patched."
        : "Known engine.dll identity, but its timing/mixer bytes differ (modified or incompatible).");
    if(enabled&&(!B::OrdinaryDemo(reader,*build,base)||!g_VEngineClient||!g_VEngineClient->IsPlayingDemo()||g_VEngineClient->IsSkippingDemo()))
        return fail("Load an ordinary demo before enabling.");
    if(enabled&&!InstallAudioClock(base,*build))return fail(imageSizeCandidate
        ? "Timing/mixer bytes matched, but the candidate failed audio-clock vtable/code verification or hook installation."
        : "Native movie audio-clock guard/hook failed.");
    auto *fixed=reinterpret_cast<void*>(B::FixedField(*build,base));
    auto *mix=reinterpret_cast<volatile char*>(B::MixField(*build,base));
    DWORD fixedProtect=0,mixProtect=0,ignored=0;
    if(!VirtualProtect(fixed,4,PAGE_EXECUTE_READWRITE,&fixedProtect))return fail("Timing page protection failed.");
    if(!VirtualProtect(const_cast<char*>(mix),1,PAGE_EXECUTE_READWRITE,&mixProtect)){
        VirtualProtect(fixed,4,fixedProtect,&ignored);return fail("Mixer page protection failed.");
    }
    if(!B::VerifyTimePaths(reader,*build,base,previous)){
        VirtualProtect(const_cast<char*>(mix),1,mixProtect,&ignored);VirtualProtect(fixed,4,fixedProtect,&ignored);
        return fail("Native branch bytes changed before publication.");
    }
    const std::uint32_t displacement=B::FixedDisp(*build,enabled);
    std::memcpy(fixed,&displacement,sizeof(displacement));
    _InterlockedExchange8(mix,static_cast<char>(B::MixDisp(*build,enabled)));
    const bool a=FlushInstructionCache(GetCurrentProcess(),fixed,4)!=0;
    const bool b=FlushInstructionCache(GetCurrentProcess(),const_cast<char*>(mix),1)!=0;
    const bool c=VirtualProtect(fixed,4,fixedProtect,&ignored)!=0;
    const bool e=VirtualProtect(const_cast<char*>(mix),1,mixProtect,&ignored)!=0;
    g_CinematicEnabled=enabled;
    g_CinematicStatus=!(a&&b&&c&&e)?"Native branches changed; instruction-cache/protection restoration warning.":
        enabled?(imageSizeCandidate
            ? "Enabled (unknown PE timestamp; candidate layout passed byte and runtime checks): native fixed-frame demo timescale, per-channel pitch, fixed-rate movie audio clock (experimental)."
            : "Enabled: native fixed-frame demo timescale, per-channel pitch, fixed-rate movie audio clock (experimental)."):
        "Disabled: stock branches restored; audio-clock detour inert.";
    return true;
}



void CMirvTime::SetMode(TimeMode value)
{
	m_TimeMode = value;
}

CMirvTime::TimeMode CMirvTime::GetMode()
{
	return m_TimeMode;
}

bool CMirvTime::IsPaused()
{
	return m_IsPaused;
}

float CMirvTime::GetTime()
{
	return m_PausedTime + GetCurTime();
}


float CMirvTime::GetPausedTime()
{
	return m_PausedTime;
}

void CMirvTime::SetPausedTime(float value)
{
	m_PausedTime = value;
}


float CMirvTime::GetAbsoluteFrameTime()
{
	if (WrpGlobals * globals = g_Hook_VClient_RenderView.GetGlobals())
	{
		return globals->absoluteframetime_get();
	}

	return 0.0f;
}

int CMirvTime::GetFrameCount()
{
	if (WrpGlobals * globals = g_Hook_VClient_RenderView.GetGlobals())
	{
		return globals->framecount_get();
	}

	return 0;
}

float CMirvTime::GetCurTime()
{
	if (WrpGlobals * globals = g_Hook_VClient_RenderView.GetGlobals())
	{
		return globals->curtime_get();
	}

	return 0.0f;
}

float CMirvTime::GetFrameTime()
{
	if (WrpGlobals * globals = g_Hook_VClient_RenderView.GetGlobals())
	{
		return globals->frametime_get();
	}

	return 0.0f;
}


void CMirvTime::OnFrameRenderStart()
{
    g_CinematicFrameThread=GetCurrentThreadId();
	m_IsPaused = 0 == GetFrameTime();
	m_DrivingByFps = false;

	if (TimeMode_ResumePaused == m_TimeMode && m_IsPaused) m_PausedTime += GetAbsoluteFrameTime();

	//

	if (m_DriveTimeEnabled)
	{
		if (nullptr == m_HostFrameRate) m_HostFrameRate = new WrpConVarRef("host_framerate");

		float hostFrameRate = m_HostFrameRate->GetFloat();
		
		if(hostFrameRate)
		{
			if (m_FirstDriveFps)
			{
				m_FirstDriveFps = false;
				m_FirstFps = m_HostFrameRate->GetFloat();
			}

			float targetVal = m_FirstFps / m_DriveTimeFactor;
			m_HostFrameRate->SetValue(targetVal);

			m_DrivingByFps = true;

#ifndef _WIN64
			if (csgo_SndMixTimeScalePatch_enable)
			{
				if (m_FirstDriveMirvSndTimeScale)
				{
					m_FirstDriveMirvSndTimeScale = false;
					m_FirstMirvSndTimeScale = csgo_SndMixTimeScalePatch_value;
				}

				csgo_SndMixTimeScalePatch_value = m_FirstMirvSndTimeScale * m_DriveTimeFactor;
			}
#endif //#ifndef _WIN64
		}
		else
		{
			float demoTimeScale = 1;
			WrpVEngineClientDemoInfoEx* di = g_VEngineClient ? g_VEngineClient->GetDemoInfoEx() : nullptr;
			if (di) demoTimeScale = di->GetDemoPlaybackTimeScale();

			if (m_FirstDriveScale)
			{
				m_FirstDriveScale = false;
				m_FirstTimescale = demoTimeScale;
			}

			float targetVal = m_FirstTimescale * m_DriveTimeFactor;

			if (demoTimeScale != targetVal && g_VEngineClient)
			{
				char cmd[100];
				sprintf_s(cmd, _TRUNCATE, "demo_timescale %f", targetVal);

				g_VEngineClient->ExecuteClientCmd(cmd);
			}

		}
	}
}

void CMirvTime::OnLevelInitPreEntity()
{
	m_PausedTime = 0;
}

void CMirvTime::SetDriveTimeEnabled(bool value)
{
	if (value != m_DriveTimeEnabled)
	{
		if (m_DriveTimeEnabled)
		{
			if (nullptr == m_HostFrameRate) m_HostFrameRate = new WrpConVarRef("host_framerate");

			float hostFrameRate = m_HostFrameRate->GetFloat();

			if (hostFrameRate)
			{
				if (!m_FirstDriveFps)
				{
					m_HostFrameRate->SetValue(m_FirstFps);

#ifndef _WIN64
					if (csgo_SndMixTimeScalePatch_enable)
					{
						if (!m_FirstDriveMirvSndTimeScale) csgo_SndMixTimeScalePatch_value = 1;
					}
#endif //#ifndef _WIN64
				}
			}
			else if(m_FirstDriveScale)
			{
				if (g_VEngineClient)
				{
					char cmd[100];
					sprintf_s(cmd, _TRUNCATE, "demo_timescale %f", m_FirstTimescale);

					g_VEngineClient->ClientCmd_Unrestricted(cmd);
				}
			}
		}
		m_DriveTimeEnabled = value;
		if (!value)
		{
			m_FirstDriveScale = true;
			m_FirstDriveFps = true;
			m_FirstDriveMirvSndTimeScale = true;
			m_DrivingByFps = false;
		}
	}
}
