#pragma once
#include <cstdint>
#include <shared/CameraCollisionSettings.h>

#include "SourceInterfaces.h"

#include "WrpConsole.h"

#include <list>
#include <string>
#include <shared/SceneCache.h>

void CalcSmooth(double deltaT, double targetPos, double & lastPos, double & lastVel, double LimitVelocity, double LimitAcceleration);

class IMirvCalc abstract
{
public:
	virtual void AddRef(void) abstract = 0;
	virtual void Release(void) abstract = 0;;

	virtual int GetRefCount(void) abstract = 0;

	virtual  char const * GetName(void) abstract = 0;

	virtual void Console_PrintBegin(void) abstract = 0;
	virtual void Console_PrintEnd(void) abstract = 0;

	virtual void Console_Edit(IWrpCommandArgs * args) abstract = 0;
};

class IMirvHandleCalc abstract : public IMirvCalc
{
public:
	virtual bool CalcHandle(SOURCESDK::CSGO::CBaseHandle & outHandle) abstract = 0;
};

class IMirvVecAngCalc abstract : public IMirvCalc
{
public:
	virtual bool CalcVecAng(SOURCESDK::Vector & outVector, SOURCESDK::QAngle & outAngles) abstract = 0;
};

class IMirvCamCalc abstract : public IMirvCalc
{
public:
	virtual bool CalcCam(SOURCESDK::Vector & outVector, SOURCESDK::QAngle & outAngles, float & outFov) abstract = 0;
};

class IMirvFovCalc abstract : public IMirvCalc
{
public:
	virtual bool CalcFov(float & outFov) abstract = 0;
};

class IMirvBoolCalc abstract : public IMirvCalc
{
public:
	virtual bool CalcBool(bool & outResult) abstract = 0;
};

class IMirvIntCalc abstract : public IMirvCalc
{
public:
	virtual bool CalcInt(int & outResult) abstract = 0;
};

class IMirvFloatCalc abstract : public IMirvCalc
{
public:
	virtual bool CalcFloat(float& outResult) abstract = 0;
};

class CMirvHandleCalcs
{
public:
	~CMirvHandleCalcs();

	IMirvHandleCalc * GetByName(char const * name);

	IMirvHandleCalc * NewValueCalc(char const * name, int handle);
	IMirvHandleCalc * NewIndexCalc(char const * name, int entityIndex);
	IMirvHandleCalc * NewKeyCalc(char const * name, int slot);
	IMirvHandleCalc * NewActiveWeaponCalc(char const * name, IMirvHandleCalc * parent, bool world);
	IMirvHandleCalc * NewLocalPlayerCalc(char const * name);
	IMirvHandleCalc * NewObserverTargetCalc(char const * name, IMirvHandleCalc * parent);
	IMirvHandleCalc * NewOrCalc(char const * name, IMirvHandleCalc * a, IMirvHandleCalc * b);
	IMirvHandleCalc * NewOwnerEntityCalc(char const * name, IMirvHandleCalc * calc, unsigned int maxDepth = 1);

	bool Console_CheckName(char const * name);
	void Console_Remove(char const * name);
	void Console_Print(void);

private:
	std::list<IMirvHandleCalc *> m_Calcs;

	void GetIteratorByName(char const * name, std::list<IMirvHandleCalc *>::iterator & outIt);
};

extern CMirvHandleCalcs g_MirvHandleCalcs;


class CMirvVecAngCalcs
{
public:
	~CMirvVecAngCalcs();

	IMirvVecAngCalc * GetByName(char const * name);

