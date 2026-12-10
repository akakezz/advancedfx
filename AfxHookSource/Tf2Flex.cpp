#include "stdafx.h"

#include "Tf2Flex.h"

#include <Windows.h>
#include <SourceInterfaces.h>
#include <shared/AfxDetours.h>

#include "WrpConsole.h" // CON_COMMAND and IWrpCommandArgs
#include "MirvCalcs.h"  // Mirv_Tf2_GetRenderableIndices

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

extern SOURCESDK::CreateInterfaceFn g_AppSystemFactory;

namespace
{
// Eye-target hooks use the Source 2013 interfaces. IClientRenderable::SetupWeights is slot 17;
// IVModelRender::SetViewTarget is slot 2 (IVModelRender has no IAppSystem base).
struct Tf2EyeVector
{
    float x, y, z;
};

#ifdef _WIN64
using Tf2EyeSetViewTargetFn = void (*)(void *, const void *, int, const Tf2EyeVector &);
using Tf2EyeSetupWeightsFn = void (*)(void *, const void *, int, float *, float *);
#else
using Tf2EyeSetViewTargetFn = void (__thiscall *)(void *, const void *, int, const Tf2EyeVector &);
using Tf2EyeSetupWeightsFn = void (__thiscall *)(void *, const void *, int, float *, float *);
#endif

Tf2EyeSetViewTargetFn g_Tf2EyeOriginalSetViewTarget = nullptr;
std::map<void **, Tf2EyeSetupWeightsFn> g_Tf2EyeSetupWeightsOriginals;
thread_local std::uintptr_t g_Tf2EyeCurrentRenderable = 0;

// ---- How this works -------------------------------------------------------------------------------
//
// ABI (checked against Source SDK 2013 public/istudiorender.h): IStudioRender : IAppSystem. IAppSystem
// contributes 5 virtuals (slots 0-4); DrawModel is the 25th virtual declared by IStudioRender, so its slot
// is 5 + 24 = 29:
//
//   virtual void DrawModel( DrawModelResults_t *pResults, const DrawModelInfo_t &info,
//       matrix3x4_t *pBoneToWorld, float *pFlexWeights, float *pFlexDelayedWeights,
//       const Vector &modelOrigin, int flags );
//
// The flex arrays are indexed by flex DESCRIPTOR index (studiohdr_t::flexdescindex). They are filled by
// C_BaseFlex::SetupWeights before DrawModel runs, and pFlexDelayedWeights is a separate smoothed copy, so
// both arrays are written. With queued rendering (mat_queue_mode 2) the renderer reads them after this
// hook returns, so the values are left in place: nothing is restored.
//
// Animation model: normal blend/release commands are stored as per-flex keyframes. Replace commands are
// stored as full-expression events and capture a separate starting descriptor array for each model/entity.
// Once captured, a replacement is evaluated only from that frozen array and its target; later game input is
// ignored until a release event explicitly hands selected descriptors back to the live weights.

// Leading members of DrawModelInfo_t (same natural alignment on x86 and x64).
struct Tf2DrawModelInfoPrefix
{
    const unsigned char *StudioHdr; // m_pStudioHdr
    void *HardwareData;             // m_pHardwareData
    void *Decals;                   // m_Decals (pointer handle)
    int Skin;                       // m_Skin
    int Body;                       // m_Body
    int HitboxSet;                  // m_HitboxSet
    void *ClientEntity;             // m_pClientEntity
    int Lod;                        // m_Lod
};

const int kDrawNoFlexes = 0x04;          // STUDIORENDER_DRAW_NO_FLEXES
const size_t kMaxChanges = 64;           // overrides applied per draw
const size_t kMaxEntitiesPerModel = 32;  // entity pointers remembered per model (stats)
const int kScopeAll = -1;                // track scope that applies to every entity
const double kTicksPerSecond = 1.0 / 0.015; // TF2 tick interval is 15 ms (66.67 ticks per second)
const double kKeyTickTolerance = 0.75;   // keys closer than this (in ticks) are the same key

#ifdef _WIN64
using Tf2StudioDrawModelFn = void (*)(void *, void *, const Tf2DrawModelInfoPrefix &,
                                      void *, float *, float *, const void *, int);
#else
using Tf2StudioDrawModelFn = void (__fastcall *)(void *, void *, void *, const Tf2DrawModelInfoPrefix &,
                                                 void *, float *, float *, const void *, int);
#endif

Tf2StudioDrawModelFn g_Tf2FlexOriginalDrawModel = nullptr;
std::mutex g_Tf2FlexMutex;
std::atomic<unsigned long long> g_Tf2FlexTotalDraws(0);
std::atomic<unsigned long long> g_Tf2FlexHeaderRejects(0);

struct FlexNameLess
{
    bool operator()(const std::string &a, const std::string &b) const
    {
        return _stricmp(a.c_str(), b.c_str()) < 0;
    }
};

struct FlexState
{
    float Weight = 0.0f;
    float Influence = 0.0f; // 0 = the game's own weight, 1 = fully overridden
};

// A replace event owns the complete descriptor array for its scope. Captures are stored per
// model/entity because each rendered character can have a different live starting expression.
enum class FlexReplaceEventType
{
    Replace,
    Release
};

struct FlexReplaceEvent
{
    unsigned long long Id = 0;
    double Tick = 0.0;
    double Duration = 0.0;
    FlexReplaceEventType Type = FlexReplaceEventType::Replace;
    std::map<std::string, float, FlexNameLess> Targets;
    std::vector<std::string> ReleaseNames;
    bool ReleaseAll = false;
};

struct FlexReplaceCapture
{
    bool Ready = false;
    double StartTick = 0.0;
    std::vector<float> From;
};

bool operator==(const FlexState &a, const FlexState &b)
{
    return a.Weight == b.Weight && a.Influence == b.Influence;
}

struct ResolvedFlex
{
    size_t Index;
    float Weight;
    float Influence;
};

struct ResolvedEntry
{
    unsigned long long Epoch = ~0ull;
    std::vector<ResolvedFlex> Items;
};

struct FlexDrawStats
{
    unsigned long long Draws = 0;         // draws seen for this model
    unsigned long long NoWeights = 0;     // draws where the engine passed no flex weight array
    unsigned long long NoDelayed = 0;     // draws where the engine passed no delayed array
    unsigned long long NoFlexesFlag = 0;  // draws with STUDIORENDER_DRAW_NO_FLEXES
    unsigned long long Overridden = 0;    // draws where at least one override was written
    int LastLod = -1;
    bool HaveSample = false;              // details of the most recent override write
    size_t SampleIndex = 0;
    float SampleBefore = 0.0f;
    float SampleAfter = 0.0f;
};

struct FlexModelInfo
{
    std::string Name;
    std::vector<std::string> FlexNames;
    FlexDrawStats Stats;
    std::map<std::uintptr_t, unsigned long long> Entities; // m_pClientEntity -> draws
    std::map<int, ResolvedEntry> Resolved;                 // scope (entity index or kScopeAll) -> overrides
    // entity pointer -> event id -> frozen source expression
    std::map<std::uintptr_t, std::map<unsigned long long, FlexReplaceCapture>> ReplaceCaptures;
};

bool Tf2FlexContainsInsensitive(const std::string &text, const char *filter)
{
    if (!filter || !*filter)
        return true;
    const size_t length = std::strlen(filter);
    if (length > text.size())
        return false;
    for (size_t i = 0; i + length <= text.size(); ++i)
        if (0 == _strnicmp(text.c_str() + i, filter, length))
            return true;
    return false;
}

using FlexModelKey = std::pair<std::uintptr_t, std::uint32_t>;
std::map<FlexModelKey, std::shared_ptr<FlexModelInfo>> g_Tf2FlexModels;
std::deque<FlexModelKey> g_Tf2FlexModelOrder;
std::shared_ptr<FlexModelInfo> g_Tf2FlexLastModel; // most recent model that HAS flex descriptors

// ---- Keyframe tracks ------------------------------------------------------------------------------
struct FlexKey
{
    double Tick;
    float Weight;
    float Influence;
};

struct FlexTrack
{
    std::vector<FlexKey> Keys; // sorted by Tick
};

using FlexTrackMap = std::map<std::string, FlexTrack, FlexNameLess>;
using FlexStateMap = std::map<std::string, FlexState, FlexNameLess>;

// Eye gaze is a separate animation channel: yaw/pitch are local to the renderable's orientation,
// while Influence blends from the game's current target to the custom direction.
struct Tf2EyeKey
{
    double Tick;
    float Yaw;
    float Pitch;
    float Influence;
    bool Release;
};

struct Tf2EyeState
{
    float Yaw = 0.0f;
    float Pitch = 0.0f;
    float Influence = 0.0f;
    bool Release = false;
};

struct Tf2EyeOffsetTrack
{
    std::vector<Tf2EyeKey> Keys; // Yaw/Pitch are additive offsets; Influence/Release are unused.
};

enum class Tf2EyeLostMode
{
    Hold,
    Forward,
    Release
};

struct Tf2EyeTargetConfig
{
    int TargetEntity = -1;
    // -2 = automatically find a head bone; -1 = entity origin; >= 0 = explicit bone.
    int BoneIndex = -2;
    float OffsetForward = 0.0f;
    float OffsetLeft = 0.0f;
    float OffsetUp = 5.0f;
    float SmoothSeconds = 0.12f;
    float MaxSpeed = 360.0f;
    float DeadZone = 0.25f;
    Tf2EyeLostMode LostMode = Tf2EyeLostMode::Hold;
};

struct Tf2EyeTargetSnapshot
{
    bool Valid = false;
    Tf2EyeVector Position{};
    Tf2EyeVector Angles{};
};

struct Tf2EyeRuntime
{
    bool Initialized = false;
    bool HaveLastTarget = false;
    bool Reacquiring = false;
    bool HandedBack = false;
    Tf2EyeVector LastTarget{};
    float Yaw = 0.0f;
    float Pitch = 0.0f;
    float LastDesiredYaw = 0.0f;
    float LastDesiredPitch = 0.0f;
    bool HaveDesired = false;
    double LastTick = 0.0;
    double LastStableTick = -1.0;
};

struct Tf2EyeCapture
{
    float Yaw = 0.0f;
    float Pitch = 0.0f;
};

struct Tf2EyeTrack
{
    std::vector<Tf2EyeKey> Keys;
    // The takeover and release endpoints are captured per renderable. This keeps transitions
    // deterministic for each entity and avoids following live target changes during a blend.
    std::map<std::uintptr_t, Tf2EyeCapture> Captures;
    std::map<std::uintptr_t, Tf2EyeCapture> ReleaseTargets;
};

std::map<int, Tf2EyeTrack> g_Tf2EyeTracks; // scope -> eye gaze track (-1 means all entities)
std::map<int, Tf2EyeOffsetTrack> g_Tf2EyeOffsetTracks; // additive local yaw/pitch overlays
std::map<int, Tf2EyeTargetConfig> g_Tf2EyeTargetTracks; // source scope -> target entity configuration
std::map<int, Tf2EyeTargetSnapshot> g_Tf2EyeTargetSnapshots; // source scope -> latest target point
std::map<int, bool> g_Tf2EyeAutoReleaseScopes; // scopes automatically releasing after target loss
std::map<int, bool> g_Tf2EyeNoTargetScopes; // entity scopes that suppress an all-entities tracking target
std::map<std::uintptr_t, Tf2EyeRuntime> g_Tf2EyeRuntime; // per-renderable filtered output / handoff state
std::atomic<bool> g_Tf2EyeHasTracks(false);
std::atomic<bool> g_Tf2EyeHasEntityScopes(false);

std::map<int, FlexTrackMap> g_Tf2FlexTracks;    // scope -> flex name -> track (never pruned, so scrubbing works)
std::map<int, FlexStateMap> g_Tf2FlexEffective; // evaluated at g_Tf2FlexTick; only flexes with influence > 0
std::map<int, std::vector<FlexReplaceEvent>> g_Tf2FlexReplaceEvents; // scope -> ordered full-expression events
unsigned long long g_Tf2FlexNextReplaceEventId = 1;
unsigned long long g_Tf2FlexEpoch = 0;          // bumped whenever g_Tf2FlexEffective changes
double g_Tf2FlexTick = 0.0;                     // tick g_Tf2FlexEffective was built for
std::atomic<bool> g_Tf2FlexHasTracks(false);
std::atomic<bool> g_Tf2FlexHasEntityScopes(false);
std::atomic<double> g_Tf2FlexLatestTick(0.0);   // last demo tick seen (0 = none yet)
std::unordered_map<std::uintptr_t, int> g_Tf2FlexPtrToIndex; // renderable/entity pointer -> entity index

double Tf2FlexEase(double u)
{
    return u * u * (3.0 - 2.0 * u); // smoothstep: ease in and out
}

// Returns false when the track does not override anything at this tick.
bool Tf2FlexEvalTrack(const FlexTrack &track, double tick, FlexState &out)
{
    const std::vector<FlexKey> &keys = track.Keys;
    if (keys.empty() || tick < keys.front().Tick)
        return false;
    if (tick >= keys.back().Tick)
    {
        out.Weight = keys.back().Weight;
        out.Influence = keys.back().Influence;
        return true;
    }
    size_t hi = 1;
    while (hi < keys.size() && keys[hi].Tick <= tick)
        ++hi;
    const FlexKey &a = keys[hi - 1];
    const FlexKey &b = keys[hi];
    const double span = b.Tick - a.Tick;
    const double e = Tf2FlexEase(span > 0.0 ? (tick - a.Tick) / span : 1.0);
    out.Weight = static_cast<float>(a.Weight + (b.Weight - a.Weight) * e);
    out.Influence = static_cast<float>(a.Influence + (b.Influence - a.Influence) * e);
    return true;
}

void Tf2FlexSetKey(FlexTrack &track, double tick, float weight, float influence)
{
    for (FlexKey &key : track.Keys)
        if (std::fabs(key.Tick - tick) < kKeyTickTolerance)
        {
            key.Tick = tick;
            key.Weight = weight;
            key.Influence = influence;
            return;
        }
    FlexKey key;
    key.Tick = tick;
    key.Weight = weight;
    key.Influence = influence;
    auto at = track.Keys.begin();
    while (at != track.Keys.end() && at->Tick < tick)
        ++at;
    track.Keys.insert(at, key);
}

// Removes keys with lo < Tick <= hi.
void Tf2FlexEraseKeys(FlexTrack &track, double lo, double hi)
{
    track.Keys.erase(std::remove_if(track.Keys.begin(), track.Keys.end(),
                                    [lo, hi](const FlexKey &k) { return k.Tick > lo && k.Tick <= hi; }),
                     track.Keys.end());
}

// Caller holds g_Tf2FlexMutex.
void Tf2FlexRecompute()
{
    std::map<int, FlexStateMap> effective;
    for (const auto &scope : g_Tf2FlexTracks)
        for (const auto &flex : scope.second)
        {
            FlexState state;
            if (Tf2FlexEvalTrack(flex.second, g_Tf2FlexTick, state) && state.Influence > 0.0f)
                effective[scope.first][flex.first] = state;
        }
    if (!(effective == g_Tf2FlexEffective))
    {
        g_Tf2FlexEffective = std::move(effective);
        ++g_Tf2FlexEpoch;
    }
}

// Parses ticks ("30") or seconds ("0.5s").
bool Tf2FlexParseTime(const char *text, double &ticks)
{
    char *end = nullptr;
    double value = std::strtod(text, &end);
    if (!end || end == text || !std::isfinite(value) || value < 0.0)
        return false;
    if (*end == 's' || *end == 'S')
    {
        ++end;
        value *= kTicksPerSecond;
    }
    if (*end)
        return false;
    ticks = value;
    return true;
}

float Tf2FlexMix(float original, float target, float influence)
{
    if (influence >= 1.0f)
        return target;
    if (influence <= 0.0f)
        return original;
    return original + (target - original) * influence;
}

// Find the latest event at or before a demo tick.
bool Tf2FlexFindReplaceEvent(const std::vector<FlexReplaceEvent> &events, double tick, size_t &index)
{
    bool found = false;
    for (size_t i = 0; i < events.size(); ++i)
    {
        if (events[i].Tick > tick + kKeyTickTolerance * 0.5)
            break;
        index = i;
        found = true;
    }
    return found;
}

void Tf2FlexBuildReplaceTarget(const FlexModelInfo &model, const FlexReplaceEvent &event,
                               std::vector<float> &target)
{
    target.assign(model.FlexNames.size(), 0.0f);
    for (size_t i = 0; i < model.FlexNames.size(); ++i)
    {
        auto found = event.Targets.find(model.FlexNames[i]);
        if (found != event.Targets.end())
            target[i] = found->second;
    }
}

bool Tf2FlexReleaseSelects(const FlexReplaceEvent &event, const std::string &name)
{
    if (event.ReleaseAll)
        return true;
    for (const std::string &wanted : event.ReleaseNames)
        if (0 == _stricmp(wanted.c_str(), name.c_str()))
            return true;
    return false;
}

// Evaluates an event at an arbitrary demo tick. The event's source snapshot is captured once per
// model/entity. Later game animation is never sampled during a Replace event; it is only sampled
// during a Release event, where handing control back to the game is intentional.
bool Tf2FlexEvalReplaceEventAt(FlexModelInfo &model, std::uintptr_t entity, int scope,
                               const std::vector<FlexReplaceEvent> &events, size_t eventIndex,
                               double tick, double observedTick, const float *liveWeights,
                               std::vector<float> &out, bool &active)
{
    if (!liveWeights || eventIndex >= events.size())
        return false;

    const FlexReplaceEvent &event = events[eventIndex];
    FlexReplaceCapture &capture = model.ReplaceCaptures[entity][event.Id];
    if (!capture.Ready)
    {
        std::vector<float> source;
        bool sourceActive = false;

        if (eventIndex > 0)
        {
            // A later replace starts from the expression produced by the previous event at this tick.
            if (!Tf2FlexEvalReplaceEventAt(model, entity, scope, events, eventIndex - 1,
                                           event.Tick, observedTick, liveWeights, source, sourceActive))
                return false;
            if (!sourceActive)
                source.assign(liveWeights, liveWeights + model.FlexNames.size());
            capture.StartTick = event.Tick;
        }
        else if (scope != kScopeAll)
        {
            // A first entity-specific event starts from the all-entities expression when one exists.
            auto all = g_Tf2FlexReplaceEvents.find(kScopeAll);
            size_t allIndex = 0;
            if (all != g_Tf2FlexReplaceEvents.end() &&
                Tf2FlexFindReplaceEvent(all->second, event.Tick, allIndex) &&
                Tf2FlexEvalReplaceEventAt(model, entity, kScopeAll, all->second, allIndex,
                                          event.Tick, observedTick, liveWeights, source, sourceActive) && sourceActive)
            {
                // Keep the inherited custom expression as this entity's new starting point.
            }
            else
                source.assign(liveWeights, liveWeights + model.FlexNames.size());
            // An inherited custom expression can be evaluated at the event's exact tick. If the
            // transition has no inherited source and the model appears mid-transition, begin from
            // its first observed live frame; if it appears after the transition, apply the target now.
            capture.StartTick = (sourceActive || event.Type == FlexReplaceEventType::Release ||
                                 event.Duration <= 0.0 || observedTick >= event.Tick + event.Duration)
                                    ? event.Tick : (std::max)(event.Tick, observedTick);
        }
        else
        {
            // First observation is the only safe point at which the live expression can be captured.
            source.assign(liveWeights, liveWeights + model.FlexNames.size());
            capture.StartTick = (event.Type == FlexReplaceEventType::Release || event.Duration <= 0.0 ||
                                 observedTick >= event.Tick + event.Duration)
                                    ? event.Tick : (std::max)(event.Tick, observedTick);
        }

        capture.From = std::move(source);
        capture.Ready = true;
    }

    const double raw = event.Duration > 0.0 ? (tick - capture.StartTick) / event.Duration : 1.0;
    const double u = (std::max)(0.0, (std::min)(1.0, raw));
    const float eased = static_cast<float>(event.Duration > 0.0 ? Tf2FlexEase(u) : 1.0);
    const size_t count = model.FlexNames.size();
    out.resize(count);

    if (event.Type == FlexReplaceEventType::Replace)
    {
        std::vector<float> target;
        Tf2FlexBuildReplaceTarget(model, event, target);
        for (size_t i = 0; i < count; ++i)
            out[i] = capture.From[i] + (target[i] - capture.From[i]) * eased;
        active = true; // keep writing the complete target array after the transition finishes
        return true;
    }

    // Release events blend selected descriptors back to the live game input. Unselected descriptors
    // remain under custom control. A full release stops writing after its transition has completed.
    for (size_t i = 0; i < count; ++i)
    {
        if (Tf2FlexReleaseSelects(event, model.FlexNames[i]))
            out[i] = capture.From[i] + (liveWeights[i] - capture.From[i]) * eased;
        else
            out[i] = capture.From[i];
    }

    if (event.ReleaseAll && (event.Duration <= 0.0 || tick >= capture.StartTick + event.Duration))
    {
        out.assign(liveWeights, liveWeights + count);
        active = false;
    }
    else
        active = true;
    return true;
}

// Appends an event in tick order. Inserting/replacing a past event invalidates captures from that
// tick onward across scopes, because entity-specific events may have inherited the all-entities pose.
void Tf2FlexAppendReplaceEvent(int scope, FlexReplaceEvent event)
{
    const double changedTick = event.Tick;
    std::vector<FlexReplaceEvent> &events = g_Tf2FlexReplaceEvents[scope];
    auto at = events.begin();
    while (at != events.end() && at->Tick < event.Tick - kKeyTickTolerance * 0.5)
        ++at;
    if (at != events.end() && std::fabs(at->Tick - event.Tick) <= kKeyTickTolerance * 0.5)
    {
        event.Id = at->Id;
        *at = std::move(event);
    }
    else
    {
        event.Id = g_Tf2FlexNextReplaceEventId++;
        events.insert(at, std::move(event));
    }

    std::vector<unsigned long long> invalidIds;
    for (const auto &scopeEntry : g_Tf2FlexReplaceEvents)
        for (const FlexReplaceEvent &candidate : scopeEntry.second)
            if (candidate.Tick >= changedTick - kKeyTickTolerance * 0.5)
                invalidIds.push_back(candidate.Id);
    for (const auto &modelEntry : g_Tf2FlexModels)
        if (modelEntry.second)
            for (auto &entityEntry : modelEntry.second->ReplaceCaptures)
                for (unsigned long long id : invalidIds)
                    entityEntry.second.erase(id);
}

bool Tf2FlexHasReplaceEventsForScope(int scope)
{
    auto found = g_Tf2FlexReplaceEvents.find(scope);
    return found != g_Tf2FlexReplaceEvents.end() && !found->second.empty();
}

// Engine thread: maps renderable/entity pointers to entity indices (the indices of mirv_listentities).
void Tf2FlexRefreshEntityMap()
{
    static std::vector<std::uintptr_t> pointers(4096);
    static std::vector<int> indices(4096);
    const int count = Mirv_Tf2_GetRenderableIndices(pointers.data(), indices.data(), 4096);
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    g_Tf2FlexPtrToIndex.clear();
    for (int i = 0; i < count; ++i)
        g_Tf2FlexPtrToIndex[pointers[i]] = indices[i];
}

bool Tf2EyeEvalTrack(const Tf2EyeTrack &track, double tick, Tf2EyeState &out)
{
    const auto &keys = track.Keys;
    if (keys.empty() || tick < keys.front().Tick)
        return false;
    if (tick >= keys.back().Tick)
    {
        out.Yaw = keys.back().Yaw;
        out.Pitch = keys.back().Pitch;
        out.Influence = keys.back().Influence;
        out.Release = keys.back().Release;
        return true;
    }
    size_t hi = 1;
    while (hi < keys.size() && keys[hi].Tick <= tick)
        ++hi;
    const Tf2EyeKey &a = keys[hi - 1];
    const Tf2EyeKey &b = keys[hi];
    const double span = b.Tick - a.Tick;
    const double u = span > 0.0 ? (tick - a.Tick) / span : 1.0;
    const double e = u * u * (3.0 - 2.0 * u);
    out.Yaw = a.Yaw + (b.Yaw - a.Yaw) * float(e);
    out.Pitch = a.Pitch + (b.Pitch - a.Pitch) * float(e);
    out.Influence = a.Influence + (b.Influence - a.Influence) * float(e);
    // The mode belongs to the segment's starting key. This prevents a future release key
    // from changing the interpretation of the segment leading up to it.
    out.Release = a.Release;
    return true;
}

void Tf2EyeSetKey(Tf2EyeTrack &track, double tick, float yaw, float pitch, float influence, bool release = false)
{
    for (Tf2EyeKey &key : track.Keys)
        if (std::fabs(key.Tick - tick) < kKeyTickTolerance)
        {
            key.Tick = tick;
            key.Yaw = yaw;
            key.Pitch = pitch;
            key.Influence = influence;
            key.Release = release;
            return;
        }
    Tf2EyeKey key{tick, yaw, pitch, influence, release};
    auto at = track.Keys.begin();
    while (at != track.Keys.end() && at->Tick < tick)
        ++at;
    track.Keys.insert(at, key);
}

void Tf2EyeEraseFutureKeys(Tf2EyeTrack &track, double tick)
{
    track.Keys.erase(std::remove_if(track.Keys.begin(), track.Keys.end(),
                                    [tick](const Tf2EyeKey &key) { return key.Tick > tick + kKeyTickTolerance * 0.5; }),
                     track.Keys.end());
}

bool Tf2EyeEvalEffectiveLocked(int scope, double tick, Tf2EyeState &out)
{
    if (scope != kScopeAll)
    {
        auto own = g_Tf2EyeTracks.find(scope);
        if (own != g_Tf2EyeTracks.end() && Tf2EyeEvalTrack(own->second, tick, out))
            return true;
    }
    auto all = g_Tf2EyeTracks.find(kScopeAll);
    return all != g_Tf2EyeTracks.end() && Tf2EyeEvalTrack(all->second, tick, out);
}

bool Tf2EyeGetStateForRenderable(std::uintptr_t renderable, double tick, Tf2EyeState &out, int &trackScope)
{
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    int entityIndex = kScopeAll;
    auto mapped = g_Tf2FlexPtrToIndex.find(renderable);
    if (mapped != g_Tf2FlexPtrToIndex.end())
        entityIndex = mapped->second;

    if (entityIndex != kScopeAll)
    {
        auto own = g_Tf2EyeTracks.find(entityIndex);
        if (own != g_Tf2EyeTracks.end() && Tf2EyeEvalTrack(own->second, tick, out))
        {
            trackScope = entityIndex;
            return true;
        }
        if (g_Tf2EyeAutoReleaseScopes.find(entityIndex) != g_Tf2EyeAutoReleaseScopes.end())
        {
            out = Tf2EyeState();
            out.Release = true;
            trackScope = entityIndex;
            return true;
        }
    }
    auto all = g_Tf2EyeTracks.find(kScopeAll);
    if (all != g_Tf2EyeTracks.end() && Tf2EyeEvalTrack(all->second, tick, out))
    {
        trackScope = kScopeAll;
        return true;
    }
    if (g_Tf2EyeAutoReleaseScopes.find(kScopeAll) != g_Tf2EyeAutoReleaseScopes.end())
    {
        out = Tf2EyeState();
        out.Release = true;
        trackScope = kScopeAll;
        return true;
    }
    return false;
}

bool Tf2EyeGetOrCaptureFrom(int scope, std::uintptr_t renderable, float liveYaw, float livePitch,
                            float &fromYaw, float &fromPitch)
{
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    auto found = g_Tf2EyeTracks.find(scope);
    if (found == g_Tf2EyeTracks.end())
        return false;
    auto capture = found->second.Captures.find(renderable);
    if (capture == found->second.Captures.end())
    {
        Tf2EyeCapture value;
        auto runtime = g_Tf2EyeRuntime.find(renderable);
        if (runtime != g_Tf2EyeRuntime.end() && runtime->second.Initialized && !runtime->second.HandedBack)
        {
            value.Yaw = runtime->second.Yaw;
            value.Pitch = runtime->second.Pitch;
        }
        else
        {
            value.Yaw = liveYaw;
            value.Pitch = livePitch;
        }
        capture = found->second.Captures.emplace(renderable, value).first;
    }
    fromYaw = capture->second.Yaw;
    fromPitch = capture->second.Pitch;
    return true;
}

bool Tf2EyeGetOrCaptureReleaseTarget(int scope, std::uintptr_t renderable, float liveYaw, float livePitch,
                                     float &targetYaw, float &targetPitch)
{
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    auto found = g_Tf2EyeTracks.find(scope);
    if (found == g_Tf2EyeTracks.end())
        return false;
    auto capture = found->second.ReleaseTargets.find(renderable);
    if (capture == found->second.ReleaseTargets.end())
    {
        Tf2EyeCapture value;
        value.Yaw = liveYaw;
        value.Pitch = livePitch;
        capture = found->second.ReleaseTargets.emplace(renderable, value).first;
    }
    targetYaw = capture->second.Yaw;
    targetPitch = capture->second.Pitch;
    return true;
}

// Minimal IClientRenderable prefix. These are the same first three methods used by the TF2
// renderable interface wrapper in MirvCalcs.cpp.
class Tf2EyeRenderablePrefix
{
public:
    virtual void *GetIClientUnknown() = 0;
    virtual const Tf2EyeVector *GetRenderOrigin() = 0;
    virtual const Tf2EyeVector *GetRenderAngles() = 0;
};

void Tf2EyeNormalize(Tf2EyeVector &v)
{
    const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (length > 0.0001f)
    {
        v.x /= length;
        v.y /= length;
        v.z /= length;
    }
}

void Tf2EyeAngleVectors(const Tf2EyeVector &angles, Tf2EyeVector &forward, Tf2EyeVector &right, Tf2EyeVector &up)
{
    const float toRad = 0.01745329251994329577f;
    const float sp = std::sin(angles.x * toRad), cp = std::cos(angles.x * toRad);
    const float sy = std::sin(angles.y * toRad), cy = std::cos(angles.y * toRad);
    const float sr = std::sin(angles.z * toRad), cr = std::cos(angles.z * toRad);
    forward = {cp * cy, cp * sy, -sp};
    right = {-sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp};
    up = {cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp};
}

bool Tf2EyeMakeWorldDirection(const Tf2EyeVector &entityAngles, float yaw, float pitch, Tf2EyeVector &out)
{
    Tf2EyeVector baseForward{}, baseRight{}, baseUp{};
    Tf2EyeAngleVectors(entityAngles, baseForward, baseRight, baseUp);

    const float toRad = 0.01745329251994329577f;
    const float sp = std::sin(pitch * toRad), cp = std::cos(pitch * toRad);
    const float sy = std::sin(yaw * toRad), cy = std::cos(yaw * toRad);
    // In Source coordinates positive yaw is toward the character's left; positive pitch looks down.
    float localForward = cp * cy;
    float localLeft = cp * sy;
    float localDown = -sp;

    // C_BaseFlex normally clamps gaze to the model's MaxEyeDeflection (default cos(30 deg)).
    // This hook runs after that SDK step, so preserve the default limit for custom targets too.
    const float maxForward = 0.8660254037844386f; // cos(30 degrees)
    const float lateralLength = std::sqrt(localLeft * localLeft + localDown * localDown);
    if (localForward < maxForward && lateralLength > 0.0001f)
    {
        const float maxLateral = 0.5f; // sin(30 degrees)
        const float scale = maxLateral / lateralLength;
        localForward = maxForward;
        localLeft *= scale;
        localDown *= scale;
    }

    out.x = baseForward.x * localForward - baseRight.x * localLeft + baseUp.x * localDown;
    out.y = baseForward.y * localForward - baseRight.y * localLeft + baseUp.y * localDown;
    out.z = baseForward.z * localForward - baseRight.z * localLeft + baseUp.z * localDown;
    Tf2EyeNormalize(out);
    const float lengthSqr = out.x * out.x + out.y * out.y + out.z * out.z;
    return lengthSqr > 0.5f;
}

bool Tf2EyeGetLocalAngles(const Tf2EyeVector &entityAngles, const Tf2EyeVector &worldDirection,
                          float &yaw, float &pitch)
{
    Tf2EyeVector forward{}, right{}, up{};
    Tf2EyeAngleVectors(entityAngles, forward, right, up);
    const float localForward = worldDirection.x * forward.x + worldDirection.y * forward.y + worldDirection.z * forward.z;
    const float localLeft = -(worldDirection.x * right.x + worldDirection.y * right.y + worldDirection.z * right.z);
    const float localUp = worldDirection.x * up.x + worldDirection.y * up.y + worldDirection.z * up.z;
    const float toDeg = 57.29577951308232f;
    yaw = std::atan2(localLeft, localForward) * toDeg;
    pitch = std::atan2(-localUp, std::sqrt(localForward * localForward + localLeft * localLeft)) * toDeg;
    return std::isfinite(yaw) && std::isfinite(pitch);
}

float Tf2EyeAngleNormalize(float angle)
{
    while (angle > 180.0f) angle -= 360.0f;
    while (angle < -180.0f) angle += 360.0f;
    return angle;
}

float Tf2EyeApproachAngle(float current, float target, float maxDelta)
{
    const float delta = Tf2EyeAngleNormalize(target - current);
    if (maxDelta > 0.0f && std::fabs(delta) > maxDelta)
        return Tf2EyeAngleNormalize(current + (delta > 0.0f ? maxDelta : -maxDelta));
    return Tf2EyeAngleNormalize(target);
}

bool Tf2EyeParseFloat(const char *text, float &value)
{
    if (!text || !*text)
        return false;
    char *end = nullptr;
    value = std::strtof(text, &end);
    return end && end != text && !*end && std::isfinite(value);
}

void Tf2EyeRefreshTrackFlagsLocked();

bool Tf2EyeResolveTargetSnapshot(const Tf2EyeTargetConfig &config, Tf2EyeTargetSnapshot &snapshot)
{
    snapshot = Tf2EyeTargetSnapshot();
    if (config.TargetEntity < 0 || config.TargetEntity >= 2048)
        return false;

    MirvTf2Bone_t bones[MIRV_TF2_MAX_BONES];
    int boneCount = 0;
    const bool haveBones = Mirv_Tf2_GetBones(config.TargetEntity, bones, boneCount);

    int boneIndex = config.BoneIndex;
    if (-2 == boneIndex)
    {
        // The standard TF2 player models use ValveBiped.Bip01_Head1. Fall back to the first
        // bone whose name contains "head" so custom player models can work too.
        MirvTf2BoneName_t names[MIRV_TF2_MAX_BONES];
        const int nameCount = Mirv_Tf2_GetBoneNames(config.TargetEntity, names);
        boneIndex = -1;
        for (int i = 0; i < nameCount; ++i)
        {
            if (Tf2FlexContainsInsensitive(names[i].name, "head"))
            {
                boneIndex = i;
                break;
            }
        }
    }

    Tf2EyeVector point{};
    Tf2EyeVector basisAngles{};
    bool haveBasis = false;
    if (0 <= boneIndex && haveBones && boneIndex < boneCount && bones[boneIndex].valid)
    {
        point = {bones[boneIndex].origin[0], bones[boneIndex].origin[1], bones[boneIndex].origin[2]};
        basisAngles = {bones[boneIndex].angles[0], bones[boneIndex].angles[1], bones[boneIndex].angles[2]};
        haveBasis = true;
    }
    else
    {
        float origin[3] = {}, angles[3] = {};
        if (!Mirv_Tf2_GetEntityOriginAngles(config.TargetEntity, origin, angles))
            return false;
        point = {origin[0], origin[1], origin[2]};
        basisAngles = {angles[0], angles[1], angles[2]};
        haveBasis = true;
        // When no head bone is available, approximate eye height relative to entity origin.
        if (-2 == config.BoneIndex)
            point.z += 64.0f;
    }

    if (haveBasis)
    {
        Tf2EyeVector forward{}, right{}, up{};
        Tf2EyeAngleVectors(basisAngles, forward, right, up);
        point.x += forward.x * config.OffsetForward - right.x * config.OffsetLeft + up.x * config.OffsetUp;
        point.y += forward.y * config.OffsetForward - right.y * config.OffsetLeft + up.y * config.OffsetUp;
        point.z += forward.z * config.OffsetForward - right.z * config.OffsetLeft + up.z * config.OffsetUp;
    }

    snapshot.Valid = true;
    snapshot.Position = point;
    snapshot.Angles = basisAngles;
    return true;
}

void Tf2EyeUpdateTargetSnapshots()
{
    std::vector<std::pair<int, Tf2EyeTargetConfig>> configs;
    {
        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
        for (const auto &entry : g_Tf2EyeTargetTracks)
            configs.push_back(entry);
    }

    for (const auto &entry : configs)
    {
        Tf2EyeTargetSnapshot snapshot;
        const bool valid = Tf2EyeResolveTargetSnapshot(entry.second, snapshot);
        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
        auto current = g_Tf2EyeTargetTracks.find(entry.first);
        if (current == g_Tf2EyeTargetTracks.end() || current->second.TargetEntity != entry.second.TargetEntity)
            continue; // command changed this scope while we were resolving the target

        if (valid)
        {
            g_Tf2EyeTargetSnapshots[entry.first] = snapshot;
            g_Tf2EyeAutoReleaseScopes.erase(entry.first);
        }
        else if (Tf2EyeLostMode::Release == entry.second.LostMode)
        {
            g_Tf2EyeTargetTracks.erase(current);
            g_Tf2EyeTargetSnapshots.erase(entry.first);
            g_Tf2EyeAutoReleaseScopes[entry.first] = true;
        }
        // Hold keeps the last valid snapshot. Forward keeps the config but marks its snapshot
        // invalid so the render hook can explicitly look straight ahead.
        else if (Tf2EyeLostMode::Forward == entry.second.LostMode)
        {
            Tf2EyeTargetSnapshot missing;
            missing.Valid = false;
            g_Tf2EyeTargetSnapshots[entry.first] = missing;
        }
    }

    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    Tf2EyeRefreshTrackFlagsLocked();
}

bool Tf2EyeGetTargetForRenderable(std::uintptr_t renderable, Tf2EyeTargetConfig &config,
                                  Tf2EyeTargetSnapshot &snapshot, int &scope)
{
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    int entityIndex = kScopeAll;
    auto mapped = g_Tf2FlexPtrToIndex.find(renderable);
    if (mapped != g_Tf2FlexPtrToIndex.end())
        entityIndex = mapped->second;

    if (entityIndex != kScopeAll)
    {
        if (g_Tf2EyeNoTargetScopes.find(entityIndex) != g_Tf2EyeNoTargetScopes.end())
            return false;
        auto own = g_Tf2EyeTargetTracks.find(entityIndex);
        if (own != g_Tf2EyeTargetTracks.end())
        {
            config = own->second;
            scope = entityIndex;
            auto point = g_Tf2EyeTargetSnapshots.find(scope);
            if (point != g_Tf2EyeTargetSnapshots.end()) snapshot = point->second;
            return true;
        }
    }

    auto all = g_Tf2EyeTargetTracks.find(kScopeAll);
    if (all != g_Tf2EyeTargetTracks.end())
    {
        config = all->second;
        scope = kScopeAll;
        auto point = g_Tf2EyeTargetSnapshots.find(scope);
        if (point != g_Tf2EyeTargetSnapshots.end()) snapshot = point->second;
        return true;
    }
    return false;
}

bool Tf2EyeEvalOffsetTrack(const Tf2EyeOffsetTrack &track, double tick, float &yaw, float &pitch)
{
    const std::vector<Tf2EyeKey> &keys = track.Keys;
    if (keys.empty() || tick < keys.front().Tick)
        return false;
    if (tick >= keys.back().Tick)
    {
        yaw = keys.back().Yaw;
        pitch = keys.back().Pitch;
        return true;
    }
    size_t hi = 1;
    while (hi < keys.size() && keys[hi].Tick <= tick) ++hi;
    const Tf2EyeKey &a = keys[hi - 1];
    const Tf2EyeKey &b = keys[hi];
    const double span = b.Tick - a.Tick;
    const double u = span > 0.0 ? (tick - a.Tick) / span : 1.0;
    const double e = u * u * (3.0 - 2.0 * u);
    yaw = a.Yaw + (b.Yaw - a.Yaw) * float(e);
    pitch = a.Pitch + (b.Pitch - a.Pitch) * float(e);
    return true;
}

void Tf2EyeSetOffsetKey(Tf2EyeOffsetTrack &track, double tick, float yaw, float pitch)
{
    for (Tf2EyeKey &key : track.Keys)
        if (std::fabs(key.Tick - tick) < kKeyTickTolerance)
        {
            key.Tick = tick; key.Yaw = yaw; key.Pitch = pitch; return;
        }
    Tf2EyeKey key{tick, yaw, pitch, 1.0f, false};
    auto at = track.Keys.begin();
    while (at != track.Keys.end() && at->Tick < tick) ++at;
    track.Keys.insert(at, key);
}

void Tf2EyeEraseFutureOffsetKeys(Tf2EyeOffsetTrack &track, double tick)
{
    track.Keys.erase(std::remove_if(track.Keys.begin(), track.Keys.end(),
        [tick](const Tf2EyeKey &key) { return key.Tick > tick + kKeyTickTolerance * 0.5; }), track.Keys.end());
}

void Tf2EyeGetOffsetForRenderable(std::uintptr_t renderable, double tick, float &yaw, float &pitch)
{
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    int entityIndex = kScopeAll;
    auto mapped = g_Tf2FlexPtrToIndex.find(renderable);
    if (mapped != g_Tf2FlexPtrToIndex.end()) entityIndex = mapped->second;
    bool found = false;
    if (entityIndex != kScopeAll)
    {
        auto own = g_Tf2EyeOffsetTracks.find(entityIndex);
        if (own != g_Tf2EyeOffsetTracks.end()) found = Tf2EyeEvalOffsetTrack(own->second, tick, yaw, pitch);
    }
    if (!found)
    {
        auto all = g_Tf2EyeOffsetTracks.find(kScopeAll);
        if (all != g_Tf2EyeOffsetTracks.end()) Tf2EyeEvalOffsetTrack(all->second, tick, yaw, pitch);
    }
}

void Tf2EyeSmoothRuntime(std::uintptr_t renderable, float targetYaw, float targetPitch,
                         float liveYaw, float livePitch, double tick, float smoothSeconds,
                         float maxSpeed, float &outYaw, float &outPitch)
{
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    Tf2EyeRuntime &runtime = g_Tf2EyeRuntime[renderable];
    if (!runtime.Initialized || tick < runtime.LastTick || tick - runtime.LastTick > kTicksPerSecond)
    {
        runtime.Initialized = true;
        runtime.Yaw = liveYaw;
        runtime.Pitch = livePitch;
        runtime.LastTick = tick;
        runtime.LastStableTick = -1.0;
        runtime.HandedBack = false;
        runtime.Reacquiring = false;
    }

    const double deltaTicks = tick - runtime.LastTick;
    const float dt = deltaTicks > 0.0 ? float(deltaTicks / kTicksPerSecond) : 0.0f;
    if (dt > 0.0f)
    {
        const float alpha = smoothSeconds > 0.0001f ? 1.0f - std::exp(-dt / smoothSeconds) : 1.0f;
        const float maxDelta = maxSpeed > 0.0f ? maxSpeed * dt : 0.0f;
        const float wantYaw = Tf2EyeAngleNormalize(targetYaw);
        const float smoothedYaw = runtime.Yaw + Tf2EyeAngleNormalize(wantYaw - runtime.Yaw) * alpha;
        const float smoothedPitch = runtime.Pitch + (targetPitch - runtime.Pitch) * alpha;
        runtime.Yaw = maxSpeed > 0.0f ? Tf2EyeApproachAngle(runtime.Yaw, smoothedYaw, maxDelta) : Tf2EyeAngleNormalize(smoothedYaw);
        runtime.Pitch = maxSpeed > 0.0f
            ? runtime.Pitch + (std::max)(-maxDelta, (std::min)(maxDelta, smoothedPitch - runtime.Pitch))
            : smoothedPitch;
        runtime.LastTick = tick;
    }
    outYaw = runtime.Yaw;
    outPitch = runtime.Pitch;
}

void Tf2EyeStoreRuntimeOutput(std::uintptr_t renderable, float yaw, float pitch, double tick)
{
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    Tf2EyeRuntime &runtime = g_Tf2EyeRuntime[renderable];
    runtime.Initialized = true;
    runtime.Yaw = yaw;
    runtime.Pitch = pitch;
    runtime.LastTick = tick;
    runtime.HandedBack = false;
    runtime.Reacquiring = false;
    runtime.LastStableTick = -1.0;
}

void Tf2EyeApplyDeadZone(std::uintptr_t renderable, float deadZone, float &yaw, float &pitch)
{
    if (!(deadZone > 0.0f))
        return;
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    Tf2EyeRuntime &runtime = g_Tf2EyeRuntime[renderable];
    if (!runtime.HaveDesired)
    {
        runtime.LastDesiredYaw = yaw;
        runtime.LastDesiredPitch = pitch;
        runtime.HaveDesired = true;
        return;
    }
    const float yawDelta = Tf2EyeAngleNormalize(yaw - runtime.LastDesiredYaw);
    const float pitchDelta = pitch - runtime.LastDesiredPitch;
    if (std::sqrt(yawDelta * yawDelta + pitchDelta * pitchDelta) < deadZone)
    {
        yaw = runtime.LastDesiredYaw;
        pitch = runtime.LastDesiredPitch;
    }
    else
    {
        runtime.LastDesiredYaw = yaw;
        runtime.LastDesiredPitch = pitch;
    }
}

bool Tf2EyeGetRuntimeOutput(std::uintptr_t renderable, float &yaw, float &pitch)
{
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    auto found = g_Tf2EyeRuntime.find(renderable);
    if (found == g_Tf2EyeRuntime.end() || !found->second.Initialized)
        return false;
    yaw = found->second.Yaw;
    pitch = found->second.Pitch;
    return true;
}

bool Tf2EyeReacquireLive(std::uintptr_t renderable, float liveYaw, float livePitch, double tick,
                         float &outYaw, float &outPitch)
{
    const float kReleaseSmoothSeconds = 0.10f;
    const float kReleaseMaxSpeed = 540.0f;
    const float kStableTolerance = 0.65f;
    const double kStableTicksRequired = 10.0; // 150 ms at TF2's 66.7 Hz tick interval.

    {
        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
        auto found = g_Tf2EyeRuntime.find(renderable);
        if (found != g_Tf2EyeRuntime.end() && tick < found->second.LastTick)
        {
            // A demo seek/loop moved backwards. A handoff completed at a later tick must not
            // remain latched when the user scrubs back into the release section.
            found->second.HandedBack = false;
            found->second.LastStableTick = -1.0;
            found->second.HaveDesired = false;
        }
        if (found != g_Tf2EyeRuntime.end() && found->second.HandedBack)
        {
            outYaw = found->second.Yaw;
            outPitch = found->second.Pitch;
            return false;
        }
    }

    Tf2EyeSmoothRuntime(renderable, liveYaw, livePitch, liveYaw, livePitch, tick,
                        kReleaseSmoothSeconds, kReleaseMaxSpeed, outYaw, outPitch);

    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    Tf2EyeRuntime &runtime = g_Tf2EyeRuntime[renderable];
    runtime.Reacquiring = true;
    const float yawError = std::fabs(Tf2EyeAngleNormalize(liveYaw - outYaw));
    const float pitchError = std::fabs(livePitch - outPitch);
    if (yawError <= kStableTolerance && pitchError <= kStableTolerance)
    {
        if (runtime.LastStableTick < 0.0)
            runtime.LastStableTick = tick;
        if (tick - runtime.LastStableTick >= kStableTicksRequired)
        {
            runtime.HandedBack = true;
            return false;
        }
    }
    else
    {
        runtime.LastStableTick = -1.0;
    }
    return true;
}

void Tf2EyeRefreshTrackFlagsLocked()
{
    g_Tf2EyeHasTracks = !g_Tf2EyeTracks.empty() || !g_Tf2EyeOffsetTracks.empty() ||
        !g_Tf2EyeTargetTracks.empty() || !g_Tf2EyeAutoReleaseScopes.empty();
    g_Tf2EyeHasEntityScopes = false;
    for (const auto &entry : g_Tf2EyeTracks) if (entry.first != kScopeAll) g_Tf2EyeHasEntityScopes = true;
    for (const auto &entry : g_Tf2EyeTargetTracks) if (entry.first != kScopeAll) g_Tf2EyeHasEntityScopes = true;
    for (const auto &entry : g_Tf2EyeAutoReleaseScopes) if (entry.first != kScopeAll) g_Tf2EyeHasEntityScopes = true;
    for (const auto &entry : g_Tf2EyeOffsetTracks) if (entry.first != kScopeAll) g_Tf2EyeHasEntityScopes = true;
}

#ifdef _WIN64
void Tf2EyeSetViewTargetHook(void *self, const void *studioHdr, int body, const Tf2EyeVector &target)
#else
void __fastcall Tf2EyeSetViewTargetHook(void *self, void *edx, const void *studioHdr, int body, const Tf2EyeVector &target)
#endif
{
#ifndef _WIN64
    (void)edx;
#endif
    Tf2EyeSetViewTargetFn original = g_Tf2EyeOriginalSetViewTarget;
    if (!original)
        return;

    Tf2EyeVector replacement = target;
    const std::uintptr_t renderable = g_Tf2EyeCurrentRenderable;
    const double tick = g_Tf2FlexLatestTick.load();
    Tf2EyeState state;
    int trackScope = kScopeAll;
    const bool haveState = renderable && Tf2EyeGetStateForRenderable(renderable, tick, state, trackScope);
    Tf2EyeTargetConfig targetConfig;
    Tf2EyeTargetSnapshot targetSnapshot;
    int targetScope = kScopeAll;
    const bool haveTargetConfig = renderable && Tf2EyeGetTargetForRenderable(renderable, targetConfig, targetSnapshot, targetScope);

    if (renderable && ((haveState && (state.Influence > 0.0f || state.Release)) || haveTargetConfig))
    {
        Tf2EyeRenderablePrefix *access = reinterpret_cast<Tf2EyeRenderablePrefix *>(renderable);
        const Tf2EyeVector *origin = access->GetRenderOrigin();
        const Tf2EyeVector *angles = access->GetRenderAngles();
        if (origin && angles)
        {
            Tf2EyeVector liveDirection{target.x - origin->x, target.y - origin->y, target.z - origin->z};
            Tf2EyeNormalize(liveDirection);
            float liveYaw = 0.0f, livePitch = 0.0f;
            const bool haveLiveAngles = Tf2EyeGetLocalAngles(*angles, liveDirection, liveYaw, livePitch);
            float yaw = liveYaw;
            float pitch = livePitch;
            bool applyOverride = false;

            if (haveTargetConfig)
            {
                float desiredYaw = 0.0f;
                float desiredPitch = 0.0f;
                bool haveDesired = false;
                if (targetSnapshot.Valid)
                {
                    Tf2EyeVector direction{targetSnapshot.Position.x - origin->x,
                                           targetSnapshot.Position.y - origin->y,
                                           targetSnapshot.Position.z - origin->z};
                    Tf2EyeNormalize(direction);
                    haveDesired = Tf2EyeGetLocalAngles(*angles, direction, desiredYaw, desiredPitch);
                    if (haveDesired)
                    {
                        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
                        Tf2EyeRuntime &runtime = g_Tf2EyeRuntime[renderable];
                        runtime.LastTarget = targetSnapshot.Position;
                        runtime.HaveLastTarget = true;
                    }
                }
                else if (Tf2EyeLostMode::Forward == targetConfig.LostMode)
                {
                    desiredYaw = 0.0f;
                    desiredPitch = 0.0f;
                    haveDesired = true;
                }
                else if (Tf2EyeLostMode::Hold == targetConfig.LostMode)
                {
                    Tf2EyeVector lastTarget{};
                    bool haveLast = false;
                    {
                        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
                        auto found = g_Tf2EyeRuntime.find(renderable);
                        if (found != g_Tf2EyeRuntime.end() && found->second.HaveLastTarget)
                        {
                            lastTarget = found->second.LastTarget;
                            haveLast = true;
                        }
                    }
                    if (haveLast)
                    {
                        Tf2EyeVector direction{lastTarget.x - origin->x, lastTarget.y - origin->y, lastTarget.z - origin->z};
                        Tf2EyeNormalize(direction);
                        haveDesired = Tf2EyeGetLocalAngles(*angles, direction, desiredYaw, desiredPitch);
                    }
                    else
                    {
                        desiredYaw = 0.0f;
                        desiredPitch = 0.0f;
                        haveDesired = true;
                    }
                }

                if (haveDesired)
                {
                    float offsetYaw = 0.0f, offsetPitch = 0.0f;
                    Tf2EyeGetOffsetForRenderable(renderable, tick, offsetYaw, offsetPitch);
                    desiredYaw = Tf2EyeAngleNormalize(desiredYaw + offsetYaw);
                    desiredPitch = (std::max)(-89.0f, (std::min)(89.0f, desiredPitch + offsetPitch));
                    Tf2EyeApplyDeadZone(renderable, targetConfig.DeadZone, desiredYaw, desiredPitch);
                    Tf2EyeSmoothRuntime(renderable, desiredYaw, desiredPitch, liveYaw, livePitch, tick,
                                        targetConfig.SmoothSeconds, targetConfig.MaxSpeed, yaw, pitch);
                    // Tracking may resume after a prior release or demo seek. Store the filtered
                    // result as active custom output and clear any completed-handoff latch.
                    Tf2EyeStoreRuntimeOutput(renderable, yaw, pitch, tick);
                    applyOverride = true;
                }
            }
            else if (haveState && state.Release && haveLiveAngles)
            {
                if (state.Influence > 0.0f)
                {
                    float endpointYaw = liveYaw, endpointPitch = livePitch;
                    Tf2EyeGetOrCaptureReleaseTarget(trackScope, renderable, liveYaw, livePitch,
                                                    endpointYaw, endpointPitch);
                    float fromYaw = state.Yaw, fromPitch = state.Pitch;
                    Tf2EyeGetRuntimeOutput(renderable, fromYaw, fromPitch);
                    yaw = endpointYaw + Tf2EyeAngleNormalize(fromYaw - endpointYaw) * state.Influence;
                    pitch = endpointPitch + (fromPitch - endpointPitch) * state.Influence;
                    Tf2EyeStoreRuntimeOutput(renderable, yaw, pitch, tick);
                    applyOverride = true;
                }
                else
                {
                    // First move toward the frozen live sample, then softly reacquire the
                    // current live target. This keeps target-selection changes from snapping
                    // the eyes during the handoff. Native control resumes after 150 ms of
                    // close agreement with the filtered live target. The reacquire helper also
                    // clears a completed-handoff latch when the demo is scrubbed backwards.
                    applyOverride = Tf2EyeReacquireLive(renderable, liveYaw, livePitch, tick, yaw, pitch);
                }
            }
            else if (haveState && state.Influence > 0.0f && haveLiveAngles)
            {
                yaw = state.Yaw;
                pitch = state.Pitch;
                if (state.Influence < 1.0f)
                {
                    float fromYaw = liveYaw, fromPitch = livePitch;
                    Tf2EyeGetOrCaptureFrom(trackScope, renderable, liveYaw, livePitch, fromYaw, fromPitch);
                    yaw = fromYaw + Tf2EyeAngleNormalize(state.Yaw - fromYaw) * state.Influence;
                    pitch = fromPitch + (state.Pitch - fromPitch) * state.Influence;
                }
                float offsetYaw = 0.0f, offsetPitch = 0.0f;
                Tf2EyeGetOffsetForRenderable(renderable, tick, offsetYaw, offsetPitch);
                yaw = Tf2EyeAngleNormalize(yaw + offsetYaw);
                pitch = (std::max)(-89.0f, (std::min)(89.0f, pitch + offsetPitch));
                Tf2EyeStoreRuntimeOutput(renderable, yaw, pitch, tick);
                applyOverride = true;
            }
            else if (haveState && state.Release && !haveLiveAngles)
            {
                // No usable live target yet; retain the last filtered output until one appears.
                applyOverride = Tf2EyeGetRuntimeOutput(renderable, yaw, pitch);
            }

            if (applyOverride)
            {
                Tf2EyeVector customDirection{};
                if (Tf2EyeMakeWorldDirection(*angles, yaw, pitch, customDirection))
                    replacement = {origin->x + customDirection.x * 2048.0f,
                                   origin->y + customDirection.y * 2048.0f,
                                   origin->z + customDirection.z * 2048.0f};
            }
        }
    }

#ifdef _WIN64
    original(self, studioHdr, body, replacement);
#else
    original(self, studioHdr, body, replacement);
#endif
}

#ifdef _WIN64
void Tf2EyeSetupWeightsHook(void *self, const void *boneToWorld, int count, float *weights, float *delayed)
#else
void __fastcall Tf2EyeSetupWeightsHook(void *self, void *edx, const void *boneToWorld, int count, float *weights, float *delayed)
#endif
{
#ifndef _WIN64
    (void)edx;
#endif
    void **table = *reinterpret_cast<void ***>(self);
    Tf2EyeSetupWeightsFn original = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
        auto found = g_Tf2EyeSetupWeightsOriginals.find(table);
        if (found != g_Tf2EyeSetupWeightsOriginals.end())
            original = found->second;
    }
    if (!original)
    {
        static bool warnedMissingOriginal = false;
        if (!warnedMissingOriginal)
        {
            warnedMissingOriginal = true;
            Tier0_Warning("mirv_eyes: SetupWeights hook could not find its original function; this renderable will be skipped.\n");
        }
        return;
    }

