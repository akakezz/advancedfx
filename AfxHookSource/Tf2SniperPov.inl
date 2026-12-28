// HLAE-owned Sniper POV visibility fix for TF2 and TF2C demos.
//
// Source's renderable ShouldDraw decision is the common boundary shared by
// TF2 builds that call CTFPlayerShared::InCond and TF2C builds that inline
// the same zoom-bit test. Resolve the condition field from the live receive
// tables and hook the public IClientRenderable virtual; no code signatures,
// RVAs, executable hashes, or build-specific patches are required.
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <set>
#include <utility>
#include <shared/Tf2SniperPov.h>

namespace
{
constexpr unsigned kTf2SniperPlayerRole = 1u;
constexpr unsigned kTf2SniperWearableRole = 2u;
constexpr std::size_t kTf2SniperMaxHookedVtables = 64;

#ifdef _WIN64
using Tf2SniperShouldDrawFn = bool (*)(void *);
using Tf2SniperGetInterfaceFn = void *(*)(void *);
using Tf2SniperGetClientClassFn = Tf2FixClientClass *(*)(void *);
#else
using Tf2SniperShouldDrawFn = bool (__thiscall *)(void *);
using Tf2SniperGetInterfaceFn = void *(__thiscall *)(void *);
using Tf2SniperGetClientClassFn = Tf2FixClientClass *(__thiscall *)(void *);
#endif

struct Tf2SniperHookEntry
{
    // nullptr = unused; address 1 = reserved while an entry is being installed.
    std::atomic<void **> Vtable{nullptr};
    std::atomic<Tf2SniperShouldDrawFn> Original{nullptr};
    std::atomic<unsigned> Roles{0};
};

std::array<Tf2SniperHookEntry, kTf2SniperMaxHookedVtables> g_Tf2SniperHooks;
std::atomic<bool> g_Tf2SniperHookCapacityWarning{false};
std::atomic<bool> g_Tf2SniperPovEnabled{true};
std::atomic<bool> g_Tf2SniperPovRefresh{false};
std::set<std::pair<std::uintptr_t, unsigned>> g_Tf2SniperDirtiedRenderables;
bool g_Tf2SniperWasDemoPlayback = false;

void Tf2SniperMarkRenderableDirty(SOURCESDK::TF2::IClientTools *clientTools, void *renderable);

void Tf2SniperMarkRenderableDirtyOnce(
    SOURCESDK::TF2::IClientTools *clientTools, void *entity, void *renderable)
{
    if (!clientTools || !entity || !renderable)
        return;

    const unsigned handle = Mirv_Tf2_EntityHandle(entity);
    if (g_Tf2SniperDirtiedRenderables.emplace(reinterpret_cast<std::uintptr_t>(renderable), handle).second)
        Tf2SniperMarkRenderableDirty(clientTools, renderable);
}

void *Tf2SniperUnknownFromRenderable(void *renderable)
{
    if (!renderable)
        return nullptr;
    auto table = *reinterpret_cast<void ***>(renderable);
    if (!table || !table[0])
        return nullptr;
    auto getUnknown = reinterpret_cast<Tf2SniperGetInterfaceFn>(table[0]);
    return getUnknown(renderable);
}

void *Tf2SniperBaseEntityFromRenderable(void *renderable)
{
    auto unknown = Tf2SniperUnknownFromRenderable(renderable);
    if (!unknown)
        return nullptr;

    // IClientUnknown inherits IHandleEntity (destructor, SetRefEHandle,
    // GetRefEHandle), then exposes GetCollideable, GetClientNetworkable,
    // GetClientRenderable, GetIClientEntity, and GetBaseEntity.
    auto table = *reinterpret_cast<void ***>(unknown);
    if (!table || !table[7])
        return nullptr;
    auto getBaseEntity = reinterpret_cast<Tf2SniperGetInterfaceFn>(table[7]);
    return getBaseEntity(unknown);
}

#ifdef _WIN64
using Tf2SniperMarkDirtyFn = void (*)(void *, void *);
#else
using Tf2SniperMarkDirtyFn = void (__thiscall *)(void *, void *);
#endif

void Tf2SniperMarkRenderableDirty(SOURCESDK::TF2::IClientTools *clientTools, void *renderable)
{
    if (!clientTools || !renderable)
        return;

    // IClientTools inherits IBaseInterface (destructor at slot 0).
    // MarkClientRenderableDirty is the 17th declared method, therefore slot 17.
    auto table = *reinterpret_cast<void ***>(clientTools);
    if (table && table[17])
        reinterpret_cast<Tf2SniperMarkDirtyFn>(table[17])(clientTools, renderable);
}

Tf2FixClientClass *Tf2SniperClientClass(void *entity)
{
    if (!entity)
        return nullptr;
    auto unknownTable = *reinterpret_cast<void ***>(entity);
    if (!unknownTable || !unknownTable[4])
        return nullptr;

    auto getNetworkable = reinterpret_cast<Tf2SniperGetInterfaceFn>(unknownTable[4]);
    void *networkable = getNetworkable(entity);
    if (!networkable)
        return nullptr;

    auto networkTable = *reinterpret_cast<void ***>(networkable);
    if (!networkTable || !networkTable[2])
        return nullptr;
    auto getClientClass = reinterpret_cast<Tf2SniperGetClientClassFn>(networkTable[2]);
    return getClientClass(networkable);
}

bool Tf2SniperFindPlayerConditionOffsetRecursive(
    const Tf2FixRecvTable *table,
    int baseOffset,
    std::array<const Tf2FixRecvTable *, 64> &path,
    int depth,
    int &foundOffset,
    bool &ambiguous)
{
    if (!table || depth >= static_cast<int>(path.size()) ||
        table->Count < 0 || table->Count > 4096 ||
        (table->Count && !table->Props))
        return false;

    for (int i = 0; i < depth; ++i)
        if (path[static_cast<std::size_t>(i)] == table)
            return true; // A receive-table cycle is not a second property.

    path[static_cast<std::size_t>(depth)] = table;
    for (int i = 0; i < table->Count; ++i)
    {
        const auto &prop = table->Props[i];
        if (prop.Offset < 0 || prop.Offset > 65532 - baseOffset)
            continue;

        const int offset = baseOffset + prop.Offset;
        if (prop.Type == 0 && prop.Name && 0 == std::strcmp(prop.Name, "m_nPlayerCond"))
        {
            if (foundOffset >= 0 && foundOffset != offset)
                ambiguous = true;
            else
                foundOffset = offset;
        }
        else if (prop.Type == 6 && prop.Table)
        {
            if (!Tf2SniperFindPlayerConditionOffsetRecursive(
                    prop.Table, offset, path, depth + 1, foundOffset, ambiguous))
                return false;
        }
        if (ambiguous)
            return false;
    }
    return true;
}

bool Tf2SniperPlayerConditionField(void *localPlayer, std::uint32_t *&field)
{
    field = nullptr;
    auto *clientClass = Tf2SniperClientClass(localPlayer);
    if (!clientClass || !clientClass->Name || !clientClass->Table ||
        0 != std::strncmp(clientClass->Name, "CTFPlayer", 9))
        return false;

    int offset = -1;
    bool ambiguous = false;
    std::array<const Tf2FixRecvTable *, 64> path{};
    if (!Tf2SniperFindPlayerConditionOffsetRecursive(
            clientClass->Table, 0, path, 0, offset, ambiguous) ||
        ambiguous || offset < 0 ||
        (offset % static_cast<int>(alignof(std::uint32_t))) != 0 ||
        offset > 65532)
        return false;

    field = reinterpret_cast<std::uint32_t *>(
        static_cast<unsigned char *>(localPlayer) + offset);
    return true;
}

class Tf2SniperZoomConditionScope
{
public:
    explicit Tf2SniperZoomConditionScope(std::uint32_t *field)
        : m_Field(field)
    {
        if (!m_Field)
            return;
        std::memcpy(&m_Original, m_Field, sizeof(m_Original));
        if (!(m_Original & advancedfx::Tf2SniperPov::ZoomCondition))
            return;

        const std::uint32_t cleared = advancedfx::Tf2SniperPov::ClearZoomCondition(m_Original);
        std::memcpy(m_Field, &cleared, sizeof(cleared));
        m_Active = true;
    }