	IMirvVecAngCalc * NewValueCalc(char const * name, float x, float y, float z, float rX, float rY, float rZ);
	IMirvVecAngCalc * NewAddCalc(char const * name, IMirvVecAngCalc * a, IMirvVecAngCalc * b);
	IMirvVecAngCalc * NewSubtractCalc(char const * name, IMirvVecAngCalc * a, IMirvVecAngCalc * b);
	IMirvVecAngCalc * NewOffsetCalc(char const * name, IMirvVecAngCalc * parent, IMirvVecAngCalc * offset, bool order);
	IMirvVecAngCalc * NewHandleCalc(char const * name, IMirvHandleCalc * handle);
	IMirvVecAngCalc * NewHandleEyeCalc(char const * name, IMirvHandleCalc * handle);
	IMirvVecAngCalc * NewHandleCalcEx(char const * name, IMirvHandleCalc * handle, bool eyeVec, bool eyeAng);
	IMirvVecAngCalc * NewTf2EntityIndexCalc(char const * name, int entityIndex, int boneIndex = -1, int mode = 0);
	IMirvVecAngCalc * NewHandleAttachmentCalc(char const * name, IMirvHandleCalc * handle, char const * attachmentName);
	IMirvVecAngCalc * NewIfCalc(char const * name, IMirvBoolCalc * condition, IMirvVecAngCalc * condTrue, IMirvVecAngCalc * condFalse);
	IMirvVecAngCalc * NewOrCalc(char const * name, IMirvVecAngCalc * a, IMirvVecAngCalc * b);
	IMirvVecAngCalc * NewCamCalc(char const * name, IMirvCamCalc * src);
	IMirvVecAngCalc * NewMotionProfile2Calc(char const * name, IMirvVecAngCalc * parent, IMirvHandleCalc * trackHandle);
	IMirvVecAngCalc * NewSwitchInterpCalc(char const * name, IMirvVecAngCalc * source, IMirvHandleCalc * switchHandle, IMirvHandleCalc * resetHandle, float holdTime, float interpTime);
	IMirvVecAngCalc * NewLocalToGlobalCalc(char const * name, IMirvVecAngCalc * source, IMirvHandleCalc * handle);
	IMirvVecAngCalc * NewGlobalToLocalCalc(char const * name, IMirvVecAngCalc * source, IMirvHandleCalc * handle);
	IMirvVecAngCalc * NewCollisionClipCalc(char const * name, IMirvVecAngCalc * source, IMirvVecAngCalc * clipTo, IMirvHandleCalc * ignoreHandle, float safeZoneDist);

	bool Console_CheckName(char const * name);
	void Console_Remove(char const * name);
	void Console_Print(void);

private:
	std::list<IMirvVecAngCalc *> m_Calcs;

	void GetIteratorByName(char const * name, std::list<IMirvVecAngCalc *>::iterator & outIt);
};

extern CMirvVecAngCalcs g_MirvVecAngCalcs;


class CMirvCamCalcs
{
public:
	~CMirvCamCalcs();

	IMirvCamCalc * GetByName(char const * name);

	IMirvCamCalc * NewCamCalc(char const * name, const char * camFileName, const char * startClientTime);
	IMirvCamCalc * NewGameCalc(char const * name);
	IMirvCamCalc * NewCurrentCalc(char const * name);
	IMirvCamCalc * NewPlayerCalc(char const* name, IMirvHandleCalc* handleCalc);
	IMirvCamCalc * NewSmoothCalc(char const * name, IMirvCamCalc * parent, IMirvHandleCalc * trackHandle);
	IMirvCamCalc * NewVecAngFovCalc(char const * name, IMirvVecAngCalc * vecAng, IMirvFovCalc * fov);

	bool Console_CheckName(char const * name);
	void Console_Remove(char const * name);
	void Console_Print(void);

private:
	std::list<IMirvCamCalc *> m_Calcs;

	void GetIteratorByName(char const * name, std::list<IMirvCamCalc *>::iterator & outIt);
};

extern CMirvCamCalcs g_MirvCamCalcs;


class CMirvFovCalcs
{
public:
	~CMirvFovCalcs();

	IMirvFovCalc * GetByName(char const * name);

	IMirvFovCalc * NewCamCalc(char const * name, IMirvCamCalc * src);

	bool Console_CheckName(char const * name);
	void Console_Remove(char const * name);
	void Console_Print(void);

private:
	std::list<IMirvFovCalc *> m_Calcs;

	void GetIteratorByName(char const * name, std::list<IMirvFovCalc *>::iterator & outIt);
};

extern CMirvFovCalcs g_MirvFovCalcs;



class CMirvBoolCalcs
{
public:
	~CMirvBoolCalcs();