    const std::uintptr_t previous = g_Tf2EyeCurrentRenderable;
    g_Tf2EyeCurrentRenderable = reinterpret_cast<std::uintptr_t>(self);
#ifdef _WIN64
    original(self, boneToWorld, count, weights, delayed);
#else
    original(self, boneToWorld, count, weights, delayed);
#endif
    g_Tf2EyeCurrentRenderable = previous;
}

void Tf2EyeInstallRenderableHooks()
{
    if (!g_Tf2EyeOriginalSetViewTarget)
        return;
    static std::vector<std::uintptr_t> pointers(4096);
    static std::vector<int> indices(4096);
    const int count = Mirv_Tf2_GetRenderableIndices(pointers.data(), indices.data(), 4096);
    for (int i = 0; i + 1 < count; ++i)
    {
        // Mirv_Tf2_GetRenderableIndices emits (entity, renderable) pairs with the same entity index.
        if (indices[i] != indices[i + 1])
            continue;
        const std::uintptr_t renderable = pointers[i + 1];
        ++i;
        if (!renderable)
            continue;
        void **table = *reinterpret_cast<void ***>(renderable);
        if (!table || table[17] == reinterpret_cast<PVOID>(Tf2EyeSetupWeightsHook))
            continue;
        PVOID original = nullptr;
        const BOOL patched = AfxDetourPtr(reinterpret_cast<PVOID *>(&table[17]),
                                          reinterpret_cast<PVOID>(Tf2EyeSetupWeightsHook), &original);
        // AfxDetourPtr can report failure while restoring the vtable page protection after it
        // has already replaced the pointer. Keep the original whenever it was returned so the
        // hook can still forward SetupWeights correctly in that case.
        if (original)
        {
            std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
            g_Tf2EyeSetupWeightsOriginals[table] = reinterpret_cast<Tf2EyeSetupWeightsFn>(original);
        }
        else if (!patched)
        {
            static bool warnedFailedVtable = false;
            if (!warnedFailedVtable)
            {
                warnedFailedVtable = true;
                Tier0_Warning("mirv_eyes: could not hook an IClientRenderable::SetupWeights vtable.\n");
            }
        }
    }
}

