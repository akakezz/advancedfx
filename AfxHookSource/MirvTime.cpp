#include "MirvTime.h"

#include "RenderView.h"
#include "AfxStreams.h"
#include "csgo_SndMixTimeScalePatch.h"
#include "WrpVEngineClient.h"
#include "../shared/CinematicTimescale.h"
#ifdef _WIN64
#include "addresses.h"
#include <shared/AfxDetours.h>
#include <intrin.h>
#include <atomic>
#include <array>
#include <cstring>
#include <cstdint>
#endif


extern WrpVEngineClient* g_VEngineClient;


CMirvTime g_MirvTime;

// Independent of scene-cache history, native demo transport and WAV capture.
// The stock Replay player already uses both the fixed-frame timescale and
// per-channel pitch paths. Extend their exact demo-only guards, not the
// audio channel allocator or an external resampler.
#ifdef _WIN64
namespace {
using Address=std::uintptr_t;
using AudioClockFn=void(*)(void*,float,float);
AudioClockFn g_CinematicAudioClock=nullptr;
Address g_CinematicEngine=0;
std::atomic<DWORD> g_CinematicFrameThread{0};
std::atomic<bool> g_CinematicEnabled{false};
std::atomic<const char*> g_CinematicStatus{"Disabled (opt-in TF2 x64 cinematic time)."};
template<class T> bool ReadTimeValue(Address a,T &v){
    SIZE_T got=0;return a>=0x10000&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(a),&v,sizeof(v),&got)&&got==sizeof(v);
}
template<std::size_t N> bool TimeBytes(Address a,const std::array<unsigned char,N> &expected){
    std::array<unsigned char,N> actual{};
    return ReadTimeValue(a,actual)&&actual==expected;
}
bool TimeEngine(Address &base){
    base=reinterpret_cast<Address>(GetModuleHandleA("engine.dll"));
    IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS64 nt{};
    return g_SourceSdkVer==SourceSdkVer_TF2&&base&&ReadTimeValue(base,dos)&&dos.e_magic==IMAGE_DOS_SIGNATURE&&
        dos.e_lfanew>0&&dos.e_lfanew<=0x1000&&ReadTimeValue(base+dos.e_lfanew,nt)&&nt.Signature==IMAGE_NT_SIGNATURE&&
        nt.FileHeader.Machine==IMAGE_FILE_MACHINE_AMD64&&nt.FileHeader.TimeDateStamp==0x6ac41507&&nt.OptionalHeader.SizeOfImage==0x822000;
}
bool OrdinaryDemo(Address base){
    Address player=0,table=0,method=0;unsigned char playing=0;
    return ReadTimeValue(base+0x524e88,player)&&player&&ReadTimeValue(player,table)&&table==base+0x36a788&&
        ReadTimeValue(table+0x60,method)&&method==base+0x73240&&ReadTimeValue(player+0x5b0,playing)&&playing!=0;
}
void CinematicAudioClock(void *self,float realStep,float simStep){
    const auto base=g_CinematicEngine;
    if(g_CinematicEnabled.load(std::memory_order_relaxed)&&
       GetCurrentThreadId()==g_CinematicFrameThread.load()&&
       reinterpret_cast<Address>(_ReturnAddress())==base+0x1a1ba4){
        unsigned char movie=0;Address parent=0;float rate=0;
        if(ReadTimeValue(base+0x472aa0,movie)&&movie&&OrdinaryDemo(base)&&
           ReadTimeValue(base+0x7568c8,parent)&&parent&&ReadTimeValue(parent+0x54,rate))
            simStep=advancedfx::CinematicTimescale::MovieAudioStep(true,true,true,rate,simStep);
    }
    g_CinematicAudioClock(self,realStep,simStep);
}
bool VerifyTimePaths(Address base,bool enabled){
    // Keep the earlier IsPlayingDemo guards and both native getters.
    const std::array<unsigned char,6> fixedBranch=enabled?
        std::array<unsigned char,6>{0x0f,0x85,0,0,0,0}:
        std::array<unsigned char,6>{0x0f,0x85,0x0c,0x01,0,0};
    const std::array<unsigned char,2> mixBranch={0x75,static_cast<unsigned char>(enabled?0:9)};
    return TimeBytes(base+0x1a19b9,std::array<unsigned char,21>{0xf3,0x0f,0x10,0x49,0x54,0xf3,0x0f,0x10,0x05,0x76,0xcf,0x1b,0,0x0f,0x2f,0xc8,0x76,0x07,0xf3,0x0f,0x5e})&&
        TimeBytes(base+0x1a19e1,std::array<unsigned char,28>{0x48,0x8b,0x01,0xff,0x50,0x30,0x84,0xc0,0x0f,0x84,0x20,0x01,0,0,0x48,0x8b,0x0d,0x92,0x34,0x38,0,0x48,0x3b,0x0d,0x13,0xc8,0x2d,0})&&
        TimeBytes(base+0x1a19fd,fixedBranch)&&
        TimeBytes(base+0x1a1a03,std::array<unsigned char,17>{0x48,0x8b,0x01,0xff,0x50,0x60,0xf3,0x0f,0x10,0x0d,0x9b,0x57,0x5b,0,0xf3,0x0f,0x59})&&
        TimeBytes(base+0x40c04,std::array<unsigned char,32>{0x48,0x8b,0x11,0xf3,0x0f,0x10,0x3d,0x2d,0xdd,0x31,0,0xff,0x52,0x30,0x84,0xc0,0x74,0x19,0x48,0x8b,0x0d,0x6b,0x42,0x4e,0,0x48,0x3b,0x0d,0xec,0xd5,0x43,0})&&
        TimeBytes(base+0x40c24,mixBranch)&&
        TimeBytes(base+0x40c26,std::array<unsigned char,9>{0x48,0x8b,0x01,0xff,0x50,0x60,0x0f,0x28,0xf8})&&
        TimeBytes(base+0x40d97,std::array<unsigned char,23>{0xf3,0x0f,0x10,0xb3,0xbc,0,0,0,0x0f,0x28,0xc6,0xf3,0x0f,0x59,0xc7,0xf3,0x0f,0x11,0x83,0xbc,0,0,0})&&
        TimeBytes(base+0x40ea9,std::array<unsigned char,8>{0xf3,0x0f,0x11,0xb3,0xbc,0,0,0})&&
        TimeBytes(base+0x73240,std::array<unsigned char,9>{0xf3,0x0f,0x10,0x81,0xb8,0x05,0,0,0xc3})&&
        TimeBytes(base+0x73d30,std::array<unsigned char,8>{0x0f,0xb6,0x81,0xb0,0x05,0,0,0xc3})&&
        TimeBytes(base+0x1a1b9b,std::array<unsigned char,9>{0x48,0x8b,0x01,0x0f,0x28,0xcf,0xff,0x50,0x38});
}
bool InstallAudioClock(Address base){
    if(g_CinematicAudioClock)return g_CinematicEngine==base;
    Address obj=0,table=0,set=0,get=0;
    if(!ReadTimeValue(base+0x462010,obj)||!obj||!ReadTimeValue(obj,table)||table!=base+0x35f030||
       !ReadTimeValue(table+0x38,set)||set!=base+0x18eb0||!ReadTimeValue(table+0x30,get)||get!=base+0x18f10||
       !TimeBytes(base+0x18eb0,std::array<unsigned char,16>{0x40,0x53,0x48,0x83,0xec,0x40,0x80,0x3d,0xe3,0x9b,0x45,0,0,0x48,0x8b,0xd9})||
       !TimeBytes(base+0x18ef0,std::array<unsigned char,5>{0xf3,0x0f,0x11,0x7b,0x08})||
       !TimeBytes(base+0x18f10,std::array<unsigned char,6>{0xf3,0x0f,0x10,0x41,0x08,0xc3}))return false;
    g_CinematicEngine=base;
    g_CinematicAudioClock=reinterpret_cast<AudioClockFn>(set);
    if(DetourTransactionBegin()!=NO_ERROR){g_CinematicAudioClock=nullptr;return false;}
    LONG err=DetourUpdateThread(GetCurrentThread());
    if(err==NO_ERROR)err=DetourAttach(reinterpret_cast<PVOID*>(&g_CinematicAudioClock),reinterpret_cast<PVOID>(CinematicAudioClock));
    if(err!=NO_ERROR){DetourTransactionAbort();g_CinematicAudioClock=nullptr;return false;}
    if(DetourTransactionCommit()!=NO_ERROR){g_CinematicAudioClock=nullptr;return false;}
    return true;
}
}
#endif
bool MirvTime_Tf2CinematicEnabled(){
#ifdef _WIN64
    return g_CinematicEnabled.load();
#else
    return false;
#endif
}
const char *MirvTime_Tf2CinematicStatus(){
#ifdef _WIN64
    return g_CinematicStatus.load();
#else
    return "Unavailable: this experiment requires the verified TF2 x64 engine.";
#endif
}
bool MirvTime_SetTf2CinematicEnabled(bool enabled){
#ifdef _WIN64
    auto fail=[](const char *why){g_CinematicStatus=why;return false;};
    const bool previous=g_CinematicEnabled.load();
    if(previous==enabled)return true;
    // Timing instructions run on this engine frame thread. Only transition
    // while not recording; subsequent numerical speed changes are ordinary
    // demo commands and don't alter code. The mixer branch is a one-byte
    // displacement update: either old or new instruction is valid.
    if(!g_CinematicFrameThread.load()||GetCurrentThreadId()!=g_CinematicFrameThread.load()||g_AfxStreams.IsRecording())
        return fail("Stop recording and invoke on the engine frame thread.");
    Address base=0;
    if(!TimeEngine(base)||!VerifyTimePaths(base,previous))return fail("Exact TF2 x64 timing/mixer ABI unavailable or modified.");
    if(enabled&&(!OrdinaryDemo(base)||!g_VEngineClient||!g_VEngineClient->IsPlayingDemo()||g_VEngineClient->IsSkippingDemo()))
        return fail("Load an ordinary TF2 demo before enabling.");
    if(enabled&&!InstallAudioClock(base))return fail("Native movie audio-clock guard/hook failed.");
    auto *fixed=reinterpret_cast<void*>(base+0x1a19ff);
    auto *mix=reinterpret_cast<volatile char*>(base+0x40c25);
    DWORD fixedProtect=0,mixProtect=0,ignored=0;
    if(!VirtualProtect(fixed,4,PAGE_EXECUTE_READWRITE,&fixedProtect))return fail("Timing page protection failed.");
    if(!VirtualProtect(const_cast<char*>(mix),1,PAGE_EXECUTE_READWRITE,&mixProtect)){
        VirtualProtect(fixed,4,fixedProtect,&ignored);return fail("Mixer page protection failed.");
    }
    if(!VerifyTimePaths(base,previous)){
        VirtualProtect(const_cast<char*>(mix),1,mixProtect,&ignored);VirtualProtect(fixed,4,fixedProtect,&ignored);
        return fail("Native branch bytes changed before publication.");
    }
    const std::uint32_t displacement=enabled?0:0x10c;
    std::memcpy(fixed,&displacement,sizeof(displacement));
    _InterlockedExchange8(mix,static_cast<char>(enabled?0:9));
    const bool a=FlushInstructionCache(GetCurrentProcess(),fixed,4)!=0;
    const bool b=FlushInstructionCache(GetCurrentProcess(),const_cast<char*>(mix),1)!=0;
    const bool c=VirtualProtect(fixed,4,fixedProtect,&ignored)!=0;
    const bool e=VirtualProtect(const_cast<char*>(mix),1,mixProtect,&ignored)!=0;
    g_CinematicEnabled=enabled;
    g_CinematicStatus=!(a&&b&&c&&e)?"Native branches changed; instruction-cache/protection restoration warning.":
        enabled?"Enabled: native fixed-frame demo timescale, Replay pitch, fixed-rate movie audio clock (experimental).":
        "Disabled: stock branches restored; audio-clock detour inert.";
    return true;
#else
    return false;
#endif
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
#ifdef _WIN64
    g_CinematicFrameThread=GetCurrentThreadId();
#endif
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