	IMirvBoolCalc * GetByName(char const * name);

	IMirvBoolCalc * NewHandleCalc(char const * name, IMirvHandleCalc * handle);
	IMirvBoolCalc * NewVecAngCalc(char const * name, IMirvVecAngCalc * vecAng);
	IMirvBoolCalc * NewAliveCalc(char const * name, IMirvHandleCalc * vecAng);
	IMirvBoolCalc * NewAndCalc(char const * name, IMirvBoolCalc * a, IMirvBoolCalc * b);
	IMirvBoolCalc * NewOrCalc(char const * name, IMirvBoolCalc * a, IMirvBoolCalc * b);
	IMirvBoolCalc * NewNotCalc(char const * name, IMirvBoolCalc * a);
	IMirvBoolCalc * NewHandlesEqualCalc(char const * name, IMirvHandleCalc * a, IMirvHandleCalc * b);
	IMirvBoolCalc * NewIntsEqualCalc(char const * name, IMirvIntCalc * a, IMirvIntCalc * b);
	IMirvBoolCalc * NewClassnameMatchesCalc(char const * name, IMirvHandleCalc * handle, const char * wildCardString);

	bool Console_CheckName(char const * name);
	void Console_Remove(char const * name);
	void Console_Print(void);

private:
	std::list<IMirvBoolCalc *> m_Calcs;

	void GetIteratorByName(char const * name, std::list<IMirvBoolCalc *>::iterator & outIt);
};

extern CMirvBoolCalcs g_MirvBoolCalcs;


class CMirvIntCalcs
{
public:
	~CMirvIntCalcs();

	IMirvIntCalc * GetByName(char const * name);

	IMirvIntCalc * NewValueCalc(const char * name, int value);
	IMirvIntCalc * NewTeamNumberCalc(char const * name, IMirvHandleCalc * handle);

	bool Console_CheckName(char const * name);
	void Console_Remove(char const * name);
	void Console_Print(void);

private:
	std::list<IMirvIntCalc *> m_Calcs;

	void GetIteratorByName(char const * name, std::list<IMirvIntCalc *>::iterator & outIt);
};

extern CMirvIntCalcs g_MirvIntCalcs;


class CMirvFloatCalcs
{
public:
	~CMirvFloatCalcs();

	IMirvFloatCalc* GetByName(char const* name);

	IMirvFloatCalc* NewValueCalc(const char* name, float value);
	IMirvFloatCalc* NewIfCalc(char const* name, IMirvBoolCalc* condition, IMirvFloatCalc* condTrue, IMirvFloatCalc* condFalse);

	bool Console_CheckName(char const* name);
	void Console_Remove(char const* name);
	void Console_Print(void);

private:
	std::list<IMirvFloatCalc*> m_Calcs;

	void GetIteratorByName(char const* name, std::list<IMirvFloatCalc*>::iterator& outIt);
};

extern CMirvFloatCalcs g_MirvFloatCalcs;

void MirvCalcs_LevelInitPreEntity();


// TF2 helpers (used by mirv_listplayers, mirv_listbones and mirv_cam attach).

#define MIRV_TF2_MAX_BONES 128

// How a bone based TF2 entity calc gets its angles:
// bone: The bone's own angles (arbitrary, depends on the skeleton).
// entity: The entity's angles (position is still the bone's).
// aligned: Starts out facing like the entity and then follows the bone's rotation.
#define MIRV_TF2_BONEMODE_BONE 0
#define MIRV_TF2_BONEMODE_ENTITY 1
#define MIRV_TF2_BONEMODE_ALIGNED 2
// world: Follow entity/bone translation with a fixed world-space orientation.
#define MIRV_TF2_BONEMODE_WORLD 3

struct MirvTf2Bone_t
{
	bool valid;
	float origin[3]; // world position
	float angles[3]; // pitch, yaw, roll (degrees)
};

/// <returns>Highest possible player entity index (0 if unknown).</returns>
int Mirv_Tf2_GetMaxPlayers(void);

