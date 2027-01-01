// Isolate the independent POV camera from screen overlays. Suppression is
// applied at the material, screen-fade and affected HUD-panel rendering stages.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <shared/Tf2PovFixes.h>

namespace
{
constexpr std::size_t kTf2ViewRenderSetScreenOverlaySlot = 20;
constexpr std::size_t kTf2ViewRenderGetScreenOverlaySlot = 21;
// IPanel inherits IBaseInterface's virtual destructor (slot 0).
constexpr std::size_t kTf2VguiPanelGetSizeSlot = 5;
constexpr std::size_t kTf2VguiPanelGetAbsPosSlot = 10;
constexpr std::size_t kTf2VguiPanelGetChildCountSlot = 17;
// IPanel::GetName follows Solve; IBaseInterface's virtual destructor is slot 0.
constexpr std::size_t kTf2VguiPanelGetNameSlot = 36;
constexpr std::size_t kTf2VguiPanelPaintTraverseSlot = 41;
// IViewEffects::GetFadeParams is the third virtual method (slot 2).
constexpr std::size_t kTf2ViewEffectsGetFadeParamsSlot = 2;

// Source's public IMaterial interface places GetName, IncrementReferenceCount
// and DecrementReferenceCount at slots 0, 12 and 13 respectively.
#ifdef _WIN64
using Tf2MaterialReference = void (*)(void *);
#else
using Tf2MaterialReference = void(__thiscall *)(void *);
#endif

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
using Tf2VguiPanelGetSize = void (*)(void *, std::uintptr_t, int *, int *);
using Tf2VguiPanelGetAbsPos = void (*)(void *, std::uintptr_t, int *, int *);
using Tf2VguiPanelGetChildCount = int (*)(void *, std::uintptr_t);
using Tf2VguiPanelGetName = const char *(*)(void *, std::uintptr_t);
using Tf2VguiPanelPaintTraverse = void (*)(void *, std::uintptr_t, bool, bool);
void Tf2VguiPanelPaintTraverseHook(void *self, std::uintptr_t panel, bool forceRepaint, bool allowForce);
using Tf2ViewEffectsGetFadeParams = void (*)(void *, unsigned char *, unsigned char *, unsigned char *,
                                              unsigned char *, bool *);
void Tf2ViewEffectsGetFadeParamsHook(void *self, unsigned char *red, unsigned char *green,
                                     unsigned char *blue, unsigned char *alpha, bool *blend);
#else
using Tf2VguiPanelGetSize = void(__thiscall *)(void *, std::uintptr_t, int *, int *);
using Tf2VguiPanelGetAbsPos = void(__thiscall *)(void *, std::uintptr_t, int *, int *);
using Tf2VguiPanelGetChildCount = int(__thiscall *)(void *, std::uintptr_t);
using Tf2VguiPanelGetName = const char *(__thiscall *)(void *, std::uintptr_t);
using Tf2VguiPanelPaintTraverse = void(__thiscall *)(void *, std::uintptr_t, bool, bool);
void __fastcall Tf2VguiPanelPaintTraverseHook(void *self, void *edx, std::uintptr_t panel,
                                             bool forceRepaint, bool allowForce);
using Tf2ViewEffectsGetFadeParams = void(__thiscall *)(void *, unsigned char *, unsigned char *,
                                                         unsigned char *, unsigned char *, bool *);
void __fastcall Tf2ViewEffectsGetFadeParamsHook(void *self, void *edx, unsigned char *red,
                                                unsigned char *green, unsigned char *blue,
                                                unsigned char *alpha, bool *blend);
#endif
void *g_Tf2VguiPanelInterface = nullptr;
Tf2VguiPanelGetSize g_Tf2VguiPanelGetSize = nullptr;
Tf2VguiPanelGetAbsPos g_Tf2VguiPanelGetAbsPos = nullptr;
Tf2VguiPanelGetChildCount g_Tf2VguiPanelGetChildCount = nullptr;
Tf2VguiPanelGetName g_Tf2VguiPanelGetName = nullptr;
Tf2VguiPanelPaintTraverse g_Tf2VguiPanelPaintTraverse = nullptr;
Tf2ViewEffectsGetFadeParams g_Tf2ViewEffectsGetFadeParams = nullptr;
bool g_Tf2HudOverlayHookInstalled = false;
bool g_Tf2ScreenFadeHookInstalled = false;
const char *g_Tf2HudOverlayStatus = "Not initialized.";
const char *g_Tf2ScreenFadeStatus = "Not initialized.";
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
    return material && Tf2PovPlayerEffectIsolationActive();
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

void Tf2PovHudOverlayInstall()
{
    if (g_Tf2HudOverlayHookInstalled)
        return;
    HMODULE vguiModule = GetModuleHandleA("vgui2.dll");
    if (!vguiModule)
    {
        g_Tf2HudOverlayStatus = "Unavailable: vgui2.dll is not loaded.";
        return;
    }
    using CreateInterfaceFn = void *(*)(const char *, int *);
    auto factory = reinterpret_cast<CreateInterfaceFn>(GetProcAddress(vguiModule, "CreateInterface"));
    if (!factory)
    {
        g_Tf2HudOverlayStatus = "Unavailable: vgui2.dll CreateInterface was not found.";
        return;
    }
    int returnCode = 0;
    g_Tf2VguiPanelInterface = factory("VGUI_Panel009", &returnCode);
    if (!g_Tf2VguiPanelInterface)
    {
        g_Tf2HudOverlayStatus = "Unavailable: VGUI_Panel009 was not found.";
        return;
    }

    auto vtable = *reinterpret_cast<void ***>(g_Tf2VguiPanelInterface);
    auto getSize = vtable ? vtable[kTf2VguiPanelGetSizeSlot] : nullptr;
    auto getAbsPos = vtable ? vtable[kTf2VguiPanelGetAbsPosSlot] : nullptr;
    auto getChildCount = vtable ? vtable[kTf2VguiPanelGetChildCountSlot] : nullptr;
    auto getName = vtable ? vtable[kTf2VguiPanelGetNameSlot] : nullptr;
    auto paintTraverse = vtable ? vtable[kTf2VguiPanelPaintTraverseSlot] : nullptr;
    if (!Tf2PovScreenOverlayIsExecutableInModule(getSize, vguiModule) ||
        !Tf2PovScreenOverlayIsExecutableInModule(getAbsPos, vguiModule) ||
        !Tf2PovScreenOverlayIsExecutableInModule(getChildCount, vguiModule) ||
        !Tf2PovScreenOverlayIsExecutableInModule(getName, vguiModule) ||
        !Tf2PovScreenOverlayIsExecutableInModule(paintTraverse, vguiModule))
    {
        g_Tf2VguiPanelInterface = nullptr;
        g_Tf2HudOverlayStatus = "Unavailable: VGUI panel methods failed module validation.";
        return;
    }

    g_Tf2VguiPanelGetSize = reinterpret_cast<Tf2VguiPanelGetSize>(getSize);
    g_Tf2VguiPanelGetAbsPos = reinterpret_cast<Tf2VguiPanelGetAbsPos>(getAbsPos);
    g_Tf2VguiPanelGetChildCount = reinterpret_cast<Tf2VguiPanelGetChildCount>(getChildCount);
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
        g_Tf2VguiPanelGetSize = nullptr;
        g_Tf2VguiPanelGetAbsPos = nullptr;
        g_Tf2VguiPanelGetChildCount = nullptr;
        g_Tf2VguiPanelGetName = nullptr;
        g_Tf2VguiPanelPaintTraverse = nullptr;
        g_Tf2HudOverlayStatus = "Unavailable: VGUI PaintTraverse hook failed.";
        Tier0_Warning("POV full-screen HUD overlay suppression unavailable (VGUI Detours error %ld).\n",
                      static_cast<long>(error));
        return;
    }
    g_Tf2HudOverlayHookInstalled = true;
    g_Tf2HudOverlayStatus = "Installed; full-screen leaf panels and HudScopeCharge are skipped during POV camera isolation.";
}