bool Tf2FlexReadInt(const unsigned char *header, int length, int offset, int &value)
{
    if (offset < 0 || offset > length - int(sizeof(value)))
        return false;
    std::memcpy(&value, header + offset, sizeof(value));
    return true;
}

bool Tf2FlexReadString(const unsigned char *header, int length, int offset, std::string &value)
{
    if (offset < 0 || offset >= length)
        return false;
    const char *begin = reinterpret_cast<const char *>(header + offset);
    const void *terminator = std::memchr(begin, 0, size_t(length - offset));
    if (!terminator)
        return false;
    const size_t size = static_cast<const char *>(terminator) - begin;
    if (size == 0 || size > 127)
        return false;
    value.assign(begin, size);
    return true;
}

// Validates the studiohdr_t prefix and returns its total length and checksum.
bool Tf2FlexPeekHeader(const unsigned char *header, int &length, std::uint32_t &checksum)
{
    if (!header)
        return false;
    int id = 0, version = 0, checksumValue = 0;
    if (!Tf2FlexReadInt(header, 80, 0, id) || id != 0x54534449 ||
        !Tf2FlexReadInt(header, 80, 4, version) || version < 44 || version > 49 ||
        !Tf2FlexReadInt(header, 80, 8, checksumValue) ||
        !Tf2FlexReadInt(header, 80, 76, length) || length < 268 || length > 64 * 1024 * 1024)
        return false;
    checksum = static_cast<std::uint32_t>(checksumValue);
    return true;
}

