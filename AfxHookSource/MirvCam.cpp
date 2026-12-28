#include "stdafx.h"
#include <limits>

#include "MirvCam.h"
#include "MirvTime.h"
#include "aiming.h"

#include "WrpVEngineClient.h"
#include "WrpConsole.h"

#include "RenderView.h"
#include "addresses.h"

#include <shared/AfxMath.h>

#include "CameraOverlay.h"
#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <ctype.h>
#include <filesystem>
#include <map>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <set>
#include <shared/CommandSystem.h>
#include <memory>
#include <mutex>
#include <shared/MirvInput.h>
#include <stdlib.h>
#include <string>

extern WrpVEngineClient *g_VEngineClient;

// How mirv_cam attach gets the angles when a bone is used.
static int g_MirvCamAttachMode = MIRV_TF2_BONEMODE_ALIGNED;

// The calc made by the last mirv_cam attach.
static IMirvVecAngCalc * g_MirvCamAttachCalc = 0;

static void MirvCam_SetAttachCalc(IMirvVecAngCalc * calc)
{
	if (calc) calc->AddRef();
	if (g_MirvCamAttachCalc) g_MirvCamAttachCalc->Release();
	g_MirvCamAttachCalc = calc;
	MirvCameraAttachedReset();
}

static bool MirvCam_ReleaseLiveAttachment()
{
	const bool active = g_MirvCamAttachCalc && g_MirvCam.Source_get() == g_MirvCamAttachCalc;
	if (active) g_MirvCam.Source_set(nullptr);
	MirvCam_SetAttachCalc(nullptr);
	return active;
}

static char const * MirvCam_AttachModeName(int mode)
{
	return MIRV_TF2_BONEMODE_WORLD == mode ? "world" :
		(MIRV_TF2_BONEMODE_ENTITY == mode ? "entity" :
		(MIRV_TF2_BONEMODE_ALIGNED == mode ? "aligned" : "bone"));
}


bool CMirvCam::ApplySource(float & x, float & y, float & z, float & xRotation, float & yRotation, float & zRotation)
{
	bool overriden = false;

	if (m_Source)
	{
		SOURCESDK::Vector o;
		SOURCESDK::QAngle a;

		if (m_Source->CalcVecAng(o, a))
		{
			if (m_SourceUseX)
			{
				overriden = true;
				x = o.x;
			}
			if (m_SourceUseY)
			{
				overriden = true;
				y = o.y;
			}
			if (m_SourceUseZ)
			{
				overriden = true;
				z = o.z;
			}

			if (m_SourceUseXRotation)
			{
				overriden = true;
				xRotation = a.z;
			}
			if (m_SourceUseYRotation)
			{
				overriden = true;
				yRotation = a.x;
			}
			if (m_SourceUseZRotation)
			{
				overriden = true;
				zRotation = a.y;
			}
		}
	}

	return overriden;
}

bool CMirvCam::ApplyOffset(float & x, float & y, float & z, float & xRotation, float & yRotation, float & zRotation)
{
	bool overriden = false;

	if (m_OffsetForwad || m_OffsetLeft || m_OffsetUp)
	{
		overriden = true;

		double forward[3], right[3], up[3];

		Afx::Math::MakeVectors(xRotation, yRotation, zRotation, forward, right, up);

		x = (float)(x + m_OffsetForwad*forward[0] - m_OffsetLeft*right[0] + m_OffsetUp*up[0]);
		y = (float)(y + m_OffsetForwad*forward[1] - m_OffsetLeft*right[1] + m_OffsetUp*up[1]);
		z = (float)(z + m_OffsetForwad*forward[2] - m_OffsetLeft*right[2] + m_OffsetUp*up[2]);
	}

	if (m_OffsetForwardRot || m_OffseLeftRot || m_OffsetUpRot)
	{
		overriden = true;

		Afx::Math::Quaternion q1 = Afx::Math::Quaternion::FromQREulerAngles(Afx::Math::QREulerAngles::FromQEulerAngles(Afx::Math::QEulerAngles(yRotation, zRotation, xRotation)));
		Afx::Math::Quaternion q2 = Afx::Math::Quaternion::FromQREulerAngles(Afx::Math::QREulerAngles::FromQEulerAngles(Afx::Math::QEulerAngles(m_OffseLeftRot, m_OffsetUpRot, m_OffsetForwardRot)));

		Afx::Math::QEulerAngles angs = (q1 * q2).ToQREulerAngles().ToQEulerAngles();

		xRotation = (float)angs.Roll;
		yRotation = (float)angs.Pitch;
		zRotation = (float)angs.Yaw;
	}

	return overriden;
}

bool CMirvCam::ApplyFov(float & fov)
{
	bool overriden = false;

	if (m_Fov)
	{
		float tFov;

		if (m_Fov->CalcFov(tFov))
		{
			overriden = true;
			fov = tFov;
		}
	}

	return overriden;
}

void CMirvCam::RebuildCalc(void)
{
#ifndef _WIN64
	IMirvHandleCalc * handleCalc = g_MirvHandleCalcs.NewValueCalc(0, m_SourceHandle.ToInt());
	if (handleCalc)
	{
		handleCalc->AddRef();

		if (!m_SourceAttachment.empty())
		{
			Source_set(
				g_MirvVecAngCalcs.NewHandleAttachmentCalc(0, handleCalc, m_SourceAttachment.c_str())
			);
		}
		else
		{
			Source_set(
				g_MirvVecAngCalcs.NewHandleCalcEx(0, handleCalc, O_View == m_SourceOrigin, A_View == m_SourceAngles)
			);
		}

		handleCalc->Release();
	}
#else
	Tier0_Warning("mirv_cam source handle is not supported for 64-bit.\n");
#endif //#ifndef _WIN64
}

CMirvCam g_MirvCam;

int MirvCam_GetAttachMode()
{
	return g_MirvCamAttachMode;
}

bool MirvCam_GetAttachAnchor(double origin[3], void *&entity, const void *&identity, double entityOrigin[3], int *mode)
{
	if (!g_MirvCamAttachCalc || g_MirvCam.Source_get() != g_MirvCamAttachCalc ||
		!g_MirvCam.m_SourceUseX || !g_MirvCam.m_SourceUseY || !g_MirvCam.m_SourceUseZ)
		return false;
	identity = g_MirvCamAttachCalc;
	return Mirv_Tf2_GetAttachAnchor(g_MirvCamAttachCalc, origin, entity, entityOrigin, mode);
}

// Camera collision console command.
static bool EditCollisionField(MirvCameraCollisionSettings &settings, const char *field, const char *value)
{
	bool valid = true;
	if (!_stricmp(field, "recoveryDelay"))
	{
		char *end = nullptr;
		settings.FollowRecoveryDelay = std::strtod(value, &end);
		return end != value && !*end && settings.Valid();
	}
	const bool boolean = !std::strcmp(value, "0") || !std::strcmp(value, "1");
	if (!_stricmp(field, "free") || !_stricmp(field, "campath") || !_stricmp(field, "players") ||
		!_stricmp(field, "attached") || !_stricmp(field, "debug") || !_stricmp(field, "ignoreLocal"))
	{
		valid = boolean;
		if (!_stricmp(field, "free"))
			settings.Free = !std::strcmp(value, "1");
		else if (!_stricmp(field, "campath"))
			settings.Campath = !std::strcmp(value, "1");
		else if (!_stricmp(field, "attached"))
			settings.Attached = !std::strcmp(value, "1");
		else if (!_stricmp(field, "debug"))
			settings.Debug = !std::strcmp(value, "1");
		else if (!_stricmp(field, "ignoreLocal"))
			settings.IgnoreLocal = !std::strcmp(value, "1");
		else
			settings.Players = !std::strcmp(value, "1");
	}
	else if (!_stricmp(field, "radius") || !_stricmp(field, "returnHalfLife") ||
			 !_stricmp(field, "returnSpeed") || !_stricmp(field, "subjectClearance") ||
			 !_stricmp(field, "nearPlane") || !_stricmp(field, "attachedSoftDistance"))
	{
		char *end = nullptr;
		double number = std::strtod(value, &end);
		if (!_stricmp(field, "subjectClearance"))
			settings.SubjectClearance = number;
		else if (!_stricmp(field, "nearPlane"))
			settings.NearPlane = number;
		else if (!_stricmp(field, "radius"))
			settings.Radius = number;
		else if (!_stricmp(field, "returnHalfLife"))
			settings.ReturnHalfLife = number;
		else if (!_stricmp(field, "attachedSoftDistance"))
			settings.AttachedSoftDistance = number;
		else
			settings.ReturnSpeed = number;
		valid = end != value && !*end;
	}
	else if (!_stricmp(field, "response"))
	{
		valid = !_stricmp(value, "stop") || !_stricmp(value, "slide");
		settings.Slide = !_stricmp(value, "slide");
	}
	else
		valid = false;
	return valid && settings.Valid();
}
static void MirvCameraCollisionCommand(IWrpCommandArgs *args)
{
	auto settings = MirvCameraCollisionGet();
	const int argc = args->ArgC();
	bool changed = false, valid = true;
	if (argc == 3 && !_stricmp(args->ArgV(2), "reset"))
	{
		MirvCameraCollisionReset();
		return;
	}
	if (argc == 4)
	{
		const char *field = args->ArgV(2), *value = args->ArgV(3);
		valid=EditCollisionField(settings,field,value);
		changed = valid;
	}
	else if (argc != 2 && !(argc == 3 && !_stricmp(args->ArgV(2), "status")))
		valid = false;
	if (!valid || (changed && !MirvCameraCollisionSet(settings)))
		Tier0_Warning("Camera collision edit rejected. TF2/TF2C EngineTraceClient003 is required when "
		              "enabled; radius 1..64, return half-life 0..10 s, speed 0..1000000; all values must be "
		              "finite; attachedSoftDistance 0..256 units.\n");
	settings = MirvCameraCollisionGet();
	Tier0_Msg("Camera collision: free %d, campath %d, radius %.2f, players %d, response %s.\n", settings.Free,
	          settings.Campath, settings.Radius, settings.Players, settings.Slide ? "slide" : "stop");
	Tier0_Msg(
	    "Attachment collision %d; ignore local %d; return half-life %.3f s, maximum speed %.1f units/s.\n",
	    settings.Attached, settings.IgnoreLocal, settings.ReturnHalfLife, settings.ReturnSpeed);
	Tier0_Msg("Attached collision soft zone %.1f units (0 = disabled).\n", settings.AttachedSoftDistance);
	Tier0_Msg("Minimum subject distance %.2f; near-plane depth %.2f; debug %d.\n", settings.SubjectClearance,
			  settings.NearPlane, settings.Debug);
	if (argc == 2 || !valid)
		Tier0_Msg("mirv_cam collision free|campath|attached|players|ignoreLocal 0|1\n"
				  "mirv_cam collision radius <1..64> | response stop|slide | returnHalfLife <0..10> | "
				  "returnSpeed <0..1000000> | attachedSoftDistance <0..256> | subjectClearance <0..256> | "
				  "nearPlane <0..32> | debug 0|1 | reset | status\n"
				  "All collision switches default off. Local player is ignored by default; other "
				  "client-solid player "
				  "hulls are optional.\n"
				  "Correction changes only the live view. Deeply embedded starts may require disabling "
				  "collision and moving clear.\n");
}
static void MirvCameraAttachFollowCommand(IWrpCommandArgs *args)
{
	auto settings = MirvCameraCollisionGet();
	const int argc = args->ArgC();
	bool changed = false, valid = true;
	if (argc == 4 && !_stricmp(args->ArgV(3), "reset"))
	{
		MirvCameraAttachedReset(true);
		return;
	}
	if ((argc == 4 && _stricmp(args->ArgV(3), "status")) ||
	    (argc == 5 &&
	     (!_stricmp(args->ArgV(3), "maxDistance") || !_stricmp(args->ArgV(3), "boneHalfLife") ||
	      !_stricmp(args->ArgV(3), "teleportDistance") || !_stricmp(args->ArgV(3), "orbitHalfLife") ||
	      !_stricmp(args->ArgV(3), "orbitSpeed") || !_stricmp(args->ArgV(3), "recoveryDelay"))))
	{
		const char *value = args->ArgV(argc - 1);
		char *end = nullptr;
		double number = std::strtod(value, &end);
		valid = end != value && !*end;
		if (argc == 4)
			settings.FollowHalfLife = number;
		else if (!_stricmp(args->ArgV(3), "boneHalfLife"))
			settings.BoneHalfLife = number;
		else if (!_stricmp(args->ArgV(3), "teleportDistance"))
			settings.FollowTeleportDistance = number;
		else if (!_stricmp(args->ArgV(3), "orbitHalfLife"))
			settings.OrbitHalfLife = number;
		else if (!_stricmp(args->ArgV(3), "orbitSpeed"))
			settings.OrbitSpeed = number;
		else if (!_stricmp(args->ArgV(3), "recoveryDelay"))
			settings.FollowRecoveryDelay = number;
		else
			settings.FollowMaxDistance = number;
		changed = valid;
	}
	else if (argc != 3 && !(argc == 4 && !_stricmp(args->ArgV(3), "status")))
		valid = false;
	if (!valid || (changed && !MirvCameraCollisionSet(settings)))
		Tier0_Warning("Attachment follow edit rejected: requires TF2/TF2C, finite half-life 0..10 s and "
		              "maxDistance 1..10000 units, boneHalfLife/orbitHalfLife 0..10 s, teleportDistance "
		              "0..1000000 units, "
		              "orbitSpeed 0..1000000 deg/s, recoveryDelay 0..60 s.\n");
	settings = MirvCameraCollisionGet();
	Tier0_Msg("Attachment smooth follow: entity half-life %.3f s, bone half-life %.3f s (0 = rigid), "
	          "maximum entity lag %.1f units, teleport reset %.1f units (0 = disabled).\n",
	          settings.FollowHalfLife, settings.BoneHalfLife, settings.FollowMaxDistance,
	          settings.FollowTeleportDistance);
	Tier0_Msg("Orbit half-life %.3f s, maximum turn rate %.1f deg/s; blocked recovery cut after %.3f demo "
	          "seconds (0 = disabled).\n",
	          settings.OrbitHalfLife, settings.OrbitSpeed, settings.FollowRecoveryDelay);
	if (argc == 3 || !valid)
		Tier0_Msg("mirv_cam attach follow <seconds> - Root movement smoothing; 0 restores rigid orbit and "
		          "framing.\n"
		          "mirv_cam attach follow boneHalfLife <seconds> - Bone motion damping; 0 disables.\n"
		          "mirv_cam attach follow maxDistance <units> - Maximum entity translation lag; also bounded "
		          "by the offset length.\n"
		          "mirv_cam attach follow teleportDistance <units> - Large movement reset; 0 disables.\n"
		          "mirv_cam attach follow orbitHalfLife <seconds> - Coordinated orbit/framing response; 0 is "
		          "rigid.\n"
		          "mirv_cam attach follow orbitSpeed <degrees/second> - Orbit turn cap; 0 is unlimited.\n"
		          "mirv_cam attach follow recoveryDelay <seconds> - Cut to a clear subject-side pose after "
		          "blocking; 0 disables.\n"
		          "mirv_cam attach follow reset - Reset the follow shot.\n"
		          "mirv_cam attach follow status - Show settings.\n"
		          "Damping uses demo time. Framing follows the corrected position; world mode retains its "
		          "heading. Seeks/cuts reset history.\n");
}
// End camera collision console command.

extern bool MirvCampathPreview_SetActive(bool active);
extern int g_LevelInitCount;
namespace
{
std::recursive_mutex g_CameraMutex;
std::uint64_t g_NextCameraDefinition = 1;
bool g_BakingCamera = false;
bool g_InspectingSequence = false;
double g_SequencePreviewTime = 0;
bool g_SequencePreviewLeft = false, g_SequencePreviewRight = false;
std::shared_ptr<const advancedfx::SceneCache::Frame> g_BakeFrame;
struct CameraFollowCache
{
	std::uint64_t Revision = ~std::uint64_t(0), Definition = 0;
	bool Sorted = true;
	size_t Count = 0;
	double FirstDemoTime = 0, LastClientTime = 0;
	MirvCameraAttachedState Tail;
	std::vector<MirvCameraAttachedState> Checkpoints;
};
std::vector<MirvCameraModifier> g_CameraModifiers;
std::uint64_t g_NextModifierId = 1;
struct NamedCameraRig
{
	std::vector<advancedfx::CameraModifierLink> Modifiers;
	unsigned long long Id = 0;
	std::uint64_t Definition = g_NextCameraDefinition++;
	int AttachMode = MIRV_TF2_BONEMODE_BONE;
	advancedfx::CameraRig Rig;
	advancedfx::CameraPose LastWorld, BaseWorld, BoneReference;
	bool HasBoneReference = false;
	MirvCameraAttachedState Follow;
	std::shared_ptr<CameraFollowCache> FollowCache;
	std::shared_ptr<IMirvVecAngCalc> Target;
	int EntityAddress = -1, TargetLevel = -1;
	unsigned int TargetHandle = 0xffffffffu;
	std::uint64_t CacheIdentity = 0;
	bool Available = true;
	std::string DemoKey, TargetModel;
	std::chrono::steady_clock::time_point NextRebind{};
	std::shared_ptr<Aiming> Aim;
	std::shared_ptr<NamedCameraRig> AimTarget;
	double AimTime = -1;
	int AimFrame = -1;
	bool AimCached = false, AimDirty = true;
	Afx::Math::Quaternion AimRotation{1, 0, 0, 0};
};
std::map<std::string, NamedCameraRig> g_CameraRigs;
enum class CameraSource
{
	Legacy,
	Rig,
	Playback,
	Sequence
};
CameraSource g_CameraSource = CameraSource::Legacy;
std::string g_CameraRigName;
std::string g_EditingCameraName, g_LegacyCameraName;
std::string g_CameraDemoKey;
advancedfx::CameraPose g_LastRigPose;
bool g_RigUnavailable = false;
std::string g_CameraFailureReason, g_LastRigFailure;
bool g_RigPreview = false;
bool g_RigNavigation = false;
unsigned long long g_NextCameraId = 0;
std::string g_BlendFromCamera;
double g_BlendDuration = 0, g_BlendStart = 0, g_BlendLastTime = 0;
bool g_BlendStarted = false;
bool g_BlendFromPlayback = false, g_BlendFromView = false;
unsigned long long g_CampathSourceId = ~0ull, g_BlendPathId = ~0ull;
advancedfx::CameraPose g_BlendViewPose;
double g_CameraEvaluationTime = 0;
int g_CameraEvaluationFrame = -1;
double g_CameraEvaluationStep = 0;
std::vector<advancedfx::CameraClip> g_CameraClips;
unsigned long long g_NextClipId = 0;
std::vector<advancedfx::SequenceModifierClip> g_SequenceModifiers;
std::uint64_t g_NextSequenceModifierId = 0;
bool g_SequencePlaying = false;
std::string g_SequenceDemo;
int g_SequenceLevel = -1;
unsigned long long g_SequenceCamera = ~0ull;
void ClearCameraBlend()
{
	g_BlendFromCamera.clear();
	g_BlendFromPlayback = false;
	g_BlendFromView = false;
	g_BlendDuration = 0;
	g_BlendStarted = false;
}
auto FindRig(const std::string &reference)
{
	auto named = g_CameraRigs.find(reference);
	if (named != g_CameraRigs.end())
		return named;
	for (auto it = g_CameraRigs.begin(); it != g_CameraRigs.end(); ++it)
		if (std::to_string(it->second.Id) == reference)
			return it;
	return g_CameraRigs.end();
}
// Display indices follow creation/list order; persistent IDs never change.
auto OrderedCameras()
{
	std::vector<decltype(g_CameraRigs.begin())> result;
	for (auto it = g_CameraRigs.begin(); it != g_CameraRigs.end(); ++it)
		result.push_back(it);
	std::sort(result.begin(), result.end(), [](auto a, auto b) { return a->second.Id < b->second.Id; });
	return result;
}
size_t CameraIndex(std::uint64_t id)
{
	auto ordered = OrderedCameras();
	for (size_t i = 0; i < ordered.size(); ++i)
		if (ordered[i]->second.Id == id)
			return i;
	return ordered.size();
}
std::string CameraDisplayName(const std::string &name, const NamedCameraRig &camera)
{
	return name == "Camera " + std::to_string(camera.Id) ? "Camera " + std::to_string(CameraIndex(camera.Id))
														 : name;
}
auto FindCameraReference(const std::string &reference)
{
	if (reference.size() > 1 && reference[0] == '@' &&
		std::all_of(reference.begin() + 1, reference.end(),
					[](unsigned char c) { return c >= '0' && c <= '9'; }))
		return FindRig(reference.substr(1));
	auto ordered = OrderedCameras();
	if (!reference.empty() &&
		std::all_of(reference.begin(), reference.end(), [](unsigned char c) { return c >= '0' && c <= '9'; }))
	{
		char *end = nullptr;
		const auto index = std::strtoull(reference.c_str(), &end, 10);
		return index < ordered.size() ? ordered[size_t(index)] : g_CameraRigs.end();
	}
	for (auto camera : ordered)
		if (CameraDisplayName(camera->first, camera->second) == reference)
			return camera;
	return g_CameraRigs.find(reference);
}
void SyncRigLevel()
{
	static int level = g_LevelInitCount;
	if (level == g_LevelInitCount)
		return;
	level = g_LevelInitCount;
	ClearCameraBlend();
	auto selected = g_CameraRigs.find(g_CameraRigName);
	const bool resume = g_CameraSource != CameraSource::Playback &&
						g_CameraSource != CameraSource::Sequence && selected != g_CameraRigs.end() &&
						selected->second.Rig.Attached && !g_CameraDemoKey.empty() &&
						selected->second.DemoKey == g_CameraDemoKey;
	if (!resume)
	{
		g_CameraSource = CameraSource::Legacy;
		g_RigPreview = false;
	}
	g_EditingCameraName.clear();
	auto legacy = g_CameraRigs.find(g_LegacyCameraName);
	if (legacy != g_CameraRigs.end() && legacy->second.Rig.Attached)
	{
		MirvCam_ReleaseLiveAttachment();
		if (g_CameraDemoKey.empty() || legacy->second.DemoKey != g_CameraDemoKey)
			g_LegacyCameraName.clear();
	}
	else
		g_LegacyCameraName.clear();
	for (auto &entry : g_CameraRigs)
	{
		entry.second.Follow = {};
		entry.second.FollowCache.reset();
		entry.second.AimTime = -1;
		entry.second.AimDirty = true;
		if (entry.second.AimTarget)
			entry.second.AimTarget->NextRebind = {};
		if (entry.second.Rig.Attached)
		{
			entry.second.Available = false;
			entry.second.NextRebind = {};
		}
	}
	g_RigUnavailable = resume;
}
struct CameraHistoryState
{
	std::map<std::string, NamedCameraRig> Cameras;
	std::string Selected;
	std::vector<advancedfx::CameraClip> Clips;
	std::string Demo;
	int Level = -1;
	std::vector<MirvCameraModifier> Modifiers;
	std::vector<advancedfx::SequenceModifierClip> SequenceModifiers;
};
std::vector<CameraHistoryState> g_CameraUndo, g_CameraRedo;
std::vector<std::uint64_t> g_CameraUndoIndices, g_CameraRedoIndices;
std::uint64_t g_CameraRedoGeneration = 0;
unsigned g_CameraEditDepth = 0;
unsigned long long g_CameraCaptureRevision = 0;
// Monotonic even for coalesced live edits and undo/redo.
std::uint64_t g_TransitionGuideEditRevision = 0;
NamedCameraRig CloneCameraDefinition(const NamedCameraRig &source)
{
	auto result = source;
	if (source.Aim)
		result.Aim = source.Aim->CloneSettings();
	if (source.AimTarget)
		result.AimTarget = std::make_shared<NamedCameraRig>(CloneCameraDefinition(*source.AimTarget));
	result.Follow = {};
	result.AimTime = -1;
	result.AimDirty = true;
	if (source.Target)
	{
		auto clone = Mirv_Tf2_RebindCamera(source.Target.get(), source.EntityAddress);
		if (clone)
		{
			clone->AddRef();
			result.Target = std::shared_ptr<IMirvVecAngCalc>(clone, [](IMirvVecAngCalc *p) { p->Release(); });
		}
	}
	return result;
}
CameraHistoryState CloneCameraState(const CameraHistoryState &source)
{
	auto result = source;
	for (auto &entry : result.Cameras)
		entry.second = CloneCameraDefinition(entry.second);
	return result;
}
bool SameCameraDefinitions(const std::map<std::string, NamedCameraRig> &a,
						   const std::map<std::string, NamedCameraRig> &b)
{
	if (a.size() != b.size())
		return false;
	auto right = b.begin();
	for (auto left = a.begin(); left != a.end(); ++left, ++right)
	{
		const auto &x = left->second;
		const auto &y = right->second;
		if (x.Modifiers != y.Modifiers || left->first != right->first || x.Id != y.Id ||
			x.HasBoneReference != y.HasBoneReference || x.AttachMode != y.AttachMode ||
			x.Rig.Attached != y.Rig.Attached || x.Rig.InheritRotation != y.Rig.InheritRotation ||
			!(x.Rig.Motion == y.Rig.Motion) || x.Rig.CollisionOverride != y.Rig.CollisionOverride || x.EntityAddress != y.EntityAddress ||
			x.TargetHandle != y.TargetHandle || x.CacheIdentity != y.CacheIdentity ||
			x.Target.get() != y.Target.get())
			return false;
		if (x.HasBoneReference)
		{
			for (int a = 0; a < 3; ++a)
				if (x.BoneReference.Position[a] != y.BoneReference.Position[a])
					return false;
			if (x.BoneReference.Rotation.W != y.BoneReference.Rotation.W ||
				x.BoneReference.Rotation.X != y.BoneReference.Rotation.X ||
				x.BoneReference.Rotation.Y != y.BoneReference.Rotation.Y ||
				x.BoneReference.Rotation.Z != y.BoneReference.Rotation.Z)
				return false;
		}
		const auto &p = x.Rig.Pose;
		const auto &q = y.Rig.Pose;
		for (int axis = 0; axis < 3; ++axis)
			if (p.Position[axis] != q.Position[axis])
				return false;
		if (p.Fov != q.Fov || p.Rotation.W != q.Rotation.W || p.Rotation.X != q.Rotation.X ||
			p.Rotation.Y != q.Rotation.Y || p.Rotation.Z != q.Rotation.Z)
			return false;
	}
	return true;
}
class CameraEditTransaction
{
	bool Owner = false;
	std::uint64_t *Gesture = nullptr;
	CameraHistoryState Before, Snapshot;
	unsigned long long CaptureRevision = 0;
	bool AimChanged() const
	{
		for (const auto &entry : Snapshot.Cameras)
		{
			auto current = g_CameraRigs.find(entry.first);
			if (current == g_CameraRigs.end())
				continue;
			const auto &a = entry.second.Aim;
			const auto &b = current->second.Aim;
			Aiming defaults;
			if (!(a ? *a : defaults).SameSettings(b ? *b : defaults))
				return true;
		}
		return false;
	}