/// <returns>true if entityIndex is a connected player, name and user id are then filled.</returns>
bool Mirv_Tf2_GetPlayerInfo(int entityIndex, char * outName, int outNameSize, int * outUserId);

/// <returns>true on success. Origin and angles (pitch, yaw, roll) of the entity.</returns>
// Engine-thread helpers: existing network indices and HLAE-assigned client addresses.
std::uintptr_t Mirv_Tf2_AttachToolEntity(const void *entity, bool &attachedHere);
unsigned int Mirv_Tf2_EntityHandle(const void *entity);
int Mirv_Tf2_EntityAddress(const void *entity);
unsigned int Mirv_Tf2_HandleForAddress(int slot);
bool Mirv_Tf2_GetEntityOriginAngles(int entityIndex, float outOrigin[3], float outAngles[3]);

/// <param name="outBones">Array of MIRV_TF2_MAX_BONES elements.</param>
/// <param name="outCount">Highest valid bone index + 1.</param>
/// <returns>true on success.</returns>
bool Mirv_Tf2_GetBones(int entityIndex, MirvTf2Bone_t * outBones, int & outCount);

struct MirvTf2BoneName_t
{
	char name[64];
	int parent; // parent bone index, -1 for root bones
};

/// <param name="outNames">Array of MIRV_TF2_MAX_BONES elements.</param>
/// <returns>Number of bones with names (0 if names are not available).</returns>
int Mirv_Tf2_GetBoneNames(int entityIndex, MirvTf2BoneName_t * outNames);

// Optional TF2 camera collision.
struct MirvCameraAttachedState
{
	static constexpr double MaxContinuousGap = 10; // Shared follow/aim scene-time reset threshold.
	bool Valid = false, Retracted = false, Contracting = false;
	bool CollisionActive = false, AnchorEmbedded = false, SubjectBlocked = false, HasContact = false;
	double CollisionRadius = 0, CollisionAnchor[3] = {}, CollisionDesired[3] = {}, Contact[3] = {},
		   ContactNormal[3] = {};
 double FramingFocus[3] = {};
	double FramingOffset[3] = {}, FramingVelocity[3] = {};
	bool FramingActive = false;
	double LastAllowed = 0;
	const void *Identity = nullptr;
	void *Entity = nullptr;
	unsigned long long Generation = 0;
	// Read-only diagnostics; never used to drive the controller or serialized.
	unsigned long long Samples = 0, TimeRewinds = 0, StalledRootChanges = 0;
	unsigned long long InputTimeRewinds = 0;
	double InputTime = 0;
	double MaxTimeStep = 0;
	double Time = 0, ArmLength = 0, Position[3] = {}, FollowPosition[3] = {};
	double Desired[3] = {}, AuthoredAngles[3] = {}, DisplayAngles[3] = {};
	bool HasAngles = false;
	double Root[3] = {}, FollowVelocity[3] = {}, BonePosition[3] = {}, BoneVelocity[3] = {};
	double FollowHalfLife = 0, BoneHalfLife = 0;
	// Orbit, composition and focus are one shot state. Source poses remain inputs,
	// rather than repeatedly replacing the camera with an instantly rotating boom.
	Afx::Math::Quaternion Orbit, Composition, View;
	double OrbitLength = 0, OrbitYaw = 0, BlockedTime = 0;
	bool CompositionValid = false;
};
// Live state uses the existing demo clock; cached/inspection callers keep their own time.
double MirvCameraAttachedSampleTime(double fallbackTime);
// One implementation for legacy attachment and saved-camera evaluation.
// Callers own the state and settings; cached callers disable live collision tracing.
// Optional inputTime records the original client clock for diagnostics only.
bool MirvCameraAttachedEvaluate(MirvCameraAttachedState &state, const MirvCameraCollisionSettings &settings,
								unsigned long long generation, const void *identity, void *entity,
								const double pivot[3], double sceneTime, float &x, float &y, float &z,
								const double *entityOrigin = nullptr, float *angles = nullptr,
								const double *rootAngles = nullptr, const double *targetAngles = nullptr,
								const advancedfx::CameraPose *boneReference = nullptr, const double *inputTime = nullptr);