bool Tf2FlexReadModel(const unsigned char *header, int length, FlexModelInfo &out)
{
    int numFlexDesc = 0, flexDescIndex = 0;
    // studiohdr_t: numflexdesc at byte 260, flexdescindex at byte 264 (SDK 2013 layout).
    if (!Tf2FlexReadInt(header, length, 260, numFlexDesc) ||
        !Tf2FlexReadInt(header, length, 264, flexDescIndex))
        return false;

    // MAXSTUDIOFLEXDESC is 1024. Each mstudioflexdesc_t is one relative string offset (4 bytes).
    if (numFlexDesc < 0 || numFlexDesc > 1024 ||
        (numFlexDesc && (flexDescIndex < 268 ||
                         std::int64_t(flexDescIndex) + std::int64_t(numFlexDesc) * 4 > length)))
        return false;

    out = FlexModelInfo{};
    const char *modelName = reinterpret_cast<const char *>(header + 12);
    size_t modelNameLength = 0;
    while (modelNameLength < 64 && modelName[modelNameLength]) ++modelNameLength;
    out.Name.assign(modelName, modelNameLength);
    if (out.Name.empty())
        out.Name = "<unnamed model>";

    out.FlexNames.reserve(size_t(numFlexDesc));
    for (int i = 0; i < numFlexDesc; ++i)
    {
        int nameOffset = 0;
        if (!Tf2FlexReadInt(header, length, flexDescIndex + i * 4, nameOffset))
            return false;
        std::string name;
        // pszFACS() is relative to the descriptor itself.
        const std::int64_t nameAddress = std::int64_t(flexDescIndex) + std::int64_t(i) * 4 + nameOffset;
        if (nameOffset <= 0 || nameAddress < 0 || nameAddress >= length ||
            !Tf2FlexReadString(header, length, static_cast<int>(nameAddress), name))
            return false;
        out.FlexNames.push_back(std::move(name));
    }
    return true;
}