  public:
	explicit CameraEditTransaction(bool enabled = true, std::uint64_t *gesture = nullptr) : Gesture(gesture)
	{
		if (!enabled)
			return;
		Owner = ++g_CameraEditDepth == 1;
		if (Owner)
		{
			Before = {g_CameraRigs,	  g_CameraRigName, g_CameraClips,
					  g_SequenceDemo, g_SequenceLevel, g_CameraModifiers, g_SequenceModifiers};
			Snapshot = CloneCameraState(Before);
			CaptureRevision = g_CameraCaptureRevision;
		}
		Enabled = true;
	}
	~CameraEditTransaction()
	{
		if (!Enabled)
			return;
		--g_CameraEditDepth;
		if (!Owner || (CaptureRevision == g_CameraCaptureRevision && !AimChanged() &&
					   SameCameraDefinitions(Before.Cameras, g_CameraRigs)))
			return;
		++g_TransitionGuideEditRevision;
		for (auto &entry : g_CameraRigs)
		{
			auto before = std::find_if(Before.Cameras.begin(), Before.Cameras.end(),
									   [&](const auto &old) { return old.second.Id == entry.second.Id; });
			auto snapshot = before == Before.Cameras.end() ? Snapshot.Cameras.end()
														   : Snapshot.Cameras.find(before->first);
			bool changed = before == Before.Cameras.end();
			if (!changed)
			{
				auto baseBefore = before->second;
				baseBefore.Modifiers = entry.second.Modifiers;
				changed = !SameCameraDefinitions({{"camera", baseBefore}}, {{"camera", entry.second}});
				Aiming defaults;
				const auto &a = snapshot->second.Aim;
				const auto &b = entry.second.Aim;
				changed |= !(a ? *a : defaults).SameSettings(b ? *b : defaults);
			}
			if (changed)
				entry.second.Definition = g_NextCameraDefinition++;
		}
  // Only merge consecutive updates of the same UI gesture. A newer edit,
  // undo/redo or a path edit breaks the lease on this history entry.
  if (Gesture && *Gesture && !g_CameraUndoIndices.empty() &&
   g_CameraUndoIndices.back() == *Gesture && CinematicSessionEditIndex() == *Gesture &&
   g_CameraRedo.empty() && g_CameraRedoGeneration == CinematicRedoGeneration())
   return;
		if (g_CameraUndo.size() == 64)
		{
			g_CameraUndo.erase(g_CameraUndo.begin());
			if (!g_CameraUndoIndices.empty())
				g_CameraUndoIndices.erase(g_CameraUndoIndices.begin());
		}
		g_CameraUndo.push_back(std::move(Snapshot));
		g_CameraUndoIndices.push_back(CinematicNewEditIndex());
		if (Gesture) *Gesture = g_CameraUndoIndices.back();
		g_CameraRedo.clear();
		g_CameraRedoIndices.clear();
		g_CameraRedoGeneration = CinematicRedoGeneration();
	}