    ~Tf2SniperZoomConditionScope()
    {
        if (!m_Active)
            return;

        // Restore only the zoom bit. Preserve unrelated condition changes
        // made while the original ShouldDraw implementation was executing.
        std::uint32_t current = 0;
        std::memcpy(&current, m_Field, sizeof(current));
        current = advancedfx::Tf2SniperPov::RestoreZoomCondition(current, m_Original);
        std::memcpy(m_Field, &current, sizeof(current));
    }

    Tf2SniperZoomConditionScope(const Tf2SniperZoomConditionScope &) = delete;
    Tf2SniperZoomConditionScope &operator=(const Tf2SniperZoomConditionScope &) = delete;

private:
    std::uint32_t *m_Field = nullptr;
    std::uint32_t m_Original = 0;
    bool m_Active = false;
};

Tf2SniperHookEntry *Tf2SniperFindHook(void **vtable)
{
    if (!vtable)
        return nullptr;
    for (auto &entry : g_Tf2SniperHooks)
        if (entry.Vtable.load(std::memory_order_acquire) == vtable)
            return &entry;
    return nullptr;
}

#ifdef _WIN64
bool Tf2SniperShouldDrawHook(void *self)
#else
bool __fastcall Tf2SniperShouldDrawHook(void *self, void *edx)
#endif
{
#ifndef _WIN64
    (void)edx;
#endif
    void **vtable = self ? *reinterpret_cast<void ***>(self) : nullptr;
    Tf2SniperHookEntry *entry = Tf2SniperFindHook(vtable);
    const auto original = entry ? entry->Original.load(std::memory_order_acquire) : nullptr;

    // The entry is published before the vtable is redirected. If an
    // unexpected external change makes the original unavailable, fail closed
    // rather than bypass the engine's native visibility rules.
    if (!original)
        return false;

    if (g_Tf2SniperPovEnabled.load(std::memory_order_acquire) && PovSpectatePlayback())
    {
        const unsigned roles = entry->Roles.load(std::memory_order_relaxed);
        auto *tools = CClientToolsTf2::Instance();
        auto *clientTools = tools ? tools->GetClientTools() : nullptr;
        void *localPlayer = clientTools ? clientTools->GetLocalPlayer() : nullptr;
        void *entity = Tf2SniperBaseEntityFromRenderable(self);

        bool applies = false;
        if (localPlayer && entity)
        {
            if ((roles & kTf2SniperPlayerRole) && entity == localPlayer)
                applies = true;
            if (!applies && (roles & kTf2SniperWearableRole) &&
                clientTools->GetOwnerEntity(entity) == localPlayer)
                applies = true;
        }

        if (applies)
        {
            std::uint32_t *conditionField = nullptr;
            if (Tf2SniperPlayerConditionField(localPlayer, conditionField))
            {
                Tf2SniperZoomConditionScope zoomScope(conditionField);
                return original(self);
            }
        }
    }

    return original(self);
}

bool Tf2SniperInstallRenderableHook(void *entity, void *renderable, unsigned role,
                                    SOURCESDK::TF2::IClientTools *clientTools)
{
    if (!entity || !renderable || !clientTools)
        return false;

    auto vtable = *reinterpret_cast<void ***>(renderable);
    if (!vtable || !vtable[3])
        return false;

    if (auto existing = Tf2SniperFindHook(vtable))
    {
        // The vtable hook applies to every instance of this runtime class.
        // Dirty each new instance separately so its visibility is reevaluated.
        existing->Roles.fetch_or(role, std::memory_order_relaxed);
        Tf2SniperMarkRenderableDirtyOnce(clientTools, entity, renderable);
        return true;
    }

    auto hookAddress = reinterpret_cast<void *>(Tf2SniperShouldDrawHook);
    if (vtable[3] == hookAddress)
        return false; // Already redirected by another owner; do not chain blindly.

    Tf2SniperHookEntry *reserved = nullptr;
    for (auto &entry : g_Tf2SniperHooks)
    {
        void **expected = nullptr;
        if (entry.Vtable.compare_exchange_strong(
                expected, reinterpret_cast<void **>(static_cast<std::uintptr_t>(1)),
                std::memory_order_acq_rel, std::memory_order_relaxed))
        {
            reserved = &entry;
            break;
        }
    }
    if (!reserved)
    {
        if (!g_Tf2SniperHookCapacityWarning.exchange(true))
            Tier0_Warning("DEMO-003: Sniper POV visibility hook table is full; additional wearable classes will be left unchanged.\n");
        return false;
    }

    reserved->Original.store(reinterpret_cast<Tf2SniperShouldDrawFn>(vtable[3]),
                             std::memory_order_relaxed);
    reserved->Roles.store(role, std::memory_order_relaxed);
    reserved->Vtable.store(vtable, std::memory_order_release);

    // Redirect only IClientRenderable::ShouldDraw (slot 3). If protection
    // restoration reports failure after the pointer was changed, retain the
    // live entry because the hook is already installed and must still chain.
    const BOOL changed = AfxDetourPtr(
        reinterpret_cast<PVOID *>(&vtable[3]), hookAddress, nullptr);
    if (!changed && vtable[3] != hookAddress)
    {
        reserved->Vtable.store(nullptr, std::memory_order_release);
        reserved->Original.store(nullptr, std::memory_order_relaxed);
        reserved->Roles.store(0, std::memory_order_relaxed);
        return false;
    }

    Tf2SniperMarkRenderableDirtyOnce(clientTools, entity, renderable);
    return true;
}
} // namespace