bool Tf2FlexGetModel(const unsigned char *header, std::shared_ptr<FlexModelInfo> &out)
{
    int length = 0;
    std::uint32_t checksum = 0;
    if (!Tf2FlexPeekHeader(header, length, checksum))
    {
        if (header)
            ++g_Tf2FlexHeaderRejects;
        return false;
    }

    const FlexModelKey key(reinterpret_cast<std::uintptr_t>(header), checksum);
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    auto found = g_Tf2FlexModels.find(key);
    if (found == g_Tf2FlexModels.end())
    {
        auto info = std::make_shared<FlexModelInfo>();
        if (!Tf2FlexReadModel(header, length, *info))
        {
            ++g_Tf2FlexHeaderRejects;
            return false;
        }
        if (g_Tf2FlexModels.size() >= 256 && !g_Tf2FlexModelOrder.empty())
        {
            g_Tf2FlexModels.erase(g_Tf2FlexModelOrder.front());
            g_Tf2FlexModelOrder.pop_front();
        }
        found = g_Tf2FlexModels.emplace(key, std::move(info)).first;
        g_Tf2FlexModelOrder.push_back(key);
    }
    out = found->second;
    if (!out->FlexNames.empty())
        g_Tf2FlexLastModel = out; // "list" should never default to a prop or weapon without flexes
    return true;
}

// Caller holds g_Tf2FlexMutex. Merges the "all entities" overrides with the ones for this entity (the
// entity-specific one wins per flex), and resolves names to descriptor indices once per change.
const ResolvedEntry &Tf2FlexResolve(FlexModelInfo &model, int scope)
{
    ResolvedEntry &entry = model.Resolved[scope];
    if (entry.Epoch == g_Tf2FlexEpoch)
        return entry;
    entry.Items.clear();

    FlexStateMap merged;
    auto all = g_Tf2FlexEffective.find(kScopeAll);
    if (all != g_Tf2FlexEffective.end())
        merged = all->second;
    if (scope >= 0)
    {
        auto own = g_Tf2FlexEffective.find(scope);
        if (own != g_Tf2FlexEffective.end())
            for (const auto &flex : own->second)
                merged[flex.first] = flex.second;
    }
    for (const auto &flex : merged)
        for (size_t i = 0; i < model.FlexNames.size(); ++i)
            if (0 == _stricmp(model.FlexNames[i].c_str(), flex.first.c_str()))
            {
                ResolvedFlex resolved;
                resolved.Index = i;
                resolved.Weight = flex.second.Weight;
                resolved.Influence = flex.second.Influence;
                entry.Items.push_back(resolved);
            }
    entry.Epoch = g_Tf2FlexEpoch;
    return entry;
}

void __fastcall Tf2FlexApplyDraw(void *self,
#ifndef _WIN64
                      void *edx,
#endif
                      void *results, const Tf2DrawModelInfoPrefix &info, void *bones,
                      float *flexWeights, float *flexDelayedWeights, const void *origin, int flags)
{
    ++g_Tf2FlexTotalDraws;

    std::shared_ptr<FlexModelInfo> model;
    if (!Tf2FlexGetModel(info.StudioHdr, model) || model->FlexNames.empty())
    {
        g_Tf2FlexOriginalDrawModel(self,
#ifndef _WIN64
                                   edx,
#endif
                                   results, info, bones, flexWeights, flexDelayedWeights, origin, flags);
        return;
    }

    ResolvedFlex changes[kMaxChanges];
    size_t changeCount = 0;
    bool replaceActive = false;
    std::vector<float> replacementWeights;
    const std::uintptr_t entity = reinterpret_cast<std::uintptr_t>(info.ClientEntity);

    {
        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
        FlexDrawStats &stats = model->Stats;
        ++stats.Draws;
        stats.LastLod = info.Lod;
        if (!flexWeights)
            ++stats.NoWeights;
        if (!flexDelayedWeights)
            ++stats.NoDelayed;
        const bool noFlexesFlag = 0 != (flags & kDrawNoFlexes);
        if (noFlexesFlag)
            ++stats.NoFlexesFlag;

        auto entityIt = model->Entities.find(entity);
        if (entityIt != model->Entities.end())
            ++entityIt->second;
        else if (model->Entities.size() < kMaxEntitiesPerModel)
            model->Entities.emplace(entity, 1ull);

        if (flexWeights && !noFlexesFlag)
        {
            int entityScope = kScopeAll;
            if (g_Tf2FlexHasEntityScopes.load())
            {
                auto mapped = g_Tf2FlexPtrToIndex.find(entity);
                if (mapped != g_Tf2FlexPtrToIndex.end())
                    entityScope = mapped->second;
            }

            const double tick = g_Tf2FlexTick;
            int replaceScope = kScopeAll;
            size_t replaceIndex = 0;
            auto ownEvents = entityScope == kScopeAll ? g_Tf2FlexReplaceEvents.end() :
                             g_Tf2FlexReplaceEvents.find(entityScope);
            if (ownEvents != g_Tf2FlexReplaceEvents.end() &&
                Tf2FlexFindReplaceEvent(ownEvents->second, tick, replaceIndex))
                replaceScope = entityScope;
            else
            {
                auto allEvents = g_Tf2FlexReplaceEvents.find(kScopeAll);
                if (allEvents != g_Tf2FlexReplaceEvents.end() &&
                    Tf2FlexFindReplaceEvent(allEvents->second, tick, replaceIndex))
                {
                    replaceScope = kScopeAll;
                    ownEvents = allEvents;
                }
                else
                    ownEvents = g_Tf2FlexReplaceEvents.end();
            }

            if (ownEvents != g_Tf2FlexReplaceEvents.end())
            {
                Tf2FlexEvalReplaceEventAt(*model, entity, replaceScope, ownEvents->second, replaceIndex,
                                          tick, tick, flexWeights, replacementWeights, replaceActive);
            }

            // Named flex tracks are a second custom layer. During replace, flexWeights now contains
            // the frozen custom expression, so these tracks can add or retarget descriptors without
            // allowing the live game's expression back into the result.
            if (!g_Tf2FlexEffective.empty())
            {
                const ResolvedEntry &entry = Tf2FlexResolve(*model, entityScope);
                for (const ResolvedFlex &item : entry.Items)
                {
                    if (changeCount >= kMaxChanges)
                        break;
                    changes[changeCount++] = item;
                }
            }
        }
    }

    // A replacement writes every descriptor. Both arrays receive the same values so the engine's
    // delayed/phoneme-smoothed copy cannot reintroduce live animation behind the custom expression.
    float sampleBefore = 0.0f, sampleAfter = 0.0f;
    if (replaceActive)
    {
        for (size_t i = 0; i < replacementWeights.size(); ++i)
        {
            if (i == 0)
            {
                sampleBefore = flexWeights[i];
                sampleAfter = replacementWeights[i];
            }
            flexWeights[i] = replacementWeights[i];
            if (flexDelayedWeights)
                flexDelayedWeights[i] = replacementWeights[i];
        }
    }

    // Apply the named-track layer after the base expression. If replaceActive is true, the base is
    // already the fully-owned custom expression; otherwise it is either a release blend or live input.
    for (size_t i = 0; i < changeCount; ++i)
    {
        const ResolvedFlex &change = changes[i];
        const float before = flexWeights[change.Index];
        flexWeights[change.Index] = Tf2FlexMix(before, change.Weight, change.Influence);
        if (i == 0)
        {
            sampleBefore = before;
            sampleAfter = flexWeights[change.Index];
        }
        if (flexDelayedWeights)
            flexDelayedWeights[change.Index] = Tf2FlexMix(flexDelayedWeights[change.Index], change.Weight, change.Influence);
    }

    g_Tf2FlexOriginalDrawModel(self,
#ifndef _WIN64
                               edx,
#endif
                               results, info, bones, flexWeights, flexDelayedWeights, origin, flags);

    if (changeCount || replaceActive)
    {
        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
        FlexDrawStats &stats = model->Stats;
        ++stats.Overridden;
        stats.HaveSample = true;
        stats.SampleIndex = changeCount ? changes[0].Index : 0;
        stats.SampleBefore = sampleBefore;
        stats.SampleAfter = sampleAfter;
    }
}

} // namespace