  private:
	bool Enabled = false;
};
bool TryRebindCamera(NamedCameraRig &rig)
{
	if (!rig.Rig.Attached || rig.TargetLevel == g_LevelInitCount)
		return rig.TargetLevel == g_LevelInitCount;
	if (rig.DemoKey.empty() || rig.DemoKey != g_CameraDemoKey || !rig.Target)
		return false;
	const auto now = std::chrono::steady_clock::now();
	if (now < rig.NextRebind)
		return false;
	rig.NextRebind = now + std::chrono::milliseconds(100);
	const int address = Mirv_Tf2_FindCameraTarget(rig.CacheIdentity, rig.TargetModel);
	if (address < 0)
		return false;
	auto calc = Mirv_Tf2_RebindCamera(rig.Target.get(), address);
	if (!calc)
		return false;
	calc->AddRef();
	std::shared_ptr<IMirvVecAngCalc> candidate(calc, [](IMirvVecAngCalc *p) { p->Release(); });
	SOURCESDK::Vector origin;
	SOURCESDK::QAngle angles;
	if (!calc->CalcVecAng(origin, angles))
		return false;
	const auto handle = address >= 2048 ? Mirv_Tf2_HandleForAddress(address)
										: Mirv_Tf2_EntityHandle(Mirv_Tf2_DiagnosticEntity(address));
	if (handle == 0xffffffffu)
		return false;
	rig.Target = std::move(candidate);
	rig.EntityAddress = address;
	rig.TargetHandle = handle;
	rig.TargetLevel = g_LevelInitCount;
	rig.Available = true;
	auto legacy = g_CameraRigs.find(g_LegacyCameraName);
	if (legacy != g_CameraRigs.end() && &legacy->second == &rig && !g_MirvCam.Source_get())
	{
		g_MirvCam.Source_set(calc);
		MirvCam_SetAttachCalc(calc);
	}
	return true;
}
advancedfx::CameraPose RigCapture()
{
	advancedfx::CameraPose pose;
	double p, y, r, fov;
	for (int i = 0; i < 3; ++i)
		pose.Position[i] = g_Hook_VClient_RenderView.LastCameraOrigin[i];
	p = g_Hook_VClient_RenderView.LastCameraAngles[0];
	y = g_Hook_VClient_RenderView.LastCameraAngles[1];
	r = g_Hook_VClient_RenderView.LastCameraAngles[2];
	fov = g_Hook_VClient_RenderView.LastCameraFov;
	pose.Rotation = Afx::Math::Quaternion::FromQREulerAngles(Afx::Math::QREulerAngles::FromQEulerAngles({p, y, r}));
	pose.Fov = fov;
	return pose;
}
unsigned int RigEntityHandle(int address)
{
	if (address >= 2048)
		return Mirv_Tf2_HandleForAddress(address);
	auto entity = Mirv_Tf2_DiagnosticEntity(address);
	return entity ? Mirv_Tf2_EntityHandle(entity) : 0xffffffffu;
}
double CameraAuthoringTime()
{
	return MirvCam_SequencePreviewActive() && !AfxHookSource::CameraOverlay::SceneCachePreviewActive()
			   ? g_SequencePreviewTime
			   : AfxHookSource::CameraOverlay::EditingClientTime(g_MirvTime.GetTime());
}
bool CachedRigTarget(NamedCameraRig &rig, const advancedfx::SceneCache::Frame &frame,
					 advancedfx::CameraPose &pose, double *pivot = nullptr, double *root = nullptr,
					 double *rootAngles = nullptr)
{
	if (!rig.Target || !rig.CacheIdentity)
		return false;
	const advancedfx::SceneCache::Entity *entity = nullptr, *owner = nullptr;
	for (const auto &candidate : frame.Entities)
		if (candidate.Identity == rig.CacheIdentity)
		{
			entity = &candidate;
			break;
		}
	if (!entity)
		return false;
	if (entity->OwnerIdentity)
		for (const auto &candidate : frame.Entities)
			if (candidate.Identity == entity->OwnerIdentity)
			{
				owner = &candidate;
				break;
			}
	SOURCESDK::Vector origin;
	SOURCESDK::QAngle angles;
	if (root)
		std::copy(entity->Origin, entity->Origin + 3, root);
	if (rootAngles)
		std::copy(entity->Angles, entity->Angles + 3, rootAngles);
	if (!Mirv_Tf2_CalcCachedCamera(rig.Target.get(), *entity, owner, origin, angles, pivot))
		return false;
	pose.Position[0] = origin.x;
	pose.Position[1] = origin.y;
	pose.Position[2] = origin.z;
	pose.Rotation = Afx::Math::Quaternion::FromQREulerAngles(
		Afx::Math::QREulerAngles::FromQEulerAngles({angles.x, angles.y, angles.z}));
	return pose.Valid();
}
bool RigTarget(NamedCameraRig &rig, advancedfx::CameraPose &pose)
{
	if ((!(g_BakingCamera || AfxHookSource::CameraOverlay::SceneCachePreviewActive()) &&
		 !TryRebindCamera(rig)) ||
		!rig.Target || rig.TargetHandle == 0xffffffffu)
		return false;
	SOURCESDK::Vector origin;
	SOURCESDK::QAngle angles;
	if ((g_BakingCamera || AfxHookSource::CameraOverlay::SceneCachePreviewActive()))
	{
		auto frame = g_BakingCamera ? g_BakeFrame : AfxHookSource::CameraOverlay::SceneCacheView();
		return frame && CachedRigTarget(rig, *frame, pose);
	}
	else if (RigEntityHandle(rig.EntityAddress) != rig.TargetHandle || !rig.Target->CalcVecAng(origin, angles))
		return false;
	pose.Position[0] = origin.x;
	pose.Position[1] = origin.y;
	pose.Position[2] = origin.z;
	pose.Rotation = Afx::Math::Quaternion::FromQREulerAngles(
		Afx::Math::QREulerAngles::FromQEulerAngles({angles.x, angles.y, angles.z}));
	return pose.Valid();
}
bool CameraAttachmentTarget(NamedCameraRig &rig, double, advancedfx::CameraPose &target,
							double *pivot = nullptr, double *root = nullptr, double *rootAngles = nullptr)
{
	if (g_BakingCamera || AfxHookSource::CameraOverlay::SceneCachePreviewActive())
	{
		auto frame = g_BakingCamera ? g_BakeFrame : AfxHookSource::CameraOverlay::SceneCacheView();
		return frame && CachedRigTarget(rig, *frame, target, pivot, root, rootAngles);
	}
	if (!RigTarget(rig, target))
	{
		rig.Follow.Valid = false;
		return false;
	}
	if (rootAngles)
	{
		float origin[3], angles[3];
		if (Mirv_Tf2_GetEntityOriginAngles(rig.EntityAddress, origin, angles))
			std::copy(angles, angles + 3, rootAngles);
		else
			std::fill(rootAngles, rootAngles + 3, 0.0);
	}
	if (pivot || root)
	{
		double physical[3], origin[3];
		void *entity = nullptr;
		if (!Mirv_Tf2_GetAttachAnchor(rig.Target.get(), physical, entity, origin))
			return false;
		if (pivot)
			std::copy(physical, physical + 3, pivot);
		if (root)
			std::copy(origin, origin + 3, root);
	}
	return true;
}
void CaptureBoneReference(NamedCameraRig &rig, const advancedfx::CameraPose &target, const double pivot[3],
						  const double root[3], const double angles[3])
{
	using namespace Afx::Math;
	const auto rotation =
		Quaternion::FromQREulerAngles(QREulerAngles::FromQEulerAngles({angles[0], angles[1], angles[2]}));
	const auto local = rotation.Conjugate() *
					   Quaternion(0, pivot[0] - root[0], pivot[1] - root[1], pivot[2] - root[2]) * rotation;
	rig.BoneReference.Position[0] = local.X;
	rig.BoneReference.Position[1] = local.Y;
	rig.BoneReference.Position[2] = local.Z;
	rig.BoneReference.Rotation = (rotation.Conjugate() * target.Rotation).Normalized();
	rig.HasBoneReference = true;
}
MirvCameraCollisionSettings RigFollowSettings(const advancedfx::CameraMotion &motion, const MirvCameraCollisionSettings &collision=MirvCameraCollisionGet())
{
	auto settings = collision;
	settings.Attached = false; // Historical geometry is not a live collision world.
	settings.FollowHalfLife = motion.FollowHalfLife;
	settings.BoneHalfLife = motion.BoneHalfLife;
	settings.PreserveFraming = motion.PreserveFraming;
	settings.FramingMargin = motion.FramingMargin;
	settings.BonePositionInfluence = motion.BonePositionInfluence;
	settings.BoneRotationInfluence = motion.BoneRotationInfluence;
	settings.BonePositionLimit = motion.BonePositionLimit;
	settings.BoneRotationLimit = motion.BoneRotationLimit;
	settings.OrbitHalfLife = motion.RotationHalfLife;
 settings.IndependentOrbit=motion.RotationHalfLife>0;
	settings.OrbitSpeed = motion.TurnRate;
	settings.FollowMaxDistance = motion.MaxDistance > 0 ? motion.MaxDistance : 1e6;
	settings.FollowTeleportDistance = motion.TeleportDistance;
	return settings;
}
bool RigFollowStep(NamedCameraRig &rig, MirvCameraAttachedState &state, double time,
				   const advancedfx::CameraPose &target, const double pivot[3], const double root[3],
				   advancedfx::CameraPose &pose, const double rootAngles[3])
{
	if (!rig.Rig.Evaluate(&target, pose, time, pivot))
		return false;
	const auto &motion = rig.Rig.Motion;
	auto settings = RigFollowSettings(motion,rig.Rig.CollisionOverride.value_or(MirvCameraCollisionGet()));
	settings.Attached = rig.Rig.CollisionOverride.value_or(MirvCameraCollisionGet()).Attached && !g_BakingCamera &&
						!AfxHookSource::CameraOverlay::SceneCachePreviewActive() &&
						!MirvCam_SequencePreviewActive();
 const bool inspecting=g_BakingCamera || AfxHookSource::CameraOverlay::SceneCachePreviewActive() || MirvCam_SequencePreviewActive();
 settings.AimOwnsAngles=rig.Aim && (rig.Aim->Active || (!inspecting && rig.Aim->IsControllingAngles()));
	if (rig.AttachMode == MIRV_TF2_BONEMODE_WORLD)
	{
		settings.BoneRotationInfluence = 1;
		settings.BoneRotationLimit = 0;
	}
	const bool boneControls = settings.BonePositionInfluence != 1 || settings.BoneRotationInfluence != 1 ||
							  settings.BonePositionLimit > 0 || settings.BoneRotationLimit > 0;
	settings.PreserveFraming = motion.PreserveFraming && rig.AttachMode != MIRV_TF2_BONEMODE_WORLD;
	settings.FrameFov = pose.Fov;
	settings.FrameAspect =
		g_Hook_VClient_RenderView.LastHeight > 0
			? double(g_Hook_VClient_RenderView.LastWidth) / g_Hook_VClient_RenderView.LastHeight
			: 16.0 / 9;
	if (!rig.HasBoneReference)
		CaptureBoneReference(rig, target, pivot, root, rootAngles);
	if (motion.FollowHalfLife == 0 && motion.BoneHalfLife == 0 && motion.RotationHalfLife == 0 && !boneControls && !settings.Attached)
		return true;
	float x = float(pose.Position[0]), y = float(pose.Position[1]), z = float(pose.Position[2]);
	const auto rotation = pose.Rotation.ToQREulerAngles().ToQEulerAngles();
	float angles[3] = {float(rotation.Pitch), float(rotation.Yaw), float(rotation.Roll)};
	const auto targetRotation = target.Rotation.ToQREulerAngles().ToQEulerAngles();
	const double targetAngles[3] = {targetRotation.Pitch, targetRotation.Yaw, targetRotation.Roll};
	// Stable identity across UI copies; live collision receives the actual target entity.
	const auto token = reinterpret_cast<void *>(static_cast<std::uintptr_t>(rig.Id + 1));
	void *entity = token;
	if (settings.Attached)
	{
		double livePivot[3], liveRoot[3];
		if (!Mirv_Tf2_GetAttachAnchor(rig.Target.get(), livePivot, entity, liveRoot))
			return false;
	}
	const double sampleTime = inspecting ? time : MirvCameraAttachedSampleTime(time);
	if (!MirvCameraAttachedEvaluate(state, settings, MirvCameraAttachedGeneration(), token, entity, pivot, sampleTime, x, y, z, root,
									rig.AttachMode == MIRV_TF2_BONEMODE_WORLD ? nullptr : angles, rootAngles,
									targetAngles, &rig.BoneReference, &time))
		return false;
	pose.Position[0] = x;
	pose.Position[1] = y;
	pose.Position[2] = z;
	pose.Rotation = Afx::Math::Quaternion::FromQREulerAngles(
		Afx::Math::QREulerAngles::FromQEulerAngles({angles[0], angles[1], angles[2]}));
	return pose.Valid();
}
bool EvaluateAttachedRig(NamedCameraRig &rig, double time, advancedfx::CameraPose &out)
{
	advancedfx::CameraPose target;
	double pivot[3], root[3], rootAngles[3];
	if (!CameraAttachmentTarget(rig, time, target, pivot, root, rootAngles))
		return false;
	const auto &settings = rig.Rig.Motion;
	if (settings.FollowHalfLife == 0 && settings.BoneHalfLife == 0 && settings.RotationHalfLife == 0 && !settings.NeedsBoneControl() &&
		(!rig.Rig.CollisionOverride.value_or(MirvCameraCollisionGet()).Attached || g_BakingCamera ||
		 AfxHookSource::CameraOverlay::SceneCachePreviewActive() || MirvCam_SequencePreviewActive()))
    {
     if(!g_BakingCamera && !AfxHookSource::CameraOverlay::SceneCachePreviewActive() && !MirvCam_SequencePreviewActive())rig.Follow.Valid=false;
     return rig.Rig.Evaluate(&target,out,time,pivot);
    }
	const bool cached = g_BakingCamera || AfxHookSource::CameraOverlay::SceneCachePreviewActive();
	if (!cached)
	{
		if (MirvCam_SequencePreviewActive())
		{
			MirvCameraAttachedState frozen;
			return RigFollowStep(rig, frozen, time, target, pivot, root, out, rootAngles);
		}
		return RigFollowStep(rig, rig.Follow, time, target, pivot, root, out, rootAngles);
	}
	if (!rig.FollowCache)
		rig.FollowCache = std::make_shared<CameraFollowCache>();
	auto &cache = *rig.FollowCache;
	bool sampled = false;
	AfxHookSource::CameraOverlay::VisitCameraSceneFrames(
		[&](const auto &frames, std::uint64_t revision)
		{
			auto stepFrame = [&](MirvCameraAttachedState &state, const auto &frame)
			{
				advancedfx::CameraPose raw, result;
				double physical[3], origin[3], bodyAngles[3];
				if (!CachedRigTarget(rig, frame, raw, physical, origin, bodyAngles) ||
					!RigFollowStep(rig, state, frame.ClientTime, raw, physical, origin, result, bodyAngles))
					state.Valid = false;
			};
			if (frames.empty())
			{
				MirvCameraAttachedState seed;
				sampled = RigFollowStep(rig, seed, time, target, pivot, root, out, rootAngles);
				return;
			}
			if (cache.Revision != revision || cache.Definition != rig.Definition)
			{
				const bool append = cache.Definition == rig.Definition && cache.Count &&
									frames.size() >= cache.Count &&
									revision - cache.Revision == frames.size() - cache.Count &&
									frames.front().DemoTime == cache.FirstDemoTime &&
									frames[cache.Count - 1].ClientTime == cache.LastClientTime;
				const size_t start = append ? cache.Count : 0;
				if (!append)
					cache.Checkpoints.clear();
				cache.Revision = revision;
				cache.Definition = rig.Definition;
				cache.Sorted = true;
				auto state = append ? cache.Tail : MirvCameraAttachedState{};
				for (size_t i = start; i < frames.size(); ++i)
				{
					if (i && frames[i].ClientTime < frames[i - 1].ClientTime)
					{
						cache.Sorted = false;
						cache.Count = 0;
						return;
					}
					stepFrame(state, frames[i]);
					if (i % 64 == 0)
						cache.Checkpoints.push_back(state);
				}
				cache.Count = frames.size();
				cache.Tail = state;
				cache.FirstDemoTime = frames.front().DemoTime;
				cache.LastClientTime = frames.back().ClientTime;
			}
			if (!cache.Sorted)
				return;
			auto next = std::upper_bound(frames.begin(), frames.end(), time,
										 [](double t, const auto &f) { return t < f.ClientTime; });
			if (next == frames.begin())
				return;
			const size_t left = size_t(next - frames.begin() - 1), checkpoint = left / 64;
			auto state = cache.Checkpoints[checkpoint];
			for (size_t i = checkpoint * 64 + 1; i <= left; ++i)
				stepFrame(state, frames[i]);
			sampled = RigFollowStep(rig, state, time, target, pivot, root, out, rootAngles);
		});
	return sampled;
}
bool EvaluatePlaybackPose(double clientTime, advancedfx::CameraPose &pose, unsigned long long id)
{
	auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
	decltype(paths.GetPath(0)) path = nullptr;
	for (size_t i = 0; i < paths.GetCount(); ++i)
		if (paths.GetId(i) == id)
		{
			path = paths.GetPath(i);
			break;
		}
	if (!path || !path->CanEval())
	{
		g_CameraFailureReason =
			"The transition's campath is missing or cannot interpolate. Check its key count and interpolation method.";
		return false;
	}
	const double time =
		(std::max)(path->GetLowerBound(), (std::min)(path->GetUpperBound(), clientTime - path->GetOffset()));
	const auto value = path->Eval(time);
	pose.Position[0] = value.X;
	pose.Position[1] = value.Y;
	pose.Position[2] = value.Z;
	pose.Rotation = value.R;
	pose.Fov = value.Fov;
	if (!pose.Valid())
	{
		g_CameraFailureReason = "Campath evaluation produced an invalid pose.";
		return false;
	}
	return true;
}
bool EvaluateNamedRig(NamedCameraRig &, advancedfx::CameraPose &);
bool ApplyCameraPoseModifier(advancedfx::CameraPose &pose, const CamPath::Modifier &settings, double time)
{
	auto angles = pose.Rotation.ToQREulerAngles().ToQEulerAngles();
	CamPathValue value(pose.Position[0], pose.Position[1], pose.Position[2], angles.Pitch, angles.Yaw,
					   angles.Roll, pose.Fov);
	if (!CamPath::ApplyPoseModifier(value, settings, time))
		return false;
	pose.Position[0] = value.X;
	pose.Position[1] = value.Y;
	pose.Position[2] = value.Z;
	pose.Rotation = value.R;
	pose.Fov = std::clamp(value.Fov, 1.0, 179.0);
	return pose.Valid();
}
bool ValidClipModifiers(const std::vector<advancedfx::CameraClipModifier> &links)
{
	if (links.size() > 64)
		return false;
	for (const auto &link : links)
	{
		if (!link.Valid() || std::none_of(g_CameraModifiers.begin(), g_CameraModifiers.end(),
										  [&](const auto &m) { return m.Id == link.Id; }))
			return false;
	}
	return true;
}
bool ApplyClipModifiers(const advancedfx::CameraClip &clip, double time, advancedfx::CameraPose &pose)
{
	for (const auto &link : clip.Modifiers)
		if (link.Enabled && link.Influence > 0)
		{
			auto definition = std::find_if(g_CameraModifiers.begin(), g_CameraModifiers.end(),
										   [&](const auto &m) { return m.Id == link.Id; });
			if (definition == g_CameraModifiers.end())
				return false;
			auto settings = definition->Settings;
			settings.Begin = link.Begin;
			settings.End = link.End;
			settings.FadeIn = link.FadeIn;
			settings.FadeOut = link.FadeOut;
			settings.Strength *= link.Influence;
			if (!ApplyCameraPoseModifier(pose, settings, time - clip.Time))
				return false;
		}
	return pose.Valid();
}
// Evaluate once, after the underlying camera composite (including transitions).
// Keep the frozen outgoing history unmodified to avoid double-applying effects.
bool ApplySequenceModifiers(double time, advancedfx::CameraPose &pose)
{
 for (const auto &clip : g_SequenceModifiers)
 {
  if (!clip.Active(time)) continue;
  const auto definition = std::find_if(g_CameraModifiers.begin(), g_CameraModifiers.end(),
   [&](const auto &m) { return m.Id == clip.Definition; });
  if (definition == g_CameraModifiers.end()) return false;
  auto settings = definition->Settings;
  settings.Begin = 0;
  settings.End = clip.End - clip.Begin;
  settings.FadeIn = clip.FadeIn;
  settings.FadeOut = clip.FadeOut;
  settings.Strength *= clip.Influence;
  if (!ApplyCameraPoseModifier(pose, settings, time - clip.Begin)) return false;
 }
 return pose.Valid();
}
const advancedfx::CameraClip *CameraModifierClip(const NamedCameraRig &camera, double time)
{
	if ((!g_SequenceDemo.empty() && g_SequenceDemo != g_CameraDemoKey) ||
		(g_SequenceDemo.empty() && g_SequenceLevel != g_LevelInitCount))
		return nullptr;
	const advancedfx::CameraClip *selected = nullptr;
	for (const auto &clip : g_CameraClips)
		if (!clip.Campath && clip.Target == camera.Id)
		{
			if (!selected || clip.Time <= time)
				selected = &clip;
			if (clip.Time > time)
				break;
		}
	return selected;
}
bool EvaluateIndividualCamera(NamedCameraRig &camera, advancedfx::CameraPose &pose)
{
	if (!EvaluateNamedRig(camera, pose))
		return false;
	const auto *clip = CameraModifierClip(camera, g_CameraEvaluationTime);
	if (clip && !ApplyClipModifiers(*clip, g_CameraEvaluationTime, pose))
		return false;
	camera.LastWorld = pose;
	return true;
}
bool ConstrainModifiedCamera(NamedCameraRig &rig, const advancedfx::CameraPose &before,
							 advancedfx::CameraPose &pose)
{
	auto settings = rig.Rig.CollisionOverride.value_or(MirvCameraCollisionGet());
	if (!rig.Rig.Attached || !settings.Attached || g_BakingCamera ||
		AfxHookSource::CameraOverlay::SceneCachePreviewActive() || MirvCam_SequencePreviewActive())
		return true;
	double delta = 0;
	for (int a = 0; a < 3; ++a)
		delta += std::pow(pose.Position[a] - before.Position[a], 2);
	if (delta < 1e-12 && pose.Fov == before.Fov)
		return true;
	double pivot[3], root[3];
	void *entity = nullptr;
	if (!Mirv_Tf2_GetAttachAnchor(rig.Target.get(), pivot, entity, root))
		return false;
	settings.FrameFov = pose.Fov;
	settings.FrameAspect =
		g_Hook_VClient_RenderView.LastHeight > 0
			? double(g_Hook_VClient_RenderView.LastWidth) / g_Hook_VClient_RenderView.LastHeight
			: 16. / 9;
	const auto requested = pose;
	if (!MirvCameraCollisionConstrain(settings, entity, before.Position, pose.Position, pivot))
		return false;
	const double *target = nullptr;
	double aimTarget[3];
	if (rig.Aim && rig.Aim->Active)
	{
		const auto &point = rig.Aim->GetLastTargetOrigin();
		aimTarget[0] = point.X;
		aimTarget[1] = point.Y;
		aimTarget[2] = point.Z;
		target = aimTarget;
	}
	else if (!(rig.Aim && rig.Aim->IsControllingAngles()) && rig.Rig.Motion.PreserveFraming && rig.Follow.Valid)
		target = rig.Follow.FramingFocus;
	if (target)
	{
		const auto e = pose.Rotation.ToQREulerAngles().ToQEulerAngles();
		float angles[3] = {float(e.Pitch), float(e.Yaw), float(e.Roll)};
		if (MirvCameraAttachedReframe(requested.Position, pose.Position, target, angles))
			pose.Rotation = Afx::Math::Quaternion::FromQREulerAngles(
				Afx::Math::QREulerAngles::FromQEulerAngles({angles[0], angles[1], angles[2]}));
	}
	return pose.Valid();
}
bool EvaluateClipSource(const advancedfx::CameraClip &clip, double time, advancedfx::CameraPose &pose)
{
	if (clip.Campath)
	{
		if (!EvaluatePlaybackPose(time, pose, clip.Target))
			return false;
	}
	else
	{
		auto found = FindRig(std::to_string(clip.Target));
		if (found == g_CameraRigs.end())
		{
			g_CameraFailureReason = "A camera referenced by the sequence was removed.";
			return false;
		}
		if (!EvaluateNamedRig(found->second, pose))
			return false;
	}
 const auto before=pose;
 if(!ApplyClipModifiers(clip,time,pose))return false;
 if(!clip.Campath){auto camera=FindRig(std::to_string(clip.Target));if(camera!=g_CameraRigs.end())return ConstrainModifiedCamera(camera->second,before,pose);}
 return true;
}
// Recover the last available outgoing view from historical *entity* frames.
// Keep camera definitions and the current cached-preview view untouched.
bool RecoverCachedOutgoing(NamedCameraRig &rig, double start, double time,
						   advancedfx::CameraPose &pose, const advancedfx::CameraClip *clip = nullptr)
{
	std::vector<double> candidates;
	AfxHookSource::CameraOverlay::VisitCameraSceneFrames(
		[&](const auto &frames, std::uint64_t)
		{
			for (auto it = frames.rbegin(); it != frames.rend(); ++it)
				if (it->ClientTime >= start - .1 && it->ClientTime <= time + 1e-6 &&
					(std::any_of(it->Entities.begin(), it->Entities.end(),
						[&](const auto &entity) { return entity.Identity == rig.CacheIdentity; }) ||
					 std::any_of(it->Cameras.begin(), it->Cameras.end(),
						[&](const auto &camera) { return camera.Id == rig.Id && camera.Definition == rig.Definition; })))
					candidates.push_back(it->ClientTime);
		});
	std::sort(candidates.begin(), candidates.end(), std::greater<double>());
	if (candidates.size() > 128) candidates.resize(128);
	const auto savedFrame = g_BakeFrame;
	const bool savedBaking = g_BakingCamera;
	const double savedTime = g_CameraEvaluationTime;
	bool recovered = false;
	for (double sampleTime : candidates)
	{
		advancedfx::SceneCache::Frame frame;
		if (!AfxHookSource::CameraOverlay::SampleCameraScene(sampleTime, frame))
			continue;
		g_BakeFrame = std::make_shared<const advancedfx::SceneCache::Frame>(std::move(frame));
		g_BakingCamera = true;
		g_CameraEvaluationTime = sampleTime;
		auto probe = rig;
		if (probe.Aim) probe.Aim = probe.Aim->CloneState();
		recovered = clip ? EvaluateNamedRig(probe, pose) : EvaluateIndividualCamera(probe, pose);
		if (recovered && clip) recovered = ApplyClipModifiers(*clip, sampleTime, pose);
		if (recovered) break;
	}
	g_CameraEvaluationTime = savedTime;
	g_BakingCamera = savedBaking;
	g_BakeFrame = savedFrame;
	return recovered;
}
// Shared by explicit transitions, sequencer clips, preview and sequence export.
double CameraBlendEasing(double fraction, int curve)
{
	const double t = std::clamp(fraction, 0.0, 1.0);
	return curve == 1 ? t : curve == 2 ? t * t * t * (t * (t * 6 - 15) + 10) : t * t * (3 - 2 * t);
}
bool BlendCameraPoses(const advancedfx::CameraPose &from, const advancedfx::CameraPose &to, double fraction,
					  advancedfx::CameraPose &out, int curve = 0,
					  const advancedfx::CameraClip *clip = nullptr)
{
	if (!from.Valid() || !to.Valid() || !std::isfinite(fraction))
		return false;
	const double t = std::clamp(fraction, 0.0, 1.0);
	const double position = CameraBlendEasing(t, clip ? clip->BlendCurve : curve);
	const double rotation = CameraBlendEasing(t, clip ? clip->RotationCurve : curve);
	const double field = CameraBlendEasing(t, clip ? clip->FovCurve : curve);
	auto result = to;
	for (int i = 0; i < 3; ++i)
	{
		const double a = from.Position[i], b = to.Position[i];
		if (clip && clip->CurvedPath)
		{
			// Cubic Bezier with world-space offsets to the straight-line control points.
			const double c1 = a + (b - a) / 3 + clip->HandleOut[i];
			const double c2 = a + (b - a) * (2.0 / 3) + clip->HandleIn[i];
			const double u = 1 - position;
			result.Position[i] = u * u * u * a + 3 * u * u * position * c1 +
								 3 * u * position * position * c2 + position * position * position * b;
		}
		else
			result.Position[i] = a + position * (b - a);
	}
	auto a = from.Rotation.Normalized(), b = to.Rotation.Normalized();
	if (a.W * b.W + a.X * b.X + a.Y * b.Y + a.Z * b.Z < 0)
		b = Afx::Math::Quaternion(-b.W, -b.X, -b.Y, -b.Z);
	result.Rotation = a.Slerp(b, rotation).Normalized();
	result.Fov = from.Fov + field * (to.Fov - from.Fov);
	if (!result.Valid())
		return false;
	out = result;
	return true;
}
struct FrozenSequencePose
{
	double Start = 0;
	advancedfx::CameraPose Pose;
};
std::map<std::uint64_t, FrozenSequencePose> g_SequenceFrozenPoses;
advancedfx::CameraPose g_SequencePreviousPose;
double g_SequencePreviousTime = -std::numeric_limits<double>::infinity();
std::uint64_t g_SequenceFrozenRevision = ~std::uint64_t(0);
std::uint64_t g_SequenceFrozenEditRevision = ~std::uint64_t(0);
std::string g_SequenceFrozenDemo;

bool EvaluateSequenceComposite(double time, size_t limit, advancedfx::CameraPose &pose,
							   bool forceBoundarySample = false);
bool SequenceOutgoingAtStart(size_t index, double start, advancedfx::CameraPose &out,
							  bool allowLiveFallback = false, bool forceBoundarySample = false)
{
	advancedfx::SceneCache::Frame frame;
	const bool haveHistoricalFrame = AfxHookSource::CameraOverlay::SampleCameraScene(start, frame);
	if (!haveHistoricalFrame && !allowLiveFallback)
		return false; // Cached/baked evaluation must never substitute an unrelated live frame.

	const auto oldFrame = g_BakeFrame;
	const bool oldBaking = g_BakingCamera;
	const bool oldInspecting = g_InspectingSequence;
	const double oldTime = g_CameraEvaluationTime;
	const std::string oldFailure = g_CameraFailureReason;
	if (haveHistoricalFrame)
	{
		g_BakeFrame = std::make_shared<const advancedfx::SceneCache::Frame>(std::move(frame));
		g_BakingCamera = true;
	}
	else
	{
		// Deterministic sources such as campaths can be evaluated exactly at
		// the boundary. Attached sources use their current entity pose as the
		// live fallback when no historical Scene Cache sample is available.
		g_BakeFrame.reset();
		g_BakingCamera = false;
		g_InspectingSequence = true;
	}
	g_CameraEvaluationTime = start;
	const bool valid = EvaluateSequenceComposite(start, index, out, forceBoundarySample);
	g_CameraEvaluationTime = oldTime;
	g_InspectingSequence = oldInspecting;
	g_BakingCamera = oldBaking;
	g_BakeFrame = oldFrame;
	g_CameraFailureReason = oldFailure;
	return valid;
}
bool EvaluateSequenceComposite(double time, size_t limit, advancedfx::CameraPose &pose,
							   bool forceBoundarySample)
{
	if (!limit)
		return false;
	// Completed transitions replace the earlier composite entirely.
	size_t base = 0;
	for (size_t i = 1; i < limit; ++i)
	{
		const auto &clip = g_CameraClips[i];
		if (time < clip.TransitionStart())
			break;
		if (clip.Blend <= 0 || time >= clip.TransitionStart() + clip.Blend)
			base = i;
	}
	bool valid = EvaluateClipSource(g_CameraClips[base], time, pose);
	for (size_t i = base + 1; i < limit; ++i)
	{
		const auto &clip = g_CameraClips[i];
		const double start = clip.TransitionStart();
		if (time < start)
			break;
		advancedfx::CameraPose incoming;
		if (!EvaluateClipSource(clip, time, incoming))
			continue;
		if (clip.Blend <= 0 || time >= start + clip.Blend)
		{
			pose = incoming;
			valid = true;
			continue;
		}
		advancedfx::CameraPose outgoing = pose;
		bool haveOutgoing = valid;
		if (clip.FreezeOutgoing)
		{
			const bool cached = g_BakingCamera || AfxHookSource::CameraOverlay::SceneCachePreviewActive();
			if (cached)
				haveOutgoing = SequenceOutgoingAtStart(i, start, outgoing);
			else
			{
				auto frozen = g_SequenceFrozenPoses.find(clip.Id);
				if (frozen != g_SequenceFrozenPoses.end() && frozen->second.Start == start)
				{
					outgoing = frozen->second.Pose;
					haveOutgoing = true;
				}
				else if (forceBoundarySample)
				{
					// A seek may enter the transition without rendering its start.
					// Evaluate the outgoing composite at the boundary before blending.
					haveOutgoing = SequenceOutgoingAtStart(i, start, outgoing, true, true);
					if (haveOutgoing)
						g_SequenceFrozenPoses[clip.Id] = {start, outgoing};
				}
				else
				{
					// During continuous playback, release the last actually displayed
					// composite as the transition boundary is crossed.
					haveOutgoing = false;
					if (g_SequencePreviousTime < start && g_SequencePreviousPose.Valid())
					{
						outgoing = g_SequencePreviousPose;
						haveOutgoing = true;
					}
					if (haveOutgoing)
						g_SequenceFrozenPoses[clip.Id] = {start, outgoing};
				}
			}
		}
		else if (!haveOutgoing && i > 0 && !g_CameraClips[i - 1].Campath)
		{
			// Old projects retain their previous live-outgoing fallback semantics.
			const auto &previous = g_CameraClips[i - 1];
			auto rig = FindRig(std::to_string(previous.Target));
			if (rig != g_CameraRigs.end())
			{
				const bool cached = g_BakingCamera || AfxHookSource::CameraOverlay::SceneCachePreviewActive();
				haveOutgoing = cached
					? RecoverCachedOutgoing(rig->second, start, time, outgoing, &previous)
					: (outgoing = rig->second.LastWorld, outgoing.Valid());
				if (haveOutgoing && !cached)
					haveOutgoing = ApplyClipModifiers(previous, time, outgoing);
			}
		}
		if (haveOutgoing &&
			BlendCameraPoses(outgoing, incoming, (time - start) / clip.Blend, pose, clip.BlendCurve, &clip))
			valid = true;
		else
		{
			pose = incoming; // Missing outgoing boundary pose: cut, never freeze stale entities.
			valid = true;
		}
	}
	return valid;
}
bool EvaluateSequence(double time, advancedfx::CameraPose &pose)
{
	g_SequenceCamera = ~0ull;
	if ((!g_SequenceDemo.empty() && g_SequenceDemo != g_CameraDemoKey) ||
		(g_SequenceDemo.empty() && g_SequenceLevel != g_LevelInitCount))
	{
		g_CameraFailureReason = "The camera sequence belongs to another demo session.";
		return false;
	}
	if (g_CameraClips.empty())
		return false;
	const bool cached = g_BakingCamera || AfxHookSource::CameraOverlay::SceneCachePreviewActive();
	const bool frozenSourceChanged =
		g_SequenceFrozenRevision != g_CameraCaptureRevision ||
		g_SequenceFrozenEditRevision != g_TransitionGuideEditRevision ||
		g_SequenceFrozenDemo != g_CameraDemoKey;
	const bool firstSample = !std::isfinite(g_SequencePreviousTime);
	const bool rewound = time + 1e-6 < g_SequencePreviousTime;
	const bool demoSkipping = g_VEngineClient && g_VEngineClient->IsSkippingDemo();
	const bool discontinuous = firstSample || rewound || demoSkipping;
	if (!cached && (frozenSourceChanged || discontinuous))
	{
		// A backwards seek invalidates the chronological "previous sample", but
		// not a boundary pose already captured for this unchanged demo/project.
		// Retaining that pose lets a live Freeze outgoing transition be evaluated
		// again when scrubbing backwards into it. Source/capture edits still clear it.
		if (frozenSourceChanged)
		{
			g_SequenceFrozenPoses.clear();
			g_SequenceFrozenRevision = g_CameraCaptureRevision;
			g_SequenceFrozenEditRevision = g_TransitionGuideEditRevision;
			g_SequenceFrozenDemo = g_CameraDemoKey;
		}
		g_SequencePreviousPose = {};
		g_SequencePreviousTime = -std::numeric_limits<double>::infinity();
	}
	const bool forceBoundarySample = !cached &&
		(discontinuous || MirvCam_SequencePreviewActive());
	if (!EvaluateSequenceComposite(time, g_CameraClips.size(), pose, forceBoundarySample))
		return false;
	const advancedfx::CameraClip *displayed = &g_CameraClips.front();
	for (size_t i = 1; i < g_CameraClips.size(); ++i)
		if (time >= g_CameraClips[i].TransitionStart())
			displayed = &g_CameraClips[i];
		else
			break;
	if (!displayed->Campath)
		g_SequenceCamera = displayed->Target;
	if (!cached)
	{
		g_SequencePreviousTime = time;
		g_SequencePreviousPose = pose;
	}
 if (!ApplySequenceModifiers(time, pose))
 {
  g_CameraFailureReason = "Sequence adjustment produced an invalid camera pose.";
  return false;
 }
 return true;
}
// Draw-only transition trajectory sampling. The scene cache supplies exact
// historical entities; without cache, moving attachments are a current-scene
// approximation. All evaluator state is restored before returning.
std::vector<advancedfx::CameraGuideLine> TransitionGuideLinesInternal(std::uint64_t clipId)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	std::vector<advancedfx::CameraGuideLine> lines;
	if (clipId == ~std::uint64_t(0) || g_BakingCamera || g_CameraClips.size() < 2)
		return lines;
	size_t index = g_CameraClips.size();
	for (size_t i = 1; i < g_CameraClips.size(); ++i)
		if (g_CameraClips[i].Id == clipId)
		{
			index = i;
			break;
		}
	if (index == g_CameraClips.size())
		return lines;
	const auto &clip = g_CameraClips[index];
	if (clip.Blend <= 0 || clip.Blend > 3600 || !clip.ValidTransition())
		return lines;
	const double start = clip.TransitionStart();
	// A campath or fixed rig is deterministic at any time. Attached/aimed rigs
	// are not: evaluating their entity transform from the current live frame
	// while asking for a different sequencer timestamp draws a guide in the
	// wrong place, especially after dragging clips/envelopes to new times.
	// Use historical Scene Cache frames for *all* moving-source guides, even
	// when cached preview is not selected. Without complete coverage, hide
	// the guide instead of showing a misleading approximate trajectory.
	bool movingSource = false;
	for (size_t i = 0; i <= index; ++i)
		if (!g_CameraClips[i].Campath)
		{
			auto rig = FindRig(std::to_string(g_CameraClips[i].Target));
			if (rig == g_CameraRigs.end())
				return lines;
			movingSource |= rig->second.Rig.Attached || bool(rig->second.AimTarget) ||
				(rig->second.Aim && (rig->second.Aim->Active || rig->second.Aim->SoftDeactivate));
		}
	const bool historical = movingSource || AfxHookSource::CameraOverlay::SceneCachePreviewActive();
	// Avoid updating any live tracking, aiming or frozen-release history while
	// building a visualization. A guide must never influence the shot itself.
	auto oldRigs = g_CameraRigs;
	for (auto &entry : g_CameraRigs)
		entry.second = CloneCameraDefinition(entry.second);
	const auto oldFrozen = g_SequenceFrozenPoses;
	const auto oldPose = g_SequencePreviousPose;
	const double oldPreviousTime = g_SequencePreviousTime;
	const bool oldInspecting = g_InspectingSequence, oldBaking = g_BakingCamera;
	const auto oldFrame = g_BakeFrame;
	const double oldTime = g_CameraEvaluationTime;
	const int oldEvaluationFrame = g_CameraEvaluationFrame;
	const auto oldFailure = g_CameraFailureReason;
	// The first guide sample is the release boundary, so live frozen sources
	// start from their own composite rather than the last viewport render.
	g_SequenceFrozenPoses.clear();
	g_SequencePreviousPose = {};
	g_SequencePreviousTime = -std::numeric_limits<double>::infinity();
	g_InspectingSequence = true;
	g_CameraEvaluationFrame = -1;
	// An odd interval count puts a dash at BOTH boundaries (12 dashes, 11 gaps).
	constexpr int steps = 23;
	std::array<advancedfx::CameraPose, steps + 1> samples{};
	bool complete = true;
	for (int i = 0; i <= steps; ++i)
	{
		const double time = start + clip.Blend * (double(i) / steps);
		g_CameraEvaluationTime = time;
		g_BakingCamera = historical;
		if (historical)
		{
			advancedfx::SceneCache::Frame frame;
			if (!AfxHookSource::CameraOverlay::SampleCameraScene(time, frame))
			{
				complete = false;
				break;
			}
			g_BakeFrame = std::make_shared<const advancedfx::SceneCache::Frame>(std::move(frame));
		}
		// The first sample is the transition boundary. For a frozen outgoing
		// transition, preserve that exact pre-transition composite: the guide
		// sampler intentionally starts with an empty frozen-pose cache and has
		// no chronological viewport sample to release.
		if (i == 0)
		{
			advancedfx::CameraPose outgoing;
			if (!EvaluateSequenceComposite(start, index, outgoing, true))
			{
				complete = false;
				break;
			}
			if (clip.FreezeOutgoing)
				g_SequenceFrozenPoses[clip.Id] = {start, outgoing};
		}
		// The incoming target and outgoing composite both need to exist;
		// otherwise a stale base camera can masquerade as the trajectory.
		advancedfx::CameraPose target;
		if (!EvaluateClipSource(clip, time, target) ||
			!EvaluateSequenceComposite(time, index + 1, samples[i]) || !samples[i].Valid())
		{
			complete = false;
			break;
		}
		if (!historical)
		{
			g_SequencePreviousPose = samples[i];
			g_SequencePreviousTime = time;
		}
  if (!ApplySequenceModifiers(time, samples[i])) { complete = false; break; }
	}
	if (complete)
	for (int i = 1; i <= steps; i += 2)
	{
		advancedfx::CameraGuideLine line;
		for (int axis = 0; axis < 3; ++axis)
		{
			line.A[axis] = samples[i - 1].Position[axis];
			line.B[axis] = samples[i].Position[axis];
		}
		lines.push_back(line); // Alternating segments produce a dashed 3D guide.
	}
	g_CameraRigs = std::move(oldRigs);
	g_SequenceFrozenPoses = oldFrozen;
	g_SequencePreviousPose = oldPose;
	g_SequencePreviousTime = oldPreviousTime;
	g_InspectingSequence = oldInspecting;
	g_BakingCamera = oldBaking;
	g_BakeFrame = oldFrame;
	g_CameraEvaluationTime = oldTime;
	g_CameraEvaluationFrame = oldEvaluationFrame;
	g_CameraFailureReason = oldFailure;
	return lines;
}

bool EvaluateCameraAim(NamedCameraRig &camera, advancedfx::CameraPose &pose)
{
	if (!camera.Aim)
		return true;
	const bool cached = g_BakingCamera || AfxHookSource::CameraOverlay::SceneCachePreviewActive();
	// Preview evaluates frozen targets without advancing the live aiming history.
	const bool inspecting = cached || g_InspectingSequence;
	auto sampledAim = inspecting ? camera.Aim->CloneSettings() : nullptr;
	auto &aim = sampledAim ? *sampledAim : *camera.Aim;
	if (inspecting)
		aim.SnapTo = true;
	if (!aim.IsControllingAngles() || (!aim.Active && inspecting))
	{
		if (!inspecting)
			camera.AimTime = -1;
		return true;
	}
	Vector3 target;
	const Vector3 *overrideTarget = nullptr;
	if (aim.Active && aim.Source_get())
	{
		SOURCESDK::Vector origin;
		SOURCESDK::QAngle angles;
		if (aim.HasTf2EntitySource())
		{
			advancedfx::CameraPose targetPose;
			if (!camera.AimTarget || !RigTarget(*camera.AimTarget, targetPose))
				return false;
			origin.x = float(targetPose.Position[0]);
			origin.y = float(targetPose.Position[1]);
			origin.z = float(targetPose.Position[2]);
			const auto a = targetPose.Rotation.ToQREulerAngles().ToQEulerAngles();
			angles.x = float(a.Pitch);
			angles.y = float(a.Yaw);
			angles.z = float(a.Roll);
		}
		else if (cached || !aim.Source_get()->CalcVecAng(origin, angles))
			return false;
		double forward[3], right[3], up[3];
		MakeVectors(angles.z, angles.x, angles.y, forward, right, up);
		target = Vector3(origin.x + aim.OffSet.X * forward[0] + aim.OffSet.Y * right[0] + aim.OffSet.Z * up[0],
						 origin.y + aim.OffSet.X * forward[1] + aim.OffSet.Y * right[1] + aim.OffSet.Z * up[1],
						 origin.z + aim.OffSet.X * forward[2] + aim.OffSet.Y * right[2] + aim.OffSet.Z * up[2]);
		if (!std::isfinite(target.X) || !std::isfinite(target.Y) || !std::isfinite(target.Z))
			return false;
		overrideTarget = &target;
	}
	auto angles = pose.Rotation.ToQREulerAngles().ToQEulerAngles();
	const double time = inspecting ? g_CameraEvaluationTime : MirvCameraAttachedSampleTime(g_CameraEvaluationTime);
	if (!inspecting && !camera.AimDirty && camera.AimCached == cached && camera.AimTime == time &&
		(g_CameraEvaluationFrame < 0 || camera.AimFrame == g_CameraEvaluationFrame))
	{
		pose.Rotation = camera.AimRotation;
		return true;
	}
	double delta = time - camera.AimTime;
	// Follow and aiming share scene time while it advances. A render frame can
	// contain several distinct camera times (subframes, seeking or recording).
	// Match the existing follow controller's continuity window; a slow frame
	// must not reset aim to the raw bone orientation while follow keeps running.
	if (inspecting || camera.AimTime < 0 || camera.AimCached != cached || delta < 0 ||
		delta > MirvCameraAttachedState::MaxContinuousGap)
	{
		aim.Reset(angles.Pitch, angles.Yaw, angles.Roll);
		delta = 1.0 / 66;
	}
	// Only a frozen scene uses render time, so paused aiming can settle without
	// advancing attachment motion. Repeated samples of the same frame/time
	// already returned above and cannot consume another smoothing step.
	if (delta == 0)
		delta = !inspecting && g_CameraEvaluationFrame >= 0 && std::isfinite(g_CameraEvaluationStep) &&
						g_CameraEvaluationStep > 0
					? g_CameraEvaluationStep
					: 1.0 / 66;
	if (aim.Aim(delta, Vector3(pose.Position[0], pose.Position[1], pose.Position[2]), angles.Pitch, angles.Yaw,
				angles.Roll, overrideTarget))
		pose.Rotation = Afx::Math::Quaternion::FromQREulerAngles(Afx::Math::QREulerAngles::FromQEulerAngles(angles));
	if (inspecting)
		return pose.Valid();
	camera.AimTime = time;
	camera.AimFrame = g_CameraEvaluationFrame;
	camera.AimCached = cached;
	camera.AimRotation = pose.Rotation;
	camera.AimDirty = false;
	return pose.Valid();
}
bool FinishCameraPose(NamedCameraRig &rig, advancedfx::CameraPose &pose)
{
	rig.BaseWorld = pose;
 const auto before=pose;
	for (const auto &link : rig.Modifiers)
		if (link.Enabled && link.Influence > 0)
		{
			auto definition = std::find_if(g_CameraModifiers.begin(), g_CameraModifiers.end(),
										   [&](const auto &m) { return m.Id == link.Id; });
			if (definition == g_CameraModifiers.end())
				return false;
			auto settings = definition->Settings;
			settings.Strength *= link.Influence;
			if (!ApplyCameraPoseModifier(pose, settings, g_CameraEvaluationTime))
				return false;
		}
 if(!ConstrainModifiedCamera(rig,before,pose))return false;
	if (!pose.Valid())
		return false;
	rig.LastWorld = pose;
	rig.Available = true;
	return true;
}
bool EvaluateNamedRig(NamedCameraRig &rig, advancedfx::CameraPose &pose)
{
	rig.Available = false;
	if (rig.Aim && rig.Aim->Active &&
		(g_BakingCamera || AfxHookSource::CameraOverlay::SceneCachePreviewActive()))
	{
		auto frame = g_BakingCamera ? g_BakeFrame : AfxHookSource::CameraOverlay::SceneCacheView();
		if (frame)
			for (const auto &sample : frame->Cameras)
				if (sample.Id == rig.Id && sample.Definition == rig.Definition)
				{
					pose = sample.HasBasePose ? sample.BasePose : sample.Pose;
					return FinishCameraPose(rig, pose);
				}
	}
	const auto camera = "Camera " + std::to_string(rig.Id) + ": ";
	if (rig.Rig.Attached ? !EvaluateAttachedRig(rig, g_CameraEvaluationTime, pose)
						 : !rig.Rig.Evaluate(nullptr, pose, g_CameraEvaluationTime))
	{
		g_CameraFailureReason = camera + "attachment target or follow history is unavailable.";
		rig.Follow.Valid = false;
		return false;
	}
	if (!EvaluateCameraAim(rig, pose))
	{
		if (rig.Aim && rig.Aim->Source_get() && !rig.Aim->HasTf2EntitySource() &&
			AfxHookSource::CameraOverlay::SceneCachePreviewActive())
			g_CameraFailureReason = camera + "custom aim sources currently need live playback.";
		else
			g_CameraFailureReason =
				camera +
				((g_BakingCamera || AfxHookSource::CameraOverlay::SceneCachePreviewActive())
					 ? "tracking has no recorded camera sample or cached target pose. Record the tracked "
					   "camera/target over this range, or disable its aiming to bake the fixed orientation."
					 : "aim target is unavailable.");
		return false;
	}
	return FinishCameraPose(rig, pose);
}

