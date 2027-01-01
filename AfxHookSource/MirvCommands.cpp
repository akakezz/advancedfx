#include "stdafx.h"

// Hint: for now commands are registered upon the first client.dll CreateInterface() call

#include <shared/StringTools.h>

#include <SourceInterfaces.h>
#include <l4d2/sdk_src/public/tier0/memalloc.h>
extern SOURCESDK::CreateInterfaceFn g_AppSystemFactory;

#include "RenderView.h"
#include "MirvTime.h"
#include "../shared/CinematicTimescale.h"
#include "../shared/DemoPlaybackClock.h"
#include "../shared/DemoSeekState.h"

#include "WrpVEngineClient.h"
#include "WrpConsole.h"
#include <css/sdk_src/public/tier1/convar.h>

#ifndef _WIN64
#include "csgo_CHudDeathNotice.h"
#include "csgo_SndMixTimeScalePatch.h"
#endif //#ifndef _WIN64

#include "AfxStreams.h"
#include "CameraOverlay.h"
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
#include <cstdio>
#include <cstdlib>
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
#include <cstdint>
#include <mutex>
#include <cstddef>

extern WrpVEngineClient * g_VEngineClient;

#include "Tf2PovScreenOverlay.inl"

HMODULE g_H_EngineDll = 0;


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
		outDemoTime = advancedfx::DemoPlaybackClock::DemoTimeFromClientTime(curTime, clientTime, current_tick, tick_interval);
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
		outTick = advancedfx::DemoPlaybackClock::DemoTickFromDemoTime(demoTime, tick_interval);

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

		double demoTime = advancedfx::DemoPlaybackClock::CurrentDemoTime(client_current_tick, interpolation_amount, tick_interval);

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
static int g_CampathSeekMode = 0;
static double g_CampathSeekScale = 0.0;
static advancedfx::DemoSeekState::PendingSeek g_CampathSeekState;