bool Tf2SniperPov_GetEnabled()
{
    return g_Tf2SniperPovEnabled.load(std::memory_order_acquire);
}

bool Tf2SniperPov_SetEnabled(bool enabled)
{
    const bool previous = g_Tf2SniperPovEnabled.exchange(enabled, std::memory_order_acq_rel);
    if (previous != enabled)
        g_Tf2SniperPovRefresh.store(true, std::memory_order_release);
    return true;
}

// Called from FRAME_RENDER_START. The engine-provided renderable and receive
// table interfaces are inspected at runtime, so ordinary client updates that
// move code or change unrelated layouts do not invalidate this fix.
void Tf2SniperPov_InstallEntityHooks()
{
    if (!PovSpectatePlayback())
    {
        if (g_Tf2SniperWasDemoPlayback)
        {
            g_Tf2SniperDirtiedRenderables.clear();
            g_Tf2SniperWasDemoPlayback = false;
        }
        return;
    }
    g_Tf2SniperWasDemoPlayback = true;
    if (g_Tf2SniperPovRefresh.exchange(false, std::memory_order_acq_rel))
        g_Tf2SniperDirtiedRenderables.clear();

    auto *tools = CClientToolsTf2::Instance();
    auto *clientTools = tools ? tools->GetClientTools() : nullptr;
    if (!clientTools)
        return;

    void *localPlayer = clientTools->GetLocalPlayer();
    if (!localPlayer)
        return;

    std::size_t scanned = 0;
    for (auto entity = clientTools->FirstEntity(); entity && scanned++ < 4096;
         entity = clientTools->NextEntity(entity))
    {
        unsigned role = 0;
        if (entity == localPlayer && clientTools->IsPlayer(entity))
            role = kTf2SniperPlayerRole;
        else if (clientTools->GetOwnerEntity(entity) == localPlayer)
        {
            // CTFWearable and any CTFWearable-derived network classes share
            // the same ShouldDraw rule. Ownership is checked again in the hook.
            auto *clientClass = Tf2SniperClientClass(entity);
            if (clientClass && clientClass->Name &&
                0 == std::strncmp(clientClass->Name, "CTFWearable", 11))
                role = kTf2SniperWearableRole;
        }

        if (!role)
            continue;

        auto unknownTable = *reinterpret_cast<void ***>(entity);
        if (!unknownTable || !unknownTable[5])
            continue;
        auto getRenderable =
            reinterpret_cast<Tf2SniperGetInterfaceFn>(unknownTable[5]);
        void *renderable = getRenderable(entity);
        Tf2SniperInstallRenderableHook(entity, renderable, role, clientTools);
    }
}

// Reset instance dirtiness when Source tears down the entity list for a level.
void Tf2SniperPov_ResetEntityDiscovery()
{
    g_Tf2SniperDirtiedRenderables.clear();
}
