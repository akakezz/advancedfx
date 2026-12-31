// Hide selected local-player screen effects while an HLAE camera override is
// active. Unrelated map/underwater overlays, HUD elements and ordinary screen
// fades keep their native rendering paths.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <shared/Tf2PovFixes.h>

namespace
{
constexpr std::size_t kTf2ViewRenderSetScreenOverlaySlot = 20;
constexpr std::size_t kTf2ViewRenderGetScreenOverlaySlot = 21;
// IPanel inherits IBaseInterface's virtual destructor (slot 0).
constexpr std::size_t kTf2VguiPanelGetNameSlot = 36;
constexpr std::size_t kTf2VguiPanelPaintTraverseSlot = 41;
// IViewEffects::Fade is the fifth virtual method (slot 4).
constexpr std::size_t kTf2ViewEffectsFadeSlot = 4;

struct Tf2ScreenFadeData
{
    unsigned short Duration;
    unsigned short HoldTime;
    short Flags;
    unsigned char Red, Green, Blue, Alpha;
};
static_assert(sizeof(Tf2ScreenFadeData) == 10, "Source ScreenFade_t layout changed");

// Source's public IMaterial interface places GetName, IncrementReferenceCount
// and DecrementReferenceCount at slots 0, 12 and 13 respectively.
#ifdef _WIN64
using Tf2MaterialGetName = const char *(*)(void *);
using Tf2MaterialReference = void (*)(void *);
#else
using Tf2MaterialGetName = const char *(__thiscall *)(void *);
using Tf2MaterialReference = void(__thiscall *)(void *);
#endif

const char *Tf2PovScreenOverlayMaterialName(void *material)
{
	if (!material) return nullptr;
	auto vtable = *reinterpret_cast<void ***>(material);
	return vtable && vtable[0]
		? reinterpret_cast<Tf2MaterialGetName>(vtable[0])(material) : nullptr;
}

void Tf2PovScreenOverlayMaterialAddRef(void *material)
{
	if (!material) return;
	auto vtable = *reinterpret_cast<void ***>(material);
	if (vtable && vtable[12])
		reinterpret_cast<Tf2MaterialReference>(vtable[12])(material);
}

void Tf2PovScreenOverlayMaterialRelease(void *material)
{
	if (!material) return;
	auto vtable = *reinterpret_cast<void ***>(material);
	if (vtable && vtable[13])
		reinterpret_cast<Tf2MaterialReference>(vtable[13])(material);
}

#ifdef _WIN64
using Tf2ViewRenderSetScreenOverlay = void (*)(void *, void *);
using Tf2ViewRenderGetScreenOverlay = void *(*)(void *);
void Tf2ViewRenderSetScreenOverlayHook(void *self, void *material);
void *Tf2ViewRenderGetScreenOverlayHook(void *self);
#else
using Tf2ViewRenderSetScreenOverlay = void(__thiscall *)(void *, void *);
using Tf2ViewRenderGetScreenOverlay = void *(__thiscall *)(void *);
void __fastcall Tf2ViewRenderSetScreenOverlayHook(void *self, void *edx, void *material);
void *__fastcall Tf2ViewRenderGetScreenOverlayHook(void *self, void *edx);
#endif

Tf2ViewRenderSetScreenOverlay g_Tf2ViewRenderSetScreenOverlay = nullptr;
Tf2ViewRenderGetScreenOverlay g_Tf2ViewRenderGetScreenOverlay = nullptr;
void *g_Tf2ViewRenderInstance = nullptr;

#ifdef _WIN64
using Tf2VguiPanelGetName = const char *(*)(void *, std::uintptr_t);
using Tf2VguiPanelPaintTraverse = void (*)(void *, std::uintptr_t, bool, bool);
void Tf2VguiPanelPaintTraverseHook(void *self, std::uintptr_t panel, bool forceRepaint, bool allowForce);
using Tf2ViewEffectsFade = void (*)(void *, Tf2ScreenFadeData &);
void Tf2ViewEffectsFadeHook(void *self, Tf2ScreenFadeData &fade);
#else
using Tf2VguiPanelGetName = const char *(__thiscall *)(void *, std::uintptr_t);
using Tf2VguiPanelPaintTraverse = void(__thiscall *)(void *, std::uintptr_t, bool, bool);
void __fastcall Tf2VguiPanelPaintTraverseHook(void *self, void *edx, std::uintptr_t panel,
                                             bool forceRepaint, bool allowForce);
using Tf2ViewEffectsFade = void(__thiscall *)(void *, Tf2ScreenFadeData &);
void __fastcall Tf2ViewEffectsFadeHook(void *self, void *edx, Tf2ScreenFadeData &fade);
#endif
void *g_Tf2VguiPanelInterface = nullptr;
Tf2VguiPanelGetName g_Tf2VguiPanelGetName = nullptr;
Tf2VguiPanelPaintTraverse g_Tf2VguiPanelPaintTraverse = nullptr;
Tf2ViewEffectsFade g_Tf2ViewEffectsFade = nullptr;
bool g_Tf2ScopeHudHookInstalled = false;
bool g_Tf2TeleportFadeHookInstalled = false;
const char *g_Tf2ScopeHudStatus = "Not initialized.";
const char *g_Tf2TeleportFadeStatus = "Not initialized.";
void *g_Tf2LogicalScreenOverlayMaterial = nullptr;
bool g_Tf2ScreenOverlayInitialized = false;
bool g_Tf2ScreenOverlaySuppressed = false;
bool g_Tf2ScreenOverlayHookInstalled = false;
std::atomic_bool g_Tf2PovScreenOverlayEnabled{true};
const char *g_Tf2ScreenOverlayStatus = "Not initialized.";

bool Tf2PovPlayerEffectIsolationActive()
{
    const bool supportedGame =
        g_SourceSdkVer == SourceSdkVer_TF2 || g_SourceSdkVer == SourceSdkVer_TF2Classified;
    const bool playingDemo = g_VEngineClient && g_VEngineClient->IsPlayingDemo() &&
        !g_VEngineClient->IsDrawingLoadingImage();
    const bool hltv = g_VEngineClient && g_VEngineClient->IsHLTV();
    const bool localPlayer = g_VEngineClient && g_VEngineClient->GetLocalPlayer() > 0;
    return advancedfx::Tf2PovFixes::ShouldIsolatePovPlayerEffects(
        g_Tf2PovScreenOverlayEnabled.load(std::memory_order_relaxed),
        supportedGame, playingDemo, hltv, localPlayer,
        g_Hook_VClient_RenderView.HasCameraOverride());
}

bool Tf2PovScreenOverlayShouldSuppress(void *material)
{
    const bool playerConditionOverlay = advancedfx::Tf2PovFixes::IsPlayerConditionOverlayMaterial(
        Tf2PovScreenOverlayMaterialName(material));
    return Tf2PovPlayerEffectIsolationActive() && playerConditionOverlay;
}

void Tf2PovScreenOverlayStoreMaterial(void *material)
{
	if (material == g_Tf2LogicalScreenOverlayMaterial)
		return;
	if (material)
		Tf2PovScreenOverlayMaterialAddRef(material);
	void *previous = g_Tf2LogicalScreenOverlayMaterial;
	g_Tf2LogicalScreenOverlayMaterial = material;
	if (previous)
		Tf2PovScreenOverlayMaterialRelease(previous);
}

void Tf2PovScreenOverlayCapture(void *self)
{
	if (!self || (self == g_Tf2ViewRenderInstance && g_Tf2ScreenOverlayInitialized))
		return;
	if (g_Tf2LogicalScreenOverlayMaterial)
		Tf2PovScreenOverlayMaterialRelease(g_Tf2LogicalScreenOverlayMaterial);
	g_Tf2LogicalScreenOverlayMaterial = nullptr;
	g_Tf2ViewRenderInstance = self;
	g_Tf2ScreenOverlayInitialized = false;
	g_Tf2ScreenOverlaySuppressed = false;

	void *current = g_Tf2ViewRenderGetScreenOverlay
		? g_Tf2ViewRenderGetScreenOverlay(self) : nullptr;
	Tf2PovScreenOverlayStoreMaterial(current);
	g_Tf2ScreenOverlayInitialized = true;
}

#ifdef _WIN64
void Tf2ViewRenderSetScreenOverlayHook(void *self, void *material)
#else
void __fastcall Tf2ViewRenderSetScreenOverlayHook(void *self, void *edx, void *material)
#endif
{
	if (!g_Tf2ViewRenderSetScreenOverlay)
		return;
	Tf2PovScreenOverlayCapture(self);
	Tf2PovScreenOverlayStoreMaterial(material);
	const bool suppress = Tf2PovScreenOverlayShouldSuppress(material);
	g_Tf2ScreenOverlaySuppressed = suppress;
	g_Tf2ViewRenderSetScreenOverlay(self, suppress ? nullptr : material);
}

#ifdef _WIN64
void *Tf2ViewRenderGetScreenOverlayHook(void *self)
#else
void *__fastcall Tf2ViewRenderGetScreenOverlayHook(void *self, void *edx)
#endif
{
	if (!g_Tf2ViewRenderGetScreenOverlay)
		return nullptr;
	Tf2PovScreenOverlayCapture(self);
	if (self == g_Tf2ViewRenderInstance && g_Tf2ScreenOverlayInitialized)
		return g_Tf2LogicalScreenOverlayMaterial;
	return g_Tf2ViewRenderGetScreenOverlay(self);
}

bool Tf2PovScreenOverlayIsExecutableInModule(void *address, HMODULE module)
{
    if (!address || !module)
        return false;
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(address, &info, sizeof(info)) || info.AllocationBase != module ||
        info.State != MEM_COMMIT)
        return false;
    const DWORD protection = info.Protect & 0xff;
    return protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ ||
        protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
}