bool MirvCameraCollisionConstrain(const MirvCameraCollisionSettings &settings,void *entity,const double from[3],double position[3],const double *pivot=nullptr);
MirvCameraCollisionSettings MirvCameraCollisionGet();
bool MirvCameraCollisionSet(const MirvCameraCollisionSettings &settings);
void MirvCameraCollisionReset();
// Binding changes reset legacy state only; explicit user resets include saved rigs.
void MirvCameraAttachedReset(bool resetSavedCameras=false);
unsigned long long MirvCameraAttachedGeneration();
// Recover the authored pose if this is the current corrected view; retain history on success.
bool MirvCameraAttachedCapturePose(const void *identity, double origin[3], double angles[3]);
bool MirvCameraCollisionApply(bool freeCamera, const void *path, unsigned long long revision,
							  double sceneTime, double pathTime, const double seed[3], float &x, float &y,
							  float &z);
bool MirvCameraAttachedApply(const void *identity, void *entity, const double pivot[3], double sceneTime,
							 float &x, float &y, float &z, const double *entityOrigin = nullptr,
							 float *angles = nullptr, double fov = 90, double aspect = 16.0 / 9);
// Preserve target framing after a position correction without advancing mirv_aim twice.
bool MirvCameraAttachedReframe(const double from[3], const double to[3], const double target[3], float angles[3]);
// End optional TF2 camera collision.

// True if tracing is available. outIndex is -1 when no networked entity was hit.
bool Mirv_Tf2_TraceEntity(const double origin[3], const double angles[3], int & outIndex);

/// <summary>Parses a bone argument: A bone index or (part of) a bone name. Prints a warning if it fails.</summary>
/// <returns>true on success.</returns>
bool Mirv_Tf2_ParseBoneArg(int entityIndex, const char * arg, int & outBone);

// Cached bone/entity pivot and entity origin from the latest attachment evaluation.
bool Mirv_Tf2_GetAttachAnchor(IMirvVecAngCalc *calc, double origin[3], void *&entity, double entityOrigin[3], int *mode = nullptr);

/// <summary>Makes the camera pose (e.g. from a free camera) the fixed pose of the camera relative to the target of a TF2 entity calc (created with NewTf2EntityIndexCalc).
/// From now on position and angles follow the target (entity or bone) and keep this relative pose.</summary>
/// <param name="camOrigin">World position.</param>
/// <param name="camAngles">World angles (pitch, yaw, roll).</param>
/// <param name="outLocalOffset">Position relative to the target in the camera's own axes (forward, left, up).</param>
/// <returns>true on success.</returns>
bool Mirv_Tf2_CaptureCamera(IMirvVecAngCalc * calc, const double camOrigin[3], const double camAngles[3], float outLocalOffset[3]);

/// <returns>true on success. The entity's abs angles and render angles (pitch, yaw, roll).</returns>
bool Mirv_Tf2_GetEntityAnglesInfo(int entityIndex, float outAbsAngles[3], float outRenderAngles[3]);

// Read only receive-observed float offsets after checking the live object identity.
// Unavailable fields/angles remain untouched. No SetupBones or animation update.
void Mirv_Tf2_ReadDiagnosticFields(int entity, const void *object, const int *offsets, float *values,
                                   int count, float renderAngles[3]);

// Read-only animation diagnostic metadata (Kind: 0=float, 1=int32, 2=byte, 3=int16).
// A nonnegative VectorOffset describes a bounded CUtlVector element, not a root offset.
struct MirvTf2DiagnosticField
{
	int Offset = -1, Kind = 0, VectorOffset = -1, Element = 0, Stride = 0, Maximum = 0;
};
void *Mirv_Tf2_DiagnosticEntity(int entity);
void Mirv_Tf2_ReadAnimationDiagnostic(int entity, const void *object, const MirvTf2DiagnosticField *fields,
                                      int count, double *values, int *status, float origin[3]);