bool Tf2FlexInstall(void *studioRender)
{
    if (!studioRender || g_Tf2FlexOriginalDrawModel)
        return false;
    void **table = *reinterpret_cast<void ***>(studioRender);
    // IAppSystem (5 virtuals) + 24 earlier IStudioRender virtuals = slot 29 is DrawModel.
    AfxDetourPtr(reinterpret_cast<PVOID *>(&table[29]),
                 reinterpret_cast<PVOID>(Tf2FlexApplyDraw),
                 reinterpret_cast<PVOID *>(&g_Tf2FlexOriginalDrawModel));

    // IVModelRender::SetViewTarget is slot 2. It receives the final world-space eye target after
    // C_BaseFlex has applied the model's eye attachment and eye-deflection rules.
    if (g_AppSystemFactory)
    {
        void *modelRender = g_AppSystemFactory("VEngineModel016", nullptr);
        if (modelRender)
        {
            void **modelTable = *reinterpret_cast<void ***>(modelRender);
            AfxDetourPtr(reinterpret_cast<PVOID *>(&modelTable[2]),
                         reinterpret_cast<PVOID>(Tf2EyeSetViewTargetHook),
                         reinterpret_cast<PVOID *>(&g_Tf2EyeOriginalSetViewTarget));
        }
    }
    if (!g_Tf2EyeOriginalSetViewTarget)
        Tier0_Warning("mirv_eyes: could not hook VEngineModel016::SetViewTarget; eye animation is unavailable.\n");
    return g_Tf2FlexOriginalDrawModel != nullptr;
}

void Tf2FlexOnPreRender(float tick)
{
    if (g_Tf2FlexHasEntityScopes.load() || g_Tf2EyeHasEntityScopes.load() || g_Tf2EyeHasTracks.load())
        Tf2FlexRefreshEntityMap();
    if (g_Tf2EyeHasTracks.load())
        Tf2EyeInstallRenderableHooks();
    // GetTick() is 0 when there is no demo tick (not playing a demo, or the demo UI is seeking).
    if (!(tick > 0.0f))
        return;
    g_Tf2FlexLatestTick.store(static_cast<double>(tick));
    if (g_Tf2EyeHasTracks.load())
        Tf2EyeUpdateTargetSnapshots();
    if (!g_Tf2FlexHasTracks.load())
        return;
    std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
    g_Tf2FlexTick = static_cast<double>(tick);
    Tf2FlexRecompute();
}

namespace
{
// "entity <index>" and blend-mode options. Returns false on a parse error.
enum class Tf2FlexBlendMode
{
    Restore, // Omitted flexes fade back to the game's weights (legacy default).
    Replace, // Capture the live expression, then own the complete descriptor array.
    Add      // Omitted flexes remain unchanged; named flexes layer onto the current expression.
};

struct Tf2FlexScopeArgs
{
    int Scope = kScopeAll;
    Tf2FlexBlendMode BlendMode = Tf2FlexBlendMode::Restore;
    bool BlendModeSpecified = false;
};

bool Tf2FlexParseEntityIndex(const char *text, int &index)
{
    char *end = nullptr;
    const long value = std::strtol(text, &end, 10);
    if (!end || end == text || *end || value < 0 || value > 1000000)
        return false;
    index = static_cast<int>(value);
    return true;
}

const char *Tf2FlexScopeText(int scope, char *buffer, size_t size)
{
    if (scope == kScopeAll)
        return "all entities";
    std::snprintf(buffer, size, "entity %d", scope);
    return buffer;
}

// Caller holds the mutex. Fades one flex out from its current state over [start, start + duration].
void Tf2FlexFadeOut(FlexTrack &track, double start, double duration)
{
    FlexState current;
    if (!Tf2FlexEvalTrack(track, start, current) || !(current.Influence > 0.0f))
        return;
    if (duration > 0.0)
    {
        Tf2FlexEraseKeys(track, start + kKeyTickTolerance * 0.5, start + duration + kKeyTickTolerance * 0.5);
        Tf2FlexSetKey(track, start, current.Weight, current.Influence);
        Tf2FlexSetKey(track, start + duration, current.Weight, 0.0f);
    }
    else
    {
        Tf2FlexSetKey(track, start, current.Weight, 0.0f);
    }
}

// Ends a track at the replacement boundary while preserving its earlier keys for demo scrubbing.
// Unlike FadeOut, this also removes future keys that could otherwise resurrect the old override later.
void Tf2FlexCancelTrackFrom(FlexTrack &track, double start, double duration)
{
    FlexState current;
    const bool haveCurrent = Tf2FlexEvalTrack(track, start, current) && current.Influence > 0.0f;
    track.Keys.erase(std::remove_if(track.Keys.begin(), track.Keys.end(),
                                    [start](const FlexKey &key) { return key.Tick > start + kKeyTickTolerance * 0.5; }),
                     track.Keys.end());
    if (haveCurrent && duration > 0.0)
    {
        Tf2FlexSetKey(track, start, current.Weight, current.Influence);
        Tf2FlexSetKey(track, start + duration, current.Weight, 0.0f);
    }
    else if (haveCurrent)
        Tf2FlexSetKey(track, start, current.Weight, 0.0f);
    else
        Tf2FlexSetKey(track, start, 0.0f, 0.0f);
}

bool Tf2FlexObservedWithName(const char *name)
{
    for (const auto &entry : g_Tf2FlexModels)
        if (entry.second)
            for (const auto &flexName : entry.second->FlexNames)
                if (0 == _stricmp(flexName.c_str(), name))
                    return true;
    return false;
}
} // namespace