void Tf2PovScopeHudInstall()
{
    if (g_Tf2ScopeHudHookInstalled)
        return;
    HMODULE vguiModule = GetModuleHandleA("vgui2.dll");
    if (!vguiModule)
    {
        g_Tf2ScopeHudStatus = "Unavailable: vgui2.dll is not loaded.";
        return;
    }
    using CreateInterfaceFn = void *(*)(const char *, int *);
    auto factory = reinterpret_cast<CreateInterfaceFn>(GetProcAddress(vguiModule, "CreateInterface"));
    if (!factory)
    {
        g_Tf2ScopeHudStatus = "Unavailable: vgui2.dll CreateInterface was not found.";
        return;
    }
    int returnCode = 0;
    g_Tf2VguiPanelInterface = factory("VGUI_Panel009", &returnCode);
    if (!g_Tf2VguiPanelInterface)
    {
        g_Tf2ScopeHudStatus = "Unavailable: VGUI_Panel009 was not found.";
        return;
    }

    auto vtable = *reinterpret_cast<void ***>(g_Tf2VguiPanelInterface);
    auto getName = vtable ? vtable[kTf2VguiPanelGetNameSlot] : nullptr;
    auto paintTraverse = vtable ? vtable[kTf2VguiPanelPaintTraverseSlot] : nullptr;
    if (!Tf2PovScreenOverlayIsExecutableInModule(getName, vguiModule) ||
        !Tf2PovScreenOverlayIsExecutableInModule(paintTraverse, vguiModule))
    {
        g_Tf2VguiPanelInterface = nullptr;
        g_Tf2ScopeHudStatus = "Unavailable: VGUI panel methods failed module validation.";
        return;
    }

    g_Tf2VguiPanelGetName = reinterpret_cast<Tf2VguiPanelGetName>(getName);
    g_Tf2VguiPanelPaintTraverse = reinterpret_cast<Tf2VguiPanelPaintTraverse>(paintTraverse);
    LONG error = DetourTransactionBegin();
    if (error == NO_ERROR)
    {
        error = DetourUpdateThread(GetCurrentThread());
        if (error == NO_ERROR)
            error = DetourAttach(reinterpret_cast<PVOID *>(&g_Tf2VguiPanelPaintTraverse),
                                 reinterpret_cast<PVOID>(Tf2VguiPanelPaintTraverseHook));
        if (error == NO_ERROR)
            error = DetourTransactionCommit();
        else
            DetourTransactionAbort();
    }
    if (error != NO_ERROR)
    {
        g_Tf2VguiPanelInterface = nullptr;
        g_Tf2VguiPanelGetName = nullptr;
        g_Tf2VguiPanelPaintTraverse = nullptr;
        g_Tf2ScopeHudStatus = "Unavailable: VGUI PaintTraverse hook failed.";
        Tier0_Warning("POV Sniper scope suppression unavailable (VGUI Detours error %ld).\n",
                      static_cast<long>(error));
        return;
    }
    g_Tf2ScopeHudHookInstalled = true;
    g_Tf2ScopeHudStatus = "Installed; HudScope and HudScopeCharge are skipped during POV camera isolation.";
}