struct MirvTf2DiagnosticBones
{
	int Count = 0, Mask = 0, Frame = -1, Generation = 0;
	float Time = 0, ClientTime = 0;
	bool Success = false, Output = false;
	unsigned long long Call = 0;
	float Matrix[MIRV_TF2_MAX_BONES][12];
};
struct MirvTf2DiagnosticModel
{
	char Name[260]{};
	int Bones = 0, Poses = 0;
	int BoneFlags[MIRV_TF2_MAX_BONES]{};
	char PoseNames[24][64]{};
	float PoseStart[24]{}, PoseEnd[24]{}, PoseLoop[24]{};
};
bool Mirv_Tf2_DiagnosticModel(int entity, MirvTf2DiagnosticModel &out);

// Observes natural SetupBones calls; never requests additional evaluations.
int Mirv_Tf2_DiagnosticBoneConfigure(int entity, int &generation);
bool Mirv_Tf2_DiagnosticBonePop(MirvTf2DiagnosticBones &out);
unsigned long long Mirv_Tf2_DiagnosticBoneDropped();
void Mirv_Tf2_DiagnosticBoneStop();
// Renderer classification (unknown classes fall back to Other).
enum MirvTf2EntityCategory_t
{
 MIRV_TF2_ENTITY_PLAYER = 0,
 MIRV_TF2_ENTITY_PROJECTILE = 1,
 MIRV_TF2_ENTITY_WEAPON = 2,
 MIRV_TF2_ENTITY_COSMETIC = 3,
 MIRV_TF2_ENTITY_OTHER = 4,
 MIRV_TF2_ENTITY_RAGDOLL = 5,
 MIRV_TF2_ENTITY_GIB = 6,
 MIRV_TF2_ENTITY_BUILDING = 7,
 MIRV_TF2_ENTITY_PROP = 8,
 MIRV_TF2_ENTITY_CATEGORY_COUNT = advancedfx::SceneCache::CategoryCount
};

struct MirvTf2EntityLabel_t
{
	int category;
	int index;
	float origin[3]; // world position: Top center of the entity's world space bounds (its render origin if the bounds are not usable).
};

/// <summary>Collects the entities that should get an index label (see mirv_drawentities).</summary>
/// <param name="playersOnly">If true only players are collected, otherwise all entities that would be drawn.</param>
/// <param name="outLabels">Array with space for maxCount elements.</param>
/// <returns>Number of entities collected.</returns>
int Mirv_Tf2_CollectEntityLabels(bool playersOnly, MirvTf2EntityLabel_t * outLabels, int maxCount);


bool Mirv_Tf2_GetSceneEntity(int index, float origin[3], float angles[3], float mins[3], float maxs[3]);

// Read-only TF2 receive-table visibility; no repair/capture hooks are installed.
bool Mirv_Tf2_SceneDebris(const void *object, const void *clientClass);
bool Mirv_Tf2_ScenePlayerVisible(const void *object, const void *clientClass);
bool Mirv_Tf2_SceneEntityVisible(const void *object, const void *clientClass);
void Mirv_Tf2_SceneSkinTeam(const void *object, const void *clientClass, int &skin, int &team);
unsigned Mirv_Tf2_SceneNetworkFields(const void *object,const void *clientClass,int &model,float origin[3],float angles[3],std::uint32_t &parent);
// Value-only diagnostic against the just-captured frame, before history commit.
std::string Mirv_Tf2_SceneNetworkAudit(const advancedfx::SceneCache::Frame &frame);
bool Mirv_Tf2_SceneMoveParent(const void *object, const void *clientClass, std::uint32_t &parent);
// Opt-in scene-pose capture, including observed client-only debris. Does not change AGR recording mode.
// The cache owns immutable value data only; engine pointers are resolved for each draw.
bool Mirv_Tf2_CaptureScenePose(int index, advancedfx::SceneCache::Entity &entity, std::string &status,
 void *observedObject = nullptr);