CON_COMMAND(mirv_flex, "Animate TF2 facial flexes by name (restore, replace, add modes)")
{
    if (!g_Tf2FlexOriginalDrawModel)
    {
        Tier0_Warning("mirv_flex is available only with the TF2 / TF2 Classified studio-render hook.\n");
        return;
    }
    const int argc = args->ArgC();
    const char *sub = argc > 1 ? args->ArgV(1) : "";

    if (!_stricmp(sub, "list"))
    {
        std::shared_ptr<FlexModelInfo> model;
        {
            std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
            model = g_Tf2FlexLastModel;
            if (argc >= 3)
            {
                model.reset();
                const char *filter = args->ArgV(2);
                for (const auto &entry : g_Tf2FlexModels)
                    if (entry.second && !entry.second->FlexNames.empty() &&
                        Tf2FlexContainsInsensitive(entry.second->Name, filter))
                    {
                        model = entry.second;
                        break;
                    }
            }
        }
        if (!model)
        {
            Tier0_Msg("No matching studio model with flex descriptors has been observed. Keep it visible, then run mirv_flex list.\n");
            return;
        }
        Tier0_Msg("Flex descriptors for %s (%u):\n", model->Name.c_str(), unsigned(model->FlexNames.size()));
        for (size_t i = 0; i < model->FlexNames.size(); ++i)
            Tier0_Msg("  %3u  %s\n", unsigned(i), model->FlexNames[i].c_str());
        return;
    }

    if (!_stricmp(sub, "blend") || !_stricmp(sub, "release"))
    {
        const bool isBlend = !_stricmp(sub, "blend");
        double duration = 0.0;
        if (argc < 3 || !Tf2FlexParseTime(args->ArgV(2), duration))
        {
            Tier0_Warning("mirv_flex %s: expected a time first (ticks like 30, or seconds like 0.5s; 0 = instant).\n", sub);
            return;
        }
        const double start = g_Tf2FlexLatestTick.load();
        if (!(start > 0.0))
        {
            Tier0_Warning("mirv_flex %s: no demo tick yet. Play a demo first.\n", sub);
            return;
        }

        Tf2FlexScopeArgs scopeArgs;
        std::vector<std::pair<std::string, float>> targets; // blend: name + weight. release: names only (weight unused)
        for (int i = 3; i < argc;)
        {
            const char *token = args->ArgV(i);
            if (!_stricmp(token, "entity"))
            {
                if (i + 1 >= argc || !Tf2FlexParseEntityIndex(args->ArgV(i + 1), scopeArgs.Scope))
                {
                    Tier0_Warning("mirv_flex %s: 'entity' needs an entity index (see mirv_listplayers / mirv_listentities).\n", sub);
                    return;
                }
                i += 2;
            }
            else if (isBlend && (!_stricmp(token, "restore") || !_stricmp(token, "replace") || !_stricmp(token, "add")))
            {
                if (scopeArgs.BlendModeSpecified)
                {
                    Tier0_Warning("mirv_flex blend: specify only one of restore, replace, or add.\n");
                    return;
                }
                scopeArgs.BlendModeSpecified = true;
                if (!_stricmp(token, "replace"))
                    scopeArgs.BlendMode = Tf2FlexBlendMode::Replace;
                else if (!_stricmp(token, "add"))
                    scopeArgs.BlendMode = Tf2FlexBlendMode::Add;
                ++i;
            }
            else if (isBlend)
            {
                char *end = nullptr;
                const float weight = i + 1 < argc ? std::strtof(args->ArgV(i + 1), &end) : 0.0f;
                if (i + 1 >= argc || !end || end == args->ArgV(i + 1) || *end || !std::isfinite(weight))
                {
                    Tier0_Warning("mirv_flex blend: '%s' needs a weight after it.\n", token);
                    return;
                }
                targets.emplace_back(token, weight);
                i += 2;
            }
            else
            {
                targets.emplace_back(token, 0.0f);
                ++i;
            }
        }
        if (isBlend && targets.empty())
        {
            Tier0_Warning("mirv_flex blend: give at least one flex and weight, e.g. mirv_flex blend 30 AH 1\n");
            return;
        }

        size_t affected = 0;
        bool replacementEventAdded = false;
        {
            std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);

            if (isBlend && scopeArgs.BlendMode == Tf2FlexBlendMode::Replace)
            {
                FlexReplaceEvent event;
                event.Tick = start;
                event.Duration = duration;
                event.Type = FlexReplaceEventType::Replace;
                for (const auto &target : targets)
                    event.Targets[target.first] = target.second;
                Tf2FlexAppendReplaceEvent(scopeArgs.Scope, std::move(event));

                // Stop earlier named tracks at this boundary, but retain their earlier keys so
                // scrubbing to a time before the replacement still reproduces the old animation.
                if (scopeArgs.Scope == kScopeAll)
                {
                    for (auto &trackScope : g_Tf2FlexTracks)
                        for (auto &flex : trackScope.second)
                            Tf2FlexCancelTrackFrom(flex.second, start, duration);
                }
                else
                {
                    auto trackScope = g_Tf2FlexTracks.find(scopeArgs.Scope);
                    if (trackScope != g_Tf2FlexTracks.end())
                        for (auto &flex : trackScope->second)
                            Tf2FlexCancelTrackFrom(flex.second, start, duration);
                }
                g_Tf2FlexHasTracks = true;
                affected = targets.size();
            }
            else
            {
                // Leaving replace mode with the default blend behavior should hand omitted descriptors
                // back to the game. 'add' deliberately keeps the complete custom expression underneath.
                if (isBlend && scopeArgs.BlendMode == Tf2FlexBlendMode::Restore &&
                    (Tf2FlexHasReplaceEventsForScope(scopeArgs.Scope) ||
                     (scopeArgs.Scope != kScopeAll && Tf2FlexHasReplaceEventsForScope(kScopeAll))))
                {
                    FlexReplaceEvent event;
                    event.Tick = start;
                    event.Duration = duration;
                    event.Type = FlexReplaceEventType::Release;
                    event.ReleaseAll = true;
                    Tf2FlexAppendReplaceEvent(scopeArgs.Scope, std::move(event));
                    replacementEventAdded = true;
                    g_Tf2FlexHasTracks = true;
                }

                if (!isBlend &&
                    (Tf2FlexHasReplaceEventsForScope(scopeArgs.Scope) ||
                     (scopeArgs.Scope != kScopeAll && Tf2FlexHasReplaceEventsForScope(kScopeAll))))
                {
                    FlexReplaceEvent event;
                    event.Tick = start;
                    event.Duration = duration;
                    event.Type = FlexReplaceEventType::Release;
                    event.ReleaseAll = targets.empty();
                    for (const auto &target : targets)
                        event.ReleaseNames.push_back(target.first);
                    Tf2FlexAppendReplaceEvent(scopeArgs.Scope, std::move(event));
                    replacementEventAdded = true;
                    g_Tf2FlexHasTracks = true;
                }

                FlexTrackMap &tracks = g_Tf2FlexTracks[scopeArgs.Scope];
                if (isBlend)
                {
                    FlexStateMap listed;
                    for (const auto &target : targets)
                    {
                        FlexTrack &track = tracks[target.first];
                        FlexState current;
                        const bool have = Tf2FlexEvalTrack(track, start, current) && current.Influence > 0.0f;
                        const float fromWeight = have ? current.Weight : target.second;
                        const float fromInfluence = have ? current.Influence : 0.0f;
                        if (duration > 0.0)
                        {
                            Tf2FlexEraseKeys(track, start + kKeyTickTolerance * 0.5, start + duration + kKeyTickTolerance * 0.5);
                            Tf2FlexSetKey(track, start, fromWeight, fromInfluence);
                            Tf2FlexSetKey(track, start + duration, target.second, 1.0f);
                        }
                        else
                            Tf2FlexSetKey(track, start, target.second, 1.0f);
                        listed[target.first] = current;
                        ++affected;
                    }
                    if (scopeArgs.BlendMode == Tf2FlexBlendMode::Restore)
                        for (auto &flex : tracks)
                            if (!listed.count(flex.first))
                                Tf2FlexFadeOut(flex.second, start, duration);
                }
                else
                {
                    for (auto &flex : tracks)
                    {
                        bool wanted = targets.empty();
                        for (const auto &target : targets)
                            if (0 == _stricmp(target.first.c_str(), flex.first.c_str()))
                                wanted = true;
                        if (wanted)
                        {
                            Tf2FlexFadeOut(flex.second, start, duration);
                            ++affected;
                        }
                    }
                }
            }

            g_Tf2FlexHasTracks = true;
            if (scopeArgs.Scope != kScopeAll)
                g_Tf2FlexHasEntityScopes = true;
            g_Tf2FlexTick = start;
            Tf2FlexRecompute();
        }
        if (scopeArgs.Scope != kScopeAll)
            Tf2FlexRefreshEntityMap();

        char scopeBuffer[32];
        const char *scopeText = Tf2FlexScopeText(scopeArgs.Scope, scopeBuffer, sizeof(scopeBuffer));
        if (isBlend && scopeArgs.BlendMode == Tf2FlexBlendMode::Replace)
        {
            Tier0_Msg("mirv_flex: replacing the complete facial expression on %s over %.1f tick(s) from tick %.1f.\n",
                      scopeText, duration, start);
            for (const auto &target : targets)
                if (!Tf2FlexObservedWithName(target.first.c_str()))
                    Tier0_Warning("mirv_flex: no observed model has a flex named '%s'. Check names with mirv_flex list.\n", target.first.c_str());
        }
        else if (isBlend)
        {
            const char *modeText = scopeArgs.BlendMode == Tf2FlexBlendMode::Add ? "add" : "restore";
            Tier0_Msg("mirv_flex: blending %u flex(es) on %s over %.1f tick(s) from tick %.1f (%s mode).\n",
                      unsigned(affected), scopeText, duration, start, modeText);
            for (const auto &target : targets)
                if (!Tf2FlexObservedWithName(target.first.c_str()))
                    Tier0_Warning("mirv_flex: no observed model has a flex named '%s'. Check names with mirv_flex list.\n", target.first.c_str());
        }
        else if (replacementEventAdded)
        {
            Tier0_Msg("mirv_flex: releasing the replacement on %s over %.1f tick(s) from tick %.1f.\n",
                      scopeText, duration, start);
        }
        else
        {
            Tier0_Msg("mirv_flex: releasing %u flex(es) on %s over %.1f tick(s) from tick %.1f.\n",
                      unsigned(affected), scopeText, duration, start);
        }
        return;
    }

    if (!_stricmp(sub, "clear"))
    {
        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
        g_Tf2FlexTracks.clear();
        g_Tf2FlexReplaceEvents.clear();
        for (const auto &entry : g_Tf2FlexModels)
            if (entry.second)
                entry.second->ReplaceCaptures.clear();
        g_Tf2FlexHasTracks = false;
        g_Tf2FlexHasEntityScopes = false;
        Tf2FlexRecompute();
        Tier0_Msg("mirv_flex: all animation cleared.\n");
        return;
    }

    if (!_stricmp(sub, "stats"))
    {
        const char *filter = argc >= 3 ? args->ArgV(2) : "";
        Tf2FlexRefreshEntityMap(); // so entities below show the indices of mirv_listentities
        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
        size_t trackCount = 0, entityTrackCount = 0;
        for (const auto &scope : g_Tf2FlexTracks)
        {
            trackCount += scope.second.size();
            if (scope.first != kScopeAll)
                entityTrackCount += scope.second.size();
        }
        size_t replaceEventCount = 0;
        for (const auto &scope : g_Tf2FlexReplaceEvents)
            replaceEventCount += scope.second.size();
        Tier0_Msg("mirv_flex: DrawModel hook active, %llu draws seen, %llu studio headers rejected, latest demo tick %.3f, %u animated flex track(s) (%u entity-specific), %u full-expression event(s).\n",
                  (unsigned long long)g_Tf2FlexTotalDraws.load(), (unsigned long long)g_Tf2FlexHeaderRejects.load(),
                  g_Tf2FlexLatestTick.load(), unsigned(trackCount), unsigned(entityTrackCount), unsigned(replaceEventCount));
        size_t shown = 0;
        for (const auto &entry : g_Tf2FlexModels)
        {
            const FlexModelInfo &m = *entry.second;
            if (m.FlexNames.empty() || !Tf2FlexContainsInsensitive(m.Name, filter))
                continue;
            ++shown;
            const FlexDrawStats &s = m.Stats;
            Tier0_Msg("  %s: %u descriptors, %llu draws, weights array missing %llu, NO_FLEXES flag %llu, overrides written %llu, last LOD %d\n",
                      m.Name.c_str(), unsigned(m.FlexNames.size()), s.Draws, s.NoWeights,
                      s.NoFlexesFlag, s.Overridden, s.LastLod);
            for (const auto &e : m.Entities)
            {
                auto mapped = g_Tf2FlexPtrToIndex.find(e.first);
                if (mapped != g_Tf2FlexPtrToIndex.end())
                    Tier0_Msg("      entity %d (0x%llx): %llu draws\n", mapped->second, (unsigned long long)e.first, e.second);
                else
                    Tier0_Msg("      entity ? (0x%llx): %llu draws\n", (unsigned long long)e.first, e.second);
            }
            if (s.HaveSample && s.SampleIndex < m.FlexNames.size())
                Tier0_Msg("      last write: [%u] %s weight %.3f -> %.3f\n",
                          unsigned(s.SampleIndex), m.FlexNames[s.SampleIndex].c_str(), s.SampleBefore, s.SampleAfter);
        }
        if (!shown)
            Tier0_Msg("  No observed model with flex descriptors matches. Keep the model visible and run this again.\n");
        return;
    }

    Tier0_Msg(
        "Usage:\n"
        "  mirv_flex list [filter] - List flexes on the latest or matching model.\n"
        "  mirv_flex blend <time> <flex> <weight> [...] [entity <id>] [restore|replace|add] - Blend flexes.\n"
        "  mirv_flex release <time> [entity <id>] [names...] - Restore selected or all flexes to the game.\n"
        "  mirv_flex clear - Remove all scheduled overrides.\n"
        "  mirv_flex stats [filter] - Show model, draw, entity, and override information.\n"
        "Modes: restore (default), replace (own the full expression), add (merge/update named flexes).\n"
        "Replace controls every descriptor until release; omitted descriptors are zero.\n"
        "In add mode, named flexes layer over the current expression; omitted flexes stay unchanged.\n"
        "Time is ticks (30) or seconds (0.5s); 0 is instant. Entity-specific values take precedence.\n"
        "Schedule with mirv_cmd addAtTick <tick> mirv_flex ...\n");
}