#ifdef _WIN64
void Tf2VguiPanelPaintTraverseHook(void *self, std::uintptr_t panel, bool forceRepaint, bool allowForce)
#else
void __fastcall Tf2VguiPanelPaintTraverseHook(void *self, void *edx, std::uintptr_t panel,
                                             bool forceRepaint, bool allowForce)
#endif
{
    if (!g_Tf2VguiPanelPaintTraverse)
        return;
    if (g_Tf2VguiPanelGetName)
    {
        const char *name = g_Tf2VguiPanelGetName(self, panel);
        if (advancedfx::Tf2PovFixes::IsSniperScopeHudPanelName(name) &&
            Tf2PovPlayerEffectIsolationActive())
            return;
    }
    g_Tf2VguiPanelPaintTraverse(self, panel, forceRepaint, allowForce);
}

#ifdef _WIN64
void Tf2ViewEffectsFadeHook(void *self, Tf2ScreenFadeData &fade)
#else
void __fastcall Tf2ViewEffectsFadeHook(void *self, void *edx, Tf2ScreenFadeData &fade)
#endif
{
    if (!g_Tf2ViewEffectsFade)
        return;
    if (Tf2PovPlayerEffectIsolationActive() &&
        advancedfx::Tf2PovFixes::IsTf2TeleporterScreenFade(
            fade.Duration, fade.HoldTime, fade.Flags,
            fade.Red, fade.Green, fade.Blue, fade.Alpha))
        return;
    g_Tf2ViewEffectsFade(self, fade);
}