bool Tf2PovShouldSuppressHudPanel(bool isolationActive, void *self, std::uintptr_t panel)
{
    if (!isolationActive || !g_Tf2VguiPanelGetSize || !g_Tf2VguiPanelGetAbsPos ||
        !g_Tf2VguiPanelGetChildCount || !g_Tf2VguiPanelGetName)
        return false;

    const char *panelName = g_Tf2VguiPanelGetName(self, panel);
    int x = 0, y = 0, width = 0, height = 0;
    g_Tf2VguiPanelGetAbsPos(self, panel, &x, &y);
    g_Tf2VguiPanelGetSize(self, panel, &width, &height);
    const int childCount = g_Tf2VguiPanelGetChildCount(self, panel);
    return advancedfx::Tf2PovFixes::ShouldSuppressHudPanel(
        isolationActive, panelName, x, y, width, height,
        g_Hook_VClient_RenderView.LastWidth,
        g_Hook_VClient_RenderView.LastHeight, childCount);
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
    if (Tf2PovShouldSuppressHudPanel(Tf2PovPlayerEffectIsolationActive(), self, panel))
        return;
    g_Tf2VguiPanelPaintTraverse(self, panel, forceRepaint, allowForce);
}

#ifdef _WIN64
void Tf2ViewEffectsGetFadeParamsHook(void *self, unsigned char *red, unsigned char *green,
                                     unsigned char *blue, unsigned char *alpha, bool *blend)