CON_COMMAND(mirv_eyes, "Animate and direct TF2 eye gaze with demo-tick keyframes")
{
    if (!g_Tf2EyeOriginalSetViewTarget)
    {
        Tier0_Warning("mirv_eyes: unavailable; the TF2 VEngineModel016::SetViewTarget hook was not installed.\n");
        return;
    }

    const int argc = args->ArgC();
    const char *sub = argc > 1 ? args->ArgV(1) : "";
    if (!_stricmp(sub, "blend") || !_stricmp(sub, "release") || !_stricmp(sub, "offset"))
    {
        const bool isBlend = !_stricmp(sub, "blend");
        const bool isOffset = !_stricmp(sub, "offset");
        double duration = 0.0;
        const int minArgc = isBlend || isOffset ? 5 : 3;
        if (argc < minArgc || !Tf2FlexParseTime(args->ArgV(2), duration))
        {
            Tier0_Warning("mirv_eyes %s: expected duration first (demo ticks or seconds with an 's' suffix; 0 = instant).\n", sub);
            return;
        }
        const double start = g_Tf2FlexLatestTick.load();
        if (!(start > 0.0))
        {
            Tier0_Warning("mirv_eyes %s: no demo tick yet. Play a demo first.\n", sub);
            return;
        }

        int scope = kScopeAll;
        float yaw = 0.0f, pitch = 0.0f;
        int i = 3;
        if (isBlend || isOffset)
        {
            if (!Tf2EyeParseFloat(args->ArgV(3), yaw) || !Tf2EyeParseFloat(args->ArgV(4), pitch))
            {
                Tier0_Warning("mirv_eyes %s: expected numeric yaw and pitch in degrees.\n", sub);
                return;
            }
            if (yaw < -89.0f || yaw > 89.0f || pitch < -89.0f || pitch > 89.0f)
            {
                Tier0_Warning("mirv_eyes %s: yaw and pitch must be between -89 and 89 degrees.\n", sub);
                return;
            }
            i = 5;
        }
        for (; i < argc;)
        {
            if (!_stricmp(args->ArgV(i), "entity") && i + 1 < argc)
            {
                if (!Tf2FlexParseEntityIndex(args->ArgV(i + 1), scope) || scope >= 2048)
                {
                    Tier0_Warning("mirv_eyes %s: invalid entity index.\n", sub);
                    return;
                }
                i += 2;
            }
            else
            {
                Tier0_Warning("mirv_eyes %s: unexpected argument '%s'.\n", sub, args->ArgV(i));
                return;
            }
        }

        {
            std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
            if (isOffset)
            {
                Tf2EyeOffsetTrack &track = g_Tf2EyeOffsetTracks[scope];
                float fromYaw = 0.0f, fromPitch = 0.0f;
                Tf2EyeEvalOffsetTrack(track, start, fromYaw, fromPitch);
                Tf2EyeEraseFutureOffsetKeys(track, start);
                if (duration > 0.0)
                {
                    Tf2EyeSetOffsetKey(track, start, fromYaw, fromPitch);
                    Tf2EyeSetOffsetKey(track, start + duration, yaw, pitch);
                }
                else
                    Tf2EyeSetOffsetKey(track, start, yaw, pitch);
            }
            else
            {
                Tf2EyeTrack &track = g_Tf2EyeTracks[scope];
                Tf2EyeState current;
                bool haveCurrent = Tf2EyeEvalEffectiveLocked(scope, start, current) && current.Influence > 0.0f;
                const bool haveTarget = scope == kScopeAll
                    ? !g_Tf2EyeTargetTracks.empty()
                    : (g_Tf2EyeTargetTracks.find(scope) != g_Tf2EyeTargetTracks.end() ||
                       g_Tf2EyeTargetTracks.find(kScopeAll) != g_Tf2EyeTargetTracks.end());
                if (isBlend)
                {
                    if (scope == kScopeAll)
                    {
                        g_Tf2EyeTargetTracks.clear();
                        g_Tf2EyeTargetSnapshots.clear();
                        g_Tf2EyeNoTargetScopes.clear();
                        g_Tf2EyeAutoReleaseScopes.clear();
                    }
                    else
                    {
                        g_Tf2EyeTargetTracks.erase(scope);
                        g_Tf2EyeTargetSnapshots.erase(scope);
                        g_Tf2EyeNoTargetScopes[scope] = true;
                    }
                    g_Tf2EyeAutoReleaseScopes.erase(scope);
                    const float fromYaw = haveCurrent ? current.Yaw : yaw;
                    const float fromPitch = haveCurrent ? current.Pitch : pitch;
                    const float fromInfluence = haveCurrent ? current.Influence : 0.0f;
                    Tf2EyeEraseFutureKeys(track, start);
                    track.ReleaseTargets.clear();
                    if (duration > 0.0)
                    {
                        Tf2EyeSetKey(track, start, fromYaw, fromPitch, fromInfluence, false);
                        Tf2EyeSetKey(track, start + duration, yaw, pitch, 1.0f, false);
                    }
                    else
                        Tf2EyeSetKey(track, start, yaw, pitch, 1.0f, false);
                    if (!haveCurrent)
                        track.Captures.clear();
                }
                else
                {
                    if (!haveCurrent && !haveTarget)
                    {
                        Tier0_Warning("mirv_eyes release: no active custom gaze or entity tracking on the selected scope.\n");
                        return;
                    }
                    if (scope == kScopeAll)
                    {
                        // Preserve entity-specific release endpoints as well as the global one.
                        // A more-specific eye track wins over the global track during evaluation,
                        // so leaving one in place would otherwise bypass the safe handoff.
                        std::map<int, bool> localReleaseScopes;
                        for (const auto &entry : g_Tf2EyeTargetTracks)
                            if (entry.first != kScopeAll) localReleaseScopes[entry.first] = true;
                        for (const auto &entry : g_Tf2EyeAutoReleaseScopes)
                            if (entry.first != kScopeAll) localReleaseScopes[entry.first] = true;
                        for (const auto &entry : g_Tf2EyeTracks)
                            if (entry.first != kScopeAll)
                            {
                                Tf2EyeState localState;
                                if (Tf2EyeEvalTrack(entry.second, start, localState) && localState.Influence > 0.0f)
                                    localReleaseScopes[entry.first] = true;
                            }
                        for (const auto &localScope : localReleaseScopes)
                        {
                            Tf2EyeTrack &localTrack = g_Tf2EyeTracks[localScope.first];
                            Tf2EyeState localState;
                            const bool haveLocal = Tf2EyeEvalTrack(localTrack, start, localState) && localState.Influence > 0.0f;
                            Tf2EyeEraseFutureKeys(localTrack, start);
                            localTrack.ReleaseTargets.clear();
                            const float localYaw = haveLocal ? localState.Yaw : 0.0f;
                            const float localPitch = haveLocal ? localState.Pitch : 0.0f;
                            const float localInfluence = haveLocal ? localState.Influence : 1.0f;
                            if (duration > 0.0)
                            {
                                Tf2EyeSetKey(localTrack, start, localYaw, localPitch, localInfluence, true);
                                Tf2EyeSetKey(localTrack, start + duration, localYaw, localPitch, 0.0f, true);
                            }
                            else
                                Tf2EyeSetKey(localTrack, start, localYaw, localPitch, 0.0f, true);
                        }
                        g_Tf2EyeTargetTracks.clear();
                        g_Tf2EyeTargetSnapshots.clear();
                        g_Tf2EyeNoTargetScopes.clear();
                        g_Tf2EyeAutoReleaseScopes.clear();
                    }
                    else
                    {
                        g_Tf2EyeTargetTracks.erase(scope);
                        g_Tf2EyeTargetSnapshots.erase(scope);
                        g_Tf2EyeNoTargetScopes[scope] = true;
                        g_Tf2EyeAutoReleaseScopes.erase(scope);
                    }
                    Tf2EyeEraseFutureKeys(track, start);
                    track.ReleaseTargets.clear();
                    const float releaseYaw = haveCurrent ? current.Yaw : 0.0f;
                    const float releasePitch = haveCurrent ? current.Pitch : 0.0f;
                    const float releaseInfluence = haveCurrent ? current.Influence : 1.0f;
                    if (duration > 0.0)
                    {
                        Tf2EyeSetKey(track, start, releaseYaw, releasePitch, releaseInfluence, true);
                        Tf2EyeSetKey(track, start + duration, releaseYaw, releasePitch, 0.0f, true);
                    }
                    else
                        Tf2EyeSetKey(track, start, releaseYaw, releasePitch, 0.0f, true);
                }
            }
            Tf2EyeRefreshTrackFlagsLocked();
        }

        char scopeBuffer[32];
        if (isOffset)
            Tier0_Msg("mirv_eyes: animating local gaze offset on %s to yaw %.2f / pitch %.2f over %.1f tick(s).\n",
                      Tf2FlexScopeText(scope, scopeBuffer, sizeof(scopeBuffer)), yaw, pitch, duration);
        else
            Tier0_Msg("mirv_eyes: %s custom gaze on %s over %.1f tick(s) from tick %.1f.\n",
                      isBlend ? "blending" : "releasing", Tf2FlexScopeText(scope, scopeBuffer, sizeof(scopeBuffer)), duration, start);
        return;
    }

    if (!_stricmp(sub, "track") || !_stricmp(sub, "lookat"))
    {
        int target = -1;
        if (argc < 3 || !Tf2FlexParseEntityIndex(args->ArgV(2), target) || target >= 2048)
        {
            Tier0_Warning("mirv_eyes track: expected a target entity index (see mirv_listplayers / mirv_listentities).\n");
            return;
        }
        if (!(g_Tf2FlexLatestTick.load() > 0.0))
        {
            Tier0_Warning("mirv_eyes track: no demo tick yet. Play a demo first.\n");
            return;
        }

        int scope = kScopeAll;
        Tf2EyeTargetConfig config;
        config.TargetEntity = target;
        for (int i = 3; i < argc;)
        {
            const char *token = args->ArgV(i);
            if (!_stricmp(token, "entity") && i + 1 < argc)
            {
                if (!Tf2FlexParseEntityIndex(args->ArgV(i + 1), scope) || scope >= 2048)
                {
                    Tier0_Warning("mirv_eyes track: invalid source entity index.\n");
                    return;
                }
                i += 2;
            }
            else if (!_stricmp(token, "bone") && i + 1 < argc)
            {
                const char *bone = args->ArgV(i + 1);
                if (!_stricmp(bone, "auto") || !_stricmp(bone, "head")) config.BoneIndex = -2;
                else if (!_stricmp(bone, "origin")) config.BoneIndex = -1;
                else if (!Mirv_Tf2_ParseBoneArg(target, bone, config.BoneIndex)) return;
                i += 2;
            }
            else if (!_stricmp(token, "offset") && i + 3 < argc)
            {
                if (!Tf2EyeParseFloat(args->ArgV(i + 1), config.OffsetForward) ||
                    !Tf2EyeParseFloat(args->ArgV(i + 2), config.OffsetLeft) ||
                    !Tf2EyeParseFloat(args->ArgV(i + 3), config.OffsetUp))
                {
                    Tier0_Warning("mirv_eyes track: offset requires forward, left, and up values.\n");
                    return;
                }
                i += 4;
            }
            else if (!_stricmp(token, "smooth") && i + 1 < argc)
            {
                if (!Tf2EyeParseFloat(args->ArgV(i + 1), config.SmoothSeconds) || config.SmoothSeconds < 0.0f || config.SmoothSeconds > 5.0f)
                {
                    Tier0_Warning("mirv_eyes track: smooth must be between 0 and 5 seconds.\n");
                    return;
                }
                i += 2;
            }
            else if (!_stricmp(token, "speed") && i + 1 < argc)
            {
                if (!Tf2EyeParseFloat(args->ArgV(i + 1), config.MaxSpeed) || config.MaxSpeed < 0.0f || config.MaxSpeed > 3600.0f)
                {
                    Tier0_Warning("mirv_eyes track: speed must be between 0 and 3600 degrees per second (0 = unlimited).\n");
                    return;
                }
                i += 2;
            }
            else if (!_stricmp(token, "deadzone") && i + 1 < argc)
            {
                if (!Tf2EyeParseFloat(args->ArgV(i + 1), config.DeadZone) || config.DeadZone < 0.0f || config.DeadZone > 15.0f)
                {
                    Tier0_Warning("mirv_eyes track: deadzone must be between 0 and 15 degrees.\n");
                    return;
                }
                i += 2;
            }
            else if (!_stricmp(token, "lost") && i + 1 < argc)
            {
                const char *mode = args->ArgV(i + 1);
                if (!_stricmp(mode, "hold")) config.LostMode = Tf2EyeLostMode::Hold;
                else if (!_stricmp(mode, "forward")) config.LostMode = Tf2EyeLostMode::Forward;
                else if (!_stricmp(mode, "release")) config.LostMode = Tf2EyeLostMode::Release;
                else
                {
                    Tier0_Warning("mirv_eyes track: lost must be hold, forward, or release.\n");
                    return;
                }
                i += 2;
            }
            else
            {
                Tier0_Warning("mirv_eyes track: unexpected argument '%s'.\n", token);
                return;
            }
        }

        {
            std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
            if (scope == kScopeAll)
            {
                g_Tf2EyeNoTargetScopes.clear();
                g_Tf2EyeAutoReleaseScopes.clear();
            }
            else
            {
                g_Tf2EyeNoTargetScopes.erase(scope);
                g_Tf2EyeAutoReleaseScopes.erase(scope);
            }
            g_Tf2EyeTracks.erase(scope); // tracking owns the base direction; offsets remain additive
            g_Tf2EyeTargetTracks[scope] = config;
            g_Tf2EyeTargetSnapshots.erase(scope);
            g_Tf2EyeRuntime.clear();
            Tf2EyeRefreshTrackFlagsLocked();
        }
        char scopeBuffer[32];
        Tier0_Msg("mirv_eyes: %s now tracks entity %d on %s (bone %s, smooth %.3fs, max speed %.1f deg/s, deadzone %.2f deg, lost=%s).\n",
                  !_stricmp(sub, "lookat") ? "lookat" : "tracking",
                  target, Tf2FlexScopeText(scope, scopeBuffer, sizeof(scopeBuffer)),
                  config.BoneIndex == -2 ? "auto-head" : (config.BoneIndex == -1 ? "origin" : "selected"),
                  config.SmoothSeconds, config.MaxSpeed, config.DeadZone,
                  config.LostMode == Tf2EyeLostMode::Hold ? "hold" : (config.LostMode == Tf2EyeLostMode::Forward ? "forward" : "release"));
        return;
    }

    if (!_stricmp(sub, "clear"))
    {
        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
        g_Tf2EyeTracks.clear();
        g_Tf2EyeOffsetTracks.clear();
        g_Tf2EyeTargetTracks.clear();
        g_Tf2EyeTargetSnapshots.clear();
        g_Tf2EyeAutoReleaseScopes.clear();
        g_Tf2EyeNoTargetScopes.clear();
        g_Tf2EyeRuntime.clear();
        Tf2EyeRefreshTrackFlagsLocked();
        Tier0_Msg("mirv_eyes: all eye animation cleared; live eye targeting restored.\n");
        return;
    }

    if (!_stricmp(sub, "stats"))
    {
        std::lock_guard<std::mutex> lock(g_Tf2FlexMutex);
        size_t keyCount = 0, offsetCount = 0, entityCount = 0;
        for (const auto &entry : g_Tf2EyeTracks)
        {
            keyCount += entry.second.Keys.size();
            if (entry.first != kScopeAll) ++entityCount;
        }
        for (const auto &entry : g_Tf2EyeOffsetTracks) offsetCount += entry.second.Keys.size();
        for (const auto &entry : g_Tf2EyeTargetTracks)
            if (entry.first != kScopeAll) ++entityCount;
        for (const auto &entry : g_Tf2EyeAutoReleaseScopes)
            if (entry.first != kScopeAll) ++entityCount;
        Tier0_Msg("mirv_eyes: SetViewTarget hook %s, SetupWeights vtables hooked %u, manual tracks %u, target tracks %u, offset keys %u, manual keys %u, entity scopes %u, runtime entities %u, latest demo tick %.3f.\n",
                  g_Tf2EyeOriginalSetViewTarget ? "active" : "unavailable",
                  unsigned(g_Tf2EyeSetupWeightsOriginals.size()), unsigned(g_Tf2EyeTracks.size()),
                  unsigned(g_Tf2EyeTargetTracks.size()), unsigned(offsetCount), unsigned(keyCount),
                  unsigned(entityCount), unsigned(g_Tf2EyeRuntime.size()), g_Tf2FlexLatestTick.load());
        for (const auto &entry : g_Tf2EyeTargetTracks)
        {
            char scopeBuffer[32];
            const auto snapshot = g_Tf2EyeTargetSnapshots.find(entry.first);
            if (snapshot != g_Tf2EyeTargetSnapshots.end() && snapshot->second.Valid)
                Tier0_Msg("  %s -> target %d; point (%.1f, %.1f, %.1f); smooth %.3fs; max speed %.1f deg/s; deadzone %.2f deg; lost=%s\n",
                          Tf2FlexScopeText(entry.first, scopeBuffer, sizeof(scopeBuffer)), entry.second.TargetEntity,
                          snapshot->second.Position.x, snapshot->second.Position.y, snapshot->second.Position.z,
                          entry.second.SmoothSeconds, entry.second.MaxSpeed, entry.second.DeadZone,
                          entry.second.LostMode == Tf2EyeLostMode::Hold ? "hold" : (entry.second.LostMode == Tf2EyeLostMode::Forward ? "forward" : "release"));
            else
                Tier0_Msg("  %s -> target %d; target point unavailable; smooth %.3fs; max speed %.1f deg/s; deadzone %.2f deg; lost=%s\n",
                      Tf2FlexScopeText(entry.first, scopeBuffer, sizeof(scopeBuffer)), entry.second.TargetEntity,
                      entry.second.SmoothSeconds, entry.second.MaxSpeed, entry.second.DeadZone,
                      entry.second.LostMode == Tf2EyeLostMode::Hold ? "hold" : (entry.second.LostMode == Tf2EyeLostMode::Forward ? "forward" : "release"));
        }
        return;
    }

    Tier0_Msg(
        "Usage:\n"
        "  mirv_eyes blend <time> <yaw> <pitch> [entity <source>] - Keyframe an absolute local gaze direction.\n"
        "  mirv_eyes track <target> [entity <source>] [bone <auto|head|origin|name|index>] [offset <forward> <left> <up>] [smooth <seconds>] [speed <deg/s>] [deadzone <degrees>] [lost <hold|forward|release>]\n"
        "  mirv_eyes offset <time> <yaw> <pitch> [entity <source>] - Keyframe an additive local yaw/pitch offset.\n"
        "  mirv_eyes release <time> [entity <source>] - Smoothly reacquire the game's live gaze, then hand back after it settles.\n"
        "  mirv_eyes clear - Remove all eye tracks, offsets, and target overrides.\n"
        "  mirv_eyes stats - Show hook and animation status.\n"
        "Track defaults to the target's head bone (or an origin + 64 unit fallback), 0.12s smoothing, 360 deg/s max speed, 0.25-degree deadzone, and hold on target loss.\n"
        "Target offsets are forward / left / up in the target bone's local axes. Positive yaw looks left; positive pitch looks down.\n"
        "Gaze is clamped to the default 30-degree eye limit. Schedule commands with mirv_cmd addAtTick <tick> mirv_eyes ...\n");
}