void Tf2PovTeleportFadeInstall(HMODULE clientModule)
{
    if (g_Tf2TeleportFadeHookInstalled)
        return;
    size_t vtableAddress = Afx::BinUtils::FindClassVtable(
        clientModule, ".?AVCViewEffects@@", 0, 0);
    if (!vtableAddress)
    {
        g_Tf2TeleportFadeStatus = "Unavailable: CViewEffects RTTI vtable was not found.";
        return;
    }
    auto vtable = reinterpret_cast<void **>(vtableAddress);
    auto fadeMethod = vtable[kTf2ViewEffectsFadeSlot];
    if (!Tf2PovScreenOverlayIsExecutableInModule(fadeMethod, clientModule))
    {
        g_Tf2TeleportFadeStatus = "Unavailable: IViewEffects::Fade failed module validation.";
        return;
    }

    g_Tf2ViewEffectsFade = reinterpret_cast<Tf2ViewEffectsFade>(fadeMethod);
    LONG error = DetourTransactionBegin();
    if (error == NO_ERROR)
    {
        error = DetourUpdateThread(GetCurrentThread());
        if (error == NO_ERROR)
            error = DetourAttach(reinterpret_cast<PVOID *>(&g_Tf2ViewEffectsFade),
                                 reinterpret_cast<PVOID>(Tf2ViewEffectsFadeHook));
        if (error == NO_ERROR)
            error = DetourTransactionCommit();
        else
            DetourTransactionAbort();
    }
    if (error != NO_ERROR)
    {
        g_Tf2ViewEffectsFade = nullptr;
        g_Tf2TeleportFadeStatus = "Unavailable: screen-fade hook failed.";
        Tier0_Warning("POV teleport-flash suppression unavailable (screen-fade Detours error %ld).\n",
                      static_cast<long>(error));
        return;
    }
    g_Tf2TeleportFadeHookInstalled = true;
    g_Tf2TeleportFadeStatus = "Installed; exact TF2 teleporter and Eureka teleport-home fades are skipped during POV camera isolation.";
}