bool MirvCampathPreview_IsSeeking()
{
    return g_CampathSeekState.IsActive();
}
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
    int fromTick = -1;
    if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo() || tick < 0 ||
        !GetCurrentDemoTick(fromTick))
        return false;

    if (auto *demo = g_VEngineClient->GetDemoInfoEx())
        if (demo->GetDemoPlaybackTotalTicks() > 0)
            tick = (std::min)(tick, demo->GetDemoPlaybackTotalTicks() - 1);

    MirvCameraCollisionReset();
    g_CommandSystem.BeginTickMarkerSeek();
    advancedfx::DemoSeekState::Begin(g_CampathSeekState, fromTick, tick,
                                     g_CampathSeekMode, g_CampathSeekScale, GetTickCount());

    std::ostringstream command;
    command << "demo_timescale 1;demo_resume;demo_gototick " << tick << " 0 1";
    g_VEngineClient->ClientCmd_Unrestricted(command.str().c_str());
    return true;
}
static void CampathPreview_FinishSeek()
{
    using advancedfx::DemoSeekState::UpdateResult;

    if (!g_CampathSeekState.IsActive() || !g_VEngineClient)
        return;

    const bool demoPlaying = g_VEngineClient->IsPlayingDemo();
    int tick = -1;
    int completedTick = -1;
    UpdateResult update = UpdateResult::Pending;

    if (!demoPlaying)
    {
        update = advancedfx::DemoSeekState::Evaluate(
            g_CampathSeekState, false, false, -1, 0, completedTick);
    }
    else
    {
        if (!GetCurrentDemoTick(tick))
            return;

        update = advancedfx::DemoSeekState::Evaluate(
            g_CampathSeekState, true, true, tick, GetTickCount(), completedTick);
    }

    if (update == UpdateResult::Pending || update == UpdateResult::Inactive)
        return;

    if (update == UpdateResult::Cancelled)
    {
        advancedfx::DemoSeekState::Reset(g_CampathSeekState);
        g_CommandSystem.CancelTickMarkerSeek();
        Tier0_Warning("Camera seek did not complete; after-seek behavior was not applied.\n");
        return;
    }

    if (update == UpdateResult::TimedOut)
    {
        advancedfx::DemoSeekState::Reset(g_CampathSeekState);
        g_CommandSystem.CancelTickMarkerSeek();
        Tier0_Warning("Camera seek timed out before reaching its target.\n");
        return;
    }

    const int afterSeekMode = g_CampathSeekState.AfterSeekMode;
    const double afterSeekScale = g_CampathSeekState.AfterSeekScale;
    std::ostringstream command;
    if (afterSeekMode == 1)
        command << "demo_timescale 1;demo_pause";
    else
        command << "demo_timescale " << (afterSeekMode == 2 ? 1 : afterSeekScale)
                << ";demo_resume";

    advancedfx::DemoSeekState::Reset(g_CampathSeekState);
    g_CommandSystem.EndTickMarkerSeek(completedTick);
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

// TF2 POV recorder sound mute. The spatialization override uses the Tool Framework
// interface to retain native player entity sound positioning.
bool MirvFix_ArmRecorderSoundMute(bool enabled);
bool MirvFix_GetRecorderSoundMute();
bool MirvFix_SetRecorderSoundMute(bool enabled);
bool MirvFix_GetRecorderSoundPosition();
bool MirvFix_SetRecorderSoundPosition(bool enabled);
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
std::atomic_bool g_Tf2PovDeathcamSoundFilter{false};
std::atomic<DWORD> g_Tf2PovDeathcamSoundThread{0};
std::atomic<unsigned long long> g_Tf2DeathcamSoundsBlocked{0};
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
static_assert(offsetof(Tf2StartSoundPrefix, Sfx) == 16, "StartSoundParams_t sfx ABI");
static_assert(offsetof(Tf2StartSoundPrefix, Flags) == (sizeof(void *) == 8 ? 60 : 56),
              "StartSoundParams_t flags ABI");
static_assert(offsetof(Tf2StartSoundPrefix, Pitch) == (sizeof(void *) == 8 ? 64 : 60),
              "StartSoundParams_t pitch ABI");


struct Tf2RecorderSoundTraceSnapshot
{
	int DemoTick = -1;
	int Player = 0;
	float PlayerOrigin[3]{};
};
struct Tf2RecorderSoundTraceRecord
{
	unsigned long long ElapsedMs = 0;
	int DemoTick = -1;
	int Player = 0, Source = 0, Channel = 0;
	std::uintptr_t Sfx = 0;
	bool StaticSound = false;
	float SoundOrigin[3]{}, SoundDirection[3]{};
	bool UpdatePositions = false;
	float Volume = 0;
	int SoundLevel = 0, Flags = 0, Pitch = 0;
	float PlayerOrigin[3]{};
};
static constexpr size_t g_Tf2RecorderSoundTraceCapacity = 4096;
Tf2RecorderSoundTraceRecord g_Tf2RecorderSoundTraceRecords[g_Tf2RecorderSoundTraceCapacity];
std::mutex g_Tf2RecorderSoundTraceMutex;
std::atomic<size_t> g_Tf2RecorderSoundTraceCount{0};
std::atomic<unsigned long long> g_Tf2RecorderSoundTraceDropped{0};
std::atomic_bool g_Tf2RecorderSoundTraceEnabled{false};
std::atomic_bool g_Tf2RecorderSoundPositionEnabled{false};
std::atomic<int> g_Tf2RecorderSoundPositionPlayer{0};
std::atomic<unsigned long long> g_Tf2RecorderSoundPositioned{0};

// Native TF2 voice playback reserves five mixer channels for network voice.
// The first is CHAN_VOICE_BASE; CHAN_VOICE2 is the separate announcer channel.
static constexpr int g_Tf2ChanVoice2 = 7;
static constexpr int g_Tf2ChanVoiceBase = 8;
static constexpr int g_Tf2VoiceChannelCount = 5;
static constexpr std::uintptr_t g_Tf2VoiceChannelStride = 0xACC0;
static constexpr std::uintptr_t g_Tf2VoiceChannelProximityOffset = 0xACB0;
static constexpr int g_Tf2SoundLevelNone = 0;
static constexpr int g_Tf2SoundLevelTalking = 80;
std::atomic<std::uintptr_t> g_Tf2RecorderVoiceChannels{0};
std::atomic<unsigned long long> g_Tf2RecorderVoiceChannelsPositioned{0};
std::atomic<unsigned long long> g_Tf2RecorderAnnouncerSoundsGlobalized{0};

bool Tf2RecorderSoundPositionSpecialChannels(void *params, std::uintptr_t voiceChannels)
{
	if (!params || !g_Tf2RecorderSoundPositionEnabled.load(std::memory_order_relaxed) ||
	    g_Tf2RecorderSoundPositionPlayer.load(std::memory_order_relaxed) <= 0 ||
	    !Tf2RecorderSoundPov())
		return false;

	auto *bytes = static_cast<unsigned char *>(params);
	int channel = 0;
	std::memcpy(&channel, bytes + offsetof(Tf2StartSoundPrefix, Channel), sizeof(channel));

	if (g_Tf2ChanVoice2 == channel)
	{
		// TF2 reserves CHAN_VOICE2 for announcer dialogue. These sounds are
		// voiceovers, not speech emitted by the recorded player in the world.
		const int worldSource = 0; // SOUND_FROM_WORLD
		const bool updatePositions = false;
		const float origin[3]{};
		std::memcpy(bytes + offsetof(Tf2StartSoundPrefix, Source), &worldSource, sizeof(worldSource));
		std::memcpy(bytes + offsetof(Tf2StartSoundPrefix, SoundLevel), &g_Tf2SoundLevelNone,
		            sizeof(g_Tf2SoundLevelNone));
		std::memcpy(bytes + offsetof(Tf2StartSoundPrefix, UpdatePositions), &updatePositions,
		            sizeof(updatePositions));
		std::memcpy(bytes + offsetof(Tf2StartSoundPrefix, Origin), origin, sizeof(origin));
		g_Tf2RecorderAnnouncerSoundsGlobalized.fetch_add(1, std::memory_order_relaxed);
		return true;
	}

	if (channel < g_Tf2ChanVoiceBase || channel >= g_Tf2ChanVoiceBase + g_Tf2VoiceChannelCount ||
	    !voiceChannels)
		return false;

	const int voiceChannel = channel - g_Tf2ChanVoiceBase;
	const std::uintptr_t voiceChannelAddress =
	    voiceChannels + static_cast<std::uintptr_t>(voiceChannel) * g_Tf2VoiceChannelStride;
	int speaker = -1;
	std::memcpy(&speaker, reinterpret_cast<const void *>(voiceChannelAddress), sizeof(speaker));
	if (speaker <= 0)
		return false;

	// The engine stores the recipient-relative proximity bit on the channel.
	// Set it alongside the sound parameters so Voice_EndChannel later stops
	// the audio using the same speaker entity.
	const unsigned char proximity = 1;
	std::memcpy(reinterpret_cast<void *>(voiceChannelAddress + g_Tf2VoiceChannelProximityOffset),
	            &proximity, sizeof(proximity));

	const bool updatePositions = true;
	std::memcpy(bytes + offsetof(Tf2StartSoundPrefix, Source), &speaker, sizeof(speaker));
	std::memcpy(bytes + offsetof(Tf2StartSoundPrefix, SoundLevel), &g_Tf2SoundLevelTalking,
	            sizeof(g_Tf2SoundLevelTalking));
	std::memcpy(bytes + offsetof(Tf2StartSoundPrefix, UpdatePositions), &updatePositions,
	            sizeof(updatePositions));
	g_Tf2RecorderVoiceChannelsPositioned.fetch_add(1, std::memory_order_relaxed);
	return true;
}

bool Tf2ResolveRecorderVoiceChannels();
using Tf2ToolFrameworkInToolMode = bool(__thiscall *)(void *);
Tf2ToolFrameworkInToolMode g_Tf2OriginalToolFrameworkInToolMode = nullptr;
std::atomic<unsigned long long> g_Tf2RecorderSoundTraceStartMs{0};
std::shared_ptr<const Tf2RecorderSoundTraceSnapshot> g_Tf2RecorderSoundTraceSnapshot;
const char *g_Tf2RecorderSoundTraceStatus = "Stopped.";

bool Tf2RecorderSoundTraceUpdate()
{
	const bool tracing = g_Tf2RecorderSoundTraceEnabled.load(std::memory_order_relaxed);
	const bool positioning = g_Tf2RecorderSoundPositionEnabled.load(std::memory_order_relaxed);
	if (!tracing && !positioning)
	{
		std::atomic_store(&g_Tf2RecorderSoundTraceSnapshot,
		                  std::shared_ptr<const Tf2RecorderSoundTraceSnapshot>{});
		return false;
	}
	if (g_VEngineClient && g_VEngineClient->IsDrawingLoadingImage())
	{
		std::atomic_store(&g_Tf2RecorderSoundTraceSnapshot,
		                  std::shared_ptr<const Tf2RecorderSoundTraceSnapshot>{});
		return true; // A backward seek briefly clears the world while it reloads.
	}
	if (!Tf2RecorderSoundPov())
	{
		if (tracing)
		{
			g_Tf2RecorderSoundTraceEnabled.store(false, std::memory_order_relaxed);
			g_Tf2RecorderSoundTraceStatus = "Stopped because TF2/TF2C POV demo playback ended.";
		}
		std::atomic_store(&g_Tf2RecorderSoundTraceSnapshot,
		                  std::shared_ptr<const Tf2RecorderSoundTraceSnapshot>{});
		return false;
	}

	// Resolve the stable POV player index through HLAE's existing entity-index
	// resolver. It handles entities that do not yet have a client-tools handle.
	const int player = g_VEngineClient->GetLocalPlayer();
	float origin[3]{}, angles[3]{};
	if (player <= 0 || !Mirv_Tf2_GetEntityOriginAngles(player, origin, angles))
	{
		if (positioning)
			g_Tf2RecorderSoundPositionPlayer.store(0, std::memory_order_relaxed);
		std::atomic_store(&g_Tf2RecorderSoundTraceSnapshot,
		                  std::shared_ptr<const Tf2RecorderSoundTraceSnapshot>{});
		g_Tf2RecorderSoundTraceStatus = "Could not resolve the recorded POV player's world position.";
		return false;
	}
	auto snapshot = std::make_shared<Tf2RecorderSoundTraceSnapshot>();
	snapshot->Player = player;
	if (auto *demoInfo = g_VEngineClient->GetDemoInfoEx())
		snapshot->DemoTick = demoInfo->GetDemoPlaybackTick();
	std::memcpy(snapshot->PlayerOrigin, origin, sizeof(snapshot->PlayerOrigin));
	std::atomic_store(&g_Tf2RecorderSoundTraceSnapshot,
	                  std::shared_ptr<const Tf2RecorderSoundTraceSnapshot>(std::move(snapshot)));
	if (positioning)
		g_Tf2RecorderSoundPositionPlayer.store(player, std::memory_order_relaxed);
	return true;
}

void Tf2RecorderSoundTraceCapture(const void *params, int source, int channel, int flags)
{
	if (!params)
		return;
	auto snapshot = std::atomic_load(&g_Tf2RecorderSoundTraceSnapshot);
	if (!snapshot || snapshot->Player != source)
		return;
	const auto *bytes = static_cast<const unsigned char *>(params);
	Tf2RecorderSoundTraceRecord record{};
	record.ElapsedMs = GetTickCount64() - g_Tf2RecorderSoundTraceStartMs.load(std::memory_order_relaxed);
	record.DemoTick = snapshot->DemoTick;
	record.Player = snapshot->Player;
	record.Source = source;
	record.Channel = channel;
	std::memcpy(&record.StaticSound, bytes + offsetof(Tf2StartSoundPrefix, StaticSound), sizeof(record.StaticSound));
	std::memcpy(&record.Sfx, bytes + offsetof(Tf2StartSoundPrefix, Sfx), sizeof(record.Sfx));
	std::memcpy(record.SoundOrigin, bytes + offsetof(Tf2StartSoundPrefix, Origin), sizeof(record.SoundOrigin));
	std::memcpy(record.SoundDirection, bytes + offsetof(Tf2StartSoundPrefix, Direction), sizeof(record.SoundDirection));
	std::memcpy(&record.UpdatePositions, bytes + offsetof(Tf2StartSoundPrefix, UpdatePositions),
	            sizeof(record.UpdatePositions));
	std::memcpy(&record.Volume, bytes + offsetof(Tf2StartSoundPrefix, Volume), sizeof(record.Volume));
	std::memcpy(&record.SoundLevel, bytes + offsetof(Tf2StartSoundPrefix, SoundLevel), sizeof(record.SoundLevel));
	record.Flags = flags;
	std::memcpy(&record.Pitch, bytes + offsetof(Tf2StartSoundPrefix, Pitch), sizeof(record.Pitch));
	std::memcpy(record.PlayerOrigin, snapshot->PlayerOrigin, sizeof(record.PlayerOrigin));
	std::unique_lock<std::mutex> lock(g_Tf2RecorderSoundTraceMutex, std::try_to_lock);
	if (!lock.owns_lock())
	{
		g_Tf2RecorderSoundTraceDropped.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	if (!g_Tf2RecorderSoundTraceEnabled.load(std::memory_order_relaxed))
		return;
	const size_t index = g_Tf2RecorderSoundTraceCount.load(std::memory_order_relaxed);
	if (index >= g_Tf2RecorderSoundTraceCapacity)
	{
		g_Tf2RecorderSoundTraceDropped.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	g_Tf2RecorderSoundTraceRecords[index] = record;
	g_Tf2RecorderSoundTraceCount.store(index + 1, std::memory_order_release);
}

bool Tf2RecorderSoundTraceDump(std::string &pathOut)
{
	g_Tf2RecorderSoundTraceEnabled.store(false, std::memory_order_relaxed);
	std::atomic_store(&g_Tf2RecorderSoundTraceSnapshot,
	                  std::shared_ptr<const Tf2RecorderSoundTraceSnapshot>{});
	try
	{
		const auto path = std::filesystem::temp_directory_path() /
		                  ("hlae_demo005_pov_audio_" + std::to_string(GetTickCount64()) + ".csv");
		std::lock_guard<std::mutex> lock(g_Tf2RecorderSoundTraceMutex);
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		if (!out) return false;
		out << "sequence,elapsed_ms,demo_tick,pov_player,source,channel,sfx,static_sound,"
		       "sound_origin_x,sound_origin_y,sound_origin_z,direction_x,direction_y,direction_z,"
		       "update_positions,volume,sound_level,flags,pitch,player_origin_x,player_origin_y,player_origin_z\n";
		out << std::fixed << std::setprecision(3);
		const size_t count = g_Tf2RecorderSoundTraceCount.load(std::memory_order_acquire);
		for (size_t i = 0; i < count; ++i)
		{
			const auto &r = g_Tf2RecorderSoundTraceRecords[i];
			out << i << ',' << r.ElapsedMs << ',' << r.DemoTick << ',' << r.Player << ',' << r.Source << ','
			    << r.Channel << ",0x" << std::hex << r.Sfx << std::dec << ',' << r.StaticSound << ','
			    << r.SoundOrigin[0] << ',' << r.SoundOrigin[1] << ',' << r.SoundOrigin[2] << ','
			    << r.SoundDirection[0] << ',' << r.SoundDirection[1] << ',' << r.SoundDirection[2] << ','
			    << r.UpdatePositions << ',' << r.Volume << ',' << r.SoundLevel << ',' << r.Flags << ',' << r.Pitch
			    << ',' << r.PlayerOrigin[0] << ',' << r.PlayerOrigin[1] << ',' << r.PlayerOrigin[2] << '\n';
		}
		out.flush();
		if (!out) return false;
		pathOut = path.string();
	}
	catch (const std::exception &) { return false; }
	g_Tf2RecorderSoundTraceStatus = "Trace stopped and exported.";
	return true;
}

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
bool Tf2StartSoundIsFreezeCam(void *params)
{
	if (!params)
		return false;
	void *sfx = nullptr;
	std::memcpy(&sfx, static_cast<const char *>(params) + offsetof(Tf2StartSoundPrefix, Sfx),
	            sizeof(sfx));
	if (!sfx)
		return false;
	void **vtable = *static_cast<void ***>(sfx);
	if (!vtable || !vtable[0])
		return false;
#ifdef _WIN64
	using GetName = const char *(*)(void *);
#else
	using GetName = const char *(__thiscall *)(void *);
#endif
	const char *name = reinterpret_cast<GetName>(vtable[0])(sfx);
	return advancedfx::Tf2PovFixes::IsFreezeCamSoundName(name);
}
int __cdecl Tf2RecorderStartSound(void *params)
{
	// Convert recorded network microphone audio to native speaker-relative
	// playback, and keep TF2 announcer dialogue as a global voiceover.
	if (params && g_Tf2RecorderSoundPositionEnabled.load(std::memory_order_relaxed))
		Tf2RecorderSoundPositionSpecialChannels(
		    params, g_Tf2RecorderVoiceChannels.load(std::memory_order_acquire));

	// Exact-sample filtering is separate from recorder-owned audio mute.
	// Query demo state only on the thread that armed the POV deathcam fix.
	if (params && g_Tf2PovDeathcamSoundFilter.load(std::memory_order_relaxed) &&
	    g_Tf2PovDeathcamSoundThread.load(std::memory_order_relaxed) == GetCurrentThreadId() &&
	    Tf2RecorderSoundPov() && Tf2StartSoundIsFreezeCam(params))
	{
		g_Tf2DeathcamSoundsBlocked.fetch_add(1, std::memory_order_relaxed);
		return 0;
	}
	auto targets = std::atomic_load(&g_Tf2RecorderSoundTargets);
	const bool trace = g_Tf2RecorderSoundTraceEnabled.load(std::memory_order_relaxed);
	const bool muteArmed = g_Tf2RecorderMuteArmed.load(std::memory_order_relaxed);
	const DWORD threadId = (targets || muteArmed) ? GetCurrentThreadId() : 0;
	const bool muteCheck = targets || (muteArmed && threadId == g_Tf2RecorderSoundThread);
	if (params && (trace || muteCheck))
	{
		int source, channel, flags;
		std::memcpy(&source, static_cast<const char *>(params) + offsetof(Tf2StartSoundPrefix, Source), sizeof(source));
		std::memcpy(&channel, static_cast<const char *>(params) + offsetof(Tf2StartSoundPrefix, Channel), sizeof(channel));
		std::memcpy(&flags, static_cast<const char *>(params) + offsetof(Tf2StartSoundPrefix, Flags), sizeof(flags));
		if (trace)
			Tf2RecorderSoundTraceCapture(params, source, channel, flags);

		if (muteCheck)
		{
			// Preserve the existing recorder mute behavior unchanged.
			bool owned = targets && targets->count(source) != 0;
			if (threadId == g_Tf2RecorderSoundThread)
				owned = Tf2RecorderSoundPov() && Tf2RecorderSoundOwned(source, g_VEngineClient->GetLocalPlayer());
			const bool ambient = source == -1 && *static_cast<const unsigned char *>(params) != 0;
			if (!(flags & (4 | 32)) && !(channel >= 8 && channel < 136) && !ambient && owned)
			{
				g_Tf2RecorderSoundsBlocked.fetch_add(1, std::memory_order_relaxed);
				return 0;
			}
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
		unsigned char entry[32];
		if (!Tf2SoundCodeRead(target, entry, sizeof(entry)))
			continue;
		bool match = false;
		if (is64 && entry[0] == 0x40 && entry[1] == 0x53)
		{
			// TF2C 3.1.0 uses a compact stack allocation and preserves RBX.
			// Validate the complete early null-check path, including matching
			// stack allocation/deallocation, before accepting this call target.
			match = !std::memcmp(entry + 2, "\x48\x83\xec", 3) &&
			        !std::memcmp(entry + 6, "\x48\x83\x79\x10\x00\x48\x8b\xd9\x75", 9) &&
			        !std::memcmp(entry + 16, "\x33\xc0\x48\x83\xc4", 5) &&
			        entry[5] == entry[21] && entry[22] == 0x5b && entry[23] == 0xc3;
		}
		else if (is64 && entry[0] == 0x40 && entry[1] == 0x57)
		{
			// TF2C 3.2.8 uses a larger stack allocation and preserves RDI.
			match = !std::memcmp(entry + 2, "\x48\x81\xec", 3) &&
			        !std::memcmp(entry + 9, "\x48\x83\x79\x10\x00\x48\x8b\xf9\x75", 9) &&
			        !std::memcmp(entry + 19, "\x33\xc0\x48\x81\xc4", 5) &&
			        !std::memcmp(entry + 5, entry + 24, 4) && entry[28] == 0x5f && entry[29] == 0xc3;
		}
		else if (!is64)
		{
			match = !std::memcmp(entry, "\x55\x8b\xec\x81\xec", 5) &&
			        !std::memcmp(entry + 9, "\x56\x8b\x75\x08\x83\x7e\x10\x00\x75", 9) &&
			        !std::memcmp(entry + 19, "\x33\xc0", 2);
		}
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

bool Tf2ResolveRecorderVoiceChannels()
{
	if (g_Tf2RecorderVoiceChannels.load(std::memory_order_acquire))
		return true;

#ifdef _WIN64
	// Voice_GetChannel walks the engine's five CVoiceChannel objects using a
	// fixed stride. Resolve its two RIP-relative array bounds rather than
	// assuming an address that changes between TF2 and TF2C engine builds.
	HMODULE engineModule = GetModuleHandleW(L"engine.dll");
	if (!engineModule)
		return false;

	auto *dos = reinterpret_cast<IMAGE_DOS_HEADER *>(engineModule);
	if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x1000)
		return false;
	auto *nt = reinterpret_cast<IMAGE_NT_HEADERS64 *>(
	    reinterpret_cast<unsigned char *>(engineModule) + dos->e_lfanew);
	if (nt->Signature != IMAGE_NT_SIGNATURE ||
	    nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
	    nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
	    !nt->OptionalHeader.SizeOfImage || nt->FileHeader.NumberOfSections > 96)
		return false;

	const std::uintptr_t moduleStart = reinterpret_cast<std::uintptr_t>(engineModule);
	const std::uintptr_t moduleEnd = moduleStart + nt->OptionalHeader.SizeOfImage;
	std::uintptr_t resolved = 0;
	const IMAGE_SECTION_HEADER *sections = IMAGE_FIRST_SECTION(nt);
	for (unsigned sectionIndex = 0; sectionIndex < nt->FileHeader.NumberOfSections; ++sectionIndex)
	{
		const auto &section = sections[sectionIndex];
		if (0 != std::memcmp(section.Name, ".text", 5))
			continue;
		const std::size_t textSize = section.Misc.VirtualSize
		                                 ? section.Misc.VirtualSize
		                                 : section.SizeOfRawData;
		if (!textSize || section.VirtualAddress >= nt->OptionalHeader.SizeOfImage ||
		    textSize > nt->OptionalHeader.SizeOfImage - section.VirtualAddress)
			return false;

		const auto *text = reinterpret_cast<const unsigned char *>(moduleStart + section.VirtualAddress);
		// 42-byte Voice_GetChannel loop. The two disp32 operands are the
		// channel-array start and end; short conditional-branch displacements
		// intentionally remain wildcards.
		for (std::size_t offset = 0; offset + 42 <= textSize; ++offset)
		{
			const unsigned char *code = text + offset;
			if (code[0] != 0x33 || code[1] != 0xD2 ||
			    0 != std::memcmp(code + 2, "\x48\x8D\x05", 3) ||
			    0 != std::memcmp(code + 9, "\x4C\x8D\x05", 3) ||
			    0 != std::memcmp(code + 16, "\x39\x08\x74", 3) ||
			    0 != std::memcmp(code + 20, "\xFF\xC2\x48\x05\xC0\xAC\x00\x00\x49\x3B\xC0\x7C", 12) ||
			    code[33] != 0xB8 || 0 != std::memcmp(code + 34, "\xFF\xFF\xFF\xFF", 4) ||
			    0 != std::memcmp(code + 38, "\xC3\x8B\xC2\xC3", 4))
				continue;

			std::int32_t startDisplacement = 0, endDisplacement = 0;
			std::memcpy(&startDisplacement, code + 5, sizeof(startDisplacement));
			std::memcpy(&endDisplacement, code + 12, sizeof(endDisplacement));
			const std::uintptr_t codeAddress = reinterpret_cast<std::uintptr_t>(code);
			const std::uintptr_t arrayStart =
			    static_cast<std::uintptr_t>(static_cast<std::intptr_t>(codeAddress + 9) + startDisplacement);
			const std::uintptr_t arrayEnd =
			    static_cast<std::uintptr_t>(static_cast<std::intptr_t>(codeAddress + 16) + endDisplacement);
			if (arrayStart < moduleStart || arrayEnd > moduleEnd || arrayEnd < arrayStart ||
			    arrayEnd - arrayStart != g_Tf2VoiceChannelCount * g_Tf2VoiceChannelStride ||
			    (arrayStart & (alignof(void *) - 1)) != 0)
				continue;
			if (resolved)
				return false; // Ambiguous function match: do not guess.
			resolved = arrayStart;
		}
	}
	if (!resolved)
		return false;
	g_Tf2RecorderVoiceChannels.store(resolved, std::memory_order_release);
	return true;
#else
	// The native voice-channel array layout has only been verified for x64
	// TF2/TF2C engine builds. Keep ordinary POV sound positioning available
	// on x86, but do not attempt an unverified microphone-channel rewrite.
	return true;
#endif
}

// End platform-specific recorder sound resolver.

// The engine deliberately spatializes its current view entity as 2D unless
// Tool Framework reports tool mode. Reuse that native path instead of
// inventing a synthetic sound source: GetSoundSpatialization then sees the
// real player entity and can apply its normal rules (including mouth attachments).
//
// IToolFrameworkInternal::InToolMode is vtable slot 38 in
// VTOOLFRAMEWORKVERSION002: five IAppSystem slots followed by 33 framework slots.
bool __fastcall Tf2RecorderToolFrameworkInToolMode(void *self, void *)
{
	if (g_Tf2RecorderSoundPositionEnabled.load(std::memory_order_relaxed) &&
	    g_Tf2RecorderSoundPositionPlayer.load(std::memory_order_relaxed) > 0)
	{
		g_Tf2RecorderSoundPositioned.fetch_add(1, std::memory_order_relaxed);
		return true;
	}
	return g_Tf2OriginalToolFrameworkInToolMode
		       ? g_Tf2OriginalToolFrameworkInToolMode(self)
		       : false;
}

bool Tf2InstallRecorderSoundToolModeHook()
{
	if (g_Tf2OriginalToolFrameworkInToolMode)
		return true;
	if (!g_AppSystemFactory)
		return false;
	void *toolFramework = g_AppSystemFactory("VTOOLFRAMEWORKVERSION002", nullptr);
	if (!toolFramework)
		return false;
	void **vtable = *static_cast<void ***>(toolFramework);
	static constexpr size_t inToolModeIndex = 38;
	if (!vtable || !vtable[inToolModeIndex])
		return false;

	g_Tf2OriginalToolFrameworkInToolMode =
	    reinterpret_cast<Tf2ToolFrameworkInToolMode>(vtable[inToolModeIndex]);
	LONG error = DetourTransactionBegin();
	if (error == NO_ERROR)
	{
		error = DetourUpdateThread(GetCurrentThread());
		if (error == NO_ERROR)
			error = DetourAttach(reinterpret_cast<PVOID *>(&g_Tf2OriginalToolFrameworkInToolMode),
			                     reinterpret_cast<PVOID>(Tf2RecorderToolFrameworkInToolMode));
		if (error == NO_ERROR)
			error = DetourTransactionCommit();
		else
			DetourTransactionAbort();
	}
	if (error != NO_ERROR)
		g_Tf2OriginalToolFrameworkInToolMode = nullptr;
	return error == NO_ERROR;
}


bool MirvFix_SetRecorderSoundTrace(bool enabled)
{
	if (!enabled)
	{
		g_Tf2RecorderSoundTraceEnabled.store(false, std::memory_order_relaxed);
		std::atomic_store(&g_Tf2RecorderSoundTraceSnapshot,
		                  std::shared_ptr<const Tf2RecorderSoundTraceSnapshot>{});
		g_Tf2RecorderSoundTraceStatus = "Stopped; captured samples remain available for export.";
		return true;
	}
	if (g_Tf2RecorderSoundTraceEnabled.load(std::memory_order_relaxed))
		return true;
	if (!Tf2RecorderSoundPov())
	{
		g_Tf2RecorderSoundTraceStatus = "Requires a playing TF2/TF2C POV demo; live play and STV are unsupported.";
		return false;
	}
	void *sound = g_AppSystemFactory ? g_AppSystemFactory("IEngineSoundClient003", nullptr) : nullptr;
	if (!sound || !Tf2InstallRecorderSoundHook(sound))
	{
		g_Tf2RecorderSoundTraceStatus = "Pre-playback sound hook unavailable; diagnostic trace not started.";
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(g_Tf2RecorderSoundTraceMutex);
		g_Tf2RecorderSoundTraceCount.store(0, std::memory_order_relaxed);
		g_Tf2RecorderSoundTraceDropped.store(0, std::memory_order_relaxed);
	}
	g_Tf2RecorderSoundTraceStartMs.store(GetTickCount64(), std::memory_order_relaxed);
	g_Tf2RecorderSoundTraceEnabled.store(true, std::memory_order_relaxed);
	if (!Tf2RecorderSoundTraceUpdate())
	{
		g_Tf2RecorderSoundTraceEnabled.store(false, std::memory_order_relaxed);
		return false;
	}
	g_Tf2RecorderSoundTraceStatus =
	    "Recording sound starts from the POV player's entity index; playback and listener are unchanged.";
	return true;
}
bool Tf2SetRecorderSoundPosition(bool enabled)
{
	if (!enabled)
	{
		g_Tf2RecorderSoundPositionEnabled.store(false, std::memory_order_relaxed);
		g_Tf2RecorderSoundPositionPlayer.store(0, std::memory_order_relaxed);
		if (!g_Tf2RecorderSoundTraceEnabled.load(std::memory_order_relaxed))
		{
			std::atomic_store(&g_Tf2RecorderSoundTraceSnapshot,
			                  std::shared_ptr<const Tf2RecorderSoundTraceSnapshot>{});
			g_Tf2RecorderSoundTraceStatus =
			    "Position override disabled; native entity spatialization restored.";
		}
		return true;
	}
	if (g_Tf2RecorderSoundPositionEnabled.load(std::memory_order_relaxed))
		return true;
	if (!Tf2RecorderSoundPov())
	{
		g_Tf2RecorderSoundTraceStatus = "Position override requires a playing TF2/TF2C POV demo.";
		return false;
	}
	if (!Tf2InstallRecorderSoundToolModeHook())
	{
		g_Tf2RecorderSoundTraceStatus =
		    "Tool Framework spatialization hook unavailable; native sound parameters left unchanged.";
		return false;
	}
	void *sound = g_AppSystemFactory ? g_AppSystemFactory("IEngineSoundClient003", nullptr) : nullptr;
	if (!sound || !Tf2InstallRecorderSoundHook(sound))
	{
		g_Tf2RecorderSoundTraceStatus =
		    "Native sound-start hook unavailable; recorder positioning was not enabled.";
		return false;
	}
	if (!Tf2ResolveRecorderVoiceChannels())
	{
		g_Tf2RecorderSoundTraceStatus =
		    "TF2/TF2C voice-channel layout could not be resolved; recorder positioning was not enabled.";
		return false;
	}
	// Switching to World-space restores any prior mute and disables its
	// pre-playback filter before native Tool Framework spatialization takes over.
	MirvFix_ArmRecorderSoundMute(false);
	if (MirvFix_GetRecorderSoundMute())
		MirvFix_SetRecorderSoundMute(false);
	g_Tf2RecorderSoundPositioned.store(0, std::memory_order_relaxed);
	g_Tf2RecorderVoiceChannelsPositioned.store(0, std::memory_order_relaxed);
	g_Tf2RecorderAnnouncerSoundsGlobalized.store(0, std::memory_order_relaxed);
	g_Tf2RecorderSoundPositionEnabled.store(true, std::memory_order_relaxed);
	if (!Tf2RecorderSoundTraceUpdate())
	{
		g_Tf2RecorderSoundPositionEnabled.store(false, std::memory_order_relaxed);
		g_Tf2RecorderSoundPositionPlayer.store(0, std::memory_order_relaxed);
		std::atomic_store(&g_Tf2RecorderSoundTraceSnapshot,
		                  std::shared_ptr<const Tf2RecorderSoundTraceSnapshot>{});
		return false;
	}
	if (g_Tf2RecorderVoiceChannels.load(std::memory_order_acquire))
		g_Tf2RecorderSoundTraceStatus =
		    "Native player spatialization enabled; microphone voices use their speaker entities and announcer dialogue stays global.";
	else
		g_Tf2RecorderSoundTraceStatus =
		    "Native player spatialization enabled; announcer dialogue stays global. Speaker-relative microphone voice is unavailable on this engine build.";
	return true;
}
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
bool MirvFix_GetRecorderSoundPosition()
{
	return g_Tf2RecorderSoundPositionEnabled.load(std::memory_order_relaxed);
}
bool MirvFix_SetRecorderSoundPosition(bool enabled)
{
	return Tf2SetRecorderSoundPosition(enabled);
}
bool MirvFix_ArmRecorderSoundMute(bool enabled)
{
	if (enabled && MirvFix_GetRecorderSoundPosition())
		MirvFix_SetRecorderSoundPosition(false);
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
	if (MirvFix_GetRecorderSoundPosition())
		MirvFix_SetRecorderSoundPosition(false);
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
	Tf2RecorderSoundTraceUpdate();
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
	// Refresh the POV player's entity snapshot while tracing or native spatialization is active.
	if (g_Tf2RecorderSoundTraceEnabled.load(std::memory_order_relaxed) ||
	    g_Tf2RecorderSoundPositionEnabled.load(std::memory_order_relaxed))
		Tf2RecorderSoundTraceUpdate();
	// Stop diagnostics when POV playback ends, but defer through seek loading.
	if (g_Tf2RecorderSoundTraceEnabled.load(std::memory_order_relaxed) &&
	    (!g_VEngineClient || !g_VEngineClient->IsDrawingLoadingImage()) && !Tf2RecorderSoundPov())
		MirvFix_SetRecorderSoundTrace(false);
	if ((!g_VEngineClient || !g_VEngineClient->IsDrawingLoadingImage()) && !Tf2RecorderSoundPov())
		g_Tf2RecorderSoundPositionPlayer.store(0, std::memory_order_relaxed);
	Tf2PovScreenOverlayUpdate();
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
	// Keep the fix limited to local TF2/TF2C POV deathcam/freezecam transitions.
	const bool supportedGame =
		g_SourceSdkVer == SourceSdkVer_TF2 || g_SourceSdkVer == SourceSdkVer_TF2Classified;
	const bool localPlayer =
		g_VEngineClient && data && data->ObjectId > 0 &&
		data->ObjectId == g_VEngineClient->GetLocalPlayer();
	if (g_Tf2PovDeathcam && data && data->Prop && data->Prop->Name &&
	    !std::strcmp(data->Prop->Name, "m_iObserverMode") &&
	    advancedfx::Tf2PovFixes::ShouldSuppressDeathcam(
		    supportedGame, g_VEngineClient && g_VEngineClient->IsPlayingDemo(),
		    g_VEngineClient && g_VEngineClient->IsHLTV(), localPlayer, data->Value.Int))
	{
		auto replacement = *data;
		replacement.Value.Int = advancedfx::Tf2PovFixes::RoamingObserverMode;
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
	int Life = -1, Effects = -1, Team = -1, MoveParent = -1, CollisionGroup = -1;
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
			if (prop.Type != 0)
				continue;
			if (fields.Life < 0 && !std::strcmp(prop.Name, "m_lifeState"))
				fields.Life = offset + prop.Offset;
			if (fields.Effects < 0 && !std::strcmp(prop.Name, "m_fEffects"))
				fields.Effects = offset + prop.Offset;
			if (fields.Team < 0 && !std::strcmp(prop.Name, "m_iTeamNum"))
				fields.Team = offset + prop.Offset;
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
	Tf2PovScreenOverlayInstall();
}
bool MirvFix_SetPovScreenOverlay(bool enabled)
{
	Tf2PovScreenOverlaySetEnabled(enabled);
	return true;
}
bool MirvFix_GetPovScreenOverlay()
{
	return Tf2PovScreenOverlayEnabled();
}
bool MirvFix_PovScreenOverlayAvailable()
{
	return Tf2PovScreenOverlayAvailable();
}
bool MirvFix_GetPovDeathcam()
{
	return g_Tf2PovDeathcam;
}
bool MirvFix_SetPovDeathcam(bool enabled)
{
	if (!enabled)
	{
		g_Tf2PovDeathcamSoundFilter.store(false, std::memory_order_release);
		g_Tf2PovDeathcamSoundThread.store(0, std::memory_order_relaxed);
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
	// Reuse the TF2/TF2C StartSound hook used by recorder sound mute.
	// Keep the observer-mode fix usable if this build cannot resolve that hook.
	bool soundHookAvailable = g_Tf2StartSound != nullptr;
	if (!soundHookAvailable)
	{
		void *sound = g_AppSystemFactory ? g_AppSystemFactory("IEngineSoundClient003", nullptr) : nullptr;
		soundHookAvailable = sound && Tf2InstallRecorderSoundHook(sound);
	}
	if (!g_Tf2PovDeathcam)
	{
		g_Tf2DeathcamBlocked = 0;
		g_Tf2DeathcamSoundsBlocked.store(0, std::memory_order_relaxed);
	}
	g_Tf2PovDeathcamSoundThread.store(
		soundHookAvailable ? GetCurrentThreadId() : 0, std::memory_order_relaxed);
	g_Tf2PovDeathcamSoundFilter.store(soundHookAvailable, std::memory_order_release);
	g_Tf2PovDeathcam = true;
	if (!soundHookAvailable)
		Tier0_Warning("POV deathcam: visual suppression is enabled, but the engine sound-start hook is unavailable; the FreezeCam zoom sample will remain audible.\n");
	return true;
}
// End TF2 POV deathcam control.

#include "Tf2PovSpectate.inl"
#include "Tf2SniperPov.inl"


bool MirvFix_GetSniperPov()
{
	return Tf2SniperPov_GetEnabled();
}

bool MirvFix_SetSniperPov(bool enabled)
{
	return Tf2SniperPov_SetEnabled(enabled);
}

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
	std::string Key, Map, Error;
	int Ticks = 0;
	bool Valid = false;
};

// TF2's Source 1 filesystem exposes VFileSystem022. IFileSystem derives from
// IAppSystem first and IBaseFileSystem second; keep that base order and the
// leading IBaseFileSystem virtual slots aligned with tf2_src/public/filesystem.h.
// Only the operations needed for demo identity are declared here.
class RepairBaseFileSystem_TF2
{
public:
	virtual int Read(void *output, int size, void *file) = 0;
	virtual int Write(const void *input, int size, void *file) = 0;
	virtual void *Open(const char *fileName, const char *options, const char *pathId = nullptr) = 0;
	virtual void Close(void *file) = 0;
	virtual void Seek(void *file, int position, int seekType) = 0;
	virtual unsigned int Tell(void *file) = 0;
	virtual unsigned int Size(void *file) = 0;
};

class RepairFileSystem_TF2 : public SOURCESDK::IAppSystem, public RepairBaseFileSystem_TF2
{
};

RepairDemoIdentity ReadRepairDemoIdentity(const char *name)
{
	RepairDemoIdentity result;
	if (!name || !*name)
	{
		result.Error = "Choose the .dem file currently playing.";
		return result;
	}

	std::string fileName(name);
	if (!std::filesystem::path(fileName).has_extension())
		fileName += ".dem";

	if (!g_AppSystemFactory)
	{
		result.Error = "The engine filesystem is unavailable.";
		return result;
	}

	auto fileSystem = reinterpret_cast<RepairFileSystem_TF2 *>(
	    g_AppSystemFactory("VFileSystem022", nullptr));
	if (!fileSystem)
	{
		result.Error = "Could not access the TF2 engine filesystem (VFileSystem022).";
		return result;
	}

	// A null path ID searches every mounted Source filesystem path. Do not
	// prepend GetGameDirectory() here: the engine's own search paths resolve
	// the same virtual path that playdemo uses.
	void *handle = fileSystem->Open(fileName.c_str(), "rb", nullptr);
	if (!handle)
	{
		result.Error = "The selected demo could not be opened through the engine filesystem.";
		return result;
	}

	struct FileHandleGuard
	{
		RepairFileSystem_TF2 *FileSystem;
		void *Handle;
		~FileHandleGuard()
		{
			if (Handle)
				FileSystem->Close(Handle);
		}
	} handleGuard{fileSystem, handle};

	unsigned char header[1072];
	const int headerSize = static_cast<int>(sizeof(header));
	const int bytesRead = fileSystem->Read(header, headerSize, handle);
	if (bytesRead != headerSize)
	{
		result.Error = "The engine filesystem returned only " + std::to_string(bytesRead) +
		               " of 1072 demo-header bytes.";
		return result;
	}

	if (0 != std::memcmp(header, "HL2DEMO\0", 8))
	{
		result.Error = "The selected file does not contain a Source demo header.";
		return result;
	}

	auto integer = [&](int at) {
		return uint32_t(header[at]) | uint32_t(header[at + 1]) << 8 | uint32_t(header[at + 2]) << 16 |
		       uint32_t(header[at + 3]) << 24;
	};
	const uint32_t protocolVersion = integer(8);
	const uint32_t playbackTicks = integer(1060);
	if (protocolVersion != 3 || playbackTicks > INT_MAX)
	{
		result.Error = "The selected file uses an unsupported Source demo header.";
		return result;
	}

	unsigned long long hash = 14695981039346656037ull;
	for (auto byte : header)
	{
		hash ^= byte;
		hash *= 1099511628211ull;
	}

	// Normalize the key only; the demo itself was opened through IFileSystem.
	// This preserves a stable identity for the relative playdemo paths used by
	// TF2 while avoiding OS filesystem access for the actual header read.
	std::filesystem::path keyFile(fileName);
	if (keyFile.is_relative())
	{
		auto directory = g_VEngineClient ? g_VEngineClient->GetGameDirectory() : nullptr;
		if (directory && *directory)
			keyFile = std::filesystem::path(directory) / keyFile;
	}
	const auto keyPath = keyFile.lexically_normal().generic_u8string();
	const auto fileSize = fileSystem->Size(handle);

	result.Key = keyPath + "|" + std::to_string(fileSize) + "|" + std::to_string(hash);
	result.Map.assign(reinterpret_cast<char *>(header + 536), 260);
	auto end = result.Map.find('\0');
	if (end != std::string::npos)
		result.Map.resize(end);
	result.Ticks = int(playbackTicks);
	result.Valid = true;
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
			auto identity = ReadRepairDemoIdentity(name);
			if (identity.Valid && identity.Key == g_RepairDemo)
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
		auto identity = ReadRepairDemoIdentity(name);
		if (!identity.Valid)
		{
			g_RepairStatus = identity.Error;
			return;
		}
		BindRepairDemoIdentity(identity);
	}
	catch (const std::exception &e)
	{
		// Keep unexpected filesystem/path failures from escaping the engine callback.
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
		if (!file.Valid)
			throw std::runtime_error(file.Error);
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
		if (!_stricmp(cmd1, "sniperPov"))
		{
			if (argc == 3 && (!std::strcmp(args->ArgV(2), "1") || !std::strcmp(args->ArgV(2), "0")))
			{
				const bool enabled = args->ArgV(2)[0] == '1';
				MirvFix_SetSniperPov(enabled);
				AfxHookSource::CameraOverlay::RememberDemoFixPreference(
					AfxHookSource::CameraOverlay::DemoFixPreference::SniperPov, enabled);
			}
			else if (argc != 2 && !(argc == 3 && !_stricmp(args->ArgV(2), "status")))
			{
				Tier0_Msg("Usage: mirv_fix sniperPov 0|1|status\n");
				return;
			}
			Tier0_Msg("Sniper scoped world-model fix: %s.\n",
				MirvFix_GetSniperPov() ? "enabled" : "disabled");
			Tier0_Msg("TF2/TF2C demo playback only; keeps the recorded local Sniper and owned wearables visible while scoped. Live play and HLTV are unaffected.\n");
			return;
		}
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
			if (argc >= 3 && !_stricmp(args->ArgV(2), "mode"))
			{
				if (argc == 4)
				{
					const char *modeArg = args->ArgV(3);
					if (!_stricmp(modeArg, "default"))
						AfxHookSource::CameraOverlay::RememberDemoFixPreference(
						    AfxHookSource::CameraOverlay::DemoFixPreference::RecorderSoundMode,
						    static_cast<double>(AfxHookSource::CameraOverlay::RecorderSoundMode::Default));
					else if (!_stricmp(modeArg, "worldspace") || !_stricmp(modeArg, "world-space"))
						AfxHookSource::CameraOverlay::RememberDemoFixPreference(
						    AfxHookSource::CameraOverlay::DemoFixPreference::RecorderSoundMode,
						    static_cast<double>(AfxHookSource::CameraOverlay::RecorderSoundMode::WorldSpace));
					else if (!_stricmp(modeArg, "muted"))
						AfxHookSource::CameraOverlay::RememberDemoFixPreference(
						    AfxHookSource::CameraOverlay::DemoFixPreference::RecorderSoundMode,
						    static_cast<double>(AfxHookSource::CameraOverlay::RecorderSoundMode::Muted));
					else if (_stricmp(modeArg, "status"))
					{
						Tier0_Warning("Usage: mirv_fix recorderSounds mode default|worldspace|muted|status\n");
						return;
					}
				}
				else if (argc != 3)
				{
					Tier0_Warning("Usage: mirv_fix recorderSounds mode default|worldspace|muted|status\n");
					return;
				}
				const auto mode = AfxHookSource::CameraOverlay::GetRecorderSoundMode();
				const char *name = mode == AfxHookSource::CameraOverlay::RecorderSoundMode::WorldSpace ? "world-space" :
				                   mode == AfxHookSource::CameraOverlay::RecorderSoundMode::Muted ? "muted" : "default";
				Tier0_Msg("POV recorder audio mode: %s.\n", name);
				if (mode == AfxHookSource::CameraOverlay::RecorderSoundMode::WorldSpace)
					Tier0_Msg("Native spatialization: %s; Tool-mode queries: %llu. %s\n",
					          MirvFix_GetRecorderSoundPosition() ? "active" : "saved; waiting for POV playback",
					          g_Tf2RecorderSoundPositioned.load(), g_Tf2RecorderSoundTraceStatus);
				else if (mode == AfxHookSource::CameraOverlay::RecorderSoundMode::Muted)
					Tier0_Msg("Recorder mute: %s. %s\n",
					          MirvFix_GetRecorderSoundMute() ? "active" : "saved; waiting for POV playback",
					          MirvFix_RecorderSoundStatus());
				return;
			}
			// Backward-compatible alias: position 1 selects World-space; 0 selects Default.
			if (argc >= 3 && !_stricmp(args->ArgV(2), "position"))
			{
				if (argc == 4 && (!std::strcmp(args->ArgV(3), "0") || !std::strcmp(args->ArgV(3), "1")))
				{
					const auto currentMode = AfxHookSource::CameraOverlay::GetRecorderSoundMode();
					// The old position switch only controlled positioning. Turning it
					// off must not also cancel a previously selected Muted mode.
					if (!std::strcmp(args->ArgV(3), "1") ||
					    currentMode == AfxHookSource::CameraOverlay::RecorderSoundMode::WorldSpace)
						AfxHookSource::CameraOverlay::RememberDemoFixPreference(
						    AfxHookSource::CameraOverlay::DemoFixPreference::RecorderSoundMode,
						    static_cast<double>(!std::strcmp(args->ArgV(3), "1")
						        ? AfxHookSource::CameraOverlay::RecorderSoundMode::WorldSpace
						        : AfxHookSource::CameraOverlay::RecorderSoundMode::Default));
				}
				else if (argc != 3 && !(argc == 4 && !_stricmp(args->ArgV(3), "status")))
				{
					Tier0_Warning("Usage: mirv_fix recorderSounds position 1|0|status\n");
					return;
				}
				const auto mode = AfxHookSource::CameraOverlay::GetRecorderSoundMode();
				Tier0_Msg("POV recorder audio mode: %s; Tool-mode queries: %llu. %s\n",
				          mode == AfxHookSource::CameraOverlay::RecorderSoundMode::WorldSpace ? "world-space" :
				          mode == AfxHookSource::CameraOverlay::RecorderSoundMode::Muted ? "muted" : "default",
				          g_Tf2RecorderSoundPositioned.load(), g_Tf2RecorderSoundTraceStatus);
				return;
			}
			if (argc >= 3 && !_stricmp(args->ArgV(2), "trace"))
			{
				if (argc == 4 && (!std::strcmp(args->ArgV(3), "0") || !std::strcmp(args->ArgV(3), "1")))
				{
					if (!MirvFix_SetRecorderSoundTrace(!std::strcmp(args->ArgV(3), "1")))
						Tier0_Warning("Recorder sound trace not started: %s\n", g_Tf2RecorderSoundTraceStatus);
					else
						Tier0_Msg("Recorder sound trace: %s; captured %zu/%zu; dropped %llu. %s\n",
						          g_Tf2RecorderSoundTraceEnabled.load() ? "recording" : "stopped",
						          g_Tf2RecorderSoundTraceCount.load(), g_Tf2RecorderSoundTraceCapacity,
						          g_Tf2RecorderSoundTraceDropped.load(), g_Tf2RecorderSoundTraceStatus);
				}
				else if (argc == 4 && !_stricmp(args->ArgV(3), "dump"))
				{
					std::string tracePath;
					if (Tf2RecorderSoundTraceDump(tracePath))
						Tier0_Msg("Recorder sound trace saved to: %s\n", tracePath.c_str());
					else
						Tier0_Warning("Could not export recorder sound trace. %s\n", g_Tf2RecorderSoundTraceStatus);
				}
				else if (argc == 3 || (argc == 4 && !_stricmp(args->ArgV(3), "status")))
				{
					Tier0_Msg("Recorder sound trace: %s; captured %zu/%zu; dropped %llu. %s\n",
					          g_Tf2RecorderSoundTraceEnabled.load() ? "recording" : "stopped",
					          g_Tf2RecorderSoundTraceCount.load(), g_Tf2RecorderSoundTraceCapacity,
					          g_Tf2RecorderSoundTraceDropped.load(), g_Tf2RecorderSoundTraceStatus);
				}
				else
					Tier0_Warning("Usage: mirv_fix recorderSounds trace 1|0|status|dump\n");
				return;
			}
			// Legacy root alias: 0 selects Muted; 1 only restores it, leaving World-space alone.
			if (argc == 3 && !std::strcmp(args->ArgV(2), "0"))
				AfxHookSource::CameraOverlay::RememberDemoFixPreference(
				    AfxHookSource::CameraOverlay::DemoFixPreference::RecorderSoundMode,
				    static_cast<double>(AfxHookSource::CameraOverlay::RecorderSoundMode::Muted));
			else if (argc == 3 && !std::strcmp(args->ArgV(2), "1"))
			{
				if (AfxHookSource::CameraOverlay::GetRecorderSoundMode() ==
				    AfxHookSource::CameraOverlay::RecorderSoundMode::Muted)
					AfxHookSource::CameraOverlay::RememberDemoFixPreference(
					    AfxHookSource::CameraOverlay::DemoFixPreference::RecorderSoundMode,
					    static_cast<double>(AfxHookSource::CameraOverlay::RecorderSoundMode::Default));
			}
			else if (argc != 2 && !(argc == 3 && !_stricmp(args->ArgV(2), "status")))
			{
				Tier0_Warning("Usage: mirv_fix recorderSounds mode default|worldspace|muted|status\n");
				return;
			}
			const auto mode = AfxHookSource::CameraOverlay::GetRecorderSoundMode();
			Tier0_Msg("POV recorder audio mode: %s; muted sounds: %zu; blocked starts: %llu. %s\n",
				mode == AfxHookSource::CameraOverlay::RecorderSoundMode::WorldSpace ? "world-space" :
				mode == AfxHookSource::CameraOverlay::RecorderSoundMode::Muted ? "muted" : "default",
				g_Tf2MutedSounds.size(),
				static_cast<unsigned long long>(g_Tf2RecorderSoundsBlocked.load()),
				MirvFix_RecorderSoundStatus());
			Tier0_Msg(
				"Available POV player audio modes:\n"
				"  mirv_fix recorderSounds mode default     - Leave audio unchanged.\n"
				"  mirv_fix recorderSounds mode worldspace  - Use native POV-player spatialization.\n"
				"  mirv_fix recorderSounds mode muted       - Mute recorder and owned-weapon sounds.\n"
				"  mirv_fix recorderSounds mode status      - Show the selected mode.\n"
				"Legacy aliases: position 1|0|status; recorderSounds 0|1|status.\n"
				"Trace: mirv_fix recorderSounds trace 1|0|status|dump.\n"
				"These settings apply to TF2/TF2C POV demo playback.\n");
			return;
		}
		// End TF2 recorder sound command.
		// TF2 POV deathcam command.
		if (!_stricmp(cmd1, "povDeathcam"))
		{
			if (argc == 3 && (!std::strcmp(args->ArgV(2), "0") || !std::strcmp(args->ArgV(2), "1")))
			{
				if (!MirvFix_SetPovDeathcam(!std::strcmp(args->ArgV(2), "1")))
					Tier0_Warning("POV deathcam fix unavailable: requires TF2/TF2C VClient017 observer receive tables and the observer proxy hook.\n");
				else
					AfxHookSource::CameraOverlay::RememberDemoFixPreference(
					    AfxHookSource::CameraOverlay::DemoFixPreference::Deathcam,
					    !std::strcmp(args->ArgV(2), "1"));
			}
			else if (argc != 2 && !(argc == 3 && !_stricmp(args->ArgV(2), "status")))
				Tier0_Warning("Usage: mirv_fix povDeathcam 0|1|status\n");
			Tier0_Msg("POV deathcam suppression: %s; observer proxy %s; sound filter %s; blocked observer updates %u; blocked FreezeCam sounds %llu.\n",
				g_Tf2PovDeathcam ? "enabled" : "disabled",
				g_Tf2ObserverProxy ? "installed" : "not installed",
				g_Tf2PovDeathcamSoundFilter.load(std::memory_order_relaxed) ? "active" : "unavailable", g_Tf2DeathcamBlocked,
				g_Tf2DeathcamSoundsBlocked.load(std::memory_order_relaxed));
			Tier0_Msg("Enable before death. Local TF2/TF2C POV death and freeze-cam modes are prevented; the FreezeCam zoom sample is filtered as well. Live play and STV pass through. If already frozen, seek before death after enabling.\n");
			return;
		}
		// End TF2 POV deathcam command.

		if (!_stricmp(cmd1, "povScreenOverlay"))
		{
			if (argc == 3 && (!std::strcmp(args->ArgV(2), "0") || !std::strcmp(args->ArgV(2), "1")))
			{
				const bool enabled = args->ArgV(2)[0] == '1';
				MirvFix_SetPovScreenOverlay(enabled);
				AfxHookSource::CameraOverlay::RememberDemoFixPreference(
					AfxHookSource::CameraOverlay::DemoFixPreference::PovScreenOverlay, enabled);
			}
			else if (argc != 2 && !(argc == 3 && !_stricmp(args->ArgV(2), "status")))
			{
				Tier0_Msg("Usage: mirv_fix povScreenOverlay 0|1|status\n");
				return;
			}
			Tier0_Msg("POV screen-effect isolation: %s; render hooks: %s; screen-overlay material: %s.\n",
				MirvFix_GetPovScreenOverlay() ? "enabled" : "disabled",
				MirvFix_PovScreenOverlayAvailable() ? "installed" : "unavailable",
				g_Tf2ScreenOverlaySuppressed ? "suppressed" : "visible");
			Tier0_Msg("%s\n", Tf2PovScreenOverlayStatus());
			return;
		}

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
			  "mirv_fix povDeathcam [...] - Prevent the POV deathcam in TF2/TF2C demos.\n"
			  "mirv_fix povScreenOverlay 0|1|status - Toggle player-condition screen effects during POV camera modes.\n"
			  "mirv_fix sniperPov [...] - Keep the recorded local Sniper and owned wearables visible while scoped in TF2/TF2C POV demos.\n"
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
CON_COMMAND(mirv_timescale, "Global demo playback speed and pitch")
{
    const char *op=args->ArgC()==2?args->ArgV(1):"status";
    if(args->ArgC()==2&&!_stricmp(op,"scan")){
        MirvTime_ScanTf2Cinematic();
        return;
    }
    if(args->ArgC()==2&&(!_stricmp(op,"enable")||!_stricmp(op,"off"))){
        const bool enable=!_stricmp(op,"enable");
        if(!MirvTime_SetTf2CinematicEnabled(enable))Tier0_Warning("Global demo playback speed transition declined.\n");
        else if(!enable&&g_VEngineClient&&g_VEngineClient->IsPlayingDemo())g_VEngineClient->ClientCmd_Unrestricted("demo_timescale 1");
    }else if(args->ArgC()==2&&_stricmp(op,"status")){
        char *end=nullptr;errno=0;const double speed=std::strtod(op,&end);
        if(end==op||*end||errno==ERANGE||!advancedfx::CinematicTimescale::ValidSpeed(speed)){
            Tier0_Warning("mirv_timescale <0 or 0.05..8>|enable|off|status|scan\n");return;
        }
        if(!g_VEngineClient||!g_VEngineClient->IsPlayingDemo()||g_VEngineClient->IsSkippingDemo()||
           (!MirvTime_Tf2CinematicEnabled()&&!MirvTime_SetTf2CinematicEnabled(true))){
            Tier0_Warning("Global demo playback speed unavailable: %s\n",MirvTime_Tf2CinematicStatus());return;
        }
        char command[80];std::snprintf(command,sizeof(command),"demo_timescale %.7g",speed);
        g_VEngineClient->ClientCmd_Unrestricted(command);
    }
    auto *demo=g_VEngineClient&&g_VEngineClient->IsPlayingDemo()?g_VEngineClient->GetDemoInfoEx():nullptr;
    Tier0_Msg("mirv_timescale <0 or 0.05..8>|enable|off|status|scan. %s\n",MirvTime_Tf2CinematicStatus());
    if(demo)Tier0_Msg("Actual demo playback speed: %.6g; capture FPS remains independent.\n",demo->GetDemoPlaybackTimeScale());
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

CON_COMMAND(mirv_overlay, "HLAE Studio overlay (supported games only).")
{
	if (args->ArgC() == 2 && (!_stricmp(args->ArgV(1), "0") || !_stricmp(args->ArgV(1), "1")))
	{
		if (!AfxHookSource::Gui::SetOverlayOpen(atoi(args->ArgV(1)) != 0))
			Tier0_Warning("HLAE Studio overlay unavailable (unsupported game or GUI not initialized).\n");
		return;
	}
	if (args->ArgC() == 1)
	{
		if (!AfxHookSource::Gui::SetOverlayOpen(!AfxHookSource::CameraOverlay::IsOpen()))
			Tier0_Warning("HLAE Studio overlay unavailable (unsupported game or GUI not initialized).\n");
		return;
	}
	Tier0_Msg("mirv_overlay [0|1] - Toggle or set the HLAE Studio overlay.\n");
}

#include "RecordingResolution.inl"
