#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace advancedfx
{
namespace DemoTimeline
{
enum class Category
{
	StatusEffects,
	Round,
	Objective,
	Player,
	Building,
	Combat,
	Deaths,
	Support,
	Movement,
	Special,
	Other
};
constexpr std::size_t CategoryCount = 11;
// Assign each native or reconstructed event type to exactly one primary category.
Category EventCategory(const std::string &eventName);
struct EventTypeInfo
{
	std::string Name;
	Category Kind = Category::Player;
	std::uint32_t Count = 0; // Occurrences retained in the cache.
	std::uint32_t SeenCount = 0; // Decoded occurrences before indexing-profile filters.
	std::uint32_t DescriptorDemoCount = 0; // Per-demo 0/1; aggregated by Library::EventCatalog.
};
struct IndexOptions
{
	bool Categories[CategoryCount] = {true, true, true, true, true, true, true, true, true, true, true};
	bool IncludeRoutineDamage = false;
	bool IncludeRoutineHealing = false;
	bool IncludeFrequentEvents = false;
	// When false, retain the original native-game-event-only indexing path.
	bool EnableNetworkReconstruction = true;
	// Full property-coverage auditing is expensive because it examines every changed entity property.
	// Keep it opt-in; ordinary indexing should focus on useful reconstruction.
	bool CollectPropertyCoverageDiagnostics = false;
	std::uint64_t Fingerprint() const;
};
enum class FieldLayer : std::uint8_t { Context, Derived };
struct EnrichedField
{
	std::string Name, Value;
	FieldLayer Layer = FieldLayer::Context;
};
struct Event
{
	int Tick = 0;
	Category Kind = Category::Player;
	bool RecorderDeath = false;
	std::string Name, Summary;
	// Fields contains values decoded directly from the demo descriptor.
	// EnrichedFields tags context and interpretation values separately without
	// paying for two additional map objects on every event.
	std::map<std::string, std::string> Fields;
	std::vector<EnrichedField> EnrichedFields;
};
// Compact, persisted event metadata. Strings are interned once per demo; rows
// and fields refer to them by 32-bit IDs. The full event payload remains separate.
struct SearchFieldRef
{
    std::uint32_t NameId = 0;
    std::uint32_t ValueId = 0;
    std::uint8_t Layer = 0xff; // 0xff = native field; otherwise FieldLayer.
};
struct SearchEventRow
{
    std::uint32_t EventIndex = 0;
    int Tick = 0;
    Category Kind = Category::Player;
    bool RecorderDeath = false;
    std::uint32_t NameId = 0;
    std::uint32_t SummaryId = 0;
    std::uint32_t FirstField = 0;
    std::uint32_t FieldCount = 0;
};
struct SearchEventView
{
    int Tick = 0;
    Category Kind = Category::Player;
    bool RecorderDeath = false;
    std::string_view Name;
    std::string_view Summary;
    const std::vector<std::string> *Strings = nullptr;
    const std::vector<SearchFieldRef> *Fields = nullptr;
    std::uint32_t FirstField = 0;
    std::uint32_t FieldCount = 0;
};
SearchEventView MakeSearchEventView(const SearchEventRow &row,
    const std::vector<std::string> &strings, const std::vector<SearchFieldRef> &fields);
Event MaterializeSearchEvent(const SearchEventView &event);

// Receives native game events while the network-state parser is already
// traversing the demo. The sink preserves the existing native event
// interpretation without requiring a second pass over the recording.
class NativeEventSink
{
public:
    virtual ~NativeEventSink() = default;
    virtual void AddEventDescriptor(const std::string &name) = 0;
    virtual const Event *AddGameEvent(int tick, const std::string &name,
        std::vector<std::pair<std::string, std::string>> &&fields) = 0;
    virtual void ResetUserInfo() = 0;
    virtual void UpdateUserInfo(int entityIndex, int userId, const std::string &name) = 0;
    virtual void RemoveUserInfo(int entityIndex) = 0;
    virtual void SetTickInterval(double interval) = 0;
    virtual void FinishNativeEvents() = 0;
};
// Reusable case-insensitive matcher over the joined event text. The prefix table
// is built once per query; Matches streams fields without per-event allocation.
class TextMatcher
{
public:
    explicit TextMatcher(const std::string &lowerNeedle);
    bool Matches(const Event &event) const;
    bool Matches(const SearchEventView &event) const;

private:
    std::string m_Needle;
    std::vector<std::size_t> m_Prefix;
};
// Return true for unresolved placeholders used in player-name fields.
bool IsPlaceholderActorName(const std::string &value);
// Restrict player-name matching to fields that actually identify players.
bool IsPlayerNameField(const std::string &field);
// Reject placeholders and event-description strings that are not player names.
bool IsPlayerNameValue(const std::string &value);
// Return a canonical user-facing summary for movement and compact condition
// events, independent of stale or intentionally omitted cached summary strings.
std::string DisplaySummary(const Event &event);
std::string DisplaySummary(const SearchEventView &event);
// Look up a field across native, contextual and interpreted data, in that order.
const std::string *GetField(const Event &event, const std::string &name);
const std::string *GetContextField(const Event &event, const std::string &name);
const std::string *GetDerivedField(const Event &event, const std::string &name);
const std::string *GetField(const SearchEventView &event, const std::string &name);
const std::string *GetContextField(const SearchEventView &event, const std::string &name);
const std::string *GetDerivedField(const SearchEventView &event, const std::string &name);
struct Index;
struct PlayerStateSnapshot
{
    int UserId = 0;
    int Tick = 0;
    std::uint8_t Class = 255;    // TF2 class id; 255 means not observed.
    std::uint8_t Team = 255;     // TF2 team id; 255 means not observed.
    std::uint8_t Alive = 255;    // 0/1; 255 means not observed.
    std::uint8_t Airborne = 255; // 0/1; 255 means not observed.
};
// Find the latest player-state transition at or before a tick using the
// (UserId, Tick)-sorted snapshot array.
const PlayerStateSnapshot *FindPlayerStateAt(const std::vector<PlayerStateSnapshot> &states,
                                             int userId, int tick);
// Match optional class/team filters using event context first, then the latest
// network player-state snapshot at the event tick when context is missing.
bool MatchesRoleStateFilters(const Event &event, const Index &index, const char *role,
                             const std::string &classFilter, const std::string &teamFilter);
bool MatchesRoleStateFilters(const SearchEventView &event, const Index &index, const char *role,
                             const std::string &classFilter, const std::string &teamFilter);
// A special-kill match is valid only for a player_death record.
bool MatchesSpecialKill(const Event &event, const std::string &specialKill);
bool MatchesSpecialKill(const SearchEventView &event, const std::string &specialKill);
// Match a user-facing condition name (e.g. Jarate or Gas Passer) without
// requiring knowledge of derived_player_condition_changed.
bool MatchesCondition(const Event &event, const std::string &condition);
bool MatchesCondition(const SearchEventView &event, const std::string &condition);
// Match a normalized player-death cause or critical classification.
bool MatchesDeathType(const Event &event, const std::string &deathType);
bool MatchesDeathType(const SearchEventView &event, const std::string &deathType);
bool MatchesDeathCritical(const Event &event, const std::string &criticalType);
bool MatchesDeathCritical(const SearchEventView &event, const std::string &criticalType);
bool MatchesMedigunType(const Event &event, const std::string &medigunType);
bool MatchesMedigunType(const SearchEventView &event, const std::string &medigunType);
bool MatchesMoment(const Event &event, const std::string &moment);
bool MatchesMoment(const SearchEventView &event, const std::string &moment);
struct EntityPropertyStat
{
    std::string Name;
    std::uint32_t ChangeCount = 0;
};
struct Index
{
	std::filesystem::path File;
	std::string Map, Recorder, Error;
	int TotalTicks = 0;
	double Interval = 1.0 / 66;
	std::uint64_t OptionsFingerprint = 0;
	// Results from the second, network-entity pass. The live entity state is
	// transient; only these bounded diagnostics and compact player-state transitions
	// are persisted.
	bool EntityStateParsed = false;
	std::uint32_t EntityServerClassCount = 0;
	std::uint32_t EntityChangeCount = 0;
	std::uint32_t EntityPlayerCount = 0;
	std::uint32_t EntityTempEntityCount = 0;
	std::uint32_t EntitySoundCount = 0;
	std::uint32_t EntityDerivedEventCount = 0;
	std::uint32_t EntityDerivedEventMerged = 0;
	std::uint32_t EntityDerivedEventDropped = 0;
	std::uint32_t EntitySubdecodeErrors = 0;
	std::uint32_t EntityUnmappedPropertyChanges = 0;
	std::uint64_t ReadProcessingMilliseconds = 0;
	std::uint64_t NativeParseMilliseconds = 0;
	std::uint64_t EntityParseMilliseconds = 0;
	std::uint64_t EntityFinalizeMilliseconds = 0;
	std::vector<EntityPropertyStat> EntityUnmappedProperties;
	std::string EntityStateError;
	// Compact per-player state transitions. Full entity properties are not cached.
	std::vector<PlayerStateSnapshot> PlayerStates;
	std::vector<Event> Events;
	std::vector<EventTypeInfo> EventTypes;
	std::vector<std::string> PlayerNames, WeaponValues, ConditionValues;
};
void EnrichEvents(std::vector<Event> &events);
// Decode transient networked entity state, derive gameplay transitions, and retain
// only compact player-state snapshots, bounded event records and coverage diagnostics.
// Full entity/property histories are not cached.
bool EnrichEntityState(const std::filesystem::path &file, Index &index,
                       const std::atomic_bool &cancel, std::atomic<float> &progress,
                       bool collectPropertyCoverageDiagnostics,
                       NativeEventSink *nativeEventSink = nullptr);
inline constexpr const char *NetworkReconstructionDisabledMessage =
    "Network reconstruction disabled by indexing profile.";
// Attach network-derived victim state to native events after the entity pass.
void EnrichNetworkEventContext(Index &index);
// Merge corroborating network-derived observations into their native event record
// instead of retaining two results for the same gameplay occurrence.
void ReconcileNetworkDerivedEvents(Index &index);
// Compare Source map identities, preserving workshop .ugc suffixes.
bool SameMap(const std::string &left, const std::string &right);
// Read-only, engine-independent indexing. Safe to run on a worker thread.
// Failure leaves Error populated; partial results must not be presented as complete.
Index Read(const std::filesystem::path &file, const std::atomic_bool &cancel, std::atomic<float> &progress,
	       const IndexOptions &options = IndexOptions());
} // namespace DemoTimeline
} // namespace advancedfx