bool Mirv_Tf2_CaptureHybridBrushReference(int index,advancedfx::SceneCache::Entity &entity,std::string &status,void *observedObject);
bool Mirv_Tf2_InstallHybridBrush();
std::string Mirv_Tf2_HybridBrushReport();
void Mirv_Tf2_ResetHybridBrushCounters();
unsigned Mirv_Tf2_RegisterHybridGameEvents();
std::string Mirv_Tf2_CameraTargetModel(int address);
int Mirv_Tf2_FindCameraTarget(std::uint64_t identity, const std::string &model);
// Clone attachment framing onto a fresh target; calc must come from NewTf2EntityIndexCalc.
IMirvVecAngCalc *Mirv_Tf2_RebindCamera(IMirvVecAngCalc *calc, int entity);
// Read-only sampled target evaluation; the calc must come from NewTf2EntityIndexCalc.
bool Mirv_Tf2_CalcCachedCamera(IMirvVecAngCalc *calc, const advancedfx::SceneCache::Entity &entity,
							   const advancedfx::SceneCache::Entity *owner, SOURCESDK::Vector &origin,
							   SOURCESDK::QAngle &angles, double *pivot = nullptr);
// Preserve captured framing while changing an existing attachment binding.
IMirvVecAngCalc *Mirv_Tf2_RetargetCamera(IMirvVecAngCalc *calc, int entity, int bone, int mode);
bool Mirv_Tf2_CameraBone(IMirvVecAngCalc *calc, int &index, std::string &name);
// Engine-thread submission only: Source queues the draw; HLAE queues resource retirement.
bool Mirv_Tf2_DrawScenePose(const advancedfx::SceneCache::Entity &entity, std::string &status,
 const advancedfx::SceneCache::Entity *owner = nullptr, bool textured = false,
 const std::shared_ptr<const advancedfx::SceneCache::Frame> &frame = {},
 advancedfx::SceneCache::ReplayTimings *timings = nullptr);

struct MirvTf2SceneEntity
{
	int Index = -1;
	void *ObservedObject = nullptr; // Engine-thread capture only; never stored in history.
	const void *ObservedRenderable = nullptr; // Same-frame audit comparison, never retained.
	int Team = -1; // Transient capture metadata.
	bool HasMoveParent = false;
	std::uint32_t MoveParent = 0xffffffff; // Temporary attachment metadata, not history.
	advancedfx::SceneCache::Entity Snapshot;
};
// One tools-list traversal per observed tick, with serial-aware transient identities.
void Mirv_Tf2_CollectSceneEntities(bool projectiles, bool weapons, bool cosmetics, bool ragdolls, bool gibs, bool buildings, bool props,
	std::vector<MirvTf2SceneEntity> &out, bool generic = false);
void Mirv_Tf2_InstallSceneStudioState(void *studio);
const char *Mirv_Tf2_SceneStudioInstallStatus();
// Same ordinary view, engine-thread, transient observation; only value data enters history.
bool Mirv_Tf2_BeginSceneLightingAudit(bool enabled,bool decals=false);
void Mirv_Tf2_FinishSceneLightingAudit(int frame);
bool Mirv_Tf2_CaptureSceneLighting(int frame,const void *renderable,advancedfx::SceneCache::Entity &entity);
void Mirv_Tf2_ReleaseSceneMaterials(); // Engine-thread level shutdown; queued references remain pinned.
void Mirv_Tf2_SceneAssetResidency(bool enabled); // Engine thread only.
void Mirv_Tf2_ClearSceneResidentAssets();
void Mirv_Tf2_SceneAssetStatus(unsigned &resident,unsigned long long &hits,unsigned long long &adds);
// Engine-thread textured view. Queued mode retains per-draw ordered completion tokens.
// Pair successful begin with end. allowQueued is opt-in at the caller.
bool Mirv_Tf2_BeginSceneStudioBatch(bool allowQueued = false,bool fastAppearance = false);
void Mirv_Tf2_EndSceneStudioBatch();

// Engine-thread polling; worker callbacks never call MDL/material APIs.
void Mirv_Tf2_SceneRenderFrame();
void Mirv_Tf2_SceneRenderStatus(unsigned &outstanding, unsigned &peak);

void Mirv_Tf2_DebugEntityLabel(int address);

#include <iosfwd>
bool Mirv_Tf2_SaveCamera(std::ostream &out, IMirvVecAngCalc *calc);
IMirvVecAngCalc *Mirv_Tf2_LoadCamera(std::istream &in);