bool EditCameraPose(const std::string &name, NamedCameraRig &camera, const advancedfx::CameraPose &pose)
{
	if (!pose.Valid())
		return false;
	if (camera.Rig.Attached)
	{
		advancedfx::CameraPose target;
		double pivot[3], root[3], rootAngles[3];
		if (!CameraAttachmentTarget(camera, CameraAuthoringTime(), target, pivot, root, rootAngles) ||
			!camera.Rig.Attach(pose, target, camera.Rig.InheritRotation, CameraAuthoringTime(), pivot))
			return false;
		CaptureBoneReference(camera, target, pivot, root, rootAngles);
	}
	else
		camera.Rig.Pose = pose;
	camera.Follow = {};
	camera.FollowCache.reset();
	camera.AimTime = -1;
	camera.LastWorld = camera.BaseWorld = pose;
	camera.Available = true;
	if (camera.Rig.Attached && g_LegacyCameraName == name && g_MirvCamAttachCalc == camera.Target.get() &&
		g_MirvCam.Source_get() == camera.Target.get())
	{
		MirvCam_ReleaseLiveAttachment();
		g_LegacyCameraName.clear();
		g_MirvCam.m_OffsetForwad = g_MirvCam.m_OffsetLeft = g_MirvCam.m_OffsetUp = 0;
		g_MirvCam.m_OffsetForwardRot = g_MirvCam.m_OffseLeftRot = g_MirvCam.m_OffsetUpRot = 0;
		if (g_CameraSource == CameraSource::Legacy)
		{
			g_CameraRigName = name;
			g_CameraSource = CameraSource::Rig;
			g_LastRigPose = pose;
		}
	}
	if (g_EditingCameraName == name)
		g_EditingCameraName.clear();
	return true;
}
void CameraStorageCommand(advancedfx::ICommandArgs *args)
{
	SyncRigLevel();
	int argc = args->ArgC();
	if (argc == 2 && !_stricmp(args->ArgV(1), "list"))
	{
		for (auto camera : OrderedCameras())
			Tier0_Msg("%zu: %s (%s)%s\n", CameraIndex(camera->second.Id),
					  CameraDisplayName(camera->first, camera->second).c_str(),
					  camera->second.Rig.Attached ? "attached" : "fixed",
					  g_CameraSource == CameraSource::Rig && g_CameraRigName == camera->first ? " [viewing]"
																							  : "");
		Tier0_Msg("Camera controller: %s%s\n", g_CameraSource == CameraSource::Legacy ? "legacy" : "camera",
				  g_RigUnavailable ? "; source unavailable (holding last valid pose)" : "");
		return;
	}
	if (argc == 3)
	{
		const std::string name = args->ArgV(2);
		const char *action = args->ArgV(1);
		if (!_stricmp(action, "add"))
		{
			if (name.empty() || name.size() > 128 || g_CameraRigs.count(name) || g_CameraRigs.size() >= 128 ||
				std::all_of(name.begin(), name.end(), [](unsigned char c) { return c >= '0' && c <= '9'; }) ||
				std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; }))
			{
				Tier0_Warning("Use a unique camera name of 1..128 bytes (maximum 128 rigs).\n");
				return;
			}
			NamedCameraRig rig;
			rig.Id = g_NextCameraId++;
			rig.AttachMode = g_MirvCamAttachMode;
			rig.Rig.Pose = RigCapture();
			if (!rig.Rig.Pose.Valid())
				return;
			rig.LastWorld = rig.BaseWorld = rig.Rig.Pose;
			g_CameraRigs.emplace(name, std::move(rig));
			g_LastRigPose = g_CameraRigs.at(name).Rig.Pose;
			g_CameraRigName = name;
			g_CameraSource = CameraSource::Rig;
			g_RigPreview = true;
			g_RigNavigation = true;
			g_RigUnavailable = false;
			return;
		}
		auto found = FindCameraReference(name);
		if (found == g_CameraRigs.end())
		{
			Tier0_Warning("Unknown camera.\n");
			return;
		}
		if (!_stricmp(action, "remove"))
		{
			const bool browsing =
				g_RigPreview && g_CameraSource == CameraSource::Rig && g_CameraRigName == found->first;
			if (g_CameraSource == CameraSource::Rig && g_CameraRigName == found->first)
				MirvCam_EndRigPreview();
			if (g_EditingCameraName == found->first)
				g_EditingCameraName.clear();
			if (g_LegacyCameraName == found->first)
			{
				if (MirvCam_ReleaseLiveAttachment() && g_CameraSource == CameraSource::Legacy &&
					!MirvCampathPreview_IsActive())
				{
					g_LastRigPose = RigCapture();
					g_CameraSource = CameraSource::Rig;
					MirvCam_EndRigPreview();
				}
				g_LegacyCameraName.clear();
			}
			g_CameraRigs.erase(found);
			if (browsing)
				MirvCam_SetPreviewNavigation(true);
			return;
		}
		if (!_stricmp(action, "capture"))
		{
			if (!MirvCam_CameraAction("capture", found->second.Id))
				Tier0_Warning("Camera target unavailable or pose invalid; camera retained.\n");
			return;
		}
	}
	if (argc == 10 && !_stricmp(args->ArgV(1), "edit"))
	{
		auto found = FindCameraReference(args->ArgV(2));
		if (found == g_CameraRigs.end())
		{
			Tier0_Warning("Unknown camera.\n");
			return;
		}
		double values[7];
		for (int i = 0; i < 7; ++i)
		{
			char *end = nullptr;
			values[i] = std::strtod(args->ArgV(i + 3), &end);
			if (end == args->ArgV(i + 3) || *end || !std::isfinite(values[i]))
			{
				Tier0_Warning("Pose values must be finite numbers.\n");
				return;
			}
		}
		advancedfx::CameraPose pose;
		for (int i = 0; i < 3; ++i)
			pose.Position[i] = values[i];
		pose.Rotation = Afx::Math::Quaternion::FromQREulerAngles(
			Afx::Math::QREulerAngles::FromQEulerAngles({values[3], values[4], values[5]}));
		pose.Fov = values[6];
		if (!pose.Valid())
		{
			Tier0_Warning("FOV must be 1..179 degrees.\n");
			return;
		}
		if (!EditCameraPose(found->first, found->second, pose))
			Tier0_Warning("Camera target unavailable; pose retained.\n");
		return;
	}
	Tier0_Msg(
		"mirv_cam add [name] - Add a camera at the current view.\n"
		"mirv_cam list - List session cameras.\n"
		"mirv_cam undo - Undo a camera edit.\n"
		"mirv_cam redo - Redo a camera edit.\n"
		"mirv_cam capture [index/name] - Recapture a camera (selected if omitted) from the current view.\n"
		"mirv_cam remove [index/name] - Remove a camera, or the selected camera when omitted.\n"
		"mirv_cam edit <index/name> [...] - Edit a camera.\n");
}
// Legacy attach remains the live evaluator (including follow/collision). Keep an
// independent camera definition so the same attachment is available in preview.
bool RegisterAttachedCamera(IMirvVecAngCalc *calc, int entity, int mode, const advancedfx::CameraPose &world)
{
	CameraEditTransaction history;
	SyncRigLevel();
	auto edited = g_CameraRigs.find(g_EditingCameraName);
	if (!calc || !world.Valid() || (edited == g_CameraRigs.end() && g_CameraRigs.size() >= 128))
		return false;
	NamedCameraRig attached;
	if (edited != g_CameraRigs.end())
	{
		attached.Aim = edited->second.Aim;
		attached.AimTarget = edited->second.AimTarget;
		attached.Rig.Motion = edited->second.Rig.Motion;
	}
	calc->AddRef();
	attached.Target = std::shared_ptr<IMirvVecAngCalc>(calc, [](IMirvVecAngCalc *p) { p->Release(); });
	attached.EntityAddress = entity;
	attached.AttachMode = mode;
	attached.TargetLevel = g_LevelInitCount;
	attached.DemoKey = g_VEngineClient && g_VEngineClient->IsPlayingDemo() ? g_CameraDemoKey : std::string{};
	attached.TargetModel = Mirv_Tf2_CameraTargetModel(entity);
	attached.TargetHandle = RigEntityHandle(entity);
	int user = 0;
	attached.CacheIdentity = Mirv_Tf2_GetPlayerInfo(entity, nullptr, 0, &user) && user > 0
								 ? std::uint64_t(user)
								 : (std::uint64_t(1) << 63) | attached.TargetHandle;
	advancedfx::CameraPose target;
	double pivot[3], root[3], rootAngles[3];
	if (!CameraAttachmentTarget(attached, CameraAuthoringTime(), target, pivot, root, rootAngles) ||
		!attached.Rig.Attach(world, target, true, CameraAuthoringTime(), pivot))
		return false;
	CaptureBoneReference(attached, target, pivot, root, rootAngles);
	attached.LastWorld = attached.BaseWorld = world;
	std::string name;
	if (edited != g_CameraRigs.end())
	{
		name = edited->first;
		attached.Id = edited->second.Id;
	}
	else
	{
		while (g_CameraRigs.count("Camera " + std::to_string(g_NextCameraId)))
			++g_NextCameraId;
		attached.Id = g_NextCameraId++;
		name = "Camera " + std::to_string(attached.Id);
	}
	g_CameraRigs.insert_or_assign(name, std::move(attached));
	g_CameraRigName = g_LegacyCameraName = name;
	g_EditingCameraName.clear();
	g_RigNavigation = true;
	Tier0_Msg("Attached camera %zu: %s.\n", CameraIndex(g_CameraRigs.at(name).Id),
			  CameraDisplayName(name, g_CameraRigs.at(name)).c_str());
	return true;
}
void ClearCameraAttachment(bool liveSource)
{
	const auto name =
  (g_CameraSource == CameraSource::Rig || g_RigPreview || !g_EditingCameraName.empty())
   ? g_CameraRigName : g_LegacyCameraName;
	auto found = g_CameraRigs.find(name);
	if (found != g_CameraRigs.end() && found->second.Rig.Attached)
	{
		advancedfx::CameraPose pose;
		const bool live =
			liveSource && !MirvCampathPreview_IsActive() && g_EditingCameraName.empty() && name == g_LegacyCameraName;
		if (live)
			pose = RigCapture();
		else if (!EvaluateNamedRig(found->second, pose))
			pose = found->second.LastWorld;
		found->second.Rig.Pose = pose;
		found->second.Rig.Attached = false;
		found->second.Target.reset();
		if (live)
		{
			g_LastRigPose = pose;
			g_CameraSource = CameraSource::Rig;
			MirvCam_EndRigPreview();
		}
	}
	g_LegacyCameraName.clear();
}
} // namespace
// Public linkage for the D3D9 campath renderer (a separate translation unit).
// The implementation itself stays private to the camera evaluator.
std::vector<advancedfx::CameraGuideLine> MirvCam_TransitionGuideLines(std::uint64_t clipId)
{
	return TransitionGuideLinesInternal(clipId);
}
// Geometry is a function of authored definitions, paths and historical scene
// data, not the current playhead, selection or render frame. Keep only line
// geometry (including empty/failed results); never retain cloned engine rigs.
std::vector<advancedfx::CameraTransitionGuide> MirvCam_CachedTransitionGuides(std::uint64_t selected, bool &allowBuild)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (g_BakingCamera) return {};
	struct PathStamp
	{
		std::uint64_t Id, Revision;
		const void *Identity;
		double Offset;
		bool operator==(const PathStamp &o) const
		{ return Id == o.Id && Revision == o.Revision && Identity == o.Identity && Offset == o.Offset; }
	};
	struct Entry
	{
		bool Historical = false, Ready = false;
		std::vector<advancedfx::CameraGuideLine> Lines;
	};
	struct Cache
	{
		std::uint64_t Edit = ~std::uint64_t(0), Capture = ~std::uint64_t(0), Scene = ~std::uint64_t(0);
		int Level = -1, Width = 0, Height = 0;
		bool Preview = false;
		std::string Demo;
		std::vector<PathStamp> Paths;
		std::vector<advancedfx::CameraClip> Clips;
		std::vector<Entry> Entries;
		size_t Next = 1, SceneCount = 0;
		double SceneFirstDemo = 0, SceneLastClient = 0;
		bool SceneSorted = false;
	};
	static Cache cache;
	auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
	std::vector<PathStamp> stamps;
	// Only source paths in the sequence matter; key selection does not change geometry.
	for (size_t i = 0; i < paths.GetCount(); ++i)
	{
		const auto id = paths.GetId(i);
		if (std::none_of(g_CameraClips.begin(), g_CameraClips.end(),
			[&](const auto &c){ return c.Campath && c.Target == id; })) continue;
		if (auto path = paths.GetPath(i))
			stamps.push_back({id, path->GetGeometryRevision(), path, path->GetOffset()});
	}
	const bool preview = AfxHookSource::CameraOverlay::SceneCachePreviewActive();
	const bool changed = cache.Edit != g_TransitionGuideEditRevision || cache.Capture != g_CameraCaptureRevision ||
		cache.Level != g_LevelInitCount || cache.Demo != g_CameraDemoKey || cache.Preview != preview ||
		cache.Width != g_Hook_VClient_RenderView.LastWidth || cache.Height != g_Hook_VClient_RenderView.LastHeight ||
		cache.Paths != stamps || cache.Clips != g_CameraClips;
	if (changed)
	{
		cache.Edit = g_TransitionGuideEditRevision; cache.Capture = g_CameraCaptureRevision;
		cache.Level = g_LevelInitCount; cache.Demo = g_CameraDemoKey; cache.Preview = preview;
		cache.Width = g_Hook_VClient_RenderView.LastWidth; cache.Height = g_Hook_VClient_RenderView.LastHeight;
		cache.Paths = std::move(stamps); cache.Clips = g_CameraClips;
		cache.Entries.assign(cache.Clips.size(), {});
		cache.Next = 1;
		bool historical = preview;
		for (size_t i = 0; i < cache.Clips.size(); ++i)
		{
			const auto &clip = cache.Clips[i];
			if (!clip.Campath)
			{
				auto rig = FindRig(std::to_string(clip.Target));
				if (rig != g_CameraRigs.end())
					historical |= rig->second.Rig.Attached || bool(rig->second.AimTarget) ||
						(rig->second.Aim && (rig->second.Aim->Active || rig->second.Aim->SoftDeactivate));
			}
			cache.Entries[i].Historical = historical;
			cache.Entries[i].Ready = !i || clip.Blend <= 0;
		}
	}
	if (std::any_of(cache.Entries.begin(), cache.Entries.end(), [](const auto &e){ return e.Historical; }))
	{
		AfxHookSource::CameraOverlay::VisitCameraSceneFrames([&](const auto &frames, std::uint64_t revision)
		{
			if (cache.Scene == revision) return;
			// Append-only capture cannot change samples strictly before its old
			// tail. Verify the same prefix and strictly increasing new client times.
			// Clear, trim, seek, or other changes invalidate historical geometry.
			bool append = cache.SceneSorted && cache.SceneCount && frames.size() > cache.SceneCount &&
				revision > cache.Scene && revision - cache.Scene == frames.size() - cache.SceneCount &&
				frames.front().DemoTime == cache.SceneFirstDemo &&
				frames[cache.SceneCount - 1].ClientTime == cache.SceneLastClient;
			if (append)
				for (size_t i = cache.SceneCount; i < frames.size(); ++i)
					if (!(frames[i].ClientTime > frames[i - 1].ClientTime + 1e-6))
					{ append = false; break; }
			const double last = frames.empty() ? 0 : frames.back().ClientTime;
			for (size_t i = 1; i < cache.Entries.size(); ++i)
			{
				auto &entry = cache.Entries[i];
				if (!entry.Historical || !entry.Ready || cache.Clips[i].Blend <= 0) continue;
				if (append)
				{
					const double end = cache.Clips[i].TransitionStart() + cache.Clips[i].Blend;
					// Recovery can inspect candidates up to time + 1e-6.
					if (end + 1e-6 <= cache.SceneLastClient) continue;
					// A previously unavailable future envelope cannot become
					// complete until its endpoint enters recorded coverage.
					if (entry.Lines.empty() && end > last) continue;
				}
				entry.Ready = false;
				entry.Lines.clear();
			}
			cache.Scene = revision;
			cache.SceneCount = frames.size();
			cache.SceneFirstDemo = frames.empty() ? 0 : frames.front().DemoTime;
			cache.SceneLastClient = last;
			cache.SceneSorted = append || std::is_sorted(frames.begin(), frames.end(),
				[](const auto &a, const auto &b){ return a.ClientTime < b.ClientTime; });
		});
	}
	// At most one expensive evaluation per drawing snapshot. Prefer the
	// selected transition on authored edits; otherwise rotate to avoid starvation.
	if (allowBuild && cache.Entries.size() > 1)
	{
		size_t build = 0;
		if (changed)
			for (size_t i = 1; i < cache.Entries.size(); ++i)
				if (!cache.Entries[i].Ready && cache.Clips[i].Id == selected) { build = i; break; }
		if (!build)
			for (size_t n = 0; n < cache.Entries.size() - 1; ++n)
			{
				const size_t i = 1 + (cache.Next - 1 + n) % (cache.Entries.size() - 1);
				if (!cache.Entries[i].Ready) { build = i; break; }
			}
		if (build)
		{
			allowBuild = false;
			auto &entry = cache.Entries[build];
			entry.Lines = TransitionGuideLinesInternal(cache.Clips[build].Id);
			entry.Ready = true;
			cache.Next = 1 + build % (cache.Entries.size() - 1);
		}
	}
	std::vector<advancedfx::CameraTransitionGuide> result;
	for (size_t i = 1; i < cache.Entries.size(); ++i)
		if (cache.Entries[i].Ready && !cache.Entries[i].Lines.empty())
			result.push_back({cache.Clips[i].Id, i, cache.Entries[i].Lines});
	return result;
}
void MirvCam_CaptureCameras(double time, int frame, double step,
							std::vector<advancedfx::SceneCache::CameraSample> &samples)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (AfxHookSource::CameraOverlay::SceneCachePreviewActive())
		return;
	SyncRigLevel();
	const auto previousTime = g_CameraEvaluationTime;
	const auto previousFrame = g_CameraEvaluationFrame;
	const auto previousStep = g_CameraEvaluationStep;
	const auto failure = g_CameraFailureReason;
	g_CameraEvaluationTime = time;
	g_CameraEvaluationFrame = frame;
	g_CameraEvaluationStep = step;
	for (auto &entry : g_CameraRigs)
		if (entry.second.Aim && entry.second.Aim->Active)
		{
			advancedfx::CameraPose pose;
			if (EvaluateNamedRig(entry.second, pose))
				samples.push_back(
					{entry.second.Id, entry.second.Definition, pose, entry.second.BaseWorld, true});
		}
	g_CameraEvaluationTime = previousTime;
	g_CameraEvaluationFrame = previousFrame;
	g_CameraEvaluationStep = previousStep;
	g_CameraFailureReason = failure;
}
bool MirvCam_EvaluateRig(double clientTime, advancedfx::CameraPose &pose, int frame, double frameStep)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	struct InspectionScope
	{
		bool Previous = g_InspectingSequence;
		~InspectionScope()
		{
			g_InspectingSequence = Previous;
		}
	} inspection;
	g_InspectingSequence = MirvCam_SequencePreviewActive();
	clientTime = AfxHookSource::CameraOverlay::EditingClientTime(clientTime);
	if (MirvCam_SequencePreviewActive())
	{
		if (AfxHookSource::CameraOverlay::SceneCachePreviewActive())
			g_SequencePreviewTime = clientTime;
		else
			clientTime = g_SequencePreviewTime;
	}
	g_BlendLastTime = clientTime;
	g_CameraEvaluationTime = clientTime;
	g_CameraEvaluationFrame = frame;
	g_CameraEvaluationStep = frameStep;
	for (auto &entry : g_CameraRigs)
		if (entry.second.Rig.Attached && entry.second.TargetLevel != g_LevelInitCount)
			TryRebindCamera(entry.second);
	for (auto &entry : g_CameraRigs)
	{
		auto &camera = entry.second;
		const bool warmFollow =
			camera.Rig.Attached &&
			(camera.Rig.Motion.FollowHalfLife > 0 || camera.Rig.Motion.BoneHalfLife > 0 || camera.Rig.Motion.RotationHalfLife > 0) &&
			!g_InspectingSequence && !AfxHookSource::CameraOverlay::SceneCachePreviewActive() &&
			(!camera.Follow.Valid || camera.Follow.Time != MirvCameraAttachedSampleTime(clientTime));
		if (warmFollow ||
			(camera.Aim && (camera.Aim->Active || camera.Aim->SoftDeactivate) &&
			 (camera.AimDirty || camera.AimTime != MirvCameraAttachedSampleTime(clientTime) || (frame >= 0 && camera.AimFrame != frame))))
		{
			advancedfx::CameraPose background;
			EvaluateNamedRig(camera, background);
		}
	}
	if (!g_RigPreview && g_CameraSource == CameraSource::Rig)
		if (auto input = g_Hook_VClient_RenderView.m_MirvInput)
			if (input->GetCameraControlMode())
				return false;
	if (g_SequencePlaying && !g_RigPreview)
	{
		auto input = g_Hook_VClient_RenderView.m_MirvInput;
		if (MirvCampathPreview_IsActive() || (input && input->GetCameraControlMode()))
			return false;
		g_CameraSource = CameraSource::Sequence;
	}
	if (g_CameraSource == CameraSource::Legacy)
	{
		g_RigUnavailable = false;
		return false;
	}
	g_CameraFailureReason.clear();
	advancedfx::CameraPose evaluated;
	auto found = g_CameraRigs.find(g_CameraRigName);
	const bool valid =
		g_CameraSource == CameraSource::Sequence ? EvaluateSequence(clientTime, evaluated)
		: g_CameraSource == CameraSource::Playback
			? EvaluatePlaybackPose(clientTime, evaluated, g_CampathSourceId)
			: found != g_CameraRigs.end() && EvaluateIndividualCamera(found->second, evaluated);
	if (!valid && g_CameraFailureReason.empty())
		g_CameraFailureReason = "The selected camera no longer exists.";
	std::string failure = valid ? std::string{} : "Incoming source: " + g_CameraFailureReason;
	bool blendValid = valid;
	if (valid && (!g_BlendFromCamera.empty() || g_BlendFromPlayback || g_BlendFromView))
	{
		if (!g_BlendStarted)
		{
			g_BlendStart = clientTime;
			g_BlendStarted = true;
		}
		const double fraction = (std::max)(0.0, (std::min)(1.0, (clientTime - g_BlendStart) / g_BlendDuration));
		if (fraction < 1)
		{
			auto outgoing = g_CameraRigs.find(g_BlendFromCamera);
			advancedfx::CameraPose from;
			blendValid = g_BlendFromView ? true
						 : g_BlendFromPlayback ? EvaluatePlaybackPose(clientTime, from, g_BlendPathId)
						 : outgoing != g_CameraRigs.end() &&
						   EvaluateIndividualCamera(outgoing->second, from);
			if (!g_BlendFromView && blendValid)
				g_BlendViewPose = from; // Hold the latest outgoing pose when it disappears.
			if (!blendValid && AfxHookSource::CameraOverlay::SceneCachePreviewActive() &&
				!g_BlendFromPlayback && outgoing != g_CameraRigs.end())
				blendValid = RecoverCachedOutgoing(outgoing->second, g_BlendStart, clientTime, from);
			if (g_BlendFromView || !blendValid)
			{
				from = g_BlendViewPose;
				blendValid = from.Valid();
			}
			if (blendValid)
			{
				blendValid = BlendCameraPoses(from, evaluated, fraction, evaluated);
				if (!blendValid)
					failure = "The blended pose is invalid.";
			}
		}
	}
	if (blendValid)
	{
		g_LastRigPose = evaluated;
		g_LastRigFailure.clear();
	}
	else if (!g_RigUnavailable || failure != g_LastRigFailure)
	{
		Tier0_Warning("Camera mixer unavailable at client time %.3f. %s Holding the last valid view.\n", clientTime,
					  failure.c_str());
		g_LastRigFailure = failure;
	}
	g_RigUnavailable = !blendValid;
	pose = g_LastRigPose;
	return true;
}