void Tf2PovScreenOverlayInstall()
{
    if (g_SourceSdkVer != SourceSdkVer_TF2 && g_SourceSdkVer != SourceSdkVer_TF2Classified)
        return;

    HMODULE clientModule = GetModuleHandleA("client.dll");
    if (!clientModule)
    {
        g_Tf2ScreenOverlayStatus = "Unavailable: client.dll is not loaded.";
        g_Tf2ScopeHudStatus = "Not attempted: client.dll is not loaded.";
        g_Tf2TeleportFadeStatus = "Not attempted: client.dll is not loaded.";
        return;
    }

    if (!g_Tf2ScreenOverlayHookInstalled)
    {
        // TF2's CTFViewRender inherits the IViewRender overlay methods from CViewRender.
        size_t vtableAddress = Afx::BinUtils::FindClassVtable(
            clientModule, ".?AVCTFViewRender@@", 0, 0);
        if (!vtableAddress)
            vtableAddress = Afx::BinUtils::FindClassVtable(
                clientModule, ".?AVCViewRender@@", 0, 0);
        if (!vtableAddress)
            g_Tf2ScreenOverlayStatus = "Unavailable: CViewRender RTTI vtable was not found.";
        else
        {
            auto vtable = reinterpret_cast<void **>(vtableAddress);
            auto setMethod = vtable[kTf2ViewRenderSetScreenOverlaySlot];
            auto getMethod = vtable[kTf2ViewRenderGetScreenOverlaySlot];
            if (!Tf2PovScreenOverlayIsExecutableInModule(setMethod, clientModule) ||
                !Tf2PovScreenOverlayIsExecutableInModule(getMethod, clientModule))
                g_Tf2ScreenOverlayStatus = "Unavailable: screen-overlay methods failed module validation.";
            else
            {
                g_Tf2ViewRenderSetScreenOverlay = reinterpret_cast<Tf2ViewRenderSetScreenOverlay>(setMethod);
                g_Tf2ViewRenderGetScreenOverlay = reinterpret_cast<Tf2ViewRenderGetScreenOverlay>(getMethod);
                LONG error = DetourTransactionBegin();
                if (error == NO_ERROR)
                {
                    error = DetourUpdateThread(GetCurrentThread());
                    if (error == NO_ERROR)
                        error = DetourAttach(reinterpret_cast<PVOID *>(&g_Tf2ViewRenderSetScreenOverlay),
                                             reinterpret_cast<PVOID>(Tf2ViewRenderSetScreenOverlayHook));
                    if (error == NO_ERROR)
                        error = DetourAttach(reinterpret_cast<PVOID *>(&g_Tf2ViewRenderGetScreenOverlay),
                                             reinterpret_cast<PVOID>(Tf2ViewRenderGetScreenOverlayHook));
                    if (error == NO_ERROR)
                        error = DetourTransactionCommit();
                    else
                        DetourTransactionAbort();
                }
                if (error != NO_ERROR)
                {
                    g_Tf2ViewRenderSetScreenOverlay = nullptr;
                    g_Tf2ViewRenderGetScreenOverlay = nullptr;
                    g_Tf2ScreenOverlayStatus = "Unavailable: screen-overlay method hooks failed.";
                    Tier0_Warning("POV screen-overlay suppression unavailable (Detours error %ld).\n",
                                  static_cast<long>(error));
                }
                else
                {
                    g_Tf2ScreenOverlayHookInstalled = true;
                    g_Tf2ScreenOverlayStatus =
                        "Installed; recognized local-player condition materials are hidden during POV camera isolation.";
                }
            }
        }
    }

    Tf2PovScopeHudInstall();
    if (!g_Tf2TeleportFadeHookInstalled)
        Tf2PovTeleportFadeInstall(clientModule);
}
void Tf2PovScreenOverlayUpdate()
{
	if (!g_Tf2ScreenOverlayHookInstalled || !g_Tf2ViewRenderInstance ||
		!g_Tf2ScreenOverlayInitialized)
		return;

	const bool suppress = Tf2PovScreenOverlayShouldSuppress(g_Tf2LogicalScreenOverlayMaterial);
	if (suppress == g_Tf2ScreenOverlaySuppressed)
		return;

	// FRAME_START runs before CViewRender draws the next view. Keep the native
	// material slot empty only for the independent camera, while the getter
	// continues exposing the logical player-condition material to game code.
	g_Tf2ViewRenderSetScreenOverlay(g_Tf2ViewRenderInstance,
		suppress ? nullptr : g_Tf2LogicalScreenOverlayMaterial);
	g_Tf2ScreenOverlaySuppressed = suppress;
}

void Tf2PovScreenOverlaySetEnabled(bool enabled)
{
	g_Tf2PovScreenOverlayEnabled.store(enabled, std::memory_order_release);
	Tf2PovScreenOverlayUpdate();
}

bool Tf2PovScreenOverlayEnabled()
{
	return g_Tf2PovScreenOverlayEnabled.load(std::memory_order_relaxed);
}

bool Tf2PovScreenOverlayAvailable()
{
    return g_Tf2ScreenOverlayHookInstalled && g_Tf2ScopeHudHookInstalled &&
           g_Tf2TeleportFadeHookInstalled;
}

const char *Tf2PovScreenOverlayStatus()
{
    static char status[768];
    std::snprintf(status, sizeof(status),
                  "Screen-material hook: %s; Sniper scope HUD hook: %s; teleport-flash hook: %s",
                  g_Tf2ScreenOverlayStatus, g_Tf2ScopeHudStatus, g_Tf2TeleportFadeStatus);
    return status;
}
} // namespace