#else
void __fastcall Tf2ViewEffectsGetFadeParamsHook(void *self, void *edx, unsigned char *red,
                                                unsigned char *green, unsigned char *blue,
                                                unsigned char *alpha, bool *blend)
#endif
{
    if (!g_Tf2ViewEffectsGetFadeParams)
        return;
    g_Tf2ViewEffectsGetFadeParams(self, red, green, blue, alpha, blend);
    if (!Tf2PovPlayerEffectIsolationActive())
        return;

    // Mask the final composed screen fade, irrespective of which game effect
    // requested it. The fade remains in the engine's list and resumes normally
    // after camera isolation ends.
    if (red) *red = 0;
    if (green) *green = 0;
    if (blue) *blue = 0;
    if (alpha) *alpha = 0;
    if (blend) *blend = false;
}

void Tf2PovScreenFadeInstall(HMODULE clientModule)
{
    if (g_Tf2ScreenFadeHookInstalled)
        return;
    size_t vtableAddress = Afx::BinUtils::FindClassVtable(
        clientModule, ".?AVCViewEffects@@", 0, 0);
    if (!vtableAddress)
    {
        g_Tf2ScreenFadeStatus = "Unavailable: CViewEffects RTTI vtable was not found.";
        return;
    }
    auto vtable = reinterpret_cast<void **>(vtableAddress);
    auto getFadeParams = vtable[kTf2ViewEffectsGetFadeParamsSlot];
    if (!Tf2PovScreenOverlayIsExecutableInModule(getFadeParams, clientModule))
    {
        g_Tf2ScreenFadeStatus = "Unavailable: IViewEffects::GetFadeParams failed module validation.";
        return;
    }

    g_Tf2ViewEffectsGetFadeParams = reinterpret_cast<Tf2ViewEffectsGetFadeParams>(getFadeParams);
    LONG error = DetourTransactionBegin();
    if (error == NO_ERROR)
    {
        error = DetourUpdateThread(GetCurrentThread());
        if (error == NO_ERROR)
            error = DetourAttach(reinterpret_cast<PVOID *>(&g_Tf2ViewEffectsGetFadeParams),
                                 reinterpret_cast<PVOID>(Tf2ViewEffectsGetFadeParamsHook));
        if (error == NO_ERROR)
            error = DetourTransactionCommit();
        else
            DetourTransactionAbort();
    }
    if (error != NO_ERROR)
    {
        g_Tf2ViewEffectsGetFadeParams = nullptr;
        g_Tf2ScreenFadeStatus = "Unavailable: screen-fade output hook failed.";
        Tier0_Warning("POV screen-fade isolation unavailable (Detours error %ld).\n",
                      static_cast<long>(error));
        return;
    }
    g_Tf2ScreenFadeHookInstalled = true;
    g_Tf2ScreenFadeStatus = "Installed; all composed screen fades are hidden during POV camera isolation.";
}

void Tf2PovScreenOverlayInstall()
{
    if (g_SourceSdkVer != SourceSdkVer_TF2 && g_SourceSdkVer != SourceSdkVer_TF2Classified)
        return;

    HMODULE clientModule = GetModuleHandleA("client.dll");
    if (!clientModule)
    {
        g_Tf2ScreenOverlayStatus = "Unavailable: client.dll is not loaded.";
        g_Tf2HudOverlayStatus = "Not attempted: client.dll is not loaded.";
        g_Tf2ScreenFadeStatus = "Not attempted: client.dll is not loaded.";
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
                        "Installed; all materials assigned to the screen-overlay slot are hidden during POV camera isolation.";
                }
            }
        }
    }

    Tf2PovHudOverlayInstall();
    if (!g_Tf2ScreenFadeHookInstalled)
        Tf2PovScreenFadeInstall(clientModule);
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
    return g_Tf2ScreenOverlayHookInstalled && g_Tf2HudOverlayHookInstalled &&
           g_Tf2ScreenFadeHookInstalled;
}

const char *Tf2PovScreenOverlayStatus()
{
    static char status[768];
    std::snprintf(status, sizeof(status),
                  "Screen-overlay material hook: %s; HUD panel hook: %s; screen-fade output hook: %s",
                  g_Tf2ScreenOverlayStatus, g_Tf2HudOverlayStatus, g_Tf2ScreenFadeStatus);
    return status;
}
} // namespace