std::vector<advancedfx::CameraClip> MirvCam_Clips()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	return g_CameraClips;
}
bool MirvCam_EditClipLive(advancedfx::CameraClip &clip, std::uint64_t *gesture)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	if (!clip.ValidTransition() || !ValidClipModifiers(clip.Modifiers))
		return false;
	if ((!g_SequenceDemo.empty() && g_SequenceDemo != g_CameraDemoKey) ||
		((!g_CameraClips.empty() || !g_SequenceModifiers.empty()) && g_SequenceDemo.empty() && g_SequenceLevel != g_LevelInitCount))
		return false;
	if (clip.Campath)
	{
		auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
		bool present = false;
		for (size_t i = 0; i < paths.GetCount(); ++i)
			present |= paths.GetId(i) == clip.Target;
		if (!present)
			return false;
	}
	else if (FindRig(std::to_string(clip.Target)) == g_CameraRigs.end())
		return false;
	auto candidate = g_CameraClips;
	const bool add = clip.Id == ~std::uint64_t(0);
	if (add && candidate.size() >= 256)
		return false;
	if (add)
	{
		auto value = clip;
		value.Id = g_NextClipId;
		candidate.push_back(value);
	}
	else
	{
		auto found =
			std::find_if(candidate.begin(), candidate.end(), [&](const auto &c) { return c.Id == clip.Id; });
		if (found == candidate.end())
			return false;
		if (*found == clip)
			return true;
		*found = clip;
	}
	std::sort(candidate.begin(), candidate.end(),
			  [](const auto &a, const auto &b) { return a.Time < b.Time; });
	for (size_t i = 1; i < candidate.size(); ++i)
		if (candidate[i].Time - candidate[i - 1].Time < 1e-9 ||
			candidate[i].TransitionStart() - candidate[i - 1].TransitionStart() < 1e-9)
			return false;
	CameraEditTransaction history(true, gesture);
	if (g_CameraClips.empty() && g_SequenceModifiers.empty())
	{
		g_SequenceDemo = g_CameraDemoKey;
		g_SequenceLevel = g_LevelInitCount;
	}
	if (add)
		clip.Id = g_NextClipId++;
	g_CameraClips = std::move(candidate);
	++g_CameraCaptureRevision;
	return true;
}
bool MirvCam_EditClip(advancedfx::CameraClip &clip) { return MirvCam_EditClipLive(clip, nullptr); }

bool MirvCam_EditClips(const std::vector<advancedfx::CameraClip> &edits)
{
	if (edits.empty()) return false;
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	if ((!g_SequenceDemo.empty() && g_SequenceDemo != g_CameraDemoKey) ||
		((!g_CameraClips.empty() || !g_SequenceModifiers.empty()) &&
		 g_SequenceDemo.empty() && g_SequenceLevel != g_LevelInitCount))
		return false;

	auto candidate = g_CameraClips;
	std::vector<std::uint64_t> ids;
	ids.reserve(edits.size());
	for (const auto &clip : edits)
	{
		if (clip.Id == ~std::uint64_t(0) || !clip.ValidTransition() ||
			!ValidClipModifiers(clip.Modifiers) ||
			std::find(ids.begin(), ids.end(), clip.Id) != ids.end())
			return false;
		ids.push_back(clip.Id);
		if (clip.Campath)
		{
			auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
			bool present = false;
			for (size_t i = 0; i < paths.GetCount(); ++i)
				present |= paths.GetId(i) == clip.Target;
			if (!present) return false;
		}
		else if (FindRig(std::to_string(clip.Target)) == g_CameraRigs.end())
			return false;
		auto found = std::find_if(candidate.begin(), candidate.end(),
			[&](const auto &item) { return item.Id == clip.Id; });
		if (found == candidate.end()) return false;
		*found = clip;
	}
	std::sort(candidate.begin(), candidate.end(),
		[](const auto &a, const auto &b) { return a.Time < b.Time; });
	for (size_t i = 1; i < candidate.size(); ++i)
		if (candidate[i].Time - candidate[i - 1].Time < 1e-9 ||
			candidate[i].TransitionStart() - candidate[i - 1].TransitionStart() < 1e-9)
			return false;
	if (candidate.size() == g_CameraClips.size() &&
		std::equal(candidate.begin(), candidate.end(), g_CameraClips.begin()))
		return true;

	CameraEditTransaction history;
	g_CameraClips = std::move(candidate);
	++g_CameraCaptureRevision;
	return true;
}

bool MirvCam_RemoveClips(const std::vector<std::uint64_t> &ids)
{
	if (ids.empty()) return false;
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	auto candidate = g_CameraClips;
	std::vector<std::uint64_t> uniqueIds;
	uniqueIds.reserve(ids.size());
	for (const auto id : ids)
	{
		if (id == ~std::uint64_t(0) ||
			std::find(uniqueIds.begin(), uniqueIds.end(), id) != uniqueIds.end())
			return false;
		uniqueIds.push_back(id);
	}
	const auto oldSize = candidate.size();
	candidate.erase(std::remove_if(candidate.begin(), candidate.end(), [&](const auto &clip) {
		return std::find(uniqueIds.begin(), uniqueIds.end(), clip.Id) != uniqueIds.end();
	}), candidate.end());
	if (candidate.size() == oldSize || oldSize - candidate.size() != uniqueIds.size())
		return false;
	CameraEditTransaction history;
	g_CameraClips = std::move(candidate);
	++g_CameraCaptureRevision;
	if (g_CameraClips.empty())
	{
		MirvCam_EnableSequence(false);
		if (g_SequenceModifiers.empty())
		{
			g_SequenceDemo.clear();
			g_SequenceLevel = -1;
		}
	}
	return true;
}
std::vector<advancedfx::SequenceModifierClip> MirvCam_SequenceModifiers()
{
 std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
 return g_SequenceModifiers;
}
bool MirvCam_EditSequenceModifier(advancedfx::SequenceModifierClip &clip, std::uint64_t *gesture)
{
 std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
 SyncRigLevel();
 if (!clip.Valid() || std::none_of(g_CameraModifiers.begin(), g_CameraModifiers.end(),
  [&](const auto &m){return m.Id == clip.Definition;})) return false;
 if ((!g_SequenceDemo.empty() && g_SequenceDemo != g_CameraDemoKey) ||
  ((!g_CameraClips.empty() || !g_SequenceModifiers.empty()) && g_SequenceDemo.empty() && g_SequenceLevel != g_LevelInitCount)) return false;
 const bool add = clip.Id == ~std::uint64_t(0);
 auto found = std::find_if(g_SequenceModifiers.begin(), g_SequenceModifiers.end(), [&](const auto &c){return c.Id == clip.Id;});
 if ((add && g_SequenceModifiers.size() >= advancedfx::SequenceModifierClip::MaxClips) || (!add && found == g_SequenceModifiers.end())) return false;
 for (const auto &other : g_SequenceModifiers)
  if (other.Id != clip.Id && clip.Overlaps(other)) return false;
 if (!add && *found == clip) return true;
 CameraEditTransaction history(true, gesture);
 if (g_CameraClips.empty() && g_SequenceModifiers.empty()) {g_SequenceDemo = g_CameraDemoKey; g_SequenceLevel = g_LevelInitCount;}
 if (add) {clip.Id = g_NextSequenceModifierId++; g_SequenceModifiers.push_back(clip);}
 else *found = clip;
 std::sort(g_SequenceModifiers.begin(), g_SequenceModifiers.end(), advancedfx::SequenceModifierClip::Less);
 ++g_CameraCaptureRevision;
 return true;
}
bool MirvCam_EditSequenceModifiers(const std::vector<advancedfx::SequenceModifierClip> &edits)
{
 if (edits.empty()) return false;
 std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
 SyncRigLevel();
 if ((!g_SequenceDemo.empty() && g_SequenceDemo != g_CameraDemoKey) ||
  ((!g_CameraClips.empty() || !g_SequenceModifiers.empty()) &&
   g_SequenceDemo.empty() && g_SequenceLevel != g_LevelInitCount)) return false;

 auto candidate = g_SequenceModifiers;
 std::vector<std::uint64_t> ids;
 ids.reserve(edits.size());
 for (const auto &clip : edits)
 {
  if (clip.Id == ~std::uint64_t(0) || !clip.Valid() ||
   std::none_of(g_CameraModifiers.begin(), g_CameraModifiers.end(),
    [&](const auto &definition) { return definition.Id == clip.Definition; }) ||
   std::find(ids.begin(), ids.end(), clip.Id) != ids.end()) return false;
  ids.push_back(clip.Id);
  auto found = std::find_if(candidate.begin(), candidate.end(),
   [&](const auto &item) { return item.Id == clip.Id; });
  if (found == candidate.end()) return false;
  *found = clip;
 }
 for (size_t i = 0; i < candidate.size(); ++i)
  for (size_t j = i + 1; j < candidate.size(); ++j)
   if (candidate[i].Overlaps(candidate[j])) return false;
 std::sort(candidate.begin(), candidate.end(), advancedfx::SequenceModifierClip::Less);
 if (candidate.size() == g_SequenceModifiers.size() &&
  std::equal(candidate.begin(), candidate.end(), g_SequenceModifiers.begin())) return true;
 CameraEditTransaction history;
 g_SequenceModifiers = std::move(candidate);
 ++g_CameraCaptureRevision;
 return true;
}
bool MirvCam_RemoveSequenceModifier(std::uint64_t id)
{
 std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
 auto found = std::find_if(g_SequenceModifiers.begin(), g_SequenceModifiers.end(), [&](const auto &c){return c.Id == id;});
 if (found == g_SequenceModifiers.end()) return false;
 CameraEditTransaction history;
 g_SequenceModifiers.erase(found);
 if (g_CameraClips.empty() && g_SequenceModifiers.empty()) {g_SequenceDemo.clear();g_SequenceLevel = -1;}
 ++g_CameraCaptureRevision;
 return true;
}
bool MirvCam_ConvertClipModifier(std::uint64_t parent, size_t index, int track, advancedfx::SequenceModifierClip &result)
{
 std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
 auto found = std::find_if(g_CameraClips.begin(), g_CameraClips.end(), [&](const auto &c){return c.Id == parent;});
 if (found == g_CameraClips.end() || index >= found->Modifiers.size()) return false;
 const auto link = found->Modifiers[index];
 advancedfx::SequenceModifierClip next;
 next.Definition = link.Id; next.Track = track; next.Begin = found->Time + link.Begin;
 next.End = found->Time + link.End; next.Influence = link.Influence; next.Enabled = link.Enabled;
 next.FadeIn = link.FadeIn; next.FadeOut = link.FadeOut;
 CameraEditTransaction history;
 if (!MirvCam_EditSequenceModifier(next, nullptr)) return false;
 found->Modifiers.erase(found->Modifiers.begin() + index);
 result = next;
 return true;
}
bool MirvCam_RemoveClip(std::uint64_t id)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	auto found =
		std::find_if(g_CameraClips.begin(), g_CameraClips.end(), [&](const auto &c) { return c.Id == id; });
	if (found == g_CameraClips.end())
		return false;
	CameraEditTransaction history;
	g_CameraClips.erase(found);
	++g_CameraCaptureRevision;
	if (g_CameraClips.empty())
	{
		MirvCam_EnableSequence(false);
		if (g_SequenceModifiers.empty()) {g_SequenceDemo.clear(); g_SequenceLevel = -1;}
	}
	return true;
}
void MirvCam_ClearClips()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (g_CameraClips.empty())
		return;
	CameraEditTransaction history;
	MirvCam_EnableSequence(false);
	g_CameraClips.clear();
	if (g_SequenceModifiers.empty()) {g_SequenceDemo.clear(); g_SequenceLevel = -1;}
	++g_CameraCaptureRevision;
}
bool MirvCam_ClearProjectContent(bool clearCameras, bool clearEffects, bool clearCameraClips,
	bool clearSequenceAdjustments, const std::vector<std::uint64_t> &removedCampaths)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	const bool removeCameraSources = clearCameras;
	const bool removeClipPaths = !removedCampaths.empty();
	const bool removeCameras = clearCameras && !g_CameraRigs.empty();
	const bool removeClips = clearCameraClips && !g_CameraClips.empty();
	const bool removeAdjustments = clearSequenceAdjustments && !g_SequenceModifiers.empty();
	const bool removePathReferences = removeClipPaths &&
		std::any_of(g_CameraClips.begin(), g_CameraClips.end(), [&](const auto &clip)
		{
			return clip.Campath && std::find(removedCampaths.begin(), removedCampaths.end(), clip.Target) != removedCampaths.end();
		});
	const bool removeCameraReferences = removeCameraSources &&
		std::any_of(g_CameraClips.begin(), g_CameraClips.end(), [](const auto &clip) { return !clip.Campath; });
	const bool removeEffectLinks = clearEffects &&
		(!g_CameraModifiers.empty() ||
		 std::any_of(g_CameraRigs.begin(), g_CameraRigs.end(), [](const auto &entry) { return !entry.second.Modifiers.empty(); }) ||
		 std::any_of(g_CameraClips.begin(), g_CameraClips.end(), [](const auto &clip) { return !clip.Modifiers.empty(); }) ||
		 !g_SequenceModifiers.empty());
	if (!removeCameras && !removeClips && !removeAdjustments && !removeEffectLinks &&
		!removePathReferences && !removeCameraReferences)
		return false;

	CameraEditTransaction history;
	if (removeCameras)
	{
		MirvCam_EndRigPreview();
		MirvCam_ReleaseLiveAttachment();
		g_CameraRigs.clear();
		g_CameraRigName.clear();
		g_EditingCameraName.clear();
		g_LegacyCameraName.clear();
		g_CameraSource = CameraSource::Legacy;
		g_RigPreview = false;
		g_SequenceCamera = ~0ull;
		ClearCameraBlend();
	}
	if (removeCameraSources || removeClipPaths)
	{
		g_CameraClips.erase(std::remove_if(g_CameraClips.begin(), g_CameraClips.end(),
			[&](const auto &clip)
			{
				return (removeCameraSources && !clip.Campath) ||
					(removeClipPaths && clip.Campath &&
					 std::find(removedCampaths.begin(), removedCampaths.end(), clip.Target) != removedCampaths.end());
			}), g_CameraClips.end());
	}
	if (removeClips)
		g_CameraClips.clear();
	if (clearEffects)
	{
		for (auto &entry : g_CameraRigs)
			entry.second.Modifiers.clear();
		for (auto &clip : g_CameraClips)
			clip.Modifiers.clear();
		g_CameraModifiers.clear();
		g_SequenceModifiers.clear();
	}
	else if (removeAdjustments)
		g_SequenceModifiers.clear();

	if (g_CameraClips.empty())
	{
		MirvCam_EnableSequence(false);
		if (g_SequenceModifiers.empty())
		{
			g_SequenceDemo.clear();
			g_SequenceLevel = -1;
		}
	}
	++g_CameraCaptureRevision;
	++g_TransitionGuideEditRevision;
	return true;
}
bool MirvCam_SequenceEnabled()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	return g_SequencePlaying;
}
bool MirvCam_EnableSequence(bool enabled)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	if (!enabled)
	{
		const bool wasPreview = MirvCam_SequencePreviewActive();
		g_SequencePlaying = false;
		if (g_CameraSource == CameraSource::Sequence)
			MirvCam_EndRigPreview();
		if (wasPreview)
			MirvCam_SetPreviewNavigation(g_RigNavigation);
		return true;
	}
	if (g_CameraClips.empty() || (!g_SequenceDemo.empty() && g_SequenceDemo != g_CameraDemoKey) ||
		(g_SequenceDemo.empty() && g_SequenceLevel != g_LevelInitCount))
		return false;
	const bool wasPreview = MirvCampathPreview_IsActive();
	const auto currentView = RigCapture();
	if (!currentView.Valid())
		return false;
	MirvCampathPreview_SetActive(false);
	ClearCameraBlend();
	g_CameraSource = CameraSource::Sequence;
	g_SequencePlaying = true;
	g_LastRigPose = currentView;
	g_RigPreview = false;
	if (auto input = g_Hook_VClient_RenderView.m_MirvInput)
		input->SetCameraControlMode(false);
	g_EditingCameraName.clear();
	if (wasPreview)
		MirvCam_SetPreviewNavigation(g_RigNavigation);
	return true;
}
bool MirvCam_ResumeSequencePreview()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	return g_SequencePlaying && MirvCam_EnableSequence(true);
}
bool MirvCam_AimCommand(advancedfx::ICommandArgs *args, void (*command)(advancedfx::ICommandArgs *, Aiming &))
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	if (args->ArgC() < 3)
	{
		Tier0_Msg("mirv_aim camera <index/name> [...] - Configure aiming for an independent camera.\n");
		return false;
	}
	auto found = FindCameraReference(args->ArgV(2));
	if (found == g_CameraRigs.end())
	{
		Tier0_Warning("Unknown camera.\n");
		return false;
	}
	const bool modifying = args->ArgC() >= 5 || (args->ArgC() == 4 && !_stricmp(args->ArgV(3), "calcVecAngClear"));
	CameraEditTransaction history(modifying);
	auto &camera = found->second;
	auto original = camera.Aim;
	auto before = original ? original->CloneSettings() : std::make_shared<Aiming>();
	camera.Aim = original ? original->CloneState() : std::make_shared<Aiming>();
	struct Args : advancedfx::ICommandArgs
	{
		advancedfx::ICommandArgs *Parent;
		std::string Prefix;
		int ArgC() override { return Parent->ArgC() - 2; }
		const char *ArgV(int i) override { return i ? Parent->ArgV(i + 2) : Prefix.c_str(); }
	} scoped;
	scoped.Parent = args;
	scoped.Prefix = "mirv_aim camera " + std::to_string(CameraIndex(camera.Id));
	command(&scoped, *camera.Aim);
	if (before->SameSettings(*camera.Aim))
	{
		camera.Aim = original;
		return true;
	}
	if (!std::isfinite(camera.Aim->LimitVelocity) || !std::isfinite(camera.Aim->LimitAcceleration) ||
		camera.Aim->LimitVelocity < 0 || camera.Aim->LimitAcceleration < 0 || !std::isfinite(camera.Aim->OffSet.X) ||
		!std::isfinite(camera.Aim->OffSet.Y) || !std::isfinite(camera.Aim->OffSet.Z) ||
		!std::isfinite(camera.Aim->GetTargetPoint().X) || !std::isfinite(camera.Aim->GetTargetPoint().Y) ||
		!std::isfinite(camera.Aim->GetTargetPoint().Z))
	{
		camera.Aim = original;
		Tier0_Warning("Aim settings must be finite; velocity and acceleration limits must be nonnegative.\n");
		return false;
	}
	camera.AimDirty = true;
	const bool explicitRetarget = scoped.ArgC() >= 3 && !_stricmp(scoped.ArgV(1), "entityIndex");
	if (!explicitRetarget && before->HasTf2EntitySource() && camera.Aim->HasTf2EntitySource() &&
		before->EntityIndex == camera.Aim->EntityIndex && camera.AimTarget)
		return true;
	camera.AimTarget.reset();
	if (camera.Aim->HasTf2EntitySource())
	{
		auto binding = std::make_shared<NamedCameraRig>();
		binding->Rig.Attached = true;
		binding->EntityAddress = camera.Aim->EntityIndex;
		binding->TargetLevel = g_LevelInitCount;
		binding->TargetHandle = RigEntityHandle(binding->EntityAddress);
		binding->DemoKey = g_VEngineClient && g_VEngineClient->IsPlayingDemo() ? g_CameraDemoKey : std::string{};
		binding->TargetModel = Mirv_Tf2_CameraTargetModel(binding->EntityAddress);
		int user = 0;
		binding->CacheIdentity = Mirv_Tf2_GetPlayerInfo(binding->EntityAddress, nullptr, 0, &user) && user > 0
									 ? std::uint64_t(user)
									 : (std::uint64_t(1) << 63) | binding->TargetHandle;
		auto calc = Mirv_Tf2_RebindCamera(camera.Aim->Source_get(), binding->EntityAddress);
		if (calc)
		{
			calc->AddRef();
			binding->Target = std::shared_ptr<IMirvVecAngCalc>(calc, [](IMirvVecAngCalc *p) { p->Release(); });
		}
		camera.AimTarget = std::move(binding);
	}
	return true;
}
std::uint64_t MirvCam_HistoryIndex(bool redo)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	const auto &indices = redo ? g_CameraRedoIndices : g_CameraUndoIndices;
	if (redo && g_CameraRedoGeneration != CinematicRedoGeneration())
		return 0;
	const auto &states = redo ? g_CameraRedo : g_CameraUndo;
	return states.empty() || indices.empty() ? 0 : indices.back();
}
bool MirvCam_HistoryUndo(bool redo)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	if (g_CameraRedoGeneration != CinematicRedoGeneration())
	{
		g_CameraRedo.clear();
		g_CameraRedoIndices.clear();
		g_CameraRedoGeneration = CinematicRedoGeneration();
	}
	auto &from = redo ? g_CameraRedo : g_CameraUndo;
	auto &to = redo ? g_CameraUndo : g_CameraRedo;
	auto &fromIndices = redo ? g_CameraRedoIndices : g_CameraUndoIndices;
	auto &toIndices = redo ? g_CameraUndoIndices : g_CameraRedoIndices;
	if (from.empty() || fromIndices.empty())
		return false;
	const bool sequence = g_CameraSource == CameraSource::Sequence;
	const bool playback = g_CameraSource == CameraSource::Playback;
	const bool viewing = g_RigPreview || (!g_LegacyCameraName.empty() && g_MirvCam.Source_get());
	const bool following = !g_RigPreview && g_CameraSource == CameraSource::Rig;
	unsigned long long selectedId = ~0ull;
	auto selected = g_CameraRigs.find(g_CameraRigName);
	if (selected != g_CameraRigs.end())
		selectedId = selected->second.Id;
	to.push_back(CloneCameraState(
		{g_CameraRigs, g_CameraRigName, g_CameraClips, g_SequenceDemo, g_SequenceLevel, g_CameraModifiers, g_SequenceModifiers}));
	toIndices.push_back(fromIndices.back());
	fromIndices.pop_back();
	auto state = std::move(from.back());
	from.pop_back();
	MirvCam_ReleaseLiveAttachment();
	g_LegacyCameraName.clear();
	g_EditingCameraName.clear();
	ClearCameraBlend();
	++g_TransitionGuideEditRevision;
	g_CameraRigs = std::move(state.Cameras);
	g_CameraClips = std::move(state.Clips);
	g_SequenceDemo = state.Demo;
	g_SequenceLevel = state.Level;
	g_CameraModifiers = std::move(state.Modifiers);
	g_SequenceModifiers = std::move(state.SequenceModifiers);
	g_CameraRigName = state.Selected;
	for (auto &entry : g_CameraRigs)
		if (entry.second.Id == selectedId)
		{
			g_CameraRigName = entry.first;
			break;
		}
	g_RigPreview = viewing && (sequence ? !g_CameraClips.empty() : playback || g_CameraRigs.count(g_CameraRigName));
	g_CameraSource = g_RigPreview ? (sequence	? CameraSource::Sequence
									 : playback ? CameraSource::Playback
												: CameraSource::Rig)
								  : CameraSource::Legacy;
	if (following && g_CameraRigs.count(g_CameraRigName))
		g_CameraSource = CameraSource::Rig;
	if (g_CameraClips.empty())
		g_SequencePlaying = false;
	g_RigUnavailable = false;
	if (viewing && !g_RigPreview)
	{
		g_CameraSource = CameraSource::Rig;
		MirvCam_EndRigPreview();
	}
	return true;
}
bool MirvCam_RigPreviewActive()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	return g_RigPreview;
}
bool MirvCam_SequencePreviewActive()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	return g_RigPreview && g_CameraSource == CameraSource::Sequence;
}
bool MirvCam_SequencePreviewRange(double &begin, double &end)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (g_CameraClips.empty())
		return false;
	begin = (std::min)(g_CameraClips.front().Time, g_CameraClips.size() > 1
		? g_CameraClips[1].TransitionStart() : g_CameraClips.front().Time);
	const auto &last = g_CameraClips.back();
	end = (std::max)(last.Time, last.TransitionStart() + last.Blend) + 1.0;
	if (last.Campath)
	{
		auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
		for (size_t i = 0; i < paths.GetCount(); ++i)
			if (paths.GetId(i) == last.Target)
				if (auto path = paths.GetPath(i))
					if (path->CanEval())
						end = (std::max)(last.TransitionStart() + last.Blend, path->GetOffset() + path->GetUpperBound());
	}
 for (const auto &m : g_SequenceModifiers) {begin = (std::min)(begin, m.Begin); end = (std::max)(end, m.End);}
	end = (std::max)(end, begin + .001);
	return true;
}
double MirvCam_SequencePreviewTime()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	return g_SequencePreviewTime;
}
bool MirvCam_SetSequencePreviewTime(double time)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	double begin, end;
	if (!MirvCam_SequencePreviewActive() || !std::isfinite(time) || !MirvCam_SequencePreviewRange(begin, end))
		return false;
	g_SequencePreviewTime = std::clamp(time, begin, end);
	AfxHookSource::CameraOverlay::SceneCacheFollowCameraTime(g_SequencePreviewTime);
	return true;
}
void MirvCam_UpdateSequencePreview(double seconds)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (!MirvCam_SequencePreviewActive())
		return;
	const int direction = int(g_SequencePreviewRight) - int(g_SequencePreviewLeft);
	if (direction && std::isfinite(seconds) && seconds > 0)
		MirvCam_SetSequencePreviewTime(g_SequencePreviewTime + direction * seconds);
}
void MirvCam_EndRigPreview()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	ClearCameraBlend();
	const bool adopt = g_CameraSource != CameraSource::Legacy && (!g_SequencePlaying || g_RigPreview);
	auto pose = g_LastRigPose;
	g_RigPreview = false;
	g_SequencePreviewLeft = g_SequencePreviewRight = false;
	g_CameraSource = g_SequencePlaying ? CameraSource::Sequence : CameraSource::Legacy;
	g_RigUnavailable = false;
	// Clear native preview too, before restoring the displayed rig pose.
	MirvCampathPreview_SetActive(false);
	auto input = g_Hook_VClient_RenderView.m_MirvInput;
	if (adopt && input && pose.Valid())
	{
		auto a = pose.Rotation.ToQREulerAngles().ToQEulerAngles();
		input->SetTx(float(pose.Position[0]));
		input->SetTy(float(pose.Position[1]));
		input->SetTz(float(pose.Position[2]));
		input->SetRx(float(a.Pitch));
		input->SetRy(float(a.Yaw));
		input->SetRz(float(a.Roll));
		input->SetFov(float(pose.Fov));
		input->SetCameraControlMode(!g_SequencePlaying);
	}
}
void MirvCam_BeginFreeCamera()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	const auto pose = RigCapture();
	MirvCampathPreview_SetActive(false);
	if (auto input = g_Hook_VClient_RenderView.m_MirvInput)
	{
		if (pose.Valid())
		{
			const auto a = pose.Rotation.ToQREulerAngles().ToQEulerAngles();
			input->SetTx(float(pose.Position[0]));
			input->SetTy(float(pose.Position[1]));
			input->SetTz(float(pose.Position[2]));
			input->SetRx(float(a.Pitch));
			input->SetRy(float(a.Yaw));
			input->SetRz(float(a.Roll));
			input->SetFov(float(pose.Fov));
		}
		input->SetCameraControlMode(true);
	}
}
bool MirvCam_RigNavigation()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	return g_RigNavigation;
}
void MirvCam_SetRigNavigation(bool cameras)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	g_RigNavigation = cameras;
}
std::string MirvCam_PreviewLabel()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (g_CameraSource == CameraSource::Sequence)
	{
		auto sourceName = [&](const advancedfx::CameraClip &clip)
		{
			if (!clip.Campath)
			{
				auto rig = FindRig(std::to_string(clip.Target));
				return rig == g_CameraRigs.end() ? std::string("missing camera")
												 : CameraDisplayName(rig->first, rig->second).substr(0, 24);
			}
			auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
			for (size_t i = 0; i < paths.GetCount(); ++i)
				if (paths.GetId(i) == clip.Target)
					return paths.GetName(i).substr(0, 24);
			return std::string("missing path");
		};
		std::string label = "Sequence | ";
		if (!g_CameraClips.empty())
		{
			const auto *current = &g_CameraClips.front();
			std::string active = sourceName(*current);
			for (size_t i = 1; i < g_CameraClips.size(); ++i)
			{
				const auto &clip = g_CameraClips[i];
				if (g_SequencePreviewTime < clip.TransitionStart())
					break;
				if (clip.Blend > 0 && g_SequencePreviewTime < clip.TransitionStart() + clip.Blend)
					active += " -> " + sourceName(clip);
				else
					active = sourceName(clip);
				current = &clip;
			}
			label += active;
		}
		for (auto &c : label)
			if (c == '\n' || c == '\r')
				c = ' ';
		char time[48];
		std::snprintf(time, sizeof(time), " | %.3fs", g_SequencePreviewTime);
		return label + time + (g_RigUnavailable ? " [unavailable]" : "");
	}
	if (g_CameraSource == CameraSource::Playback)
	{
		std::string name = "missing";
		auto &paths = g_Hook_VClient_RenderView.m_CamPaths;
		for (size_t i = 0; i < paths.GetCount(); ++i)
			if (paths.GetId(i) == g_CampathSourceId)
			{
				name = paths.GetName(i).substr(0, 40);
				break;
			}
		for (auto &c : name)
			if (static_cast<unsigned char>(c) < 32)
				c = ' ';
		return "Campath | " + name + (g_RigUnavailable ? " [unavailable]" : "");
	}
	auto found = g_CameraRigs.find(g_CameraRigName);
	if (found == g_CameraRigs.end())
		return "Cameras | none";
	return "Cameras | " + std::to_string(CameraIndex(found->second.Id)) + ": " +
		   CameraDisplayName(found->first, found->second).substr(0, 40) +
		   (g_RigUnavailable			 ? " [unavailable]"
			: found->second.Rig.Attached ? " [attached]"
										 : " [fixed]");
}
bool MirvCam_PreviewKey(unsigned int key, bool down, bool repeat)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (MirvCam_SequencePreviewActive())
	{
		if (key == VK_LEFT || key == VK_RIGHT)
		{
			(key == VK_LEFT ? g_SequencePreviewLeft : g_SequencePreviewRight) = down;
			return true;
		}
		if (key == VK_HOME || key == VK_END || key == VK_UP || key == VK_DOWN)
		{
			if (!down || repeat)
				return true;
			g_SequencePreviewLeft = g_SequencePreviewRight = false;
			double begin, end;
			if (!MirvCam_SequencePreviewRange(begin, end))
				return true;
			double time = key == VK_HOME ? begin : end;
			if (key == VK_UP)
			{
				for (const auto &clip : g_CameraClips)
					if (clip.Time > g_SequencePreviewTime + 1e-6)
					{
						time = clip.Time;
						break;
					}
			}
			else if (key == VK_DOWN)
			{
				time = begin;
				for (const auto &clip : g_CameraClips)
					if (clip.Time < g_SequencePreviewTime - 1e-6)
						time = clip.Time;
			}
			MirvCam_SetSequencePreviewTime(time);
			return true;
		}
		if (key == 'E' || key == 'Y' || key == VK_DELETE)
			return true;
	}
	if (g_CameraSource == CameraSource::Playback && key != VK_ESCAPE)
		return false;
	if (!g_RigPreview)
		return false;
	if (key == 'E' || key == 'Y' || key == VK_DELETE)
		return true;
	if (key != VK_UP && key != VK_DOWN && key != VK_HOME && key != VK_END && key != VK_ESCAPE)
		return false;
	if (!down || repeat)
		return true;
	if (key == VK_ESCAPE)
	{
		MirvCam_EndRigPreview();
		return true;
	}
	std::vector<std::pair<unsigned long long, std::string>> ordered;
	for (const auto &entry : g_CameraRigs)
		ordered.emplace_back(entry.second.Id, entry.first);
	std::sort(ordered.begin(), ordered.end());
	if (ordered.empty())
	{
		MirvCam_EndRigPreview();
		return true;
	}
	size_t index = 0;
	for (size_t i = 0; i < ordered.size(); ++i)
		if (ordered[i].second == g_CameraRigName)
			index = i;
	if (key == VK_HOME)
		index = 0;
	else if (key == VK_END)
		index = ordered.size() - 1;
	else if (key == VK_UP)
		index = (index + 1) % ordered.size();
	else
		index = (index + ordered.size() - 1) % ordered.size();
	ClearCameraBlend();
	g_CameraRigName = ordered[index].second;
	g_CameraSource = CameraSource::Rig;
	return true;
}
bool MirvCam_CameraCommand(advancedfx::ICommandArgs *args)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	if (args->ArgC() < 2)
		return false;
	std::string action = args->ArgV(1);
	std::transform(action.begin(), action.end(), action.begin(), [](unsigned char c) { return char(tolower(c)); });
	if (action == "save" || action == "load")
	{
		if (args->ArgC() != 3)
		{
			Tier0_Msg("mirv_cam %s <file> - %s a camera project.\n", action.c_str(),
					  action == "save" ? "Save" : "Load");
			return true;
		}
		auto file = std::filesystem::u8path(args->ArgV(2)).wstring();
		bool ok = action == "save" ? MirvCam_SaveProject(file.c_str()) : MirvCam_LoadProject(file.c_str());
		Tier0_Msg("Camera project %s. Loading leaves command execution disabled.\n",
				  ok ? "complete" : "failed; current project/file retained");
		return true;
	}
	if (action == "bake")
	{
		if (args->ArgC() != 7)
		{
			Tier0_Msg("mirv_cam bake <index/name|campath|sequence> <file> <start client seconds> <end client "
					  "seconds> "
					  "<step seconds> - Export classic campath using cached targets.\n");
			return true;
		}
		double values[3];
		bool valid = true;
		for (int i = 0; i < 3; ++i)
		{
			char *end = nullptr;
			values[i] = std::strtod(args->ArgV(i + 4), &end);
			valid &= end != args->ArgV(i + 4) && !*end && std::isfinite(values[i]);
		}
		auto file = std::filesystem::u8path(args->ArgV(3)).wstring();
		auto camera = FindCameraReference(args->ArgV(2));
		const auto source = std::string(args->ArgV(2)) == "sequence" ? std::string("sequence")
							: camera != g_CameraRigs.end()			 ? std::to_string(camera->second.Id)
																	 : std::string{};
		bool ok = valid && !source.empty() &&
				  MirvCam_Bake(file.c_str(), source.c_str(), values[0], values[1], values[2]);
		Tier0_Msg("Classic camera bake %s. Hard cuts use one-microsecond transitions.\n",
				  ok ? "saved" : "failed; check coverage, range and source");
		Tier0_Msg("%s\n", valid ? MirvCam_BakeStatus().c_str() : "Invalid numeric bake arguments.");
		return true;
	}
	if (action == "sequence")
	{
		if (args->ArgC() == 3 && !_stricmp(args->ArgV(2), "clear"))
		{
			MirvCam_ClearClips();
			return true;
		}
		if (args->ArgC() == 3 && (!std::strcmp(args->ArgV(2), "0") || !std::strcmp(args->ArgV(2), "1")))
		{
			if (!MirvCam_EnableSequence(!std::strcmp(args->ArgV(2), "1")))
				Tier0_Warning("Add a sequence clip first and use its demo session.\n");
		}
		else
			Tier0_Msg("mirv_cam sequence 0|1 - Disable or enable sequencer camera clips.\nmirv_cam sequence "
					  "clear - Remove all camera clips (undoable).\nCurrent value: %i\n",
					  int(MirvCam_SequenceEnabled()));
		return true;
	}
	if (action == "undo" || action == "redo")
	{
		if (args->ArgC() == 2)
			AfxHookSource::CameraOverlay::HistoryUndo(action == "redo");
		else
			Tier0_Msg("mirv_cam %s - Restore the previous camera edit.\n", action.c_str());
		return true;
	}
	CameraEditTransaction history(action == "add" || action == "remove" || action == "rename" || action == "capture" ||
								  (action == "edit" && args->ArgC() == 10));
	if (action == "draw")
	{
		const bool frustums = args->ArgC() >= 3 && !_stricmp(args->ArgV(2), "frustums");
		const bool enabled = args->ArgC() >= 3 && !_stricmp(args->ArgV(2), "enabled");
		if (frustums || enabled)
		{
			if (args->ArgC() == 4 && (!std::strcmp(args->ArgV(3), "0") || !std::strcmp(args->ArgV(3), "1")))
			{
				const bool value = !std::strcmp(args->ArgV(3), "1");
				if (frustums)
					AfxHookSource::CameraOverlay::SetCameraFrustums(value);
				else
					AfxHookSource::CameraOverlay::SetCameraGuides(value);
				return true;
			}
			Tier0_Msg("mirv_cam draw %s 0|1 - %s\nCurrent value: %i.\n",
				frustums ? "frustums" : "enabled",
				frustums ? "Disable or enable camera frustums." : "Disable or enable drawing camera guides.",
				int(frustums ? AfxHookSource::CameraOverlay::CameraFrustumsEnabled()
					: AfxHookSource::CameraOverlay::CameraGuidesEnabled()));
			return true;
		}
		Tier0_Msg("mirv_cam draw enabled [...] - Enable or disable drawing camera guides.\n"
				  "mirv_cam draw frustums [...] - Enable or disable camera frustums.\n");
		return true;
	}
	struct Forward : advancedfx::ICommandArgs
	{
		std::vector<std::string> Words;
		int ArgC() override { return int(Words.size()); }
		const char *ArgV(int i) override { return Words.at(i).c_str(); }
	} command;
	command.Words = {"mirv_cam", action};
	if (action == "add")
	{
		if (args->ArgC() > 3)
			return true;
		if (args->ArgC() == 2)
			while (g_CameraRigs.count("Camera " + std::to_string(g_NextCameraId)))
				++g_NextCameraId;
		command.Words[1] = "add";
		command.Words.push_back(args->ArgC() == 3 ? args->ArgV(2) : "Camera " + std::to_string(g_NextCameraId));
		const auto count = g_CameraRigs.size();
		const bool previousNavigation = g_RigNavigation;
		CameraStorageCommand(&command);
		if (g_CameraRigs.size() > count)
		{
			auto added = g_CameraRigs.find(command.Words[2]);
			Tier0_Msg("Added camera %zu: %s.\n", CameraIndex(added->second.Id),
					  CameraDisplayName(added->first, added->second).c_str());
			MirvCam_EndRigPreview();
			g_RigNavigation = previousNavigation;
			g_EditingCameraName.clear();
			if (auto input = g_Hook_VClient_RenderView.m_MirvInput)
				input->SetCameraControlMode(true);
		}
		return true;
	}
	if (action == "preview" || action == "transition")
	{
		const bool transition = action == "transition";
		if (args->ArgC() != (transition ? 4 : 3))
		{
			Tier0_Msg(transition ? "mirv_cam transition <ID/name|campath> <seconds> - Transition to a camera "
								   "or the active "
								   "campath; 0 cuts.\n"
								 : "mirv_cam preview <index/name>|cameras|keys|toggle|off - Inspect cameras "
								   "or keyframes.\n");
			return true;
		}
		double duration = 0;
		if (transition)
		{
			char *end = nullptr;
			duration = std::strtod(args->ArgV(3), &end);
			if (end == args->ArgV(3) || *end || !std::isfinite(duration) || duration < 0 || duration > 3600)
			{
				Tier0_Warning("Blend duration must be 0..3600 seconds.\n");
				return true;
			}
		}
		std::string reference = args->ArgV(2);
		if (!transition && !_stricmp(reference.c_str(), "toggle"))
		{
			MirvCam_TogglePreviewNavigation();
			return true;
		}
		if (!transition && (reference == "off" || reference == "keys"))
		{
			MirvCam_EndRigPreview();
			g_EditingCameraName.clear();
			if (reference == "keys")
			{
				g_RigNavigation = false;
			}
			MirvCampathPreview_SetActive(reference == "keys");
			return true;
		}
		const bool playback = transition && reference == "campath";
		auto found = !transition && reference == "cameras" ? g_CameraRigs.find(g_CameraRigName)
														   : FindCameraReference(reference);
		if (!transition && found == g_CameraRigs.end() && reference == "cameras" && !g_CameraRigs.empty())
			found = g_CameraRigs.begin();
		if (!playback && found == g_CameraRigs.end())
		{
			Tier0_Warning("No matching camera.\n");
			return true;
		}
		const auto outgoingSource = g_CameraSource;
		std::string outgoing = outgoingSource == CameraSource::Rig ? g_CameraRigName : std::string{};
		const auto outgoingPath = g_CampathSourceId;
		const auto currentView = RigCapture();
		const double commandTime = AfxHookSource::CameraOverlay::EditingClientTime(g_MirvTime.GetTime());
		const bool interrupted = (!g_BlendFromCamera.empty() || g_BlendFromPlayback || g_BlendFromView) &&
								 (!g_BlendStarted || commandTime < g_BlendStart + g_BlendDuration);
		const bool fromView = outgoingSource == CameraSource::Legacy ||
							  outgoingSource == CameraSource::Sequence || g_RigUnavailable || interrupted;
		if (duration > 0 && fromView && !currentView.Valid())
		{
			Tier0_Warning("The current view cannot be used as a transition source.\n");
			return true;
		}
		MirvCampathPreview_SetActive(false);
		ClearCameraBlend();
		if (duration > 0 &&
			(fromView || (playback ? outgoingSource != CameraSource::Playback ||
										 g_Hook_VClient_RenderView.m_CamPaths.GetId(
											 g_Hook_VClient_RenderView.m_CamPaths.GetActive()) != outgoingPath
								   : (outgoingSource == CameraSource::Playback || outgoing != found->first))))
		{
			g_BlendFromCamera = outgoing;
			g_BlendFromPlayback = outgoingSource == CameraSource::Playback;
			g_BlendDuration = duration;
			g_BlendPathId = outgoingPath;
			// Manual transitions release the outgoing target at command time, rather
			// than continuing to drive the rotation/position through the fade.
			g_BlendFromView = fromView || currentView.Valid();
			g_BlendViewPose = currentView;
			g_BlendStart = commandTime;
			g_BlendStarted = true;
		}
		auto current = RigCapture();
		if (current.Valid())
			g_LastRigPose = current;
		if (!playback)
			g_CameraRigName = found->first;
		else
			g_CampathSourceId =
				g_Hook_VClient_RenderView.m_CamPaths.GetId(g_Hook_VClient_RenderView.m_CamPaths.GetActive());
		g_EditingCameraName.clear();
		g_CameraSource = playback ? CameraSource::Playback : CameraSource::Rig;
		g_RigPreview = true;
		if (auto input = g_Hook_VClient_RenderView.m_MirvInput)
			input->SetCameraControlMode(false);
		g_RigNavigation = !playback;
		return true;
	}
	if (action == "edit")
	{
		if (args->ArgC() >= 4 && !_stricmp(args->ArgV(3), "attach"))
		{
			auto camera = FindCameraReference(args->ArgV(2));
			bool ok = camera != g_CameraRigs.end() && args->ArgC() >= 5 && args->ArgC() <= 7;
			int mode = ok ? camera->second.AttachMode : 0;
			char *end = nullptr;
			long entity = -1;
			if (ok)
			{
				entity = std::strtol(args->ArgV(4), &end, 10);
				ok = end != args->ArgV(4) && !*end && entity >= 0 && entity < INT_MAX;
			}
			if (ok && args->ArgC() == 7)
			{
				mode = -1;
				for (int i = 0; i < 4; ++i)
					if (!_stricmp(args->ArgV(6), MirvCam_AttachModeName(i)))
						mode = i;
				ok = mode >= 0;
			}
			ok = ok && MirvCam_EditAttachment(camera->second.Id, int(entity),
											  args->ArgC() >= 6 ? args->ArgV(5) : "-1", mode);
			if (!ok)
				Tier0_Warning(
					"mirv_cam edit <index/name> attach <entity> [bone=-1] [bone|entity|aligned|world] "
					"- Retarget a camera in live playback; keep its framing.\n");
			return true;
		}
		if (args->ArgC() >= 4 && !_stricmp(args->ArgV(3), "preset"))
		{
			auto camera = FindCameraReference(args->ArgV(2));
			advancedfx::CameraMotion motion;
			bool ok = camera != g_CameraRigs.end() && args->ArgC() == 5 &&
					  advancedfx::CameraMotion::MakePreset(args->ArgV(4), motion);
			if (!ok || !MirvCam_EditMotion(camera->second.Id, motion))
				Tier0_Warning("mirv_cam edit <index/name> preset rigid|stable-head|soft-follow - Apply an "
							  "attachment motion preset.\n");
			return true;
		}
        if(args->ArgC()>=4 && !_stricmp(args->ArgV(3),"collision")){
         auto camera=FindCameraReference(args->ArgV(2));bool ok=camera!=g_CameraRigs.end();
         if(ok && args->ArgC()==5 && !_stricmp(args->ArgV(4),"status")){
          const auto &c=camera->second;const auto value=c.Rig.CollisionOverride.value_or(MirvCameraCollisionGet());const auto &h=c.Follow;
          Tier0_Msg("Camera %s: %s collision; enabled %d; radius %.2f; return half-life %.3f, speed %.1f.\n",camera->first.c_str(),c.Rig.CollisionOverride?"override":"global",value.Attached,value.Radius,value.ReturnHalfLife,value.ReturnSpeed);
          Tier0_Msg("Follow state valid %d; generation %llu/current %llu; time %.6f; arm %.3f, allowed %.3f; retracted %d, contracting %d; framing %d.\n",h.Valid,h.Generation,MirvCameraAttachedGeneration(),h.Time,h.ArmLength,h.LastAllowed,h.Retracted,h.Contracting,c.Rig.Motion.PreserveFraming);
          Tier0_Msg("Follow timing: %llu samples; %llu time rewinds; %llu root changes at unchanged time; largest forward step %.6f s.\n",h.Samples,h.TimeRewinds,h.StalledRootChanges,h.MaxTimeStep);
          Tier0_Msg("Client input time rewinds: %llu (live follow uses the demo clock).\n",h.InputTimeRewinds);return true;
         }
         if(ok && args->ArgC()==5 && !_stricmp(args->ArgV(4),"inherit"))ok=MirvCam_EditCollision(camera->second.Id,std::nullopt);
         else if(ok && args->ArgC()==6){
          auto value=camera->second.Rig.CollisionOverride.value_or(MirvCameraCollisionGet());
          ok=_stricmp(args->ArgV(4),"free") && _stricmp(args->ArgV(4),"campath") && EditCollisionField(value,args->ArgV(4),args->ArgV(5)) && MirvCam_EditCollision(camera->second.Id,value);
         }else ok=false;
         if(!ok)Tier0_Warning("mirv_cam edit <index/name> collision inherit | <field> <value> - Override attached collision or inherit global defaults.\n");
         return true;
        }
		if (args->ArgC() >= 4 && (!_stricmp(args->ArgV(3), "follow") || !_stricmp(args->ArgV(3), "orbit")))
		{
			auto camera = FindCameraReference(args->ArgV(2));
			bool ok = camera != g_CameraRigs.end();
			auto motion = ok ? camera->second.Rig.Motion : advancedfx::CameraMotion{};
			auto number = [&](int index, double &value)
			{
				char *end = nullptr;
				value = std::strtod(args->ArgV(index), &end);
				return end != args->ArgV(index) && !*end && std::isfinite(value);
			};
			const bool orbit = !_stricmp(args->ArgV(3), "orbit");
			if (orbit)
				ok = ok && args->ArgC() == 5 && number(4, motion.OrbitSpeed);
			else if (args->ArgC() == 6 && !_stricmp(args->ArgV(4), "preserveFraming"))
			{
				double value = 0;
				ok = ok && number(5, value) && (value == 0 || value == 1);
				motion.PreserveFraming = value == 1;
			}
			else if (args->ArgC() == 6 && (!_stricmp(args->ArgV(4), "framingMargin") ||
										   !_stricmp(args->ArgV(4), "bonePositionInfluence") ||
										   !_stricmp(args->ArgV(4), "boneRotationInfluence") ||
										   !_stricmp(args->ArgV(4), "bonePositionLimit") ||
										   !_stricmp(args->ArgV(4), "boneRotationLimit")))
			{
				double *field =
					!_stricmp(args->ArgV(4), "framingMargin")			? &motion.FramingMargin
					: !_stricmp(args->ArgV(4), "bonePositionInfluence") ? &motion.BonePositionInfluence
					: !_stricmp(args->ArgV(4), "boneRotationInfluence") ? &motion.BoneRotationInfluence
					: !_stricmp(args->ArgV(4), "bonePositionLimit")		? &motion.BonePositionLimit
																		: &motion.BoneRotationLimit;
				ok = ok && number(5, *field);
			}
			else if (args->ArgC() == 6 &&
					 (!_stricmp(args->ArgV(4), "boneHalfLife") || !_stricmp(args->ArgV(4), "orbitHalfLife") ||
					  !_stricmp(args->ArgV(4), "orbitSpeed") || !_stricmp(args->ArgV(4), "maxDistance") ||
					  !_stricmp(args->ArgV(4), "teleportDistance")))
			{
				double *field = !_stricmp(args->ArgV(4), "boneHalfLife")	? &motion.BoneHalfLife
								: !_stricmp(args->ArgV(4), "orbitHalfLife") ? &motion.RotationHalfLife
								: !_stricmp(args->ArgV(4), "orbitSpeed")	? &motion.TurnRate
								: !_stricmp(args->ArgV(4), "maxDistance")	? &motion.MaxDistance
																			: &motion.TeleportDistance;
				ok = ok && number(5, *field);
			}
			else
			{
				ok = ok && (args->ArgC() == 5 || args->ArgC() == 6 || args->ArgC() == 8) &&
					 number(4, motion.FollowHalfLife);
				if (ok && args->ArgC() >= 6)
					ok = number(5, motion.RotationHalfLife);
				if (ok && args->ArgC() == 8)
					ok = number(6, motion.MaxDistance) && number(7, motion.TeleportDistance);
			}
			ok = ok && MirvCam_EditMotion(camera->second.Id, motion);
			if (!ok)
				Tier0_Warning(
					"mirv_cam edit <index/name> follow <root half-life> [orbit half-life [max "
					"lag teleport distance]] - Attached camera damping; seconds, 0 disables.\n"
					"mirv_cam edit <index/name> follow preserveFraming 0|1 - Preserve the attachment "
					"anchor's screen direction.\n"
					"mirv_cam edit <index/name> follow framingMargin <0..0.45> - Safe frame margin.\n"
					"mirv_cam edit <index/name> follow bonePositionInfluence|boneRotationInfluence <0..1> - "
					"Scale bone motion.\n"
					"mirv_cam edit <index/name> follow bonePositionLimit|boneRotationLimit <value> - Soft "
					"motion bounds; 0 disables.\n"
					"mirv_cam edit <index/name> orbit <degrees/second> - Orbit around the "
					"attachment's world-up axis; 0 stops.\n");
			return true;
		}
		if (args->ArgC() == 10)
		{
			CameraStorageCommand(args);
			return true;
		}
		if (args->ArgC() != 3)
		{
			Tier0_Msg(
				"mirv_cam edit <index/name> [<x> <y> <z> <pitch> <yaw> <roll> <fov>] - Edit a camera.\n"
				"Without pose values, move the free camera to the saved pose; use capture to save your "
				"framing.\n"
				"With all seven pose values, set its world position, angles and FOV directly.\n"
				"mirv_cam edit <index/name> attach <entity> [bone] [mode] - Change this camera's "
				"attachment.\n"
				"mirv_cam edit <index/name> follow [...] - Configure existing attachment follow.\n"
				"mirv_cam edit <index/name> preset rigid|stable-head|soft-follow - Apply a motion preset.\n"
				"mirv_cam edit <index/name> orbit <degrees/second> - Configure attached-camera orbit.\n");
			return true;
		}
		auto found = FindCameraReference(args->ArgV(2));
		if (found == g_CameraRigs.end())
			return true;
		advancedfx::CameraPose pose;
		if (!EvaluateNamedRig(found->second, pose))
			pose = found->second.LastWorld;
		if (!found->second.Modifiers.empty())
			pose = found->second.BaseWorld;
		MirvCampathPreview_SetActive(false);
		g_CameraRigName = found->first;
		g_LastRigPose = pose;
		g_CameraSource = CameraSource::Rig;
		MirvCam_EndRigPreview();
		g_EditingCameraName = found->first;
		return true;
	}
	if (action == "rename")
	{
		if (args->ArgC() != 4)
			return true;
		auto found = FindCameraReference(args->ArgV(2));
		std::string name = args->ArgV(3);
		if (found != g_CameraRigs.end() && CameraDisplayName(found->first, found->second) == name)
			return true;
		if (found == g_CameraRigs.end() || name.empty() || name.size() > 128 || g_CameraRigs.count(name) ||
			std::all_of(name.begin(), name.end(), [](unsigned char c) { return c >= '0' && c <= '9'; }) ||
			std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; }))
		{
			Tier0_Warning("Use a unique, nonnumeric camera name.\n");
			return true;
		}
		auto node = g_CameraRigs.extract(found);
		if (g_CameraRigName == node.key())
			g_CameraRigName = name;
		if (g_EditingCameraName == node.key())
			g_EditingCameraName = name;
		if (g_LegacyCameraName == node.key())
			g_LegacyCameraName = name;
		node.key() = name;
		g_CameraRigs.insert(std::move(node));
		return true;
	}
	if (action == "capture" || action == "remove" || action == "list")
	{
		if ((action == "remove" || action == "capture") && args->ArgC() == 2)
		{
			if (g_CameraRigs.find(g_CameraRigName) == g_CameraRigs.end())
			{
				Tier0_Warning("No camera selected.\n");
				return true;
			}
			command.Words.push_back("@" + std::to_string(g_CameraRigs.at(g_CameraRigName).Id));
		}
		else
			for (int i = 2; i < args->ArgC(); ++i)
				command.Words.push_back(args->ArgV(i));
		CameraStorageCommand(&command);
		if (g_CameraRigs.empty() && g_CameraSource != CameraSource::Playback &&
			g_CameraSource != CameraSource::Sequence)
			g_RigPreview = false;
		return true;
	}
	return false;
}
bool MirvCam_SetPreviewNavigation(bool cameras)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (g_SequencePlaying && !g_CameraClips.empty())
	{
		if (MirvCam_SequencePreviewActive())
			return true;
		double begin, end;
		if (!MirvCam_SequencePreviewRange(begin, end))
			return false;
		const double time = AfxHookSource::CameraOverlay::EditingClientTime(g_MirvTime.GetTime());
		MirvCampathPreview_SetActive(false);
		ClearCameraBlend();
		g_SequencePreviewTime = std::clamp(time, begin, end);
		g_SequencePreviewLeft = g_SequencePreviewRight = false;
		g_CameraSource = CameraSource::Sequence;
		g_RigPreview = true;
		g_RigUnavailable = false;
		if (auto input = g_Hook_VClient_RenderView.m_MirvInput)
			input->SetCameraControlMode(false);
		return true;
	}
	const bool keys = g_Hook_VClient_RenderView.m_CamPath.GetSize() != 0;
	if (cameras && g_CameraRigs.empty())
		cameras = false;
	if (!cameras && !keys)
		cameras = true;
	if (cameras && g_CameraRigs.empty())
		return false;
	struct Args : advancedfx::ICommandArgs
	{
		const char *Mode;
		int ArgC() override { return 3; }
		const char *ArgV(int i) override { return i == 0 ? "mirv_cam" : i == 1 ? "preview" : Mode; }
	} args;
	args.Mode = cameras ? "cameras" : "keys";
	MirvCam_CameraCommand(&args);
	return cameras ? MirvCam_RigPreviewActive() : MirvCampathPreview_IsActive();
}
bool MirvCam_TogglePreviewNavigation()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (g_SequencePlaying)
		return MirvCam_SetPreviewNavigation(g_RigNavigation);
	const bool cameras = !g_RigNavigation;
	// Switching to an unavailable destination must leave the current view intact.
	if (!cameras && g_Hook_VClient_RenderView.m_CamPath.GetSize() == 0)
		return MirvCam_SetPreviewNavigation(true);
	if (cameras && g_CameraRigs.empty())
		return MirvCam_SetPreviewNavigation(false);
	return MirvCam_SetPreviewNavigation(cameras);
}
bool MirvCam_SelectedCameraAction(const char *action)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (std::strcmp(action, "add") && std::strcmp(action, "edit") && std::strcmp(action, "capture") &&
		std::strcmp(action, "preview") && std::strcmp(action, "remove"))
		return false;
	if (std::strcmp(action, "add") && g_CameraRigs.find(g_CameraRigName) == g_CameraRigs.end())
	{
		Tier0_Warning("Select a camera first.\n");
		return false;
	}
	if (std::strcmp(action, "add"))
		return MirvCam_CameraAction(action, g_CameraRigs.at(g_CameraRigName).Id);
	struct Args : advancedfx::ICommandArgs
	{
		const char *Action;
		std::string Name;
		int ArgC() override { return !std::strcmp(Action, "add") ? 2 : 3; }
		const char *ArgV(int i) override { return i == 0 ? "mirv_cam" : i == 1 ? Action : Name.c_str(); }
	} args;
	args.Action = action;
	args.Name = g_CameraRigName;
	const auto before = g_CameraRigs.size();
	const bool handled = MirvCam_CameraCommand(&args);
	return !std::strcmp(action, "add") ? g_CameraRigs.size() > before : handled;
}
bool MirvCam_CameraAction(const char *action, std::uint64_t id)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (!action || (std::strcmp(action, "preview") && std::strcmp(action, "edit") && std::strcmp(action, "capture") &&
					std::strcmp(action, "remove")))
		return false;
	auto found = FindRig(std::to_string(id));
	if (found == g_CameraRigs.end())
		return false;
	if (!std::strcmp(action, "capture"))
	{
		auto pose = RigCapture();
		if ((!found->second.Modifiers.empty() || CameraModifierClip(found->second, g_CameraEvaluationTime)) &&
			g_RigPreview && g_CameraSource == CameraSource::Rig && g_CameraRigName == found->first)
		{
			advancedfx::CameraPose rendered;
			if (!EvaluateNamedRig(found->second, rendered))
				return false;
			pose = found->second.BaseWorld;
		}
		return MirvCam_EditCamera(id, pose);
	}

	struct Args : advancedfx::ICommandArgs
	{
		const char *Action;
		std::string Id;
		int ArgC() override { return 3; }
		const char *ArgV(int i) override { return i == 0 ? "mirv_cam" : i == 1 ? Action : Id.c_str(); }
	} args;
	args.Action = action;
	args.Id = "@" + std::to_string(id);
	MirvCam_CameraCommand(&args);
	return std::strcmp(action, "remove") || FindRig(std::to_string(id)) == g_CameraRigs.end();
}
bool MirvCam_EditCameras(const std::vector<std::uint64_t> &ids,
						 const std::function<bool(std::uint64_t)> &edit)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	if (ids.empty() || !edit)
		return false;
	auto unique = ids;
	std::sort(unique.begin(), unique.end());
	if (std::adjacent_find(unique.begin(), unique.end()) != unique.end())
		return false;
	for (auto id : ids)
		if (FindRig(std::to_string(id)) == g_CameraRigs.end())
			return false;
	CameraEditTransaction history;
	auto before = CameraHistoryState{g_CameraRigs,	 g_CameraRigName, g_CameraClips,
									 g_SequenceDemo, g_SequenceLevel, g_CameraModifiers, g_SequenceModifiers};
	const auto source = g_CameraSource;
	const auto preview = g_RigPreview;
	const auto last = g_LastRigPose;
	const auto legacy = g_LegacyCameraName, editing = g_EditingCameraName;
	const bool freecam = g_Hook_VClient_RenderView.m_MirvInput &&
						 g_Hook_VClient_RenderView.m_MirvInput->GetCameraControlMode();
	auto retain = [](IMirvVecAngCalc *p)
	{
		if (p)
			p->AddRef();
		return std::shared_ptr<IMirvVecAngCalc>(p,
												[](IMirvVecAngCalc *c)
												{
													if (c)
														c->Release();
												});
	};
	auto liveSource = retain(g_MirvCam.Source_get()), liveAttach = retain(g_MirvCamAttachCalc);

	for (auto id : ids)
		if (!edit(id))
		{
			g_CameraRigs = std::move(before.Cameras);
			g_CameraRigName = before.Selected;
			g_CameraClips = std::move(before.Clips);
			g_SequenceDemo = before.Demo;
			g_SequenceLevel = before.Level;
			g_CameraModifiers = std::move(before.Modifiers);
			g_SequenceModifiers = std::move(before.SequenceModifiers);
			g_CameraSource = source;
			g_RigPreview = preview;
			g_LastRigPose = last;
			g_LegacyCameraName = legacy;
			g_EditingCameraName = editing;
			g_MirvCam.Source_set(liveSource.get());
			MirvCam_SetAttachCalc(liveAttach.get());
			if (auto input = g_Hook_VClient_RenderView.m_MirvInput)
				input->SetCameraControlMode(freecam);
			return false;
		}
	return true;
}
bool MirvCam_EditAttachment(std::uint64_t id, int entity, const char *bone, int mode)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	auto found = FindRig(std::to_string(id));
	if (found == g_CameraRigs.end() || entity < 0 || entity == INT_MAX || !bone || mode < 0 || mode > 3 ||
		AfxHookSource::CameraOverlay::SceneCachePreviewActive())
		return false;
	int boneIndex = -1;
	if (!Mirv_Tf2_ParseBoneArg(entity, bone, boneIndex))
		return false;
	auto calc = found->second.Rig.Attached
					? Mirv_Tf2_RetargetCamera(found->second.Target.get(), entity, boneIndex, mode)
					: g_MirvVecAngCalcs.NewTf2EntityIndexCalc(nullptr, entity, boneIndex, mode);
	if (!calc)
		return false;
	calc->AddRef();
	std::shared_ptr<IMirvVecAngCalc> target(calc, [](IMirvVecAngCalc *p) { p->Release(); });
	const double time = CameraAuthoringTime();
	auto current = found->second.LastWorld;
	auto sample = found->second;
	if (sample.Aim)
		sample.Aim = sample.Aim->CloneState();
	const double previous = g_CameraEvaluationTime;
	g_CameraEvaluationTime = time;
	advancedfx::CameraPose evaluated;
	if (EvaluateNamedRig(sample, evaluated))
		current = evaluated;
	g_CameraEvaluationTime = previous;
	if (!current.Valid())
		return false;
	auto updated = found->second;
	updated.Target = target;
	updated.EntityAddress = entity;
	updated.AttachMode = mode;
	updated.TargetHandle = RigEntityHandle(entity);
	updated.TargetLevel = g_LevelInitCount;
	updated.TargetModel = Mirv_Tf2_CameraTargetModel(entity);
	updated.DemoKey = g_VEngineClient && g_VEngineClient->IsPlayingDemo() ? g_CameraDemoKey : std::string{};
	int user = 0;
	updated.CacheIdentity = Mirv_Tf2_GetPlayerInfo(entity, nullptr, 0, &user) && user > 0
								? std::uint64_t(user)
								: (std::uint64_t(1) << 63) | updated.TargetHandle;
	updated.Follow = {};
	updated.FollowCache.reset();
	updated.AimDirty = true;
	updated.AimTime = -1;
	advancedfx::CameraPose anchor;
	double pivot[3], root[3], rootAngles[3];
	if (!CameraAttachmentTarget(updated, time, anchor, pivot, root, rootAngles))
		return false;
	if (found->second.Rig.Attached)
	{
		if (!updated.Rig.Evaluate(&anchor, current, time, pivot))
			return false;
	}
	else if (!updated.Rig.Attach(current, anchor, updated.Rig.InheritRotation, time, pivot))
		return false;
	CaptureBoneReference(updated, anchor, pivot, root, rootAngles);
	updated.LastWorld = updated.BaseWorld = current;
	updated.Available = true;
	CameraEditTransaction history;
	const bool legacy =
		g_LegacyCameraName == found->first && g_MirvCam.Source_get() == found->second.Target.get();
	found->second = std::move(updated);
	if (legacy)
	{
		MirvCam_ReleaseLiveAttachment();
		g_LegacyCameraName.clear();
		if (g_CameraSource == CameraSource::Legacy)
		{
			g_CameraRigName = found->first;
			g_CameraSource = CameraSource::Rig;
			g_RigPreview = true;
			g_LastRigPose = current;
			if (auto input = g_Hook_VClient_RenderView.m_MirvInput)
				input->SetCameraControlMode(false);
		}
	}
	return true;
}
bool MirvCam_EditCollision(std::uint64_t id, const std::optional<MirvCameraCollisionSettings> &settings)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	auto found = FindRig(std::to_string(id));
	if (found == g_CameraRigs.end() || (settings && !settings->Valid()))
		return false;
	const std::optional<MirvCameraCollisionSettings> value =
		settings ? std::optional<MirvCameraCollisionSettings>(settings->ForAttachment()) : std::nullopt;
	if (found->second.Rig.CollisionOverride == value)
		return true;
	CameraEditTransaction edit;
	found->second.Rig.CollisionOverride = value;
	found->second.FollowCache.reset();
	found->second.AimDirty = true;
	return true;
}
bool MirvCam_EditMotion(std::uint64_t id, const advancedfx::CameraMotion &motion)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	auto found = FindRig(std::to_string(id));
	if (found == g_CameraRigs.end() || !found->second.Rig.Attached || !motion.Valid())
		return false;
	CameraEditTransaction history;
	auto &camera = found->second;
	auto settings = motion;
	// Changing speed starts a new phase at the current pose, without a position jump.
	if (settings.OrbitSpeed != camera.Rig.Motion.OrbitSpeed)
	{
		const double time = CameraAuthoringTime();
		if (!std::isfinite(time) || std::abs(time) > 1e9)
			return false;
		advancedfx::CameraPose target, current;
		double pivot[3];
		if (!CameraAttachmentTarget(camera, time, target, pivot) ||
			!camera.Rig.Evaluate(&target, current, time, pivot))
			return false;
		settings.OrbitEpoch = time;
		auto updated = camera.Rig;
		updated.Motion = settings;
		if (!updated.Attach(current, target, updated.InheritRotation, time, pivot))
			return false;
		camera.Rig.Pose = updated.Pose;
	}
	else
		settings.OrbitEpoch = camera.Rig.Motion.OrbitEpoch;
	if (settings == camera.Rig.Motion)
		return true;
 // Keep the live spring and collision recovery state across parameter edits.
 // The controller handles changed half-lives/teleports from its actual last sample;
 // clearing it here discarded return damping and could skip a wall during retargeting.
 camera.Rig.Motion = settings;
	camera.FollowCache.reset();
	// Follow owns position; changing its settings must not reseed active aim from bone angles.
	camera.AimDirty = true;
	return true;
}
std::vector<MirvCameraModifier> MirvCam_Modifiers()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	return g_CameraModifiers;
}
bool MirvCam_SetModifierLive(MirvCameraModifier &modifier, std::uint64_t *gesture)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	CamPath checked;
	if (modifier.Name.empty() || modifier.Name.size() > 128 || !checked.SetModifiers({modifier.Settings}) ||
		(modifier.Settings.Type != CamPath::ModifierType::Noise &&
		 modifier.Settings.Type != CamPath::ModifierType::Oscillation &&
		 modifier.Settings.Type != CamPath::ModifierType::Limits &&
		 modifier.Settings.Type != CamPath::ModifierType::Remap))
		return false;
	auto found = std::find_if(g_CameraModifiers.begin(), g_CameraModifiers.end(),
							  [&](const auto &m) { return m.Id == modifier.Id; });
	if (modifier.Id && found == g_CameraModifiers.end())
		return false;
	if (!modifier.Id && g_CameraModifiers.size() >= 128)
		return false;
	std::string uniqueName = modifier.Name;
	if (!modifier.Id)
	{
		unsigned suffix = 2;
		while (std::any_of(g_CameraModifiers.begin(), g_CameraModifiers.end(),
						   [&](const auto &m) { return m.Name == uniqueName; }))
			uniqueName = modifier.Name.substr(0, 120) + " " + std::to_string(suffix++);
	}
	else if (modifier.Name != found->Name && std::any_of(g_CameraModifiers.begin(), g_CameraModifiers.end(),
						 [&](const auto &m) { return m.Id != modifier.Id && m.Name == modifier.Name; }))
		return false;
	if (modifier.Id && found->Name == uniqueName && found->Settings == modifier.Settings) return true;
 CameraEditTransaction history(true, gesture);
	modifier.Name = uniqueName;
	if (!modifier.Id)
	{
		modifier.Id = g_NextModifierId++;
		g_CameraModifiers.push_back(modifier);
	}
	else
		*found = modifier;
	++g_CameraCaptureRevision;
	return true;
}
bool MirvCam_SetModifier(MirvCameraModifier &modifier) { return MirvCam_SetModifierLive(modifier, nullptr); }
bool MirvCam_MakeSequenceModifierUnique(std::uint64_t id, advancedfx::SequenceModifierClip &result)
{
 std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
 auto clip = std::find_if(g_SequenceModifiers.begin(), g_SequenceModifiers.end(), [&](const auto &c){return c.Id == id;});
 if (clip == g_SequenceModifiers.end()) return false;
 auto definition = std::find_if(g_CameraModifiers.begin(), g_CameraModifiers.end(), [&](const auto &m){return m.Id == clip->Definition;});
 if (definition == g_CameraModifiers.end()) return false;
 auto copy = *definition; copy.Id = 0;
 CameraEditTransaction history;
 if (!MirvCam_SetModifier(copy)) return false;
 clip->Definition = copy.Id;
 result = *clip;
 return true;
}
bool MirvCam_RemoveModifier(std::uint64_t id)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	auto found = std::find_if(g_CameraModifiers.begin(), g_CameraModifiers.end(),
							  [&](const auto &m) { return m.Id == id; });
	if (found == g_CameraModifiers.end())
		return false;
	CameraEditTransaction history;
	for (auto &entry : g_CameraRigs)
	{
		auto &links = entry.second.Modifiers;
		links.erase(std::remove_if(links.begin(), links.end(), [&](const auto &l) { return l.Id == id; }),
					links.end());
	}
	for (auto &clip : g_CameraClips)
		clip.Modifiers.erase(std::remove_if(clip.Modifiers.begin(), clip.Modifiers.end(),
											[&](const auto &link) { return link.Id == id; }),
							 clip.Modifiers.end());
 g_SequenceModifiers.erase(std::remove_if(g_SequenceModifiers.begin(), g_SequenceModifiers.end(),
  [&](const auto &clip){return clip.Definition == id;}), g_SequenceModifiers.end());
 if (g_CameraClips.empty() && g_SequenceModifiers.empty()) {g_SequenceDemo.clear(); g_SequenceLevel = -1;}
	g_CameraModifiers.erase(found);
	++g_CameraCaptureRevision;
	return true;
}
bool MirvCam_SetModifierLinks(std::uint64_t camera, const std::vector<advancedfx::CameraModifierLink> &links)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	auto found = FindRig(std::to_string(camera));
	if (found == g_CameraRigs.end() || links.size() > 64)
		return false;
	for (const auto &link : links)
		if (!std::isfinite(link.Influence) || link.Influence < 0 || link.Influence > 1 ||
			std::none_of(g_CameraModifiers.begin(), g_CameraModifiers.end(),
						 [&](const auto &m) { return m.Id == link.Id; }))
			return false;
	CameraEditTransaction history;
	found->second.Modifiers = links;
	return true;
}
bool MirvCam_EditCamera(std::uint64_t id, const advancedfx::CameraPose &pose)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	CameraEditTransaction history;
	auto found = FindRig(std::to_string(id));
	return found != g_CameraRigs.end() && EditCameraPose(found->first, found->second, pose);
}
std::vector<advancedfx::CameraInfo> MirvCam_Cameras(bool evaluate)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	std::vector<advancedfx::CameraInfo> cameras;
	cameras.reserve(g_CameraRigs.size());
	for (auto iterator : OrderedCameras())
	{
		auto &entry = *iterator;
		auto &rig = entry.second;
		advancedfx::CameraPose pose;
		auto collisionDebug = rig.Follow;
		if (evaluate && !(g_CameraSource == CameraSource::Rig && g_RigPreview && entry.first == g_CameraRigName))
		{
			auto sample = rig;
			if (rig.Aim)
				sample.Aim = rig.Aim->CloneState();
			EvaluateIndividualCamera(sample, pose);
			collisionDebug = sample.Follow;
			rig.LastWorld = sample.LastWorld;
			rig.BaseWorld = sample.BaseWorld;
			rig.Available = sample.Available;
		}
		advancedfx::CameraInfo info;
		info.Id = rig.Id;
		info.Index = cameras.size();
		info.Modifiers = rig.Modifiers;
		info.Name = CameraDisplayName(entry.first, rig);
		info.Pose = rig.LastWorld;
		info.BasePose = rig.BaseWorld;
		info.Attached = rig.Rig.Attached;
		info.Available = rig.Available;
		info.Motion = rig.Rig.Motion;
  info.CollisionOverride=rig.Rig.CollisionOverride;
		if (rig.Rig.CollisionOverride.value_or(MirvCameraCollisionGet()).Debug && rig.Rig.CollisionOverride.value_or(MirvCameraCollisionGet()).Attached &&
			collisionDebug.CollisionActive && !AfxHookSource::CameraOverlay::SceneCachePreviewActive() &&
			!MirvCam_SequencePreviewActive())
		{
			info.CollisionDebug = true;
			info.CollisionBlocked = collisionDebug.SubjectBlocked || !collisionDebug.Valid;
			info.CollisionAnchorEmbedded = collisionDebug.AnchorEmbedded;
			info.CollisionContact = collisionDebug.HasContact;
			info.CollisionRadius = collisionDebug.CollisionRadius;
			for (int a = 0; a < 3; ++a)
			{
				info.CollisionAnchor[a] = collisionDebug.CollisionAnchor[a];
				info.CollisionDesired[a] = collisionDebug.CollisionDesired[a];
				info.CollisionPosition[a] = collisionDebug.Position[a];
				info.CollisionHit[a] = collisionDebug.Contact[a];
				info.CollisionNormal[a] = collisionDebug.ContactNormal[a];
			}
		}

		if (rig.Target)
			Mirv_Tf2_CameraBone(rig.Target.get(), info.BoneIndex, info.BoneName);
		info.Selected = entry.first == g_CameraRigName;
		auto input = g_Hook_VClient_RenderView.m_MirvInput;
		info.Viewed = (g_RigPreview && info.Selected && g_CameraSource == CameraSource::Rig) ||
					  (g_SequencePlaying && !g_RigPreview && g_CameraSource == CameraSource::Sequence &&
					   g_SequenceCamera == rig.Id && !MirvCampathPreview_IsActive() &&
					   (!input || !input->GetCameraControlMode()));
		info.EntityAddress = rig.EntityAddress;
		info.AttachMode = rig.AttachMode;
		if (rig.Aim)
		{
			info.AimActive = rig.Aim->Active;
			info.AimSnap = rig.Aim->SnapTo;
			info.AimCustomSource = rig.Aim->Source_get() && !rig.Aim->HasTf2EntitySource();
			info.AimEntity = rig.Aim->HasTf2EntitySource() ? rig.Aim->EntityIndex : -1;
			const auto &point = rig.Aim->GetTargetPoint();
			info.AimPoint = {point.X, point.Y, point.Z};
			info.AimOffset = {rig.Aim->OffSet.X, rig.Aim->OffSet.Y, rig.Aim->OffSet.Z};
			info.AimVelocity = rig.Aim->LimitVelocity;
			info.AimAcceleration = rig.Aim->LimitAcceleration;
		}
		cameras.push_back(std::move(info));
	}
	std::sort(cameras.begin(), cameras.end(), [](const auto &a, const auto &b) { return a.Id < b.Id; });
	return cameras;
}
size_t MirvCam_CameraCount()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	return g_CameraRigs.size();
}
bool MirvCam_SelectCamera(std::uint64_t id)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	auto found = FindRig(std::to_string(id));
	if (found == g_CameraRigs.end())
		return false;
	if (g_RigPreview && g_CameraSource == CameraSource::Rig)
	{
		struct Args : advancedfx::ICommandArgs
		{
			std::string Id;
			int ArgC() override { return 3; }
			const char *ArgV(int i) override { return i == 0 ? "mirv_cam" : i == 1 ? "preview" : Id.c_str(); }
		} args;
		args.Id = "@" + std::to_string(id);
		return MirvCam_CameraCommand(&args);
	}
	g_CameraRigName = found->first;
	g_EditingCameraName.clear();
	return true;
}
void MirvCam_ClearCameraSelection()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (g_RigPreview && g_CameraSource == CameraSource::Rig)
		MirvCam_EndRigPreview();
	g_CameraRigName.clear();
	g_EditingCameraName.clear();
}
bool MirvCam_RenameCamera(std::uint64_t id, const char *name)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	auto found = FindRig(std::to_string(id));
	if (found == g_CameraRigs.end() || !name)
		return false;
	if (found->first == name || CameraDisplayName(found->first, found->second) == name)
		return true;
	struct Args : advancedfx::ICommandArgs
	{
		std::string Id, Name;
		int ArgC() override { return 4; }
		const char *ArgV(int i) override
		{
			return i == 0 ? "mirv_cam" : i == 1 ? "rename" : i == 2 ? Id.c_str() : Name.c_str();
		}
	} args;
	args.Id = "@" + std::to_string(id);
	args.Name = name;
	MirvCam_CameraCommand(&args);
	found = FindRig(std::to_string(id));
	return found != g_CameraRigs.end() && found->first == name;
}
bool MirvCam_RenameSelectedCamera(const char *name)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	auto found = g_CameraRigs.find(g_CameraRigName);
	return found != g_CameraRigs.end() && MirvCam_RenameCamera(found->second.Id, name);
}
void MirvCam_NotifyDemoFile(const char *file, const char *gameDirectory)
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	if (!file || !*file)
		return;
	try
	{
		std::string text = file;
		std::replace(text.begin(), text.end(), '\\', '/');
		std::filesystem::path path(text);
		if (!path.has_extension())
			path += ".dem";
		if (path.is_relative() && gameDirectory && *gameDirectory)
		{
			std::string gameText = gameDirectory;
			std::replace(gameText.begin(), gameText.end(), '\\', '/');
			auto game = std::filesystem::path(gameText).lexically_normal();
			while (game.filename().empty() && game.parent_path() != game)
				game = game.parent_path();
			const bool includesGameDirectory =
				!_stricmp(path.begin()->string().c_str(), game.filename().string().c_str());
			path = (includesGameDirectory ? game.parent_path() : game) / path;
		}
		std::error_code error;
		auto canonical = std::filesystem::weakly_canonical(path, error);
		std::string key = (error ? path.lexically_normal() : canonical).generic_string();
		std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		error.clear();
		const auto size = std::filesystem::file_size(path, error);
		if (!error)
		{
			const auto stamp = std::filesystem::last_write_time(path, error);
			if (!error)
				key += "|" + std::to_string(size) + "|" + std::to_string(static_cast<long long>(stamp.time_since_epoch().count()));
		}
		g_CameraDemoKey = key;
	}
	catch (...)
	{
		g_CameraDemoKey.clear();
	}
}
CON_COMMAND(mirv_cam, "Control camera source entity and offset.")
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	CameraEditTransaction history(args->ArgC() >= 3 && !_stricmp(args->ArgV(1), "attach") &&
								  _stricmp(args->ArgV(2), "follow"));
	if (MirvCam_CameraCommand(args)) return;
	int argc = args->ArgC();

	if (2 <= argc)
	{
		char const * arg1 = args->ArgV(1);

		if (!_stricmp("collision", arg1)) { MirvCameraCollisionCommand(args); return; }

		if (0 == _stricmp("source", arg1))
		{
			if (3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				if (0 == _stricmp("calcVecAng", arg2))
				{
					if (4 <= argc)
					{
						IMirvVecAngCalc * vecAng = g_MirvVecAngCalcs.GetByName(args->ArgV(3));

						if (!vecAng)
							Tier0_Warning("No vecAng calc \"%s\" exists.\n", args->ArgV(3));

						g_MirvCam.Source_set(vecAng);

						return;
					}

					IMirvVecAngCalc * vecAng = g_MirvCam.Source_get();

					Tier0_Msg(
						"mirv_cam source calcVecAng <sVecAngCalcName> - Calc to use as source (<sVecAngCalcName> is name from mirv_calcs vecAng).\n"
						"Current value: %s"
						, vecAng ? "" : "(none)"
					);

					if (vecAng) { vecAng->Console_PrintBegin(); vecAng->Console_PrintEnd(); }
					Tier0_Msg("\n");

					return;
				}
				else if (0 == _stricmp("calcVecAngClear", arg2))
				{
					g_MirvCam.Source_set(0);	

					return;
				}
				else if (0 == _stricmp("handle", arg2))
				{
					if (4 <= argc)
					{
						if (SourceSdkVer_TF2 == g_SourceSdkVer || SourceSdkVer_TF2Classified == g_SourceSdkVer)
						{
							Tier0_Warning(
								"mirv_cam source handle is not supported for TF2.\n"
								"Use mirv_calcs vecAng add tf2Entity <sName> <iEntityIndex> [<iBoneIndex>] and mirv_cam source calcVecAng <sName> instead.\n"
							);
							return;
						}

						char const * arg3 = args->ArgV(3);

						if (0 == _stricmp("none", arg3))
							g_MirvCam.m_SourceHandle = SOURCESDK_CSGO_INVALID_EHANDLE_INDEX;
						else
							g_MirvCam.m_SourceHandle = atoi(arg3);

						g_MirvCam.RebuildCalc();

						return;
					}

					Tier0_Msg(
						"mirv_cam source handle none|<n> - Handle to use as source, use mirv_listentities to find the entityHandle or mirv_streams ... picker.\n"
						"Handle: %i%s\n"
						, g_MirvCam.m_SourceHandle.ToInt()
						, g_MirvCam.m_SourceHandle.IsValid() ? "" : " (none)"
					);

					return;
				}
				else
				if (0 == _stricmp("origin", arg2))
				{
					if (4<= argc)
					{
						char const * arg3 = args->ArgV(3);

						if (0 == _stricmp("net", arg3))
						{
							g_MirvCam.m_SourceOrigin = CMirvCam::O_Net;

							g_MirvCam.RebuildCalc();

							return;
						}
						else
						if (0 == _stricmp("view", arg3))
						{
							g_MirvCam.m_SourceOrigin = CMirvCam::O_View;

							g_MirvCam.RebuildCalc();

							return;
						}
					}

					char const * curValue = "[unknown]";
					switch (g_MirvCam.m_SourceOrigin)
					{
					case CMirvCam::O_Net:
						curValue = "net";
						break;
					case CMirvCam::O_View:
						curValue = "view";
						break;
					}

					Tier0_Msg(
						"mirv_cam source origin net|view - Source origin to use.\n"
						"Current value: %s\n",
						curValue
					);
					return;
				}
				else if (0 == _stricmp("angles", arg2))
				{
					if (4 <= argc)
					{
						char const * arg3 = args->ArgV(3);

						if (0 == _stricmp("net", arg3))
						{
							g_MirvCam.m_SourceAngles = CMirvCam::A_Net;

							g_MirvCam.RebuildCalc();

							return;
						}
						else
							if (0 == _stricmp("view", arg3))
							{
								g_MirvCam.m_SourceAngles = CMirvCam::A_View;

								g_MirvCam.RebuildCalc();

								return;
							}
					}

					char const * curValue = "[unknown]";
					switch (g_MirvCam.m_SourceAngles)
					{
					case CMirvCam::A_Net:
						curValue = "net";
						break;
					case CMirvCam::A_View:
						curValue = "view";
						break;
					}

					Tier0_Msg(
						"mirv_cam source angles net|view - Source angles to use.\n"
						"Current value: %s\n",
						curValue
					);
					return;
				}
				else if (0 == _stricmp("attachment", arg2))
				{
					if (4 <= argc)
					{
						g_MirvCam.m_SourceAttachment = args->ArgV(3);

						g_MirvCam.RebuildCalc();

						return;
					}

					Tier0_Msg(
						"mirv_cam source attachment <sName> - use e.g. \"muzzle_flash\" for 3rd person weapon entites for great results.\n"
						"Current value: %s\n"
						, g_MirvCam.m_SourceAttachment.c_str()
					);
					return;
				}
				else if (0 == _stricmp("attachmentNone", arg2))
				{
					g_MirvCam.m_SourceAttachment.clear();

					g_MirvCam.RebuildCalc();

					return;
				}
				else
				if (0 == _stricmp("originUse", arg2))
				{
					if (6 <= argc)
					{
						g_MirvCam.m_SourceUseX = 0 != atoi(args->ArgV(3));
						g_MirvCam.m_SourceUseY = 0 != atoi(args->ArgV(4));
						g_MirvCam.m_SourceUseZ = 0 != atoi(args->ArgV(5));
						return;
					}

					Tier0_Msg(
						"mirv_cam source originUse <iUseX> <iUseY> <iUseZ> - Use 0 for don't use, 1 for use.\n"
						"Current value: %i %i %i\n"
						, g_MirvCam.m_SourceUseX ? 1 : 0
						, g_MirvCam.m_SourceUseY ? 1 : 0
						, g_MirvCam.m_SourceUseZ ? 1 : 0
					);
					return;
				}
				else if (0 == _stricmp("anglesUse", arg2))
				{
					if (6 <= argc)
					{
						g_MirvCam.m_SourceUseXRotation = 0 != atoi(args->ArgV(3));
						g_MirvCam.m_SourceUseYRotation = 0 != atoi(args->ArgV(4));
						g_MirvCam.m_SourceUseZRotation = 0 != atoi(args->ArgV(5));
						return;
					}

					Tier0_Msg(
						"mirv_cam source anglesUse <iUseRotX> <iUseRotY> <iUseRotZ> - Use 0 for don't use, 1 for use.\n"
						"Current value: %i %i %i\n"
						, g_MirvCam.m_SourceUseXRotation ? 1 : 0
						, g_MirvCam.m_SourceUseYRotation ? 1 : 0
						, g_MirvCam.m_SourceUseZRotation ? 1 : 0
					);
					return;
				}
			}

			Tier0_Msg(
				"mirv_cam source calcVecAng [...] - Calc to use as source (overrides handle, origin, angles, attachment, attachmentNone).\n"
				"mirv_cam source calcVecAngClear - Clear source (overrides handle, origin, angles, attachment, attachmentNone).\n"
				"mirv_cam source handle [...] - Entity handle to use as source.\n"
				"mirv_cam source origin [...] - Controls source origin type.\n"
				"mirv_cam source angles [...] - Controls source angles type.\n"
				"mirv_cam source attachment [...] - Controls if and what attachment to use as source.\n"
				"mirv_cam source attachmentNone - Use no attachment.\n"
				"mirv_cam source originUse [...] - Controls which components of source origin to use.\n"
				"mirv_cam source anglesUse [...] - Controls which components of source angles to use.\n"
			);
			return;
		}
		else if (0 == _stricmp("fov", arg1))
		{
			if (3 <= argc)
			{
				char const * arg2 = args->ArgV(2);

				if (0 == _stricmp("calc", arg2))
				{
					if (4 <= argc)
					{
						IMirvFovCalc * calc = g_MirvFovCalcs.GetByName(args->ArgV(3));

						if (!calc)
							Tier0_Warning("No fov calc \"%s\" exists.\n", args->ArgV(3));

						g_MirvCam.Fov_set(calc);

						return;
					}

					IMirvFovCalc * calc = g_MirvCam.Fov_get();

					Tier0_Msg(
						"mirv_cam fov calc <sFovCalcName> - Calc to use as source (<sFovCalcName> is name from mirv_calcs fov).\n"
						"Current value: %s"
						, calc ? "" : "(none)"
					);

					if (calc) { calc->Console_PrintBegin(); calc->Console_PrintEnd(); }
					Tier0_Msg("\n");

					return;
				}
				else if (0 == _stricmp("calcClear", arg2))
				{
					g_MirvCam.Fov_set(0);

					return;
				}
			}

			Tier0_Msg(
				"mirv_cam fov calc [...] - Calc to use for fov.\n"
				"mirv_cam fov calcClear - Clear calc.\n"
			);
			return;
		}
		else
		if (0 == _stricmp("offset", arg1))
		{
			if (5 <= argc)
			{
				g_MirvCam.m_OffsetForwad = (float)atof(args->ArgV(2));
				g_MirvCam.m_OffsetLeft = (float)atof(args->ArgV(3));
				g_MirvCam.m_OffsetUp = (float)atof(args->ArgV(4));

				if (8 <= argc)
				{
					g_MirvCam.m_OffsetForwardRot = (float)atof(args->ArgV(5));
					g_MirvCam.m_OffseLeftRot = (float)atof(args->ArgV(6));
					g_MirvCam.m_OffsetUpRot = (float)atof(args->ArgV(7));
				}
				return;
			}
			else if (3 <= argc && 0 == _stricmp("none", args->ArgV(2)))
			{
				g_MirvCam.m_OffsetForwad = 0;
				g_MirvCam.m_OffsetLeft = 0;
				g_MirvCam.m_OffsetUp = 0;

				g_MirvCam.m_OffsetForwardRot = 0;
				g_MirvCam.m_OffseLeftRot = 0;
				g_MirvCam.m_OffsetUpRot =0;

				return;
			}


			Tier0_Msg(
				"mirv_cam offset none - No camera offset.\n"
				"mirv_cam offset <fXForward> <fYLeft> <fZUp> [<fRotXForward> <fRotYLeft> <fRotZUp>] - Camera offset location, rotation optional, floating point values.\n"
				"Current value: <fXForward>=%f <fYLeft>=%f <fZUp>=%f <fRotXForward>=%f <fRotYLeft>=%f <fRotZUp>=%f\n"
				, g_MirvCam.m_OffsetForwad, g_MirvCam.m_OffsetLeft, g_MirvCam.m_OffsetUp
				, g_MirvCam.m_OffsetForwardRot, g_MirvCam.m_OffseLeftRot, g_MirvCam.m_OffsetUpRot
			);
			return;
		}
		else if (0 == _stricmp("attach", arg1))
		{
			if (argc >= 3 && !_stricmp(args->ArgV(2), "follow"))
			{
				MirvCameraAttachFollowCommand(args);
				return;
			}
			if (!(SourceSdkVer_TF2 == g_SourceSdkVer || SourceSdkVer_TF2Classified == g_SourceSdkVer))
			{
				Tier0_Warning("mirv_cam attach is only supported for TF2.\n");
				return;
			}

			if (3 <= argc && 0 == _stricmp("clear", args->ArgV(2)))
			{
				ClearCameraAttachment(g_MirvCamAttachCalc && g_MirvCam.Source_get() == g_MirvCamAttachCalc);
				g_MirvCam.Source_set(0);
				MirvCam_SetAttachCalc(0);
				return;
			}


			if (AfxHookSource::CameraOverlay::SceneCachePreviewActive())
			{
				Tier0_Warning("Return to live demo playback to attach a camera, then preview it through Scene Cache.\n");
				return;
			}
			if (3 <= argc)
			{
				const char *target = args->ArgV(2);
				int entityIndex = -1;

				bool numeric = '\0' != target[0];
				for (const char *c = target; *c; ++c)
				{
					if (*c < '0' || '9' < *c)
					{
						numeric = false;
						break;
					}
				}

				if (numeric)
				{
					char *end = nullptr;
					const long slot = std::strtol(target, &end, 10);
					if (end == target || *end || slot < 0 || slot >= INT_MAX)
					{
						Tier0_Warning("Entity address must be a non-negative integer below INT_MAX.\n");
						return;
					}
					entityIndex = int(slot);
				}
				else
				{
					// Find a player by (part of) the name, ignoring case.
					std::string needle(target);
					std::transform(needle.begin(), needle.end(), needle.begin(),
								   [](unsigned char c) { return (char)tolower(c); });

					int matches = 0;
					std::string matchList;
					const int maxPlayers = Mirv_Tf2_GetMaxPlayers();

					for (int i = 1; i <= maxPlayers; ++i)
					{
						char name[64];
						if (!Mirv_Tf2_GetPlayerInfo(i, name, sizeof(name), 0))
							continue;

						std::string hay(name);
						std::transform(hay.begin(), hay.end(), hay.begin(),
									   [](unsigned char c) { return (char)tolower(c); });

						if (std::string::npos == hay.find(needle))
							continue;

						if (0 == matches)
							entityIndex = i;

						++matches;
						matchList += "  " + std::to_string(i) + ": " + name + "\n";
					}

					if (0 == matches)
					{
						Tier0_Warning("No player with \"%s\" in the name found (see mirv_listplayers).\n", target);
						return;
					}

					if (1 < matches)
					{
						Tier0_Warning("More than one player matches \"%s\", use the entity index instead:\n%s", target,
									  matchList.c_str());
						return;
					}
				}

				if (entityIndex < 0)
				{
					Tier0_Warning("Entity index %i is out of range.\n", entityIndex);
					return;
				}

				if (entityIndex >= 2048 && Mirv_Tf2_HandleForAddress(entityIndex) == 0xffffffffu)
				{
					Tier0_Warning("Client entity ID %i is unavailable; see mirv_listentities.\n", entityIndex);
					return;
				}
				int boneIndex = -1;

				if (4 <= argc && !Mirv_Tf2_ParseBoneArg(entityIndex, args->ArgV(3), boneIndex))
					return;

				const float previousOffsets[] = {g_MirvCam.m_OffsetForwad, g_MirvCam.m_OffsetLeft,
												 g_MirvCam.m_OffsetUp,	   g_MirvCam.m_OffsetForwardRot,
												 g_MirvCam.m_OffseLeftRot, g_MirvCam.m_OffsetUpRot};
				auto restoreOffsets = [&]()
				{
					g_MirvCam.m_OffsetForwad = previousOffsets[0];
					g_MirvCam.m_OffsetLeft = previousOffsets[1];
					g_MirvCam.m_OffsetUp = previousOffsets[2];
					g_MirvCam.m_OffsetForwardRot = previousOffsets[3];
					g_MirvCam.m_OffseLeftRot = previousOffsets[4];
					g_MirvCam.m_OffsetUpRot = previousOffsets[5];
				};
				if (7 <= argc)
				{
					g_MirvCam.m_OffsetForwad = (float)atof(args->ArgV(4));
					g_MirvCam.m_OffsetLeft = (float)atof(args->ArgV(5));
					g_MirvCam.m_OffsetUp = (float)atof(args->ArgV(6));

					if (10 <= argc)
					{
						g_MirvCam.m_OffsetForwardRot = (float)atof(args->ArgV(7));
						g_MirvCam.m_OffseLeftRot = (float)atof(args->ArgV(8));
						g_MirvCam.m_OffsetUpRot = (float)atof(args->ArgV(9));
					}
				}

				// Register first; an unavailable target must not replace the current source.
				auto calc = g_MirvVecAngCalcs.NewTf2EntityIndexCalc(0, entityIndex, boneIndex, g_MirvCamAttachMode);
				if (!calc)
				{
					restoreOffsets();
					return;
				}
				calc->AddRef();
				std::shared_ptr<IMirvVecAngCalc> pending(calc, [](IMirvVecAngCalc *p) { p->Release(); });
				SOURCESDK::Vector o;
				SOURCESDK::QAngle a;
				if (!calc->CalcVecAng(o, a))
				{
					restoreOffsets();
					Tier0_Warning("Attachment target unavailable; camera retained.\n");
					return;
				}
				float x = o.x, y = o.y, z = o.z, pitch = a.x, yaw = a.y, roll = a.z;
				g_MirvCam.ApplyOffset(x, y, z, roll, pitch, yaw);
				auto world = RigCapture();
				world.Position[0] = x;
				world.Position[1] = y;
				world.Position[2] = z;
				world.Rotation = Afx::Math::Quaternion::FromQREulerAngles(
					Afx::Math::QREulerAngles::FromQEulerAngles({pitch, yaw, roll}));
				if (!RegisterAttachedCamera(calc, entityIndex, g_MirvCamAttachMode, world))
				{
					restoreOffsets();
					Tier0_Warning("Could not register attached camera (target unavailable or camera limit reached).\n");
					return;
				}
				MirvCam_EndRigPreview();
				g_MirvCam.Source_set(calc);
				MirvCam_SetAttachCalc(calc);
				if (g_Hook_VClient_RenderView.m_MirvInput)
					g_Hook_VClient_RenderView.m_MirvInput->SetCameraControlMode(false);

				if (0 <= boneIndex)
					Tier0_Msg("Camera source set to entity %i, bone %i (angles: %s).\n", entityIndex, boneIndex,
							  MirvCam_AttachModeName(g_MirvCamAttachMode));
				else
					Tier0_Msg("Camera source set to entity %i.\n", entityIndex);
				return;
			}

			Tier0_Msg(
				"mirv_cam attach <entityIndex or part of player name> [<iBoneIndex or part of bone name> [<fXForward> "
				"<fYLeft> <fZUp> [<fRotXForward> <fRotYLeft> <fRotZUp>]]] - (TF2) Use the entity (or its bone) as "
				"camera source, optionally with offset (same as mirv_cam offset). Use -1 as bone for no bone.\n"
				"mirv_cam attach clear - Detach the selected camera at its current pose and clear the live "
				"attachment.\n"
				"mirv_cam attach follow [...] - Optional demo-time positional following; 0 keeps rigid attachment.\n"
				"Use mirv_listplayers to find players and mirv_listbones to find bones. The angles used for bones are "
				"controlled by mirv_cam attachMode.\n");
			return;
		}
		else if (0 == _stricmp("attachMode", arg1))
		{
			if (3 <= argc)
			{
				char const * modeName = args->ArgV(2);

				if (0 == _stricmp("bone", modeName)) g_MirvCamAttachMode = MIRV_TF2_BONEMODE_BONE;
				else if (0 == _stricmp("entity", modeName)) g_MirvCamAttachMode = MIRV_TF2_BONEMODE_ENTITY;
				else if (0 == _stricmp("aligned", modeName)) g_MirvCamAttachMode = MIRV_TF2_BONEMODE_ALIGNED;
				else if (0 == _stricmp("world", modeName)) g_MirvCamAttachMode = MIRV_TF2_BONEMODE_WORLD;
				else
					Tier0_Warning("Unknown mode \"%s\", use bone, entity, aligned or world.\n", modeName);

				return;
			}

			Tier0_Msg(
				"mirv_cam attachMode bone|entity|aligned|world - Angles for mirv_cam attach with a bone:\n"
				"bone - The bone's own angles (depends on the skeleton, usually needs rotation offsets).\n"
				"entity - The entity's facing (for players the body direction), the position is still the bone's.\n"
				"aligned - Starts looking like the entity (facing forward) and then follows the bone's rotation.\n"
				"world - Keeps the camera's current heading and offset direction while following translation.\n"
				"Set before attaching. Current value: %s\n"
				, MirvCam_AttachModeName(g_MirvCamAttachMode)
			);
			return;
		}
		else if (0 == _stricmp("order", arg1))
		{
			CSubWrpCommandArgs subArgs(args, 2);
			g_Hook_VClient_RenderView.Console_Overrides(&subArgs);
			return;
		}
	}

	Tier0_Msg(
		"mirv_cam add [name] - Add a camera at the current view.\n"
		"mirv_cam list - List session cameras.\n"
		"mirv_cam undo - Undo a camera edit.\n"
		"mirv_cam redo - Redo a camera edit.\n"
		"mirv_cam remove [index/name] - Remove a camera, or the selected camera when omitted.\n"
		"mirv_cam rename <index/name> <name> - Rename a camera.\n"
		"mirv_cam edit <index/name> [...] - Edit a camera with the free camera or numeric pose values.\n"
		"mirv_cam capture [index/name] - Recapture a camera (selected if omitted) from the current view.\n"
		"mirv_cam preview [...] - Control camera and keyframe preview.\n"
		"mirv_cam transition <ID/name|campath> <seconds> - Transition to a camera or active campath.\n"
		"mirv_cam sequence [...] - Control sequencer camera clips.\n"
		"mirv_cam save <file> - Save a cinematic project, including commands.\n"
		"mirv_cam load <file> - Load a cinematic project.\n"
		"mirv_cam bake [...] - Export a classic campath.\n"
		"mirv_cam draw [...] - Control drawing of cameras.\n"
		"mirv_cam source [...] - Control camera location.\n"
		"mirv_cam fov [...] - Control camera FOV.\n"
		"mirv_cam attach [...] - Attach the camera to a player or entity (and bone).\n"
		"mirv_cam attachMode [...] - Control which angles attachment uses for bones.\n"
		"mirv_cam offset [...] - Control camera offset (in local space).\n"
		"mirv_cam order [...] - Control order of camera overrides.\n"
		"mirv_cam collision [...] - Control free-camera and campath collision.\n");
}

bool MirvCam_RigViewActive()
{
	std::lock_guard<std::recursive_mutex> lock(g_CameraMutex);
	SyncRigLevel();
	return g_RigPreview;
}

#include "CinematicProject.inl"
